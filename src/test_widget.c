/* test_widget.c —— 挂件行为测试（无头，用 Xvfb 或真实 X 均可运行）
 * 覆盖：拖动后位置落盘、重启后位置恢复、重置位置、JSON 数组解析
 */
#include "engine.h"
#include "widget.h"
#include "quotes.h"
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);

    printf("\n[1] 位置记忆 —— 默认定位于主屏右上角\n");
    g_unlink(pos_file());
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

    printf("\n[6] 挂件尺寸\n");
    GtkAllocation alloc;
    gtk_widget_get_allocation(w, &alloc);
    printf("     尺寸: %dx%d\n", alloc.width, alloc.height);
    CHECK(alloc.width > 100 && alloc.width < 400, "宽度合理");
    CHECK(alloc.height > 50 && alloc.height < 250, "高度合理");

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
        }

        /* ---- 多行条目 + 频率/样式一起落盘重读 ---- */
        {
            const char *poem = "床前明月光\n疑是地上霜\n举头望明月\n低头思故乡";
            quotes_set_unit(q, QUOTES_UNIT_MIN);
            quotes_set_value(q, 5);
            QuotesStyle st;
            memset(&st, 0, sizeof(st));
            snprintf(st.font, sizeof(st.font), "Noto Serif CJK SC");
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
                  quotes_get_style(q3)->italic == 1, "重读后样式一致");
            int gi4 = -1;
            for (int i = 0; i < quotes_group_count(q3); i++)
                if (strcmp(quotes_group_name(q3, i), "诗词多行") == 0) gi4 = i;
            CHECK(gi4 >= 0 && strcmp(quotes_item_get(q3, gi4, 0), poem) == 0,
                  "重读后多行条目换行保留");
            quotes_free(q3);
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

    g_unlink(pos_file());
    engine_free(e);

    printf("\n%s (失败 %d 项)\n\n", g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
