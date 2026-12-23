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
typedef struct {
    const char *raw;
    size_t rawlen;
    char *text;
} QItem;

typedef struct {
    char *name;
    gboolean enabled;
    GPtrArray *items;   /* QItem* */
} QGroup;

struct Quotes {
    char *path;
    QuotesFreq freq;     /* 旧字段，与 (unit,value) 保持同步 */
    QuotesUnit unit;     /* 更新单位：秒/分/时/天 */
    int value;           /* 更新数值，>= 1 */
    QuotesStyle style;   /* 显示样式：字体/字号/斜体 */
    GPtrArray *groups;   /* QGroup* */
    int rotate;          /* 「换一条」的偏移量 */
    gint64 mtime;        /* 上次载入时文件的 mtime（usec），用于检测外部修改 */
    char *raw_text;      /* 最近一次载入的文件原始文本（QItem.raw 指向其中） */
    gboolean loaded;     /* 是否已按需完成首次载入 */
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

const char *quotes_path(Quotes *q) {
    return q ? q->path : "";
}

/* ---------- 模型操作 ---------- */

static void qitem_free(gpointer p) {
    QItem *it = p;
    if (!it) return;
    g_free(it->text);
    g_free(it);
}

static QItem *qitem_new_text(const char *text) {
    QItem *it = g_new0(QItem, 1);
    it->text = g_strdup(text ? text : "");
    return it;
}

/* 取条目文本，首次访问时才把 raw 片段解码并缓存 */
static const char *qitem_text(QItem *it) {
    if (!it) return "";
    if (!it->text) {
        if (it->raw) it->text = json_unescape(it->raw, it->rawlen);
        else it->text = g_strdup("");
    }
    return it->text;
}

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
    g_ptr_array_add(q->groups, qgroup_new(name, TRUE));
    q->rotate = 0;
    return (int)q->groups->len - 1;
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

int quotes_item_add(Quotes *q, int gi, const char *text) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len || !text) return -1;
    const char *p = text;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (!*p) return -1;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    g_ptr_array_add(g->items, qitem_new_text(text));
    q->rotate = 0;
    return (int)g->items->len - 1;
}

gboolean quotes_item_set(Quotes *q, int gi, int ii, const char *text) {
    ensure_loaded(q);
    if (!q || !q->groups || gi < 0 || (guint)gi >= q->groups->len || !text) return FALSE;
    QGroup *g = g_ptr_array_index(q->groups, gi);
    if (ii < 0 || (guint)ii >= g->items->len) return FALSE;
    const char *p = text;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (!*p) return FALSE;
    qitem_free(g_ptr_array_index(g->items, ii));
    g_ptr_array_index(g->items, ii) = qitem_new_text(text);
    q->rotate = 0;
    return TRUE;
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

/* 导入时把当前累积的一段落成条目：去掉首尾空白，空段跳过 */
static void import_flush(QGroup *g, GString *cur, int *added) {
    if (cur->len == 0) return;
    char *s = g_strstrip(g_strdup(cur->str));
    if (s && *s) {
        QItem *it = g_new0(QItem, 1);
        it->text = s;
        g_ptr_array_add(g->items, it);
        (*added)++;
    } else {
        g_free(s);
    }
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
    const Json *disp = json_get(root, "display");
    if (disp) {
        const char *fn = json_get_str(disp, "font");
        if (fn[0]) snprintf(q->style.font, sizeof(q->style.font), "%s", fn);
        int sz = json_get_int(disp, "size");
        if (sz > 0 && sz <= 96) q->style.size = sz;
        const Json *ji = json_get(disp, "italic");
        if (ji && json_type(ji) == JSON_BOOL) q->style.italic = json_bool_value(ji);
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
        QGroup *g = qgroup_new(name, enabled);
        const Json *its = json_get(jg, "items");
        int nitems = json_len(its);
        if (nitems > 0) g_ptr_array_set_size(g->items, 0);
        for (int ii = 0; ii < nitems; ii++) {
            const Json *jit = json_at(its, ii);
            const char *raw = NULL;
            size_t rawlen = 0;
            if (!json_str_raw(jit, &raw, &rawlen) || rawlen == 0) continue;
            QItem *it = g_new0(QItem, 1);
            it->raw = raw;
            it->rawlen = rawlen;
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
    g_string_append(s, "  \"display\": {");
    char *efont = json_escape(q->style.font);
    g_string_append_printf(s, "\"font\": \"%s\", \"size\": %d, \"italic\": %s},\n",
                           efont, q->style.size, q->style.italic ? "true" : "false");
    g_free(efont);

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
            /* 保存才需要把条目全部解码出来（要转义/统计长度） */
            const char *it = qitem_text((QItem *)g_ptr_array_index(g->items, j));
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
    static const QuotesStyle empty = { "", 0, 0 };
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
    q->rotate++;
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

char *quotes_pick(Quotes *q) {
    ensure_loaded(q);
    if (!q) return g_strdup("");
    int n = count_active_items(q);
    if (n == 0) return g_strdup("");

    /* 时段种子：按「每 value 个 unit（秒/分/时/天）」切槽，槽位号做种子。
     * 同一槽内稳定；rotate 偏移把结果拨到同槽里的另一条，不改槽位本身。 */
    gint64 slot = current_slot(q);
    srand((unsigned int)(slot < 0 ? -slot : slot));
    int base = rand() % n;
    int idx = ((base + q->rotate) % n + n) % n;
    QItem *it = active_item_at(q, idx);
    /* 只解码被选中的这一条，其余条目保持原始切片 */
    return g_strdup(it ? qitem_text(it) : "");
}
