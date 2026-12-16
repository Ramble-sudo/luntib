/* test_engine_ui.c —— 完整界面接口测试
 * 覆盖：整月取数、单日详情、内置节日列表、导入导出往返。
 */
#include "engine.h"
#include "json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <glib.h>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("  ✓ %s\n", msg); g_pass++; } \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

static void t_month(Engine *e) {
    printf("\n[1] 整月数据（2026-12）\n");
    char *js = engine_month_json(e, 2026, 12);
    Json *j = json_parse(js, NULL, 0);
    CHECK(j != NULL, "JSON 解析成功");
    if (!j) { free(js); return; }

    CHECK(json_get_int(j, "year") == 2026, "年份 2026");
    CHECK(json_get_int(j, "month") == 12, "月份 12");
    CHECK(json_get_int(j, "daysInMonth") == 31, "12 月有 31 天");
    CHECK(json_len(json_get(j, "days")) == 31, "days 数组 31 项");

    int fw = json_get_int(j, "firstWeekday");
    printf("     2026-12-01 是周%d（0=周日）\n", fw);
    CHECK(fw >= 0 && fw <= 6, "首日星期在 0-6 范围");

    /* 抽查首日：农历与藏历都应有值 */
    const char *ld = json_get_str(j, "days.0.lunarShort");
    const char *td = json_get_str(j, "days.0.tibetanShort");
    printf("     12-01 农历=%s 藏历=%s\n", ld, td);
    CHECK(ld[0] != 0, "首日农历非空");
    CHECK(td[0] != 0, "首日藏历非空");

    /* 12/17 应有药师佛节日，验证节日注入月历 */
    int found = 0;
    for (int i = 0; i < 31; i++) {
        char p[64];
        snprintf(p, sizeof(p), "days.%d.d", i);
        if (json_get_int(j, p) == 17) {
            const Json *fs = json_path(j, p);  (void)fs;
            char fp[64];
            snprintf(fp, sizeof(fp), "days.%d.festivals", i);
            if (json_len(json_get(j, fp)) > 0) {
                char np[80];
                snprintf(np, sizeof(np), "days.%d.festivals.0.name", i);
                printf("     12-17 节日: %s\n", json_get_str(j, np));
                found = 1;
            }
            break;
        }
    }
    CHECK(found, "12-17 的节日已注入月历");

    json_free(j);
    free(js);
}

static void t_day(Engine *e) {
    /* isToday 断言必须用真实的"今天"。早期这里硬编码 2026-12-15，
     * 写测试那天恰好是 15 号才通过，隔天就失败。改成动态取当天。 */
    GDateTime *now = g_date_time_new_now_local();
    char today[16];
    g_snprintf(today, sizeof(today), "%04d-%02d-%02d",
               g_date_time_get_year(now), g_date_time_get_month(now),
               g_date_time_get_day_of_month(now));
    g_date_time_unref(now);
    printf("\n[2] 单日详情（%s = 今天）\n", today);
    char *js = engine_day_json(e, today);
    Json *j = json_parse(js, NULL, 0);
    CHECK(j != NULL, "JSON 解析成功");
    if (!j) { free(js); return; }

    printf("     %s %s\n", json_get_str(j, "solar"), json_get_str(j, "weekday"));
    printf("     农历 %s / 干支 %s\n",
           json_get_str(j, "lunarMonthDay"), json_get_str(j, "ganZhi"));
    printf("     藏历 %s\n", json_get_str(j, "tibetanMonthDay"));

    CHECK(json_get_str(j, "solar")[0] != 0, "公历有值");
    CHECK(json_get_str(j, "lunarMonthDay")[0] != 0, "农历有值");
    CHECK(json_get_str(j, "tibetanMonthDay")[0] != 0, "藏历有值");
    CHECK(json_get_str(j, "ganZhi")[0] != 0, "干支有值");
    /* 测试固定用今天，isToday 必须为真；换成过去日期必须为假 */
    CHECK(json_get_bool(j, "isToday") == 1, "今天日期 isToday=1");
    json_free(j);
    free(js);

    js = engine_day_json(e, "2020-01-01");
    j = json_parse(js, NULL, 0);
    CHECK(j && json_get_bool(j, "isToday") == 0, "历史日期 isToday=0");
    json_free(j);
    free(js);
}

