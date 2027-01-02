/* tray.c —— 藏汉双历（农历 + 藏历 + 节日提醒）桌面常驻程序
 *
 * 三条并行的呈现路径，互为备份：
 *   1) 主窗口（mainwin.c）：完整月历 + 当日详情 + 节日管理，程序的主入口。
 *   2) 桌面浮窗（widget.c）：无边框小条常驻屏幕角，任何 Linux 桌面都能显示。
 *   3) 系统托盘（AppIndicator / SNI）：桌面若有 StatusNotifier host
 *      （KDE、XFCE+appindicator 插件、GNOME 扩展等）则同时出现。
 *
 * 三者共享同一个 Engine，任一入口的修改都会即时反映到别处。
 *
 * 启动行为：
 *   默认只在托盘/挂件驻留，不弹主窗口；带 --show 时直接打开主界面。
 *
 * 单实例：用 GtkApplication 的应用 ID 保证。第二次启动不会起第二份程序，
 * 而是把已运行实例的主窗口唤到前台。
 *
 * 历法数据来自 engine.c（Duktape 嵌入运行原有 JS 引擎），单文件二进制无外部依赖。
 */
#include "engine.h"
#include "mainwin.h"
#include "widget.h"
#include "json.h"
#include "jieqi.h"
#include "memodlg.h"
#include <gtk/gtk.h>
#include <gio/gio.h>
#include <libayatana-appindicator/app-indicator.h>
#include <libnotify/notify.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* 系统级数据目录，可在编译时用 -DDATADIR=... 覆盖 */
#ifndef DATADIR
#define DATADIR "/usr/local/share"
#endif

#define APP_ID "org.luntib.Luntib"

static Engine *g_engine = NULL;
static AppIndicator *g_indicator = NULL;
static MainWin *g_mainwin = NULL;
static GtkWidget *g_widget = NULL;
static GtkWidget *g_widget_item = NULL;   /* 托盘「显示桌面浮窗」勾选菜单项 */
static char g_last_day[32] = "";
static JieqiModel *g_jieqi = NULL;
static int  g_last_hour = -1;   /* 提示语按小时更新用 */
static gboolean g_want_mainwin = FALSE;   /* 本次启动是否要立刻开主界面 */
static gboolean g_first_activate = TRUE;  /* 是否还没处理过首次 activate */
static gboolean g_want_widget_near = FALSE; /* 由 Panel 插件传来的贴靠请求 */
static int g_near_rect[5] = { 0, 0, 0, 0, 0 }; /* px,py,pw,ph,side */
static gboolean g_panel_managed = FALSE;   /* Panel 插件已接管浮窗（click_action==1 按需显示） */
static gboolean g_widget_shown_by_panel = FALSE; /* 当前浮窗是否由 Panel 左键弹出 */

/* 提醒状态：每个节日当天记录"首次提醒时间"与"上次提醒时间"，跨天清零。
 * 用固定上限数组即可（节日数量有限），避免引入哈希表复杂度。 */
#define REMMEM_MAX 128
typedef struct {
    char id[64];
    char day[32];
    int first_min;     /* 当天首次提醒的分钟数（0-1439），-1 表示未提醒 */
    int last_min;      /* 上次提醒的分钟数 */
} RemState;
static RemState g_rem[REMMEM_MAX];
static int g_rem_n = 0;

/* ---------- 配置目录 ---------- */

/* 从旧名字的目录里继承数据。
 *
 * 项目原名 lunar-tray，配置文件都在 ~/.config/lunar-tray/ 下，其中
 * store.json 存的是用户自己添加的节日 —— 那是唯一无法重建的东西。
 * 改名若不做迁移，用户升级一次就等于被打回出厂状态，且没有任何提示。
 *
 * 只搬不删：旧目录原样留着，万一新版本出问题还能退回旧版；用户确认
 * 无误后自己删掉即可。搬完的东西不会在新目录里被覆盖（只在目标不存在
 * 时才复制），所以反复启动也是幂等的。
 *
 * 这项迁移是为上一次改名准备的，之后可以删掉。 */
static void migrate_legacy_config(const char *new_dir) {
    const char *names[] = { "store.json", "widget.pos", "view.json", NULL };
    gchar *old_dir = g_build_filename(g_get_user_config_dir(), "lunar-tray", NULL);

    if (g_file_test(old_dir, G_FILE_TEST_IS_DIR)) {
        for (int i = 0; names[i]; i++) {
            gchar *src = g_build_filename(old_dir, names[i], NULL);
            gchar *dst = g_build_filename(new_dir, names[i], NULL);
            /* 新目录已有就不动，避免把用户在改名后改过的设置又盖回去 */
            if (g_file_test(src, G_FILE_TEST_EXISTS) && !g_file_test(dst, G_FILE_TEST_EXISTS)) {
                gchar *data = NULL;
                gsize len = 0;
                if (g_file_get_contents(src, &data, &len, NULL))
                    g_file_set_contents(dst, data, (gssize)len, NULL);
                g_free(data);
            }
            g_free(src);
            g_free(dst);
        }
    }
    g_free(old_dir);
}

