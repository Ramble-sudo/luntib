/* test_panel_plugin.c —— 原生 XFCE Panel 插件加载与内容冒烟测试
 *
 * 以 GModule 直接加载编译出的 libluntib-panel.so，调用 XFCE 的
 * xfce_panel_module_construct 入口，验证构造、滚动内容组装与
 * panelview.json 热重载。不需要真的跑起 xfce4-panel。
 */
#include <libxfce4panel/libxfce4panel.h>
#include <libxfce4panel/xfce-panel-plugin-provider.h>
#include <gmodule.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include "panelview.h"
#include <stdio.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

static void pump(int ms) {
    gint64 end = g_get_monotonic_time() + (gint64)ms * 1000;
    while (g_get_monotonic_time() < end) {
        while (gtk_events_pending()) gtk_main_iteration();
        g_usleep(5000);
    }
    while (gtk_events_pending()) gtk_main_iteration();
}

static GtkWidget *find_named(GtkWidget *w, const char *name) {
    if (!w) return NULL;
    if (g_strcmp0(gtk_widget_get_name(w), name) == 0) return w;
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *r = find_named(GTK_WIDGET(l->data), name);
            if (r) { g_list_free(ch); return r; }
        }
        g_list_free(ch);
    }
    return NULL;
}

int main(int argc, char **argv) {
    /* 隔离配置目录，避免测试改动用户真实的 panelview.json */
    gchar *tmp = g_dir_make_tmp("luntib-panel-test-XXXXXX", NULL);
    if (tmp) g_setenv("XDG_CONFIG_HOME", tmp, TRUE);
    gtk_init(&argc, &argv);
    const char *so = argc > 1 ? argv[1] : "build/libluntib-panel.so";
    printf("\n[1] 加载插件模块 %s\n", so);
    GModule *m = g_module_open(so, G_MODULE_BIND_LAZY);
    if (!m) printf("     错误: %s\n", g_module_error());
    CHECK(m != NULL, "GModule 打开成功");
    if (!m) return 1;

    typedef XfcePanelPlugin *(*ConstructFn)(const gchar *, gint,
        const gchar *, const gchar *, gchar **, GdkScreen *);
    ConstructFn construct = NULL;
    CHECK(g_module_symbol(m, "xfce_panel_module_construct", (gpointer *)&construct) &&
          construct != NULL, "导出 xfce_panel_module_construct 入口");
    if (!construct) return 1;

    printf("\n[2] 构造插件并触发 realize\n");
    XfcePanelPlugin *p = construct("luntib-panel", 991, "藏汉双历",
                                   "滚动显示农历藏历与节日", NULL,
                                   gdk_screen_get_default());
    CHECK(p != NULL && XFCE_IS_PANEL_PLUGIN(p), "插件实例构造成功");
    if (!p) return 1;
    xfce_panel_plugin_provider_set_size(XFCE_PANEL_PLUGIN_PROVIDER(p), 26);

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_container_add(GTK_CONTAINER(win), GTK_WIDGET(p));
    gtk_widget_show_all(win);
    pump(300);
    /* 插件在 realize 时由 XFCE_PANEL_PLUGIN_REGISTER 调用 panel_plugin_construct，
     * 因此 configure-plugin 信号要等 realize 之后才存在 handler。 */
    guint sig_cfg = g_signal_lookup("configure-plugin", G_OBJECT_TYPE(p));
    CHECK(sig_cfg != 0 &&
          g_signal_has_handler_pending(G_OBJECT(p), sig_cfg, 0, TRUE),
          "已连接 configure-plugin（右键「属性」入口）");

    GtkWidget *ebox = find_named(win, "luntib-panel");
    CHECK(ebox != NULL, "插件创建了 ebox（luntib-panel）");
    CHECK(ebox && GTK_IS_DRAWING_AREA(gtk_bin_get_child(GTK_BIN(ebox))),
          "ebox 内嵌 GtkDrawingArea 用于滚动绘制");
    gchar *tip = ebox ? gtk_widget_get_tooltip_text(ebox) : NULL;
    printf("     初始内容: %s\n", tip ? tip : "(空)");
    CHECK(tip && strstr(tip, "农历") && strstr(tip, "藏历"),
          "默认勾选组合包含农历与藏历");
    CHECK(tip && strchr(tip, '\n'),
          "tooltip 按独立标签换行分隔（weather scrollbox 风格）");
    g_free(tip);

    printf("\n[3] panelview.json 热重载（勾选组合生效）\n");
    PanelViewModel *pv = panelview_new(NULL);
    PanelViewCfg cfg = *panelview_get(pv);
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        cfg.show[i] = (i == PANELVIEW_SOLAR) ? 1 : 0;
    g_snprintf(cfg.sep, sizeof(cfg.sep), "-");
    panelview_set(pv, &cfg);
    pump(1500);   /* 插件每 ~0.6s 检测一次 mtime */
    tip = ebox ? gtk_widget_get_tooltip_text(ebox) : NULL;
    printf("     仅公历: %s\n", tip ? tip : "(空)");
    CHECK(tip && !strstr(tip, "农历") && !strstr(tip, "藏历") &&
          strstr(tip, "月"), "切到仅公历后 tooltip 随之变化");
    g_free(tip);

    panelview_reset(pv);
    pump(1500);
    tip = ebox ? gtk_widget_get_tooltip_text(ebox) : NULL;
    CHECK(tip && strstr(tip, "农历"), "恢复默认后重新包含农历");
    g_free(tip);

    printf("\n[3b] 独立标签顺序与滚动框参数热重载\n");
    cfg = *panelview_get(pv);
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        cfg.show[i] = (i == PANELVIEW_SOLAR || i == PANELVIEW_LUNAR ||
                       i == PANELVIEW_TIBETAN) ? 1 : 0;
    cfg.lines = 2;
    cfg.animate = FALSE;
    CHECK(panelview_cfg_move(&cfg, PANELVIEW_LUNAR, -1),
          "把农历排到公历之前");
    panelview_set(pv, &cfg);
    pump(1500);
    tip = ebox ? gtk_widget_get_tooltip_text(ebox) : NULL;
    printf("     自定义顺序: %s\n", tip ? tip : "(空)");
    CHECK(tip && g_str_has_prefix(tip, "农历"),
          "tooltip 首行按 order 变为农历");
    CHECK(tip && strstr(tip, "藏历") && !strstr(tip, "提示语"),
          "仅勾选的三项出现在 tooltip，未勾选项被排除");
    g_free(tip);

    panelview_reset(pv);
    pump(1500);
    printf("\n[4] 与浮窗样式配置互不覆盖\n");
    gchar *cdir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    const char *shared[] = { "widgetstyle.json", "feststyle.json", "view.json" };
    char *before[3] = { NULL, NULL, NULL };
    char *paths[3];
    for (int i = 0; i < 3; i++) {
        paths[i] = g_build_filename(cdir, shared[i], NULL);
        g_file_get_contents(paths[i], &before[i], NULL, NULL);
    }
    gchar *p_pv = g_build_filename(cdir, "panelview.json", NULL);
    CHECK(g_file_test(p_pv, G_FILE_TEST_IS_REGULAR),
          "Panel 配置独立存于 panelview.json");
    /* 改一次 Panel 配置，确认浮窗样式/类别色/主题文件内容一字未动 */
    cfg = *panelview_get(pv);
    cfg.click_action = 1;
    panelview_set(pv, &cfg);
    pump(700);
    int untouched = 1;
    for (int i = 0; i < 3; i++) {
        char *after = NULL;
        g_file_get_contents(paths[i], &after, NULL, NULL);
        if (g_strcmp0(before[i], after) != 0) untouched = 0;
        g_free(after);
        g_free(before[i]);
        g_free(paths[i]);
    }
    CHECK(untouched, "修改 Panel 配置不会写浮窗样式 / 类别色 / 主题文件");
    g_free(p_pv); g_free(cdir);
    panelview_free(pv);

    gtk_widget_destroy(win);
    pump(100);
    g_module_close(m);
    if (tmp) {
        gchar *cfg = g_build_filename(tmp, "luntib", "panelview.json", NULL);
        g_unlink(cfg);
        g_free(cfg);
        gchar *cfgdir = g_build_filename(tmp, "luntib", NULL);
        g_rmdir(cfgdir);
        g_free(cfgdir);
        g_rmdir(tmp);
        g_free(tmp);
    }
    printf("\n%s（失败 %d 项）\n", g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
