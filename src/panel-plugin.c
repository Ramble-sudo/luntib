/* panel-plugin.c —— 藏汉双历 XFCE Panel 插件
 *
 * 展示与配置方式参照 xfce4-weather-plugin 的 scrollbox：
 *   · 勾选的每一项内容各自成为一条独立标签，按 order 顺序排在滚动框里，
 *     沿 Panel 方向逐条平滑滚动（一次显示 lines 行，悬停暂停，可关动画）。
 *   · 与天气插件一样，悬停 tooltip 里给出全部条目，方便一次看全。
 *   · 右键菜单：XFCE 标准「属性」（configure-plugin）、「打开主界面」，
 *     以及「桌面浮窗（常驻桌面）」/「Panel 挂靠（自动隐藏）」单选切换。
 *
 * 数据从 engine_panel_json() / quotes / todos 直接读取 ~/.config/luntib/，
 * 与常驻主程序共享同一套配置；点击通过 D-Bus org.luntib.Luntib 唤醒主程序
 * 或让浮窗紧贴 Panel 打开（主程序未运行时回退到命令行启动）。
 *
 * 右键「属性…」可勾选组件、调顺序/滚动/字号/颜色，配置保存到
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
    char *markup;              /* 单条独立标签的 Pango markup */
    char *plain;               /* 纯文本，供 tooltip 用 */
    char color[32];            /* 该条的生效颜色 */
    PangoLayout *layout;       /* 按当前字号/字体构造的布局 */
    int w, h;                  /* 布局像素尺寸 */
} PanelItem;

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

    GPtrArray *items;          /* PanelItem*，按 cfg->order 排列的独立标签 */
    char *tip;                 /* 全部条目的纯文本（换行分隔） */
    gint offset;               /* 滚动偏移（px，沿 Panel 方向） */
    gint line_span;            /* 每条占用的跨度 */
    gboolean hovered;
    gboolean vertical;
    guint tick_id;
    guint tick_count;
    gint64 last_refresh;

    /* 右键菜单的浮窗方式单选项 */
    GtkWidget *mi_desktop;
    GtkWidget *mi_panel;
} PanelCtx;

static void apply_cfg(PanelCtx *c);
static gboolean on_tick(gpointer data);
static void rebuild_content(PanelCtx *c);
static void sync_mode_menu(PanelCtx *c);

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

static void panel_item_free(gpointer p) {
    PanelItem *it = p;
    if (!it) return;
    g_free(it->markup);
    g_free(it->plain);
    if (it->layout) g_object_unref(it->layout);
    g_free(it);
}

/* 组装滚动条目：每个勾选组件生成一条独立标签，按 cfg->order 排列 */
static void rebuild_content(PanelCtx *c) {
    g_ptr_array_free(c->items, TRUE);
    c->items = NULL;
    g_free(c->tip);
    c->tip = NULL;
    c->offset = 0;

    /* 若外部改了 panelview.json，先重载配置；字号/顺序与定时器在 apply_cfg 里按新值重建 */
    panelview_reload_if_changed(c->pv);

    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg) return;
#define SHOW(i) (cfg->show[(i)] ? 1 : 0)

    char *text = engine_panel_json(c->engine);
    Json *root = json_parse(text ? text : "{}", NULL, 0);
    if (!text) text = g_strdup("{}");

    /* 先按组件下标生成文本，再按 order 决定滚动框中的显示顺序 */
    char *slot[PANELVIEW_ITEM_COUNT];
    memset(slot, 0, sizeof(slot));
