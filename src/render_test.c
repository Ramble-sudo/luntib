/* render_test.c —— 离屏渲染测试：把三个界面渲染成 PNG
 *
 * 用途：在没有可见桌面（锁屏 / 无头 / CI）时验证 UI 布局与配色。
 * 手法：把窗口 draw 到 cairo surface 上再写 PNG，不需要 X 截图。
 *
 * 用法：./render_test <config_dir> <out_prefix>
 * 产出：<prefix>-widget.png / -main.png / -fest.png
 */
#include "engine.h"
#include "mainwin.h"
#include "widget.h"
#include "quotedlg.h"
#include "quotes.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 把控件画到 PNG。bg 决定底色：0=深色棋盘（看透明/圆角），1=浅色（看排版） */
static void dump_widget(GtkWidget *w, const char *path, int light) {
    GtkAllocation alloc;
    gtk_widget_get_allocation(w, &alloc);
    if (alloc.width < 2 || alloc.height < 2) {
        fprintf(stderr, "%s: allocation 太小 %dx%d\n",
                path, alloc.width, alloc.height);
        return;
    }

    cairo_surface_t *surf = cairo_image_surface_create(
        CAIRO_FORMAT_ARGB32, alloc.width, alloc.height);
    cairo_t *cr = cairo_create(surf);

    /* 先铺一层"桌面"底色，便于看清透明区域与圆角 */
    if (light) {
        cairo_set_source_rgb(cr, 0.90, 0.88, 0.84);
        cairo_paint(cr);
    } else {
        cairo_set_source_rgb(cr, 0.22, 0.26, 0.32);
        cairo_paint(cr);
        cairo_set_source_rgba(cr, 1, 1, 1, 0.04);
        for (int y = 0; y < alloc.height; y += 16)
            for (int x = 0; x < alloc.width; x += 16)
                if (((x / 16) + (y / 16)) % 2 == 0) {
                    cairo_rectangle(cr, x, y, 16, 16);
                    cairo_fill(cr);
                }
    }

    /* 控件坐标是相对父容器的，平移回来 */
    cairo_translate(cr, -alloc.x, -alloc.y);
    gtk_widget_draw(w, cr);
    cairo_destroy(cr);
    cairo_surface_write_to_png(surf, path);
    cairo_surface_destroy(surf);

    printf("已输出 %s  (%dx%d)\n", path, alloc.width, alloc.height);
}

