/* memo.c —— 灵感备忘录实现（见 memo.h） */
#include "memo.h"
#include "json.h"
#include "filemtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct MemoStore {
    char *path;
    GPtrArray *items;   /* MemoItem*，拥有所有权 */
    long next_id;
    gint64 mtime;
};

void memo_now_stamp(char *buf, size_t n) {
    if (!buf || n < 20) return;
    GDateTime *dt = g_date_time_new_now_local();
    g_snprintf(buf, n, "%04d-%02d-%02dT%02d:%02d:%02d",
               g_date_time_get_year(dt), g_date_time_get_month(dt),
               g_date_time_get_day_of_month(dt),
               g_date_time_get_hour(dt), g_date_time_get_minute(dt),
               g_date_time_get_second(dt));
    g_date_time_unref(dt);
}

char *memo_default_path(void) {
    const char *xdg = g_get_user_config_dir();
    return g_build_filename(xdg ? xdg : ".", "luntib", "memos.json", NULL);
}

const char *memo_path(MemoStore *ms) {
    return ms ? ms->path : NULL;
}

static void memo_item_free(gpointer p) {
    MemoItem *it = (MemoItem *)p;
    if (!it) return;
    g_free(it->content);
    g_free(it);
}

static void store_save(MemoStore *ms) {
    if (!ms) return;
    GString *b = g_string_new(NULL);
    g_string_append_printf(b, "{\n  \"next\": %ld,\n  \"items\": [", ms->next_id);
    for (guint i = 0; i < ms->items->len; i++) {
        MemoItem *it = g_ptr_array_index(ms->items, i);
        char *ti = json_escape(it->title);
        char *co = json_escape(it->content ? it->content : "");
        g_string_append_printf(b,
            "%s\n    {\"id\":\"%s\",\"title\":\"%s\","
            "\"created\":\"%s\",\"updated\":\"%s\",\"content\":\"%s\"}",
            i ? "," : "", it->id, ti, it->created, it->updated, co);
        g_free(ti); g_free(co);
    }
    g_string_append(b, ms->items->len ? "\n  ]\n}\n" : "]\n}\n");
    char *dir = g_path_get_dirname(ms->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    g_file_set_contents(ms->path, b->str, (gssize)b->len, NULL);
    g_string_free(b, TRUE);
    ms->mtime = luntib_file_mtime(ms->path);
}

static void store_load(MemoStore *ms) {
    g_ptr_array_set_size(ms->items, 0);
    ms->next_id = 1;
    char *text = NULL;
    if (!g_file_get_contents(ms->path, &text, NULL, NULL)) {
        store_save(ms);
        return;
    }
    /* 必须用零拷贝解析：json_str_raw 取 content 的原始转义片段再 unescape，
     * 普通 json_parse 不填 raw，会让重启后读取的备忘录正文全部变空。 */
    Json *root = json_parse_ref(text, NULL, 0);
    if (!root) {
        g_free(text);
        store_save(ms);
        return;
    }
    ms->next_id = (long)json_get_num(root, "next");
    const Json *arr = json_get(root, "items");
    int n = json_len(arr);
    for (int i = 0; i < n; i++) {
        char path[64];
        snprintf(path, sizeof(path), "items.%d", i);
        const Json *o = json_get(root, path);
        if (!o || json_type(o) != JSON_OBJ) continue;
        const char *cid = json_get_str(o, "id");
        if (!cid || !cid[0]) continue;
        MemoItem *it = g_new0(MemoItem, 1);
        g_snprintf(it->id, sizeof(it->id), "%.*s",
                   (int)sizeof(it->id) - 1, cid);
        g_snprintf(it->title, sizeof(it->title), "%.*s",
                   (int)sizeof(it->title) - 1, json_get_str(o, "title"));
        g_snprintf(it->created, sizeof(it->created), "%.*s",
                   (int)sizeof(it->created) - 1, json_get_str(o, "created"));
        g_snprintf(it->updated, sizeof(it->updated), "%.*s",
                   (int)sizeof(it->updated) - 1, json_get_str(o, "updated"));
        const char *raw = NULL;
        size_t rawlen = 0;
        if (json_str_raw(json_get(o, "content"), &raw, &rawlen))
            it->content = json_unescape(raw, rawlen);
        else
            it->content = g_strdup("");
        g_ptr_array_add(ms->items, it);
        long idnum = strtol(it->id, NULL, 10);
        if (idnum >= ms->next_id) ms->next_id = idnum + 1;
    }
    if (ms->next_id < 1) ms->next_id = 1;
    json_free(root);
    g_free(text);
    ms->mtime = luntib_file_mtime(ms->path);
}

MemoStore *memo_new(const char *path) {
    MemoStore *ms = g_new0(MemoStore, 1);
    ms->path = path ? g_strdup(path) : memo_default_path();
    ms->items = g_ptr_array_new_with_free_func(memo_item_free);
    store_load(ms);
    return ms;
}

void memo_free(MemoStore *ms) {
    if (!ms) return;
    g_ptr_array_free(ms->items, TRUE);
    g_free(ms->path);
    g_free(ms);
}

gboolean memo_reload_if_changed(MemoStore *ms) {
    if (!ms) return FALSE;
    gint64 now = luntib_file_mtime(ms->path);
    if (now == ms->mtime) return FALSE;
    store_load(ms);
    return TRUE;
}

int memo_count(MemoStore *ms) {
    return ms ? (int)ms->items->len : 0;
}

const MemoItem *memo_get(MemoStore *ms, int i) {
    if (!ms || i < 0 || (guint)i >= ms->items->len) return NULL;
    return g_ptr_array_index(ms->items, (guint)i);
}

int memo_find(MemoStore *ms, const char *id) {
    if (!ms || !id || !id[0]) return -1;
    for (guint i = 0; i < ms->items->len; i++) {
        MemoItem *it = g_ptr_array_index(ms->items, i);
        if (strcmp(it->id, id) == 0) return (int)i;
    }
    return -1;
}

const MemoItem *memo_find_ptr(MemoStore *ms, const char *id) {
    int i = memo_find(ms, id);
    return i < 0 ? NULL : memo_get(ms, i);
}

/* 标题留空时从 Markdown 正文首行取一个简短标题 */
static void derive_title(char *out, size_t n, const char *title, const char *content) {
    if (title && title[0]) {
        g_snprintf(out, n, "%s", title);
        return;
    }
    const char *p = content ? content : "";
    while (*p == '\n' || *p == '\r' || *p == ' ' || *p == '\t') p++;
    const char *q = p;
    while (*q && *q != '\n' && *q != '\r') q++;
    while (p < q && (*p == '#' || *p == ' ' || *p == '*' || *p == '-' ||
                     *p == '>' || *p == '\t')) p++;
    size_t len = (size_t)(q - p);
    if (len >= n) len = n - 1;
    g_snprintf(out, n, "%.*s", (int)len, p);
    if (!out[0]) g_snprintf(out, n, "无标题备忘录");
}

char *memo_add(MemoStore *ms, const char *title, const char *content) {
    if (!ms) return NULL;
    MemoItem *it = g_new0(MemoItem, 1);
    g_snprintf(it->id, sizeof(it->id), "%ld", ms->next_id++);
    derive_title(it->title, sizeof(it->title), title, content);
    memo_now_stamp(it->created, sizeof(it->created));
    g_snprintf(it->updated, sizeof(it->updated), "%s", it->created);
    it->content = g_strdup(content ? content : "");
    g_ptr_array_add(ms->items, it);
    store_save(ms);
    return g_strdup(it->id);
}

gboolean memo_update(MemoStore *ms, const char *id,
                     const char *title, const char *content) {
    if (!ms) return FALSE;
    int idx = memo_find(ms, id);
    if (idx < 0) return FALSE;
    MemoItem *it = g_ptr_array_index(ms->items, (guint)idx);
    derive_title(it->title, sizeof(it->title), title, content);
    char *nc = g_strdup(content ? content : "");
    g_free(it->content);
    it->content = nc;
    memo_now_stamp(it->updated, sizeof(it->updated));
    store_save(ms);
    return TRUE;
}

gboolean memo_remove(MemoStore *ms, const char *id) {
    if (!ms) return FALSE;
    int idx = memo_find(ms, id);
    if (idx < 0) return FALSE;
    g_ptr_array_remove_index(ms->items, (guint)idx);
    store_save(ms);
    return TRUE;
}

static gboolean memo_match(const MemoItem *it, const char *keyword) {
    if (!keyword || !keyword[0]) return TRUE;
    char *kw = g_utf8_casefold(keyword, -1);
    char *t = g_utf8_casefold(it->title, -1);
    char *c = g_utf8_casefold(it->content ? it->content : "", -1);
    gboolean hit = (kw && t && strstr(t, kw)) || (kw && c && strstr(c, kw));
    g_free(kw); g_free(t); g_free(c);
    return hit;
}

/* 时间与筛选条件都是 "YYYY-MM-DD..." 前缀，前 10 位按字典序比较即可 */
static gboolean memo_date_in(const char *stamp, const char *from, const char *to) {
    if (!stamp || !stamp[0]) return (!from || !from[0]) && (!to || !to[0]);
    if (from && from[0] && strncmp(stamp, from, 10) < 0) return FALSE;
    if (to && to[0] && strncmp(stamp, to, 10) > 0) return FALSE;
    return TRUE;
}

gboolean memo_match_filter(const MemoItem *it, const MemoFilter *f) {
    if (!it) return FALSE;
    if (!f) return TRUE;
    if (!memo_match(it, f->keyword)) return FALSE;
    if (!memo_date_in(it->created, f->created_from, f->created_to)) return FALSE;
    if (!memo_date_in(it->updated, f->updated_from, f->updated_to)) return FALSE;
    return TRUE;
}

int *memo_sorted_indices(MemoStore *ms, const MemoFilter *f, int *n) {
    if (n) *n = 0;
    if (!ms) return NULL;
    memo_reload_if_changed(ms);
    int cap = (int)ms->items->len;
    int *idx = g_new0(int, cap > 0 ? cap : 1);
    int cnt = 0;
    for (int i = 0; i < cap; i++) {
        const MemoItem *it = g_ptr_array_index(ms->items, (guint)i);
        if (memo_match_filter(it, f)) idx[cnt++] = i;
    }
    /* 备忘录以个人随手记为主，数量有限，插入排序足够且与列表/导出共用一套比较 */
    int sort = f ? f->sort : MEMO_SORT_UPDATED;
    for (int i = 1; i < cnt; i++) {
        int cur = idx[i];
        const MemoItem *a = g_ptr_array_index(ms->items, (guint)cur);
        int j = i - 1;
        while (j >= 0) {
            const MemoItem *b = g_ptr_array_index(ms->items, (guint)idx[j]);
            int cmp = 0;
            if (sort == MEMO_SORT_CREATED)
                cmp = strcmp(a->created, b->created);
            else if (sort == MEMO_SORT_TITLE)
                cmp = g_utf8_collate(a->title, b->title);
            else {
                cmp = strcmp(a->updated, b->updated);
                if (cmp == 0) cmp = strcmp(a->created, b->created);
            }
            int greater = (sort == MEMO_SORT_TITLE) ? (cmp < 0) : (cmp > 0);
            if (!greater) break;
            idx[j + 1] = idx[j];
            j--;
        }
        idx[j + 1] = cur;
    }
    if (n) *n = cnt;
    return idx;
}

static void memo_csv_cell(GString *s, const char *v) {
    if (!v) return;
    gboolean need = strpbrk(v, ",\"\n\r") != NULL;
    if (need) g_string_append_c(s, '"');
    for (const char *p = v; *p; p++) {
        if (*p == '"') g_string_append_c(s, '"');
        g_string_append_c(s, *p);
    }
    if (need) g_string_append_c(s, '"');
}

char *memo_export_filtered(MemoStore *ms, const MemoFilter *f, MemoExportFormat fmt) {
    if (!ms) return g_strdup("");
    int n = 0;
    int *idx = memo_sorted_indices(ms, f, &n);
    GString *s = g_string_new(NULL);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);

    if (fmt == MEMO_EXPORT_MD)
        g_string_append_printf(s, "# 藏汉双历 · 备忘录导出\n\n导出时间：%s\n共 %d 条\n\n",
                               stamp, n);
    else if (fmt == MEMO_EXPORT_CSV) {
        g_string_append(s, "\xEF\xBB\xBF"); /* UTF-8 BOM，Excel 打开不乱码 */
        g_string_append(s, "ID,标题,创建时间,修改时间,正文(Markdown)\n");
    } else if (fmt == MEMO_EXPORT_JSON)
        g_string_append_printf(s,
            "{\n  \"app\": \"luntib\",\n  \"exported_at\": \"%s\",\n  \"items\": [",
            stamp);

    for (int k = 0; k < n; k++) {
        const MemoItem *it = g_ptr_array_index(ms->items, (guint)idx[k]);
        const char *content = it->content ? it->content : "";
        if (fmt == MEMO_EXPORT_MD) {
            g_string_append_printf(s, "## %d. %s\n\n- 创建：%s\n- 修改：%s\n\n%s\n\n---\n\n",
                k + 1, it->title,
                it->created[0] ? it->created : "—",
                it->updated[0] ? it->updated : "—", content);
        } else if (fmt == MEMO_EXPORT_TEXT) {
            g_string_append_printf(s, "=== %s ===\n创建：%s  修改：%s\n%s\n\n",
                it->title,
                it->created[0] ? it->created : "—",
                it->updated[0] ? it->updated : "—", content);
        } else if (fmt == MEMO_EXPORT_CSV) {
            const char *cols[5] = { it->id, it->title, it->created, it->updated, content };
            for (int c = 0; c < 5; c++) {
                if (c) g_string_append_c(s, ',');
                memo_csv_cell(s, cols[c]);
            }
            g_string_append_c(s, '\n');
        } else {
            char *ti = json_escape(it->title);
            char *co = json_escape(content);
            g_string_append_printf(s,
                "%s\n    {\"id\":\"%s\",\"title\":\"%s\","
                "\"created\":\"%s\",\"updated\":\"%s\",\"content\":\"%s\"}",
                k ? "," : "", it->id, ti, it->created, it->updated, co);
            g_free(ti); g_free(co);
        }
    }
    if (fmt == MEMO_EXPORT_JSON)
        g_string_append(s, n ? "\n  ]\n}\n" : "]\n}\n");
    g_free(idx);
    return g_string_free(s, FALSE);
}

char *memo_export(MemoStore *ms, const char *keyword, MemoExportFormat fmt) {
    MemoFilter f = {0};
    f.keyword = keyword;
    f.sort = MEMO_SORT_UPDATED;
    return memo_export_filtered(ms, &f, fmt);
}
