/* widget.c —— 无边框常驻桌面挂件
 * 贴在桌面一角的小横条，显示今日公历/农历/藏历与节日。
 * 纯 GTK3 实现，不依赖任何托盘协议，任何 Linux 桌面都能用。
 *
 * 交互：
 *   拖动      左键按住拖动（松手后位置记忆到配置文件）
 *   双击      打开详情面板
 *   右键      菜单（详情 / 重置位置 / 开机自启 / 退出）
 */
#include "widget.h"
#include "quotes.h"
#include "quotedlg.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>

struct WidgetCtx {
    Engine *engine;
    GtkWidget *window;
    GtkWidget *lab_solar;
    GtkWidget *lab_lunar;
    GtkWidget *lab_tibetan;
    GtkWidget *lab_fest;
    GtkWidget *sep;
    GtkWidget *lab_quote;     /* 每日/每小时随机提示语 */
    GtkWidget *quote_sep;
    Quotes *quotes;           /* 提示语系统 */
    void *quote_dlg;          /* 提示语管理对话框 QuoteDlg*（懒创建） */
    WidgetOpenPanelFn open_panel;
    gpointer open_panel_data;
    gint press_root_x;
    gint press_root_y;
    gint press_win_x;
    gint press_win_y;
    gboolean dragging;
    gboolean moved;
    gboolean keep_above;      /* 始终置顶状态（GTK3 无 getter，自己记） */
    gboolean sticky;          /* 所有工作区显示状态 */
};

/* ---------- 配置读写（位置记忆） ---------- */

static gchar *state_path(void) {
    gchar *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    gchar *path = g_build_filename(dir, "widget.pos", NULL);
    g_free(dir);
    return path;
}

/* 读位置记忆；坐标必须落在某块显示器内，否则视为无效 */
static gboolean load_position(gint *x, gint *y) {
    gchar *path = state_path();
    gchar *data = NULL;
    gboolean ok = FALSE;
    if (g_file_get_contents(path, &data, NULL, NULL)) {
        gint tx = 0, ty = 0;
        if (sscanf(data, "%d,%d", &tx, &ty) == 2) {
            /* 拔掉外接屏后旧坐标可能跑到屏幕外，逐块校验 */
            GdkDisplay *disp = gdk_display_get_default();
            int n = disp ? gdk_display_get_n_monitors(disp) : 0;
            for (int i = 0; i < n; i++) {
                GdkRectangle geo;
                gdk_monitor_get_geometry(gdk_display_get_monitor(disp, i), &geo);
                if (tx + 60 > geo.x && tx < geo.x + geo.width &&
                    ty + 40 > geo.y && ty < geo.y + geo.height) {
                    *x = tx; *y = ty; ok = TRUE;
                    break;
                }
            }
        }
        g_free(data);
    }
    g_free(path);
    return ok;
}

static void save_position(gint x, gint y) {
    gchar *path = state_path();
    gchar *dir = g_path_get_dirname(path);
    g_mkdir_with_parents(dir, 0700);
    gchar *data = g_strdup_printf("%d,%d\n", x, y);
    g_file_set_contents(path, data, -1, NULL);
    g_free(data);
    g_free(dir);
    g_free(path);
}

void widget_reset_position(void) {
    gchar *path = state_path();
    g_unlink(path);
    g_free(path);
}

void widget_place(GtkWidget *win) {
    gint x = 0, y = 0;
    if (load_position(&x, &y)) {
        gtk_window_move(GTK_WINDOW(win), x, y);
        return;
    }
    GdkDisplay *disp = gdk_display_get_default();
    if (!disp) return;
    GdkMonitor *mon = gdk_display_get_primary_monitor(disp);
    if (!mon) mon = gdk_display_get_monitor(disp, 0);
    if (!mon) return;
    GdkRectangle geo;
    gdk_monitor_get_geometry(mon, &geo);
    gint ww = 210, wh = 100;
    gtk_window_get_size(GTK_WINDOW(win), &ww, &wh);
    if (ww <= 1 || wh <= 1) { ww = 210; wh = 100; }
    gtk_window_move(GTK_WINDOW(win), geo.x + geo.width - ww - 28, geo.y + 52);
}

/* ---------- JSON 取值（够用即可，非完整解析） ---------- */

