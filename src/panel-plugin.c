/* panel-plugin.c —— 藏汉双历 XFCE Panel 插件
 *
 * 像 xfce4-weather-plugin 一样在 Panel 上滚动显示勾选组合的内容：
 *   公历/农历/藏历、农历与藏历传统节日、二十四节气、汉传/藏传佛教节日、
 *   生日纪念日、临近节日、提示语、今日待办等，与桌面浮窗同源。
 *
 * 数据从 engine_panel_json() / quotes / todos 直接读取 ~/.config/luntib/，
 * 与常驻主程序共享同一套配置；点击通过 D-Bus org.luntib.Luntib 唤醒主程序
 * 或让浮窗紧贴 Panel 打开（主程序未运行时回退到命令行启动）。
 *
 * 右键「属性…」可勾选组件、调滚动间隔/字号/颜色/点击行为，配置保存到
 * ~/.config/luntib/panelview.json，主程序「设置 → Panel 插件」也能改。
 */
#include <libxfce4panel/libxfce4panel.h>
#include <gtk/gtk.h>
#include "engine.h"
#include "json.h"
#include "quotes.h"
#include "todo.h"
#include "feststyle.h"
#include "jieqi.h"
#include "todoview.h"
#include "theme.h"
#include "panelview.h"
#include "panelviewdlg.h"

#include <string.h>
#include <stdio.h>

typedef struct {
    XfcePanelPlugin *plugin;
    GtkWidget *ebox;
    GtkWidget *da;
    GtkWidget *cfg_dlg;        /* 属性对话框（懒创建，销毁时清空） */
    Engine *engine;
    FestStyleModel *fest;
    JieqiModel *jieqi;
    TodoViewModel *tv;
    Quotes *quotes;
    TodoStore *todos;
    PanelViewModel *pv;

    char *markup;              /* 组装好的 Pango markup */
    char *plain;               /* 纯文本，供 tooltip 用 */
    PangoLayout *layout;       /* 按当前字号/字体构造的布局 */
    gint offset;               /* 滚动偏移（px） */
    gint gap;                  /* 两份文本之间的间隔 */
    gboolean scroll_active;
    gboolean hovered;
    gboolean vertical;
    guint tick_id;
    guint tick_count;
    gint64 last_refresh;
} PanelCtx;

static void apply_cfg(PanelCtx *c);
static gboolean on_tick(gpointer data);
static void rebuild_content(PanelCtx *c);

/* ---------- 工具 ---------- */

/* 从 engine_panel_json 的节日节点推断 FestKind（与 iconstyle.c 一致） */
static FestKind fest_kind_of(const Json *f) {
    const char *cat = json_get_str(f, "category");
    const char *cal = json_get_str(f, "calendar");
    if (cat[0]) {
        if (strcmp(cat, "jieqi") == 0)      return FESTK_JIEQI;
        if (strcmp(cat, "han") == 0)        return FESTK_FEST_HAN;
        if (strcmp(cat, "hanfast") == 0)    return FESTK_FEST_HANFAST;
        if (strcmp(cat, "tibspecial") == 0) return FESTK_FEST_TIBSPECIAL;
    }
    if (strcmp(cal, "tibetan") == 0) return FESTK_FEST_TIBETAN;
    if (strcmp(cal, "jieqi") == 0)   return FESTK_JIEQI;
    return FESTK_FEST_LUNAR;
}

static gboolean fest_is_custom(const Json *f) {
    const char *tp = json_get_str(f, "type");
    const char *ic = json_get_str(f, "icon");
    return strcmp(tp, "birthday") == 0 || strcmp(tp, "memorial") == 0 ||
           strcmp(ic, "birthday") == 0 || strcmp(ic, "memorial") == 0;
}

/* 组件对应的语义颜色（沿用 feststyle.json 类别色，与浮窗一致） */
static const char *item_color(PanelCtx *c, int item) {
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (cfg && cfg->color[0]) return cfg->color;
    const Theme *t = theme_by_id(theme_saved_id());
    int fk = panelview_item_festkind(item);
    const char *col = feststyle_kind_color(c->fest, fk, t);
    if (fk == FESTK_JIEQI) {
        const FestStyle *r = feststyle_rule(c->fest, FESTK_JIEQI);
        const JieqiCfg *jc = jieqi_get(c->jieqi);
        if (jc && jc->color[0] && (!r || !r->color[0])) return jc->color;
    }
    return col;
}

