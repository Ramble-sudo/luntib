/* quotes.c —— 浮窗提示语系统实现
 * 配置：~/.config/luntib/quotes.json
 *   { "freq": "hourly", "active": ["格言","诗词"],
 *     "groups": [ { "name":"格言", "items":["...","..."] }, ... ] }
 *
 * 设计：把 JSON 解析成一份可编辑的内存模型（组 → 条目 + 是否启用），
 * 界面改模型、quotes_save() 再把模型序列化回文件。json.h 是只读解析器，
 * 所以这里的序列化是手写的 —— 字符串一律过 json_escape()，不会写出
 * 破坏格式的裸引号。
 *
 * 同一时段内用时间做种子，保证稳定；「换一条」用 rotate 偏移把结果
 * 拨到同一时段的另一条上，不改变种子本身。
 */
#include "quotes.h"
#include "json.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    char *name;
    gboolean enabled;
    GPtrArray *items;   /* char* */
} QGroup;

struct Quotes {
    char *path;
    QuotesFreq freq;
    GPtrArray *groups;  /* QGroup* */
    int rotate;         /* 「换一条」的偏移量 */
    gint64 mtime;       /* 上次载入时文件的 mtime（usec），用于检测外部修改 */
};

/* 内置默认语料：五组，覆盖中文、英文、藏文 */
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

/* ---------- 模型操作 ---------- */

static void qgroup_free(gpointer p) {
    QGroup *g = p;
    if (!g) return;
    g_free(g->name);
    if (g->items) g_ptr_array_free(g->items, TRUE);
    g_free(g);
}

static QGroup *qgroup_new(const char *name, gboolean enabled) {
    QGroup *g = g_new0(QGroup, 1);
    g->name = g_strdup(name);
    g->enabled = enabled;
    g->items = g_ptr_array_new_with_free_func(g_free);
    return g;
}

static void model_clear(Quotes *q) {
    if (q->groups) g_ptr_array_free(q->groups, TRUE);
    q->groups = g_ptr_array_new_with_free_func(qgroup_free);
    q->rotate = 0;
}

/* 按名字找组，找不到返回 -1 */
static int group_index(Quotes *q, const char *name) {
    if (!q || !q->groups || !name) return -1;
    for (guint i = 0; i < q->groups->len; i++) {
        QGroup *g = g_ptr_array_index(q->groups, i);
        if (strcmp(g->name, name) == 0) return (int)i;
    }
    return -1;
}

int quotes_group_count(Quotes *q) {
    return (q && q->groups) ? (int)q->groups->len : 0;
}

const char *quotes_group_name(Quotes *q, int gi) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return "";
    return ((QGroup *)g_ptr_array_index(q->groups, gi))->name;
}

gboolean quotes_group_enabled(Quotes *q, int gi) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return FALSE;
    return ((QGroup *)g_ptr_array_index(q->groups, gi))->enabled;
}

void quotes_group_set_enabled(Quotes *q, int gi, gboolean en) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return;
    ((QGroup *)g_ptr_array_index(q->groups, gi))->enabled = !!en;
    q->rotate = 0;
}

int quotes_group_add(Quotes *q, const char *name) {
    if (!q || !q->groups || !name) return -1;
    const char *p = name;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (!*p) return -1;
    if (group_index(q, name) >= 0) return -1;
    g_ptr_array_add(q->groups, qgroup_new(name, TRUE));
    q->rotate = 0;
    return (int)q->groups->len - 1;
}

gboolean quotes_group_rename(Quotes *q, int gi, const char *name) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len || !name) return FALSE;
    const char *p = name;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (!*p) return FALSE;
    int other = group_index(q, name);
    if (other >= 0 && other != gi) return FALSE;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    g_free(g->name);
    g->name = g_strdup(name);
    return TRUE;
}

gboolean quotes_group_remove(Quotes *q, int gi) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return FALSE;
    if (q->groups->len <= 1) return FALSE;   /* 至少保留一组 */
    g_ptr_array_remove_index(q->groups, (guint)gi);
    q->rotate = 0;
    return TRUE;
}

int quotes_item_count(Quotes *q, int gi) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return 0;
    return (int)((QGroup *)g_ptr_array_index(q->groups, gi))->items->len;
}