static char *json_get_str(const char *json, const char *key) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return strdup("");
    p += strlen(pat);
    while (*p && (*p == ':' || *p == ' ')) p++;
    if (*p != '"') return strdup("");
    p++;
    char *out = malloc(strlen(p) + 1);
    size_t k = 0;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) { p++; }
        out[k++] = *p++;
    }
    out[k] = 0;
    return out;
}

/* 取今日节日名列表，拼接成一行 */
static void collect_today_festivals(const char *json, char *buf, size_t buflen) {
    buf[0] = 0;
    const char *p = strstr(json, "\"todayFestivals\"");
    if (!p) return;
    const char *end = strchr(p, ']');
    if (!end) return;
    const char *q = p;
    int count = 0;
    while ((q = strstr(q, "\"name\"")) && q < end) {
        const char *c = q + 6;
        while (*c && (*c == ':' || *c == ' ')) c++;
        if (*c != '"') break;
        c++;
        char name[128];
        size_t n = 0;
        while (*c && *c != '"' && n < sizeof(name) - 1) {
            if (*c == '\\' && c[1]) c++;
            name[n++] = *c++;
        }
        name[n] = 0;
        if (count > 0) strncat(buf, " · ", buflen - strlen(buf) - 1);
        strncat(buf, name, buflen - strlen(buf) - 1);
        count++;
        q = c;
    }
}

/* 最近的一个节日，用于没有今日节日时提示 */
static void first_upcoming(const char *json, char *buf, size_t buflen) {
    buf[0] = 0;
    const char *p = strstr(json, "\"upcoming\"");
    if (!p) return;
    const char *n = strstr(p, "\"name\"");
    if (!n) return;
    const char *c = n + 6;
    while (*c && (*c == ':' || *c == ' ')) c++;
    if (*c != '"') return;
    c++;
    char name[128];
    size_t k = 0;
    while (*c && *c != '"' && k < sizeof(name) - 1) {
        if (*c == '\\' && c[1]) c++;
        name[k++] = *c++;
    }
    name[k] = 0;
    int days = -1;
    const char *d = strstr(c, "\"days\"");
    if (d) { d += 6; while (*d && (*d == ':' || *d == ' ')) d++; days = atoi(d); }
    if (days == 0)       snprintf(buf, buflen, "%s（今天）", name);
    else if (days > 0)   snprintf(buf, buflen, "%s（%d天后）", name, days);
    else                 snprintf(buf, buflen, "%s", name);
}

/* ---------- 刷新 ---------- */

void widget_refresh(GtkWidget *win) {
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (!ctx || !ctx->engine) return;

    char *json = engine_panel_json(ctx->engine);
    char *v;
    char buf[256];

    v = json_get_str(json, "solar");
    char solar[128];
    snprintf(solar, sizeof(solar), "%s", v);
    free(v);
    v = json_get_str(json, "weekday");
    snprintf(buf, sizeof(buf), "%s  %s", solar, v);
    free(v);
    gtk_label_set_text(GTK_LABEL(ctx->lab_solar), buf);

    v = json_get_str(json, "lunarDay");
    snprintf(buf, sizeof(buf), "农历 %s", v);
    free(v);
    gtk_label_set_text(GTK_LABEL(ctx->lab_lunar), buf);

    v = json_get_str(json, "tibetanDay");
    snprintf(buf, sizeof(buf), "藏历 %s", v);
    free(v);
    gtk_label_set_text(GTK_LABEL(ctx->lab_tibetan), buf);

    char fest[512];
    collect_today_festivals(json, fest, sizeof(fest));
    gboolean has_fest = FALSE;
    if (fest[0]) {
        /* 今日节日：前面加圆点强调 */
        gchar *line = g_strdup_printf("● %s", fest);
        gtk_label_set_text(GTK_LABEL(ctx->lab_fest), line);
        g_free(line);
        gtk_widget_set_name(ctx->lab_fest, "wfest");
        has_fest = TRUE;
    } else {
        char nx[256];
        first_upcoming(json, nx, sizeof(nx));
        if (nx[0]) {
            gchar *line = g_strdup_printf("%s", nx);
            gtk_label_set_text(GTK_LABEL(ctx->lab_fest), line);
            g_free(line);
            gtk_widget_set_name(ctx->lab_fest, "wfestnear");
            has_fest = TRUE;
        }
    }
    if (has_fest) {
        gtk_widget_show(ctx->sep);
        gtk_widget_show(ctx->lab_fest);
    } else {
        gtk_widget_hide(ctx->sep);
        gtk_widget_hide(ctx->lab_fest);
    }
    free(json);

    /* 提示语：同一时段内 quotes_pick 稳定，刷新不会乱跳。
     * 先看文件是否被别处（提示语管理对话框）改过，改过就重新载入。 */
    if (ctx->quotes) quotes_reload_if_changed(ctx->quotes);
    if (ctx->quotes && ctx->lab_quote) {
        char *q = quotes_pick(ctx->quotes);
        if (q && q[0]) {
            gchar *line = g_strdup_printf("“%s”", q);
            gtk_label_set_text(GTK_LABEL(ctx->lab_quote), line);
            g_free(line);
            gtk_widget_show(ctx->quote_sep);
            gtk_widget_show(ctx->lab_quote);
        } else {
            gtk_widget_hide(ctx->quote_sep);
            gtk_widget_hide(ctx->lab_quote);
        }
        free(q);
    }
}