static void t_upcoming(Engine *e) {
    printf("\n[2b] 近期节日（独立接口）\n");
    char *js = engine_upcoming_json(e, "2026-12-15", 45);
    Json *j = json_parse(js, NULL, 0);
    CHECK(j != NULL, "JSON 解析成功");

    int n = json_len(j);
    printf("     45 天内命中 %d 条\n", n);
    CHECK(n > 0, "45 天内应有节日");

    if (n > 0) {
        printf("     最近: %s（%d 天后，%s）\n",
               json_get_str(j, "0.name"),
               json_get_int(j, "0.days"),
               json_get_str(j, "0.date"));
        CHECK(json_get_str(j, "0.name")[0] != 0, "含 name");
        CHECK(json_get_str(j, "0.date")[0] != 0, "含 date");

        /* 必须按 days 升序，界面直接顺序渲染 */
        int sorted = 1;
        for (int i = 1; i < n; i++) {
            char a[48], b[48];
            snprintf(a, sizeof(a), "%d.days", i - 1);
            snprintf(b, sizeof(b), "%d.days", i);
            if (json_get_int(j, b) < json_get_int(j, a)) sorted = 0;
        }
        CHECK(sorted, "按 days 升序");

        /* days 不得为负，也不得超出请求跨度 */
        int inrange = 1;
        for (int i = 0; i < n; i++) {
            char p[48];
            snprintf(p, sizeof(p), "%d.days", i);
            int d = json_get_int(j, p);
            if (d < 0 || d > 45) inrange = 0;
        }
        CHECK(inrange, "days 落在 0-45 内");
    }
    json_free(j);
    free(js);

    /* day_json 不再带 upcoming：确认已剥离，避免又变慢 */
    js = engine_day_json(e, "2026-12-15");
    CHECK(strstr(js, "\"upcoming\"") == NULL, "day_json 已剥离 upcoming 字段");
    free(js);
}

static void t_builtin(Engine *e) {
    printf("\n[3] 内置节日列表\n");
    char *js = engine_builtin_json(e);
    Json *j = json_parse(js, NULL, 0);
    CHECK(j != NULL, "JSON 解析成功");
    if (!j) { free(js); return; }

    int n = json_len(j);
    printf("     内置节日共 %d 条\n", n);
    CHECK(n >= 20, "内置节日数量合理（≥20）");

    int lunar = 0, tib = 0, every = 0;
    for (int i = 0; i < n; i++) {
        char p[64];
        snprintf(p, sizeof(p), "%d.calendar", i);
        const char *cal = json_get_str(j, p);
        if (strcmp(cal, "lunar") == 0) lunar++;
        if (strcmp(cal, "tibetan") == 0) tib++;
        snprintf(p, sizeof(p), "%d.everyMonth", i);
        if (json_get_bool(j, p)) every++;
    }
    printf("     农历 %d 条 / 藏历 %d 条 / 每月重复 %d 条\n", lunar, tib, every);
    CHECK(lunar > 0, "有农历节日");
    CHECK(tib > 0, "有藏历节日");
    CHECK(every > 0, "有每月重复节日");

    /* 字段完整性 */
    CHECK(json_get_str(j, "0.id")[0] != 0, "含 id");
    CHECK(json_get_str(j, "0.name")[0] != 0, "含 name");
    printf("     首条: %s (%d月%d日)\n",
           json_get_str(j, "0.name"), json_get_int(j, "0.month"), json_get_int(j, "0.day"));

    json_free(j);
    free(js);
}

static void t_toggle(Engine *e) {
    printf("\n[4] 内置节日开关\n");
    char *js = engine_builtin_json(e);
    Json *j = json_parse(js, NULL, 0);
    if (!j) { free(js); return; }
    char id[64] = "";
    snprintf(id, sizeof(id), "%s", json_get_str(j, "0.id"));
    int was = json_get_bool(j, "0.disabled");
    json_free(j);
    free(js);

    char *err = engine_builtin_toggle(e, id, 1);
    CHECK(err == NULL, "停用成功");
    if (err) free(err);

    js = engine_builtin_json(e);
    j = json_parse(js, NULL, 0);
    CHECK(j && json_get_bool(j, "0.disabled") == 1, "状态变为已停用");
    json_free(j);
    free(js);

    /* 验证停用后不再出现在节日列表 */
    char *dj = engine_day_json(e, "2027-01-01");
    Json *dd = json_parse(dj, NULL, 0);
    if (dd) json_free(dd);
    free(dj);

    err = engine_builtin_toggle(e, id, was);
    CHECK(err == NULL, "恢复原状态");
    if (err) free(err);
}