const char *quotes_item_get(Quotes *q, int gi, int ii) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return "";
    QGroup *g = g_ptr_array_index(q->groups, gi);
    if (ii < 0 || (guint)ii >= g->items->len) return "";
    return (const char *)g_ptr_array_index(g->items, ii);
}

int quotes_item_add(Quotes *q, int gi, const char *text) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len || !text) return -1;
    const char *p = text;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (!*p) return -1;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    g_ptr_array_add(g->items, g_strdup(text));
    q->rotate = 0;
    return (int)g->items->len - 1;
}

gboolean quotes_item_set(Quotes *q, int gi, int ii, const char *text) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len || !text) return FALSE;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    if (ii < 0 || (guint)ii >= g->items->len) return FALSE;
    const char *p = text;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (!*p) return FALSE;
    g_free(g_ptr_array_index(g->items, ii));
    g_ptr_array_index(g->items, ii) = g_strdup(text);
    q->rotate = 0;
    return TRUE;
}

gboolean quotes_item_remove(Quotes *q, int gi, int ii) {
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return FALSE;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    if (ii < 0 || (guint)ii >= g->items->len) return FALSE;
    g_ptr_array_remove_index(g->items, (guint)ii);
    q->rotate = 0;
    return TRUE;
}

/* ---------- 解析 / 载入 ---------- */

/* 把 JSON 文本解析进模型 */
static void model_from_json(Quotes *q, const char *txt) {
    model_clear(q);
    q->freq = QUOTES_HOURLY;
    if (!txt) return;

    Json *root = json_parse(txt, NULL, 0);
    if (!root) return;

    const char *fs = json_get_str(root, "freq");
    if (strcmp(fs, "daily") == 0) q->freq = QUOTES_DAILY;

    const Json *active = json_get(root, "active");
    int nactive = json_len(active);
    gboolean use_all = (nactive == 0);

    const Json *groups = json_get(root, "groups");
    for (int gi = 0; gi < json_len(groups); gi++) {
        const Json *jg = json_at(groups, gi);
        if (!jg) continue;
        const char *name = json_get_str(jg, "name");
        if (!name[0]) continue;
        gboolean enabled = use_all;
        for (int ai = 0; ai < nactive; ai++) {
            if (strcmp(json_get_str(json_at(active, ai), ""), name) == 0) {
                enabled = TRUE;
                break;
            }
        }
        QGroup *g = qgroup_new(name, enabled);
        const Json *its = json_get(jg, "items");
        for (int ii = 0; ii < json_len(its); ii++) {
            const char *v = json_get_str(json_at(its, ii), "");
            if (v[0]) g_ptr_array_add(g->items, g_strdup(v));
        }
        g_ptr_array_add(q->groups, g);
    }
    json_free(root);
}

/* 文件修改时间（微秒）。用 Gio 的属性查询，避免直接碰 struct stat
 * 在不同 libc / 平台上的字段名差异（st_mtim.tv_nsec 与 st_mtime_nsec
 * 新老 glibc 不一样）。 */
static gint64 file_mtime(const char *path) {
    GFile *f = g_file_new_for_path(path);
    GFileInfo *info = g_file_query_info(f, G_FILE_ATTRIBUTE_TIME_MODIFIED ","
                                           G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC,
                                        G_FILE_QUERY_INFO_NONE, NULL, NULL);
    gint64 m = 0;
    if (info) {
        guint64 sec = g_file_info_get_attribute_uint64(
            info, G_FILE_ATTRIBUTE_TIME_MODIFIED);
        guint32 usec = g_file_info_get_attribute_uint32(
            info, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC);
        m = (gint64)sec * G_USEC_PER_SEC + (gint64)usec;
        g_object_unref(info);
    }
    g_object_unref(f);
    return m;
}

void quotes_reload(Quotes *q) {
    if (!q) return;
    char *txt = NULL;
    if (g_file_get_contents(q->path, &txt, NULL, NULL) && txt) {
        model_from_json(q, txt);
        g_free(txt);
    } else {
        model_clear(q);
    }
    q->mtime = file_mtime(q->path);
}

gboolean quotes_reload_if_changed(Quotes *q) {
    if (!q) return FALSE;
    gint64 m = file_mtime(q->path);
    if (m == q->mtime) return FALSE;
    quotes_reload(q);
    return TRUE;
}

