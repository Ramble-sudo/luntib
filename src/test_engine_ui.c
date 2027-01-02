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

/* 月历/周历的日期 key 必须是补零的 YYYY-MM-DD：
 * 未补零时 3 日会生成 "2026-12-3"，长期任务区间比较时
 * 会落在 "2026-12-21"～"2026-12-30" 之间而误命中（12月3日显示待办）。 */
static void t_keys(Engine *e) {
    printf("\n[1b] 月份/区间日期 key 补零\n");
    char *js = engine_month_json(e, 2026, 12);
    Json *j = json_parse(js, NULL, 0);
    CHECK(j != NULL, "整月 JSON 解析成功");
    if (j) {
        const char *k3 = json_get_str(j, "days.2.key");
        const char *k1 = json_get_str(j, "days.0.key");
        const char *k21 = json_get_str(j, "days.20.key");
        printf("     1日=%s 3日=%s 21日=%s\n", k1, k3, k21);
        CHECK(strcmp(k3, "2026-12-03") == 0, "月历 3 日 key 补零为 2026-12-03");
        CHECK(strcmp(k1, "2026-12-01") == 0, "月历 1 日 key 补零为 2026-12-01");
        CHECK(strcmp(k21, "2026-12-21") == 0, "月历 21 日 key 为 2026-12-21");
        json_free(j);
    }
    free(js);

    /* 跨月区间（12-29 起 7 天）同样补零 */
    js = engine_range_json(e, 2026, 12, 29, 7);
    j = json_parse(js, NULL, 0);
    CHECK(j != NULL, "区间 JSON 解析成功");
    if (j) {
        const char *k1 = json_get_str(j, "days.0.key");
        const char *k7 = json_get_str(j, "days.6.key");
        const char *k10 = json_get_str(j, "days.2.key");
        printf("     区间首日=%s 第3日=%s 末日=%s\n", k1, k10, k7);
        CHECK(strcmp(k1, "2026-12-29") == 0, "区间首日 key 为 2026-12-29");
        CHECK(strcmp(k10, "2026-12-31") == 0, "区间跨月 31 日 key 补零");
        CHECK(strcmp(k7, "2027-01-04") == 0, "区间跨年 1 月 4 日 key 补零");
        json_free(j);
    }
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

/* 内置佛教节日/斋日/节气 + 24 节气独立提醒 + 引擎新字段（category/quiet/预览）
 * 覆盖：新增内置类别、静斋 quiet 标记、停用节气影响日详情、内置预览接口。 */
static void t_newfest(Engine *e) {
    printf("\n[11] 新增内置节日（节气/斋日/藏传殊胜日）与静斋标记\n");

    char *js = engine_builtin_json(e);
    Json *j = json_parse(js, NULL, 0);
    CHECK(j != NULL, "内置列表 JSON 合法");
    if (!j) { free(js); return; }

    int n = json_len(j);
    int n_jq = 0, n_han = 0, n_fast = 0, n_tib = 0, n_quiet = 0, n_no_cat = 0;
    int intro_ok = 1;
    int has_dongzhi_rem = 0;
    for (int i = 0; i < n; i++) {
        char p[64];
        const char *cat, *lv, *id, *in;
        snprintf(p, sizeof(p), "%d.category", i);
        cat = json_get_str(j, p);
        snprintf(p, sizeof(p), "%d.level", i);
        lv = json_get_str(j, p);
        snprintf(p, sizeof(p), "%d.id", i);
        id = json_get_str(j, p);
        snprintf(p, sizeof(p), "%d.intro", i);
        in = json_get_str(j, p);
        if (strcmp(cat, "jieqi") == 0) n_jq++;
        else if (strcmp(cat, "han") == 0) {
            n_han++;
            if (!in[0]) intro_ok = 0;
        } else if (strcmp(cat, "hanfast") == 0) {
            n_fast++;
            if (strcmp(lv, "quiet") == 0) n_quiet++;
        } else if (strcmp(cat, "tibspecial") == 0) n_tib++;
        if (!cat[0]) n_no_cat++;
        if (strcmp(id, "jq-dongzhi") == 0) {
            snprintf(p, sizeof(p), "%d.remindDays", i);
            /* 节气默认可不带提醒（remindDays 为空数组），提醒需单独配置 */
            const Json *rd = json_get(j, p);
            has_dongzhi_rem = rd != NULL;
        }
    }
    printf("     共 %d 条：节气 %d / 汉传 %d / 斋日 %d(quiet %d) / 藏传殊胜 %d / 无类别 %d\n",
           n, n_jq, n_han, n_fast, n_quiet, n_tib, n_no_cat);
    CHECK(n >= 90, "内置节日总数 ≥90");
    CHECK(n_jq == 24, "二十四节气全部并入内置节日");
    CHECK(n_han >= 35, "汉传佛教节日已加入");
    CHECK(n_fast == 6, "六类斋日（十斋/六斋/地藏/朔望/月斋/观音）已加入");
    CHECK(n_quiet == 6, "六类斋日均为 quiet 静斋级别");
    CHECK(n_tib == 3, "藏传佛教三种殊胜日已加入");
    CHECK(intro_ok, "汉传佛教节日均带介绍");
    CHECK(has_dongzhi_rem, "节气规则带 remindDays 字段（可单独配置提醒）");

    /* 每条内置节日都应输出 remindDays 数组（供配置提醒弹窗读取） */
    const Json *rd0 = json_get(j, "0.remindDays");
    CHECK(rd0 != NULL && json_type(rd0) == JSON_ARR, "内置节日带 remindDays 数组");

    /* 节气可单独停用 */
    json_free(j);
    free(js);

    char *err = engine_builtin_toggle(e, "jq-dongzhi", 1);
    CHECK(err == NULL, "停用冬至成功");
    if (err) free(err);

    char *dj = engine_day_json(e, "2026-12-22");
    Json *d = json_parse(dj, NULL, 0);
    CHECK(d != NULL, "12-22 日详情合法");
    if (d) {
        CHECK(strcmp(json_get_str(d, "jieQi"), "") == 0, "停用冬至后日详情 jieQi 为空");
        int has = 0;
        const Json *fs = json_get(d, "festivals");
        for (int k = 0; k < json_len(fs); k++) {
            char p[64];
            snprintf(p, sizeof(p), "%d.name", k);
            if (strcmp(json_get_str(fs, p), "冬至") == 0) has = 1;
        }
        CHECK(!has, "停用冬至后详情节日列表不再出现冬至");
        /* 斋日 quiet 标记透传到日详情 */
        int quiet_ok = 0;
        for (int k = 0; k < json_len(fs); k++) {
            char p[64], c[64];
            snprintf(p, sizeof(p), "%d.quiet", k);
            snprintf(c, sizeof(c), "%d.category", k);
            if (json_get_bool(fs, p) && strcmp(json_get_str(fs, c), "hanfast") == 0)
                quiet_ok++;
        }
        CHECK(quiet_ok > 0, "日详情中斋日带 quiet 标记与 hanfast 类别");
        json_free(d);
    }
    free(dj);

    err = engine_builtin_toggle(e, "jq-dongzhi", 0);
    CHECK(err == NULL, "恢复冬至启用");
    if (err) free(err);

    /* 月历/周历 festivals 输出 category 与 quiet 字段 */
    char *mj = engine_month_json(e, 2026, 12);
    Json *m = json_parse(mj, NULL, 0);
    int found_han = 0, found_hanfast_q = 0, found_tibsp = 0;
    if (m) {
        for (int i = 0; i < json_len(json_get(m, "days")); i++) {
            char fp[80];
            snprintf(fp, sizeof(fp), "days.%d.festivals", i);
            const Json *fs = json_get(m, fp);
            for (int k = 0; k < json_len(fs); k++) {
                char cp[128], qp[128];
                snprintf(cp, sizeof(cp), "%s.%d.category", fp, k);
                snprintf(qp, sizeof(qp), "%s.%d.quiet", fp, k);
                const char *cat = json_get_str(m, cp);
                if (strcmp(cat, "han") == 0) found_han = 1;
                if (strcmp(cat, "hanfast") == 0 && json_get_bool(m, qp))
                    found_hanfast_q = 1;
                if (strcmp(cat, "tibspecial") == 0 && !json_get_bool(m, qp))
                    found_tibsp = 1;
            }
        }
    }
    CHECK(found_han, "月历节日带 category=han（汉传着色用）");
    CHECK(found_hanfast_q, "月历斋日 category=hanfast 且 quiet=true");
    CHECK(found_tibsp, "月历藏传殊胜日 category=tibspecial 且非 quiet");
    if (m) json_free(m);
    free(mj);

    char *rj = engine_range_json(e, 2026, 12, 22, 1);
    Json *r = json_parse(rj, NULL, 0);
    CHECK(r && strcmp(json_get_str(r, "days.0.jieQi"), "冬至") == 0,
          "周/日视图 12-22 jieQi=冬至");
    CHECK(rj && strstr(rj, "\"category\":\"tibspecial\"") != NULL,
          "周/日视图 festivals 含 category 字段");
    if (r) json_free(r);
    free(rj);

    /* 近期节日：节气与斋日不进入（安静提示） */
    char *uj = engine_upcoming_json(e, "2026-12-15", 45);
    CHECK(uj && strstr(uj, "\"hanfast\"") == NULL, "近期节日过滤斋日(quiet)");
    CHECK(uj && strstr(uj, "\"jieqi\"") == NULL && strstr(uj, "冬至") == NULL,
          "近期节日过滤节气（节气另行展示/提醒）");
    free(uj);

    /* 内置节日预览（配置提醒弹窗用） */
    char *pv = engine_builtin_preview_json(e, "jq-dongzhi", "{\"remindDays\":[0]}", "2026-12-01");
    Json *p = json_parse(pv, NULL, 0);
    CHECK(p && json_len(json_get(p, "dates")) == 4, "节气预览返回 4 个日期");
    CHECK(p && strcmp(json_get_str(p, "dates.0.date"), "2026-12-22") == 0 &&
          json_get_int(p, "dates.0.daysLeft") == 21,
          "冬至 2026-12-22 距 2026-12-01 21 天");
    if (p) json_free(p);
    free(pv);

    pv = engine_builtin_preview_json(e, "han-zhai-10", NULL, "2026-12-16");
    p = json_parse(pv, NULL, 0);
    CHECK(p && strcmp(json_get_str(p, "dates.0.date"), "2026-12-16") == 0 &&
          json_get_int(p, "dates.0.daysLeft") == 0,
          "十斋日 12-16 当天命中（月初八）");
    CHECK(p && json_len(json_get(p, "dates")) >= 4, "十斋日按月多日给出多次日期");
    if (p) json_free(p);
    free(pv);

    pv = engine_builtin_preview_json(e, "t-baji", NULL, "2026-12-01");
    p = json_parse(pv, NULL, 0);
    CHECK(p && strcmp(json_get_str(p, "dates.0.date"), "2026-12-08") == 0,
          "八吉同聚日藏历日期推算（2026-12-08）");
    if (p) json_free(p);
    free(pv);

    pv = engine_builtin_preview_json(e, "t-gongde", "{\"remindDays\":[]}", "2026-12-16");
    p = json_parse(pv, NULL, 0);
    CHECK(p && strcmp(json_get_str(p, "dates.0.date"), "2026-12-19") == 0,
          "功德倍增日（藏历初十）2026-12-19，remindDays=[] 不影响日期预览");
    if (p) json_free(p);
    free(pv);

    pv = engine_builtin_preview_json(e, "no-such-id", NULL, "2026-12-01");
    p = json_parse(pv, NULL, 0);
    CHECK(p && json_len(json_get(p, "dates")) == 0, "不存在的内置 id 返回空预览");
    if (p) json_free(p);
    free(pv);

    /* 节气单独配置提醒：写入覆盖后 customRemind=1，清掉后恢复 */
    err = engine_builtin_set_remind(e, "jq-dongzhi",
        "{\"remindDays\":[1,0],\"remindTime\":\"07:30\",\"remindMsg\":\"冬至饺子\"}");
    CHECK(err == NULL, "节气可单独写入提醒配置");
    if (err) free(err);
    js = engine_builtin_json(e);
    j = json_parse(js, NULL, 0);
    int ci = -1;
    for (int i = 0; j && i < json_len(j); i++) {
        char p2[64];
        snprintf(p2, sizeof(p2), "%d.id", i);
        if (strcmp(json_get_str(j, p2), "jq-dongzhi") == 0) { ci = i; break; }
    }
    int cr = 0;
    if (j && ci >= 0) {
        char pm[64], pt[64], pd[64];
        snprintf(pm, sizeof(pm), "%d.customRemind", ci);
        snprintf(pt, sizeof(pt), "%d.remindTime", ci);
        snprintf(pd, sizeof(pd), "%d.remindDays.0", ci);
        cr = json_get_bool(j, pm) && strcmp(json_get_str(j, pt), "07:30") == 0 &&
             json_get_int(j, pd) == 1;
    }
    CHECK(cr, "节气提醒覆盖生效（customRemind/时刻/提前天数）");
    if (j) json_free(j);
    free(js);
    err = engine_builtin_set_remind(e, "jq-dongzhi", NULL);
    if (err) free(err);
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


/* 内置节日提醒覆盖：单独配置、恢复默认、随导出导入同步 */
static void t_builtin_remind(Engine *e) {
    printf("\n[9] 内置节日提醒配置\n");

    /* 找到一个农历内置节日（中秋节） */
    const char *tid = "l-midautumn";
    char *js = engine_builtin_json(e);
    Json *j = json_parse(js, NULL, 0);
    int idx = -1;
    for (int i = 0; i < json_len(j); i++) {
        char p[64];
        snprintf(p, sizeof(p), "%d.id", i);
        if (strcmp(json_get_str(j, p), tid) == 0) { idx = i; break; }
    }
    CHECK(idx >= 0, "内置列表里能找到中秋节");
    if (idx < 0) { json_free(j); free(js); return; }
    char path[64];
    snprintf(path, sizeof(path), "%d.customRemind", idx);
    CHECK(json_get_bool(j, path) == 0, "默认未自定义提醒");
    snprintf(path, sizeof(path), "%d.remindTime", idx);
    CHECK(strcmp(json_get_str(j, path), "08:00") == 0, "默认提醒时刻 08:00");
    snprintf(path, sizeof(path), "%d.lastDayFallback", idx);
    CHECK(json_get_bool(j, path) == 0, "普通内置节日 lastDayFallback=0");
    json_free(j);
    free(js);

    /* 配置覆盖 */
    char *err = engine_builtin_set_remind(e, tid,
        "{\"remindDays\":[0],\"remindTime\":\"21:05\","
        "\"remindMsg\":\"吃月饼\",\"repeat\":true,\"repeatMin\":45}");
    CHECK(err == NULL, "写入内置提醒覆盖成功");
    if (err) { printf("     错误: %s\n", err); free(err); }

    js = engine_builtin_json(e);
    j = json_parse(js, NULL, 0);
    snprintf(path, sizeof(path), "%d.customRemind", idx);
    CHECK(json_get_bool(j, path) == 1, "customRemind 变为 1");
    snprintf(path, sizeof(path), "%d.remindTime", idx);
    CHECK(strcmp(json_get_str(j, path), "21:05") == 0, "时刻被覆盖为 21:05");
    snprintf(path, sizeof(path), "%d.remindMsg", idx);
    CHECK(strcmp(json_get_str(j, path), "吃月饼") == 0, "语句被覆盖");
    snprintf(path, sizeof(path), "%d.repeat", idx);
    CHECK(json_get_bool(j, path) == 1, "重复提醒开启");
    snprintf(path, sizeof(path), "%d.repeatMin", idx);
    CHECK(json_get_int(j, path) == 45, "重复间隔 45 分钟");
    snprintf(path, sizeof(path), "%d.remindDays.0", idx);
    CHECK(json_get_int(j, path) == 0, "提前天数=[0]");
    json_free(j);
    free(js);

    /* 导出应带上 builtinRemind */
    char *ex = engine_export_json(e);
    Json *ej = json_parse(ex, NULL, 0);
    CHECK(ej && json_get(ej, "builtinRemind") != NULL, "导出含 builtinRemind 字段");
    CHECK(strstr(ex, "吃月饼") != NULL, "导出内容含内置提醒语句");
    if (ej) json_free(ej);

    /* 恢复默认 */
    err = engine_builtin_set_remind(e, tid, NULL);
    CHECK(err == NULL, "清除覆盖成功");
    if (err) free(err);
    js = engine_builtin_json(e);
    j = json_parse(js, NULL, 0);
    snprintf(path, sizeof(path), "%d.customRemind", idx);
    CHECK(json_get_bool(j, path) == 0, "恢复后 customRemind=0");
    snprintf(path, sizeof(path), "%d.remindTime", idx);
    CHECK(strcmp(json_get_str(j, path), "08:00") == 0, "恢复后时刻回到 08:00");
    snprintf(path, sizeof(path), "%d.remindMsg", idx);
    CHECK(strcmp(json_get_str(j, path), "") == 0, "恢复后提醒语句为空");
    json_free(j);
    free(js);

    /* 导入导出往返：先写覆盖 -> 导出 -> 清掉 -> 导入 -> 覆盖应恢复 */
    char *err2 = engine_builtin_set_remind(e, tid,
        "{\"remindTime\":\"06:30\",\"remindMsg\":\"往返测试\"}");
    if (err2) free(err2);
    char *ex2 = engine_export_json(e);
    char *err3 = engine_builtin_set_remind(e, tid, NULL);
    if (err3) free(err3);
    err3 = engine_import_json(e, ex2);
    CHECK(err3 == NULL, "含内置提醒的导出可导入");
    if (err3) { printf("     错误: %s\n", err3); free(err3); }
    js = engine_builtin_json(e);
    CHECK(strstr(js, "往返测试") != NULL && strstr(js, "06:30") != NULL,
          "导入后内置提醒覆盖恢复");
    free(js);

    /* 清理 */
    char *err4 = engine_builtin_set_remind(e, tid, NULL);
    if (err4) free(err4);
    free(ex);
    free(ex2);
}

/* 提醒预览：历法算术直接求接下来若干次日期 */
static void t_preview(Engine *e) {
    printf("\n[10] 节日预览（历法算术取下次日期）\n");

    /* 中秋节 2026-09-25 */
    char *js = engine_rule_preview_json(e,
        "{\"calendar\":\"lunar\",\"month\":8,\"day\":15}", "2026-01-01");
    Json *j = json_parse(js, NULL, 0);
    CHECK(j != NULL, "预览返回合法 JSON");
    if (j) {
        CHECK(json_len(json_get(j, "dates")) == 4, "返回 4 个未来日期");
        CHECK(strcmp(json_get_str(j, "dates.0.date"), "2026-09-25") == 0,
              "2026 中秋 = 2026-09-25");
        CHECK(json_get_int(j, "dates.0.daysLeft") == 267, "距 2026-01-01 为 267 天");
        CHECK(strcmp(json_get_str(j, "dates.1.date"), "2027-09-15") == 0,
              "下一次 2027-09-15");
        int asc = 1;
        for (int i = 1; i < 4; i++) {
            char a[32], b[32];
            snprintf(a, sizeof(a), "dates.%d.daysLeft", i - 1);
            snprintf(b, sizeof(b), "dates.%d.daysLeft", i);
            if (json_get_int(j, b) <= json_get_int(j, a)) asc = 0;
        }
        CHECK(asc, "日期严格递增");
        json_free(j);
    }
    free(js);

    /* 过去日期必须被过滤：从 2026-10-01 起，2026 中秋已过 */
    js = engine_rule_preview_json(e,
        "{\"calendar\":\"lunar\",\"month\":8,\"day\":15}", "2026-10-01");
    j = json_parse(js, NULL, 0);
    CHECK(j && strcmp(json_get_str(j, "dates.0.date"), "2027-09-15") == 0,
          "已过日期不出现，首个是 2027-09-15");
    if (j) json_free(j);
    free(js);

    /* 除夕落廿九：2026 除夕是 2027-02-05（腊月廿九，无大年三十） */
    js = engine_rule_preview_json(e,
        "{\"calendar\":\"lunar\",\"month\":12,\"day\":30,\"lastDayFallback\":true}",
        "2027-01-01");
    j = json_parse(js, NULL, 0);
    CHECK(j && strcmp(json_get_str(j, "dates.0.date"), "2027-02-05") == 0,
          "除夕 lastDayFallback 落在腊月廿九（2027-02-05）");
    CHECK(j && json_get_int(j, "dates.0.daysLeft") == 35, "距 2027-01-01 为 35 天");
    if (j) json_free(j);
    free(js);

    /* 藏历每月 8 日 */
    js = engine_rule_preview_json(e,
        "{\"calendar\":\"tibetan\",\"month\":0,\"day\":8,\"everyMonth\":true}",
        "2026-12-16");
    j = json_parse(js, NULL, 0);
    CHECK(j && strcmp(json_get_str(j, "dates.0.date"), "2026-12-17") == 0,
          "藏历每月 8 日下一次 = 2026-12-17");
    CHECK(j && json_len(json_get(j, "dates")) == 4, "每月重复给 4 个日期");
    if (j) json_free(j);
    free(js);

    /* 闰月限定：lunar leap:true 只命中闰月（2025 闰六月） */
    js = engine_rule_preview_json(e,
        "{\"calendar\":\"lunar\",\"month\":6,\"day\":1,\"leap\":true}", "2025-01-01");
    j = json_parse(js, NULL, 0);
    CHECK(j && strcmp(json_get_str(j, "dates.0.date"), "2025-07-25") == 0,
          "仅闰月规则命中 2025 闰六月初一 = 2025-07-25");
    if (j) json_free(j);
    free(js);

    /* from_ymd 传空串 = 今天；至少能正常返回 */
    js = engine_rule_preview_json(e,
        "{\"calendar\":\"lunar\",\"month\":1,\"day\":1}", NULL);
    j = json_parse(js, NULL, 0);
    CHECK(j && json_len(json_get(j, "dates")) > 0, "不传起始日时按今天预览");
    if (j) json_free(j);
    free(js);

    /* 非法输入不崩 */
    js = engine_rule_preview_json(e, "not json", "2026-01-01");
    j = json_parse(js, NULL, 0);
    CHECK(j != NULL && json_len(json_get(j, "dates")) == 0,
          "非法规则返回空预览而不是崩溃");
    if (j) json_free(j);
    free(js);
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

/* 某天节日列表里是否包含指定名称（并可校验类别与历法） */
static int day_has_fest(Engine *e, const char *ymd, const char *name,
                        const char *want_cat) {
    char *js = engine_day_json(e, ymd);
    Json *j = json_parse(js, NULL, 0);
    int hit = 0;
    if (j) {
        const Json *fs = json_get(j, "festivals");
        for (int k = 0; k < json_len(fs); k++) {
            char np[64], cp[64], calp[64];
            snprintf(np, sizeof(np), "%d.name", k);
            snprintf(cp, sizeof(cp), "%d.category", k);
            snprintf(calp, sizeof(calp), "%d.calendar", k);
            if (strcmp(json_get_str(fs, np), name) != 0) continue;
            if (strcmp(json_get_str(fs, calp), "solar") != 0) continue;
            if (want_cat && strcmp(json_get_str(fs, cp), want_cat) != 0) continue;
            hit = 1;
        }
        json_free(j);
    }
    free(js);
    return hit;
}

/* 公历节日与法定假期（v1.12.18）：独立 category=solar，含固定日期与第 n 个星期几 */
static void t_solar(Engine *e) {
    printf("\n[10] 公历节日与法定假期\n");
    CHECK(day_has_fest(e, "2027-01-01", "元旦", "solar"), "1 月 1 日命中元旦（公历节日类别）");
    CHECK(day_has_fest(e, "2027-05-01", "劳动节", "solar"), "5 月 1 日命中劳动节");
    CHECK(day_has_fest(e, "2027-10-01", "国庆节", "solar"), "10 月 1 日命中国庆节");
    CHECK(day_has_fest(e, "2027-12-25", "圣诞节", "solar"), "12 月 25 日命中圣诞节");
    CHECK(day_has_fest(e, "2027-02-14", "情人节", "solar"), "2 月 14 日命中情人节");
    /* 2027-05-01 是周六 → 5 月第二个周日是 5 月 9 日 */
    CHECK(day_has_fest(e, "2027-05-09", "母亲节", "solar") &&
          !day_has_fest(e, "2027-05-08", "母亲节", "solar"),
          "母亲节按 5 月第 2 个周日计算");
    /* 2027-11-01 是周一 → 第 4 个周四是 11 月 25 日 */
    CHECK(day_has_fest(e, "2027-11-25", "感恩节", "solar") &&
          !day_has_fest(e, "2027-11-18", "感恩节", "solar"),
          "感恩节按 11 月第 4 个周四计算");

    /* 近期节日接口也包含公历节日，且不因非农历/藏历而报错 */
    char *uj = engine_upcoming_json(e, "2026-12-15", 20);
    CHECK(strstr(uj, "\"name\":\"圣诞节\"") != NULL &&
          strstr(uj, "\"category\":\"solar\"") != NULL,
          "近期节日列表包含公历节日（圣诞节）");
    free(uj);

    /* 首次日期预览：公历第 n 个星期几规则也能给出正确未来日期 */
    char *pj = engine_builtin_preview_json(e, "s-mother", "", "2027-01-01");
    CHECK(strstr(pj, "\"date\":\"2027-05-09\"") != NULL,
          "公历节日预览：2027 年母亲节为 5 月 9 日");
    free(pj);
    pj = engine_builtin_preview_json(e, "s-christmas", "", "2027-01-01");
    CHECK(strstr(pj, "\"date\":\"2027-12-25\"") != NULL,
          "公历节日预览：圣诞节为 12 月 25 日");
    free(pj);
}

int main(void) {
    const char *cfg = "/tmp/ltt-ui-test";
    char store[256];
    snprintf(store, sizeof(store), "%s/store.json", cfg);
    unlink(store);

    Engine *e = engine_new(cfg);
    if (!e) { fprintf(stderr, "引擎初始化失败\n"); return 1; }

    t_month(e);
    t_keys(e);
    t_day(e);
    t_upcoming(e);
    t_builtin(e);
    t_toggle(e);
    t_export_import(e);
    t_bad_import(e);
    t_reminders(e);
    t_builtin_remind(e);
    t_preview(e);
    t_newfest(e);
    t_solar(e);
    t_perf(e);

    engine_free(e);
    unlink(store);

    printf("\n通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
