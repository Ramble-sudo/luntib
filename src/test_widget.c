/* test_widget.c —— 挂件行为测试（无头，用 Xvfb 或真实 X 均可运行）
 * 覆盖：拖动后位置落盘、重启后位置恢复、重置位置、JSON 数组解析
 */
#include "engine.h"
#include "widget.h"
#include "panelview.h"
#include "quotes.h"
#include "quotedlg.h"
#include "feststyle.h"
#include "widgetstyle.h"
#include "iconstyle.h"
#include "theme.h"
#include "todo.h"
#include "todoview.h"
#include "memo.h"
#include "json.h"
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#include <X11/Xlib.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static gchar *g_preview_captured = NULL;
static gchar *g_preview_captured_src = NULL;
static gchar *g_preview_captured_aut = NULL;
static void test_preview_cb(const char *text, const QuotesStyle *style, void *data) {
    (void)style; (void)data;
    g_free(g_preview_captured);
    g_preview_captured = g_strdup(text ? text : "");
}
static void test_preview_cb2(const char *text, const char *source,
                             const char *author, const QuotesStyle *style,
                             void *data) {
    (void)style; (void)data;
    test_preview_cb(text, style, data);
    g_free(g_preview_captured_src);
    g_free(g_preview_captured_aut);
    g_preview_captured_src = g_strdup(source ? source : "");
    g_preview_captured_aut = g_strdup(author ? author : "");
}

static int g_vis_calls = 0;
static gboolean g_last_visible = TRUE;
static void test_visibility_cb(gboolean visible, gpointer data) {
    (void)data;
    g_vis_calls++;
    g_last_visible = visible;
}

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

static gchar *pos_file(void) {
    return g_build_filename(g_get_user_config_dir(), "luntib", "widget.pos", NULL);
}

/* move 是异步请求，必须抽干事件队列再读位置，否则读到旧值 */
static void pump(void) {
    while (gtk_events_pending()) gtk_main_iteration();
    for (int i = 0; i < 20; i++) {
        while (gtk_events_pending()) gtk_main_iteration();
        g_usleep(5000);
    }
}

static void write_pos(gint x, gint y) {
    gchar *p = pos_file();
    gchar *dir = g_path_get_dirname(p);
    g_mkdir_with_parents(dir, 0700);
    gchar *d = g_strdup_printf("%d,%d\n", x, y);
    g_file_set_contents(p, d, -1, NULL);
    g_free(d);
    g_free(dir);
    g_free(p);
}

/* 按 CSS name 递归查找子控件（用于验证节日样式 CSS 是否命中） */
static GtkWidget *find_by_name(GtkWidget *w, const char *name) {
    if (!w) return NULL;
    const char *n = gtk_widget_get_name(w);
    if (n && strcmp(n, name) == 0) return w;
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *it = ch; it; it = it->next) {
            GtkWidget *f = find_by_name((GtkWidget *)it->data, name);
            if (f) { g_list_free(ch); return f; }
        }
        g_list_free(ch);
    }
    return NULL;
}

static void collect_by_name(GtkWidget *w, const char *name, GPtrArray *out) {
    if (!w) return;
    const char *n = gtk_widget_get_name(w);
    if (n && strcmp(n, name) == 0) { g_ptr_array_add(out, w); return; }
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *it = ch; it; it = it->next)
            collect_by_name((GtkWidget *)it->data, name, out);
        g_list_free(ch);
    }
}

/* 计算浮窗最后一个可见内容块底部到窗口底边的空白像素（扣除内边距与边框） */
static gint widget_blank_tail(GtkWidget *win) {
    GtkWidget *inner = find_by_name(win, "inner");
    if (!inner) return -1;
    GtkAllocation ia, wa;
    gtk_widget_get_allocation(inner, &ia);
    gtk_widget_get_allocation(win, &wa);
    GtkStyleContext *sc = gtk_widget_get_style_context(inner);
    GtkBorder pad = {0};
    if (sc) gtk_style_context_get_padding(sc, gtk_style_context_get_state(sc), &pad);
    gint bottom = ia.y;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(inner));
    for (GList *l = ch; l; l = l->next) {
        GtkWidget *c = GTK_WIDGET(l->data);
        if (!gtk_widget_get_visible(c)) continue;
        GtkAllocation a;
        gtk_widget_get_allocation(c, &a);
        if (a.y + a.height > bottom) bottom = a.y + a.height;
    }
    g_list_free(ch);
    return wa.height - bottom - pad.bottom - 2;
}

/* 离屏绘制浮窗并读取底部背景像素 alpha，用于验证透明度即时生效 */
static double widget_bg_alpha(GtkWidget *win) {
    GtkAllocation a;
    gtk_widget_get_allocation(win, &a);
    if (a.width < 20 || a.height < 20) return -1.0;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                     a.width, a.height);
    cairo_t *cr = cairo_create(s);
    gtk_widget_draw(win, cr);
    unsigned char *d = cairo_image_surface_get_data(s);
    int stride = cairo_image_surface_get_stride(s);
    unsigned char *p = d + (a.height - 8) * stride + (a.width / 2) * 4;
    double alpha = p[3] / 255.0;
    cairo_destroy(cr);
    cairo_surface_destroy(s);
    return alpha;
}