static gchar *config_dir(void) {
    gchar *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    migrate_legacy_config(dir);
    return dir;
}

/* ---------- 主窗口 ---------- */

static gboolean fire_notification(const char *title, const char *body);

/* 主窗口的提醒预览请求转发到桌面通知（与真正触发提醒走同一套 libnotify） */
static void on_mainwin_notify(const char *title, const char *body, void *data) {
    (void)data;
    fire_notification(title, body);
}

/* 浮窗的「昨日未完成待办」提醒转发到桌面通知 */
static gboolean on_widget_notify(const char *title, const char *body, void *data) {
    (void)data;
    return fire_notification(title, body);
}

static void ensure_mainwin(void) {
    if (!g_mainwin) {
        g_mainwin = mainwin_create(g_engine);
        mainwin_set_notify_cb(g_mainwin, on_mainwin_notify, NULL);
    }
}

static void open_mainwin(void) {
    ensure_mainwin();
    mainwin_show(g_mainwin);
}

static void open_festivals(void) {
    ensure_mainwin();
    mainwin_show(g_mainwin);
    mainwin_open_festivals(g_mainwin);
}

static void open_widget_cfg(gpointer data) {
    (void)data;
    ensure_mainwin();
    mainwin_open_widget_cfg(g_mainwin);
}

/* 挂件双击 / 右键"查看详情"都开主窗口 */
static void widget_open_cb(gpointer user_data) {
    (void)user_data;
    open_mainwin();
}

static void on_widget_visibility(gboolean visible, gpointer data);

/* ---------- D-Bus 服务（供 XFCE Panel 插件调用） ----------
 * GtkApplication 已经占用 org.luntib.Luntib 总线名，在同一个连接上注册
 * /org/luntib/Luntib 对象即可，无需再起一份服务或额外的总线名。
 * Panel 插件是 xfce4-panel 进程内加载的 .so，通过这里唤醒主界面或把
 * 浮窗贴到 Panel 旁边；主程序没运行时插件会回退到命令行启动。 */
static const char *dbus_introspection =
    "<node>"
    "  <interface name=\"org.luntib.Luntib\">"
    "    <method name=\"ShowMain\"/>"
    "    <method name=\"OpenWidgetConfig\"/>"
    "    <method name=\"ShowWidgetNear\">"
    "      <arg name=\"px\" type=\"i\" direction=\"in\"/>"
    "      <arg name=\"py\" type=\"i\" direction=\"in\"/>"
    "      <arg name=\"pw\" type=\"i\" direction=\"in\"/>"
    "      <arg name=\"ph\" type=\"i\" direction=\"in\"/>"
    "      <arg name=\"side\" type=\"i\" direction=\"in\"/>"
    "    </method>"
    "    <method name=\"PanelAttached\">"
    "      <arg name=\"managed\" type=\"b\" direction=\"in\"/>"
    "    </method>"
    "  </interface>"
    "</node>";

static void dbus_method_call(GDBusConnection *conn, const gchar *sender,
                             const gchar *path, const gchar *iface,
                             const gchar *method, GVariant *params,
                             GDBusMethodInvocation *invocation, gpointer data) {
    (void)conn; (void)sender; (void)path; (void)iface; (void)data;
    if (g_strcmp0(method, "ShowMain") == 0) {
        open_mainwin();
        g_dbus_method_invocation_return_value(invocation, NULL);
    } else if (g_strcmp0(method, "OpenWidgetConfig") == 0) {
        open_widget_cfg(NULL);
        g_dbus_method_invocation_return_value(invocation, NULL);
    } else if (g_strcmp0(method, "ShowWidgetNear") == 0) {
        gint px = 0, py = 0, pw = 0, ph = 0, side = 0;
        g_variant_get(params, "(iiiii)", &px, &py, &pw, &ph, &side);
        g_panel_managed = TRUE;
        widget_set_managed_mode(TRUE);
        /* 浮窗始终只有 g_widget 这一个实例：若它已是「由 Panel 弹出」的状态，
         * 再次左键点击 Panel 就收起，实现「平时不显示、点开、再点收」；
         * 否则把它贴到 Panel 旁显示（含从托盘手动恢复常驻后首次点 Panel 的情形）。 */
        if (g_widget && g_widget_shown_by_panel &&
            gtk_widget_get_visible(g_widget)) {
            widget_hide(g_widget);
            g_widget_shown_by_panel = FALSE;
        } else {
            widget_set_show_near(px, py, pw, ph, side);
            widget_show(g_widget);
            g_widget_shown_by_panel = TRUE;
        }
        g_dbus_method_invocation_return_value(invocation, NULL);
    } else if (g_strcmp0(method, "PanelAttached") == 0) {
        gboolean managed = FALSE;
        g_variant_get(params, "(b)", &managed);
        g_panel_managed = managed;
        g_widget_shown_by_panel = FALSE;
        /* 面板插件接管/释放浮窗：统一走单一模式入口（写 click_action、
         * 冻结/恢复常驻位置、显隐浮窗并同步托盘勾选），避免多份状态不同步。 */
        widget_set_panel_mode(managed);
        on_widget_visibility(!managed, NULL);
        g_dbus_method_invocation_return_value(invocation, NULL);
    } else {
        g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR,
            G_DBUS_ERROR_UNKNOWN_METHOD, "Unknown method: %s", method);
    }
}

