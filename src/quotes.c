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
#include "filemtime.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* 单条提示语：懒解码。
 *   raw/rawlen  指向 Quotes.raw_text 里的原始 JSON 字符串片段（不含引号）
 *   text        解码后的字符串；NULL 表示尚未解码，首次需要时再解
 * 调用方拿到的一律是 text 指针（惰性缓存后长期有效，直到该条被改/删或重载）。 */
/* 单条提示语支持出处（作品/标题/典籍）与作者，同样懒解码 */
typedef struct {
    const char *raw;
    size_t rawlen;
    const char *sraw;
    size_t srawlen;
    const char *araw;
    size_t arawlen;
    char *text;
    char *source;
    char *author;
} QItem;

typedef struct {
    char *name;
    gboolean enabled;
    QuotesCategory category;
    GPtrArray *items;   /* QItem* */
} QGroup;

struct Quotes {
    char *path;
    QuotesFreq freq;     /* 旧字段，与 (unit,value) 保持同步 */
    QuotesUnit unit;     /* 更新单位：秒/分/时/天 */
    int value;           /* 更新数值，>= 1 */
    QuotesStyle style;   /* 显示样式：字体/字号/斜体 */
    QuotesMode mode;     /* 随机 / 顺序 */
    int cursor;          /* 顺序模式当前游标（持久化，重启续播） */
    gint64 order_slot;   /* 顺序模式上次换条的时间槽 */
    GPtrArray *groups;   /* QGroup* */
    int rotate;          /* 「换一条」的偏移量 */
    gint64 mtime;        /* 上次载入时文件的 mtime（usec），用于检测外部修改 */
    char *raw_text;      /* 最近一次载入的文件原始文本（QItem.raw 指向其中） */
    gboolean loaded;     /* 是否已按需完成首次载入 */
};

static const struct { const char *id; const char *name; } g_cats[QUOTES_CAT_COUNT] = {
    { "quote",   "名言类" },
    { "proverb", "格言/谚语类" },
    { "poem",    "诗词类" },
    { "gatha",   "佛语偈颂类" },
    { "other",   "其他" }
};

const char *quotes_category_id(QuotesCategory c) {
    return (c >= 0 && c < QUOTES_CAT_COUNT) ? g_cats[c].id : "other";
}
const char *quotes_category_name(QuotesCategory c) {
    return (c >= 0 && c < QUOTES_CAT_COUNT) ? g_cats[c].name : "其他";
}
QuotesCategory quotes_category_from_id(const char *id) {
    if (!id) return QUOTES_CAT_OTHER;
    for (int i = 0; i < QUOTES_CAT_COUNT; i++)
        if (strcmp(id, g_cats[i].id) == 0) return (QuotesCategory)i;
    return QUOTES_CAT_OTHER;
}
QuotesCategory quotes_category_guess(const char *name) {
    if (!name) return QUOTES_CAT_OTHER;
    if (strstr(name, "名言")) return QUOTES_CAT_QUOTE;
    if (strstr(name, "格言") || strstr(name, "谚语")) return QUOTES_CAT_PROVERB;
    if (strstr(name, "诗词") || strstr(name, "诗")) return QUOTES_CAT_POEM;
    if (strstr(name, "偈颂") || strstr(name, "佛")) return QUOTES_CAT_GATHA;
    return QUOTES_CAT_OTHER;
}

/* 内置默认语料：按四类组织（名言 / 格言谚语 / 诗词 / 佛语偈颂），
 * 每条可带 source（作品/标题/典籍）与 author（作者）。 */
static const char *DEFAULT_JSON =
    "{\n"
    "  \"freq\": \"hourly\",\n"
    "  \"unit\": \"hour\",\n"
    "  \"value\": 1,\n"
    "  \"mode\": \"random\",\n"
    "  \"cursor\": 0,\n"
    "  \"display\": {\"font\": \"\", \"size\": 0, \"italic\": false, \"meta_font\": \"\"},\n"
    "  \"active\": [\"名言\", \"格言/谚语\", \"诗词\", \"佛语偈颂\"],\n"
    "  \"groups\": [\n"
    "    {\"name\":\"名言\", \"category\":\"quote\", \"items\":[\n"
    "      {\"text\":\"生活不是等待暴风雨过去，而是学会在雨中跳舞\", \"source\":\"\", \"author\":\"维维安·格林\"},\n"
    "      {\"text\":\"人不能两次踏进同一条河流\", \"source\":\"\", \"author\":\"赫拉克利特\"},\n"
    "      {\"text\":\"我们终将遇见自己，在任何一段旅途的尽头\", \"source\":\"\", \"author\":\"保罗·柯艾略\"}\n"
    "    ]},\n"
    "    {\"name\":\"格言/谚语\", \"category\":\"proverb\", \"items\":[\n"
    "      \"勿以善小而不为，勿以恶小而为之\",\n"
    "      \"己所不欲，勿施于人\",\n"
    "      \"千里之行，始于足下\",\n"
    "      \"静以修身，俭以养德\",\n"
    "      \"海纳百川，有容乃大\"\n"
    "    ]},\n"
    "    {\"name\":\"诗词\", \"category\":\"poem\", \"items\":[\n"
    "      {\"text\":\"春有百花秋有月，夏有凉风冬有雪\", \"source\":\"颂平常心是道\", \"author\":\"无门慧开\"},\n"
    "      {\"text\":\"但愿人长久，千里共婵娟\", \"source\":\"水调歌头·明月几时有\", \"author\":\"苏轼\"},\n"
    "      {\"text\":\"行到水穷处，坐看云起时\", \"source\":\"终南别业\", \"author\":\"王维\"},\n"
    "      {\"text\":\"采菊东篱下，悠然见南山\", \"source\":\"饮酒·其五\", \"author\":\"陶渊明\"}\n"
    "    ]},\n"
    "    {\"name\":\"佛语偈颂\", \"category\":\"gatha\", \"items\":[\n"
    "      {\"text\":\"诸行无常，是生灭法\", \"source\":\"大般涅槃经\", \"author\":\"\"},\n"
    "      {\"text\":\"身是菩提树，心如明镜台\", \"source\":\"六祖坛经\", \"author\":\"神秀\"},\n"
    "      {\"text\":\"菩提本无树，明镜亦非台\", \"source\":\"六祖坛经\", \"author\":\"惠能\"},\n"
    "      {\"text\":\"慈悲为怀，智慧为灯\", \"source\":\"\", \"author\":\"\"}\n"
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

