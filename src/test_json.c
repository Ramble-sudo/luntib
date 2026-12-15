/* test_json.c —— JSON 解析器单元测试
 * 重点覆盖：中文、转义、代理对、嵌套、畸形输入、深路径取值。
 */
#include "json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0, g_pass = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("  ✓ %s\n", msg); g_pass++; } \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

#define CHECK_STR(got, want, msg) do { \
    const char *g_ = (got), *w_ = (want); \
    if (g_ && strcmp(g_, w_) == 0) { printf("  ✓ %s\n", msg); g_pass++; } \
    else { printf("  ✗ %s  得到「%s」期望「%s」\n", msg, g_ ? g_ : "(null)", w_); g_fail++; } \
} while (0)

static void t_basic(void) {
    printf("\n[1] 基础类型\n");
    Json *j = json_parse("{\"a\":1,\"b\":\"x\",\"c\":true,\"d\":null,\"e\":[1,2]}", NULL, 0);
    CHECK(j != NULL, "解析成功");
    if (!j) return;
    CHECK(json_get_int(j, "a") == 1, "整数 = 1");
    CHECK_STR(json_get_str(j, "b"), "x", "字符串 = x");
    CHECK(json_get_bool(j, "c") == 1, "布尔 true");
    CHECK(json_type(json_get(j, "d")) == JSON_NULL, "null 类型正确");
    CHECK(json_len(json_get(j, "e")) == 2, "数组长度 2");
    CHECK(json_get_int(j, "e.1") == 2, "数组下标取值");
    json_free(j);
}

static void t_chinese(void) {
    printf("\n[2] 中文与转义\n");
    /* 直接是 UTF-8 中文 */
    Json *j = json_parse("{\"name\":\"中秋节\",\"desc\":\"月圆\\u4e2d\\u79cb\"}", NULL, 0);
    CHECK(j != NULL, "解析成功");
    if (!j) return;
    CHECK_STR(json_get_str(j, "name"), "中秋节", "直接 UTF-8 中文");
    CHECK_STR(json_get_str(j, "desc"), "月圆中秋", "\\u4e2d\\u79cb 转成中文");
    json_free(j);

    /* 常见转义符 */
    Json *k = json_parse("{\"s\":\"a\\tb\\nc\\\"d\\\\e\\/f\"}", NULL, 0);
    CHECK(k != NULL, "转义解析成功");
    if (k) {
        CHECK_STR(json_get_str(k, "s"), "a\tb\nc\"d\\e/f", "制表/换行/引号/反斜杠/斜杠");
        json_free(k);
    }
}

static void t_surrogate(void) {
    printf("\n[3] Unicode 代理对（emoji 等 4 字节字符）\n");
    /* U+1F600 😀 = D83D DE00 */
    Json *j = json_parse("{\"e\":\"\\ud83d\\ude00\"}", NULL, 0);
    CHECK(j != NULL, "代理对解析成功");
    if (j) {
        const char *s = json_get_str(j, "e");
        CHECK(strlen(s) == 4, "输出 4 字节 UTF-8");
        CHECK((unsigned char)s[0] == 0xF0, "首字节 F0");
        json_free(j);
    }

    /* 孤立高位代理应替换为 U+FFFD 而不是崩溃 */
    Json *k = json_parse("{\"e\":\"\\ud83d\"}", NULL, 0);
    CHECK(k != NULL, "孤立代理不崩溃");
    if (k) json_free(k);
}

static void t_nested(void) {
    printf("\n[4] 嵌套与深路径\n");
    const char *src =
        "{\"upcoming\":[{\"name\":\"药师佛节日\",\"days\":2},"
        "{\"name\":\"莲师荟供日\",\"days\":4}],"
        "\"lunar\":{\"monthLabel\":\"冬月\",\"dayLabel\":\"初七\",\"leap\":false}}";
    Json *j = json_parse(src, NULL, 0);
    CHECK(j != NULL, "解析成功");
    if (!j) return;
    CHECK(json_len(json_get(j, "upcoming")) == 2, "upcoming 有 2 项");
    CHECK_STR(json_get_str(j, "upcoming.0.name"), "药师佛节日", "第一项名称");
    CHECK(json_get_int(j, "upcoming.1.days") == 4, "第二项天数");
    CHECK_STR(json_get_str(j, "lunar.monthLabel"), "冬月", "嵌套对象取值");
    CHECK(json_get_bool(j, "lunar.leap") == 0, "false 解析为 0");
    CHECK(json_path(j, "upcoming.0.nope") == NULL, "不存在的路径返回 NULL");
    json_free(j);
}

static void t_numbers(void) {
    printf("\n[5] 数字格式\n");
    Json *j = json_parse("{\"i\":-42,\"f\":3.14,\"e\":1e3,\"z\":0}", NULL, 0);
    CHECK(j != NULL, "解析成功");
    if (!j) return;
    CHECK(json_get_int(j, "i") == -42, "负数");
    CHECK(json_get_num(j, "f") > 3.13 && json_get_num(j, "f") < 3.15, "小数");
    CHECK(json_get_int(j, "e") == 1000, "科学计数法");
    CHECK(json_get_int(j, "z") == 0, "零");
    json_free(j);
}

