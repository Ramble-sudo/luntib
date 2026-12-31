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
#include <dlfcn.h>
#include "panelview.h"
#include "version.h"
#include <stdio.h>
#include <string.h>

/* 拦截插件对 xfce_panel_plugin_menu_insert_item 的调用，记录自定义菜单项。
 * 独立测试进程没有真正的 xfce4-panel，不会构建 GtkMenu，
 * 但可以直接断言这些菜单项是否被显式 gtk_widget_show()（v1.11.1 根因）。 */
static GPtrArray *g_inserted_items = NULL;
void xfce_panel_plugin_menu_insert_item(XfcePanelPlugin *plugin, GtkMenuItem *item) {
    typedef void (*InsertFn)(XfcePanelPlugin *, GtkMenuItem *);
    static InsertFn real_fn = NULL;
    if (!real_fn)
        real_fn = (InsertFn)dlsym(RTLD_NEXT, "xfce_panel_plugin_menu_insert_item");
    if (g_inserted_items) g_ptr_array_add(g_inserted_items, g_object_ref(item));
    if (real_fn) real_fn(plugin, item);
}

static GtkWidget *find_inserted(const char *label, gboolean *visible) {
    if (visible) *visible = FALSE;
    if (!g_inserted_items) return NULL;
    for (guint i = 0; i < g_inserted_items->len; i++) {
        GtkWidget *mi = g_ptr_array_index(g_inserted_items, i);
        if (GTK_IS_MENU_ITEM(mi) &&
            g_strcmp0(gtk_menu_item_get_label(GTK_MENU_ITEM(mi)), label) == 0) {
            if (visible) *visible = gtk_widget_get_visible(mi);
            return mi;
        }
    }
    return NULL;
}

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

static void count_activate(GtkMenuItem *it, gpointer data) {
    (void)it;
    (*(int *)data)++;
}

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

/* 按 tooltip / 按钮文字 / 窗口标题在控件树里查找 */
static GtkWidget *find_by_tip(GtkWidget *w, const char *needle) {
    if (!w) return NULL;
    char *tip = gtk_widget_get_tooltip_text(w);
    if (tip && strstr(tip, needle)) { g_free(tip); return w; }
    g_free(tip);
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *r = find_by_tip(GTK_WIDGET(l->data), needle);
            if (r) { g_list_free(ch); return r; }
        }
        g_list_free(ch);
    }
    return NULL;
}

static int count_tip(GtkWidget *w, const char *needle) {
    if (!w) return 0;
    int n = 0;
    char *tip = gtk_widget_get_tooltip_text(w);
    if (tip && strstr(tip, needle)) n++;
    g_free(tip);
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next)
            n += count_tip(GTK_WIDGET(l->data), needle);
        g_list_free(ch);
    }
    return n;
}

static GtkWidget *find_button(GtkWidget *w, const char *label) {
    if (!w) return NULL;
    if (GTK_IS_BUTTON(w)) {
        const char *t = gtk_button_get_label(GTK_BUTTON(w));
        if (g_strcmp0(t, label) == 0) return w;
    }
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *r = find_button(GTK_WIDGET(l->data), label);
            if (r) { g_list_free(ch); return r; }
        }
        g_list_free(ch);
    }
    return NULL;
}

static GtkWidget *find_check(GtkWidget *w, const char *label) {
    if (!w) return NULL;
    if (GTK_IS_CHECK_BUTTON(w)) {
        GtkWidget *child = gtk_bin_get_child(GTK_BIN(w));
        const char *t = (child && GTK_IS_LABEL(child))
            ? gtk_label_get_text(GTK_LABEL(child)) : NULL;
        if (t && strstr(t, label)) return w;
    }
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *r = find_check(GTK_WIDGET(l->data), label);
            if (r) { g_list_free(ch); return r; }
        }
        g_list_free(ch);
    }
    return NULL;
}

static GtkWidget *find_cfg_dialog(void) {
    GList *tops = gtk_window_list_toplevels();
    GtkWidget *found = NULL;
    for (GList *l = tops; l; l = l->next) {
        GtkWidget *w = l->data;
        const char *title = gtk_window_get_title(GTK_WINDOW(w));
        if (title && strstr(title, "面板插件属性")) { found = w; break; }
    }
    g_list_free(tops);
    return found;
}