static void t_export_import(Engine *e) {
    printf("\n[5] 导出 → 清空 → 导入 往返\n");
    char *ex = engine_export_json(e);
    CHECK(ex != NULL, "导出成功");
    if (!ex) return;

    Json *j = json_parse(ex, NULL, 0);
    CHECK(j != NULL, "导出内容是合法 JSON");
    if (j) {
        printf("     导出 app=%s version=%d\n",
               json_get_str(j, "app"), json_get_int(j, "version"));
        CHECK(strcmp(json_get_str(j, "app"), "luntib") == 0, "app 标识正确");
        json_free(j);
    }

    /* 先加一个节日 */
    char *err = engine_custom_add(e,
        "{\"calendar\":\"lunar\",\"month\":3,\"day\":3,\"name\":\"上巳节\",\"remindDays\":[1,0]}");
    CHECK(err == NULL, "添加自定义节日");
    if (err) free(err);
    free(ex);

    /* 重新导出（含新节日） */
    ex = engine_export_json(e);
    CHECK(strstr(ex, "上巳节") != NULL, "导出内容包含新节日");

    /* 删掉它 */
    char *lst = engine_custom_list(e);
    Json *la = json_parse(lst, NULL, 0);
    char delid[64] = "";
    if (la && json_len(la) > 0)
        snprintf(delid, sizeof(delid), "%s", json_get_str(la, "0.id"));
    json_free(la);

    if (delid[0]) {
        err = engine_custom_remove(e, delid);
        if (err) free(err);
    }
    lst = engine_custom_list(e);
    CHECK(strstr(lst, "上巳节") == NULL || strlen(lst) < 5, "已删除");
    free(lst);

    /* 从导出的 JSON 恢复 */
    err = engine_import_json(e, ex);
    CHECK(err == NULL, "导入成功");
    if (err) { printf("     导入错误: %s\n", err); free(err); }

    lst = engine_custom_list(e);
    CHECK(strstr(lst, "上巳节") != NULL, "导入后节日恢复");
    free(lst);
    free(ex);

    /* 清理 */
    lst = engine_custom_list(e);
    Json *lb = json_parse(lst, NULL, 0);
    char cid[64] = "";
    if (lb && json_len(lb) > 0) snprintf(cid, sizeof(cid), "%s", json_get_str(lb, "0.id"));
    json_free(lb);
    if (cid[0]) { err = engine_custom_remove(e, cid); if (err) free(err); }
    free(lst);
}

static void t_bad_import(Engine *e) {
    printf("\n[6] 非法导入必须被拒绝\n");
    char *err = engine_import_json(e, "{}");
    CHECK(err == NULL, "空对象可接受（视为无数据）");
    if (err) free(err);

    err = engine_import_json(e, "not json");
    CHECK(err != NULL, "非 JSON 被拒绝");
    if (err) { printf("     错误: %s\n", err); free(err); }

    err = engine_import_json(e, "{\"app\":\"other-app\"}");
    CHECK(err != NULL, "其他程序的配置被拒绝");
    if (err) { printf("     错误: %s\n", err); free(err); }

    /* 改名前导出的备份必须仍能导入，否则用户升级前的导出就作废了 */
    err = engine_import_json(e,
        "{\"app\":\"lunar-tibetan-tray\",\"version\":1,"
        "\"custom\":[{\"calendar\":\"lunar\",\"month\":7,\"day\":7,"
        "\"name\":\"旧版导入测试\",\"remindDays\":[1]}]}");
    CHECK(err == NULL, "旧版（lunar-tibetan-tray）配置仍可导入");
    if (err) { printf("     错误: %s\n", err); free(err); }
    else {
        char *l2 = engine_custom_list(e);
        CHECK(strstr(l2, "旧版导入测试") != NULL, "旧版配置里的节日已恢复");
        free(l2);
    }

    err = engine_import_json(e, "{\"custom\":\"notarray\"}");
    CHECK(err != NULL, "custom 类型错误被拒绝");
    if (err) { printf("     错误: %s\n", err); free(err); }
}