#define SET_SLOT(item, txt) do { \
    if (SHOW(item)) { \
        const char *_t = (txt); \
        if (_t && _t[0]) slot[(item)] = g_strdup(_t); \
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
        SET_SLOT(PANELVIEW_SOLAR, buf);
    }
    char buf_lunar[96] = "", buf_tib[96] = "";
    const char *ld = json_get_str(root, "lunarDay");
    const char *td = json_get_str(root, "tibetanDay");
    if (ld[0]) snprintf(buf_lunar, sizeof(buf_lunar), "农历 %s", ld);
    if (td[0]) snprintf(buf_tib, sizeof(buf_tib), "藏历 %s", td);
    SET_SLOT(PANELVIEW_LUNAR, buf_lunar);
    SET_SLOT(PANELVIEW_TIBETAN, buf_tib);

    /* 2. 今日节日：按类别归入对应组件 */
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
            if (len_fest[idx] > 0)
                g_strlcat(buf_fest[idx], "、", sizeof(buf_fest[idx]));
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
        SET_SLOT(i, buf_fest[i - PANELVIEW_FEST_LUNAR]);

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
            SET_SLOT(PANELVIEW_UPCOMING, nx);
            break;
        }
    }

    /* 4. 提示语 */
    if (SHOW(PANELVIEW_QUOTE) && c->quotes) {
        quotes_reload_if_changed(c->quotes);
        char *q = quotes_pick(c->quotes);
        char one[512];
        todo_oneline(q ? q : "", one, sizeof(one));
        SET_SLOT(PANELVIEW_QUOTE, one);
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
        SET_SLOT(PANELVIEW_TODO, titles);
        if (SHOW(PANELVIEW_TODO_COUNT) && arr->len > 0) {
            char cnt[32];
            snprintf(cnt, sizeof(cnt), "待办 %u 项", arr->len);
            SET_SLOT(PANELVIEW_TODO_COUNT, cnt);
        }
        SET_SLOT(PANELVIEW_TODO_DUE, dues);
        g_ptr_array_free(arr, TRUE);
        free(cal);
    }
#undef SET_SLOT

    /* 按 order 把非空的 slot 依次建成独立条目 */
    c->items = g_ptr_array_new_with_free_func(panel_item_free);
    GString *tip = g_string_new(NULL);
    for (int k = 0; k < PANELVIEW_ITEM_COUNT; k++) {
        int item = cfg->order[k];
        if (item < 0 || item >= PANELVIEW_ITEM_COUNT || !slot[item]) continue;
        PanelItem *it = g_new0(PanelItem, 1);
        char *esc = g_markup_escape_text(slot[item], -1);
        const char *col = item_color(c, item);
        it->markup = g_strdup_printf("<span foreground=\"%s\">%s</span>",
                                     col ? col : "#ffffff", esc);
        it->plain = g_strdup(slot[item]);
        g_snprintf(it->color, sizeof(it->color), "%s", col ? col : "");
        g_free(esc);
        g_ptr_array_add(c->items, it);
        if (tip->len) g_string_append(tip, "\n");
        g_string_append(tip, slot[item]);
    }
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++) g_free(slot[i]);

    /* 若一项都没勾，显示软件名，避免空面板 */
    if (c->items->len == 0) {
        PanelItem *it = g_new0(PanelItem, 1);
        const char *col = item_color(c, PANELVIEW_SOLAR);
        it->markup = g_strdup_printf("<span foreground=\"%s\">藏汉双历</span>",
                                     col ? col : "#ffffff");
        it->plain = g_strdup("藏汉双历");
        g_ptr_array_add(c->items, it);
        g_string_append(tip, "藏汉双历");
    }
    c->tip = g_string_free(tip, FALSE);
    if (root) json_free(root);
    g_free(text);

    gtk_widget_set_tooltip_text(c->ebox, c->tip ? c->tip : "藏汉双历");
    apply_cfg(c);
}

/* 按当前配置重建每条的 PangoLayout、字号与定时器 */
static void apply_cfg(PanelCtx *c) {
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg || !c->da || !c->items) return;

    gint psize = xfce_panel_plugin_get_size(c->plugin);
    gint font_px = cfg->font_size > 0 ? cfg->font_size : CLAMP(psize - 6, 9, 16);

    PangoContext *pc = gtk_widget_get_pango_context(c->da);
    PangoFontDescription *desc =
        pango_font_description_copy(pango_context_get_font_description(pc));
    pango_font_description_set_absolute_size(desc, font_px * PANGO_SCALE);
    if (cfg->font[0]) pango_font_description_set_family(desc, cfg->font);

    for (guint i = 0; i < c->items->len; i++) {
        PanelItem *it = g_ptr_array_index(c->items, i);
        if (it->layout) { g_object_unref(it->layout); it->layout = NULL; }
        it->layout = pango_layout_new(pc);
        pango_layout_set_font_description(it->layout, desc);
        pango_layout_set_wrap(it->layout, PANGO_WRAP_CHAR);
        pango_layout_set_width(it->layout, -1);
        pango_layout_set_markup(it->layout, it->markup, -1);
        pango_layout_get_pixel_size(it->layout, &it->w, &it->h);
    }
    pango_font_description_free(desc);

    gint avail = c->vertical
        ? gtk_widget_get_allocated_height(c->da)
        : gtk_widget_get_allocated_width(c->da);
    int lines = cfg->lines >= 1 && cfg->lines <= 3 ? cfg->lines : 1;
    c->line_span = MAX(font_px + 3, avail / lines);

    if (c->tick_id) { g_source_remove(c->tick_id); c->tick_id = 0; }
    c->tick_id = g_timeout_add(cfg->interval_ms, on_tick, c);
    c->last_refresh = g_get_monotonic_time();
    gtk_widget_queue_draw(c->da);
}