const char *quotes_path(Quotes *q) {
    return q ? q->path : "";
}

/* ---------- 模型操作 ---------- */

static void qitem_free(gpointer p) {
    QItem *it = p;
    if (!it) return;
    g_free(it->text);
    g_free(it->source);
    g_free(it->author);
    g_free(it);
}

static QItem *qitem_new_text(const char *text, const char *source, const char *author) {
    QItem *it = g_new0(QItem, 1);
    it->text = g_strdup(text ? text : "");
    it->source = g_strdup(source ? source : "");
    it->author = g_strdup(author ? author : "");
    return it;
}

/* 取条目文本，首次访问时才把 raw 片段解码并缓存 */
static const char *qitem_decode(const char *raw, size_t rawlen, char **cache) {
    if (!*cache) {
        if (raw) *cache = json_unescape(raw, rawlen);
        else *cache = g_strdup("");
    }
    return *cache;
}
static const char *qitem_text(QItem *it) {
    return it ? qitem_decode(it->raw, it->rawlen, &it->text) : "";
}
static const char *qitem_source(QItem *it) {
    return it ? qitem_decode(it->sraw, it->srawlen, &it->source) : "";
}
static const char *qitem_author(QItem *it) {
    return it ? qitem_decode(it->araw, it->arawlen, &it->author) : "";
}

static void qgroup_free(gpointer p) {
    QGroup *g = p;
    if (!g) return;
    g_free(g->name);
    if (g->items) g_ptr_array_free(g->items, TRUE);
    g_free(g);
}

static QGroup *qgroup_new(const char *name, gboolean enabled, QuotesCategory cat) {
    QGroup *g = g_new0(QGroup, 1);
    g->name = g_strdup(name);
    g->enabled = enabled;
    g->category = cat;
    g->items = g_ptr_array_new_with_free_func(qitem_free);
    return g;
}

static void model_clear(Quotes *q) {
    if (q->groups) g_ptr_array_free(q->groups, TRUE);
    q->groups = g_ptr_array_new_with_free_func(qgroup_free);
    q->rotate = 0;
    g_free(q->raw_text);
    q->raw_text = NULL;
}

/* 按需载入：quotes_new 只建对象，第一次真正访问数据时才读文件 */
static void ensure_loaded(Quotes *q) {
    if (q && !q->loaded) quotes_reload(q);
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
    ensure_loaded(q);
    return (q && q->groups) ? (int)q->groups->len : 0;
}

const char *quotes_group_name(Quotes *q, int gi) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return "";
    return ((QGroup *)g_ptr_array_index(q->groups, gi))->name;
}

gboolean quotes_group_enabled(Quotes *q, int gi) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return FALSE;
    return ((QGroup *)g_ptr_array_index(q->groups, gi))->enabled;
}

void quotes_group_set_enabled(Quotes *q, int gi, gboolean en) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return;
    ((QGroup *)g_ptr_array_index(q->groups, gi))->enabled = !!en;
    q->rotate = 0;
}

int quotes_group_add(Quotes *q, const char *name) {
    ensure_loaded(q);
    if (!q || !q->groups || !name) return -1;
    const char *p = name;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (!*p) return -1;
    if (group_index(q, name) >= 0) return -1;
    g_ptr_array_add(q->groups, qgroup_new(name, TRUE, quotes_category_guess(name)));
    q->rotate = 0;
    return (int)q->groups->len - 1;
}

QuotesCategory quotes_group_category(Quotes *q, int gi) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return QUOTES_CAT_OTHER;
    return ((QGroup *)g_ptr_array_index(q->groups, gi))->category;
}

void quotes_group_set_category(Quotes *q, int gi, QuotesCategory c) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return;
    if (c < 0 || c >= QUOTES_CAT_COUNT) c = QUOTES_CAT_OTHER;
    ((QGroup *)g_ptr_array_index(q->groups, gi))->category = c;
}

gboolean quotes_group_rename(Quotes *q, int gi, const char *name) {
    ensure_loaded(q);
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
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return FALSE;
    if (q->groups->len <= 1) return FALSE;   /* 至少保留一组 */
    g_ptr_array_remove_index(q->groups, (guint)gi);
    q->rotate = 0;
    return TRUE;
}

int quotes_item_count(Quotes *q, int gi) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return 0;
    return (int)((QGroup *)g_ptr_array_index(q->groups, gi))->items->len;
}

const char *quotes_item_get(Quotes *q, int gi, int ii) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return "";
    QGroup *g = g_ptr_array_index(q->groups, gi);
    if (ii < 0 || (guint)ii >= g->items->len) return "";
    return qitem_text((QItem *)g_ptr_array_index(g->items, ii));
}