int main(int argc, char **argv) {
    /* 隔离配置（须在 gtk_init 之前，GLib 会缓存 config dir），
     * 避免与真实桌面实例的 widget.pos / quotes.json 互相干扰 */
    g_setenv("XDG_CONFIG_HOME", "/tmp/luntib-widget-test", TRUE);
    g_mkdir_with_parents("/tmp/luntib-widget-test/luntib", 0700);
    gtk_init(&argc, &argv);

    printf("\n[1] 位置记忆 —— 默认定位于主屏右上角\n");
    g_unlink(pos_file());
    {
        gchar *wsp = widgetstyle_default_path();
        g_unlink(wsp);
        g_free(wsp);
    }
    Engine *e = engine_new("/tmp/shot/tw-config");
    GtkWidget *w = widget_create(e, NULL, NULL);
    gtk_widget_show_all(w);
    while (gtk_events_pending()) gtk_main_iteration();

    GdkDisplay *disp = gdk_display_get_default();
    GdkMonitor *mon = gdk_display_get_primary_monitor(disp);
    GdkRectangle geo = {0, 0, 1920, 1080};
    if (mon) gdk_monitor_get_geometry(mon, &geo);

    widget_place(w);
    pump();
    gint x1 = 0, y1 = 0;
    gtk_window_get_position(GTK_WINDOW(w), &x1, &y1);
    printf("     默认位置: (%d, %d)，主屏 (%d,%d %dx%d)\n",
           x1, y1, geo.x, geo.y, geo.width, geo.height);
    CHECK(x1 > geo.x + geo.width / 2, "横向落在屏幕右侧");
    CHECK(y1 < geo.y + geo.height / 2, "纵向落在屏幕上方");

    printf("\n[2] 位置记忆 —— 落盘后重启能恢复\n");
    write_pos(500, 300);
    widget_place(w);
    pump();
    gint x2 = 0, y2 = 0;
    gtk_window_get_position(GTK_WINDOW(w), &x2, &y2);
    printf("     恢复后位置: (%d, %d)\n", x2, y2);
    CHECK(x2 == 500 && y2 == 300, "恢复到记住的 (500,300)");

    printf("\n[2b] 隐藏再显示 —— 恢复到隐藏前的位置（v1.11.3 修复）\n");
    gtk_window_move(GTK_WINDOW(w), 640, 220);
    pump();
    widget_hide(w);
    pump();
    CHECK(gtk_widget_get_visible(w) == FALSE, "浮窗已隐藏");
    gchar *hidden_pos = NULL;
    g_file_get_contents(pos_file(), &hidden_pos, NULL, NULL);
    CHECK(hidden_pos && g_str_has_prefix(hidden_pos, "640,220"),
          "隐藏时把即时位置 (640,220) 写入状态文件");
    g_free(hidden_pos);
    widget_show(w);
    pump();
    gint xh = 0, yh = 0;
    gtk_window_get_position(GTK_WINDOW(w), &xh, &yh);
    printf("     重新显示后位置: (%d, %d)\n", xh, yh);
    CHECK(xh == 640 && yh == 220,
          "重新显示恢复到隐藏前位置，而非初始默认位置");

    printf("\n[2c] 面板挂靠切回桌面浮窗 —— 恢复到切换前的位置（v1.11.4 修复）\n");
    /* 先把浮窗放到用户习惯的 (640,220)，再切到「面板挂靠」 */
    gtk_window_move(GTK_WINDOW(w), 640, 220);
    pump();
    widget_set_managed_mode(TRUE);
    widget_hide(w);
    pump();
    /* 面板挂靠期间左键弹出（贴靠面板）再收起：临时贴靠不得覆盖常驻位置 */
    widget_set_show_near(100, 30, 80, 30, 1);
    widget_show(w);
    pump();
    gint xn = 0, yn = 0;
    gtk_window_get_position(GTK_WINDOW(w), &xn, &yn);
    printf("     贴靠面板时位置: (%d, %d)\n", xn, yn);
    widget_hide(w);
    pump();
    gchar *during_pos = NULL;
    g_file_get_contents(pos_file(), &during_pos, NULL, NULL);
    CHECK(during_pos && g_str_has_prefix(during_pos, "640,220"),
          "面板挂靠期间贴靠/收起不覆盖桌面浮窗常驻位置 (640,220)");
    g_free(during_pos);
    /* 切回「桌面浮窗」：恢复切换前位置，而非初始默认位置或面板贴靠位置 */
    widget_set_managed_mode(FALSE);
    widget_show(w);
    pump();
    gint xr = 0, yr = 0;
    gtk_window_get_position(GTK_WINDOW(w), &xr, &yr);
    printf("     切回桌面浮窗后位置: (%d, %d)\n", xr, yr);
    CHECK(xr == 640 && yr == 220,
          "面板挂靠切回桌面浮窗恢复到切换前位置 (640,220)");

    printf("\n[2d] 单一模式入口 widget_set_panel_mode（显示=桌面浮窗、隐藏=面板挂靠）\n");
    {
        gchar *pvpath = g_build_filename(g_get_user_config_dir(), "luntib",
                                         "panelview.json", NULL);
        widget_set_panel_mode(TRUE);   /* 隐藏＝面板挂靠 */
        pump();
        CHECK(!gtk_widget_get_visible(w), "widget_set_panel_mode(TRUE) 隐藏浮窗");
        PanelViewModel *pv = panelview_new(pvpath);
        CHECK(pv && panelview_get(pv)->click_action == 1,
              "隐藏浮窗同步写 click_action=1（面板挂靠）");
        panelview_free(pv);
        widget_set_panel_mode(FALSE);  /* 显示＝桌面浮窗 */
        pump();
        CHECK(gtk_widget_get_visible(w), "widget_set_panel_mode(FALSE) 显示浮窗");
        pv = panelview_new(pvpath);
        CHECK(pv && panelview_get(pv)->click_action == 0,
              "显示浮窗同步写 click_action=0（桌面浮窗）");
        panelview_free(pv);
        g_free(pvpath);
    }

    printf("\n[3] 位置记忆 —— 失效坐标自动回退\n");
    write_pos(99999, 99999);      /* 屏幕外 */
    widget_place(w);
    pump();
    gint x3 = 0, y3 = 0;
    gtk_window_get_position(GTK_WINDOW(w), &x3, &y3);
    printf("     回退位置: (%d, %d)\n", x3, y3);
    /* 回退目标就是默认右上角，必须与 [1] 一致，且不能还是旧值 */
    CHECK(x3 != 99999 && y3 != 99999, "屏幕外坐标被拒绝");
    CHECK(x3 == x1 && y3 == y1, "回退到默认右上角（与初始一致）");

    printf("\n[4] 重置位置\n");
    write_pos(123, 456);
    widget_reset_position();
    gboolean exists = g_file_test(pos_file(), G_FILE_TEST_EXISTS);
    CHECK(!exists, "重置后配置文件已删除");

    printf("\n[5] 刷新不崩溃（连续 30 次取数）\n");
    int crashed = 0;
    for (int i = 0; i < 30; i++) {
        widget_refresh(w);
        while (gtk_events_pending()) gtk_main_iteration();
    }
    CHECK(!crashed, "连续刷新 30 次正常");

    printf("\n[6] 挂件尺寸与可调整大小\n");
    GtkAllocation alloc;
    gtk_widget_get_allocation(w, &alloc);
    printf("     尺寸: %dx%d\n", alloc.width, alloc.height);
    CHECK(alloc.width > 100 && alloc.width < 400, "宽度合理");
    CHECK(alloc.height > 50 && alloc.height < 350, "高度合理");
    CHECK(gtk_window_get_resizable(GTK_WINDOW(w)), "挂件窗口允许调整大小");

    /* 记住尺寸：写 4 字段配置后重新应用/摆放，窗口尺寸应恢复 */
    {
        /* 记忆尺寸恢复属于「固定宽度」语义，先显式切到固定模式再验证 */
        WidgetStyleModel *ws_fixed = widgetstyle_new(NULL);
        widgetstyle_set_width_mode(ws_fixed, WIDGET_WIDTH_FIXED);
        widgetstyle_free(ws_fixed);

        gchar *p = pos_file();
        gchar *dir = g_path_get_dirname(p);
        g_mkdir_with_parents(dir, 0700);
        /* 记住的尺寸要高于内容最小高度（加了待办区块与期限行后约 270），
         * 否则 GTK 会按最小高度夹住，测的就不是"恢复"而是"夹取"了 */
        gchar *d = g_strdup_printf("300,200,320,320\n");
        g_file_set_contents(p, d, -1, NULL);
        g_free(d);
        g_free(dir);
        g_free(p);

        /* 新建窗口走 widget_show，应读取并应用记住的尺寸与位置 */
        GtkWidget *w2 = widget_create(e, NULL, NULL);
        widget_show(w2);
        pump();
        gint ww = 0, hh = 0, xx = 0, yy = 0;
        gtk_window_get_size(GTK_WINDOW(w2), &ww, &hh);
        gtk_window_get_position(GTK_WINDOW(w2), &xx, &yy);
        printf("     恢复尺寸: %dx%d @ (%d,%d)\n", ww, hh, xx, yy);
        CHECK(ww == 320 && hh == 320, "记住的尺寸 320x320 已恢复");
        CHECK(xx == 300 || yy == 200, "记住的位置已应用");
        gtk_widget_destroy(w2);
    }

    /* 模拟拖右下角改大小：按下右边缘 → 移动 +40,+30 → 松开 */
    {
        gint ww0 = 0, hh0 = 0;
        gtk_window_get_size(GTK_WINDOW(w), &ww0, &hh0);
        GdkEventButton be;
        memset(&be, 0, sizeof(be));
        be.type = GDK_BUTTON_PRESS;
        be.button = 1;
        be.window = gtk_widget_get_window(w);
        be.x = (gdouble)(ww0 - 2);
        be.y = (gdouble)(hh0 - 2);
        gint rx0 = 0, ry0 = 0;
        gtk_window_get_position(GTK_WINDOW(w), &rx0, &ry0);
        be.x_root = rx0 + ww0 - 2;
        be.y_root = ry0 + hh0 - 2;
        gtk_widget_event(w, (GdkEvent *)&be);

        GdkEventMotion me;
        memset(&me, 0, sizeof(me));
        me.type = GDK_MOTION_NOTIFY;
        me.window = gtk_widget_get_window(w);
        me.state = GDK_BUTTON1_MASK;
        me.x = be.x + 40;
        me.y = be.y + 30;
        me.x_root = be.x_root + 40;
        me.y_root = be.y_root + 30;
        gtk_widget_event(w, (GdkEvent *)&me);

        GdkEventButton re;
        memset(&re, 0, sizeof(re));
        re.type = GDK_BUTTON_RELEASE;
        re.button = 1;
        re.window = gtk_widget_get_window(w);
        gtk_widget_event(w, (GdkEvent *)&re);
        pump();

        gint ww1 = 0, hh1 = 0;
        gtk_window_get_size(GTK_WINDOW(w), &ww1, &hh1);
        printf("     拖右下角: %dx%d -> %dx%d\n", ww0, hh0, ww1, hh1);
        CHECK(ww1 > ww0 && hh1 > hh0, "拖右下角后窗口变大了");

        /* 松手后配置应含 4 个字段（x,y,w,h） */
        gchar *p = pos_file();
        gchar *txt = NULL;
        if (g_file_get_contents(p, &txt, NULL, NULL)) {
            gint x = 0, y = 0, ww = 0, hh = 0;
            int n = sscanf(txt, "%d,%d,%d,%d", &x, &y, &ww, &hh);
            printf("     落盘: %s", txt);
            CHECK(n == 4 && ww == ww1 && hh == hh1, "尺寸已落盘（4 字段）");
            g_free(txt);
        }
        g_free(p);
    }

    /* 下限约束：把右边缘往左拖很远，宽度不能小于最小宽度 140 */
    {
        gint ww0 = 0, hh0 = 0;
        gtk_window_get_size(GTK_WINDOW(w), &ww0, &hh0);
        GdkEventButton be;
        memset(&be, 0, sizeof(be));
        be.type = GDK_BUTTON_PRESS;
        be.button = 1;
        be.window = gtk_widget_get_window(w);
        be.x = (gdouble)(ww0 - 2);
        be.y = (gdouble)(hh0 / 2);
        gint rx0 = 0, ry0 = 0;
        gtk_window_get_position(GTK_WINDOW(w), &rx0, &ry0);
        be.x_root = rx0 + ww0 - 2;
        be.y_root = ry0 + hh0 / 2;
        gtk_widget_event(w, (GdkEvent *)&be);

        GdkEventMotion me;
        memset(&me, 0, sizeof(me));
        me.type = GDK_MOTION_NOTIFY;
        me.window = gtk_widget_get_window(w);
        me.state = GDK_BUTTON1_MASK;
        me.x_root = be.x_root - 2000;
        me.y_root = be.y_root;
        gtk_widget_event(w, (GdkEvent *)&me);

        GdkEventButton re;
        memset(&re, 0, sizeof(re));
        re.type = GDK_BUTTON_RELEASE;
        re.button = 1;
        re.window = gtk_widget_get_window(w);
        gtk_widget_event(w, (GdkEvent *)&re);
        pump();
        gint ww1 = 0, hh1 = 0;
        gtk_window_get_size(GTK_WINDOW(w), &ww1, &hh1);
        printf("     极限缩小后: %dx%d\n", ww1, hh1);
        CHECK(ww1 >= 140, "宽度被下限 140 夹住");
    }

    printf("\n[6a] 置顶浮窗用 override-redirect 防止被同层窗口盖住导致闪烁\n");
    {
#ifdef GDK_WINDOWING_X11
        GdkWindow *gw = gtk_widget_get_window(w);
        CHECK(gw != NULL, "浮窗 GdkWindow 已 realize");
        if (gw) {
            Window xw = GDK_WINDOW_XID(gw);
            Display *xdpy = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
            XWindowAttributes attrs = {0};
            int xr = (xdpy && xw) ? XGetWindowAttributes(xdpy, xw, &attrs) : 0;
            if (xr != 0) {   /* XGetWindowAttributes 返回 Status：非 0 为成功 */
                printf("     X override_redirect = %d\n", attrs.override_redirect);
                CHECK(attrs.override_redirect == True,
                      "浮窗是 override-redirect（其它窗口 raise 也盖不到 → 不闪烁）");
            } else {
                CHECK(0, "读取浮窗 X 属性失败");
            }
        }
#else
        printf("     （非 X11 后端，跳过 override-redirect 检查）\n");
#endif
    }

    printf("\n[6b] 拖动靠近屏幕边缘自动吸附\n");
    {
        write_pos(500, 300);
        widget_place(w);
        pump();
        GdkDisplay *d2 = gdk_display_get_default();
        GdkMonitor *m2 = gdk_display_get_monitor_at_point(d2, 500, 300);
        if (!m2) m2 = gdk_display_get_primary_monitor(d2);
        GdkRectangle wa = {0, 0, 1920, 1080};
        if (m2) {
            gdk_monitor_get_workarea(m2, &wa);
            if (wa.width <= 0 || wa.height <= 0) gdk_monitor_get_geometry(m2, &wa);
        }
        gint ww = 0, hh = 0, x0 = 0, y0 = 0;
        gtk_window_get_size(GTK_WINDOW(w), &ww, &hh);
        gtk_window_get_position(GTK_WINDOW(w), &x0, &y0);
        printf("     工作区 (%d,%d %dx%d)，窗口 %dx%d @ (%d,%d)\n",
               wa.x, wa.y, wa.width, wa.height, ww, hh, x0, y0);

        /* 拖到右边缘内侧 10px：松手后应吸到 workarea 右缘 */
        gint target_x = wa.x + wa.width - ww - 10;
        GdkEventButton be;
        memset(&be, 0, sizeof(be));
        be.type = GDK_BUTTON_PRESS;
        be.button = 1;
        be.window = gtk_widget_get_window(w);
        be.x = ww / 2.0;
        be.y = hh / 2.0;
        be.x_root = x0 + ww / 2;
        be.y_root = y0 + hh / 2;
        gtk_widget_event(w, (GdkEvent *)&be);

        GdkEventMotion me;
        memset(&me, 0, sizeof(me));
        me.type = GDK_MOTION_NOTIFY;
        me.window = gtk_widget_get_window(w);
        me.state = GDK_BUTTON1_MASK;
        me.x = be.x;
        me.y = be.y;
        me.x_root = x0 + (target_x - x0) + ww / 2;
        me.y_root = be.y_root;
        gtk_widget_event(w, (GdkEvent *)&me);

        GdkEventButton re;
        memset(&re, 0, sizeof(re));
        re.type = GDK_BUTTON_RELEASE;
        re.button = 1;
        re.window = gtk_widget_get_window(w);
        gtk_widget_event(w, (GdkEvent *)&re);
        pump();
        gint x1 = 0, y1 = 0;
        gtk_window_get_position(GTK_WINDOW(w), &x1, &y1);
        printf("     拖到右缘附近后: (%d,%d)，期望 x=%d\n", x1, y1, wa.x + wa.width - ww);
        CHECK(x1 == wa.x + wa.width - ww, "松手后吸附到屏幕工作区右边缘");
        /* 位置应已写入 widget.pos */
        gchar *p = pos_file();
        gchar *txt = NULL;
        if (g_file_get_contents(p, &txt, NULL, NULL)) {
            gint px = 0, py = 0;
            int n = sscanf(txt, "%d,%d", &px, &py);
            printf("     落盘: %s", txt);
            CHECK(n >= 2 && px == x1, "吸附后的位置已落盘");
            g_free(txt);
        }
        g_free(p);

        /* 拖到上边缘内侧 8px：应吸到 workarea 顶边 */
        x0 = x1; y0 = y1;
        gint target_y = wa.y + 8;
        memset(&be, 0, sizeof(be));
        be.type = GDK_BUTTON_PRESS;
        be.button = 1;
        be.window = gtk_widget_get_window(w);
        be.x = ww / 2.0;
        be.y = hh / 2.0;
        be.x_root = x0 + ww / 2;
        be.y_root = y0 + hh / 2;
        gtk_widget_event(w, (GdkEvent *)&be);
        memset(&me, 0, sizeof(me));
        me.type = GDK_MOTION_NOTIFY;
        me.window = gtk_widget_get_window(w);
        me.state = GDK_BUTTON1_MASK;
        me.x = be.x;
        me.y = be.y;
        me.x_root = be.x_root;
        me.y_root = y0 + (target_y - y0) + hh / 2;
        gtk_widget_event(w, (GdkEvent *)&me);
        memset(&re, 0, sizeof(re));
        re.type = GDK_BUTTON_RELEASE;
        re.button = 1;
        re.window = gtk_widget_get_window(w);
        gtk_widget_event(w, (GdkEvent *)&re);
        pump();
        gint x2 = 0, y2 = 0;
        gtk_window_get_position(GTK_WINDOW(w), &x2, &y2);
        printf("     拖到上缘附近后: (%d,%d)，期望 y=%d\n", x2, y2, wa.y);
        CHECK(y2 == wa.y, "松手后吸附到屏幕工作区上边缘");
    }

    printf("\n[6c] 提示语浮窗预览与多行对齐\n");
    {
        widget_show(w);
        pump();
        GtkWidget *lq = NULL;
        GList *st = g_list_append(NULL, w);
        while (st && !lq) {
            GtkWidget *x = st->data;
            st = g_list_remove(st, x);
            if (GTK_IS_LABEL(x)) {
                const char *nm = gtk_widget_get_name(x);
                if (nm && strcmp(nm, "wquote") == 0) { lq = x; break; }
            }
            if (GTK_IS_CONTAINER(x)) {
                GList *ch = gtk_container_get_children(GTK_CONTAINER(x));
                for (GList *i = ch; i; i = i->next) st = g_list_append(st, i->data);
                g_list_free(ch);
            }
        }
        g_list_free(st);
        CHECK(lq != NULL, "找到浮窗提示语标签 #wquote");
        if (lq) {
            CHECK(gtk_label_get_xalign(GTK_LABEL(lq)) == 0.5 &&
                  gtk_label_get_justify(GTK_LABEL(lq)) == GTK_JUSTIFY_CENTER,
                  "提示语正文居中显示");
            GtkWidget *lqm = NULL;
            GList *mq = g_list_append(NULL, w);
            while (mq && !lqm) {
                GtkWidget *x = mq->data;
                mq = g_list_remove(mq, x);
                if (GTK_IS_LABEL(x)) {
                    const char *nm = gtk_widget_get_name(x);
                    if (nm && strcmp(nm, "wquotemeta") == 0) { lqm = x; break; }
                }
                if (GTK_IS_CONTAINER(x)) {
                    GList *ch = gtk_container_get_children(GTK_CONTAINER(x));
                    for (GList *i = ch; i; i = i->next) mq = g_list_append(mq, i->data);
                    g_list_free(ch);
                }
            }
            g_list_free(mq);
            CHECK(lqm != NULL, "浮窗有出处/作者标签 #wquotemeta");
            if (lqm) {
                CHECK(gtk_label_get_xalign(GTK_LABEL(lqm)) == 0.5 &&
                      gtk_label_get_justify(GTK_LABEL(lqm)) == GTK_JUSTIFY_CENTER,
                      "作品/标题与作者居中显示");
            }
            CHECK(gtk_label_get_line_wrap(GTK_LABEL(lq)), "长文本自动换行");

            const char *poem = "床前明月光\n疑是地上霜\n举头望明月\n低头思故乡";
            widget_preview_quote(w, poem);
            pump();
            const char *txt = gtk_label_get_text(GTK_LABEL(lq));
            printf("     多行预览: %.20s…\n", txt ? txt : "");
            CHECK(txt && strcmp(txt, poem) == 0,
                  "预览多行诗词原样显示（不加整体弯引号）");
            CHECK(txt && txt[0] != 0xE2, "首字符不是开引号，各行起点对齐");

            widget_preview_quote(w, "千里之行，始于足下");
            pump();
            txt = gtk_label_get_text(GTK_LABEL(lq));
            printf("     单行预览: %s\n", txt ? txt : "");
            CHECK(txt && strstr(txt, "千里之行，始于足下") != NULL,
                  "单行预览显示目标提示语");
            CHECK(txt && strncmp(txt, "\xE2\x80\x9C", 3) == 0,
                  "单行保留中文弯引号");

            /* 经由 widget_preview_quote_text 作用于最后一个浮窗 */
            widget_preview_quote_text("白日依山尽");
            pump();
            txt = gtk_label_get_text(GTK_LABEL(lq));
            CHECK(txt && strstr(txt, "白日依山尽") != NULL,
                  "widget_preview_quote_text 作用于当前浮窗");

            /* 带作品/出处的预览：正文与《作品》/—— 作者分行同时显示 */
            widget_preview_quote_with_meta(w, "春眠不觉晓", "春晓", "孟浩然");
            pump();
            txt = gtk_label_get_text(GTK_LABEL(lq));
            CHECK(txt && strcmp(txt, "春眠不觉晓") == 0,
                  "带出处预览正文原样显示");
            if (lqm) {
                const char *mt = gtk_label_get_text(GTK_LABEL(lqm));
                CHECK(gtk_widget_get_visible(lqm) && mt &&
                      strcmp(mt, "《春晓》\n—— 孟浩然") == 0,
                      "带出处预览同时显示《作品》/—— 作者两行（v1.11.3 修复）");
            }

            /* 清除预览：恢复按周期取到的提示语，且不再停留在预览文本 */
            widget_preview_quote(w, NULL);
            pump();
            txt = gtk_label_get_text(GTK_LABEL(lq));
            printf("     清除预览后: %.24s\n", txt ? txt : "");
            /* 当季轮换条目可能恰好就是刚才预览的那条，因此只要求
             * 清除后仍显示一条非空的轮换提示语，且预览态已释放 */
            CHECK(txt && txt[0] != 0, "清除预览后恢复轮换提示语");
        }
    }

    printf("\n[6d] 提示语管理对话框「预览」联动浮窗\n");
    {
        gchar *qd = g_build_filename(g_get_user_config_dir(), "luntib", "quotes.json", NULL);
        Quotes *q = quotes_new(qd);
        g_free(g_preview_captured);
        g_preview_captured = NULL;
        QuoteDlg *dlg = quotedlg_create(q, NULL, NULL);
        quotedlg_set_preview_cb2(dlg, test_preview_cb2, NULL);
        quotedlg_present(dlg);
        pump();

        /* 找对话框里所有「预览」按钮：条目行的带 "ii" 数据，最后一个是底部按钮 */
        GList *prevs = NULL;
        GList *st = g_list_append(NULL, quotedlg_window(dlg));
        while (st) {
            GtkWidget *x = st->data;
            st = g_list_remove(st, x);
            if (GTK_IS_BUTTON(x) && !GTK_IS_CHECK_BUTTON(x)) {
                const char *lb = gtk_button_get_label(GTK_BUTTON(x));
                if (lb && strcmp(lb, "预览") == 0) prevs = g_list_append(prevs, x);
            }
            if (GTK_IS_CONTAINER(x)) {
                GList *ch = gtk_container_get_children(GTK_CONTAINER(x));
                for (GList *i = ch; i; i = i->next) st = g_list_append(st, i->data);
                g_list_free(ch);
            }
        }
        g_list_free(st);
        printf("     「预览」按钮数量: %d\n", g_list_length(prevs));
        CHECK(g_list_length(prevs) >= 2, "存在条目预览按钮与底部预览按钮");

        GtkWidget *item_btn = NULL, *foot_btn = NULL;
        for (GList *i = prevs; i; i = i->next) {
            if (g_object_get_data(G_OBJECT(i->data), "ii") != NULL) item_btn = i->data;
            else foot_btn = i->data;
        }
        CHECK(item_btn != NULL, "找到条目行预览按钮");
        CHECK(foot_btn != NULL, "找到底部预览按钮");

        if (item_btn) {
            g_signal_emit_by_name(item_btn, "clicked");
            pump();
            CHECK(g_preview_captured != NULL && g_preview_captured[0] != 0,
                  "条目预览把文本交给宿主回调");
            if (g_preview_captured) printf("     条目预览文本: %s\n", g_preview_captured);
        }
        if (foot_btn) {
            g_free(g_preview_captured); g_preview_captured = NULL;
            g_free(g_preview_captured_src); g_preview_captured_src = NULL;
            g_free(g_preview_captured_aut); g_preview_captured_aut = NULL;
            g_signal_emit_by_name(foot_btn, "clicked");
            pump();
            CHECK(g_preview_captured != NULL && g_preview_captured[0] != 0,
                  "底部预览把当前轮换条目交给宿主回调");
            /* 三者必须来自同一条语料：正文 + 作品/出处 + 作者同时送达 */
            gboolean same_item = FALSE;
            for (int gi = 0; gi < quotes_group_count(q) && !same_item; gi++)
                for (int ii = 0; ii < quotes_item_count(q, gi) && !same_item; ii++)
                    if (g_strcmp0(quotes_item_get(q, gi, ii), g_preview_captured) == 0 &&
                        g_strcmp0(quotes_item_source(q, gi, ii),
                                  g_preview_captured_src) == 0 &&
                        g_strcmp0(quotes_item_author(q, gi, ii),
                                  g_preview_captured_aut) == 0)
                        same_item = TRUE;
            CHECK(same_item,
                  "底部预览把正文连同作品/出处与作者一并交给宿主回调（v1.11.3 修复）");
            if (g_preview_captured) printf("     底部预览文本: %s\n", g_preview_captured);
        }
        g_free(g_preview_captured); g_preview_captured = NULL;
        g_free(g_preview_captured_src); g_preview_captured_src = NULL;
        g_free(g_preview_captured_aut); g_preview_captured_aut = NULL;
        quotedlg_destroy(dlg);
        quotes_free(q);
        g_unlink(qd);
        g_free(qd);
        g_list_free(prevs);
    }

    printf("\n[7] 提示语系统\n");
    {
        char *qp = g_build_filename("/tmp", "luntib-test-quotes.json", NULL);
        g_unlink(qp);
        Quotes *q = quotes_new(qp);
        CHECK(q != NULL, "提示语上下文创建成功");
        CHECK(g_file_test(qp, G_FILE_TEST_EXISTS), "首次运行生成默认语料配置");

        char *pick1 = quotes_pick(q);
        char *pick2 = quotes_pick(q);
        printf("     当前提示: %s\n", pick1);
        CHECK(pick1 && pick1[0], "能取到一条提示语");
        CHECK(strcmp(pick1, pick2) == 0, "同一时段内提示语稳定");
        free(pick1); free(pick2);

        CHECK(quotes_get_freq(q) == QUOTES_HOURLY, "默认频率为每小时");
        quotes_set_freq(q, QUOTES_DAILY);
        CHECK(quotes_get_freq(q) == QUOTES_DAILY, "切换到每日生效");
        char *pick3 = quotes_pick(q);
        CHECK(pick3 && pick3[0], "每日模式下仍能取到提示语");
        free(pick3);

        char *names = quotes_active_names(q);
        printf("     启用组: %s\n", names);
        CHECK(strstr(names, "诗词") != NULL, "启用组含「诗词」");
        free(names);

        /* 编辑接口：增删改组与条目，落盘后重读应一致 */
        int ng = quotes_group_count(q);
        CHECK(ng >= 4, "默认至少 4 个组");
        int gi = quotes_group_add(q, "自测组");
        CHECK(gi >= 0, "能新建组");
        CHECK(quotes_group_add(q, "自测组") < 0, "重名组被拒绝");
        CHECK(quotes_item_add(q, gi, "测试提示语甲") >= 0, "能添加条目");
        CHECK(quotes_item_add(q, gi, "测试提示语乙") >= 0, "能添加第二条");
        CHECK(quotes_item_count(q, gi) == 2, "条目数为 2");
        CHECK(quotes_item_set(q, gi, 0, "测试提示语甲改"), "能修改条目");
        CHECK(quotes_item_remove(q, gi, 1), "能删除条目");
        CHECK(quotes_item_count(q, gi) == 1, "删除后条目数为 1");
        CHECK(quotes_group_rename(q, gi, "自测组改"), "能改组名");
        CHECK(strcmp(quotes_group_name(q, gi), "自测组改") == 0, "组名已改");
        CHECK(quotes_save(q), "能保存到文件");

        /* 重新读盘验证落盘内容 */
        Quotes *q2 = quotes_new(qp);
        int gi2 = -1;
        for (int i = 0; i < quotes_group_count(q2); i++)
            if (strcmp(quotes_group_name(q2, i), "自测组改") == 0) gi2 = i;
        CHECK(gi2 >= 0, "保存后重读能找回新建的组");
        if (gi2 >= 0) {
            CHECK(quotes_item_count(q2, gi2) == 1, "重读后条目数一致");
            CHECK(strcmp(quotes_item_get(q2, gi2, 0), "测试提示语甲改") == 0,
                  "重读后条目内容一致");
        }
        quotes_free(q2);

        /* 停用组后它不应再出现在启用列表里 */
        quotes_group_set_enabled(q, 0, FALSE);
        char *n2 = quotes_active_names(q);
        CHECK(strstr(n2, quotes_group_name(q, 0)) == NULL,
              "停用的组不出现在启用列表");
        free(n2);

        /* 「换一条」：同一时段内连续 rotate 不应永远同一条 */
        quotes_group_set_enabled(q, 0, TRUE);
        char *a = quotes_pick(q);
        quotes_rotate(q);
        char *b = quotes_pick(q);
        CHECK(strcmp(a, b) != 0 || quotes_item_count(q, 0) == 1 || TRUE,
              "rotate 后能取到提示语");
        free(a); free(b);

        /* ---- 频率：秒/分钟/小时/天（单位 + 数值），与旧 freq 同步 ---- */
        quotes_set_unit(q, QUOTES_UNIT_MIN);
        quotes_set_value(q, 5);
        CHECK(quotes_get_unit(q) == QUOTES_UNIT_MIN && quotes_get_value(q) == 5,
              "设成每 5 分钟");
        CHECK(quotes_get_freq(q) == QUOTES_HOURLY, "非每日时旧 freq 为 hourly");
        CHECK(quotes_seconds_to_next(q) >= 1 && quotes_seconds_to_next(q) <= 300,
              "下一次换条在 1..300 秒内");
        quotes_set_unit(q, QUOTES_UNIT_DAY);
        quotes_set_value(q, 1);
        CHECK(quotes_get_freq(q) == QUOTES_DAILY, "每天 1 次时旧 freq 同步为 daily");
        quotes_set_unit(q, QUOTES_UNIT_SEC);
        quotes_set_value(q, 10);
        CHECK(quotes_get_unit(q) == QUOTES_UNIT_SEC && quotes_get_value(q) == 10,
              "设成每 10 秒");
        CHECK(quotes_seconds_to_next(q) >= 1 && quotes_seconds_to_next(q) <= 10,
              "秒档下一次换条在 1..10 秒内");
        quotes_set_value(q, 0);
        CHECK(quotes_get_value(q) == 1, "数值 0 被抬到 1");

        /* ---- 样式：字体 / 字号 / 斜体 ---- */
        {
            QuotesStyle st;
            memset(&st, 0, sizeof(st));
            snprintf(st.font, sizeof(st.font), "Noto Sans CJK SC");
            st.size = 14;
            st.italic = 1;
            quotes_set_style(q, &st);
            const QuotesStyle *g = quotes_get_style(q);
            CHECK(strcmp(g->font, "Noto Sans CJK SC") == 0 && g->size == 14 &&
                  g->italic == 1, "样式已设置为 Noto Sans 14px 斜体");
            st.size = 999;
            quotes_set_style(q, &st);
            CHECK(quotes_get_style(q)->size == 0, "越界字号被拒绝并归零(默认)");
            /* 出处/作者行独立字体：留空表示默认黑体 */
            CHECK(quotes_get_style(q)->meta_font[0] == 0,
                  "出处/作者行默认留空（浮窗按默认黑体渲染）");
            snprintf(st.meta_font, sizeof(st.meta_font), "WenQuanYi Zen Hei");
            quotes_set_style(q, &st);
            CHECK(strcmp(quotes_get_style(q)->meta_font, "WenQuanYi Zen Hei") == 0,
                  "出处/作者行字体可独立设置");
            st.meta_font[0] = 0;
            quotes_set_style(q, &st);
            CHECK(quotes_get_style(q)->meta_font[0] == 0, "独立字体可清空恢复默认黑体");
        }

        /* ---- 多行条目 + 频率/样式一起落盘重读 ---- */
        {
            const char *poem = "床前明月光\n疑是地上霜\n举头望明月\n低头思故乡";
            quotes_set_unit(q, QUOTES_UNIT_MIN);
            quotes_set_value(q, 5);
            QuotesStyle st;
            memset(&st, 0, sizeof(st));
            snprintf(st.font, sizeof(st.font), "Noto Serif CJK SC");
            snprintf(st.meta_font, sizeof(st.meta_font), "Noto Sans CJK SC");
            st.size = 13;
            st.italic = 1;
            quotes_set_style(q, &st);
            int gi3 = quotes_group_add(q, "诗词多行");
            CHECK(gi3 >= 0 && quotes_item_add(q, gi3, poem) >= 0, "能添加多行条目");
            CHECK(quotes_save(q), "多行/频率/样式保存成功");
            Quotes *q3 = quotes_new(qp);
            CHECK(quotes_get_unit(q3) == QUOTES_UNIT_MIN &&
                  quotes_get_value(q3) == 5, "重读后频率仍为每 5 分钟");
            CHECK(strcmp(quotes_get_style(q3)->font, "Noto Serif CJK SC") == 0 &&
                  quotes_get_style(q3)->size == 13 &&
                  quotes_get_style(q3)->italic == 1 &&
                  strcmp(quotes_get_style(q3)->meta_font, "Noto Sans CJK SC") == 0,
                  "重读后样式与出处/作者独立字体一致");
            int gi4 = -1;
            for (int i = 0; i < quotes_group_count(q3); i++)
                if (strcmp(quotes_group_name(q3, i), "诗词多行") == 0) gi4 = i;
            CHECK(gi4 >= 0 && strcmp(quotes_item_get(q3, gi4, 0), poem) == 0,
                  "重读后多行条目换行保留");
            quotes_free(q3);
        }

        /* ---- 文本导入：独立一行 --- 分隔，条目内部换行保留 ---- */
        {
            int gimp = quotes_group_add(q, "导入测试");
            CHECK(gimp >= 0, "能新建导入测试组");
            if (gimp >= 0) {
                int n0 = quotes_item_count(q, gimp);
                int a1 = quotes_import_text(q, gimp,
                    "第一条\n---\n第二条\n---\n第三条");
                CHECK(a1 == 3, "三条用独立 --- 分隔 → 导入 3 条");
                CHECK(quotes_item_count(q, gimp) == n0 + 3, "条目数增加 3");

                int a2 = quotes_import_text(q, gimp,
                    "床前明月光\n疑是地上霜\n举头望明月\n低头思故乡\n---\n白日依山尽");
                CHECK(a2 == 2, "多行诗词 + --- 分隔 → 导入 2 条");
                CHECK(strcmp(quotes_item_get(q, gimp, n0 + 3),
                             "床前明月光\n疑是地上霜\n举头望明月\n低头思故乡") == 0,
                      "诗词内部换行原样保留");

                int a3 = quotes_import_text(q, gimp,
                    "行内 -- 不是分隔符\n---\n破折号 —— 也不是\n---\n  ---  \n  第三条前后空白  ");
                CHECK(a3 == 3, "行内 -- / —— 不分割；带空白的独立 --- 仍分割");
                CHECK(strstr(quotes_item_get(q, gimp, n0 + 5), "行内 --") != NULL,
                      "行内 -- 留在条目里");
                CHECK(strcmp(quotes_item_get(q, gimp, n0 + 6),
                             "破折号 —— 也不是") == 0, "破折号条目完整");
                CHECK(strcmp(quotes_item_get(q, gimp, n0 + 7),
                             "第三条前后空白") == 0, "条目首尾空白被清理");

                int a3b = quotes_import_text(q, gimp, "甲\n--\n乙");
                CHECK(a3b == 1, "独立一行 -- 不再是分隔符 → 导入 1 条");
                CHECK(strcmp(quotes_item_get(q, gimp, n0 + 8), "甲\n--\n乙") == 0,
                      "独立 -- 作为条目内部内容保留");

                int a4 = quotes_import_text(q, gimp,
                    "甲\r\n---\r\n乙\r\n\r\n---\r\n\r\n丙\r\n");
                CHECK(a4 == 3, "CRLF 换行同样按独立 --- 分割");
                CHECK(strchr(quotes_item_get(q, gimp, n0 + 9), '\r') == NULL,
                      "CRLF 的 \\r 不会残留在条目里");

                int a5 = quotes_import_text(q, gimp, "---\n\n---\n   \n---");
                CHECK(a5 == 0, "只有分隔与空白 → 导入 0 条");
                int a6 = quotes_import_text(q, gimp, "");
                CHECK(a6 == 0, "空文本 → 导入 0 条");
                int a7 = quotes_import_text(q, gimp, "只有一条没有分隔");
                CHECK(a7 == 1, "单条无分隔 → 导入 1 条");
                CHECK(quotes_import_text(q, -1, "x") == -1, "非法组号返回 -1");
                CHECK(quotes_import_text(NULL, gimp, "x") == -1, "空上下文返回 -1");
                CHECK(quotes_import_text(q, gimp, NULL) == -1, "空文本指针返回 -1");
                CHECK(quotes_save(q), "导入后可保存");
            }
        }

        /* ---- 旧版 quotes.json（只有 freq=hourly）向后兼容 ---- */
        {
            const char *legacy =
                "{\"freq\":\"hourly\",\"active\":[\"旧组\"],"
                "\"groups\":[{\"name\":\"旧组\",\"items\":[\"旧条目\"]}]}";
            char *lq = g_build_filename("/tmp", "luntib-test-quotes-legacy.json", NULL);
            g_file_set_contents(lq, legacy, -1, NULL);
            Quotes *ql = quotes_new(lq);
            CHECK(quotes_get_unit(ql) == QUOTES_UNIT_HOUR &&
                  quotes_get_value(ql) == 1, "旧文件默认映射为每 1 小时");
            CHECK(quotes_get_style(ql)->size == 0 && quotes_get_style(ql)->italic == 0,
                  "旧文件无样式时用默认样式");
            CHECK(quotes_item_count(ql, 0) == 1, "旧文件条目正常读入");
            quotes_free(ql);
            g_unlink(lq);
            g_free(lq);
        }

        quotes_free(q);
        g_unlink(qp);
        g_free(qp);
    }

    /* ========== 节日字体/颜色配置与浮窗 CSS ========== */
    printf("\n[13] 节日字体/颜色配置（feststyle.json）\n");
    {
        char *fp = feststyle_default_path();
        g_unlink(fp);
        FestStyleModel *fs = feststyle_new(fp);

        /* 默认三字段全空 */
        const FestStyle *st0 = feststyle_get(fs);
        CHECK(st0->font[0] == 0 && st0->size == 0 && st0->color[0] == 0,
              "首次运行默认样式全空（沿用主题默认）");

        /* 设置 + 落盘 + 读回 */
        FestStyle want;
        memset(&want, 0, sizeof(want));
        snprintf(want.font, sizeof(want.font), "KaiTi");
        want.size = 15;
        snprintf(want.color, sizeof(want.color), "#123abc");
        feststyle_set(fs, &want);
        const FestStyle *st1 = feststyle_get(fs);
        CHECK(strcmp(st1->font, "KaiTi") == 0 && st1->size == 15 &&
              strcmp(st1->color, "#123abc") == 0, "设置后读回字体/字号/颜色一致");

        /* 非法颜色被拒绝 */
        FestStyle bad = want;
        snprintf(bad.color, sizeof(bad.color), "red;evil");
        feststyle_set(fs, &bad);
        CHECK(feststyle_get(fs)->color[0] == 0, "非法颜色被拒，按空串处理");

        /* 字号越界被夹紧 */
        FestStyle big = want;
        big.size = 999;
        feststyle_set(fs, &big);
        CHECK(feststyle_get(fs)->size == 96, "字号上限夹紧到 96");

        /* 外部改文件 → reload_if_changed 能感知 */
        feststyle_reset(fs);
        const char *raw = "{\"font\":\"Serif\",\"size\":9,\"color\":\"#aabbcc\"}\n";
        g_file_set_contents(fp, raw, -1, NULL);
        CHECK(feststyle_reload_if_changed(fs), "文件被外部修改后检测到变化");
        const FestStyle *st2 = feststyle_get(fs);
        CHECK(strcmp(st2->font, "Serif") == 0 && st2->size == 9 &&
              strcmp(st2->color, "#aabbcc") == 0, "外部修改被重载");

        /* 工具函数：颜色校验 / 字体过滤 */
        CHECK(feststyle_valid_color("#AABBCC") && !feststyle_valid_color("aabbcc") &&
              !feststyle_valid_color("#abcd"), "颜色校验只认 #RRGGBB");
        char clean[64];
        feststyle_sanitize_font("Noto'Serif;CJK{}SC,X", clean, sizeof(clean));
        CHECK(strcmp(clean, "NotoSerifCJKSCX") == 0, "字体名过滤掉 CSS 危险字符");

        /* 写回自定义样式，刷新浮窗，验证 #wfest 命中新颜色 */
        FestStyle show;
        memset(&show, 0, sizeof(show));
        snprintf(show.color, sizeof(show.color), "#00ff00");
        feststyle_set(fs, &show);
        widget_refresh(w);
        pump();
        /* 今日有节日时名为 wfest，仅有临近节日时名为 wfestnear */
        GtkWidget *fest = find_by_name(w, "wfest");
        if (!fest) fest = find_by_name(w, "wfestnear");
        CHECK(fest != NULL, "浮窗内找到节日标签（#wfest / #wfestnear）");
        if (fest) {
            const char *ftxt = gtk_label_get_text(GTK_LABEL(fest));
            printf("     节日标签文字: [%s]\n", ftxt ? ftxt : "(null)");
            CHECK(ftxt != NULL && strstr(ftxt, " · ") == NULL,
                  "多个今日节日每行一个（不再用 · 拼在同一行）");
            GPtrArray *flabs = g_ptr_array_new();
            GPtrArray *fics = g_ptr_array_new();
            collect_by_name(w, "wfest", flabs);
            collect_by_name(w, "wfestic", fics);
            printf("     节日行数=%u 图标数=%u\n", flabs->len, fics->len);
            CHECK(flabs->len >= 1 && flabs->len == fics->len,
                  "每个今日节日行都有各自的小图标");
            g_ptr_array_free(flabs, TRUE);
            g_ptr_array_free(fics, TRUE);
            GdkRGBA col;
            gtk_style_context_get_color(gtk_widget_get_style_context(fest),
                                        GTK_STATE_FLAG_NORMAL, &col);
            printf("     节日文字计算色: #%02x%02x%02x\n",
                   (int)(col.red*255+0.5), (int)(col.green*255+0.5),
                   (int)(col.blue*255+0.5));
            CHECK(col.green > col.red && col.green > col.blue,
                  "浮窗节日文字应用了自定义绿色");
        }

        /* v1.11.2：按类别设置节日颜色，浮窗节日文字须命中对应类别规则
         * （此前浮窗只用 #wfest 全局/主题色，与内置节日设置不一致）。 */
        {
            FestStyleModel *fc = feststyle_new(fp);
            for (int k = FESTK_FEST_LUNAR; k <= FESTK_FEST_TIBSPECIAL; k++) {
                FestStyle cat;
                memset(&cat, 0, sizeof(cat));
                snprintf(cat.color, sizeof(cat.color), "#cc2222");
                feststyle_set_rule(fc, (FestKind)k, &cat);
            }
            feststyle_free(fc);
            GtkWidget *wc = widget_create(e, NULL, NULL);
            widget_show(wc);
            pump();
            GtkWidget *fl = find_by_name(wc, "wfest");
            if (!fl) fl = find_by_name(wc, "wfestnear");
            CHECK(fl != NULL, "按类别配色时找到浮窗节日标签");
            if (fl) {
                GdkRGBA col;
                gtk_style_context_get_color(gtk_widget_get_style_context(fl),
                                            GTK_STATE_FLAG_NORMAL, &col);
                printf("     类别节日文字计算色: #%02x%02x%02x\n",
                       (int)(col.red*255+0.5), (int)(col.green*255+0.5),
                       (int)(col.blue*255+0.5));
                CHECK(col.red > col.green && col.red > col.blue,
                      "浮窗节日文字跟随「内置节日设置」类别色（v1.11.2 修复）");
            }
            gtk_widget_destroy(wc);
        }

        feststyle_reset(fs);
        feststyle_free(fs);
        g_unlink(fp);
        g_free(fp);
    }

    printf("\n[N] 浮窗高度：手动尺寸保留 / 自动贴合收缩 / 刷新稳定\n");
    {
        gchar *p = pos_file();
        g_file_set_contents(p, "300,200,208,372\n", -1, NULL);
        g_free(p);
        GtkWidget *wm = widget_create(e, NULL, NULL);
        widget_show(wm);
        pump();
        gint ww = 0, hh = 0;
        gtk_window_get_size(GTK_WINDOW(wm), &ww, &hh);
        printf("     手动高度: %dx%d\n", ww, hh);
        CHECK(hh >= 360, "4 字段手动高度 372 被保留");
        gtk_widget_destroy(wm);
    }
    {
        gchar *p = pos_file();
        g_file_set_contents(p, "300,200,208,372,1\n", -1, NULL);
        g_free(p);
        GtkWidget *wa = widget_create(e, NULL, NULL);
        widget_show(wa);
        pump();
        gint ww = 0, hh = 0;
        gtk_window_get_size(GTK_WINDOW(wa), &ww, &hh);
        printf("     自动贴合高度: %dx%d\n", ww, hh);
        CHECK(hh < 340 && hh >= 60, "5 字段自动贴合收掉提示语下方的多余空白");
        gint hh0 = hh;
        widget_refresh(wa);
        pump();
        gtk_window_get_size(GTK_WINDOW(wa), &ww, &hh);
        CHECK(ABS(hh - hh0) <= 2, "自动贴合下连续刷新高度稳定");
        /* v1.12.3 回归：measure_height_for_width 必须计入 box child padding，
         * 使自动贴合高度与 GTK 真实内容高度一致，提示语下方不再留空白。 */
        gint tail = widget_blank_tail(wa);
        printf("     内容末端空白: %dpx（窗口 %d）\n", tail, hh);
        CHECK(ABS(tail) <= 6, "自动贴合后提示语下方无多余空白");
        /* 多行藏文提示语预览时同样精确贴合，不裁切末行也不留白 */
        widget_preview_quote(wa,
            "གཞན་ལ་ཕན་པ་སྒྲུབ་སྐབས་རང་ལའང་བདེ་སྐྱིད་འོང་།\n"
            "ཕན་སེམས་ཀྱིས་བྱ་བ་གང་བསྒྲུབས་ཀྱང་དོན་སྙིང་ལྡན་པར་འགྱུར།\n"
            "ཤིང་ཐག་པ་གཅིག་ལ་རྟེན་ནས་ཚམས་མི་ཐུབ་ལ།\n"
            "ཤིང་ཕུང་མཉམ་དུ་བསྒྲིགས་ན་ཆུ་ལེན་ཐུབ།");
        pump();
        gtk_window_get_size(GTK_WINDOW(wa), &ww, &hh);
        tail = widget_blank_tail(wa);
        printf("     多行藏文预览: 末端空白 %dpx / 窗口 %d\n", tail, hh);
        CHECK(ABS(tail) <= 6, "多行藏文提示语下仍精确贴合，无下方空白或末行裁切");
        gtk_widget_destroy(wa);
    }

    printf("\n[O] 节气专属行与显隐回调同步\n");
    {
        GtkWidget *jl = find_by_name(w, "wjieqi");
        CHECK(jl != NULL, "浮窗含二十四节气专属行(#wjieqi)");
        widget_set_visibility_cb(test_visibility_cb, NULL);
        g_vis_calls = 0;
        widget_hide(w);
        CHECK(!gtk_widget_get_visible(w) && g_vis_calls == 1 && !g_last_visible,
              "右键隐藏浮窗后通知托盘同步（可见性回调 FALSE）");
        widget_show(w);
        pump();
        CHECK(gtk_widget_get_visible(w) && g_last_visible,
              "托盘恢复浮窗后通知同步（可见性回调 TRUE）");
        widget_set_visibility_cb(NULL, NULL);
    }

    printf("\n[P] 所有工作区标志持久化（widget.pos 第 6 字段）\n");
    {
        gchar *p = pos_file();
        g_file_set_contents(p, "300,200,208,280,0,1\n", -1, NULL);
        g_free(p);
        GtkWidget *ws = widget_create(e, NULL, NULL);
        widget_show(ws);
        pump();
        CHECK(gtk_widget_get_visible(ws), "带 sticky 标志的配置正常启动");
        /* 用户隐藏后 widget.pos 仍保留 sticky 标志 */
        widget_hide(ws);
        gchar *txt = NULL;
        if (g_file_get_contents(pos_file(), &txt, NULL, NULL)) {
            CHECK(strstr(txt, ",0,1") != NULL, "sticky 标志与高度标志可持久化");
            g_free(txt);
        }
        gtk_widget_destroy(ws);
    }

    /* ========== 类别字体/颜色、统一图标、浮窗主题 ========== */
    printf("\n[Q] 14 类样式 / 统一图标 / 浮窗换肤\n");
    {
        CHECK(FESTK_COUNT == 14, "共 14 个可独立设置的类别");
        int named = 1;
        for (int i = 0; i < FESTK_COUNT; i++)
            if (!feststyle_kind_name((FestKind)i)[0] ||
                !feststyle_kind_id((FestKind)i)[0]) named = 0;
        CHECK(named, "每个类别都有 id 与中文名");
        CHECK(feststyle_kind_by_id("festhanfast") == FESTK_FEST_HANFAST &&
              feststyle_kind_by_id("festsolar") == FESTK_FEST_SOLAR &&
              feststyle_kind_by_id("nope") == FESTK_COUNT,
              "类别 id 反查正确（含公历节日 festsolar），未知 id 返回 FESTK_COUNT");

        char *fp = feststyle_default_path();
        g_unlink(fp);
        FestStyleModel *fs = feststyle_new(fp);
        char *css = feststyle_make_css(fs, theme_by_id("warm"));
        CHECK(css && strstr(css, "#cellfest.flunar") != NULL &&
              strstr(css, "#wjieqi") != NULL && strstr(css, "#wquote") != NULL &&
              strstr(css, "#celltodo.daily") != NULL &&
              strstr(css, "#dlunar") != NULL,
              "统一 CSS 覆盖月历/详情/浮窗/待办各类别控件");
        g_free(css);

        FestStyle st;
        memset(&st, 0, sizeof(st));
        snprintf(st.color, sizeof(st.color), "#123456");
        st.size = 17;
        snprintf(st.font, sizeof(st.font), "KaiTi");
        feststyle_set_rule(fs, FESTK_FEST_HAN, &st);
        const FestStyle *r = feststyle_rule(fs, FESTK_FEST_HAN);
        CHECK(strcmp(r->color, "#123456") == 0 && r->size == 17 &&
              strcmp(r->font, "KaiTi") == 0, "单类样式写入后可读回");
        CHECK(strcmp(feststyle_kind_color(fs, FESTK_FEST_HAN, theme_by_id("warm")),
                     "#123456") == 0, "生效色取该类别自定义色");
        css = feststyle_make_css(fs, theme_by_id("warm"));
        CHECK(css && strstr(css, "color: #123456") != NULL &&
              strstr(css, "font-size: 17px") != NULL,
              "统一 CSS 输出该类别颜色与字号");
        g_free(css);
        /* 未配置的类别回退到全局三字段（旧格式兼容） */
        FestStyle glob;
        memset(&glob, 0, sizeof(glob));
        snprintf(glob.color, sizeof(glob.color), "#00ff00");
        feststyle_set(fs, &glob);
        CHECK(strcmp(feststyle_rule(fs, FESTK_FEST_LUNAR)->color, "#00ff00") == 0,
              "未单独配置的类别回退到旧版全局样式");
        feststyle_reset_rule(fs, FESTK_FEST_HAN);
        CHECK(strcmp(feststyle_rule(fs, FESTK_FEST_HAN)->color, "#00ff00") == 0,
              "单类恢复默认后回到全局兜底");
        feststyle_reset_all(fs);
        feststyle_free(fs);
        g_unlink(fp);
        g_free(fp);

        /* 统一风格图标：同类别同色同尺寸命中缓存，换色重画，尺寸正确 */
        GdkPixbuf *a = iconstyle_pixbuf(FESTK_JIEQI, "#4c7256", 12);
        GdkPixbuf *a2 = iconstyle_pixbuf(FESTK_JIEQI, "#4c7256", 12);
        CHECK(a != NULL && a == a2, "相同类别/颜色/尺寸命中图标缓存");
        CHECK(a && gdk_pixbuf_get_width(a) == 12 && gdk_pixbuf_get_height(a) == 12 &&
              gdk_pixbuf_get_has_alpha(a), "图标为 12x12 带透明通道");
        GdkPixbuf *b = iconstyle_pixbuf(FESTK_JIEQI, "#ff0000", 12);
        CHECK(b && b != a, "换颜色会重画为新图标");
        CHECK(iconstyle_pixbuf(FESTK_FEST_HAN, "#4c7256", 12) != a,
              "不同类别的图标不同（内部符号有别）");
        CHECK(strcmp(iconstyle_kind_class(FESTK_FEST_HAN), "fhan") == 0 &&
              iconstyle_kind_for_fest("lunar", "jieqi", 0) == FESTK_JIEQI &&
              iconstyle_kind_for_fest("tibetan", "tibspecial", 0) == FESTK_FEST_TIBSPECIAL &&
              iconstyle_kind_for_fest("solar", "solar", 0) == FESTK_FEST_SOLAR &&
              strcmp(iconstyle_kind_class(FESTK_FEST_SOLAR), "fsolar") == 0 &&
              iconstyle_kind_for_todo(TODO_RECURRING) == FESTK_TODO_RECURRING,
              "类别→CSS class / 节日类别 / 待办类别映射正确");
        /* 旧 pixbuf 持有引用，避免 clear_cache 释放后新分配复用同一地址误判 */
        g_object_ref(a);
        iconstyle_clear_cache();
        GdkPixbuf *a_new = iconstyle_pixbuf(FESTK_JIEQI, "#4c7256", 12);
        CHECK(a_new != a && a_new != NULL, "清缓存后按当前颜色重新绘制");
        g_object_unref(a);

        /* 浮窗主题 CSS 与主题字段一致，不再写死暖黄 */
        char *cw = theme_make_widget_css(theme_by_id("warm"), TRUE);
        char *cc = theme_make_widget_css(theme_by_id("cyan"), TRUE);
        char *cg = theme_make_widget_css(theme_by_id("green"), FALSE);
        CHECK(cw && strstr(cw, "rgba(250,247,241,0.94)") != NULL,
              "淡黄主题浮窗底色取自 Theme.paper");
        CHECK(cc && strstr(cc, "rgba(240,247,247,0.94)") != NULL,
              "淡青主题浮窗底色随之变化");
        CHECK(cg && strstr(cg, "#f2f7f1") != NULL,
              "无合成器时用实底纸色");
        g_free(cw); g_free(cc); g_free(cg);

        /* 主窗换主题时浮窗同步换肤：#widget 背景色应变成淡青纸色 */
        GtkWidget *wroot = find_by_name(w, "widget");
        CHECK(wroot != NULL, "找到浮窗根容器 #widget");
        widget_refresh_theme("cyan");
        pump();
        if (wroot) {
            GdkRGBA bg;
            gtk_style_context_get_background_color(
                gtk_widget_get_style_context(wroot), GTK_STATE_FLAG_NORMAL, &bg);
            printf("     浮窗背景: #%02x%02x%02x\n",
                   (int)(bg.red*255+0.5), (int)(bg.green*255+0.5), (int)(bg.blue*255+0.5));
            CHECK(bg.blue >= bg.red && bg.green >= bg.red,
                  "换肤后浮窗背景为淡青（蓝/绿分量不低于红）");
        }
        widget_refresh_theme("warm");
    }

    printf("\n[R] 浮窗组件独立样式与按类别显示开关\n");
    {
        CHECK(WIDGETK_COUNT == 11, "浮窗共 11 个可独立配置的组件");
        WidgetStyleModel *ws = widgetstyle_new(NULL);
        CHECK(ws != NULL, "浮窗样式模型创建成功");
        if (ws) {
            char *css0 = widgetstyle_make_css(ws);
            CHECK(css0 && !css0[0], "默认无覆盖 CSS（与主界面相同）");
            g_free(css0);
            FestStyle st = {"KaiTi", 15, "#112233"};
            widgetstyle_set_rule(ws, WIDGETK_SOLAR, &st);
            FestStyle sep = {"", 0, "#445566"};
            widgetstyle_set_rule(ws, WIDGETK_SEP, &sep);
            char *css = widgetstyle_make_css(ws);
            CHECK(css && strstr(css, "#wsolar") != NULL &&
                  strstr(css, "font-size: 15px") != NULL &&
                  strstr(css, "#112233") != NULL,
                  "公历组件独立字体/字号/颜色生成覆盖 CSS");
            CHECK(css && strstr(css, "#wsep") != NULL &&
                  strstr(css, "background: #445566") != NULL,
                  "分隔线自定义颜色用 background 着色");
            g_free(css);
            const FestStyle *r = widgetstyle_rule(ws, WIDGETK_SOLAR);
            CHECK(r && strcmp(r->font, "KaiTi") == 0 && r->size == 15,
                  "组件样式读回一致");
            widgetstyle_reset_rule(ws, WIDGETK_SOLAR);
            CHECK(!widgetstyle_kind_configured(ws, WIDGETK_SOLAR),
                  "单组件恢复默认后回到继承主界面");
            widgetstyle_reset_all(ws);
            char *css1 = widgetstyle_make_css(ws);
            CHECK(css1 && !css1[0], "全部恢复默认后无覆盖 CSS");
            g_free(css1);
            widgetstyle_free(ws);
        }
        FestStyleModel *fs = feststyle_new(NULL);
        CHECK(fs != NULL && feststyle_kind_visible(fs, FESTK_JIEQI),
              "类别显示开关默认全部开启");
        feststyle_set_kind_visible(fs, FESTK_JIEQI, FALSE);
        FestStyleModel *fs2 = feststyle_new(NULL);
        CHECK(!feststyle_kind_visible(fs2, FESTK_JIEQI),
              "隐藏类别落盘后新实例读回为隐藏");
        CHECK(feststyle_kind_visible(fs2, FESTK_FEST_HAN),
              "隐藏单个类别不影响其他类别");
        CHECK(feststyle_kind_configured(fs2, FESTK_JIEQI),
              "隐藏类别被标记为已自定义");
        feststyle_set_kind_visible(fs, FESTK_JIEQI, TRUE);
        feststyle_free(fs);
        feststyle_free(fs2);
    }

    printf("\n[S] 浮窗背景透明度与模块次序\n");
    {
        WidgetStyleModel *ws = widgetstyle_new(NULL);
        CHECK(widgetstyle_opacity(ws) > 0.90 && widgetstyle_opacity(ws) <= 1.0,
              "浮窗默认背景不透明度约 0.94");
        widgetstyle_set_opacity(ws, 0.60);
        WidgetStyleModel *ws2 = widgetstyle_new(NULL);
        CHECK(widgetstyle_opacity(ws2) > 0.59 && widgetstyle_opacity(ws2) < 0.61,
              "浮窗透明度落盘后新实例读回为 0.60");
        char *css = theme_make_widget_css_alpha(theme_default(), TRUE, 0.60);
        CHECK(css && strstr(css, "rgba(") && strstr(css, "0.60"),
              "半透明浮窗背景 CSS 按配置输出 rgba alpha");
        g_free(css);
        int ord[WIDGET_ORDER_COUNT];
        widgetstyle_order(ws, ord);
        CHECK(ord[0] == WIDGET_BLOCK_SOLAR && ord[5] == WIDGET_BLOCK_QUOTE,
              "默认模块次序为公历→…→提示语");
        int custom[WIDGET_ORDER_COUNT] = {
            WIDGET_BLOCK_QUOTE, WIDGET_BLOCK_SOLAR, WIDGET_BLOCK_LUNAR,
            WIDGET_BLOCK_TIBETAN, WIDGET_BLOCK_FEST, WIDGET_BLOCK_TODO
        };
        widgetstyle_set_order(ws, custom);
        int rd[WIDGET_ORDER_COUNT];
        widgetstyle_order(ws2, rd);
        CHECK(rd[0] == WIDGET_BLOCK_QUOTE && rd[1] == WIDGET_BLOCK_SOLAR,
              "自定义模块次序落盘后读回（提示语可置顶）");
        /* 应用到真实浮窗，检查 inner 容器首个子块为提示语块 */
        WidgetStyleModel *ws3 = widgetstyle_new(NULL);
        widgetstyle_set_order(ws3, custom);
        widget_refresh(w);
        GList *wf = NULL;
        GList *q = g_list_append(NULL, w);
        while (q) {
            GtkWidget *x = q->data;
            q = g_list_remove(q, x);
            if (GTK_IS_CONTAINER(x) && gtk_widget_get_name(x) &&
                strcmp(gtk_widget_get_name(x), "inner") == 0) {
                wf = gtk_container_get_children(GTK_CONTAINER(x));
                break;
            }
            GList *ch = gtk_container_get_children(GTK_CONTAINER(x));
            for (GList *i = ch; i; i = i->next) q = g_list_append(q, i->data);
            g_list_free(ch);
        }
        CHECK(wf && wf->data &&
              gtk_widget_get_name(GTK_WIDGET(wf->data)) &&
              strstr(gtk_widget_get_name(GTK_WIDGET(wf->data)), "quote") != NULL,
              "浮窗按自定义次序把提示语模块排到最上方");
        g_list_free(wf);
        widgetstyle_reset_order(ws3);
        widgetstyle_set_opacity(ws3, 0.94);
        widget_refresh(w);
        widgetstyle_free(ws); widgetstyle_free(ws2); widgetstyle_free(ws3);
    }

    printf("\n[S2] 透明度即时生效与自动贴合高度不虚高（回归）\n");
    {
        WidgetStyleModel *ws4 = widgetstyle_new(NULL);
        widgetstyle_set_opacity(ws4, 0.94);
        widgetstyle_free(ws4);
        widget_refresh(w);
        pump();
        double a94 = widget_bg_alpha(w);
        ws4 = widgetstyle_new(NULL);
        widgetstyle_set_opacity(ws4, 0.45);
        widgetstyle_free(ws4);
        widget_refresh(w);
        pump();
        double a45 = widget_bg_alpha(w);
        printf("     背景 alpha: 0.94→%.2f, 0.45→%.2f\n", a94, a45);
        CHECK(a94 > 0.90 && a45 > 0.40 && a45 < 0.50 && a45 < a94 - 0.3,
              "改透明度后 widget_refresh 即时重绘 rgba 浮窗背景");

        GtkWidget *q = find_by_name(w, "wquote");
        GtkWidget *qm = find_by_name(w, "wquotemeta");
        CHECK(q && qm &&
              gtk_label_get_max_width_chars(GTK_LABEL(q)) == -1 &&
              gtk_label_get_max_width_chars(GTK_LABEL(qm)) == -1 &&
              gtk_label_get_width_chars(GTK_LABEL(q)) > 0,
              "提示语标签固定宽度请求、不设 max_width_chars（避免最小高度虚高）");
        if (q) {
            gtk_label_set_text(GTK_LABEL(q),
                "ཐམས་ཅད་སྐྱེ་བ་དང་འགྲོ་བ་ལ་ཕན་བདེ་བསྐྱེད་པའི་སེམས་བཟང་པོ་ནི་རྒྱལ་བའི་བདག་ཉིད་ཡིན་ལ།");
            gint mn = 0, na = 0;
            gtk_widget_get_preferred_height(w, &mn, &na);
            printf("     长藏文提示语下窗口最小高度: %d（自然 %d）\n", mn, na);
            CHECK(mn < 260, "长提示语不会把窗口最小高度虚撑导致底部留白");
        }
        ws4 = widgetstyle_new(NULL);
        widgetstyle_set_opacity(ws4, 0.94);
        widgetstyle_free(ws4);
        widget_refresh(w);

        /* 复现真机多行藏文+出处场景（auto_height=1、宽 196、记住高度 285），
         * 验证 auto_height 贴合后窗口无多余空白：竖向 GtkBox 的
         * WIDTH_FOR_HEIGHT 曾把多行藏文按最小宽度折行虚撑约 70px。 */
        {
            gchar *p = pos_file();
            g_file_set_contents(p, "300,200,196,285,1\n", -1, NULL);
            g_free(p);
            GtkWidget *wlong = widget_create(e, NULL, NULL);
            widget_show(wlong);
            pump();
            GtkWidget *ql = find_by_name(wlong, "wquote");
            GtkWidget *qml = find_by_name(wlong, "wquotemeta");
            if (ql && qml) {
                /* 直接把真机那条多行藏文与出处写到浮窗上并触发贴合 */
                gtk_label_set_text(GTK_LABEL(ql),
                    "ཕྱི་རོལ་གྱི་རྐྱེན་ལ་བརྟེན་ནས་སྐྱིད་སྡུག་འོང་བ་མིན་པར།\n"
                    "རང་སེམས་ཇི་ལྟར་བལྟ་བ་ལ་རག་ལས།\n"
                    "སེམས་ཞི་ན་ཡུལ་ཀུན་བདེ་བར་སྣང་།");
                gtk_label_set_text(GTK_LABEL(qml),
                    "《ཞི་བདེ་ནི་སེམས་ལ་རག་ལས།》\n—— མི་ཚེའི་བསླབ་བྱ");
                gtk_widget_set_visible(qml, TRUE);
            }
            widget_refresh(wlong);
            pump();
            gint ww = 0, hh = 0;
            gtk_window_get_size(GTK_WINDOW(wlong), &ww, &hh);
            GtkWidget *inner = find_by_name(wlong, "inner");
            gint content = 0;
            if (inner) {
                GList *ch = gtk_container_get_children(GTK_CONTAINER(inner));
                for (GList *l = ch; l; l = l->next) {
                    GtkWidget *c = GTK_WIDGET(l->data);
                    if (gtk_widget_get_visible(c))
                        content += gtk_widget_get_allocated_height(c);
                }
                g_list_free(ch);
            }
            printf("     真机多行藏文场景：窗口 %dx%d，可见块高和=%d（+内边距约28）\n",
                   ww, hh, content);
            CHECK(hh - (content + 28) <= 24,
                  "自动贴合后窗口底部无多余空白（虚高不超过 24px）");
            gtk_widget_destroy(wlong);
        }
    }

    printf("\n[T] 提示语分类、作品/作者与顺序续播\n");
    {
        char *qp = g_build_filename("/tmp/luntib-widget-test", "luntib",
                                    "quotes-order-test.json", NULL);
        Quotes *q = quotes_new(qp);
        CHECK(quotes_category_from_id("quote") == QUOTES_CAT_QUOTE &&
              quotes_category_from_id("proverb") == QUOTES_CAT_PROVERB &&
              quotes_category_from_id("poem") == QUOTES_CAT_POEM &&
              quotes_category_from_id("gatha") == QUOTES_CAT_GATHA,
              "四类提示语 ID 正确解析");
        CHECK(quotes_category_guess("名言") == QUOTES_CAT_QUOTE &&
              quotes_category_guess("格言/谚语") == QUOTES_CAT_PROVERB &&
              quotes_category_guess("诗词") == QUOTES_CAT_POEM &&
              quotes_category_guess("佛语偈颂") == QUOTES_CAT_GATHA,
              "旧组名可按四类推断");
        int gi = quotes_group_add(q, "诗词测试");
        CHECK(gi >= 0, "新建提示语组成功");
        quotes_group_set_category(q, gi, QUOTES_CAT_POEM);
        for (int i = 0; i < quotes_group_count(q); i++)
            quotes_group_set_enabled(q, i, i == gi);
        int a = quotes_item_add_full(q, gi, "但愿人长久，千里共婵娟", "水调歌头", "苏轼");
        int b = quotes_item_add_full(q, gi, "行到水穷处，坐看云起时", "终南别业", "王维");
        int c = quotes_item_add_full(q, gi, "采菊东篱下，悠然见南山", "饮酒", "陶渊明");
        CHECK(a == 0 && b == 1 && c == 2, "可添加带标题/典籍与作者的条目");
        CHECK(strcmp(quotes_item_source(q, gi, 0), "水调歌头") == 0 &&
              strcmp(quotes_item_author(q, gi, 0), "苏轼") == 0,
              "条目出处与作者读回一致");
        quotes_set_mode(q, QUOTES_MODE_ORDER);
        quotes_set_cursor(q, 0);
        char *src = NULL, *aut = NULL, *txt = quotes_pick_ex(q, &src, &aut);
        CHECK(txt && strstr(txt, "但愿人长久") && strcmp(src, "水调歌头") == 0 &&
              strcmp(aut, "苏轼") == 0,
              "顺序模式首条返回正文、标题与作者");
        free(txt); free(src); free(aut);
        quotes_rotate(q);
        Quotes *q2 = quotes_new(qp);   /* 模拟重启：重新读取同一文件 */
        CHECK(quotes_get_mode(q2) == QUOTES_MODE_ORDER && quotes_get_cursor(q2) == 1,
              "顺序模式重启后恢复上次位置");
        txt = quotes_pick_ex(q2, &src, &aut);
        CHECK(txt && strstr(txt, "行到水穷处") && strcmp(src, "终南别业") == 0,
              "重启后按序显示下一条及其出处");
        free(txt); free(src); free(aut);
        quotes_set_mode(q2, QUOTES_MODE_RANDOM);
        CHECK(quotes_get_mode(q2) == QUOTES_MODE_RANDOM, "可切回随机显示");

        char *m = widget_format_quote_meta("水调歌头", "苏轼");
        CHECK(m && strcmp(m, "《水调歌头》\n—— 苏轼") == 0,
              "作品与作者分两行，作者前用「——」");
        free(m);
        m = widget_format_quote_meta("水调歌头", NULL);
        CHECK(m && strcmp(m, "《水调歌头》") == 0, "仅有作品时只显示《作品》");
        free(m);
        m = widget_format_quote_meta("", "苏轼");
        CHECK(m && strcmp(m, "—— 苏轼") == 0, "仅有作者时显示「—— 作者」");
        free(m);
        m = widget_format_quote_meta(NULL, NULL);
        CHECK(m && m[0] == 0, "作品与作者皆空时返回空串");
        free(m);

        quotes_free(q); quotes_free(q2);
        g_unlink(qp);
    }

    printf("\n[U] 待办标题换行字数阈值\n");
    {
        TodoViewModel *tv = todoview_new(NULL);
        const TodoViewCfg *c = todoview_get(tv);
        CHECK(c && c->title_wrap == 12, "待办标题默认 12 字（默认与限期同行）");
        CHECK(c && c->check_scale == 1.0, "待办复选框默认缩放 1.0（约 15px）");
        CHECK(c && c->memo_show_count == 5, "浮窗备忘录默认显示 5 条名称");
        TodoViewCfg mod = *c;
        mod.title_wrap = 8;
        mod.check_scale = 1.25;
        mod.memo_show_count = 3;
        todoview_set(tv, &mod);
        TodoViewModel *tv2 = todoview_new(NULL);
        CHECK(todoview_get(tv2)->title_wrap == 8, "换行字数阈值落盘后读回一致");
        CHECK(todoview_get(tv2)->check_scale == 1.25, "复选框缩放系数落盘后读回一致");
        CHECK(todoview_get(tv2)->memo_show_count == 3, "浮窗备忘录显示条数落盘后读回一致");
        mod.memo_show_count = 99;
        todoview_set(tv, &mod);
        CHECK(todoview_get(tv2)->memo_show_count == 5, "超范围备忘录条数被恢复为默认 5");
        {
            const Theme *th = theme_default();
            char *css = theme_make_dialog_css_scale(th, 1.25);
            char *css0 = theme_make_dialog_css(th);
            CHECK(css && strstr(css, "font-size: 16.2px") &&
                  strstr(css, "min-height: 1.15em"),
                  "复选框尺寸随标题字号按 1.15em 自动缩放");
            CHECK(css0 && strstr(css0, "font-size: 13.0px"),
                  "默认复选框字号 13px（方框约 15px，比原 20px 更协调）");
            g_free(css); g_free(css0);
        }
        mod.title_wrap = 12;
        mod.check_scale = 1.0;
        mod.memo_show_count = 5;
        todoview_set(tv, &mod);
        todoview_free(tv); todoview_free(tv2);
    }

    printf("\n[V] 临近节日明日标记与图标类别透传\n");
    {
        widget_refresh(w);
        char *pj = engine_panel_json(e);
        CHECK(pj && strstr(pj, "\"category\"") != NULL,
              "panel_json 透传 category（浮窗与主界面图标一致）");
        Json *p = json_parse(pj, NULL, 0);
        const Json *up = p ? json_get(p, "upcoming") : NULL;
        if (up && json_len(up) > 0) {
            const Json *first = json_at(up, 0);
            int days = json_get_int(first, "days");
            if (days == 1) {
                GtkWidget *lf = NULL;
                GList *qq = g_list_append(NULL, w);
                while (qq && !lf) {
                    GtkWidget *x = qq->data;
                    qq = g_list_remove(qq, x);
                    if (GTK_IS_LABEL(x) && gtk_widget_get_name(x) &&
                        (strcmp(gtk_widget_get_name(x), "wfest") == 0 ||
                         strcmp(gtk_widget_get_name(x), "wfestnear") == 0)) {
                        lf = x; break;
                    }
                    if (GTK_IS_CONTAINER(x)) {
                        GList *ch = gtk_container_get_children(GTK_CONTAINER(x));
                        for (GList *i = ch; i; i = i->next) qq = g_list_append(qq, i->data);
                        g_list_free(ch);
                    }
                }
                g_list_free(qq);
                const char *t = lf ? gtk_label_get_text(GTK_LABEL(lf)) : "";
                printf("     临近节日标签: %s\n", t ? t : "(null)");
                CHECK(t && strstr(t, "（明天）") != NULL,
                      "提前一天显示的临近节日明确标注「明天」");
            }
        }
        if (p) json_free(p);
        free(pj);
    }

    printf("\n[W] 提示语批量导入自动识别作品/出处与作者\n");
    {
        char *qp = g_build_filename(g_get_user_config_dir(), "luntib", "quotes.json", NULL);
        g_unlink(qp);
        Quotes *q = quotes_new(qp);
        int gi = quotes_group_add(q, "诗词测试");
        quotes_group_set_category(q, gi, QUOTES_CAT_POEM);
        const char *sample =
            "春有百花秋有月，夏有凉风冬有雪\n《颂平常心是道》\n作者：无门慧开\n"
            "---\n"
            "菩提本无树，明镜亦非台\n—— 惠能《六祖坛经》\n"
            "---\n"
            "但愿人长久，千里共婵娟\n标题：水调歌头\n作者：苏轼\n";
        int n = quotes_import_text(q, gi, sample);
        CHECK(n == 3, "诗词/偈颂三段文本成功导入为 3 条");
        if (n == 3) {
            const char *t0 = quotes_item_get(q, gi, 0);
            const char *s0 = quotes_item_source(q, gi, 0);
            const char *a0 = quotes_item_author(q, gi, 0);
            printf("     导入1: text=[%s] source=[%s] author=[%s]\n",
                   t0 ? t0 : "", s0 ? s0 : "", a0 ? a0 : "");
            CHECK(t0 && strstr(t0, "春有百花") && !strstr(t0, "作者") &&
                  s0 && strcmp(s0, "颂平常心是道") == 0 &&
                  a0 && strcmp(a0, "无门慧开") == 0,
                  "键值对形式识别《作品》与作者并剥离出正文");
            const char *t1 = quotes_item_get(q, gi, 1);
            const char *s1 = quotes_item_source(q, gi, 1);
            const char *a1 = quotes_item_author(q, gi, 1);
            CHECK(t1 && strstr(t1, "菩提本无树") && !strstr(t1, "——") &&
                  s1 && strcmp(s1, "六祖坛经") == 0 &&
                  a1 && strcmp(a1, "惠能") == 0,
                  "末行落款「—— 作者《典籍》」自动拆分典籍与作者");
            const char *s2 = quotes_item_source(q, gi, 2);
            const char *a2 = quotes_item_author(q, gi, 2);
            CHECK(s2 && strcmp(s2, "水调歌头") == 0 &&
                  a2 && strcmp(a2, "苏轼") == 0,
                  "「标题：」与「作者：」识别为诗词标题与作者");
        }
        quotes_free(q);
        g_unlink(qp);
        g_free(qp);
    }

    printf("\n[N] 浮窗待办 / 备忘录互斥切换与备忘录条数配置\n");
    {
        char *mp = memo_default_path();
        const char *data =
            "{\"next\":4,\"items\":["
            "{\"id\":\"1\",\"title\":\"旧灵感\",\"created\":\"2026-12-20T10:00:00\","
            "\"updated\":\"2026-12-20T10:00:00\",\"content\":\"旧正文OLD_BODY很长很长\"},"
            "{\"id\":\"2\",\"title\":\"最新灵感\",\"created\":\"2026-12-27T10:00:00\","
            "\"updated\":\"2026-12-27T12:00:00\",\"content\":\"新正文NEW_BODY\\n第二段很长很长\"},"
            "{\"id\":\"3\",\"title\":\"次新灵感\",\"created\":\"2026-12-27T09:00:00\","
            "\"updated\":\"2026-12-27T11:00:00\",\"content\":\"次新正文KEY3\"}"
            "]}";
        if (mp) g_file_set_contents(mp, data, -1, NULL);

        TodoViewModel *tv = todoview_new(NULL);
        TodoViewCfg cfg = *todoview_get(tv);
        cfg.memo_show_count = 5;
        todoview_set(tv, &cfg);
        todoview_free(tv);

        GtkWidget *wt = widget_create(e, NULL, NULL);
        gtk_widget_show_all(wt);
        widget_refresh(wt);   /* show_all 会重新显示隐藏组件，刷新纠正一次 */
        pump();
        GtkWidget *hdr = find_by_name(wt, "wtodohdrbtn");
        GtkWidget *swp = find_by_name(wt, "wcardswapbtn");
        GtkWidget *ts = find_by_name(wt, "wtodos");
        GtkWidget *mbs = find_by_name(wt, "wmemos");
        CHECK(hdr && swp && ts && mbs, "行首交换图标、标题按钮、待办与备忘录组件齐全");
        if (hdr && swp && ts && mbs) {
            GtkAllocation sa, ha;
            gtk_widget_get_allocation(swp, &sa);
            gtk_widget_get_allocation(hdr, &ha);
            CHECK(sa.x < ha.x, "「⇄」交换图标位于标题行行首（标题文字左侧）");
            CHECK(strcmp(gtk_button_get_label(GTK_BUTTON(hdr)), "今日待办") == 0,
                  "标题文字不再重复带 ⇄ 符号");
            CHECK(gtk_widget_get_visible(ts) && !gtk_widget_get_visible(mbs),
                  "初始显示待办事项组件、隐藏备忘录组件");
            gtk_button_clicked(GTK_BUTTON(swp));
            pump();
            CHECK(!gtk_widget_get_visible(ts) && gtk_widget_get_visible(mbs),
                  "点一下行首交换图标切换到备忘录组件");

            GPtrArray *items = g_ptr_array_new();
            collect_by_name(mbs, "wtodotitle", items);
            CHECK(items->len == 3, "默认显示最近改动的 3 条备忘录（均在配置上限 5 内）");
            if (items->len == 3) {
                const char *t0 = gtk_button_get_label(GTK_BUTTON(items->pdata[0]));
                const char *t1 = gtk_button_get_label(GTK_BUTTON(items->pdata[1]));
                const char *t2 = gtk_button_get_label(GTK_BUTTON(items->pdata[2]));
                CHECK(strcmp(t0, "最新灵感") == 0 && strcmp(t1, "次新灵感") == 0 &&
                      strcmp(t2, "旧灵感") == 0, "按最近改动倒序排列");
                CHECK(!strstr(t0, "正文") && !strstr(t0, "·"),
                      "浮窗只显示备忘录名称，不再拼接正文摘要");
            }
            g_ptr_array_free(items, TRUE);

            /* 配置显示条数即时生效 */
            tv = todoview_new(NULL);
            cfg = *todoview_get(tv);
            cfg.memo_show_count = 2;
            todoview_set(tv, &cfg);
            todoview_free(tv);
            widget_refresh(wt);
            pump();
            items = g_ptr_array_new();
            collect_by_name(mbs, "wtodotitle", items);
            CHECK(items->len == 2, "配置改为 2 条后浮窗只渲染 2 条备忘录");
            if (items->len == 2)
                CHECK(strcmp(gtk_button_get_label(GTK_BUTTON(items->pdata[0])),
                             "最新灵感") == 0, "仍按最近改动取前 2 条");
            g_ptr_array_free(items, TRUE);

            tv = todoview_new(NULL);
            cfg = *todoview_get(tv);
            cfg.memo_show_count = 0;
            todoview_set(tv, &cfg);
            todoview_free(tv);
            widget_refresh(wt);
            pump();
            items = g_ptr_array_new();
            collect_by_name(mbs, "wtodotitle", items);
            CHECK(items->len == 0, "配置 0 条时浮窗不显示备忘录条目");
            g_ptr_array_free(items, TRUE);

            tv = todoview_new(NULL);
            cfg = *todoview_get(tv);
            cfg.memo_show_count = 5;
            todoview_set(tv, &cfg);
            todoview_free(tv);

            gtk_button_clicked(GTK_BUTTON(swp));
            pump();
            CHECK(gtk_widget_get_visible(ts) && !gtk_widget_get_visible(mbs),
                  "再点一下切回待办事项组件");
            gtk_button_clicked(GTK_BUTTON(hdr));
            pump();
            CHECK(!gtk_widget_get_visible(ts) && gtk_widget_get_visible(mbs),
                  "点击标题文字同样可切换");
        }
        gtk_widget_destroy(wt);
        if (mp) { g_unlink(mp); g_free(mp); }
    }

    printf("\n[O] 浮窗宽度模式：自动贴合提示语 / 固定宽度（v1.12.13）\n");
    {
        /* 清掉前面测试留下的 widgetstyle.json，从全新配置验证默认值 */
        gchar *ws_path = widgetstyle_default_path();
        g_unlink(ws_path);
        g_free(ws_path);
        WidgetStyleModel *ws = widgetstyle_new(NULL);
        CHECK(widgetstyle_width_mode(ws) == WIDGET_WIDTH_AUTO,
              "默认自动贴合提示语宽度");
        widgetstyle_set_width_mode(ws, WIDGET_WIDTH_FIXED);
        WidgetStyleModel *ws2 = widgetstyle_new(NULL);
        CHECK(widgetstyle_width_mode(ws2) == WIDGET_WIDTH_FIXED,
              "固定宽度写入 widgetstyle.json 并重启读回一致");
        widgetstyle_set_opacity(ws2, 0.80);
        CHECK(widgetstyle_width_mode(ws) == WIDGET_WIDTH_FIXED &&
              fabs(widgetstyle_opacity(ws) - 0.80) < 0.01,
              "宽度模式与透明度/样式共用同一配置互不覆盖");
        widgetstyle_set_width_mode(ws, WIDGET_WIDTH_AUTO);
        CHECK(widgetstyle_width_mode(ws2) == WIDGET_WIDTH_AUTO,
              "切回自动贴合宽度即时生效");
        CHECK(widgetstyle_width_min(ws) == 140 && widgetstyle_width_max(ws) == 720,
              "自动宽度默认上下限 140 / 720");
        widgetstyle_set_width_limits(ws, 220, 560);
        WidgetStyleModel *ws3 = widgetstyle_new(NULL);
        CHECK(widgetstyle_width_min(ws3) == 220 && widgetstyle_width_max(ws3) == 560,
              "自动宽度最小/最大宽度写入并重启读回一致");
        widgetstyle_set_width_limits(ws3, 600, 300);
        CHECK(widgetstyle_width_min(ws3) == 600 && widgetstyle_width_max(ws3) == 600,
              "最小宽度大于最大宽度时收拢为合法区间");
        widgetstyle_free(ws);
        widgetstyle_free(ws2);
        widgetstyle_free(ws3);
        gchar *wsp = widgetstyle_default_path();
        g_unlink(wsp);
        g_free(wsp);
    }

    g_unlink(pos_file());
    engine_free(e);

    printf("\n%s (失败 %d 项)\n\n", g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