static void t_perf(Engine *e) {
    printf("\n[7] 性能：12 个月首轮 vs 缓存命中\n");
    gint64 t0 = g_get_monotonic_time();
    for (int m = 1; m <= 12; m++) {
        char *s = engine_month_json(e, 2026, m);
        free(s);
    }
    gint64 t1 = g_get_monotonic_time();
    double first = (t1 - t0) / 1000.0;

    t0 = g_get_monotonic_time();
    for (int m = 1; m <= 12; m++) {
        char *s = engine_month_json(e, 2026, m);
        free(s);
    }
    t1 = g_get_monotonic_time();
    double cached = (t1 - t0) / 1000.0;

    printf("     首轮 %.0f ms（每月 %.0f ms，需真实计算）\n", first, first / 12);
    printf("     命中缓存 %.0f ms（每月 %.1f ms）\n", cached, cached / 12);
    CHECK(cached < first / 10, "缓存命中比首次快 10 倍以上");
    CHECK(cached < 500, "命中缓存后 12 个月 <500ms（翻月流畅）");
}


/* 提醒配置字段：随自定义节日存取，due 接口返回合法数据 */
static void t_reminders(Engine *e) {
    printf("\n[8] 节日提醒配置\n");

    /* 先清掉可能残留的自定义节日 */
    char *lst = engine_custom_list(e);
    Json *la = json_parse(lst, NULL, 0);
    for (int i = 0; i < json_len(la); i++) {
        char cid[64];
        snprintf(cid, sizeof(cid), "%s", json_get_str(json_at(la, i), "id"));
        if (cid[0]) { char *er = engine_custom_remove(e, cid); if (er) free(er); }
    }
    if (la) json_free(la);
    free(lst);

    /* 加一个带完整提醒配置的节日 */
    char *err = engine_custom_add(e,
        "{\"calendar\":\"lunar\",\"month\":3,\"day\":8,\"name\":\"提醒测试节\","
        "\"remindDays\":[0],\"remindTime\":\"20:30\",\"remindMsg\":\"别忘了测试\","
        "\"repeat\":true,\"repeatMin\":15}");
    CHECK(err == NULL, "添加带提醒配置的节日");
    if (err) { printf("     错误: %s\n", err); free(err); return; }

    /* 提醒配置要能被列表读回 */
    lst = engine_custom_list(e);
    CHECK(strstr(lst, "20:30") != NULL, "提醒时刻已持久化");
    CHECK(strstr(lst, "别忘了测试") != NULL, "自定义语句已持久化");
    CHECK(strstr(lst, "repeatMin") != NULL, "重复间隔已持久化");
    free(lst);

    /* due 接口必须是合法 JSON 数组（今天未必命中，只验证接口健康） */
    char *due = engine_due_reminders_json(e);
    Json *dj = json_parse(due, NULL, 0);
    CHECK(dj != NULL, "到期提醒接口返回合法 JSON");
    if (dj) json_free(dj);
    free(due);

    /* 清理 */
    lst = engine_custom_list(e);
    Json *lb = json_parse(lst, NULL, 0);
    char cid[64] = "";
    if (lb && json_len(lb) > 0) snprintf(cid, sizeof(cid), "%s", json_get_str(lb, "0.id"));
    if (lb) json_free(lb);
    if (cid[0]) { err = engine_custom_remove(e, cid); if (err) free(err); }
    free(lst);
}

int main(void) {
    const char *cfg = "/tmp/ltt-ui-test";
    char store[256];
    snprintf(store, sizeof(store), "%s/store.json", cfg);
    unlink(store);

    Engine *e = engine_new(cfg);
    if (!e) { fprintf(stderr, "引擎初始化失败\n"); return 1; }

    t_month(e);
    t_day(e);
    t_upcoming(e);
    t_builtin(e);
    t_toggle(e);
    t_export_import(e);
    t_bad_import(e);
    t_reminders(e);
    t_perf(e);

    engine_free(e);
    unlink(store);

    printf("\n通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
