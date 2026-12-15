/* test_engine.c —— 历法引擎桥接层测试
 * 验证：取数可用、字段齐全、自定义节日增删改与持久化生效。
 */
#include "engine.h"
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

/* JSON 里是否含某个 key */
static int has_key(const char *json, const char *key) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    return strstr(json, pat) != NULL;
}

/* 取字符串字段，调用方负责 free */
static char *get_str(const char *json, const char *key) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return strdup("");
    p += strlen(pat);
    while (*p && (*p == ':' || *p == ' ')) p++;
    if (*p != '"') return strdup("");
    p++;
    char *out = malloc(strlen(p) + 1);
    size_t k = 0;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) p++;
        out[k++] = *p++;
    }
    out[k] = 0;
    return out;
}

int main(void) {
    const char *cfg = "/tmp/luntib-test";
    char store[256];
    snprintf(store, sizeof(store), "%s/store.json", cfg);
    unlink(store);

    printf("\n[1] 引擎初始化\n");
    Engine *e = engine_new(cfg);
    CHECK(e != NULL, "Duktape 堆与 5 个 JS 模块加载成功");
    if (!e) return 1;

    printf("\n[2] 悬浮提示文本\n");
    char *tip = engine_tooltip_text(e);
    printf("     ────────\n");
    for (char *line = strtok(tip, "\n"); line; line = strtok(NULL, "\n"))
        printf("     %s\n", line);
    printf("     ────────\n");
    CHECK(strlen(tip) > 10, "提示文本非空");
    free(tip);

    printf("\n[3] 面板 JSON 字段完整性\n");
    char *json = engine_panel_json(e);
    const char *need[] = {"solar", "weekday", "lunarYear", "lunarDay", "ganZhi",
                          "tibetanYear", "tibetanDay", "todayFestivals", "upcoming"};
    for (size_t i = 0; i < sizeof(need) / sizeof(need[0]); i++) {
        char msg[128];
        snprintf(msg, sizeof(msg), "含字段 %s", need[i]);
        CHECK(has_key(json, need[i]), msg);
    }

    char *solar = get_str(json, "solar");
    char *lunar = get_str(json, "lunarDay");
    char *tib = get_str(json, "tibetanDay");
    printf("     公历=%s 农历=%s 藏历=%s\n", solar, lunar, tib);
    CHECK(strlen(solar) > 4, "公历日期有值");
    CHECK(strlen(lunar) > 0, "农历日期有值");
    CHECK(strlen(tib) > 0, "藏历日期有值");
    free(solar); free(lunar); free(tib);

    /* 藏历与农历不应完全相同（否则说明藏历引擎没生效） */
    printf("\n[4] 藏历确实独立于农历\n");
    char *lj = get_str(json, "lunarYear");
    char *tj = get_str(json, "tibetanYear");
    printf("     农历年=%s 藏历年=%s\n", lj, tj);
    CHECK(strlen(tj) > 0, "藏历年有值");
    CHECK(strcmp(lj, tj) != 0, "藏历年与农历年表述不同");
    free(lj); free(tj);
    free(json);

    printf("\n[5] 自定义节日：新增\n");
    char *before = engine_custom_list(e);
    int n0 = (int)strlen(before);
    printf("     新增前: %s\n", n0 > 2 ? before : "（空）");
    free(before);

    char *err = engine_custom_add(e,
        "{\"calendar\":\"lunar\",\"month\":8,\"day\":15,\"name\":\"测试中秋\","
        "\"remindDays\":[0,1]}");
    CHECK(err == NULL, "add 返回成功");
    if (err) { printf("     错误: %s\n", err); free(err); }

    char *after = engine_custom_list(e);
    CHECK(strstr(after, "测试中秋") != NULL, "列表里出现「测试中秋」");
    printf("     新增后: %.200s\n", after);
    free(after);

    printf("\n[6] 自定义节日：持久化到磁盘\n");
    CHECK(access(store, F_OK) == 0, "store.json 已写入");
    char *disk = NULL;
    if (g_file_get_contents(store, &disk, NULL, NULL)) {
        CHECK(strstr(disk, "测试中秋") != NULL, "文件内容包含新节日");
        g_free(disk);
    }
    engine_free(e);

    printf("\n[7] 重启后能否读回（持久化真正生效）\n");
    Engine *e2 = engine_new(cfg);
    CHECK(e2 != NULL, "重新初始化引擎");
    char *relist = engine_custom_list(e2);
    CHECK(strstr(relist, "测试中秋") != NULL, "重启后仍能读到「测试中秋」");
    free(relist);

    printf("\n[8] 自定义节日：删除并清理\n");
    /* 从列表里取 id */
    char *lst = engine_custom_list(e2);
    char *idp = strstr(lst, "\"id\"");
    CHECK(idp != NULL, "列表项含 id 字段");
    if (idp) {
        char idbuf[128] = "";
        const char *c = idp + 4;
        while (*c && (*c == ':' || *c == ' ')) c++;
        if (*c == '"') {
            c++;
            size_t k = 0;
            while (*c && *c != '"' && k < sizeof(idbuf) - 1) idbuf[k++] = *c++;
            idbuf[k] = 0;
        }
        printf("     待删除 id=%s\n", idbuf);
        char *e3 = engine_custom_remove(e2, idbuf);
        CHECK(e3 == NULL, "remove 返回成功");
        if (e3) free(e3);
        char *final = engine_custom_list(e2);
        CHECK(strstr(final, "测试中秋") == NULL, "删除后列表里不再有它");
        free(final);
    }
    free(lst);

    engine_free(e2);
    unlink(store);

    printf("\n%s（失败 %d 项）\n\n",
           g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
