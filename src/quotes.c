/* quotes.c —— 浮窗提示语系统实现
 * 配置：~/.config/luntib/quotes.json
 *   { "freq": "hourly", "active": ["格言","诗词"],
 *     "groups": [ { "name":"格言", "items":["...","..."] }, ... ] }
 * 同一时段内用时间做种子，保证稳定；换时段自然换一条。
 */
#include "quotes.h"
#include "json.h"
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct Quotes {
    char *path;
    Json *root;
    QuotesFreq freq;
};

/* 内置默认语料：四组，覆盖中文、英文、藏文 */
static const char *DEFAULT_JSON =
    "{\n"
    "  \"freq\": \"hourly\",\n"
    "  \"active\": [\"格言\", \"诗词\", \"偈颂\", \"藏文\", \"English\"],\n"
    "  \"groups\": [\n"
    "    {\"name\":\"格言\", \"items\":[\n"
    "      \"勿以善小而不为，勿以恶小而为之\",\n"
    "      \"己所不欲，勿施于人\",\n"
    "      \"千里之行，始于足下\",\n"
    "      \"静以修身，俭以养德\",\n"
    "      \"海纳百川，有容乃大\"\n"
    "    ]},\n"
    "    {\"name\":\"诗词\", \"items\":[\n"
    "      \"春有百花秋有月，夏有凉风冬有雪\",\n"
    "      \"但愿人长久，千里共婵娟\",\n"
    "      \"行到水穷处，坐看云起时\",\n"
    "      \"采菊东篱下，悠然见南山\",\n"
    "      \"长风破浪会有时，直挂云帆济沧海\"\n"
    "    ]},\n"
    "    {\"name\":\"偈颂\", \"items\":[\n"
    "      \"诸行无常，是生灭法\",\n"
    "      \"身是菩提树，心如明镜台\",\n"
    "      \"菩提本无树，明镜亦非台\",\n"
    "      \"慈悲为怀，智慧为灯\"\n"
    "    ]},\n"
    "    {\"name\":\"藏文\", \"items\":[\n"
    "      \"བཀྲ་ཤིས་བདེ་ལེགས།\",\n"
    "      \"སེམས་ཅན་ཐམས་ཅད་བདེ་བར་གྱུར།\",\n"
    "      \"དགེ་བ་ཅུང་ཡང་མ་བྱེད་ཅིག\"\n"
    "    ]},\n"
    "    {\"name\":\"English\", \"items\":[\n"
    "      \"Carpe diem — seize the day\",\n"
    "      \"Be the change you wish to see\",\n"
    "      \"Every day is a new beginning\",\n"
    "      \"Small steps, steady progress\"\n"
    "    ]}\n"
    "  ]\n"
    "}\n";

char *quotes_default_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, "quotes.json", NULL);
    g_free(dir);
    return p;
}

static void parse_freq(Quotes *q) {
    q->freq = QUOTES_HOURLY;
    if (!q->root) return;
    const char *s = json_get_str(q->root, "freq");
    if (strcmp(s, "daily") == 0) q->freq = QUOTES_DAILY;
}

void quotes_reload(Quotes *q) {
    if (!q) return;
    if (q->root) { json_free(q->root); q->root = NULL; }
    char *txt = NULL;
    if (g_file_get_contents(q->path, &txt, NULL, NULL) && txt) {
        q->root = json_parse(txt, NULL, 0);
        g_free(txt);
    }
    parse_freq(q);
}

Quotes *quotes_new(const char *path) {
    Quotes *q = g_new0(Quotes, 1);
    q->path = g_strdup(path ? path : quotes_default_path());

    /* 首次运行写默认配置 */
    if (!g_file_test(q->path, G_FILE_TEST_EXISTS)) {
        char *dir = g_path_get_dirname(q->path);
        g_mkdir_with_parents(dir, 0700);
        g_free(dir);
        g_file_set_contents(q->path, DEFAULT_JSON, -1, NULL);
    }
    quotes_reload(q);
    return q;
}