static void append_item(GString *s, const char *color, const char *text) {
    if (!text || !text[0]) return;
    char *esc = g_markup_escape_text(text, -1);
    g_string_append_printf(s, "<span foreground=\"%s\">%s</span>", color, esc);
    g_free(esc);
}

/* 组装滚动内容：按勾选组合把各类信息拼成一行 Pango markup */
static void rebuild_content(PanelCtx *c) {
    g_free(c->markup);
    g_free(c->plain);
    c->markup = NULL;
    c->plain = NULL;
    if (c->layout) { g_object_unref(c->layout); c->layout = NULL; }

    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg) return;
#define SHOW(i) (cfg->show[(i)] ? 1 : 0)

    char *text = engine_panel_json(c->engine);
    Json *root = json_parse(text ? text : "{}", NULL, 0);
    if (!text) text = g_strdup("{}");

    GString *mk = g_string_new(NULL);
    GString *pl = g_string_new(NULL);
    char *sep_esc = g_markup_escape_text(cfg->sep, -1);
    gboolean first = TRUE;

#define ADD_TEXT(item, txt) do { \
    const char *_t = (txt); \
    if (SHOW(item) && _t && _t[0]) { \
        if (!first) { \
            g_string_append(mk, sep_esc); \
            g_string_append(pl, cfg->sep); \
        } \
        first = FALSE; \
        append_item(mk, item_color(c, (item)), _t); \
        g_string_append(pl, _t); \
    } \
} while (0)

    /* 1. 公历（月日 + 星期）：把 "YYYY年M月D日" 缩成 "M月D日"，Panel 上更紧凑 */
    if (SHOW(PANELVIEW_SOLAR)) {
        const char *solar = json_get_str(root, "solar");
        const char *md = strstr(solar, "年");
        const char *wd = json_get_str(root, "weekday");
        char buf[96];
        /* "年" 是 3 字节 UTF-8，跳过整个字符而不是只跳 1 字节 */
        if (md && md[3]) snprintf(buf, sizeof(buf), "%s  %s", md + 3, wd);
        else snprintf(buf, sizeof(buf), "%s  %s", solar, wd);
        ADD_TEXT(PANELVIEW_SOLAR, buf);
    }
    char buf_lunar[96] = "", buf_tib[96] = "";
    const char *ld = json_get_str(root, "lunarDay");
    const char *td = json_get_str(root, "tibetanDay");
    if (ld[0]) snprintf(buf_lunar, sizeof(buf_lunar), "农历 %s", ld);
    if (td[0]) snprintf(buf_tib, sizeof(buf_tib), "藏历 %s", td);
    ADD_TEXT(PANELVIEW_LUNAR, buf_lunar);
    ADD_TEXT(PANELVIEW_TIBETAN, buf_tib);

    /* 2. 今日节日：按类别归入对应勾选框 */
    char buf_fest[7][256];
    int len_fest[7];
    memset(buf_fest, 0, sizeof(buf_fest));
    memset(len_fest, 0, sizeof(len_fest));
    gboolean any_today = FALSE;
    const Json *tf = json_get(root, "todayFestivals");
    int tf_n = json_len(tf);
    for (int i = 0; i < tf_n; i++) {
        const Json *f = json_at(tf, i);
        if (!f) continue;
        const char *name = json_get_str(f, "name");
        if (!name[0]) continue;
        any_today = TRUE;
        int item = PANELVIEW_FEST_LUNAR;
        if (fest_is_custom(f)) item = PANELVIEW_CUSTOM;
        else {
            switch (fest_kind_of(f)) {
            case FESTK_FEST_TIBETAN:    item = PANELVIEW_FEST_TIBETAN; break;
            case FESTK_JIEQI:           item = PANELVIEW_JIEQI; break;
            case FESTK_FEST_HAN:        item = PANELVIEW_FEST_HAN; break;
            case FESTK_FEST_HANFAST:    item = PANELVIEW_FEST_HANFAST; break;
            case FESTK_FEST_TIBSPECIAL: item = PANELVIEW_FEST_TIBSPECIAL; break;
            default:                    item = PANELVIEW_FEST_LUNAR; break;
            }
        }
        /* 节日类别总开关与主程序「显示与历法」保持一致（生日/纪念日除外） */
        if (item != PANELVIEW_CUSTOM &&
            !feststyle_kind_visible(c->fest, (FestKind)panelview_item_festkind(item)))
            continue;
        int idx = item - PANELVIEW_FEST_LUNAR;
        if (idx >= 0 && idx < 7) {
            if (len_fest[idx] > 0) {
                g_strlcat(buf_fest[idx], "、", sizeof(buf_fest[idx]));
            }
            g_strlcat(buf_fest[idx], name, sizeof(buf_fest[idx]));
            len_fest[idx] = strlen(buf_fest[idx]);
        }
    }
    /* 节气：引擎已按 jieqi.json 过滤，这里再做一次开关兼容 */
    const char *jq = json_get_str(root, "jieQi");
    const JieqiCfg *jc = jieqi_get(c->jieqi);
    if (jq[0] && (!jc || jc->show) &&
        feststyle_kind_visible(c->fest, FESTK_JIEQI)) {
        char *dst = buf_fest[PANELVIEW_JIEQI - PANELVIEW_FEST_LUNAR];
        if (dst[0]) g_strlcat(dst, "、", sizeof(buf_fest[0]));
        g_strlcat(dst, jq, sizeof(buf_fest[0]));
    }
    for (int i = PANELVIEW_FEST_LUNAR; i <= PANELVIEW_CUSTOM; i++)
        ADD_TEXT(i, buf_fest[i - PANELVIEW_FEST_LUNAR]);

    /* 3. 临近节日（当天无节日时显示最近一个） */
    if (SHOW(PANELVIEW_UPCOMING) && !any_today) {
        const Json *up = json_get(root, "upcoming");
        int n = json_len(up);
        for (int i = 0; i < n; i++) {
            const Json *f = json_at(up, i);
            if (!f) continue;
            const char *name = json_get_str(f, "name");
            if (!name[0]) continue;
            int days = json_get_int(f, "days");
            char nx[256];
            if (days == 0)       snprintf(nx, sizeof(nx), "%s（今天）", name);
            else if (days == 1)  snprintf(nx, sizeof(nx), "%s（明天）", name);
            else if (days > 1)   snprintf(nx, sizeof(nx), "%s（%d天后）", name, days);
            else                 snprintf(nx, sizeof(nx), "%s", name);
            ADD_TEXT(PANELVIEW_UPCOMING, nx);
            break;
        }
    }

    /* 4. 提示语 */
    if (SHOW(PANELVIEW_QUOTE) && c->quotes) {
        quotes_reload_if_changed(c->quotes);
        char *q = quotes_pick(c->quotes);
        char one[512];
        todo_oneline(q ? q : "", one, sizeof(one));
        ADD_TEXT(PANELVIEW_QUOTE, one);
        free(q);
    }

    /* 5. 今日待办：标题 / 数量 / 限期 */
    if (SHOW(PANELVIEW_TODO) || SHOW(PANELVIEW_TODO_COUNT) || SHOW(PANELVIEW_TODO_DUE)) {
        if (c->todos) todo_reload_if_changed(c->todos);
        char *cal = engine_cal_json(c->engine, NULL);
        char today[16];
        todo_date_today(today, sizeof(today));
        GPtrArray *arr = c->todos
            ? todo_list_for_date_full(c->todos, today, FALSE, cal)
            : g_ptr_array_new();
        char titles[512] = "", dues[512] = "";
        for (guint i = 0; i < arr->len; i++) {
            const TodoItem *it = g_ptr_array_index(arr, i);
            if (i > 0) {
                g_strlcat(titles, "、", sizeof(titles));
                g_strlcat(dues, "、", sizeof(dues));
            }
            g_strlcat(titles, it->title, sizeof(titles));
            if (SHOW(PANELVIEW_TODO_DUE)) {
                char *d = todo_deadline_text(it, 0, 0);
                if (d) { g_strlcat(dues, d, sizeof(dues)); g_free(d); }
            }
        }
        ADD_TEXT(PANELVIEW_TODO, titles);
        if (SHOW(PANELVIEW_TODO_COUNT) && arr->len > 0) {
            char cnt[32];
            snprintf(cnt, sizeof(cnt), "待办 %u 项", arr->len);
            ADD_TEXT(PANELVIEW_TODO_COUNT, cnt);
        }
        ADD_TEXT(PANELVIEW_TODO_DUE, dues);
        g_ptr_array_free(arr, TRUE);
        free(cal);
    }

    /* 若一项都没勾，显示软件名，避免空面板 */
    if (first) ADD_TEXT(PANELVIEW_SOLAR, "藏汉双历");

    g_free(sep_esc);
    c->markup = g_string_free(mk, FALSE);
    c->plain = g_string_free(pl, FALSE);
    if (root) json_free(root);
    g_free(text);