/* ---------- 开机自启 ---------- */

static gchar *autostart_path(void) {
    return g_build_filename(g_get_user_config_dir(), "autostart", "luntib.desktop", NULL);
}

/* 清掉改名前留下的自启动项。
 *
 * 旧版会写 ~/.config/autostart/lunar-tray.desktop，里面 Exec= 指向旧的
 * 可执行路径。改名后那个路径已不存在，留着它只会让登录时静默失败一次，
 * 而且用户看不出任何原因。这里顺手删除 —— 只在旧文件确实存在时才动，
 * 不改动用户当前的启停选择（新条目由 autostart_toggle 自己维护）。 */
static void drop_legacy_autostart(void) {
    gchar *old = g_build_filename(g_get_user_config_dir(), "autostart",
                                  "lunar-tray.desktop", NULL);
    if (g_file_test(old, G_FILE_TEST_EXISTS)) {
        g_unlink(old);
        g_debug("已移除改名前遗留的自启动项：%s", old);
    }
    g_free(old);
}

static gboolean autostart_enabled(void) {
    drop_legacy_autostart();
    gchar *p = autostart_path();
    gboolean on = g_file_test(p, G_FILE_TEST_EXISTS);
    g_free(p);
    return on;
}

static void autostart_toggle(void) {
    gchar *p = autostart_path();
    if (autostart_enabled()) {
        g_unlink(p);
        g_free(p);
        return;
    }
    gchar *exe = g_file_read_link("/proc/self/exe", NULL);
    gchar *dir = g_path_get_dirname(p);
    g_mkdir_with_parents(dir, 0700);
    gchar *content = g_strdup_printf(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=藏汉双历\n"
        "Name[zh_CN]=藏汉双历\n"
        "Comment=桌面农历藏历与节日提醒\n"
        "Exec=%s\n"
        "Icon=luntib\n"
        "Terminal=false\n"
        "Categories=Utility;Calendar;\n"
        "X-GNOME-Autostart-enabled=true\n",
        exe ? exe : "luntib");
    g_file_set_contents(p, content, -1, NULL);
    g_free(content);
    g_free(dir);
    g_free(exe);
    g_free(p);
}

/* ---------- 交互 ---------- */

static void on_menu_panel(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (ctx->open_panel) ctx->open_panel(ctx->open_panel_data);
}

static void on_menu_autostart(GtkMenuItem *i, gpointer data) {
    (void)i; (void)data;
    autostart_toggle();
}

static void on_menu_reset(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    widget_reset_position();
    widget_place(ctx->window);
}

static void on_menu_quit(GtkMenuItem *i, gpointer data) {
    (void)i; (void)data;
    gtk_main_quit();
}

/* 隐藏挂件：托盘菜单的「显示桌面挂件」可恢复（见 tray.c） */
static void on_menu_hide(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (ctx->window) gtk_widget_hide(ctx->window);
}

/* 置顶开关（永远显示在其它窗口之上） */
static void on_menu_keep_above(GtkCheckMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    ctx->keep_above = gtk_check_menu_item_get_active(i);
    if (ctx->window)
        gtk_window_set_keep_above(GTK_WINDOW(ctx->window), ctx->keep_above);
}