void quotes_free(Quotes *q) {
    if (!q) return;
    if (q->root) json_free(q->root);
    g_free(q->path);
    g_free(q);
}

QuotesFreq quotes_get_freq(Quotes *q) { return q ? q->freq : QUOTES_HOURLY; }

void quotes_set_freq(Quotes *q, QuotesFreq freq) {
    if (!q) return;
    q->freq = freq;
    /* 直接文本替换 freq 字段：JSON 库只读，没有写接口，而这里只需改一个值 */
    char *txt = NULL;
    if (g_file_get_contents(q->path, &txt, NULL, NULL) && txt) {
        const char *from = "\"freq\": \"hourly\"";
        const char *to = "\"freq\": \"daily\"";
        const char *needle = q->freq == QUOTES_DAILY ? from : to;
        const char *repl = q->freq == QUOTES_DAILY ? to : from;
        char *pos = strstr(txt, needle);
        if (pos) {
            char *newtxt = g_strdup_printf("%.*s%s%s",
                (int)(pos - txt), txt, repl, pos + strlen(needle));
            g_file_set_contents(q->path, newtxt, -1, NULL);
            g_free(newtxt);
        }
        g_free(txt);
    }
    quotes_reload(q);
}

char *quotes_active_names(Quotes *q) {
    if (!q || !q->root) return strdup("");
    const Json *a = json_get(q->root, "active");
    GString *s = g_string_new(NULL);
    for (int i = 0; i < json_len(a); i++) {
        if (i) g_string_append(s, ", ");
        g_string_append(s, json_get_str(json_at(a, i), ""));
    }
    return g_string_free(s, FALSE);
}

/* 把全部启用组的条目摊平，返回【条目指针数组 + 组名数组】。
 * 注意指针指向 q->root 内部，调用方只在 q 存活期间使用。 */
static int collect_items(Quotes *q, const char ***items, const char ***names) {
    static const char *buf[512];
    static const char *nbuf[512];
    int n = 0;
    if (!q || !q->root) return 0;
    const Json *groups = json_get(q->root, "groups");
    const Json *active = json_get(q->root, "active");
    int use_all = (json_len(active) == 0);

    for (int gi = 0; gi < json_len(groups) && n < 512; gi++) {
        const Json *g = json_at(groups, gi);
        const char *gname = json_get_str(g, "name");
        int enabled = use_all;
        for (int ai = 0; ai < json_len(active); ai++) {
            if (strcmp(json_get_str(json_at(active, ai), ""), gname) == 0) {
                enabled = 1; break;
            }
        }
        if (!enabled) continue;
        const Json *its = json_get(g, "items");
        for (int ii = 0; ii < json_len(its) && n < 512; ii++) {
            const char *v = json_get_str(json_at(its, ii), "");
            if (!v[0]) continue;
            buf[n] = v;
            nbuf[n] = gname;
            n++;
        }
    }
    *items = buf;
    *names = nbuf;
    return n;
}

char *quotes_pick(Quotes *q) {
    const char **items = NULL, **names = NULL;
    int n = collect_items(q, &items, &names);
    (void)names;
    if (n == 0) return strdup("");

    /* 时段种子：daily 用当天 0 点，hourly 用当前整点 */
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    long seed;
    if (q->freq == QUOTES_DAILY) {
        seed = (long)(tm.tm_year + 1900) * 10000L +
               (long)(tm.tm_mon + 1) * 100L + tm.tm_mday;
    } else {
        seed = (long)(tm.tm_year + 1900) * 1000000L +
               (long)(tm.tm_mon + 1) * 10000L +
               (long)tm.tm_mday * 100L + tm.tm_hour;
    }
    srand((unsigned int)seed);
    int idx = rand() % n;
    return strdup(items[idx]);
}