static const GDBusInterfaceVTable dbus_vtable = {
    dbus_method_call, NULL, NULL, { NULL }
};

static void setup_dbus_service(GApplication *app) {
    GDBusConnection *conn = g_application_get_dbus_connection(app);
    if (!conn) {
        g_warning("无法取得 D-Bus 连接，Panel 插件将无法唤醒本程序");
        return;
    }
    GError *err = NULL;
    GDBusNodeInfo *info = g_dbus_node_info_new_for_xml(dbus_introspection, &err);
    if (!info) {
        g_warning("D-Bus 接口描述解析失败: %s", err ? err->message : "");
        g_clear_error(&err);
        return;
    }
    g_dbus_connection_register_object(conn, "/org/luntib/Luntib",
        info->interfaces[0], &dbus_vtable, NULL, NULL, &err);
    if (err) {
        g_warning("D-Bus 对象注册失败: %s", err->message);
        g_clear_error(&err);
    }
    g_dbus_node_info_unref(info);
}

/* ---------- 定时刷新 ---------- */

static void refresh_tooltip(void) {
    if (!g_engine || !g_indicator) return;
    char *tip = engine_tooltip_text(g_engine);
    if (!tip) return;
    /* 第一行作标题，其余作正文，托盘 tooltip 显示更清楚。
     * tooltip_full 只在新版 libayatana-appindicator 提供；旧版（如 Debian
     * bookworm 0.5.94）只有 set_label，回退显示首行文本。 */
    char *nl = strchr(tip, '\n');
#ifdef HAVE_TOOLTIP_FULL
    if (nl) {
        *nl = '\0';
        app_indicator_set_tooltip_full(g_indicator, "藏汉双历", tip, nl + 1);
    } else {
        app_indicator_set_tooltip_full(g_indicator, "藏汉双历", tip, "");
    }
#else
    if (nl) *nl = '\0';
    app_indicator_set_label(g_indicator, tip, "藏汉双历");
#endif
    free(tip);
}

static void refresh_everything(void) {
    refresh_tooltip();
    if (g_widget) widget_refresh(g_widget);
    if (g_mainwin) mainwin_refresh(g_mainwin);
}

/* 每 30 秒检查一次是否跨天 */
static gboolean check_day_change(gpointer data) {
    (void)data;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char today[32];
    snprintf(today, sizeof(today), "%04d-%02d-%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    if (strcmp(today, g_last_day) != 0) {
        snprintf(g_last_day, sizeof(g_last_day), "%s", today);
        g_last_hour = tm.tm_hour;
        refresh_everything();
    } else if (tm.tm_hour != g_last_hour) {
        /* 跨小时：提示语按小时更新时需要在整点换一条。
         * 只刷新挂件文字，不动主界面的月份数据。 */
        g_last_hour = tm.tm_hour;
        if (g_widget) widget_refresh(g_widget);
    }
    return G_SOURCE_CONTINUE;
}

/* ---------- 托盘菜单 ---------- */

static void on_menu_main(GtkMenuItem *item, gpointer data) {
    (void)item; (void)data;
    open_mainwin();
}

static void on_menu_festivals(GtkMenuItem *item, gpointer data) {
    (void)item; (void)data;
    open_festivals();
}

static void on_menu_todos(GtkMenuItem *item, gpointer data) {
    (void)item; (void)data;
    ensure_mainwin();
    mainwin_show(g_mainwin);
    mainwin_open_todos(g_mainwin, NULL, TRUE);
}

static void on_menu_memos(GtkMenuItem *item, gpointer data) {
    (void)item; (void)data;
    memodlg_open_global(FALSE);
}

static void on_menu_refresh(GtkMenuItem *item, gpointer data) {
    (void)item; (void)data;
    refresh_everything();
}

static void on_menu_widget(GtkCheckMenuItem *item, gpointer data);

/* 浮窗显隐变化（浮窗右键「隐藏浮窗」/ 托盘恢复）统一同步菜单勾选 */
static void on_widget_visibility(gboolean visible, gpointer data) {
    (void)data;
    if (!g_widget_item) return;
    g_signal_handlers_block_by_func(g_widget_item, on_menu_widget, NULL);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(g_widget_item), visible);
    g_signal_handlers_unblock_by_func(g_widget_item, on_menu_widget, NULL);
}

static void on_menu_widget(GtkCheckMenuItem *item, gpointer data) {
    (void)data;
    if (!g_widget) return;
    /* 托盘「显示桌面浮窗」勾选＝桌面浮窗（常驻显示），
     * 取消＝面板挂靠（隐藏浮窗、由面板左键按需弹出）；统一走单一模式入口。 */
    g_widget_shown_by_panel = FALSE;
    gboolean show_desktop = gtk_check_menu_item_get_active(item);
    g_panel_managed = !show_desktop;
    widget_set_panel_mode(!show_desktop);
}

static void on_quit(GtkMenuItem *item, gpointer data) {
    (void)item;
    GApplication *app = (GApplication *)data;
    g_application_quit(app);
}

