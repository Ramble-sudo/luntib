/* test_export.c —— 提示语 / 待办 / 备忘录导出与完成时间测试（无 GUI 依赖） */
#include "quotes.h"
#include "todo.h"
#include "memo.h"
#include "json.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

static char *test_tmp_path(const char *name) {
    char *p = g_build_filename("/tmp", name, NULL);
    g_unlink(p);
    return p;
}

int main(void) {
    char *qpath = test_tmp_path("luntib-test-export-quotes.json");
    char *tpath = test_tmp_path("luntib-test-export-todos.json");
    char *mpath = test_tmp_path("luntib-test-export-memos.json");

    printf("\n[1] 提示语导出（整体 / 当前组 / 按类型，MD / JSON / 文本）\n");
    Quotes *q = quotes_new(qpath);
    int gi = quotes_group_add(q, "测试名言组");
    CHECK(gi >= 0, "新增测试组");
    quotes_group_set_category(q, gi, QUOTES_CAT_QUOTE);
    int ii = quotes_item_add_full(q, gi, "路漫漫其修远兮\n吾将上下而求索", "离骚", "屈原");
    CHECK(ii >= 0, "新增多行带出处条目");
    int gi2 = quotes_group_add(q, "测试诗词组");
    quotes_group_set_category(q, gi2, QUOTES_CAT_POEM);
    quotes_item_add(q, gi2, "床前明月光");

    char *all_md = quotes_export(q, QUOTES_EXPORT_ALL, 0, QUOTES_CAT_QUOTE, QUOTES_EXPORT_MD);
    CHECK(all_md && strstr(all_md, "测试名言组") && strstr(all_md, "测试诗词组") &&
          strstr(all_md, "屈原") && strstr(all_md, "吾将上下而求索"),
          "整体 Markdown 含全部组与多行正文/落款");
    g_free(all_md);
    char *one_json = quotes_export(q, QUOTES_EXPORT_GROUP, gi2, QUOTES_CAT_QUOTE, QUOTES_EXPORT_JSON);
    Json *jo = one_json ? json_parse(one_json, NULL, 0) : NULL;
    CHECK(jo && json_len(json_get(jo, "groups")) == 1 &&
          strstr(one_json, "测试诗词组") && !strstr(one_json, "测试名言组"),
          "当前组 JSON 只有一个组且合法");
    json_free(jo); g_free(one_json);
    char *cat_txt = quotes_export(q, QUOTES_EXPORT_CATEGORY, -1, QUOTES_CAT_QUOTE, QUOTES_EXPORT_TEXT);
    CHECK(cat_txt && strstr(cat_txt, "屈原") && !strstr(cat_txt, "床前明月光") &&
          strstr(cat_txt, "---"), "按类型纯文本只含名言类且保留导入分隔符");
    g_free(cat_txt);
    quotes_free(q);

    printf("\n[2] 待办完成时间与导出（创建/完成/期限/类型/状态）\n");
    TodoStore *ts = todo_new(tpath);
    TodoExtra x;
    todo_extra_default(&x);
    char *id1 = todo_add_full(ts, "长期任务A", "概要A", "# 详述A\n- 项目", &x);
    (void)id1;
    TodoExtra x2;
    todo_extra_default(&x2);
    x2.type = TODO_LONGTERM;
    g_snprintf(x2.due_date, sizeof(x2.due_date), "2026-12-30");
    char *id2 = todo_add_full(ts, "长期任务B", "概要B", "详述B", &x2);
    CHECK(todo_set_done_at(ts, id2, "2026-12-26 15:30") &&
          strcmp(todo_find_ptr(ts, id2)->done_at, "2026-12-26T15:30:00") == 0 &&
          todo_find_ptr(ts, id2)->done,
          "手动补录完成时间并规整为 ISO 格式（秒补 00）");
    CHECK(!todo_set_done_at(ts, id2, "不是时间"), "非法完成时间被拒且不改数据");
    CHECK(todo_set_done_at(ts, id2, "") && !todo_find_ptr(ts, id2)->done &&
          todo_find_ptr(ts, id2)->done_at[0] == 0,
          "清空完成时间同步取消完成状态");
    CHECK(todo_set_done_at(ts, id2, "2026-12-26T16:45:12"), "再用 T 分隔格式设置完成时间");
    char now[32];
    todo_now_stamp(now, sizeof(now));
    CHECK(strlen(now) == 19 && now[4] == '-' && now[10] == 'T', "todo_now_stamp 格式正确");

    TodoExportFilter f = {0};
    f.type = -1; f.done = -1;
    char *md = todo_export(ts, &f, TODO_EXPORT_MD);
    CHECK(md && strstr(md, "长期任务A") && strstr(md, "长期任务B") &&
          strstr(md, "完成时间：2026-12-26T16:45:12"), "Markdown 导出含完成时间与全部条目");
    g_free(md);

    f.time_field = "done_at"; f.from = "2026-12-26"; f.to = "2026-12-26";
    char *by_done = todo_export(ts, &f, TODO_EXPORT_CSV);
    CHECK(by_done && strstr(by_done, "长期任务B") && !strstr(by_done, "长期任务A") &&
          g_str_has_prefix(by_done, "\xEF\xBB\xBF"),
          "按完成时间筛选 CSV 只含已完成项并带 UTF-8 BOM");
    g_free(by_done);

    memset(&f, 0, sizeof(f));
    f.type = -1; f.done = -1;
    f.time_field = "due_date"; f.from = "2026-12-30"; f.to = "2026-12-30";
    f.type = TODO_LONGTERM;
    char *by_due = todo_export(ts, &f, TODO_EXPORT_JSON);
    Json *tj = by_due ? json_parse(by_due, NULL, 0) : NULL;
    CHECK(tj && json_len(json_get(tj, "items")) == 1 &&
          strstr(by_due, "长期任务B"), "按最终期限 + 类型筛选 JSON 合法且正确");
    json_free(tj); g_free(by_due);

    memset(&f, 0, sizeof(f));
    f.type = -1; f.done = 0;
    char *undone = todo_export(ts, &f, TODO_EXPORT_MD);
    CHECK(undone && strstr(undone, "长期任务A") && !strstr(undone, "长期任务B"),
          "按状态筛选只含未完成项");
    g_free(undone);
    todo_free(ts);

    printf("\n[3] 备忘录 CRUD 与导出\n");
    MemoStore *ms = memo_new(mpath);
    CHECK(memo_count(ms) == 0, "初始为空");
    char *mid1 = memo_add(ms, "灵感一", "# 标题\n\n**重要** 的想法");
    char *mid2 = memo_add(ms, "", "## 自动标题\n正文关键词");
    CHECK(memo_count(ms) == 2 && mid1 && mid2, "新增两条，空标题自动取正文首行");
    CHECK(strcmp(memo_find_ptr(ms, mid2)->title, "自动标题") == 0, "自动提取 Markdown 标题");
    CHECK(memo_update(ms, mid1, "灵感一（改）", "# 改后的想法"), "修改内容与标题");
    CHECK(strcmp(memo_find_ptr(ms, mid1)->title, "灵感一（改）") == 0, "修改已落盘到内存模型");
    char *mmd = memo_export(ms, NULL, MEMO_EXPORT_MD);
    CHECK(mmd && strstr(mmd, "灵感一（改）") && strstr(mmd, "自动标题"), "Markdown 导出含两条");
    g_free(mmd);
    char *mjson = memo_export(ms, "关键词", MEMO_EXPORT_JSON);
    Json *mj = mjson ? json_parse(mjson, NULL, 0) : NULL;
    CHECK(mj && json_len(json_get(mj, "items")) == 1 && strstr(mjson, "自动标题"),
          "按关键词过滤的 JSON 导出合法");
    json_free(mj); g_free(mjson);
    CHECK(memo_remove(ms, mid1) && memo_count(ms) == 1, "删除条目");
    memo_free(ms);

    printf("\n[4] 备忘录按关键字/创建时间/修改时间搜索与筛选导出（v1.12.3）\n");
    {
        char *fpath = test_tmp_path("luntib-test-memo-filter.json");
        const char *data =
            "{\"next\":4,\"items\":["
            "{\"id\":\"1\",\"title\":\"甲 灵感\",\"created\":\"2026-12-20T10:00:00\","
            "\"updated\":\"2026-12-25T10:00:00\",\"content\":\"# 正文A\\n**重要** 的想法\"},"
            "{\"id\":\"2\",\"title\":\"乙 计划\",\"created\":\"2026-12-24T09:00:00\","
            "\"updated\":\"2026-12-24T09:00:00\",\"content\":\"计划, 含逗号\\n\\\"引号\\\"\"},"
            "{\"id\":\"3\",\"title\":\"丙 灵感\",\"created\":\"2026-12-27T08:00:00\","
            "\"updated\":\"2026-12-27T09:00:00\",\"content\":\"关键字在正文\"}"
            "]}";
        g_file_set_contents(fpath, data, -1, NULL);
        MemoStore *fs = memo_new(fpath);
        CHECK(memo_count(fs) == 3, "载入 3 条带不同创建/修改时间的备忘录");
        CHECK(memo_get(fs, 0)->content && strstr(memo_get(fs, 0)->content, "**重要**") &&
              memo_get(fs, 2)->content && strstr(memo_get(fs, 2)->content, "关键字在正文"),
              "重启后 Markdown 正文完整保留（json_parse_ref + json_unescape）");

        MemoFilter f = {0};
        f.sort = MEMO_SORT_UPDATED;
        f.keyword = "灵感";
        int n = 0;
        int *idx = memo_sorted_indices(fs, &f, &n);
        CHECK(n == 2 && strcmp(memo_get(fs, idx[0])->id, "3") == 0 &&
              strcmp(memo_get(fs, idx[1])->id, "1") == 0,
              "关键字搜索命中 2 条并按修改时间倒序");
        g_free(idx);

        memset(&f, 0, sizeof(f));
        f.sort = MEMO_SORT_CREATED;
        f.created_from = "2026-12-24";
        f.created_to = "2026-12-26";
        idx = memo_sorted_indices(fs, &f, &n);
        CHECK(n == 1 && strcmp(memo_get(fs, idx[0])->id, "2") == 0,
              "创建日期区间（含首尾）只命中 12-24 的条目");
        g_free(idx);

        memset(&f, 0, sizeof(f));
        f.sort = MEMO_SORT_CREATED;
        f.keyword = "关键字";
        f.created_from = "2026-12-26";
        idx = memo_sorted_indices(fs, &f, &n);
        CHECK(n == 1 && strcmp(memo_get(fs, idx[0])->id, "3") == 0,
              "关键字 + 创建起始日期组合筛选生效");

        char *md = memo_export_filtered(fs, &f, MEMO_EXPORT_MD);
        CHECK(md && strstr(md, "共 1 条") && strstr(md, "丙 灵感") &&
              !strstr(md, "甲 灵感"), "筛选结果与 Markdown 导出一致");
        g_free(md);

        memset(&f, 0, sizeof(f));
        f.sort = MEMO_SORT_TITLE;
        f.updated_from = "2026-12-25";
        idx = memo_sorted_indices(fs, &f, &n);
        CHECK(n == 2 && strcmp(memo_get(fs, idx[0])->id, "3") == 0,
              "修改时间区间筛选 + 标题升序可用");
        g_free(idx);

        memset(&f, 0, sizeof(f));
        f.sort = MEMO_SORT_UPDATED;
        char *csv = memo_export_filtered(fs, &f, MEMO_EXPORT_CSV);
        CHECK(csv && g_str_has_prefix(csv, "\xEF\xBB\xBF") &&
              strstr(csv, "ID,标题,创建时间,修改时间,正文(Markdown)") &&
              strstr(csv, "\"计划, 含逗号\n\"\"引号\"\"\""),
              "CSV 导出带 UTF-8 BOM 且正确转义逗号/换行/引号");
        g_free(csv);

        char *js = memo_export_filtered(fs, &f, MEMO_EXPORT_JSON);
        Json *jp = js ? json_parse(js, NULL, 0) : NULL;
        CHECK(jp && json_len(json_get(jp, "items")) == 3, "JSON 全量导出合法");
        json_free(jp); g_free(js);

        memo_free(fs);
        g_unlink(fpath);
        g_free(fpath);
    }

    g_unlink(qpath); g_unlink(tpath); g_unlink(mpath);
    g_free(qpath); g_free(tpath); g_free(mpath);
    printf("\n%s：%d 项失败\n", g_fail ? "失败" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
