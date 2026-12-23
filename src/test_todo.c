/* test_todo.c —— 待办事项数据模型测试（无 GTK，无显示环境要求）
 *
 * 覆盖：增删改、完成/取消（记录 done_at）、按日筛选（未完成在前）、
 * 跨日未完成提醒汇总、日期工具、单行化、外部修改重载、落盘 JSON 合法性。
 */
#include "todo.h"
#include "json.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
static gboolean arr_has(GPtrArray *a, gconstpointer p) {
    if (!a) return FALSE;
    for (guint i = 0; i < a->len; i++)
        if (g_ptr_array_index(a, i) == p) return TRUE;
    return FALSE;
}
#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

int main(void) {
    char *path = g_build_filename("/tmp", "luntib-test-todos.json", NULL);
    g_unlink(path);
    TodoStore *ts = todo_new(path);

    printf("\n[1] 增删改与落盘\n");
    CHECK(todo_count(ts) == 0, "初始为空");
    char *id1 = todo_add(ts, "写周报", "给本周工作收尾", "# 周报\n\n- 完成 A\n- **进行中** B", "2026-12-18");
    CHECK(id1 && id1[0], "新增第一条返回 id");
    char *id2 = todo_add(ts, "买菜", "西红柿、鸡蛋", "## 清单\n1. 西红柿\n2. 鸡蛋\n`找零`", "2026-12-18");
    char *id3 = todo_add(ts, "昨天的活", "", "", "2026-12-17");
    CHECK(todo_count(ts) == 3, "共 3 条");
    CHECK(todo_add(ts, "   \n  ", "x", "y", "2026-12-18") == NULL, "空标题被拒");

    /* 标题/概要单行化 */
    const TodoItem *i1 = todo_find_ptr(ts, id1);
    CHECK(i1 && strcmp(i1->title, "写周报") == 0 && !i1->done &&
          strcmp(i1->date, "2026-12-18") == 0, "字段正确，默认未完成");
    char *idml = todo_add(ts, "多行\n标题\t带空白", "概要\n第二行", "d", "2026-12-18");
    const TodoItem *im = todo_find_ptr(ts, idml);
    CHECK(im && strcmp(im->title, "多行 标题 带空白") == 0 &&
          strcmp(im->summary, "概要 第二行") == 0, "标题/概要压成单行");
    todo_remove(ts, idml);

    /* 修改 */
    CHECK(todo_update(ts, id1, "写周报（改）", "更精确的概要", "新详述\n第二行", "2026-12-19"),
          "更新成功");
    i1 = todo_find_ptr(ts, id1);
    CHECK(strcmp(i1->title, "写周报（改）") == 0 &&
          strcmp(i1->detail, "新详述\n第二行") == 0 &&
          strcmp(i1->date, "2026-12-19") == 0, "更新字段生效");
    CHECK(!todo_update(ts, id1, "  ", "s", "d", "2026-12-19"), "更新空标题失败");
    CHECK(!todo_update(ts, "nope", "t", "s", "d", "2026-12-19"), "更新不存在 id 失败");

    printf("\n[2] 完成 / 取消完成\n");
    CHECK(todo_set_done(ts, id2, TRUE), "标记完成");
    const TodoItem *i2 = todo_find_ptr(ts, id2);
    CHECK(i2->done && i2->done_at[0] != 0, "done=true 且记录完成时间");
    CHECK(todo_set_done(ts, id2, FALSE) && !todo_find_ptr(ts, id2)->done &&
          todo_find_ptr(ts, id2)->done_at[0] == 0, "取消完成并清空完成时间");

    printf("\n[3] 按日筛选与排序\n");
    /* 2026-12-17 的 id3 未完成；18 日有 id2；再给 18 日加一条并完成的 */
    char *id4 = todo_add(ts, "18 日已完成", "", "", "2026-12-18");
    todo_set_done(ts, id4, TRUE);
    GPtrArray *d18 = todo_list_for_date(ts, "2026-12-18", TRUE);
    CHECK(d18->len == 2, "18 日共 2 条");
    CHECK(strcmp(((TodoItem *)g_ptr_array_index(d18, 0))->title, "买菜") == 0 &&
          strcmp(((TodoItem *)g_ptr_array_index(d18, 1))->title, "18 日已完成") == 0,
          "未完成排在已完成之前");
    g_ptr_array_free(d18, TRUE);
    GPtrArray *d18u = todo_list_for_date(ts, "2026-12-18", FALSE);
    CHECK(d18u->len == 1, "只看未完成时过滤掉已完成");
    g_ptr_array_free(d18u, TRUE);
    GPtrArray *dnone = todo_list_for_date(ts, "2020-01-01", TRUE);
    CHECK(dnone->len == 0, "无待办的日期返回空");
    g_ptr_array_free(dnone, TRUE);

    printf("\n[4] 跨日未完成提醒\n");
    /* 以 2026-12-18 为今天：17 日的 id3 未完成应被提醒；18 日的不算 */
    GPtrArray *un = todo_list_unfinished_before(ts, "2026-12-18");
    CHECK(un->len == 1 && strcmp(((TodoItem *)g_ptr_array_index(un, 0))->title, "昨天的活") == 0,
          "只列出早于今天且未完成的");
    g_ptr_array_free(un, TRUE);
    char *msg = todo_overdue_notification(ts, "2026-12-18");
    CHECK(msg && strstr(msg, "昨天的活") != NULL, "通知正文包含昨日未完成项");
    g_free(msg);
    char *none = todo_overdue_notification(ts, "2026-12-16");
    CHECK(none == NULL, "没有更早未完成项时不产生通知");
    g_free(none);
    /* 多日未完成按日期升序并截断 */
    char *ida = todo_add(ts, "更早的", "", "", "2026-12-10");
    char *idd = todo_add(ts, "中间日", "", "", "2026-12-15");
    GPtrArray *un2 = todo_list_unfinished_before(ts, "2026-12-18");
    CHECK(un2->len == 3 &&
          strcmp(((TodoItem *)g_ptr_array_index(un2, 0))->title, "更早的") == 0 &&
          strcmp(((TodoItem *)g_ptr_array_index(un2, 1))->title, "中间日") == 0 &&
          strcmp(((TodoItem *)g_ptr_array_index(un2, 2))->title, "昨天的活") == 0,
          "多日未完成按日期升序");
    g_ptr_array_free(un2, TRUE);

    printf("\n[5] 日期工具与单行化\n");
    char buf[16];
    todo_date_shift("2026-12-31", 1, buf, sizeof(buf));
    CHECK(strcmp(buf, "2027-01-01") == 0, "跨年 +1 天 → 2027-01-01");
    todo_date_shift("2028-03-01", -1, buf, sizeof(buf));
    CHECK(strcmp(buf, "2028-02-29") == 0, "闰年 3 月 1 日前一天为 2 月 29 日");
    todo_date_shift("2026-12-18", -1, buf, sizeof(buf));
    CHECK(strcmp(buf, "2026-12-17") == 0, "-1 天 → 2026-12-17");
    CHECK(todo_valid_date("2026-12-18") && !todo_valid_date("2026-02-30") &&
          !todo_valid_date("2026-13-01") && !todo_valid_date("2026-12-18x") &&
          !todo_valid_date(""), "日期合法性校验");
    char one[64];
    todo_oneline("  a\n\tb  c　d  ", one, sizeof(one));
    CHECK(strcmp(one, "a b c d") == 0, "单行化：空白合并并去首尾（含全角空格）");

    printf("\n[6] 重读 / 外部修改 / 删除\n");
    TodoStore *ts2 = todo_new(path);
    CHECK(todo_count(ts2) == todo_count(ts), "重新打开后条数一致");
    const TodoItem *r1 = todo_find_ptr(ts2, id1);
    CHECK(r1 && strcmp(r1->title, "写周报（改）") == 0 &&
          strcmp(r1->detail, "新详述\n第二行") == 0, "重新打开后字段保留");
    /* 外部改文件（mtime 变化） */
    char *txt = NULL;
    g_file_get_contents(path, &txt, NULL, NULL);
    CHECK(txt && json_parse(txt, NULL, 0) != NULL, "落盘文件是合法 JSON");
    g_free(txt);
    g_usleep(20000);
    char *manual =
        "{\n  \"next\": 50,\n  \"items\": [\n"
        "    {\"id\":\"7\",\"date\":\"2026-12-18\",\"done\":false,"
        "\"created\":\"\",\"done_at\":\"\",\"title\":\"手改加的\","
        "\"summary\":\"手工编辑\",\"detail\":\"**粗体**\"}\n  ]\n}\n";
    g_file_set_contents(path, manual, -1, NULL);
    CHECK(todo_reload_if_changed(ts2), "检测到外部修改并重载");
    CHECK(todo_count(ts2) == 1 && strcmp(todo_get(ts2, 0)->title, "手改加的") == 0,
          "外部内容读入正确");
    char *nid = todo_add(ts2, "新 id 不应撞号", "", "", "2026-12-18");
    CHECK(nid && strcmp(nid, "50") == 0, "新增 id 从外部 next 继续");

    CHECK(todo_remove(ts, id1) && !todo_find_ptr(ts, id1), "删除指定条目");
    CHECK(!todo_remove(ts, "nope"), "删除不存在条目返回 FALSE");
    CHECK(todo_remove(ts, id2) && todo_remove(ts, id3) && todo_remove(ts, id4), "清理其余条目");

    printf("\n[新] 三类任务：当日 / 长期 / 循环\n");
    {
        const char *cal = "{\"solarMonth\":12,\"solarDay\":19,"
                          "\"lunarMonth\":11,\"lunarDay\":1,"
                          "\"tibetanMonth\":10,\"tibetanDay\":10}";
        TodoExtra x;
        todo_extra_default(&x);
        CHECK(x.type == TODO_DAILY && strcmp(x.due_hhmm, "17:30") == 0,
              "默认当日任务、截止 17:30");

        /* 当日：显式指定日期，避免依赖「今天」导致跨天后断言失效 */
        g_snprintf(x.date, sizeof(x.date), "2026-12-19");
        char *da = todo_add_full(ts, "当日汇报", "", "", &x);
        /* 长期：12-01 ～ 12-31，00:00 */
        todo_extra_default(&x);
        x.type = TODO_LONGTERM;
        g_snprintf(x.date, sizeof(x.date), "2026-12-01");
        g_snprintf(x.due_date, sizeof(x.due_date), "2026-12-31");
        g_snprintf(x.due_hhmm, sizeof(x.due_hhmm), "00:00");
        char *lg = todo_add_full(ts, "长期项目", "", "", &x);
        /* 循环：农历 正月初一～初七（用 01-01～01-07 的月日数字模拟） */
        todo_extra_default(&x);
        x.type = TODO_RECURRING;
        x.cal = TODO_CAL_LUNAR;
        g_snprintf(x.from_md, sizeof(x.from_md), "11-01");
        g_snprintf(x.to_md, sizeof(x.to_md), "11-07");
        char *rc = todo_add_full(ts, "春节任务", "", "", &x);

        const TodoItem *ia = todo_find_ptr(ts, da);
        const TodoItem *il = todo_find_ptr(ts, lg);
        const TodoItem *ir = todo_find_ptr(ts, rc);
        CHECK(ia && ia->type == TODO_DAILY && strcmp(ia->due_hhmm, "17:30") == 0,
              "当日任务落盘类型/截止时刻正确");
        CHECK(il && il->type == TODO_LONGTERM && strcmp(il->due_date, "2026-12-31") == 0 &&
              strcmp(il->due_hhmm, "00:00") == 0, "长期任务起止/截止正确");
        CHECK(ir && ir->type == TODO_RECURRING && ir->cal == TODO_CAL_LUNAR &&
              strcmp(ir->from_md, "11-01") == 0, "循环任务历法/区间正确");

        CHECK(strcmp(todo_type_key(TODO_LONGTERM), "longterm") == 0 &&
              strcmp(todo_type_name(TODO_RECURRING), "每年") == 0, "类型名/键正确");
        CHECK(todo_type_from_key("recurring", TODO_DAILY) == TODO_RECURRING &&
              todo_cal_from_key("tibetan", TODO_CAL_SOLAR) == TODO_CAL_TIBETAN,
              "类型/历法字符串反解正确");

        /* 列表过滤：当日任务只在当天；长期在区间内；循环按历法月日 */
        GPtrArray *l19 = todo_list_for_date_full(ts, "2026-12-19", TRUE, cal);
        CHECK(todo_find_ptr(ts, da) && strcmp(ia->date, "2026-12-19") == 0 &&
              arr_has(l19, ia), "当日任务出现在其日期");
        CHECK(arr_has(l19, il), "长期任务在区间内出现");
        CHECK(arr_has(l19, ir), "循环任务按农历月日命中");
        g_ptr_array_free(l19, TRUE);

        GPtrArray *l01 = todo_list_for_date_full(ts, "2026-01-01", TRUE, cal);
        CHECK(!arr_has(l01, il), "长期任务在区间外不出现");
        g_ptr_array_free(l01, TRUE);

        /* 未补零日期先归一成 2026-12-03 再比较：应命中 12-01~12-31 的长期任务，
         * 而不是因为字符串比较落到 12-21~12-30 的区间里误命中。 */
        GPtrArray *l3 = todo_list_for_date_full(ts, "2026-12-3", TRUE, cal);
        CHECK(arr_has(l3, il), "未补零的 2026-12-3 归一为 12-03，命中 12-01~12-31 的长期任务");
        g_ptr_array_free(l3, TRUE);

        /* 精确复现用户场景：长期 12-21 ～ 12-30，月初/月末边界不误命中 */
        {
            TodoExtra rx2; todo_extra_default(&rx2);
            rx2.type = TODO_LONGTERM;
            g_snprintf(rx2.date, sizeof(rx2.date), "2026-12-21");
            g_snprintf(rx2.due_date, sizeof(rx2.due_date), "2026-12-30");
            char *lgr = todo_add_full(ts, "技术考试", "2026年绩效考核", "", &rx2);
            const TodoItem *ilr = todo_find_ptr(ts, lgr);
            struct { const char *d; int hit; } cases[] = {
                {"2026-12-01", 0}, {"2026-12-03", 0}, {"2026-12-04", 0},
                {"2026-12-20", 0}, {"2026-12-21", 1}, {"2026-12-30", 1},
                {"2026-12-31", 0}, {"2026-1-3", 0}, {"2026-12-3", 0},
            };
            for (size_t ci = 0; ci < sizeof(cases)/sizeof(cases[0]); ci++) {
                GPtrArray *la = todo_list_for_date_full(ts, cases[ci].d, TRUE, cal);
                char msg[128];
                snprintf(msg, sizeof(msg), "长期 12-21~12-30 在 %s %s", cases[ci].d,
                         cases[ci].hit ? "应命中" : "不应命中");
                CHECK(arr_has(la, ilr) == (cases[ci].hit != 0), msg);
                g_ptr_array_free(la, TRUE);
            }
            todo_remove(ts, lgr);
            g_free(lgr);
        }

        int m = 0, d = 0;
        CHECK(todo_cal_md(cal, TODO_CAL_LUNAR, &m, &d) && m == 11 && d == 1,
              "历法月日解析正确");
        CHECK(todo_recurring_active(ir, cal), "循环任务区间判断命中");
        TodoExtra rx; todo_extra_default(&rx); rx.type = TODO_RECURRING;
        rx.cal = TODO_CAL_SOLAR;
        g_snprintf(rx.from_md, sizeof(rx.from_md), "12-25");
        g_snprintf(rx.to_md, sizeof(rx.to_md), "01-05");
        char *cross = todo_add_full(ts, "跨年循环", "", "", &rx);
        CHECK(!todo_recurring_active(todo_find_ptr(ts, cross), cal),
              "跨年循环区间（12-25～01-05）在 12-19 不命中");
        const char *cal2 = "{\"solarMonth\":1,\"solarDay\":2,"
                           "\"lunarMonth\":11,\"lunarDay\":20,"
                           "\"tibetanMonth\":11,\"tibetanDay\":20}";
        CHECK(todo_recurring_active(todo_find_ptr(ts, cross), cal2),
              "跨年循环区间在 01-02 命中");
        todo_remove(ts, cross);
        g_free(cross);

        /* 期限文字：倒计时 / 终止日期、天 / 天+小时 */
        char *t1 = todo_deadline_text(ia, 0, 0);
        char *t2 = todo_deadline_text(il, 1, 0);
        char *t3 = todo_deadline_text(ir, 0, 1);
        CHECK(t1 && t2 && t3 && strstr(t3, "农历") != NULL,
              "三类期限文字均可生成，循环含历法名");
        g_free(t1); g_free(t2); g_free(t3);

        /* 已完成的过期任务不再计算倒计时/逾期，统一显示「已完成」 */
        const TodoItem *done_it = todo_find_ptr(ts, id4);
        if (done_it) {
            char *d0 = todo_deadline_text(done_it, 0, 1);
            char *d1 = todo_deadline_text(done_it, 1, 1);
            CHECK(d0 && strcmp(d0, "已完成") == 0 &&
                  d1 && strcmp(d1, "已完成") == 0,
                  "已完成待办不显示「已逾期」，统一显示「已完成」");
            g_free(d0); g_free(d1);
        }

        /* 落盘 JSON 含类型字段 */
        char *txt = NULL;
        g_file_get_contents(path, &txt, NULL, NULL);
        CHECK(txt && strstr(txt, "\"type\":\"recurring\"") != NULL &&
              strstr(txt, "\"cal\":\"lunar\"") != NULL, "JSON 落盘含类型与历法");
        g_free(txt);

        todo_remove(ts, da); todo_remove(ts, lg); todo_remove(ts, rc);
        g_free(da); g_free(lg); g_free(rc);
    }

    /* 损坏文件不崩溃 */
    g_file_set_contents(path, "{{{{ not json", -1, NULL);
    TodoStore *ts3 = todo_new(path);
    CHECK(ts3 && todo_count(ts3) == 0, "损坏文件当作空列表处理");
    todo_free(ts3);

    (void)ida; (void)idd;
    g_free(nid);
    g_free(id1); g_free(id2); g_free(id3); g_free(id4);
    g_free(ida); g_free(idd);
    todo_free(ts2);
    todo_free(ts);
    g_unlink(path);
    g_free(path);

    printf("\n%s (失败 %d 项)\n\n", g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