/* 浮窗右键「关闭（退出程序）」走同一条退出路径 —— 之前浮窗用
 * gtk_main_quit()，但 GtkApplication 持有 hold，主循环不会结束。 */
static void widget_quit_cb(gpointer data) {
    g_application_quit((GApplication *)data);
}

static GtkWidget *build_menu(GApplication *app) {
    GtkWidget *menu = gtk_menu_new();

    GtkWidget *item = gtk_menu_item_new_with_label("打开主界面");
    gtk_widget_set_name(item, "bolditem");
    g_signal_connect(item, "activate", G_CALLBACK(on_menu_main), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);

    item = gtk_menu_item_new_with_label("节日管理");
    g_signal_connect(item, "activate", G_CALLBACK(on_menu_festivals), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);

    item = gtk_menu_item_new_with_label("待办事项");
    g_signal_connect(item, "activate", G_CALLBACK(on_menu_todos), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);

    item = gtk_menu_item_new_with_label("备忘录");
    g_signal_connect(item, "activate", G_CALLBACK(on_menu_memos), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);

    item = gtk_menu_item_new_with_label("浮窗配置…");
    g_signal_connect_swapped(item, "activate", G_CALLBACK(open_widget_cfg), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    g_widget_item = gtk_check_menu_item_new_with_label("显示桌面浮窗");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(g_widget_item),
                                   g_widget && gtk_widget_get_visible(g_widget));
    g_signal_connect(g_widget_item, "toggled", G_CALLBACK(on_menu_widget), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), g_widget_item);

    item = gtk_menu_item_new_with_label("立即刷新");
    g_signal_connect(item, "activate", G_CALLBACK(on_menu_refresh), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    item = gtk_menu_item_new_with_label("退出");
    g_signal_connect(item, "activate", G_CALLBACK(on_quit), app);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);

    gtk_widget_show_all(menu);
    return menu;
}

/* ---------- 图标 ---------- */

/* 整个 libayatana-appindicator3 的所有 API 都被上游标为 deprecated ——
 * 它推荐改用 libayatana-appindicator-glib，但截至现在主流发行版（含 Arch、
 * Debian、Ubuntu 24.04）仍只打包旧版，为保兼容只能继续用。
 * 这里只针对本文件这一段做局部抑制，其他警告照常报。 */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

/* 在图标目录里按优先级找一个 PNG 文件，返回绝对路径（找不到返回 NULL）。
 * 用于托盘宿主不支持按主题名查找时退回「绝对路径式」图标名。 */
static gchar *find_icon_file(const char *icon_path) {
    static const char *rels[] = {
        "hicolor/48x48/apps/luntib.png",
        "hicolor/32x32/apps/luntib.png",
        "hicolor/22x22/apps/luntib.png",
    };
    for (size_t i = 0; i < G_N_ELEMENTS(rels); i++) {
        gchar *p = g_build_filename(icon_path, rels[i], NULL);
        if (g_file_test(p, G_FILE_TEST_IS_REGULAR)) return p;
        g_free(p);
    }
    return NULL;
}

static AppIndicator *indicator_create(const char *id, const char *icon_path,
                                      GtkWidget *menu, const char *title) {
    /* 用 app_indicator_new + 把图标目录挂进 GtkIconTheme，效果等同于已被
     * 弃用的 app_indicator_new_with_path（后者内部就是干这件事）。 */
    GtkIconTheme *theme = gtk_icon_theme_get_default();
    gtk_icon_theme_append_search_path(theme, icon_path);

    AppIndicator *ind = app_indicator_new(
        id, "luntib", APP_INDICATOR_CATEGORY_APPLICATION_STATUS);
    if (!ind) return NULL;
    app_indicator_set_status(ind, APP_INDICATOR_STATUS_ACTIVE);
    app_indicator_set_title(ind, title);

    /* 关键：把图标目录通过 IconThemePath 属性告诉 SNI 面板。
     *
     * 托盘宿主（面板）是**另一个进程**，它读不到本进程 GtkIconTheme 里
     * append_search_path 追加的路径。之前只做了上面那句 append，面板侧
     * 按 "luntib" 找不到图标，于是画出来是空白。set_icon_theme_path 会把
     * 目录写进 StatusNotifierItem 的 IconThemePath，宿主据此去找
     * hicolor/<size>/apps/luntib.png。 */
    app_indicator_set_icon_theme_path(ind, icon_path);

    if (gtk_icon_theme_has_icon(theme, "luntib")) {
        app_indicator_set_icon_full(ind, "luntib", title);
    } else {
        /* 主题里确实查不到（例如素材没装全）。退回绝对路径式图标名，
         * 至少 KDE 等支持 "IconName 以 / 开头" 的宿主还能正常显示。 */
        gchar *abs = find_icon_file(icon_path);
        if (abs) {
            app_indicator_set_icon_full(ind, abs, title);
            g_free(abs);
        } else {
            app_indicator_set_icon_full(ind, "luntib", title);
            fprintf(stderr, "图标主题里没有 luntib，也没找到 PNG 文件（%s），"
                            "托盘图标会是空白\n", icon_path);
        }
    }
    app_indicator_set_menu(ind, GTK_MENU(menu));
    return ind;
}

