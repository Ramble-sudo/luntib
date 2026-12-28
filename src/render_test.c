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
#include "settingsdlg.h"
#include "feststyle.h"
#include "detailstyle.h"
#include "todo.h"
#include "tododlg.h"
#include "memo.h"
#include "memodlg.h"
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 按控件名递归查找（用于渲染验证特定交互态） */
static GtkWidget *find_named(GtkWidget *root, const char *name) {
    if (!root) return NULL;
    const char *n = gtk_widget_get_name(root);
    if (n && strcmp(n, name) == 0) return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_named(GTK_WIDGET(i->data), name);
    g_list_free(ch);
    return hit;
}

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
    const char *dir = argc > 1 ? argv[1] : "/tmp/render-config";
    const char *prefix = argc > 2 ? argv[2] : "/tmp/render";

    /* 离屏渲染全程隔离用户真实配置：挂件读 quotes.json / widget.pos、
     * 主窗读 view.json 都走 XDG_CONFIG_HOME，必须在初始化任何东西之前指到
     * 本次渲染专用目录，否则会改到 ~/.config/luntib。 */
    g_mkdir_with_parents(dir, 0700);
    {
        char *xdg = g_build_filename(dir, "xdg", NULL);
        g_mkdir_with_parents(xdg, 0700);
        g_setenv("XDG_CONFIG_HOME", xdg, TRUE);
        g_free(xdg);
    }

    gtk_init(&argc, &argv);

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

    /* ---- 3b) 内置节日页（含提醒摘要与「配置提醒…」按钮）---- */
    if (fest) {
        GtkWidget *nbp = NULL;
        GList *ws = g_list_append(NULL, fest);
        while (ws) {
            GtkWidget *w = ws->data;
            ws = g_list_remove(ws, w);
            if (GTK_IS_NOTEBOOK(w)) { nbp = w; break; }
            if (GTK_IS_CONTAINER(w)) {
                GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
                for (GList *i = ch; i; i = i->next) ws = g_list_append(ws, i->data);
                g_list_free(ch);
            }
        }
        g_list_free(ws);
        if (nbp) {
            gtk_notebook_set_current_page(GTK_NOTEBOOK(nbp), 1);
            pump(6);
            gtk_window_set_default_size(GTK_WINDOW(fest), 760, 640);
            gtk_widget_queue_resize(fest);
            pump(10);
            snprintf(path, sizeof(path), "%s-fest-builtin.png", prefix);
            dump_widget(fest, path, 1);
            if (gtk_notebook_get_n_pages(GTK_NOTEBOOK(nbp)) >= 3) {
                gtk_notebook_set_current_page(GTK_NOTEBOOK(nbp), 2);
                pump(8);
                gtk_window_set_default_size(GTK_WINDOW(fest), 760, 640);
                gtk_widget_queue_resize(fest);
                pump(10);
                snprintf(path, sizeof(path), "%s-fest-cat.png", prefix);
                dump_widget(fest, path, 1);
            }
            gtk_notebook_set_current_page(GTK_NOTEBOOK(nbp), 0);
            pump(4);
        }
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

        /* 已打开的节日管理对话框应即时刷新主题 */
        if (fest && gtk_widget_get_visible(fest)) {
            pump(4);
            snprintf(path, sizeof(path), "%s-theme-%s-fest.png", prefix, themes[i]);
            dump_widget(fest, path, 1);
        }
    }

    /* ---- 5b) 各主题下的提示语管理对话框 ---- */
    {
        char *qp = g_build_filename(dir, "quotes-theme.json", NULL);
        Quotes *qt = quotes_new(qp);
        QuoteDlg *qdt = quotedlg_create(qt, NULL, NULL);
        quotedlg_present(qdt);
        pump(4);
        for (int i = 0; i < 4; i++) {
            MainWinView v;
            mainwin_get_view(mw, &v);
            snprintf(v.theme, sizeof(v.theme), "%s", themes[i]);
            mainwin_set_view(mw, &v);
            quotedlg_refresh_theme(qdt, themes[i]);
            pump(4);
            snprintf(path, sizeof(path), "%s-theme-%s-quote.png", prefix, themes[i]);
            dump_widget(quotedlg_window(qdt), path, 1);
        }
        quotedlg_destroy(qdt);
        quotes_free(qt);
        g_free(qp);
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

    /* ---- 10b) 多 TAB 系统设置对话框（三页各渲染一张） ---- */
    {
        char *fp = g_build_filename(dir, "feststyle.json", NULL);
        FestStyleModel *fs = feststyle_new(fp);
        SettingsDlg *sd = settingsdlg_create(mw, fs, NULL, NULL);
        settingsdlg_present(sd);
        pump(6);

        GtkWidget *sdwin = settingsdlg_window(sd);
        GtkWidget *nb = NULL;
        /* 找 notebook */
        {
            GList *stack = g_list_append(NULL, sdwin);
            while (stack && !nb) {
                GtkWidget *w = (GtkWidget *)stack->data;
                stack = g_list_delete_link(stack, stack);
                if (GTK_IS_NOTEBOOK(w)) { nb = w; break; }
                if (GTK_IS_CONTAINER(w)) {
                    GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
                    for (GList *i = ch; i; i = i->next)
                        stack = g_list_append(stack, i->data);
                    g_list_free(ch);
                }
            }
            g_list_free(stack);
        }
        const char *tabs[] = {"display", "theme"};
        int np = nb ? gtk_notebook_get_n_pages(GTK_NOTEBOOK(nb)) : 0;
        for (int i = 0; i < np && i < 2; i++) {
            gtk_notebook_set_current_page(GTK_NOTEBOOK(nb), i);
            pump(6);
            snprintf(path, sizeof(path), "%s-settings-%s.png", prefix, tabs[i]);
            dump_widget(sdwin, path, 1);
        }

        settingsdlg_destroy(sd);
        feststyle_free(fs);
        g_free(fp);
    }

    /* ---- 10c) 独立「桌面浮窗配置」窗口 ---- */
    {
        mainwin_open_widget_cfg(mw);
        pump(8);
        GtkWidget *wd = NULL;
        GList *wins = gtk_window_list_toplevels();
        for (GList *i = wins; i; i = i->next) {
            GtkWidget *t = GTK_WIDGET(i->data);
            if (!gtk_widget_get_visible(t)) continue;
            const char *title = gtk_window_get_title(GTK_WINDOW(t));
            if (title && strcmp(title, "桌面浮窗配置") == 0) { wd = t; break; }
        }
        g_list_free(wins);
        if (wd) {
            gtk_window_set_default_size(GTK_WINDOW(wd), 760, 640);
            gtk_widget_queue_resize(wd);
            pump(10);
            snprintf(path, sizeof(path), "%s-widgetcfg.png", prefix);
            dump_widget(wd, path, 1);
        } else {
            fprintf(stderr, "没找到桌面浮窗配置窗口\n");
        }
    }

    /* ---- 11) 回归：周/日视图后切回月视图，月历不能是空白 ----
     * 之前 apply_mode 的月视图分支只改标题不加载数据，rebuild_grid 看到
     * month_data==NULL 就清空返回 → 空白。这里按用户复现路径走一遍：
     * 先切周视图再切回月视图（render_test 的窗口是隐藏的，没有真实
     * 「查看配置」步骤，但切视图的代码路径完全一致）。 */
    {
        mainwin_set_mode(mw, MAINVIEW_WEEK);
        pump(6);
        mainwin_set_mode(mw, MAINVIEW_DAY);
        pump(6);
        mainwin_set_mode(mw, MAINVIEW_MONTH);
        pump(60);
        gtk_widget_queue_resize(mainwin_widget(mw));
        pump(10);
        snprintf(path, sizeof(path), "%s-month-back.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);

        /* 再用一次 set_view 触发 rebuild_grid（等价于改历法开关）：
         * 此时 month_data 已经加载，点击「月历」不应把它清空。 */
        MainWinView v;
        mainwin_get_view(mw, &v);
        mainwin_set_view(mw, &v);
        pump(20);
        snprintf(path, sizeof(path), "%s-month-toggle.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);
    }

    /* ---- 11b) 背景纹样：指定图形组 / 手动翻张 / 自定义图片 ---- */
    {
        MainWinView v;
        mainwin_get_view(mw, &v);
        v.show_bg = 1;
        v.show_tibetan = 1;
        snprintf(v.theme, sizeof(v.theme), "%s", "default");
        snprintf(v.bg_custom, sizeof(v.bg_custom), "%s", "");
        v.bg_group = 0;
        v.bg_pick = -1;
        mainwin_set_view(mw, &v);
        pump(3);

        /* 图形组一：固定第 1 张（与自动轮换的当天图不同也应能画出来） */
        mainwin_set_bg_group(mw, 1);
        pump(3);
        mainwin_bg_step(mw, 1);   /* 组一 → 固定第 2 张 */
        pump(3);
        snprintf(path, sizeof(path), "%s-bg-group1.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);

        /* 图形组三 */
        mainwin_set_bg_group(mw, 3);
        pump(3);
        snprintf(path, sizeof(path), "%s-bg-group3.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);

        /* 自定义图片：画一张临时 PNG（斜线纹）作为纹样，确认能替代内置图 */
        char *cust = g_build_filename(dir, "custom-bg.png", NULL);
        cairo_surface_t *cs = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 400);
        cairo_t *cc = cairo_create(cs);
        cairo_set_source_rgb(cc, 0, 0, 0);
        cairo_paint(cc);
        cairo_set_source_rgb(cc, 0.85, 0.15, 0.15);
        cairo_set_line_width(cc, 18);
        for (int k = -400; k < 800; k += 70) {
            cairo_move_to(cc, k, 0);
            cairo_line_to(cc, k + 400, 400);
            cairo_stroke(cc);
        }
        cairo_destroy(cc);
        cairo_surface_write_to_png(cs, cust);
        cairo_surface_destroy(cs);

        gboolean okc = mainwin_set_bg_custom(mw, cust);
        printf("自定义背景设置: %s（路径 %s）\n", okc ? "成功" : "失败", cust);
        pump(4);
        snprintf(path, sizeof(path), "%s-bg-custom.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);

        /* 非法扩展名的文件被拒绝，且不改变当前设置 */
        char *bad = g_build_filename(dir, "not-image.txt", NULL);
        g_file_set_contents(bad, "hello", -1, NULL);
        gboolean okbad = mainwin_set_bg_custom(mw, bad);
        printf("非法自定义文件: %s\n", okbad ? "被接受(错)" : "已拒绝");
        /* 不存在的文件也被拒绝 */
        gboolean okmiss = mainwin_set_bg_custom(mw, "/tmp/luntib-definitely-missing.svg");
        printf("缺失文件: %s\n", okmiss ? "被接受(错)" : "已拒绝");

        /* 恢复自动轮换 */
        mainwin_set_bg_custom(mw, NULL);
        mainwin_set_bg_group(mw, 0);
        pump(3);
        snprintf(path, sizeof(path), "%s-bg-auto.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);

        g_free(bad);
        g_free(cust);
    }

    /* ---- 12) 顶栏年份按钮 + 居中徽标（单独裁一张顶栏大图看细节）---- */
    {
        mainwin_goto(mw, 2026, 12);
        pump(60);
        gtk_widget_queue_resize(mainwin_widget(mw));
        pump(12);
        snprintf(path, sizeof(path), "%s-topbar.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);
    }

    /* ---- 13) 挂件：多行诗词提示语 + 自定义字体字号（4 行诗）----
     * main() 开头已把 XDG_CONFIG_HOME 指到 <dir>/xdg，所以这里写的就是
     * 本次渲染专用的 quotes.json，不会碰用户的真实配置。 */
    {
        char *defq = quotes_default_path();
        Quotes *q = quotes_new(defq);
        /* 只启用一个只含整首诗的组，保证挑出来的就是它 */
        int gi = quotes_group_add(q, "整诗");
        quotes_item_add(q, gi, "床前明月光\n疑是地上霜\n举头望明月\n低头思故乡");
        for (int i = 0; i < quotes_group_count(q); i++)
            if (i != gi) quotes_group_set_enabled(q, i, FALSE);
        quotes_group_set_enabled(q, gi, TRUE);
        quotes_set_unit(q, QUOTES_UNIT_DAY);
        quotes_set_value(q, 1);
        QuotesStyle st;
        memset(&st, 0, sizeof(st));
        snprintf(st.font, sizeof(st.font), "Noto Serif CJK SC");
        st.size = 12;
        st.italic = 1;
        quotes_set_style(q, &st);
        quotes_save(q);

        /* 先渲染一张「多行 + 自定义字号」的挂件 */
        GtkWidget *wg2 = widget_create(e, NULL, NULL);
        gtk_widget_show_all(wg2);
        pump(4);
        snprintf(path, sizeof(path), "%s-widget-multiline.png", prefix);
        dump_widget(wg2, path, 0);
        gtk_widget_destroy(wg2);

        /* 再改回默认样式，确认字体/字号能随配置切换（非斜体 + 默认字号） */
        memset(&st, 0, sizeof(st));
        quotes_set_style(q, &st);
        quotes_save(q);
        GtkWidget *wg3 = widget_create(e, NULL, NULL);
        gtk_widget_show_all(wg3);
        pump(4);
        snprintf(path, sizeof(path), "%s-widget-multiline-default.png", prefix);
        dump_widget(wg3, path, 0);
        gtk_widget_destroy(wg3);

        quotes_free(q);
        g_free(defq);
    }

    /* ---- 14) 每日待办：浮窗待办区 + 管理对话框 + 详情弹窗 ---- */
    {
        char *tpath = todo_default_path();   /* 与浮窗共用 XDG 下的同一份 */
        g_unlink(tpath);
        TodoStore *ts = todo_new(tpath);
        /* 今天的两条（一条未完成、一条已完成）+ 昨天未完成一条 */
        char today[16], yest[16];
        todo_date_today(today, sizeof(today));
        todo_date_shift(today, -1, yest, sizeof(yest));
        char *t1 = todo_add(ts, "写周报", "给本周工作收个尾",
            "# 本周工作周报\n\n- 完成 **农历藏历对照** 修复\n- 进行中：待办事项功能\n- 待办：补充测试\n\n"
            "> 下周一前发到群里\n\n`make test` 全通过后再发", today);
        char *t2 = todo_add(ts, "买菜", "西红柿、鸡蛋", "## 清单\n1. 西红柿\n2. 鸡蛋", today);
        todo_set_done(ts, t2, TRUE);
        char *t3 = todo_add(ts, "昨天的活", "还没做完，今天继续", "", yest);
        (void)t1; (void)t3;

        /* 14a) 浮窗待办区 */
        GtkWidget *wg4 = widget_create(e, NULL, NULL);
        gtk_widget_show_all(wg4);
        pump(5);
        snprintf(path, sizeof(path), "%s-widget-todo.png", prefix);
        dump_widget(wg4, path, 0);

        /* 14b) 管理对话框 */
        TodoDlg *td = tododlg_create(ts, NULL, NULL);
        tododlg_present(td, today, TRUE);
        pump(6);
        snprintf(path, sizeof(path), "%s-tododlg.png", prefix);
        dump_widget(tododlg_window(td), path, 1);

        /* 14b-2) 按月范围 + 批量工具栏（全选态） */
        {
            GtkWidget *tdw = tododlg_window(td);
            GtkWidget *cr = find_named(tdw, "tdrange");
            GtkWidget *bb = find_named(tdw, "tdbatchtoggle");
            if (cr) gtk_combo_box_set_active(GTK_COMBO_BOX(cr), 2);
            if (bb) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(bb), TRUE);
            gtk_widget_queue_resize(tdw);
            pump(8);
            snprintf(path, sizeof(path), "%s-tododlg-batch.png", prefix);
            dump_widget(tdw, path, 1);
            if (bb) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(bb), FALSE);
            if (cr) gtk_combo_box_set_active(GTK_COMBO_BOX(cr), 0);
            pump(4);
        }

        /* 14c) 详情弹窗（Markdown 渲染）。在独立主循环里展示再截图 */
        todo_detail_dialog(ts, t1, NULL, NULL, NULL);
        pump(6);
        GtkWidget *det = NULL;
        GList *wins2 = gtk_window_list_toplevels();
        for (GList *i = wins2; i; i = i->next) {
            GtkWidget *w = GTK_WIDGET(i->data);
            const char *t = gtk_window_get_title(GTK_WINDOW(w));
            if (t && strcmp(t, "待办详情") == 0 && gtk_widget_get_visible(w)) { det = w; break; }
        }
        g_list_free(wins2);
        if (det) {
            snprintf(path, sizeof(path), "%s-todo-detail.png", prefix);
            dump_widget(det, path, 1);
            gtk_widget_destroy(det);
        } else {
            fprintf(stderr, "没找到待办详情窗口\n");
        }

        tododlg_destroy(td);
        gtk_widget_destroy(wg4);
        todo_free(ts);
        g_free(tpath);
    }

    /* ---- 15) 当日详情独立字体/字号：放大后 mainwin 整体仍不撑宽 ---- */
    {
        DetailStyleModel *ds = detailstyle_new(NULL);
        detailstyle_set(ds, "", 20);
        mainwin_style_changed(mw);
        pump(10);
        gtk_widget_queue_resize(mainwin_widget(mw));
        pump(10);
        snprintf(path, sizeof(path), "%s-main-detail-big.png", prefix);
        dump_widget(mainwin_widget(mw), path, 1);
        detailstyle_reset(ds);
        mainwin_style_changed(mw);
        pump(6);
        detailstyle_free(ds);
    }

    /* ---- 16) 备忘录对话框（底部固定「保存」按钮） ---- */
    {
        char *mpath = g_build_filename(dir, "memos.json", NULL);
        MemoStore *ms = memo_new(mpath);
        char *mid = memo_add(ms, "读书笔记",
                             "# 读书笔记\n\n**重点**：本地保存，离线可用。\n\n- 一条灵感");
        (void)mid;
        MemoDlg *md = memodlg_create(ms);
        memodlg_present(md, FALSE);
        GtkWidget *mdw = memodlg_window(md);
        GtkWidget *row = find_named(mdw, "tdopen");
        if (row) gtk_button_clicked(GTK_BUTTON(row));
        pump(6);
        snprintf(path, sizeof(path), "%s-memodlg.png", prefix);
        dump_widget(mdw, path, 1);
        memodlg_destroy(md);
        memo_free(ms);
        g_free(mpath);
    }

    mainwin_destroy(mw);
    gtk_widget_destroy(wg);
    engine_free(e);
    return 0;
}