int quotes_item_add_full(Quotes *q, int gi, const char *text,
                         const char *source, const char *author) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len || !text) return -1;
    const char *p = text;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (!*p) return -1;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    g_ptr_array_add(g->items, qitem_new_text(text, source, author));
    q->rotate = 0;
    return (int)g->items->len - 1;
}

int quotes_item_add(Quotes *q, int gi, const char *text) {
    return quotes_item_add_full(q, gi, text, "", "");
}

gboolean quotes_item_set_full(Quotes *q, int gi, int ii, const char *text,
                              const char *source, const char *author) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len || !text) return FALSE;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    if (ii < 0 || (guint)ii >= g->items->len) return FALSE;
    const char *p = text;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (!*p) return FALSE;
    qitem_free(g_ptr_array_index(g->items, ii));
    g_ptr_array_index(g->items, ii) = qitem_new_text(text, source, author);
    q->rotate = 0;
    return TRUE;
}

gboolean quotes_item_set(Quotes *q, int gi, int ii, const char *text) {
    return quotes_item_set_full(q, gi, ii, text, "", "");
}

const char *quotes_item_source(Quotes *q, int gi, int ii) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return "";
    QGroup *g = g_ptr_array_index(q->groups, gi);
    if (ii < 0 || (guint)ii >= g->items->len) return "";
    return qitem_source((QItem *)g_ptr_array_index(g->items, ii));
}

const char *quotes_item_author(Quotes *q, int gi, int ii) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return "";
    QGroup *g = g_ptr_array_index(q->groups, gi);
    if (ii < 0 || (guint)ii >= g->items->len) return "";
    return qitem_author((QItem *)g_ptr_array_index(g->items, ii));
}

gboolean quotes_item_remove(Quotes *q, int gi, int ii) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len) return FALSE;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    if (ii < 0 || (guint)ii >= g->items->len) return FALSE;
    g_ptr_array_remove_index(g->items, (guint)ii);
    q->rotate = 0;
    return TRUE;
}

/* 去掉成对书名号/引号，仅保留作品/典籍名本身 */
static char *import_clean_source(const char *in) {
    char *s = g_strstrip(g_strdup(in ? in : ""));
    size_t n = strlen(s);
    const char *open = NULL, *close = NULL;
    if (g_str_has_prefix(s, "《"))      { open = "《"; close = "》"; }
    else if (g_str_has_prefix(s, "「")) { open = "「"; close = "」"; }
    else if (n >= 2 && s[0] == '"' && s[n - 1] == '"') { open = "\""; close = "\""; }
    if (open) {
        size_t ol = strlen(open), cl = strlen(close);
        if (n >= ol + cl && strcmp(s + n - cl, close) == 0) {
            memmove(s, s + ol, n - ol - cl);
            s[n - ol - cl] = 0;
            g_strstrip(s);
        }
    }
    return s;
}

/* 跳过空白后取冒号（半角/全角）之后的内容，非冒号返回 NULL */
static const char *import_after_colon(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    if (*p == ':') return p + 1;
    if (g_str_has_prefix(p, "：")) return p + strlen("：");
    return NULL;
}

/* 从导入段落里识别并剥离出处/作者，返回纯正文（malloc）。
 * 支持逐行键值对（任意位置）：
 *   作品：… / 标题：… / 典籍：… / 出处：… / 来源：…  → source
 *   作者：…                                         → author
 * 以及末行落款：
 *   —— 作者《作品》 / —— 作者 / ——《作品》          → author / source
 * 正文其余行原样保留（可多行，适合整首诗词、佛语偈颂）。 */
static char *import_split_meta(const char *raw, char **source, char **author) {
    *source = NULL;
    *author = NULL;
    GPtrArray *lines = g_ptr_array_new_with_free_func(g_free);
    char **spl = g_strsplit(raw ? raw : "", "\n", -1);
    for (int i = 0; spl && spl[i]; i++)
        g_ptr_array_add(lines, g_strstrip(g_strdup(spl[i])));
    g_strfreev(spl);

    GString *body = g_string_new(NULL);
    for (guint i = 0; i < lines->len; i++) {
        char *ln = g_ptr_array_index(lines, i);
        if (!ln[0]) continue;

        /* 键值行：作品/标题/典籍/出处/来源 → source；作者 → author */
        const char *val = NULL;
        static const char *src_keys[] = {"作品", "标题", "典籍", "出处", "来源", NULL};
        for (int k = 0; src_keys[k]; k++) {
            size_t kl = strlen(src_keys[k]);
            if (!g_str_has_prefix(ln, src_keys[k])) continue;
            const char *v = import_after_colon(ln + kl);
            if (v && *v) val = v;
            break;
        }
        if (val) {
            g_free(*source);
            *source = import_clean_source(val);
            continue;
        }
        if (g_str_has_prefix(ln, "作者")) {
            const char *v = import_after_colon(ln + strlen("作者"));
            if (v && *v) {
                g_free(*author);
                *author = import_clean_source(v);
                continue;
            }
        }

        /* 独立一行的《作品/典籍》→ source（诗词导入常见写法） */
        if (g_str_has_prefix(ln, "《") && g_str_has_suffix(ln, "》") &&
            strlen(ln) > strlen("《》")) {
            g_free(*source);
            *source = import_clean_source(ln);
            continue;
        }

        /* 末行落款：—— 作者《作品》 / —— 作者 / ——《作品》 */
        if (i + 1 == lines->len &&
            (g_str_has_prefix(ln, "——") || g_str_has_prefix(ln, "—"))) {
            const char *p = ln + (g_str_has_prefix(ln, "——") ? strlen("——") : strlen("—"));
            while (*p == ' ' || *p == '\t') p++;
            if (*p) {
                const char *bo = strstr(p, "《");
                const char *cl = bo ? strstr(bo, "》") : NULL;
                if (bo && cl) {
                    char *au = g_strndup(p, (gsize)(bo - p));
                    char *so = g_strndup(bo + strlen("《"),
                                         (gsize)(cl - bo - strlen("《")));
                    g_free(*author); *author = import_clean_source(au);
                    g_free(*source); *source = import_clean_source(so);
                    g_free(au); g_free(so);
                } else {
                    g_free(*author); *author = import_clean_source(p);
                }
                continue;
            }
        }

        if (body->len > 0) g_string_append_c(body, '\n');
        g_string_append(body, ln);
    }
    g_ptr_array_free(lines, TRUE);
    return g_strstrip(g_string_free(body, FALSE));
}