#pragma GCC diagnostic pop

static gchar *find_icon_theme_path(void) {
    /* 依次尝试：源码树内 / 安装到用户目录 / 安装到系统目录 */
    gchar *exe = g_file_read_link("/proc/self/exe", NULL);
    gchar *exedir = exe ? g_path_get_dirname(exe) : g_strdup(g_get_current_dir());

    const gchar *cands[] = {
        "assets/icons",                          /* 源码树或便携布局 */
        "../share/luntib/icons",             /* ~/.local/bin/../share/... */
    };
    gchar *found = NULL;

    for (size_t i = 0; i < G_N_ELEMENTS(cands); i++) {
        gchar *p = g_build_filename(exedir, cands[i], NULL);
        gchar *canon = g_canonicalize_filename(p, NULL);
        g_free(p);
        if (g_file_test(canon, G_FILE_TEST_IS_DIR)) { found = canon; break; }
        g_free(canon);
    }

    if (!found) {
        gchar *cwd = g_build_filename(g_get_current_dir(), "assets", "icons", NULL);
        if (g_file_test(cwd, G_FILE_TEST_IS_DIR)) found = cwd;
        else g_free(cwd);
    }
    if (!found) {
        gchar *sys = g_build_filename(DATADIR, "luntib", "icons", NULL);
        if (g_file_test(sys, G_FILE_TEST_IS_DIR)) found = sys;
        else g_free(sys);
    }

    g_free(exedir);
    if (exe) g_free(exe);
    return found;
}

/* ---------- 噪音抑制 ---------- */

/* 终端里刷屏的两条信息都不是本程序的缺陷，而是依赖与桌面主题环境的问题：
 *
 *   1) "libayatana-appindicator is deprecated. Please use ...-glib"
 *      该库每次初始化都打印。上游确认这是遗留提醒、非错误，而主流发行版
 *      （Arch / Debian / Ubuntu 24.04）至今只打包旧版，没有 glib 版可用。
 *
 *   2) "Theme directory apps@2x/22 of theme Ramble-light has no size field"
 *      用户安装的图标主题 index.theme 缺 Size 字段，GTK 每次加载都抱怨一遍。
 *      这属于用户主题文件的问题，不该由本程序去改。
 *
 * 做法：安装一个日志 writer，只丢弃这两条明确已知的噪音，其余全部原样
 * 交给 GLib 默认 writer。这样既清掉刷屏，又不会掩盖任何真实报错 ——
 * 比如 CSS 解析失败、找不到图标之类，仍然会照常显示。 */
static gboolean is_known_noise(const char *domain, const char *msg) {
    if (!msg) return FALSE;
    if (domain && g_str_has_prefix(domain, "Gtk") &&
        strstr(msg, "has no size field"))
        return TRUE;
    if (domain && strstr(domain, "appindicator") &&
        strstr(msg, "is deprecated"))
        return TRUE;
    return FALSE;
}

static GLogWriterOutput log_writer(GLogLevelFlags level,
                                   const GLogField *fields, gsize n,
                                   gpointer user_data) {
    (void)user_data;
    const char *domain = NULL, *msg = NULL;
    for (gsize i = 0; i < n; i++) {
        if (g_strcmp0(fields[i].key, "GLIB_DOMAIN") == 0)
            domain = (const char *)fields[i].value;
        else if (g_strcmp0(fields[i].key, "MESSAGE") == 0)
            msg = (const char *)fields[i].value;
    }
    if (is_known_noise(domain, msg)) return G_LOG_WRITER_HANDLED;
    return g_log_writer_default(level, fields, n, NULL);
}

static void quiet_noisy_libraries(void) {
    /* 只在用户没有显式指定日志级别时接管，避免干扰排障 */
    if (g_getenv("G_MESSAGES_DEBUG")) return;
    g_log_set_writer_func(log_writer, NULL, NULL);
}

/* ---------- 节日提醒 ---------- */

static RemState *rem_find(const char *id, const char *today) {
    for (int i = 0; i < g_rem_n; i++) {
        if (strcmp(g_rem[i].id, id) == 0) {
            /* 跨天则状态作废，重新开始 */
            if (strcmp(g_rem[i].day, today) != 0) {
                snprintf(g_rem[i].day, sizeof(g_rem[i].day), "%s", today);
                g_rem[i].first_min = -1;
                g_rem[i].last_min = -1;
            }
            return &g_rem[i];
        }
    }
    if (g_rem_n >= REMMEM_MAX) return NULL;
    RemState *r = &g_rem[g_rem_n++];
    snprintf(r->id, sizeof(r->id), "%s", id);
    snprintf(r->day, sizeof(r->day), "%s", today);
    r->first_min = -1;
    r->last_min = -1;
    return r;
}

/* 解析 "HH:MM" 为分钟数；非法返回默认 480（08:00） */
static int parse_hhmm(const char *s) {
    int h = 8, m = 0;
    if (sscanf(s ? s : "", "%d:%d", &h, &m) == 2 && h >= 0 && h <= 23 && m >= 0 && m <= 59)
        return h * 60 + m;
    return 480;
}