/* 所有工作区显示（sticky） */
static void on_menu_sticky(GtkCheckMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    ctx->sticky = gtk_check_menu_item_get_active(i);
    if (!ctx->window) return;
    if (ctx->sticky) gtk_window_stick(GTK_WINDOW(ctx->window));
    else gtk_window_unstick(GTK_WINDOW(ctx->window));
}

/* 提示语频率切换 */
static void on_menu_quote_freq(GtkCheckMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx->quotes) return;
    QuotesFreq f = gtk_check_menu_item_get_active(i) ? QUOTES_DAILY : QUOTES_HOURLY;
    quotes_set_freq(ctx->quotes, f);
    quotes_save(ctx->quotes);
    widget_refresh(ctx->window);
}

/* 换一条提示语：把游标往后拨一格，立即可见 */
static void on_menu_quote_next(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx->quotes || !ctx->lab_quote) return;
    quotes_rotate(ctx->quotes);
    char *q = quotes_pick(ctx->quotes);
    if (q && q[0]) {
        gchar *line = g_strdup_printf("“%s”", q);
        gtk_label_set_text(GTK_LABEL(ctx->lab_quote), line);
        g_free(line);
    }
    free(q);
}

/* 打开「提示语管理」图形界面 */
static void on_quote_dlg_changed(void *data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (ctx && ctx->window) widget_refresh(ctx->window);
}

static void on_menu_quote_manage(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->quotes) return;
    if (!ctx->quote_dlg)
        ctx->quote_dlg = quotedlg_create(ctx->quotes, on_quote_dlg_changed, ctx);
    /* 每次打开前重新载入，避免外部改过文件后界面还是旧的 */
    quotedlg_reload(ctx->quote_dlg);
    quotedlg_present(ctx->quote_dlg);
}

/* 打开提示语配置文件（用默认文本编辑器）——保留作高级编辑入口 */
static void on_menu_quote_edit(GtkMenuItem *i, gpointer data) {
    (void)i; (void)data;
    char *path = quotes_default_path();
    gchar *cmd = g_strdup_printf("xdg-open \"%s\"", path);
    g_spawn_command_line_async(cmd, NULL);
    g_free(cmd);
    g_free(path);
}

static void popup_menu(struct WidgetCtx *ctx, GdkEventButton *e) {
    GtkWidget *menu = gtk_menu_new();

    GtkWidget *it = gtk_menu_item_new_with_label("查看详情");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_panel), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    GtkWidget *ck = gtk_check_menu_item_new_with_label("开机自动启动");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ck), autostart_enabled());
    g_signal_connect(ck, "activate", G_CALLBACK(on_menu_autostart), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), ck);

    it = gtk_menu_item_new_with_label("重置到默认位置");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_reset), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    /* -- 窗口行为 -- */
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    GtkWidget *ck2 = gtk_check_menu_item_new_with_label("始终置顶");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ck2), ctx->keep_above);
    g_signal_connect(ck2, "activate", G_CALLBACK(on_menu_keep_above), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), ck2);

    GtkWidget *ck3 = gtk_check_menu_item_new_with_label("所有工作区显示");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ck3), ctx->sticky);
    g_signal_connect(ck3, "activate", G_CALLBACK(on_menu_sticky), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), ck3);

    it = gtk_menu_item_new_with_label("隐藏挂件（托盘可恢复）");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_hide), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    /* -- 提示语 -- */
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    GtkWidget *qsub = gtk_menu_item_new_with_label("提示语");
    GtkWidget *qmenu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(qsub), qmenu);

    GtkWidget *qd = gtk_check_menu_item_new_with_label("每日更新（否则每小时）");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(qd),
        ctx->quotes && quotes_get_freq(ctx->quotes) == QUOTES_DAILY);
    g_signal_connect(qd, "activate", G_CALLBACK(on_menu_quote_freq), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(qmenu), qd);

    GtkWidget *qn = gtk_menu_item_new_with_label("换一条");
    g_signal_connect(qn, "activate", G_CALLBACK(on_menu_quote_next), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(qmenu), qn);

    GtkWidget *qm = gtk_menu_item_new_with_label("管理提示语…");
    g_signal_connect(qm, "activate", G_CALLBACK(on_menu_quote_manage), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(qmenu), qm);

    GtkWidget *qe = gtk_menu_item_new_with_label("编辑语料（quotes.json）");
    g_signal_connect(qe, "activate", G_CALLBACK(on_menu_quote_edit), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(qmenu), qe);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), qsub);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    it = gtk_menu_item_new_with_label("关闭（退出程序）");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_quit), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    gtk_widget_show_all(menu);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), (GdkEvent *)e);
}