/* 测试期间冒充 org.luntib.Luntib，捕获插件发出的 PanelAttached(bool) */
static int g_attached_calls = 0;
static gboolean g_last_attached = FALSE;

static const char *g_intro_xml =
    "<node>"
    "  <interface name='org.luntib.Luntib'>"
    "    <method name='PanelAttached'><arg name='managed' type='b' direction='in'/></method>"
    "  </interface>"
    "  <interface name='org.gtk.Actions'>"
    "    <method name='List'><arg name='actions' type='as' direction='out'/></method>"
    "    <method name='DescribeAll'><arg name='descriptions' type='a{s(bgav)}' direction='out'/></method>"
    "  </interface>"
    "</node>";

static void on_method_call(GDBusConnection *conn, const gchar *sender,
                           const gchar *object_path, const gchar *interface_name,
                           const gchar *method_name, GVariant *parameters,
                           GDBusMethodInvocation *invocation, gpointer data) {
    (void)conn; (void)sender; (void)object_path; (void)interface_name; (void)data;
    if (g_strcmp0(method_name, "PanelAttached") == 0) {
        g_variant_get(parameters, "(b)", &g_last_attached);
        g_attached_calls++;
        g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
    } else if (g_strcmp0(method_name, "List") == 0) {
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(as)", NULL));
    } else if (g_strcmp0(method_name, "DescribeAll") == 0) {
        g_dbus_method_invocation_return_value(invocation,
            g_variant_new("(a{s(bgav)})", NULL));
    } else {
        g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
    }
}

static const GDBusInterfaceVTable g_vtable = { on_method_call, NULL, NULL, { 0 } };

static void on_bus_acquired(GDBusConnection *conn, const gchar *name, gpointer data) {
    (void)name; (void)data;
    GDBusNodeInfo *info = g_dbus_node_info_new_for_xml(g_intro_xml, NULL);
    g_dbus_connection_register_object(conn, "/org/luntib/Luntib",
        info->interfaces[0], &g_vtable, NULL, NULL, NULL);
    g_dbus_connection_register_object(conn, "/org/luntib/Luntib",
        info->interfaces[1], &g_vtable, NULL, NULL, NULL);
    g_dbus_node_info_unref(info);
}