/* 点击通知上的「确认」：关闭该通知 */
static void on_notify_action(NotifyNotification *n, char *action, gpointer data) {
    (void)action;
    (void)data;
    notify_notification_close(n, NULL);
}

/* 通知关闭（点确认/关闭按钮/通知服务移除）后释放引用 */
static void on_notify_closed(NotifyNotification *n, gpointer data) {
    (void)data;
    g_object_unref(n);
}

/* 发送一条桌面通知。返回 FALSE 表示"根本没送出去、可以稍后重试"
 * （目前只有 libnotify 尚未初始化这一种情况）；返回 TRUE 表示已交给
 * 通知服务，之后 show 失败（比如没装通知守护进程）也不重试。
 *
 * 注意：libnotify 的 notify_notification_show() 在未 notify_init() 时会
 * 直接 Bail out! 让整个进程 SIGABRT，所以这里必须先守卫。 */
static gboolean fire_notification(const char *title, const char *body) {
    if (!notify_is_initted()) {
        g_debug("libnotify 尚未初始化，跳过通知：%s", title ? title : "");
        return FALSE;
    }
    NotifyNotification *n = notify_notification_new(title, body, "luntib");
    if (!n) return FALSE;
    /* 节日提醒需用户确认后才消失：永不自动超时，并使用紧急级别让
     * xfce4-notifyd 等通知服务保持在桌面不自动收起；点击「确认」或
     * 通知自身的关闭按钮即关闭。 */
    notify_notification_set_timeout(n, NOTIFY_EXPIRES_NEVER);
    notify_notification_set_urgency(n, NOTIFY_URGENCY_CRITICAL);
    notify_notification_add_action(n, "confirm", "确认",
                                   on_notify_action, NULL, NULL);
    g_signal_connect(n, "closed", G_CALLBACK(on_notify_closed), NULL);
    GError *err = NULL;
    if (!notify_notification_show(n, &err)) {
        if (err) { g_debug("通知发送失败: %s", err->message); g_error_free(err); }
        g_object_unref(n);
    }
    return TRUE;
}