Quotes *quotes_new(const char *path) {
    Quotes *q = g_new0(Quotes, 1);
    q->path = g_strdup(path ? path : quotes_default_path());
    q->groups = g_ptr_array_new_with_free_func(qgroup_free);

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
    if (q->groups) g_ptr_array_free(q->groups, TRUE);
    g_free(q->path);
    g_free(q);
}

/* ---------- 序列化 / 保存 ---------- */

gboolean quotes_save(Quotes *q) {
    if (!q) return FALSE;
    GString *s = g_string_new(NULL);
    g_string_append(s, "{\n");
    g_string_append_printf(s, "  \"freq\": \"%s\",\n",
                           q->freq == QUOTES_DAILY ? "daily" : "hourly");

    /* active：只写启用的组；若全启用则写全部名字 */
    g_string_append(s, "  \"active\": [");
    gboolean first = TRUE;
    for (guint i = 0; i < q->groups->len; i++) {
        QGroup *g = g_ptr_array_index(q->groups, i);
        if (!g->enabled) continue;
        if (!first) g_string_append(s, ", ");
        char *esc = json_escape(g->name);
        g_string_append_printf(s, "\"%s\"", esc);
        g_free(esc);
        first = FALSE;
    }
    g_string_append(s, "],\n");

    g_string_append(s, "  \"groups\": [\n");
    for (guint i = 0; i < q->groups->len; i++) {
        QGroup *g = g_ptr_array_index(q->groups, i);
        char *esc = json_escape(g->name);
        g_string_append_printf(s, "    {\"name\": \"%s\", \"items\": [\n", esc);
        g_free(esc);
        for (guint j = 0; j < g->items->len; j++) {
            const char *it = g_ptr_array_index(g->items, j);
            char *e = json_escape(it);
            g_string_append_printf(s, "      \"%s\"%s\n", e,
                                   (j + 1 < g->items->len) ? "," : "");
            g_free(e);
        }
        g_string_append_printf(s, "    ]}%s\n", (i + 1 < q->groups->len) ? "," : "");
    }
    g_string_append(s, "  ]\n}\n");

    char *dir = g_path_get_dirname(q->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);

    gboolean ok = g_file_set_contents(q->path, s->str, (gssize)s->len, NULL);
    g_string_free(s, TRUE);
    if (ok) q->mtime = file_mtime(q->path);
    return ok;
}

/* ---------- 取值 ---------- */

QuotesFreq quotes_get_freq(Quotes *q) { return q ? q->freq : QUOTES_HOURLY; }

void quotes_set_freq(Quotes *q, QuotesFreq freq) {
    if (!q) return;
    q->freq = freq;
    q->rotate = 0;
}

void quotes_rotate(Quotes *q) {
    if (!q) return;
    q->rotate++;
}

char *quotes_active_names(Quotes *q) {
    if (!q) return g_strdup("");
    GString *s = g_string_new(NULL);
    gboolean first = TRUE;
    for (guint i = 0; i < q->groups->len; i++) {
        QGroup *g = g_ptr_array_index(q->groups, i);
        if (!g->enabled) continue;
        if (!first) g_string_append(s, ", ");
        g_string_append(s, g->name);
        first = FALSE;
    }
    return g_string_free(s, FALSE);
}

/* 把启用组的条目摊平成数组，返回条目数 */
static int collect_items(Quotes *q, GPtrArray *out) {
    if (!q || !q->groups) return 0;
    for (guint gi = 0; gi < q->groups->len; gi++) {
        QGroup *g = g_ptr_array_index(q->groups, gi);
        if (!g->enabled) continue;
        for (guint ii = 0; ii < g->items->len; ii++)
            g_ptr_array_add(out, g_ptr_array_index(g->items, ii));
    }
    return (int)out->len;
}

char *quotes_pick(Quotes *q) {
    if (!q) return g_strdup("");
    GPtrArray *all = g_ptr_array_new();
    int n = collect_items(q, all);
    if (n == 0) {
        g_ptr_array_free(all, TRUE);
        return g_strdup("");
    }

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
    int base = rand() % n;
    int idx = ((base + q->rotate) % n + n) % n;
    char *out = g_strdup(g_ptr_array_index(all, idx));
    g_ptr_array_free(all, TRUE);
    return out;
}