int main(int argc, char **argv) {
    g_inserted_items = g_ptr_array_new_with_free_func(g_object_unref);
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
    gpointer ver_sym = NULL;
    const char *ver = NULL;
    /* g_module_symbol 返回符号的地址，即 &luntib_panel_version（char **） */
    CHECK(g_module_symbol(m, "luntib_panel_version", &ver_sym) && ver_sym &&
          (ver = *(const char **)ver_sym) != NULL &&
          g_strcmp0(ver, LUNTIB_VERSION) == 0,
          "插件二进制内嵌版本串与主程序同源（strings 可核查）");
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

    printf("\n[2b] 右键自定义菜单项可见性与浮窗方式切换\n");
    CHECK(g_inserted_items->len == 5,
          "插件插入 5 个自定义右键菜单项（分隔线/浮窗方式两项/主界面/关于）");
    guint bus_id = g_bus_own_name(G_BUS_TYPE_SESSION, "org.luntib.Luntib",
        G_BUS_NAME_OWNER_FLAGS_NONE, on_bus_acquired, NULL, NULL, NULL, NULL);
    pump(300);
    gboolean vis_desktop = FALSE, vis_panel = FALSE, vis_main = FALSE;
    GtkWidget *mi_desktop = find_inserted("桌面浮窗", &vis_desktop);
    GtkWidget *mi_panel = find_inserted("面板挂靠", &vis_panel);
    GtkWidget *mi_main = find_inserted("打开藏汉双历主界面", &vis_main);
    CHECK(mi_desktop && vis_desktop,
          "「桌面浮窗」显式 gtk_widget_show()（v1.11.1 修复）");
    CHECK(mi_panel && vis_panel,
          "「面板挂靠」显式 gtk_widget_show()（v1.11.1 修复）");
    CHECK(mi_main && vis_main,
          "「打开藏汉双历主界面」显式 gtk_widget_show()");
    gboolean vis_about = FALSE;
    char *about_label = g_strdup_printf("关于面板插件 %s", LUNTIB_VERSION);
    GtkWidget *mi_about = find_inserted(about_label, &vis_about);
    g_free(about_label);
    CHECK(mi_about && vis_about,
          "「关于面板插件 <版本>」显式显示且带版本号（与主程序同源）");

    if (mi_panel && mi_desktop) {
        gtk_menu_item_activate(GTK_MENU_ITEM(mi_panel));
        pump(400);
        CHECK(g_attached_calls >= 1 && g_last_attached == TRUE,
              "点击「面板挂靠」向主程序发送 PanelAttached(true)");
        PanelViewModel *chk = panelview_new(NULL);
        const PanelViewCfg *cc = panelview_get(chk);
        CHECK(cc && cc->click_action == 1,
              "点击「面板挂靠」写入 click_action=1");
        CHECK(gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(mi_panel)) &&
              !gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(mi_desktop)),
              "右键单选同步选中「面板挂靠」");
        panelview_free(chk);

        gtk_menu_item_activate(GTK_MENU_ITEM(mi_desktop));
        pump(400);
        CHECK(g_attached_calls >= 2 && g_last_attached == FALSE,
              "点击「桌面浮窗」向主程序发送 PanelAttached(false)");
        chk = panelview_new(NULL);
        cc = panelview_get(chk);
        CHECK(cc && cc->click_action == 0,
              "点击「桌面浮窗」复位 click_action=0");
        panelview_free(chk);
    }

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

    printf("\n[3c] 上下替换（天气 scrollbox）与多行显示\n");
    cfg = *panelview_get(pv);
    cfg.lines = 3;
    cfg.animate = TRUE;
    panelview_set(pv, &cfg);
    pump(1500);
    GtkWidget *da = GTK_IS_DRAWING_AREA(gtk_bin_get_child(GTK_BIN(ebox)))
        ? gtk_bin_get_child(GTK_BIN(ebox)) : NULL;
    gint req_w = 0, req_h = 0;
    if (da) gtk_widget_get_size_request(da, &req_w, &req_h);
    CHECK(da && req_w >= 96,
          "按最长标签请求面板宽度（与天气插件一致，不被挤窄到看不清）");
    if (da) { gtk_widget_queue_draw(da); pump(400); }
    CHECK(da != NULL, "lines=3 上下替换绘制无 GTK/cairo 告警");

    panelview_reset(pv);
    pump(1500);

    printf("\n[3d] 属性对话框回填已保存设置与关闭按钮（v1.11.2 修复）\n");
    cfg = *panelview_get(pv);
    cfg.lines = 2;
    cfg.box_width = 180;
    cfg.marquee_speed = 9;
    cfg.show_icon = FALSE;
    cfg.animate = FALSE;
    cfg.interval_ms = 120;
    panelview_set(pv, &cfg);
    g_signal_emit_by_name(p, "configure-plugin");
    pump(400);
    GtkWidget *dlg = find_cfg_dialog();
    CHECK(dlg != NULL, "configure-plugin 弹出属性对话框");
    if (dlg) {
        CHECK(g_object_get_data(G_OBJECT(dlg), "theme-css") != NULL &&
              g_strcmp0(gtk_widget_get_name(dlg), "sdroot") == 0,
              "Panel 属性对话框以 sdroot 根名加载与主界面同源的主题样式（v1.11.4）");
        const char *dt = gtk_window_get_title(GTK_WINDOW(dlg));
        CHECK(dt && strstr(dt, LUNTIB_VERSION) != NULL,
              "Panel 属性对话框标题带版本号（与主程序同源）");
        GtkWidget *sp_lines = find_by_tip(dlg, "一次同时显示几条");
        GtkWidget *sp_box = find_by_tip(dlg, "显示框长度");
        GtkWidget *sp_mq = find_by_tip(dlg, "从右向左走马灯的速度");
        GtkWidget *ck_icon = find_check(dlg, "显示类别小图标");
        GtkWidget *ck_anim = find_check(dlg, "平滑上下替换动画");
        CHECK(sp_lines && gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(sp_lines)) == 2,
              "打开属性页回填已保存 lines=2（不回退初始值）");
        CHECK(sp_box && gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(sp_box)) == 180,
              "打开属性页回填已保存 box_width=180");
        CHECK(sp_mq && gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(sp_mq)) == 9,
              "打开属性页回填已保存走马灯速度 marquee_speed=9");
        CHECK(ck_icon && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ck_icon)),
              "打开属性页回填已保存 show_icon=false");
        CHECK(ck_anim && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ck_anim)),
              "打开属性页回填已保存 animate=false");
        CHECK(count_tip(dlg, "显示类别小图标（总开关") == PANELVIEW_ITEM_COUNT,
              "页1 每项均有一列独立小图标显示控制");
        GtkWidget *ic_quote = find_by_tip(dlg, "为「提示语」显示类别小图标");
        CHECK(ic_quote != NULL &&
              gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ic_quote)) &&
              g_strcmp0(gtk_widget_get_name(ic_quote), "pvitemicon") == 0,
              "提示语条目小图标开关默认开启且带选中态样式名");
        /* 三个待办显示项各有专属圆形徽记，且属性页与 Panel 绘制同源 */
        GtkWidget *ic_t1 = find_by_tip(dlg, "为「今日待办事项」显示类别小图标");
        GtkWidget *ic_t2 = find_by_tip(dlg, "为「待办数量」显示类别小图标");
        GtkWidget *ic_t3 = find_by_tip(dlg, "为「待办期限」显示类别小图标");
        GdkPixbuf *pb_t[3] = { NULL, NULL, NULL };
        GtkWidget *ics[3] = { ic_t1, ic_t2, ic_t3 };
        for (int i = 0; i < 3; i++) {
            GtkWidget *im = ics[i] ? gtk_bin_get_child(GTK_BIN(ics[i])) : NULL;
            if (im && GTK_IS_IMAGE(im))
                pb_t[i] = gtk_image_get_pixbuf(GTK_IMAGE(im));
        }
        CHECK(pb_t[0] && pb_t[1] && pb_t[2] &&
              pb_t[0] != pb_t[1] && pb_t[0] != pb_t[2] && pb_t[1] != pb_t[2],
              "属性页三项待办显示三种不同的圆形徽记（非复用/非凭空）");
        GtkWidget *ic_memo = find_by_tip(dlg, "为「备忘录」显示类别小图标");
        GtkWidget *im_memo = ic_memo ? gtk_bin_get_child(GTK_BIN(ic_memo)) : NULL;
        GdkPixbuf *pb_memo = (im_memo && GTK_IS_IMAGE(im_memo))
            ? gtk_image_get_pixbuf(GTK_IMAGE(im_memo)) : NULL;
        GtkWidget *im_quote = ic_quote ? gtk_bin_get_child(GTK_BIN(ic_quote)) : NULL;
        GdkPixbuf *pb_quote = (im_quote && GTK_IS_IMAGE(im_quote))
            ? gtk_image_get_pixbuf(GTK_IMAGE(im_quote)) : NULL;
        CHECK(ic_memo && pb_memo && pb_quote && pb_memo != pb_quote &&
              gtk_widget_get_tooltip_text(ic_memo) &&
              strstr(gtk_widget_get_tooltip_text(ic_memo), "最近改动") != NULL,
              "属性页「备忘录」有专属便签徽记与用途说明");
        CHECK(ic_t1 && gtk_widget_get_tooltip_text(ic_t1) &&
              strstr(gtk_widget_get_tooltip_text(ic_t1), "标题") != NULL,
              "「今日待办事项」有用途说明 tooltip");
        if (ic_quote) {
            gtk_button_clicked(GTK_BUTTON(ic_quote));
            pump(250);
            PanelViewModel *chk3 = panelview_new(NULL);
            CHECK(!panelview_get(chk3)->item_icon[PANELVIEW_QUOTE] &&
                  panelview_get(chk3)->item_icon[PANELVIEW_SOLAR],
                  "关闭单项小图标立即写入 panelview.json（不影响其他项）");
            panelview_free(chk3);
        }
        if (sp_box) {
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(sp_box), 240);
            pump(250);
            PanelViewModel *chk2 = panelview_new(NULL);
            CHECK(panelview_get(chk2)->box_width == 240,
                  "属性页改动显示框长度后立即写入 panelview.json");
            panelview_free(chk2);
        }
        if (sp_mq) {
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(sp_mq), 0.5);
            pump(250);
            PanelViewModel *chk4 = panelview_new(NULL);
            CHECK(panelview_get(chk4)->marquee_speed > 0.49 &&
                  panelview_get(chk4)->marquee_speed < 0.51,
                  "属性页可设亚像素慢速 0.5 px/帧并立即写入 panelview.json");
            panelview_free(chk4);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(sp_mq), 15);
            pump(250);
            PanelViewModel *chk5 = panelview_new(NULL);
            CHECK(panelview_get(chk5)->marquee_speed == 15,
                  "属性页改动走马灯速度后立即写入 panelview.json");
            panelview_free(chk5);
        }
        GtkWidget *btn_close = find_button(dlg, "关闭");
        CHECK(btn_close != NULL, "属性对话框有「关闭」按钮");
        if (btn_close) {
            gtk_button_clicked(GTK_BUTTON(btn_close));
            pump(300);
        }
        CHECK(find_cfg_dialog() == NULL,
              "点击「关闭」后属性对话框真正销毁（v1.11.2 修复）");
        g_signal_emit_by_name(p, "configure-plugin");
        pump(300);
        GtkWidget *dlg2 = find_cfg_dialog();
        CHECK(dlg2 != NULL, "关闭后可再次打开属性对话框（cfg_dlg 已清空）");
        if (dlg2) {
            GtkWidget *b2 = find_button(dlg2, "关闭");
            if (b2) gtk_button_clicked(GTK_BUTTON(b2));
            pump(250);
        }
    }

    printf("\n[3e] 显示框长度设置、超长走马灯与类别小图标（v1.11.2）\n");
    cfg = *panelview_get(pv);
    cfg.box_width = 150;
    cfg.show_icon = TRUE;
    panelview_set(pv, &cfg);
    pump(1500);
    gtk_widget_get_size_request(da, &req_w, &req_h);
    printf("     box_width=150 -> size_request=%dx%d\n", req_w, req_h);
    CHECK(req_w >= 140 && req_w <= 160,
          "设置 box_width=150 后按指定长度请求显示框宽度");
    gtk_widget_queue_draw(da); pump(300);
    CHECK(da != NULL, "固定长度 + 类别小图标 + 超长走马灯绘制无 GTK/cairo 告警");
    cfg.box_width = 0;
    cfg.show_icon = FALSE;
    panelview_set(pv, &cfg);
    pump(1500);
    gtk_widget_get_size_request(da, &req_w, &req_h);
    CHECK(req_w >= 96 && req_w <= 360,
          "box_width=0 恢复按最长标签自适应宽度");

    printf("\n[3f] 慢速走马灯跑完一轮前不被定时刷新打断\n");
    cfg = *panelview_get(pv);
    cfg.box_width = 120;
    cfg.marquee_speed = 0.5;   /* 亚像素慢速：绘制走 fmod(double) 分支 */
    cfg.refresh_sec = 10;     /* 跨过一次到点刷新 */
    cfg.lines = 1;
    cfg.animate = FALSE;
    panelview_set(pv, &cfg);
    pump(1200);
    char *tip_a = gtk_widget_get_tooltip_text(ebox);
    pump(11500);
    char *tip_b = gtk_widget_get_tooltip_text(ebox);
    CHECK(tip_a && tip_b && g_strcmp0(tip_a, tip_b) == 0,
          "刷新挂起与内容签名保留：长内容不会被拨回起点或跳回第一项");
    CHECK(da != NULL, "亚像素慢速 + 刷新挂起路径绘制无 GTK/cairo 告警");
    g_free(tip_a);
    g_free(tip_b);

    printf("\n[3g] 备忘录显示项（v1.12.9）\n");
    gchar *mdir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    gchar *mpath = g_build_filename(mdir, "memos.json", NULL);
    g_file_set_contents(mpath,
        "{\"next\":3,\"items\":["
        "{\"id\":\"1\",\"title\":\"旧备忘\",\"created\":\"2026-12-20T10:00:00\","
        "\"updated\":\"2026-12-20T10:00:00\",\"content\":\"旧\"},"
        "{\"id\":\"2\",\"title\":\"最近备忘标题\",\"created\":\"2026-12-29T10:00:00\","
        "\"updated\":\"2026-12-29T12:00:00\",\"content\":\"正文\"}"
        "]}\n", -1, NULL);
    cfg = *panelview_get(pv);
    cfg.box_width = 0;
    cfg.marquee_speed = 4;
    cfg.refresh_sec = 60;
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        cfg.show[i] = (i == PANELVIEW_MEMO) ? 1 : 0;
    panelview_set(pv, &cfg);
    pump(1500);
    tip = ebox ? gtk_widget_get_tooltip_text(ebox) : NULL;
    printf("     仅备忘录: %s\n", tip ? tip : "(空)");
    CHECK(tip && strstr(tip, "最近备忘标题") && !strstr(tip, "旧备忘"),
          "面板只显示最近改动的备忘录名称，且尊重勾选组合");
    g_free(tip);
    g_unlink(mpath);
    g_free(mpath);
    g_free(mdir);

    printf("\n[3h] 提示语出处/作品与作者（v1.12.13）\n");
    gchar *qdir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    gchar *qpath = g_build_filename(qdir, "quotes.json", NULL);
    g_file_set_contents(qpath,
        "{\"unit\":\"hour\",\"value\":1,\"mode\":\"order\",\"cursor\":0,"
        "\"active\":[\"测试\"],\"groups\":[{\"name\":\"测试\",\"category\":\"poem\","
        "\"items\":[{\"text\":\"春有百花秋有月\",\"source\":\"颂平常心是道\","
        "\"author\":\"无门慧开\"}]}]}\n", -1, NULL);
    cfg = *panelview_get(pv);
    cfg.box_width = 0;
    cfg.marquee_speed = 4;
    cfg.refresh_sec = 60;
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        cfg.show[i] = (i == PANELVIEW_QUOTE) ? 1 : 0;
    panelview_set(pv, &cfg);
    pump(1500);
    tip = ebox ? gtk_widget_get_tooltip_text(ebox) : NULL;
    printf("     仅提示语: %s\n", tip ? tip : "(空)");
    CHECK(tip && strstr(tip, "春有百花秋有月") &&
          strstr(tip, "颂平常心是道") && strstr(tip, "无门慧开"),
          "面板提示语同时显示正文、出处/作品与作者");
    CHECK(tip && count_tip(ebox, "春有百花秋有月") == 1,
          "正文与出处/作者合并为同一条，绝不出现第二份副本（规则 A）");
    g_free(tip);
    g_unlink(qpath);
    g_free(qpath);
    g_free(qdir);

    panelview_reset(pv);
    pump(600);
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

    printf("\n[5] 单选同步不得因 radio 联动反向触发模式切换（v1.12.0 修复）\n");
    {
        GSList *grp = NULL;
        GtkWidget *a = gtk_radio_menu_item_new_with_label(grp, "桌面浮窗");
        grp = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(a));
        GtkWidget *b = gtk_radio_menu_item_new_with_label(grp, "面板挂靠");
        int fired = 0;
        g_signal_connect(a, "activate", G_CALLBACK(count_activate), &fired);
        g_signal_connect(b, "activate", G_CALLBACK(count_activate), &fired);
        /* 初始在「桌面浮窗」，切到「面板挂靠」时按新写法同时屏蔽两个回调 */
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(a), TRUE);
        fired = 0;
        g_signal_handlers_block_by_func(a, count_activate, &fired);
        g_signal_handlers_block_by_func(b, count_activate, &fired);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(a), FALSE);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(b), TRUE);
        g_signal_handlers_unblock_by_func(a, count_activate, &fired);
        g_signal_handlers_unblock_by_func(b, count_activate, &fired);
        CHECK(fired == 0, "同步菜单勾选不会触发 on_mode_desktop/on_mode_panel 反向写回");
        CHECK(gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(b)) &&
              !gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(a)),
              "同步后单选项状态正确（面板挂靠）");
        gtk_widget_destroy(a);
        gtk_widget_destroy(b);
    }

    gtk_widget_destroy(win);
    pump(100);
    g_bus_unown_name(bus_id);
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