static gboolean on_button_press(GtkWidget *w, GdkEventButton *e, gpointer data) {
    (void)data;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(w), "ctx");
    if (!ctx) return FALSE;

    if (e->button == 1) {
        if (e->type == GDK_2BUTTON_PRESS) {
            ctx->dragging = FALSE;
            if (ctx->open_panel) ctx->open_panel(ctx->open_panel_data);
            return TRUE;
        }
        ctx->dragging = TRUE;
        ctx->moved = FALSE;
        ctx->press_root_x = (gint)e->x_root;
        ctx->press_root_y = (gint)e->y_root;
        gtk_window_get_position(GTK_WINDOW(w), &ctx->press_win_x, &ctx->press_win_y);
        return TRUE;
    }
    if (e->button == 3) {
        ctx->dragging = FALSE;
        popup_menu(ctx, e);
        return TRUE;
    }
    return FALSE;
}

static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer data) {
    (void)data;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(w), "ctx");
    if (!ctx || !ctx->dragging) return FALSE;
    if (!(e->state & GDK_BUTTON1_MASK)) { ctx->dragging = FALSE; return FALSE; }

    gint dx = (gint)e->x_root - ctx->press_root_x;
    gint dy = (gint)e->y_root - ctx->press_root_y;
    if (!ctx->moved && (abs(dx) > 3 || abs(dy) > 3)) ctx->moved = TRUE;
    if (ctx->moved)
        gtk_window_move(GTK_WINDOW(w), ctx->press_win_x + dx, ctx->press_win_y + dy);
    return TRUE;
}

static gboolean on_release(GtkWidget *w, GdkEventButton *e, gpointer data) {
    (void)data;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(w), "ctx");
    if (!ctx || e->button != 1) return FALSE;
    if (ctx->dragging && ctx->moved) {
        gint x, y;
        gtk_window_get_position(GTK_WINDOW(w), &x, &y);
        save_position(x, y);
    }
    ctx->dragging = FALSE;
    return TRUE;
}

/* ---------- 创建 ---------- */

/* 窗口销毁时释放提示语上下文（ctx 本身由 g_object_set_data_full 的 g_free 释放） */
static void on_widget_destroy(GtkWidget *w, gpointer data) {
    (void)w;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (ctx && ctx->quote_dlg) {
        quotedlg_destroy((QuoteDlg *)ctx->quote_dlg);
        ctx->quote_dlg = NULL;
    }
    if (ctx && ctx->quotes) { quotes_free(ctx->quotes); ctx->quotes = NULL; }
}