#undef ADD_TEXT
#undef SHOW

    gtk_widget_set_tooltip_text(c->ebox, c->plain ? c->plain : "藏汉双历");
    apply_cfg(c);
}

/* 按当前配置重建 PangoLayout、字号与定时器 */
static void apply_cfg(PanelCtx *c) {
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg || !c->da) return;

    gint psize = xfce_panel_plugin_get_size(c->plugin);
    gint font_px = cfg->font_size > 0 ? cfg->font_size : CLAMP(psize - 6, 9, 16);

    if (c->layout) { g_object_unref(c->layout); c->layout = NULL; }
    PangoContext *pc = gtk_widget_get_pango_context(c->da);
    c->layout = pango_layout_new(pc);
    PangoFontDescription *desc =
        pango_font_description_copy(pango_context_get_font_description(pc));
    pango_font_description_set_absolute_size(desc, font_px * PANGO_SCALE);
    if (cfg->font[0]) pango_font_description_set_family(desc, cfg->font);
    pango_layout_set_font_description(c->layout, desc);
    pango_font_description_free(desc);
    pango_layout_set_wrap(c->layout, PANGO_WRAP_CHAR);
    pango_layout_set_width(c->layout, -1);
    if (c->markup) pango_layout_set_markup(c->layout, c->markup, -1);
    c->gap = font_px * 3;

    if (c->tick_id) { g_source_remove(c->tick_id); c->tick_id = 0; }
    c->tick_id = g_timeout_add(cfg->interval_ms, on_tick, c);
    c->last_refresh = g_get_monotonic_time();
    gtk_widget_queue_draw(c->da);
}