/* ---------- 绘制与滚动（weather scrollbox 风格：逐条独立标签滚动） ---------- */

static void draw_one(cairo_t *cr, PanelItem *it, gint along, gint across,
                     gboolean vertical) {
    if (!it || !it->layout) return;
    gint lw = it->w, lh = it->h;
    gint a = vertical ? lh : lw;      /* 沿滚动方向的尺寸 */
    gint b = vertical ? lw : lh;      /* 垂直滚动方向的尺寸 */
    gint across_off = MAX(0, (across - b) / 2);
    if (vertical) {
        /* 面板竖排：整体旋转 -90°，沿 Panel 方向滚动 */
        cairo_save(cr);
        cairo_translate(cr, across, 0);
        cairo_rotate(cr, -G_PI / 2);
        cairo_move_to(cr, along, across_off);
        pango_cairo_show_layout(cr, it->layout);
        cairo_restore(cr);
        (void)a;
    } else {
        cairo_move_to(cr, along, across_off);
        pango_cairo_show_layout(cr, it->layout);
    }
}

static gboolean on_draw(GtkWidget *da, cairo_t *cr, gpointer data) {
    PanelCtx *c = data;
    if (!c->items || c->items->len == 0) return FALSE;
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg) return FALSE;

    gint w = gtk_widget_get_allocated_width(da);
    gint h = gtk_widget_get_allocated_height(da);
    gint avail = c->vertical ? h : w;
    gint across = c->vertical ? w : h;
    gint span = MAX(1, c->line_span);
    gint n = c->items->len;
    gint lines = cfg->lines >= 1 && cfg->lines <= 3 ? cfg->lines : 1;

    /* 内容总跨度；超过可见行数才滚动 */
    gint total = n * span;
    gboolean do_scroll = cfg->scroll && (total > avail || cfg->always_scroll);
    gint off = do_scroll ? (c->offset % total) : 0;
    if (off < 0) off += total;

    /* 循环两轮，保证滚动衔接无缝 */
    for (int rep = 0; rep < 2; rep++) {
        for (gint i = 0; i < n; i++) {
            gint along = rep * total + i * span - off;
            if (along + span < 0 || along > avail) continue;
            PanelItem *it = g_ptr_array_index(c->items, i);
            /* 单条本身超出 Panel 长度时，沿滚动方向做水平跑马灯 */
            gint a = c->vertical ? it->h : it->w;
            if (a > avail) {
                gint gap = MAX(12, span);
                gint xo = do_scroll ? (off % (a + gap)) : 0;
                draw_one(cr, it, along - xo, across, c->vertical);
                if (do_scroll)
                    draw_one(cr, it, along - xo + a + gap, across, c->vertical);
            } else {
                gint pad = MAX(0, (avail - a) / 2);
                draw_one(cr, it, along + pad, across, c->vertical);
            }
        }
    }
    (void)lines;
    return FALSE;
}