static void t_malformed(void) {
    printf("\n[6] 畸形输入必须优雅失败（不崩溃、不泄漏）\n");
    struct { const char *src; const char *why; } bad[] = {
        {"{", "对象未闭合"},
        {"[1,2", "数组未闭合"},
        {"{\"a\":}", "缺少值"},
        {"{\"a\" 1}", "缺少冒号"},
        {"{a:1}", "键未加引号"},
        {"\"abc", "字符串未闭合"},
        {"", "空文档"},
        {"{\"a\":1}extra", "尾部垃圾"},
        {"{\"a\":\"\\q\"}", "非法转义"},
        {"{\"a\":\"\\u12\"}", "\\u 位数不足"},
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char err[128] = "";
        Json *j = json_parse(bad[i].src, err, sizeof(err));
        char msg[128];
        snprintf(msg, sizeof(msg), "%s → 返回 NULL 且有错误信息", bad[i].why);
        CHECK(j == NULL && err[0] != 0, msg);
        if (j) json_free(j);
    }
}

static void t_deep(void) {
    printf("\n[7] 深层嵌套不爆栈\n");
    /* 构造 100 层嵌套，超过上限应被拒绝 */
    char buf[512];
    int p = 0;
    for (int i = 0; i < 100; i++) buf[p++] = '[';
    for (int i = 0; i < 100; i++) buf[p++] = ']';
    buf[p] = 0;
    char err[128] = "";
    Json *j = json_parse(buf, err, sizeof(err));
    CHECK(j == NULL, "超过深度上限被拒绝");
    printf("     错误信息: %s\n", err);

    /* 合理深度应正常 */
    Json *k = json_parse("[[[[[[1]]]]]]", NULL, 0);
    CHECK(k != NULL, "6 层嵌套正常");
    if (k) json_free(k);
}

static void t_large(void) {
    printf("\n[8] 较大数组（模拟真实月历数据）\n");
    char *buf = malloc(200000);
    int p = snprintf(buf, 200000, "{\"days\":[");
    for (int i = 0; i < 500; i++) {
        p += snprintf(buf + p, 200000 - (size_t)p,
            "%s{\"d\":%d,\"lunar\":\"初七\",\"fest\":[\"药师佛节日\"]}",
            i ? "," : "", i + 1);
    }
    snprintf(buf + p, 200000 - (size_t)p, "]}");

    Json *j = json_parse(buf, NULL, 0);
    CHECK(j != NULL, "500 项数组解析成功");
    if (j) {
        const Json *days = json_get(j, "days");
        CHECK(json_len(days) == 500, "长度 500");
        CHECK(json_get_int(days, "499.d") == 500, "末项取值正确");
        CHECK_STR(json_get_str(days, "499.lunar"), "初七", "末项中文正确");
        CHECK(json_len(json_path(j, "days.0.fest")) == 1, "内层数组正确");
        json_free(j);
    }
    free(buf);
}

/* json_escape：转义后再解析回来必须与原文一致。
 * 这条是回归测试 —— 曾用 g_strescape 转义中文，产出 \346\265\213 这种
 * 八进制序列（非法 JSON），导致中文节日名整条保存失败。 */
static void t_escape(void) {
    printf("\n[8] json_escape 往返\n");

    const char *cases[] = {
        "测试节日甲",              /* 纯中文 */
        "药师佛节日",              /* 带"佛"这类常用字 */
        "含\"引号\"的名字",        /* 双引号 */
        "反斜杠\\路径",            /* 反斜杠 */
        "换行\n制表\t混排",        /* 控制字符 */
        "混合 ABC 中文 123",       /* 中英数字 */
        "",                        /* 空串 */
    };
    int n = (int)(sizeof(cases) / sizeof(cases[0]));

    for (int i = 0; i < n; i++) {
        char *esc = json_escape(cases[i]);
        CHECK(esc != NULL, "转义返回非空");
        if (!esc) continue;

        /* 八进制转义是非法 JSON，绝不能出现 */
        CHECK(strstr(esc, "\\3") == NULL, "不含八进制转义");

        /* 包成 JSON 再解析，值必须完全还原 */
        size_t blen = strlen(esc) + 32;
        char *doc = malloc(blen);
        snprintf(doc, blen, "{\"k\":\"%s\"}", esc);
        Json *j = json_parse(doc, NULL, 0);
        if (j) {
            CHECK(strcmp(json_get_str(j, "k"), cases[i]) == 0, "往返一致");
            json_free(j);
        } else {
            printf("     ✗ 无法解析: %s\n", doc);
            CHECK(0, "往返一致");
        }
        free(doc);
        free(esc);
    }

    /* 空白字符必须转成短转义，不能被原样吞进 JSON 字符串 */
    char *ln = json_escape("a\nb");
    printf("     换行转义结果: '%s'\n", ln);
    CHECK(ln && strcmp(ln, "a\\nb") == 0, "换行转为 \\n");
    free(ln);
}

int main(void) {
    t_basic();
    t_chinese();
    t_surrogate();
    t_nested();
    t_numbers();
    t_malformed();
    t_deep();
    t_large();
    t_escape();

    printf("\n通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
