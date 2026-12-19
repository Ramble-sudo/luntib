/* todo.c —— 每日待办事项实现（见 todo.h）
 *
 * 与 quotes.c 同样的思路：读时用 json.h 解析，写时手工序列化
 * （字符串一律过 json_escape），每次改动立即落盘，再更新 mtime。
 */
#include "todo.h"
#include "json.h"
#include <gio/gio.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct TodoStore {
    char *path;
    GPtrArray *items;   /* TodoItem*，拥有所有权 */
    long next_id;
    gint64 mtime;
};

/* ---------- 日期工具 ---------- */

void todo_date_today(char *buf, size_t n) {
    GDateTime *dt = g_date_time_new_now_local();
    g_snprintf(buf, n, "%04d-%02d-%02d",
               g_date_time_get_year(dt), g_date_time_get_month(dt),
               g_date_time_get_day_of_month(dt));
    g_date_time_unref(dt);
}

void todo_date_shift(const char *ymd, int days, char *buf, size_t n) {
    /* 用 GDateTime 按月日构造，避免自写闰年/进位 */
    int y = 0, m = 0, d = 0;
    if (!ymd || sscanf(ymd, "%d-%d-%d", &y, &m, &d) != 3 ||
        y < 1900 || y > 2200 || m < 1 || m > 12 || d < 1 || d > 31) {
        GDateTime *now = g_date_time_new_now_local();
        g_date_time_unref(now);
        todo_date_today(buf, n);
        return;
    }
    GDateTime *dt = g_date_time_new_local(y, m, d, 12, 0, 0);
    if (!dt) { todo_date_today(buf, n); return; }
    GDateTime *sh = g_date_time_add_days(dt, days);
    g_snprintf(buf, n, "%04d-%02d-%02d",
               g_date_time_get_year(sh), g_date_time_get_month(sh),
               g_date_time_get_day_of_month(sh));
    g_date_time_unref(sh);
    g_date_time_unref(dt);
}

gboolean todo_valid_date(const char *ymd) {
    if (!ymd || strlen(ymd) != 10) return FALSE;
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) {
            if (ymd[i] != '-') return FALSE;
        } else if (!(ymd[i] >= '0' && ymd[i] <= '9')) {
            return FALSE;
        }
    }
    int y = 0, m = 0, d = 0;
    sscanf(ymd, "%d-%d-%d", &y, &m, &d);
    if (y < 1900 || y > 2200 || m < 1 || m > 12 || d < 1 || d > 31) return FALSE;
    GDateTime *dt = g_date_time_new_local(y, m, d, 12, 0, 0);
    if (!dt) return FALSE;
    gboolean ok = g_date_time_get_day_of_month(dt) == d &&
                  g_date_time_get_month(dt) == m;
    g_date_time_unref(dt);
    return ok;
}

void todo_oneline(const char *in, char *out, size_t n) {
    if (!out || n == 0) return;
    out[0] = 0;
    if (!in) return;
    size_t k = 0;
    gboolean pending_space = FALSE;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        if (*p == '\n' || *p == '\r' || *p == '\t' || *p == ' ' || *p == 0xe3) {
            /* 跳过全角空格 U+3000（UTF-8 E3 80 80）与普通空白 */
            if (*p == 0xe3 && p[1] == 0x80 && p[2] == 0x80) { p += 2; }
            pending_space = (k > 0);
            continue;
        }
        if (pending_space && k + 1 < n) { out[k++] = ' '; pending_space = FALSE; }
        if (k + 1 < n) out[k++] = (char)*p;
    }
    while (k > 0 && out[k - 1] == ' ') k--;
    out[k] = 0;
}

/* ---------- 序列化 ---------- */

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

char *todo_default_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, "todos.json", NULL);
    g_free(dir);
    return p;
}

static void item_clear(void *p) {
    TodoItem *it = (TodoItem *)p;
    if (!it) return;
    g_free(it->detail);
    g_free(it);
}