static gboolean on_tick(gpointer data) {
    PanelCtx *c = data;
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg || !c->items) return TRUE;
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
    gint span = MAX(1, c->line_span);
    gboolean do_scroll = cfg->scroll &&
                         ((gint)c->items->len * span > avail || cfg->always_scroll);
    if (do_scroll && !(c->hovered && cfg->pause_hover)) {
        c->offset += cfg->animate ? cfg->step_px : span;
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

/* ---------- 右键菜单：浮窗显示方式切换 ---------- */

/* 把浮窗方式写入配置并同步主程序（桌面浮窗常驻 ↔ Panel 挂靠自动隐藏） */
static void set_widget_mode(PanelCtx *c, int click_action) {
    const PanelViewCfg *old = panelview_get(c->pv);
    PanelViewCfg cfg = old ? *old : (PanelViewCfg){ 0 };
    cfg.click_action = click_action ? 1 : 0;
    panelview_set(c->pv, &cfg);
    if (!dbus_call("PanelAttached", g_variant_new("(b)", cfg.click_action == 1))) {
        if (cfg.click_action == 1) spawn_luntib("--panel-managed");
    }
    sync_mode_menu(c);
    if (c->cfg_dlg) {
        gtk_widget_destroy(c->cfg_dlg);   /* 让属性页下次打开时回填新值 */
        c->cfg_dlg = NULL;
    }
}

static void on_mode_desktop(GtkMenuItem *mi, gpointer data) {
    (void)mi;
    set_widget_mode((PanelCtx *)data, 0);
}

static void on_mode_panel(GtkMenuItem *mi, gpointer data) {
    (void)mi;
    set_widget_mode((PanelCtx *)data, 1);
}

static void sync_mode_menu(PanelCtx *c) {
    const PanelViewCfg *cfg = panelview_get(c->pv);
    gboolean panel_mode = cfg && cfg->click_action == 1;
    if (c->mi_desktop) {
        g_signal_handlers_block_by_func(c->mi_desktop, on_mode_desktop, c);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(c->mi_desktop), !panel_mode);
        g_signal_handlers_unblock_by_func(c->mi_desktop, on_mode_desktop, c);
    }
    if (c->mi_panel) {
        g_signal_handlers_block_by_func(c->mi_panel, on_mode_panel, c);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(c->mi_panel), panel_mode);
        g_signal_handlers_unblock_by_func(c->mi_panel, on_mode_panel, c);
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
    /* 切到「Panel 挂靠（自动隐藏）」时，让主程序收起常驻浮窗，避免与 Panel 重复 */
    gboolean managed = cfg && cfg->click_action == 1;
    if (!dbus_call("PanelAttached", g_variant_new("(b)", managed ? TRUE : FALSE))) {
        if (managed) spawn_luntib("--panel-managed");
    }
    sync_mode_menu(c);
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
    c->tick_id = 0;
    if (c->cfg_dlg) gtk_widget_destroy(c->cfg_dlg);
    c->cfg_dlg = NULL;
    if (c->items) g_ptr_array_free(c->items, TRUE);
    c->items = NULL;
    g_free(c->tip);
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

    /* XFCE 标准「属性」菜单项：必须先启用并连接 configure-plugin 信号，
     * 否则右键菜单里不会出现任何属性/配置入口。 */
    xfce_panel_plugin_menu_show_configure(plugin);
    g_signal_connect(plugin, "configure-plugin", G_CALLBACK(on_configure_plugin), c);

    /* 浮窗显示方式：桌面浮窗（常驻桌面） / Panel 挂靠（自动隐藏） */
    GSList *group = NULL;
    c->mi_desktop = gtk_radio_menu_item_new_with_label(group, "桌面浮窗（常驻桌面）");
    group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(c->mi_desktop));
    c->mi_panel = gtk_radio_menu_item_new_with_label(group, "Panel 挂靠（自动隐藏）");
    g_signal_connect(c->mi_desktop, "activate", G_CALLBACK(on_mode_desktop), c);
    g_signal_connect(c->mi_panel, "activate", G_CALLBACK(on_mode_panel), c);
    GtkWidget *sep = gtk_separator_menu_item_new();
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(sep));
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(c->mi_desktop));
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(c->mi_panel));
    GtkWidget *mi_main = gtk_menu_item_new_with_label("打开藏汉双历主界面");
    g_signal_connect_swapped(mi_main, "activate", G_CALLBACK(activate_main), c);
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(mi_main));
    sync_mode_menu(c);

    /* 先建条目再按实际尺寸排版，避免 on_size_changed 里访问空 items */
    rebuild_content(c);
    c->vertical = !xfce_screen_position_is_horizontal(
        xfce_panel_plugin_get_screen_position(plugin));
    on_size_changed(plugin, xfce_panel_plugin_get_size(plugin), c);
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