/* ---------- 绘制与滚动 ---------- */

static gboolean on_draw(GtkWidget *da, cairo_t *cr, gpointer data) {
    PanelCtx *c = data;
    if (!c->layout) return FALSE;
    gint w = gtk_widget_get_allocated_width(da);
    gint h = gtk_widget_get_allocated_height(da);
    gint lw = 0, lh = 0;
    pango_layout_get_pixel_size(c->layout, &lw, &lh);
    if (lw <= 0) return FALSE;

    const PanelViewCfg *cfg = panelview_get(c->pv);
    gboolean do_scroll = cfg && cfg->scroll &&
                         (c->scroll_active || (cfg->always_scroll && lw > w / 3));
    gint y = (h - lh) / 2;
    if (y < 0) y = 0;

    if (c->vertical) {
        cairo_save(cr);
        cairo_translate(cr, w, h);
        cairo_rotate(cr, -G_PI / 2);
        gint avail = h;
        gint off = do_scroll ? c->offset : MAX(0, (avail - lw) / 2);
        gint vy = (w - lh) / 2;
        cairo_move_to(cr, -off, vy);
        pango_cairo_show_layout(cr, c->layout);
        if (do_scroll) {
            cairo_move_to(cr, -off + lw + c->gap, vy);
            pango_cairo_show_layout(cr, c->layout);
        }
        cairo_restore(cr);
    } else {
        gint avail = w;
        gint off = do_scroll ? c->offset : MAX(0, (avail - lw) / 2);
        cairo_move_to(cr, -off, y);
        pango_cairo_show_layout(cr, c->layout);
        if (do_scroll) {
            cairo_move_to(cr, -off + lw + c->gap, y);
            pango_cairo_show_layout(cr, c->layout);
        }
    }
    return FALSE;
}