/* 导入时把当前累积的一段落成条目：去掉首尾空白，空段跳过 */
static void import_flush(QGroup *g, GString *cur, int *added) {
    if (cur->len == 0) return;
    char *s = g_strstrip(g_strdup(cur->str));
    if (s && *s) {
        char *src = NULL, *au = NULL;
        char *body = import_split_meta(s, &src, &au);
        if (body && *body) {
            g_ptr_array_add(g->items,
                qitem_new_text(body, src ? src : "", au ? au : ""));
            (*added)++;
        }
        g_free(body);
        g_free(src);
        g_free(au);
    }
    g_free(s);
    g_string_truncate(cur, 0);
}

int quotes_import_text(Quotes *q, int gi, const char *text) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len || !text) return -1;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    GString *cur = g_string_new(NULL);
    int added = 0;
    const char *p = text;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        size_t rawlen = len;
        if (rawlen && p[rawlen - 1] == '\r') rawlen--;

        /* 去掉行首尾空白后整行恰好是 "---" 才算分隔行 */
        size_t a = 0, b = rawlen;
        while (a < b && (p[a] == ' ' || p[a] == '\t')) a++;
        while (b > a && (p[b - 1] == ' ' || p[b - 1] == '\t')) b--;
        gboolean is_sep = (b - a == 3 && p[a] == '-' && p[a + 1] == '-' && p[a + 2] == '-');

        if (is_sep) {
            import_flush(g, cur, &added);
        } else {
            /* 条目内部保留真实换行；开头的空行不补前导换行 */
            if (cur->len > 0) g_string_append_c(cur, '\n');
            g_string_append_len(cur, p, (gssize)rawlen);
            /* 空行：保留成条目内部换行，但若当前仍为空也不追加 */
        }
        if (!eol) break;
        p = eol + 1;
    }
    import_flush(g, cur, &added);
    g_string_free(cur, TRUE);
    if (added > 0) q->rotate = 0;
    return added;
}

/* ---------- 解析 / 载入 ---------- */

/* 单位 → "sec"/"min"/"hour"/"day" */
static const char *unit_id(QuotesUnit u) {
    switch (u) {
    case QUOTES_UNIT_SEC:  return "sec";
    case QUOTES_UNIT_MIN:  return "min";
    case QUOTES_UNIT_DAY:  return "day";
    case QUOTES_UNIT_HOUR:
    default:               return "hour";
    }
}

static QuotesUnit unit_from_id(const char *s) {
    if (!s) return QUOTES_UNIT_HOUR;
    if (strcmp(s, "sec") == 0 || strcmp(s, "second") == 0) return QUOTES_UNIT_SEC;
    if (strcmp(s, "min") == 0 || strcmp(s, "minute") == 0) return QUOTES_UNIT_MIN;
    if (strcmp(s, "day") == 0) return QUOTES_UNIT_DAY;
    return QUOTES_UNIT_HOUR;
}

/* 单位换算成秒 */
static long unit_seconds(QuotesUnit u) {
    switch (u) {
    case QUOTES_UNIT_SEC: return 1;
    case QUOTES_UNIT_MIN: return 60;
    case QUOTES_UNIT_DAY: return 86400;
    case QUOTES_UNIT_HOUR:
    default:              return 3600;
    }
}

/* 更新周期（秒），至少 1 秒 */
static long period_seconds(Quotes *q) {
    long v = q->value < 1 ? 1 : q->value;
    long u = unit_seconds(q->unit);
    if (v > (long)1e9 / u) return (long)1e9;   /* 防止极端值溢出 */
    return v * u;
}

/* 把 unit/value 同步回旧字段 freq（daily 仅当单位为天且数值为 1） */
static void sync_legacy_freq(Quotes *q) {
    q->freq = (q->unit == QUOTES_UNIT_DAY && q->value == 1)
                  ? QUOTES_DAILY : QUOTES_HOURLY;
}

/* 把 JSON 文本解析进模型。
 * 思路：只有频率/样式/组名/启用状态这些小字段立即解析；
 * 条目文本只记下它在 txt 里的原始切片（QItem.raw），真正显示/编辑时才解码。
 * 这样文件里占体积 95% 以上的语料正文在载入时完全不碰。 */