/* 每分钟检查一次到期的节日提醒 */
static gboolean check_reminders(gpointer data) {
    (void)data;
    if (!g_engine || !notify_is_initted()) return G_SOURCE_CONTINUE;

    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    int cur_min = tm.tm_hour * 60 + tm.tm_min;
    char today[32];
    snprintf(today, sizeof(today), "%04d-%02d-%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);

    char *js = engine_due_reminders_json(g_engine);
    Json *root = json_parse(js, NULL, 0);
    free(js);
    if (!root) return G_SOURCE_CONTINUE;

    int jieqi_fired = 0;
    for (int i = 0; i < json_len(root); i++) {
        const Json *it = json_at(root, i);
        if (!it) continue;
        const char *id = json_get_str(it, "id");
        const char *name = json_get_str(it, "name");
        const char *cal = json_get_str(it, "calendar");
        int is_jieqi = (cal && strcmp(cal, "jieqi") == 0);
        int due = parse_hhmm(json_get_str(it, "remindTime"));
        int repeat = json_get_bool(it, "repeat") ? 1 : 0;
        int rmin = json_get_int(it, "repeatMin");
        if (rmin < 1) rmin = 30;

        RemState *st = rem_find(id, today);
        if (!st) continue;

        /* 未到提醒时刻 */
        if (cur_min < due) continue;

        int should_fire = 0;
        if (st->first_min < 0) {
            /* 首次：过了时刻就提醒一次（补发当天错过的） */
            should_fire = 1;
        } else if (repeat && cur_min - st->last_min >= rmin) {
            should_fire = 1;
        }
        if (!should_fire) continue;

        const char *custom = json_get_str(it, "remindMsg");
        gchar *body;
        if (custom && custom[0])
            body = g_strdup(custom);
        else if (is_jieqi)
            body = g_strdup_printf("今天是二十四节气：%s", name);
        else
            body = g_strdup_printf("今天是 %s", name);
        fire_notification(is_jieqi ? "藏汉双历 · 节气提醒" : "藏汉双历 · 节日提醒", body);
        g_free(body);
        if (is_jieqi) jieqi_fired = 1;

        st->first_min = (st->first_min < 0) ? cur_min : st->first_min;
        st->last_min = cur_min;
    }
    json_free(root);

    /* 兼容旧版 jieqi.json 的「节气桌面提醒」总开关：节气现已并入内置节日管理，
     * 可在每个节气上单独配置提醒（calendar=='jieqi'，走上面的统一流程）。
     * 若用户仍开着旧开关且当天没有节气规则触发，则按旧时刻补发一次，
     * 与已触发的节气规则不重复提醒。 */
    const JieqiCfg *jc = jieqi_get(g_jieqi);
    if (!jieqi_fired && jc && jc->remind) {
        char *panel = engine_panel_json(g_engine);
        Json *pj = json_parse(panel, NULL, 0);
        const char *jq = pj ? json_get_str(pj, "jieQi") : "";
        if (jq[0] && cur_min >= parse_hhmm(jc->remind_time)) {
            RemState *st = rem_find("jieqi", today);
            if (st && st->first_min < 0) {
                gchar *body = g_strdup_printf("今天是二十四节气：%s", jq);
                fire_notification("藏汉双历 · 节气提醒", body);
                g_free(body);
                st->first_min = cur_min;
                st->last_min = cur_min;
            }
        }
        if (pj) json_free(pj);
        free(panel);
    }
    return G_SOURCE_CONTINUE;
}

/* ---------- 应用生命周期 ---------- */

static void on_startup(GApplication *app, gpointer data) {
    (void)data;

    /* 关键：显式 hold 住应用。
     *
     * GtkApplication 在"没有任何窗口"时会自动退出主循环 —— 而本程序的挂件
     * 是 GDK_WINDOW_TYPE_HINT_UTILITY + 不进任务栏的浮动窗口，从未通过
     * gtk_application_add_window() 注册给 app，于是 startup/activate 一结束，
     * run() 立刻返回、进程静默退出：托盘图标一闪而过，D-Bus 名字也随之释放，
     * 第二次启动又被当成主实例（表现为重复打印启动横幅）。
     *
     * 这里之所以用 hold 而不是 add_window，是因为挂件可以被菜单隐藏；若走
     * add_window，窗口隐藏就等于"没有窗口"，应用照样会被杀掉。hold 让常驻
     * 语义与窗口可见性彻底解耦。release 放在 on_shutdown 里配对。 */
    g_application_hold(app);
    setup_dbus_service(app);

    /* 菜单里"打开主界面"用加粗，视觉上突出主入口 */
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,
        "menuitem#bolditem label { font-weight: bold; }\n", -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    gchar *dir = config_dir();
    g_engine = engine_new(dir);
    g_free(dir);
    if (!g_engine) {
        fprintf(stderr, "历法引擎初始化失败\n");
        g_application_quit(app);
        return;
    }

    /* 挂件与主窗口共享同一个引擎与节气配置 */
    g_jieqi = jieqi_new(NULL);
    g_widget = widget_create(g_engine, widget_open_cb, NULL);
    /* 浮窗右键退出 → 退出整个 GtkApplication */
    widget_set_quit_cb(widget_quit_cb, app);
    /* 浮窗显隐与托盘菜单「显示桌面浮窗」双向同步 */
    widget_set_visibility_cb(on_widget_visibility, NULL);
    /* 浮窗右键「浮窗配置…」复用主窗的独立配置页 */
    widget_set_open_cfg_cb((WidgetOpenPanelFn)open_widget_cfg, NULL);
    /* 待办提醒走与节日提醒相同的桌面通知通道 */
    widget_set_notify_cb(g_widget, on_widget_notify, NULL);

    /* 托盘图标（可选；没有 SNI host 时仅提示，不影响主窗口与挂件） */
    gchar *icon_path = find_icon_theme_path();
    if (icon_path) {
        /* 用固定的 id：StatusNotifierItem 以 id 去重，单实例已由 GApplication
         * 保证，固定 id 可避免上次异常退出残留的图标变成"幽灵"重复项。 */
        g_indicator = indicator_create("luntib", icon_path, build_menu(app), "藏汉双历");
        g_free(icon_path);
    } else {
        fprintf(stderr, "未找到图标目录 assets/icons，跳过托盘图标\n");
    }

    /* 通知：初始化 libnotify 并每分钟检查一次到期的节日提醒。
     * 必须放在任何 widget_refresh 之前 —— widget_show() / refresh_everything()
     * 都会触发 widget_refresh → maybe_notify_overdue → fire_notification，
     * 若那时还没 notify_init，libnotify 会直接 Bail out! 让进程 SIGABRT。
     * 没有通知守护进程时 notify_init 仍会成功，只是 show 静默失败，不影响主程序。 */
    if (notify_init("luntib")) {
        check_reminders(NULL);
        g_timeout_add_seconds(60, check_reminders, NULL);
    } else {
        g_debug("libnotify 初始化失败，节日桌面提醒不可用");
    }

    /* 由 Panel 插件带 --widget-near= 启动时，先登记贴靠请求，下面的
     * widget_show() 会消费它并把浮窗放到 Panel 旁边 */
    if (g_want_widget_near) {
        widget_set_show_near(g_near_rect[0], g_near_rect[1], g_near_rect[2],
                             g_near_rect[3], g_near_rect[4]);
        g_widget_shown_by_panel = TRUE;
    }

    /* 显示方式为「面板挂靠」时，浮窗平时隐藏，
     * 由面板左键按需弹出，不与面板滚动内容重复展示；
     * 用户仍可从托盘「显示桌面浮窗」手动恢复常驻。 */
    widget_set_managed_mode(g_panel_managed);
    if (g_panel_managed && !g_want_widget_near) {
        widget_hide(g_widget);
    } else {
        /* 先显示再定位，保证拿到真实窗口尺寸；同时重新置顶 */
        gtk_widget_show_all(g_widget);
        while (gtk_events_pending()) gtk_main_iteration();
        widget_place(g_widget);
        widget_show(g_widget);
    }

    refresh_everything();
    check_day_change(NULL);
    g_timeout_add_seconds(30, check_day_change, NULL);

    g_message("藏汉双历已启动（%s%s%s）",
              g_indicator ? "托盘图标" : "",
              (g_panel_managed && !g_want_widget_near)
                  ? " + 面板挂靠" : " + 桌面浮窗",
              g_want_mainwin ? " + 主界面" : "");
}

static void on_activate(GApplication *app, gpointer data) {
    (void)data;
    /* 首次 activate 是启动流程自带的，是否开主界面取决于 --show；
     * 之后再次进来（用户又点了一次图标）就是"唤醒"，直接开主界面。 */
    if (g_first_activate) {
        g_first_activate = FALSE;
        if (g_want_mainwin) open_mainwin();
        return;
    }
    open_mainwin();
}

static void on_shutdown(GApplication *app, gpointer data) {
    (void)data;
    memodlg_shutdown_global();
    if (g_mainwin) { mainwin_destroy(g_mainwin); g_mainwin = NULL; }
    if (g_widget) { gtk_widget_destroy(g_widget); g_widget = NULL; }
    if (g_jieqi) { jieqi_free(g_jieqi); g_jieqi = NULL; }
    if (g_engine) { engine_free(g_engine); g_engine = NULL; }
    /* 与 on_startup 里的 hold 配对。少了这一步，退出时仍能走完（进程结束会
     * 回收），但 release 是 GApplication 的契约，留着以免将来加入"热重启"
     * 之类的逻辑时状态错乱。 */
    g_application_release(app);
}

/* 解析 --show / --hidden，返回 0 表示继续，1 表示已处理（如 --help）。
 *
 * 注意：GtkApplication 会把 argv 交给 GOption 解析，遇到它不认识的选项
 * 直接报 "Unknown option" 并退出。所以这里解析完必须把自定义参数从
 * argv 里摘掉，不能原样传下去。 */
static int parse_args(int *argc, char *argv[]) {
    int out = 1;   /* argv[0] 永远保留 */
    for (int i = 1; i < *argc; i++) {
        if (strcmp(argv[i], "--show") == 0 || strcmp(argv[i], "-s") == 0) {
            g_want_mainwin = TRUE;
            continue;                        /* 摘掉 */
        }
        if (strcmp(argv[i], "--hidden") == 0) {
            g_want_mainwin = FALSE;
            continue;                        /* 摘掉 */
        }
        if (g_str_has_prefix(argv[i], "--widget-near=")) {
            /* 由 XFCE Panel 插件在主程序未运行时传入：px,py,pw,ph,side */
            if (sscanf(argv[i] + strlen("--widget-near="),
                       "%d,%d,%d,%d,%d", &g_near_rect[0], &g_near_rect[1],
                       &g_near_rect[2], &g_near_rect[3], &g_near_rect[4]) == 5)
                g_want_widget_near = TRUE;
            g_panel_managed = TRUE;
            continue;
        }
        if (strcmp(argv[i], "--panel-managed") == 0) {
            /* 由 Panel 插件拉起但本次无需弹出浮窗：浮窗平时隐藏，等左键触发 */
            g_panel_managed = TRUE;
            continue;
        }
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("藏汉双历 —— 农历藏历与节日提醒\n\n"
                   "用法: %s [选项]\n"
                   "  --show, -s   启动后直接打开主界面\n"
                   "  --hidden     仅在托盘/桌面浮窗驻留（默认）\n"
                   "  --panel-managed  Panel 插件已接管浮窗，启动时不常驻显示（插件内部用）\n"
                   "  --widget-near=px,py,pw,ph,side  启动时把浮窗贴到 Panel 旁（插件内部用）\n"
                   "  --help, -h   显示本帮助\n\n"
                   "程序常驻后台，点托盘图标或双击挂件可打开主界面。\n",
                   argv[0]);
            return 1;
        }
        argv[out++] = argv[i];   /* 其余原样保留（可能是 GTK 自己的选项） */
    }
    argv[out] = NULL;
    *argc = out;
    return 0;
}

int main(int argc, char *argv[]) {
    if (parse_args(&argc, argv)) return 0;

    quiet_noisy_libraries();

    /* 已有开机自启项时，启动即把 Exec 路径校正到当前版本，避免升级后
     * 登录仍按旧路径启动旧版本（安装脚本也会同步修正）。 */
    widget_autostart_sync_self();

    /* G_APPLICATION_DEFAULT_FLAGS：非唯一实例时 g_application_run 会把启动
     * 请求转给已运行的实例（触发它的 activate），然后自行退出。
     *
     * 这里刻意不预先 register / 不做 is_remote 探测：一旦提前注册，
     * run() 就会跳过 startup，引擎与窗口都不会初始化。启动横幅由
     * on_startup 打印，天然只在主实例里出现一次，正好可以区分两种情况。 */
    GtkApplication *app = gtk_application_new(APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "startup", G_CALLBACK(on_startup), NULL);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    g_signal_connect(app, "shutdown", G_CALLBACK(on_shutdown), NULL);

    int status = g_application_run(G_APPLICATION(app), argc, argv);

    g_object_unref(app);
    return status;
}