static gboolean on_tick(gpointer data) {
    PanelCtx *c = data;
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg || !c->layout) return TRUE;
    c->tick_count++;
    /* 约每秒检测一次配置文件变化（主程序设置页改了即时生效） */
    if (c->tick_count % 10 == 0 && panelview_reload_if_changed(c->pv)) {
        rebuild_content(c);
        return TRUE;
    }
    gint64 now = g_get_monotonic_time();
    if (now - c->last_refresh >= (gint64)cfg->refresh_sec * G_USEC_PER_SEC) {
        rebuild_content(c);
        return TRUE;   /* rebuild_content 已重启定时器，终止本次旧源 */
    }

    gint avail = c->vertical
        ? gtk_widget_get_allocated_height(c->da)
        : gtk_widget_get_allocated_width(c->da);
    gint lw = 0, lh = 0;
    pango_layout_get_pixel_size(c->layout, &lw, &lh);
    c->scroll_active = lw > avail;
    if (cfg->scroll && (c->scroll_active || cfg->always_scroll) &&
        !(c->hovered && cfg->pause_hover)) {
        c->offset += cfg->step_px;
        if (c->offset > lw + c->gap) c->offset = 0;
    } else if (!cfg->scroll) {
        c->offset = 0;
    }
    gtk_widget_queue_draw(c->da);
    return TRUE;
}

/* ---------- D-Bus 唤醒主程序（未运行时回退命令行） ---------- */

static gboolean dbus_call(const char *method, GVariant *params) {
    if (params) g_variant_ref_sink(params);   /* 无论连接成功与否都由这里负责释放 */
    GDBusConnection *conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!conn) {
        if (params) g_variant_unref(params);
        return FALSE;
    }
    GError *err = NULL;
    GVariant *ret = g_dbus_connection_call_sync(conn,
        "org.luntib.Luntib", "/org/luntib/Luntib", "org.luntib.Luntib",
        method, params, NULL, G_DBUS_CALL_FLAGS_NONE, 1500, NULL, &err);
    g_object_unref(conn);
    if (params) g_variant_unref(params);
    if (err) { g_clear_error(&err); return FALSE; }
    if (ret) g_variant_unref(ret);
    return TRUE;
}

static void spawn_luntib(const char *arg) {
    gchar *exe = g_find_program_in_path("luntib");
    if (!exe) exe = g_strdup("/usr/bin/luntib");
    gchar *qexe = g_shell_quote(exe);
    gchar *cmd = arg && arg[0]
        ? g_strdup_printf("%s %s", qexe, arg)
        : g_strdup(qexe);
    g_spawn_command_line_async(cmd, NULL);
    g_free(cmd);
    g_free(qexe);
    g_free(exe);
}

/* Panel 屏幕位置 → widget.c 的 side 编码 */
static int side_for_position(XfceScreenPosition pos, gboolean vertical) {
    switch (pos) {
    case XFCE_SCREEN_POSITION_N:
    case XFCE_SCREEN_POSITION_NW_H:
    case XFCE_SCREEN_POSITION_NE_H: return 1;  /* 顶部 → 浮窗在其下方 */
    case XFCE_SCREEN_POSITION_NW_V:
    case XFCE_SCREEN_POSITION_W:
    case XFCE_SCREEN_POSITION_SW_V: return 2;  /* 左侧 → 浮窗在其右侧 */
    case XFCE_SCREEN_POSITION_NE_V:
    case XFCE_SCREEN_POSITION_E:
    case XFCE_SCREEN_POSITION_SE_V: return 3;  /* 右侧 → 浮窗在其左侧 */
    default: return vertical ? 2 : 0;          /* 底部 → 浮窗在其上方 */
    }
}