static void model_from_json(Quotes *q, const char *txt) {
    model_clear(q);
    q->freq = QUOTES_HOURLY;
    q->unit = QUOTES_UNIT_HOUR;
    q->value = 1;
    q->mode = QUOTES_MODE_RANDOM;
    q->cursor = 0;
    q->order_slot = 0;
    memset(&q->style, 0, sizeof(q->style));
    if (!txt) return;
    q->raw_text = g_strdup(txt);

    /* json_parse_ref：字符串不复制，QItem.raw 直接切片引用 q->raw_text 内存 */
    Json *root = json_parse_ref(q->raw_text, NULL, 0);
    if (!root) return;

    /* 频率：新格式优先读 unit/value；只有旧字段 freq 时映射成对应单位。
     * 旧文件（v1.1.1 及更早）里只有 "freq": "hourly" | "daily"。 */
    const char *fs = json_get_str(root, "freq");
    if (strcmp(fs, "daily") == 0) {
        q->unit = QUOTES_UNIT_DAY;
        q->value = 1;
    }
    const char *us = json_get_str(root, "unit");
    if (us[0]) q->unit = unit_from_id(us);
    const Json *jv = json_get(root, "value");
    if (jv && json_type(jv) == JSON_NUM) {
        int v = (int)json_num_value(jv);
        if (v >= 1) q->value = v;
    }
    sync_legacy_freq(q);

    /* 显示样式：字体 / 字号 / 斜体 */
    const char *ms = json_get_str(root, "mode");
    if (strcmp(ms, "order") == 0 || strcmp(ms, "sequential") == 0)
        q->mode = QUOTES_MODE_ORDER;
    const Json *jcur = json_get(root, "cursor");
    if (jcur && json_type(jcur) == JSON_NUM) {
        int c = (int)json_num_value(jcur);
        if (c >= 0) q->cursor = c;
    }
    const Json *jslot = json_get(root, "order_slot");
    if (jslot && json_type(jslot) == JSON_NUM)
        q->order_slot = (gint64)json_num_value(jslot);

    const Json *disp = json_get(root, "display");
    if (disp) {
        const char *fn = json_get_str(disp, "font");
        if (fn[0]) snprintf(q->style.font, sizeof(q->style.font), "%s", fn);
        int sz = json_get_int(disp, "size");
        if (sz > 0 && sz <= 96) q->style.size = sz;
        const Json *ji = json_get(disp, "italic");
        if (ji && json_type(ji) == JSON_BOOL) q->style.italic = json_bool_value(ji);
        const char *mf = json_get_str(disp, "meta_font");
        if (mf[0]) snprintf(q->style.meta_font, sizeof(q->style.meta_font), "%s", mf);
    }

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
        QuotesCategory cat = quotes_category_from_id(json_get_str(jg, "category"));
        /* 兼容旧文件：没有 category 字段时按组名推断 */
        if (!json_get(jg, "category")) cat = quotes_category_guess(name);
        QGroup *g = qgroup_new(name, enabled, cat);
        const Json *its = json_get(jg, "items");
        int nitems = json_len(its);
        if (nitems > 0) g_ptr_array_set_size(g->items, 0);
        for (int ii = 0; ii < nitems; ii++) {
            const Json *jit = json_at(its, ii);
            if (!jit) continue;
            QItem *it = g_new0(QItem, 1);
            if (json_type(jit) == JSON_OBJ) {
                const Json *jt = json_get(jit, "text");
                const Json *js = json_get(jit, "source");
                const Json *ja = json_get(jit, "author");
                json_str_raw(jt, &it->raw, &it->rawlen);
                json_str_raw(js, &it->sraw, &it->srawlen);
                json_str_raw(ja, &it->araw, &it->arawlen);
            } else {
                json_str_raw(jit, &it->raw, &it->rawlen);
            }
            if (!it->raw || it->rawlen == 0) { qitem_free(it); continue; }
            g_ptr_array_add(g->items, it);
        }
        g_ptr_array_add(q->groups, g);
    }
    json_free(root);
}

/* 文件修改时间（微秒）。实现见 filemtime.h（g_stat，避免 GFile 对象开销） */
static gint64 file_mtime(const char *path) {
    return luntib_file_mtime(path);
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
    q->loaded = TRUE;
    q->mtime = file_mtime(q->path);
}

gboolean quotes_reload_if_changed(Quotes *q) {
    if (!q) return FALSE;
    /* 还没载入过：不在这里整份读，等真正访问数据时 ensure_loaded 再读 */
    if (!q->loaded) return FALSE;
    gint64 m = file_mtime(q->path);
    if (m == q->mtime) return FALSE;
    quotes_reload(q);
    return TRUE;
}

Quotes *quotes_new(const char *path) {
    Quotes *q = g_new0(Quotes, 1);
    q->path = g_strdup(path ? path : quotes_default_path());
    q->groups = g_ptr_array_new_with_free_func(qgroup_free);
    q->mtime = 0;
    q->loaded = FALSE;

    /* 首次运行写默认配置；实际读取推迟到首次访问（按需加载） */
    if (!g_file_test(q->path, G_FILE_TEST_EXISTS)) {
        char *dir = g_path_get_dirname(q->path);
        g_mkdir_with_parents(dir, 0700);
        g_free(dir);
        g_file_set_contents(q->path, DEFAULT_JSON, -1, NULL);
    }
    return q;
}

void quotes_free(Quotes *q) {
    if (!q) return;
    if (q->groups) g_ptr_array_free(q->groups, TRUE);
    g_free(q->raw_text);
    g_free(q->path);
    g_free(q);
}

/* ---------- 序列化 / 保存 ---------- */