GtkWidget *widget_create(Engine *engine, WidgetOpenPanelFn open_panel, gpointer userdata) {
    /* 启动即清一次改名前遗留的自启动项。不能只挂在 autostart_enabled() 里 ——
     * 那个函数只在右键菜单展开时才跑，用户不点菜单就永远清不到。 */
    drop_legacy_autostart();

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_type_hint(GTK_WINDOW(win), GDK_WINDOW_TYPE_HINT_UTILITY);
    gtk_window_set_decorated(GTK_WINDOW(win), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(win), FALSE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(win), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(win), TRUE);
    gtk_window_set_keep_above(GTK_WINDOW(win), TRUE);
    gtk_window_set_accept_focus(GTK_WINDOW(win), FALSE);

    struct WidgetCtx *ctx = g_new0(struct WidgetCtx, 1);
    ctx->engine = engine;
    ctx->window = win;
    ctx->open_panel = open_panel;
    ctx->open_panel_data = userdata;
    ctx->keep_above = TRUE;   /* 创建时已 set_keep_above(TRUE) */
    ctx->sticky = FALSE;
    ctx->quotes = quotes_new(quotes_default_path());
    g_object_set_data_full(G_OBJECT(win), "ctx", ctx, g_free);

    /* 透明背景 + 圆角（仅在有合成器时启用，否则退回不透明） */
    GdkScreen *screen = gtk_widget_get_screen(win);
    gboolean composited = screen && gdk_screen_is_composited(screen);
    if (composited) {
        GdkVisual *visual = gdk_screen_get_rgba_visual(screen);
        if (visual) {
            gtk_widget_set_visual(win, visual);
            gtk_widget_set_app_paintable(win, TRUE);
        } else {
            composited = FALSE;
        }
    }

    GtkWidget *frame = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(frame, "widget");
    gtk_container_add(GTK_CONTAINER(win), frame);

    /* 左侧藏红竖条（用 GtkBox 才能吃到 CSS 背景） */
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(bar, "accent");
    gtk_widget_set_size_request(bar, 3, -1);
    gtk_box_pack_start(GTK_BOX(frame), bar, FALSE, FALSE, 0);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_name(box, "inner");
    gtk_box_pack_start(GTK_BOX(frame), box, TRUE, TRUE, 0);

    ctx->lab_solar = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_solar, "wsolar");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_solar), 0.0);
    gtk_box_pack_start(GTK_BOX(box), ctx->lab_solar, FALSE, FALSE, 0);

    ctx->lab_lunar = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_lunar, "wlunar");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_lunar), 0.0);
    gtk_box_pack_start(GTK_BOX(box), ctx->lab_lunar, FALSE, FALSE, 0);

    ctx->lab_tibetan = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_tibetan, "wtibetan");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_tibetan), 0.0);
    gtk_box_pack_start(GTK_BOX(box), ctx->lab_tibetan, FALSE, FALSE, 0);

    ctx->sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_name(ctx->sep, "wsep");
    gtk_box_pack_start(GTK_BOX(box), ctx->sep, FALSE, FALSE, 2);

    ctx->lab_fest = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_fest, "wfest");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_fest), 0.0);
    gtk_label_set_ellipsize(GTK_LABEL(ctx->lab_fest), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(ctx->lab_fest), 22);
    gtk_box_pack_start(GTK_BOX(box), ctx->lab_fest, FALSE, FALSE, 0);

    /* 提示语：分隔线 + 一行小字 */
    ctx->quote_sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_name(ctx->quote_sep, "wsep");
    gtk_box_pack_start(GTK_BOX(box), ctx->quote_sep, FALSE, FALSE, 2);

    ctx->lab_quote = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_quote, "wquote");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_quote), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(ctx->lab_quote), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(ctx->lab_quote), 26);
    gtk_box_pack_start(GTK_BOX(box), ctx->lab_quote, FALSE, FALSE, 0);

    const char *bg = composited ? "rgba(251,248,242,0.94)" : "#fbf8f2";
    gchar *css_text = g_strdup_printf(
        "#widget { background: %s; border: 1px solid rgba(214,200,176,0.9);"
        "  border-radius: 10px;"
        "  box-shadow: 0 3px 14px rgba(60,45,25,0.16); }\n"
        "#inner { padding: 9px 13px 9px 10px; }\n"
        "#accent { background: #a63a2b; border-radius: 2px; }\n"
        "#widget label, #widget #wsep { font-family: 'Noto Serif CJK SC', serif; }\n"
        "#wsolar { color: #37312a; font-size: 13px; font-weight: bold; }\n"
        "#wlunar { color: #a63a2b; font-size: 12px; }\n"
        "#wtibetan { color: #2f5d84; font-size: 12px; }\n"
        "#wsep { background: rgba(160,148,128,0.35); min-height: 1px; }\n"
        "#wfest { color: #9a6b12; font-size: 11px; padding-top: 1px; }\n"
        "#wfestnear { color: #a89070; font-size: 11px; padding-top: 1px; }\n"
        "#wquote { color: #8a7f6f; font-size: 10.5px; font-style: italic;"
        "  padding-top: 2px; }\n",
        bg);
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, css_text, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    g_object_unref(css);
    g_free(css_text);

    gtk_widget_add_events(win,
        GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK);
    g_signal_connect(win, "button-press-event", G_CALLBACK(on_button_press), NULL);
    g_signal_connect(win, "button-release-event", G_CALLBACK(on_release), NULL);
    g_signal_connect(win, "motion-notify-event", G_CALLBACK(on_motion), NULL);
    g_signal_connect(win, "destroy", G_CALLBACK(on_widget_destroy), ctx);

    widget_refresh(win);
    return win;
}