/* 右键菜单「打开藏汉双历主界面」始终走 ShowMain，不受左键行为影响 */
static void activate_main(PanelCtx *c) {
    (void)c;
    if (!dbus_call("ShowMain", NULL)) spawn_luntib("--show");
}

static void activate_click(PanelCtx *c) {
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg || cfg->click_action == 0) {
        activate_main(c);
        return;
    }
    GdkWindow *win = gtk_widget_get_window(c->da);
    gint ox = 0, oy = 0, pw = 24, ph = 24;
    if (win) gdk_window_get_origin(win, &ox, &oy);
    pw = gtk_widget_get_allocated_width(c->da);
    ph = gtk_widget_get_allocated_height(c->da);
    int side = side_for_position(
        xfce_panel_plugin_get_screen_position(c->plugin), c->vertical);
    GVariant *params = g_variant_new("(iiiii)", ox, oy, pw, ph, side);
    if (!dbus_call("ShowWidgetNear", params)) {
        gchar *arg = g_strdup_printf("--widget-near=%d,%d,%d,%d,%d",
                                     ox, oy, pw, ph, side);
        spawn_luntib(arg);
        g_free(arg);
    }
}

/* ---------- 事件 ---------- */

static gboolean on_button_press(GtkWidget *w, GdkEventButton *ev, gpointer data) {
    PanelCtx *c = data;
    (void)w;
    if (ev->type != GDK_BUTTON_PRESS) return FALSE;
    if (ev->button == 1) {
        activate_click(c);
        return TRUE;
    }
    return FALSE;   /* 右键交给 XFCE 显示插件菜单 */
}

static gboolean on_enter(GtkWidget *w, GdkEventCrossing *ev, gpointer data) {
    PanelCtx *c = data;
    (void)w; (void)ev;
    c->hovered = TRUE;
    return FALSE;
}

static gboolean on_leave(GtkWidget *w, GdkEventCrossing *ev, gpointer data) {
    PanelCtx *c = data;
    (void)w; (void)ev;
    c->hovered = FALSE;
    return FALSE;
}

static gboolean on_size_changed(XfcePanelPlugin *plugin, gint size, gpointer data) {
    PanelCtx *c = data;
    (void)plugin;
    c->vertical = !xfce_screen_position_is_horizontal(
        xfce_panel_plugin_get_screen_position(c->plugin));
    gtk_widget_set_size_request(c->da,
        c->vertical ? CLAMP(size - 4, 12, 32) : -1,
        c->vertical ? -1 : CLAMP(size - 4, 12, 32));
    apply_cfg(c);
    return TRUE;
}

static void on_orientation_changed(XfcePanelPlugin *plugin,
                                   GtkOrientation orientation, gpointer data) {
    (void)orientation;
    on_size_changed(plugin, xfce_panel_plugin_get_size(plugin), data);
}

/* ---------- 属性对话框（与系统设置页共用 panelviewdlg） ---------- */

static void on_panel_cfg_changed(void *data) {
    PanelCtx *c = data;
    rebuild_content(c);
    const PanelViewCfg *cfg = panelview_get(c->pv);
    /* 切到「在 Panel 旁打开浮窗」时，让主程序收起常驻浮窗，避免与 Panel 重复 */
    if (cfg && cfg->click_action == 1)
        dbus_call("PanelAttached", g_variant_new("(b)", TRUE));
    else
        dbus_call("PanelAttached", g_variant_new("(b)", FALSE));
}

static void on_cfg_destroy(GtkWidget *w, gpointer data) {
    PanelCtx *c = data;
    (void)w;
    c->cfg_dlg = NULL;
}

static void on_configure_plugin(XfcePanelPlugin *plugin, gpointer data) {
    (void)plugin;
    PanelCtx *c = data;
    if (c->cfg_dlg) {
        gtk_window_present(GTK_WINDOW(c->cfg_dlg));
        return;
    }
    c->cfg_dlg = panelviewdlg_show(NULL, c->pv, on_panel_cfg_changed, c);
    g_signal_connect(c->cfg_dlg, "destroy", G_CALLBACK(on_cfg_destroy), c);
}