gboolean quotes_save(Quotes *q) {
    if (!q) return FALSE;
    ensure_loaded(q);
    GString *s = g_string_new(NULL);
    g_string_append(s, "{\n");
    /* freq 为兼容旧版（只认 hourly/daily）；真正生效的是 unit + value */
    g_string_append_printf(s, "  \"freq\": \"%s\",\n",
                           q->freq == QUOTES_DAILY ? "daily" : "hourly");
    g_string_append_printf(s, "  \"unit\": \"%s\",\n", unit_id(q->unit));
    g_string_append_printf(s, "  \"value\": %d,\n", q->value < 1 ? 1 : q->value);
    g_string_append_printf(s, "  \"mode\": \"%s\",\n",
                           q->mode == QUOTES_MODE_ORDER ? "order" : "random");
    g_string_append_printf(s, "  \"cursor\": %d,\n", q->cursor < 0 ? 0 : q->cursor);
    g_string_append_printf(s, "  \"order_slot\": %lld,\n", (long long)q->order_slot);
    g_string_append(s, "  \"display\": {");
    char *efont = json_escape(q->style.font);
    char *emeta = json_escape(q->style.meta_font);
    g_string_append_printf(s,
        "\"font\": \"%s\", \"size\": %d, \"italic\": %s, \"meta_font\": \"%s\"},\n",
        efont, q->style.size, q->style.italic ? "true" : "false",
        emeta ? emeta : "");
    g_free(efont);
    g_free(emeta);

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
        g_string_append_printf(s, "    {\"name\": \"%s\", \"category\": \"%s\", \"items\": [\n",
                               esc, quotes_category_id(g->category));
        g_free(esc);
        for (guint j = 0; j < g->items->len; j++) {
            QItem *qi = (QItem *)g_ptr_array_index(g->items, j);
            const char *it = qitem_text(qi);
            const char *src = qitem_source(qi);
            const char *aut = qitem_author(qi);
            char *e = json_escape(it);
            if (src[0] || aut[0]) {
                char *es = json_escape(src);
                char *ea = json_escape(aut);
                g_string_append_printf(s,
                    "      {\"text\": \"%s\", \"source\": \"%s\", \"author\": \"%s\"}%s\n",
                    e, es, ea, (j + 1 < g->items->len) ? "," : "");
                g_free(es); g_free(ea);
            } else {
                g_string_append_printf(s, "      \"%s\"%s\n", e,
                                       (j + 1 < g->items->len) ? "," : "");
            }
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

QuotesFreq quotes_get_freq(Quotes *q) { ensure_loaded(q); return q ? q->freq : QUOTES_HOURLY; }

void quotes_set_freq(Quotes *q, QuotesFreq freq) {
    ensure_loaded(q);
    if (!q) return;
    q->freq = freq;
    /* 旧接口只有两档：hourly → 每 1 小时，daily → 每 1 天 */
    q->unit = (freq == QUOTES_DAILY) ? QUOTES_UNIT_DAY : QUOTES_UNIT_HOUR;
    q->value = 1;
    q->rotate = 0;
}

QuotesUnit quotes_get_unit(Quotes *q) { ensure_loaded(q); return q ? q->unit : QUOTES_UNIT_HOUR; }

void quotes_set_unit(Quotes *q, QuotesUnit unit) {
    ensure_loaded(q);
    if (!q) return;
    if (unit < QUOTES_UNIT_SEC || unit > QUOTES_UNIT_DAY) unit = QUOTES_UNIT_HOUR;
    q->unit = unit;
    if (q->value < 1) q->value = 1;
    sync_legacy_freq(q);
    q->rotate = 0;
}

int quotes_get_value(Quotes *q) { ensure_loaded(q); return q ? (q->value < 1 ? 1 : q->value) : 1; }

void quotes_set_value(Quotes *q, int value) {
    ensure_loaded(q);
    if (!q) return;
    if (value < 1) value = 1;
    if (value > 1000000) value = 1000000;
    q->value = value;
    sync_legacy_freq(q);
    q->rotate = 0;
}

const QuotesStyle *quotes_get_style(Quotes *q) {
    static const QuotesStyle empty = { "", 0, 0, "" };
    ensure_loaded(q);
    return q ? &q->style : &empty;
}

void quotes_set_style(Quotes *q, const QuotesStyle *st) {
    ensure_loaded(q);
    if (!q) return;
    if (!st) {
        memset(&q->style, 0, sizeof(q->style));
        return;
    }
    memset(&q->style, 0, sizeof(q->style));
    snprintf(q->style.font, sizeof(q->style.font), "%.*s", (int)sizeof(q->style.font) - 1, st->font);
    q->style.size = (st->size > 0 && st->size <= 96) ? st->size : 0;
    q->style.italic = st->italic ? 1 : 0;
    snprintf(q->style.meta_font, sizeof(q->style.meta_font), "%.*s",
             (int)sizeof(q->style.meta_font) - 1, st->meta_font);
}

static gint64 current_slot(Quotes *q);
static int count_active_items(Quotes *q);

QuotesMode quotes_get_mode(Quotes *q) {
    ensure_loaded(q);
    return q ? q->mode : QUOTES_MODE_RANDOM;
}

void quotes_set_mode(Quotes *q, QuotesMode mode) {
    ensure_loaded(q);
    if (!q) return;
    q->mode = (mode == QUOTES_MODE_ORDER) ? QUOTES_MODE_ORDER : QUOTES_MODE_RANDOM;
    q->rotate = 0;
    /* 切到顺序模式时把当前槽位设为现在，避免下个周期一次跳多条 */
    q->order_slot = current_slot(q);
    quotes_save(q);
}

int quotes_get_cursor(Quotes *q) {
    ensure_loaded(q);
    return q ? (q->cursor < 0 ? 0 : q->cursor) : 0;
}

void quotes_set_cursor(Quotes *q, int cursor) {
    ensure_loaded(q);
    if (!q) return;
    q->cursor = cursor < 0 ? 0 : cursor;
    q->order_slot = current_slot(q);
    quotes_save(q);
}

/* 当前时段的槽位号：每 period 秒换一格。周期越长，同一槽内越稳定。 */
static gint64 current_slot(Quotes *q) {
    gint64 now = (gint64)time(NULL);
    gint64 p = (gint64)period_seconds(q);
    if (p < 1) p = 1;
    return now / p;
}

/* 距离下一次换条还有多少秒（至少 1 秒），供定时刷新安排下一次唤醒 */
int quotes_seconds_to_next(Quotes *q) {
    ensure_loaded(q);
    gint64 now = (gint64)time(NULL);
    gint64 p = q ? (gint64)period_seconds(q) : 3600;
    if (p < 1) p = 1;
    gint64 rem = p - (now % p);
    if (rem < 1) rem = 1;
    if (rem > 2147483) rem = 2147483;
    return (int)rem;
}

void quotes_rotate(Quotes *q) {
    if (!q) return;
    ensure_loaded(q);   /* 未载入先载入，否则首次载入会把 rotate 清零 */
    if (q->mode == QUOTES_MODE_ORDER) {
        int n = count_active_items(q);
        if (n > 0) {
            q->cursor = (q->cursor + 1) % n;
            q->order_slot = current_slot(q);
            quotes_save(q);   /* 顺序模式下「换一条」也跨重启记住 */
        }
    } else {
        q->rotate++;
    }
}

char *quotes_active_names(Quotes *q) {
    ensure_loaded(q);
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

/* 在启用组的条目里按全局下标定位：把启用组依次拼接后的第 idx 条。
 * 不需要真的把所有条目摊平成数组 —— 省掉一次遍历与分配。 */
static QItem *active_item_at(Quotes *q, int idx) {
    for (guint gi = 0; gi < q->groups->len; gi++) {
        QGroup *g = g_ptr_array_index(q->groups, gi);
        if (!g->enabled) continue;
        int cnt = (int)g->items->len;
        if (idx < cnt) return (QItem *)g_ptr_array_index(g->items, (guint)idx);
        idx -= cnt;
    }
    return NULL;
}

static int count_active_items(Quotes *q) {
    int n = 0;
    for (guint gi = 0; gi < q->groups->len; gi++) {
        QGroup *g = g_ptr_array_index(q->groups, gi);
        if (g->enabled) n += (int)g->items->len;
    }
    return n;
}

/* 取当前应显示的一条，并同时返回其出处与作者（都需调用方 free）。
 * 随机模式：时段槽位做种子，同槽内稳定；rotate 可临时换条。
 * 顺序模式：按持久化 cursor 逐条推进，每个新槽位 cursor+1 并写回配置，
 *           因此应用重启后仍从上次的位置继续。 */
static char *pick_ex_internal(Quotes *q, char **source, char **author,
                              gboolean advance) {
    if (source) *source = g_strdup("");
    if (author) *author = g_strdup("");
    ensure_loaded(q);
    if (!q) return g_strdup("");
    int n = count_active_items(q);
    if (n == 0) return g_strdup("");

    gint64 slot = current_slot(q);
    QItem *it = NULL;
    if (q->mode == QUOTES_MODE_ORDER) {
        /* 重启后仍处于同一槽位时 cursor 不变；跨过一个或多个槽位时同步前进。
         * advance=FALSE（预览）不写盘、不改 cursor，只按当前 cursor 查看。 */
        if (advance) {
            if (q->order_slot > 0 && slot > q->order_slot) {
                gint64 step = slot - q->order_slot;
                if (step > n) step = n;
                q->cursor = (q->cursor + (int)step) % n;
            }
            if (slot != q->order_slot) {
                q->order_slot = slot;
                quotes_save(q);   /* 落盘，保证下次重启恢复当前顺序 */
            }
        }
        int idx = ((q->cursor % n) + n) % n;
        it = active_item_at(q, idx);
    } else {
        srand((unsigned int)(slot < 0 ? -slot : slot));
        int base = rand() % n;
        int idx = ((base + q->rotate) % n + n) % n;
        it = active_item_at(q, idx);
    }
    if (source) *source = g_strdup(it ? qitem_source(it) : "");
    if (author) *author = g_strdup(it ? qitem_author(it) : "");
    /* 只解码被选中的这一条，其余条目保持原始切片 */
    return g_strdup(it ? qitem_text(it) : "");
}

char *quotes_pick_ex(Quotes *q, char **source, char **author) {
    return pick_ex_internal(q, source, author, TRUE);
}

char *quotes_peek(Quotes *q, char **source, char **author) {
    return pick_ex_internal(q, source, author, FALSE);
}

char *quotes_pick(Quotes *q) {
    char *src = NULL, *aut = NULL;
    char *text = quotes_pick_ex(q, &src, &aut);
    g_free(src);
    g_free(aut);
    return text;
}

/* ---------- 导出（按组 / 整体 / 按类型） ---------- */

static gboolean quotes_export_hit(QGroup *g, int gi, QuotesExportScope scope,
                                  int group_idx, QuotesCategory cat) {
    if (scope == QUOTES_EXPORT_GROUP) return gi == group_idx;
    if (scope == QUOTES_EXPORT_CATEGORY) return g->category == cat;
    return TRUE;
}

static const char *quotes_scope_name(QuotesExportScope scope) {
    if (scope == QUOTES_EXPORT_GROUP) return "当前组";
    if (scope == QUOTES_EXPORT_CATEGORY) return "按类型";
    return "整体（全部组）";
}

char *quotes_export(Quotes *q, QuotesExportScope scope, int group_idx,
                    QuotesCategory cat, QuotesExportFormat fmt) {
    if (!q) return g_strdup("");
    ensure_loaded(q);
    GString *s = g_string_new(NULL);
    int ngroups = 0, nitems = 0;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);

    if (fmt == QUOTES_EXPORT_MD) {
        g_string_append_printf(s, "# 藏汉双历 · 提示语导出\n\n"
            "- 导出范围：%s\n", quotes_scope_name(scope));
        if (scope == QUOTES_EXPORT_CATEGORY)
            g_string_append_printf(s, "- 类型：%s\n", quotes_category_name(cat));
        g_string_append_printf(s, "- 导出时间：%s\n\n", stamp);
    } else if (fmt == QUOTES_EXPORT_JSON) {
        g_string_append(s, "{\n  \"app\": \"luntib\",\n");
        g_string_append_printf(s, "  \"exported_at\": \"%s\",\n  \"scope\": \"%s\",\n",
                               stamp, scope == QUOTES_EXPORT_GROUP ? "group"
                               : scope == QUOTES_EXPORT_CATEGORY ? "category" : "all");
        if (scope == QUOTES_EXPORT_CATEGORY)
            g_string_append_printf(s, "  \"category\": \"%s\",\n", quotes_category_id(cat));
        g_string_append(s, "  \"groups\": [\n");
    } else {
        g_string_append_printf(s,
            "# 藏汉双历 · 提示语导出（%s，%s）\n"
            "# 条目间以单独一行 --- 分隔；按组导入时请分别选取对应段落\n\n",
            quotes_scope_name(scope), stamp);
    }

    for (guint gi = 0; gi < q->groups->len; gi++) {
        QGroup *g = g_ptr_array_index(q->groups, gi);
        if (!quotes_export_hit(g, (int)gi, scope, group_idx, cat)) continue;
        ngroups++;
        int next_hit = -1;
        for (guint k = gi + 1; k < q->groups->len; k++) {
            if (quotes_export_hit(g_ptr_array_index(q->groups, k), (int)k,
                                  scope, group_idx, cat)) { next_hit = (int)k; break; }
        }
        if (fmt == QUOTES_EXPORT_MD) {
            g_string_append_printf(s, "## %s（%s · %s）\n\n",
                                   g->name, quotes_category_name(g->category),
                                   g->enabled ? "启用" : "停用");
        } else if (fmt == QUOTES_EXPORT_JSON) {
            char *en = json_escape(g->name);
            g_string_append_printf(s, "    {\"name\": \"%s\", \"category\": \"%s\", "
                                      "\"enabled\": %s, \"items\": [\n",
                                   en, quotes_category_id(g->category),
                                   g->enabled ? "true" : "false");
            g_free(en);
        } else {
            g_string_append_printf(s, "=== 组：%s（%s） ===\n",
                                   g->name, quotes_category_name(g->category));
        }
        for (guint j = 0; j < g->items->len; j++) {
            QItem *qi = (QItem *)g_ptr_array_index(g->items, j);
            const char *txt = qitem_text(qi);
            const char *src = qitem_source(qi);
            const char *aut = qitem_author(qi);
            char *who = (src[0] || aut[0])
                ? g_strdup_printf("%s%s%s%s",
                    aut[0] ? aut : "",
                    (aut[0] && src[0]) ? " " : "",
                    src[0] ? "《" : "",
                    src[0] ? src : "")
                : NULL;
            nitems++;
            if (fmt == QUOTES_EXPORT_MD) {
                g_string_append(s, "> ");
                for (const char *p = txt; *p; p++) {
                    if (*p == '\r') continue;
                    if (*p == '\n') g_string_append(s, "\n> ");
                    else g_string_append_c(s, *p);
                }
                g_string_append_c(s, '\n');
                if (who)
                    g_string_append_printf(s, "> —— %s%s\n", who, src[0] ? "》" : "");
                g_string_append_c(s, '\n');
            } else if (fmt == QUOTES_EXPORT_JSON) {
                char *et = json_escape(txt);
                if (who) {
                    char *es = json_escape(src), *ea = json_escape(aut);
                    g_string_append_printf(s,
                        "      {\"text\": \"%s\", \"source\": \"%s\", \"author\": \"%s\"}%s\n",
                        et, es, ea, (j + 1 < g->items->len) ? "," : "");
                    g_free(es); g_free(ea);
                } else {
                    g_string_append_printf(s, "      \"%s\"%s\n", et,
                                           (j + 1 < g->items->len) ? "," : "");
                }
                g_free(et);
            } else {
                g_string_append(s, txt);
                if (txt[0] && txt[strlen(txt) - 1] != '\n') g_string_append_c(s, '\n');
                if (who)
                    g_string_append_printf(s, "—— %s%s\n", who, src[0] ? "》" : "");
                g_string_append(s, "---\n");
            }
            g_free(who);
        }
        if (fmt == QUOTES_EXPORT_JSON)
            g_string_append_printf(s, "    ]}%s\n",
                                   (next_hit >= 0) ? "," : "");
        else
            g_string_append_c(s, '\n');
    }

    if (fmt == QUOTES_EXPORT_MD) {
        g_string_append_printf(s, "---\n共导出 %d 组 / %d 条。\n", ngroups, nitems);
    } else if (fmt == QUOTES_EXPORT_JSON) {
        g_string_append(s, "  ]\n}\n");
    }
    return g_string_free(s, FALSE);
}