/* 抽干事件队列并给布局留时间。分片预热靠 idle 回调，必须反复轮询 */
static void pump(int rounds) {
    for (int i = 0; i < rounds; i++) {
        while (gtk_events_pending()) gtk_main_iteration();
        g_usleep(10000);
    }
}

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    const char *dir = argc > 1 ? argv[1] : "/tmp/render-config";
    const char *prefix = argc > 2 ? argv[2] : "/tmp/render";

    Engine *e = engine_new(dir);
    if (!e) { fprintf(stderr, "引擎初始化失败\n"); return 1; }

    char path[512];

    /* ---- 1) 挂件 ---- */
    GtkWidget *wg = widget_create(e, NULL, NULL);
    gtk_widget_show_all(wg);
    pump(3);
    snprintf(path, sizeof(path), "%s-widget.png", prefix);
    dump_widget(wg, path, 0);

    /* ---- 2) 主窗口 ---- */
    MainWin *mw = mainwin_create(e);
    mainwin_show(mw);
    /* 主窗口要等分片预热跑完（每次 3 天，整月约 11 轮） */
    pump(40);
    snprintf(path, sizeof(path), "%s-main.png", prefix);
    dump_widget(mainwin_widget(mw), path, 1);

    /* ---- 3) 节日管理对话框 ---- */
    mainwin_open_festivals(mw);
    pump(6);
    /* 对话框是独立顶层窗，从 GTK 窗口列表里找它 */
    GtkWidget *fest = NULL;
    GList *wins = gtk_window_list_toplevels();
    for (GList *i = wins; i; i = i->next) {
        GtkWidget *t = GTK_WIDGET(i->data);
        if (!gtk_widget_get_visible(t)) continue;
        const char *title = gtk_window_get_title(GTK_WINDOW(t));
        if (title && strcmp(title, "节日管理") == 0) { fest = t; break; }
    }
    g_list_free(wins);
    if (fest) {
        snprintf(path, sizeof(path), "%s-fest.png", prefix);
        dump_widget(fest, path, 1);
    } else {
        fprintf(stderr, "没找到节日管理窗口\n");
    }

    /* ---- 4) 换个月份，验证翻月后格子与背景都跟着更新 ---- */
    /* 注意：switch_month 会先起分片预热，预热完成才 load_month_now，
     * 所以这里要多泵几轮，并且必须再等一次布局（窗口尺寸可能变化）。 */
    mainwin_goto(mw, 2026, 2);
    pump(60);
    gtk_widget_queue_resize(mainwin_widget(mw));
    pump(10);
    snprintf(path, sizeof(path), "%s-main-feb.png", prefix);
    dump_widget(mainwin_widget(mw), path, 1);

    /* ---- 5) 四套配色各出一张，确认换配色后线条与文字仍可读 ---- */
    static const char *themes[] = {"warm", "green", "cyan", "lavender"};
    for (int i = 0; i < 4; i++) {
        MainWinView v;
        mainwin_get_view(mw, &v);
        snprintf(v.theme, sizeof(v.theme), "%s", themes[i]);
        mainwin_set_view(mw, &v);
        pump(4);
        snprintf(path, sizeof(path), "%s-theme-%s.png", prefix, themes[i]);
        dump_widget(mainwin_widget(mw), path, 1);
    }

    /* ---- 6) 关闭藏历行，确认格子跟着收紧、农历仍在 ---- */
    {
        MainWinView v;
        mainwin_get_view(mw, &v);
        snprintf(v.theme, sizeof(v.theme), "%s", "warm");
        v.show_tibetan = 0;
        mainwin_set_view(mw, &v);
        pump(4);
        snprintf(path, sizeof(path), "%s-no-tibetan.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);
    }

    /* ---- 7) 关闭背景，确认回到纯色 ---- */
    {
        MainWinView v;
        mainwin_get_view(mw, &v);
        v.show_tibetan = 1;
        v.show_bg = 0;
        mainwin_set_view(mw, &v);
        pump(4);
        snprintf(path, sizeof(path), "%s-no-bg.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);
    }

    /* ---- 8) 周视图 / 日视图：确认新视图能渲染 ---- */
    {
        MainWinView v;
        mainwin_get_view(mw, &v);
        v.show_bg = 1;
        mainwin_set_view(mw, &v);
        mainwin_set_mode(mw, MAINVIEW_WEEK);
        pump(6);
        gtk_widget_queue_resize(mainwin_widget(mw));
        pump(6);
        snprintf(path, sizeof(path), "%s-week.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);

        mainwin_set_mode(mw, MAINVIEW_DAY);
        pump(6);
        gtk_widget_queue_resize(mainwin_widget(mw));
        pump(6);
        snprintf(path, sizeof(path), "%s-day.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);

        mainwin_set_mode(mw, MAINVIEW_MONTH);
        pump(3);
    }

    /* ---- 9) 折叠详情栏 ---- */
    {
        mainwin_set_detail_visible(mw, FALSE);
        pump(4);
        gtk_widget_queue_resize(mainwin_widget(mw));
        pump(6);
        snprintf(path, sizeof(path), "%s-no-detail.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);
        mainwin_set_detail_visible(mw, TRUE);
    }

    /* ---- 10) 提示语管理对话框 ---- */
    {
        char *qp = g_build_filename(dir, "quotes.json", NULL);
        Quotes *q = quotes_new(qp);
        QuoteDlg *qd = quotedlg_create(q, NULL, NULL);
        quotedlg_present(qd);
        pump(6);
        snprintf(path, sizeof(path), "%s-quotedlg.png", prefix);
        dump_widget(quotedlg_window(qd), path, 1);
        quotedlg_destroy(qd);
        quotes_free(q);
        g_free(qp);
    }

    mainwin_destroy(mw);
    gtk_widget_destroy(wg);
    engine_free(e);
    return 0;
}