static void on_free_data(XfcePanelPlugin *plugin, gpointer data) {
    PanelCtx *c = data;
    (void)plugin;
    if (c->tick_id) g_source_remove(c->tick_id);
    if (c->cfg_dlg) gtk_widget_destroy(c->cfg_dlg);
    if (c->layout) g_object_unref(c->layout);
    g_free(c->markup);
    g_free(c->plain);
    if (c->quotes) quotes_free(c->quotes);
    if (c->todos) todo_free(c->todos);
    if (c->pv) panelview_free(c->pv);
    if (c->tv) todoview_free(c->tv);
    if (c->jieqi) jieqi_free(c->jieqi);
    if (c->fest) feststyle_free(c->fest);
    if (c->engine) engine_free(c->engine);
    g_free(c);
}

/* ---------- 插件入口 ---------- */

static void panel_plugin_construct(XfcePanelPlugin *plugin) {
    PanelCtx *c = g_new0(PanelCtx, 1);
    c->plugin = plugin;
    gchar *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    c->engine = engine_new(dir);
    g_free(dir);
    c->fest = feststyle_new(NULL);
    c->jieqi = jieqi_new(NULL);
    c->tv = todoview_new(NULL);
    c->quotes = quotes_new(NULL);
    c->todos = todo_new(NULL);
    c->pv = panelview_new(NULL);
    if (!c->engine) {
        g_warning("藏汉双历 Panel 插件：历法引擎初始化失败");
        on_free_data(plugin, c);
        return;
    }

    xfce_panel_plugin_set_expand(plugin, TRUE);
    xfce_panel_plugin_set_small(plugin, FALSE);

    c->ebox = gtk_event_box_new();
    gtk_widget_set_name(c->ebox, "luntib-panel");
    c->da = gtk_drawing_area_new();
    gtk_widget_add_events(c->ebox,
        GDK_BUTTON_PRESS_MASK | GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK);
    gtk_container_add(GTK_CONTAINER(c->ebox), c->da);
    xfce_panel_plugin_add_action_widget(plugin, c->ebox);
    gtk_container_add(GTK_CONTAINER(plugin), c->ebox);

    g_signal_connect(c->da, "draw", G_CALLBACK(on_draw), c);
    g_signal_connect(c->ebox, "button-press-event", G_CALLBACK(on_button_press), c);
    g_signal_connect(c->ebox, "enter-notify-event", G_CALLBACK(on_enter), c);
    g_signal_connect(c->ebox, "leave-notify-event", G_CALLBACK(on_leave), c);
    g_signal_connect(plugin, "size-changed", G_CALLBACK(on_size_changed), c);
    g_signal_connect(plugin, "orientation-changed", G_CALLBACK(on_orientation_changed), c);
    g_signal_connect(plugin, "free-data", G_CALLBACK(on_free_data), c);

    GtkWidget *mi = gtk_menu_item_new_with_label("属性…");
    g_signal_connect(mi, "activate", G_CALLBACK(on_configure_plugin), c);
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(mi));

    GtkWidget *mi_main = gtk_menu_item_new_with_label("打开藏汉双历主界面");
    g_signal_connect_swapped(mi_main, "activate", G_CALLBACK(activate_main), c);
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(mi_main));

    c->vertical = !xfce_screen_position_is_horizontal(
        xfce_panel_plugin_get_screen_position(plugin));
    on_size_changed(plugin, xfce_panel_plugin_get_size(plugin), c);
    rebuild_content(c);
    gtk_widget_show_all(c->ebox);

    /* 告知主程序「Panel 插件已就绪」：
     * click_action==1 时让常驻浮窗隐藏，改由 Panel 左键按需弹出；
     * 主程序尚未运行时，用 --panel-managed 拉起以保持同样的初始状态。 */
    const PanelViewCfg *cfg = panelview_get(c->pv);
    gboolean managed = cfg && cfg->click_action == 1;
    if (!dbus_call("PanelAttached", g_variant_new("(b)", managed ? TRUE : FALSE))) {
        if (managed) spawn_luntib("--panel-managed");
    }
}

XFCE_PANEL_PLUGIN_REGISTER(panel_plugin_construct);