static void store_save(TodoStore *ts) {
    if (!ts) return;
    GString *b = g_string_new(NULL);
    g_string_append_printf(b, "{\n  \"next\": %ld,\n  \"items\": [", ts->next_id);
    for (guint i = 0; i < ts->items->len; i++) {
        TodoItem *it = g_ptr_array_index(ts->items, i);
        char *ti = json_escape(it->title);
        char *su = json_escape(it->summary);
        char *de = json_escape(it->detail ? it->detail : "");
        g_string_append_printf(b,
            "%s\n    {\"id\":\"%s\",\"date\":\"%s\",\"done\":%s,"
            "\"created\":\"%s\",\"done_at\":\"%s\","
            "\"title\":\"%s\",\"summary\":\"%s\",\"detail\":\"%s\"}",
            i ? "," : "",
            it->id, it->date, it->done ? "true" : "false",
            it->created, it->done_at,
            ti, su, de);
        g_free(ti); g_free(su); g_free(de);
    }
    g_string_append(b, ts->items->len ? "\n  ]\n}\n" : "]\n}\n");
    char *dir = g_path_get_dirname(ts->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    g_file_set_contents(ts->path, b->str, (gssize)b->len, NULL);
    g_string_free(b, TRUE);
    ts->mtime = file_mtime(ts->path);
}

static void store_load(TodoStore *ts) {
    g_ptr_array_set_size(ts->items, 0);
    ts->next_id = 1;
    char *txt = NULL;
    if (g_file_get_contents(ts->path, &txt, NULL, NULL) && txt) {
        Json *root = json_parse(txt, NULL, 0);
        if (root) {
            int nx = json_get_int(root, "next");
            if (nx > 0 && nx < 100000000) ts->next_id = nx;
            const Json *arr = json_get(root, "items");
            int n = json_len(arr);
            for (int i = 0; i < n; i++) {
                const Json *o = json_at(arr, i);
                if (!o || json_type(o) != JSON_OBJ) continue;
                const char *id = json_get_str(o, "id");
                const char *title = json_get_str(o, "title");
                if (!id[0] || !title[0]) continue;
                TodoItem *it = g_new0(TodoItem, 1);
                g_snprintf(it->id, sizeof(it->id), "%.*s", (int)sizeof(it->id) - 1, id);
                g_snprintf(it->title, sizeof(it->title), "%.*s",
                           (int)sizeof(it->title) - 1, title);
                todo_oneline(json_get_str(o, "summary"), it->summary, sizeof(it->summary));
                it->detail = g_strdup(json_get_str(o, "detail"));
                const char *date = json_get_str(o, "date");
                if (todo_valid_date(date))
                    g_snprintf(it->date, sizeof(it->date), "%s", date);
                else
                    todo_date_today(it->date, sizeof(it->date));
                it->done = json_get_bool(o, "done") ? TRUE : FALSE;
                g_snprintf(it->created, sizeof(it->created), "%.*s",
                           (int)sizeof(it->created) - 1, json_get_str(o, "created"));
                g_snprintf(it->done_at, sizeof(it->done_at), "%.*s",
                           (int)sizeof(it->done_at) - 1, json_get_str(o, "done_at"));
                /* id 是数字串时推进 next_id，防止用户手改文件后撞号 */
                long nid = strtol(it->id, NULL, 10);
                if (nid >= ts->next_id) ts->next_id = nid + 1;
                g_ptr_array_add(ts->items, it);
            }
            json_free(root);
        }
        g_free(txt);
    }
    ts->mtime = file_mtime(ts->path);
}

TodoStore *todo_new(const char *path) {
    TodoStore *ts = g_new0(TodoStore, 1);
    ts->path = g_strdup(path ? path : todo_default_path());
    ts->items = g_ptr_array_new_with_free_func(item_clear);
    char *dir = g_path_get_dirname(ts->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    if (!g_file_test(ts->path, G_FILE_TEST_EXISTS))
        g_file_set_contents(ts->path, "{\n  \"next\": 1,\n  \"items\": []\n}\n", -1, NULL);
    store_load(ts);
    return ts;
}

const char *todo_path(TodoStore *ts) {
    return ts ? ts->path : "";
}

void todo_free(TodoStore *ts) {
    if (!ts) return;
    g_ptr_array_free(ts->items, TRUE);
    g_free(ts->path);
    g_free(ts);
}

gboolean todo_reload_if_changed(TodoStore *ts) {
    if (!ts) return FALSE;
    gint64 m = file_mtime(ts->path);
    if (m == ts->mtime) return FALSE;
    store_load(ts);
    return TRUE;
}

void todo_reload(TodoStore *ts) {
    if (ts) store_load(ts);
}

int todo_count(TodoStore *ts) {
    return ts ? (int)ts->items->len : 0;
}

const TodoItem *todo_get(TodoStore *ts, int i) {
    if (!ts || i < 0 || (guint)i >= ts->items->len) return NULL;
    return (const TodoItem *)g_ptr_array_index(ts->items, (guint)i);
}

int todo_find(TodoStore *ts, const char *id) {
    if (!ts || !id) return -1;
    for (guint i = 0; i < ts->items->len; i++) {
        TodoItem *it = g_ptr_array_index(ts->items, i);
        if (strcmp(it->id, id) == 0) return (int)i;
    }
    return -1;
}

const TodoItem *todo_find_ptr(TodoStore *ts, const char *id) {
    int i = todo_find(ts, id);
    return i >= 0 ? todo_get(ts, i) : NULL;
}

static void now_stamp(char *buf, size_t n) {
    GDateTime *dt = g_date_time_new_now_local();
    g_snprintf(buf, n, "%04d-%02d-%02dT%02d:%02d:%02d",
               g_date_time_get_year(dt), g_date_time_get_month(dt),
               g_date_time_get_day_of_month(dt),
               g_date_time_get_hour(dt), g_date_time_get_minute(dt),
               g_date_time_get_second(dt));
    g_date_time_unref(dt);
}

char *todo_add(TodoStore *ts, const char *title, const char *summary,
               const char *detail, const char *date) {
    if (!ts) return NULL;
    char t[256], s[512];
    todo_oneline(title, t, sizeof(t));
    if (!t[0]) return NULL;
    todo_oneline(summary, s, sizeof(s));

    TodoItem *it = g_new0(TodoItem, 1);
    g_snprintf(it->id, sizeof(it->id), "%ld", ts->next_id++);
    g_snprintf(it->title, sizeof(it->title), "%s", t);
    g_snprintf(it->summary, sizeof(it->summary), "%s", s);
    it->detail = g_strdup(detail ? detail : "");
    if (date && todo_valid_date(date))
        g_snprintf(it->date, sizeof(it->date), "%s", date);
    else
        todo_date_today(it->date, sizeof(it->date));
    it->done = FALSE;
    now_stamp(it->created, sizeof(it->created));
    g_ptr_array_add(ts->items, it);
    store_save(ts);
    return g_strdup(it->id);
}

gboolean todo_update(TodoStore *ts, const char *id, const char *title,
                     const char *summary, const char *detail, const char *date) {
    int idx = todo_find(ts, id);
    if (idx < 0) return FALSE;
    char t[256], s[512];
    todo_oneline(title, t, sizeof(t));
    if (!t[0]) return FALSE;
    todo_oneline(summary, s, sizeof(s));
    TodoItem *it = g_ptr_array_index(ts->items, (guint)idx);
    g_snprintf(it->title, sizeof(it->title), "%s", t);
    g_snprintf(it->summary, sizeof(it->summary), "%s", s);
    g_free(it->detail);
    it->detail = g_strdup(detail ? detail : "");
    if (date && todo_valid_date(date))
        g_snprintf(it->date, sizeof(it->date), "%s", date);
    store_save(ts);
    return TRUE;
}

gboolean todo_set_done(TodoStore *ts, const char *id, gboolean done) {
    int idx = todo_find(ts, id);
    if (idx < 0) return FALSE;
    TodoItem *it = g_ptr_array_index(ts->items, (guint)idx);
    gboolean d = done ? TRUE : FALSE;
    if (it->done == d) return TRUE;
    it->done = d;
    if (d) now_stamp(it->done_at, sizeof(it->done_at));
    else it->done_at[0] = 0;
    store_save(ts);
    return TRUE;
}

gboolean todo_remove(TodoStore *ts, const char *id) {
    int idx = todo_find(ts, id);
    if (idx < 0) return FALSE;
    g_ptr_array_remove_index(ts->items, (guint)idx);
    store_save(ts);
    return TRUE;
}

GPtrArray *todo_list_for_date(TodoStore *ts, const char *ymd, gboolean include_done) {
    GPtrArray *out = g_ptr_array_new();
    if (!ts || !ymd) return out;
    for (int pass = 0; pass < 2; pass++) {
        for (guint i = 0; i < ts->items->len; i++) {
            TodoItem *it = g_ptr_array_index(ts->items, i);
            if (strcmp(it->date, ymd) != 0) continue;
            if (pass == 0 && it->done) continue;
            if (pass == 1 && (!it->done || !include_done)) continue;
            g_ptr_array_add(out, it);
        }
    }
    return out;
}

GPtrArray *todo_list_unfinished_before(TodoStore *ts, const char *ymd) {
    GPtrArray *out = g_ptr_array_new();
    if (!ts || !ymd) return out;
    /* 先按日期升序排（日期字符串可直接字典序比较） */
    for (guint i = 0; i < ts->items->len; i++) {
        TodoItem *it = g_ptr_array_index(ts->items, i);
        if (it->done) continue;
        if (strcmp(it->date, ymd) >= 0) continue;
        guint j = out->len;
        while (j > 0) {
            TodoItem *prev = g_ptr_array_index(out, j - 1);
            if (strcmp(prev->date, it->date) <= 0) break;
            j--;
        }
        g_ptr_array_insert(out, (gint)j, it);
    }
    return out;
}

char *todo_notification_line(const TodoItem *it) {
    if (!it) return g_strdup("");
    if (it->done) return g_strdup("");
    if (it->summary[0])
        return g_strdup_printf("· %s — %s", it->title, it->summary);
    return g_strdup_printf("· %s", it->title);
}

char *todo_overdue_notification(TodoStore *ts, const char *today) {
    GPtrArray *un = todo_list_unfinished_before(ts, today);
    if (!un || un->len == 0) {
        if (un) g_ptr_array_free(un, TRUE);
        return NULL;
    }
    GString *s = g_string_new(NULL);
    int maxn = 8;
    for (guint i = 0; i < un->len && (int)i < maxn; i++) {
        TodoItem *it = g_ptr_array_index(un, i);
        char *line = todo_notification_line(it);
        if (line && line[0])
            g_string_append_printf(s, "%s%s", s->len ? "\n" : "", line);
        g_free(line);
    }
    if ((int)un->len > maxn)
        g_string_append_printf(s, "\n… 另有 %d 项未完成", (int)un->len - maxn);
    g_ptr_array_free(un, TRUE);
    return g_string_free(s, FALSE);
}
