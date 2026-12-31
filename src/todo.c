/* todo.c —— 每日待办事项实现（见 todo.h）
 *
 * 与 quotes.c 同样的思路：读时用 json.h 解析，写时手工序列化
 * （字符串一律过 json_escape），每次改动立即落盘，再更新 mtime。
 */
#include "todo.h"
#include "json.h"
#include "filemtime.h"
#include <gio/gio.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct TodoStore {
    char *path;
    GPtrArray *items;   /* TodoItem*，拥有所有权 */
    long next_id;
    gint64 mtime;
    char *raw_text;     /* 最近一次载入的文件原文（TodoItem.detail_raw 指向其中） */
    gboolean loaded;    /* 是否已按需完成首次载入 */
};

/* 类型/历法的字符串键（序列化用，定义在后面，此处先声明） */
const char *todo_type_key(TodoType type);
const char *todo_cal_key(TodoCalendar cal);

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
        /* 仅跳过完整的全角空格 U+3000（UTF-8 E3 80 80）与普通空白。
         * 不可把所有 0xE3 开头的字节当空白：汉字《》(E3 80 8A)、
         * 》(E3 80 8B) 同以此字节开头，误判会截断成非法 UTF-8。 */
        if (*p == 0xe3 && p[1] == 0x80 && p[2] == 0x80) {
            p += 2;
            pending_space = (k > 0);
            continue;
        }
        if (*p == '\n' || *p == '\r' || *p == '\t' || *p == ' ') {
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
    return luntib_file_mtime(path);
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

/* detail 是惰性解码的：载入时只记下它在原文里的切片（detail_raw），
 * 首次真正读到该条目（todo_get / todo_find_ptr）时才解码并缓存到 detail。
 * TodoItem.detail 对外始终非 NULL —— 取过指针的条目一定已解码。 */
static const char *item_detail(TodoItem *it) {
    if (!it) return "";
    if (!it->detail) {
        if (it->detail_raw)
            it->detail = json_unescape(it->detail_raw, it->detail_rawlen);
        else
            it->detail = g_strdup("");
    }
    return it->detail;
}

static void store_save(TodoStore *ts) {
    if (!ts) return;
    GString *b = g_string_new(NULL);
    g_string_append_printf(b, "{\n  \"next\": %ld,\n  \"items\": [", ts->next_id);
    for (guint i = 0; i < ts->items->len; i++) {
        TodoItem *it = g_ptr_array_index(ts->items, i);
        char *ti = json_escape(it->title);
        char *su = json_escape(it->summary);
        /* detail 未改动过时直接复用原文切片（已是合法 JSON 字符串内容），
         * 省掉「解码 → 再转义」的往返；被修改过才重新转义。 */
        char *de = NULL;
        if (it->detail_raw) {
            de = g_strndup(it->detail_raw, it->detail_rawlen);
        } else {
            de = json_escape(it->detail ? it->detail : "");
        }
        g_string_append_printf(b,
            "%s\n    {\"id\":\"%s\",\"type\":\"%s\",\"date\":\"%s\","
            "\"due_date\":\"%s\",\"due\":\"%s\",\"cal\":\"%s\","
            "\"from\":\"%s\",\"to\":\"%s\",\"done\":%s,"
            "\"created\":\"%s\",\"done_at\":\"%s\","
            "\"title\":\"%s\",\"summary\":\"%s\",\"detail\":\"%s\"}",
            i ? "," : "",
            it->id, todo_type_key(it->type), it->date,
            it->due_date, it->due_hhmm, todo_cal_key(it->cal),
            it->from_md, it->to_md, it->done ? "true" : "false",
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
    /* 写完后不重新读盘：未改动的条目 detail_raw 仍指向内存里那份原文，
     * 内容语义与刚写出去的文件一致，等下次 mtime 变化再整体重载。 */
    ts->mtime = file_mtime(ts->path);
}

static void store_load(TodoStore *ts) {
    g_ptr_array_set_size(ts->items, 0);
    ts->next_id = 1;
    g_free(ts->raw_text);
    ts->raw_text = NULL;
    if (g_file_get_contents(ts->path, &ts->raw_text, NULL, NULL) && ts->raw_text) {
        /* ref 模式：JSON 节点里的字符串不复制，只切片引用 raw_text，
         * 大幅减少载入时的分配（detail 等长文本几乎不碰） */
        Json *root = json_parse_ref(ts->raw_text, NULL, 0);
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
                {
                    const Json *jd = json_get(o, "detail");
                    const char *raw = NULL;
                    size_t rawlen = 0;
                    if (json_str_raw(jd, &raw, &rawlen)) {
                        it->detail_raw = raw;          /* 指向 ts->raw_text */
                        it->detail_rawlen = rawlen;
                    } else {
                        it->detail = g_strdup("");
                    }
                }
                const char *date = json_get_str(o, "date");
                if (todo_valid_date(date))
                    g_snprintf(it->date, sizeof(it->date), "%s", date);
                else
                    todo_date_today(it->date, sizeof(it->date));
                /* 任务类型（旧文件无 type → 当日） */
                it->type = todo_type_from_key(json_get_str(o, "type"), TODO_DAILY);
                g_snprintf(it->due_date, sizeof(it->due_date), "%.*s",
                           (int)sizeof(it->due_date) - 1, json_get_str(o, "due_date"));
                const char *due = json_get_str(o, "due");
                if (due[0] && strlen(due) >= 4)
                    g_snprintf(it->due_hhmm, sizeof(it->due_hhmm), "%.*s",
                               (int)sizeof(it->due_hhmm) - 1, due);
                else
                    g_snprintf(it->due_hhmm, sizeof(it->due_hhmm), "%s",
                               it->type == TODO_LONGTERM ? "00:00" : "17:30");
                it->cal = todo_cal_from_key(json_get_str(o, "cal"), TODO_CAL_SOLAR);
                g_snprintf(it->from_md, sizeof(it->from_md), "%.*s",
                           (int)sizeof(it->from_md) - 1, json_get_str(o, "from"));
                g_snprintf(it->to_md, sizeof(it->to_md), "%.*s",
                           (int)sizeof(it->to_md) - 1, json_get_str(o, "to"));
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
    }
    ts->loaded = TRUE;
    ts->mtime = file_mtime(ts->path);
}

/* 按需载入：todo_new 只建对象，第一次真正访问数据时才读文件 */
static void ensure_loaded(TodoStore *ts) {
    if (ts && !ts->loaded) store_load(ts);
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
    return ts;
}

const char *todo_path(TodoStore *ts) {
    return ts ? ts->path : "";
}

void todo_free(TodoStore *ts) {
    if (!ts) return;
    g_ptr_array_free(ts->items, TRUE);
    g_free(ts->raw_text);
    g_free(ts->path);
    g_free(ts);
}

gboolean todo_reload_if_changed(TodoStore *ts) {
    if (!ts) return FALSE;
    /* 还没载入过：不在这里整份读，等真正访问数据时 ensure_loaded 再读 */
    if (!ts->loaded) return FALSE;
    gint64 m = file_mtime(ts->path);
    if (m == ts->mtime) return FALSE;
    store_load(ts);
    return TRUE;
}

void todo_reload(TodoStore *ts) {
    if (ts) store_load(ts);
}

int todo_count(TodoStore *ts) {
    ensure_loaded(ts);
    return ts ? (int)ts->items->len : 0;
}

const TodoItem *todo_get(TodoStore *ts, int i) {
    ensure_loaded(ts);
    if (!ts || i < 0 || (guint)i >= ts->items->len) return NULL;
    TodoItem *it = g_ptr_array_index(ts->items, (guint)i);
    item_detail(it);   /* 保证 detail 非 NULL（首次读取才解码） */
    return (const TodoItem *)it;
}

int todo_find(TodoStore *ts, const char *id) {
    ensure_loaded(ts);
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

void todo_extra_default(TodoExtra *x) {
    if (!x) return;
    memset(x, 0, sizeof(*x));
    x->type = TODO_DAILY;
    todo_date_today(x->date, sizeof(x->date));
    g_snprintf(x->due_hhmm, sizeof(x->due_hhmm), "17:30");
    x->cal = TODO_CAL_SOLAR;
}

char *todo_add_full(TodoStore *ts, const char *title, const char *summary,
                    const char *detail, const TodoExtra *x) {
    ensure_loaded(ts);
    if (!ts) return NULL;
    char t[256], s[512];
    todo_oneline(title, t, sizeof(t));
    if (!t[0]) return NULL;
    todo_oneline(summary, s, sizeof(s));

    TodoExtra ex;
    if (x) ex = *x; else todo_extra_default(&ex);

    TodoItem *it = g_new0(TodoItem, 1);
    g_snprintf(it->id, sizeof(it->id), "%ld", ts->next_id++);
    g_snprintf(it->title, sizeof(it->title), "%s", t);
    g_snprintf(it->summary, sizeof(it->summary), "%s", s);
    it->detail = g_strdup(detail ? detail : "");
    it->detail_raw = NULL;   /* 新内容必须走重新转义 */
    it->type = ex.type;
    if (ex.date[0] && todo_valid_date(ex.date))
        g_snprintf(it->date, sizeof(it->date), "%s", ex.date);
    else
        todo_date_today(it->date, sizeof(it->date));
    if (ex.due_date[0] && todo_valid_date(ex.due_date))
        g_snprintf(it->due_date, sizeof(it->due_date), "%s", ex.due_date);
    else if (ex.type == TODO_LONGTERM)
        g_snprintf(it->due_date, sizeof(it->due_date), "%s", it->date);
    if (ex.due_hhmm[0])
        g_snprintf(it->due_hhmm, sizeof(it->due_hhmm), "%s", ex.due_hhmm);
    else
        g_snprintf(it->due_hhmm, sizeof(it->due_hhmm), "%s",
                   ex.type == TODO_LONGTERM ? "00:00" : "17:30");
    it->cal = ex.cal;
    g_snprintf(it->from_md, sizeof(it->from_md), "%s", ex.from_md);
    g_snprintf(it->to_md, sizeof(it->to_md), "%s", ex.to_md);
    it->done = FALSE;
    now_stamp(it->created, sizeof(it->created));
    g_ptr_array_add(ts->items, it);
    store_save(ts);
    return g_strdup(it->id);
}

gboolean todo_update_full(TodoStore *ts, const char *id, const char *title,
                          const char *summary, const char *detail,
                          const TodoExtra *x) {
    int idx = todo_find(ts, id);
    if (idx < 0) return FALSE;
    char t[256], s[512];
    todo_oneline(title, t, sizeof(t));
    if (!t[0]) return FALSE;
    todo_oneline(summary, s, sizeof(s));

    TodoExtra ex;
    if (x) ex = *x; else todo_extra_default(&ex);

    TodoItem *it = g_ptr_array_index(ts->items, (guint)idx);
    g_snprintf(it->title, sizeof(it->title), "%s", t);
    g_snprintf(it->summary, sizeof(it->summary), "%s", s);
    g_free(it->detail);
    it->detail = g_strdup(detail ? detail : "");
    it->detail_raw = NULL;   /* 新内容必须走重新转义 */
    it->type = ex.type;
    if (ex.date[0] && todo_valid_date(ex.date))
        g_snprintf(it->date, sizeof(it->date), "%s", ex.date);
    if (ex.due_date[0] && todo_valid_date(ex.due_date))
        g_snprintf(it->due_date, sizeof(it->due_date), "%s", ex.due_date);
    else if (ex.type == TODO_LONGTERM && !it->due_date[0])
        g_snprintf(it->due_date, sizeof(it->due_date), "%s", it->date);
    if (ex.due_hhmm[0])
        g_snprintf(it->due_hhmm, sizeof(it->due_hhmm), "%s", ex.due_hhmm);
    it->cal = ex.cal;
    g_snprintf(it->from_md, sizeof(it->from_md), "%s", ex.from_md);
    g_snprintf(it->to_md, sizeof(it->to_md), "%s", ex.to_md);
    store_save(ts);
    return TRUE;
}

char *todo_add(TodoStore *ts, const char *title, const char *summary,
               const char *detail, const char *date) {
    TodoExtra x;
    todo_extra_default(&x);
    if (date) g_snprintf(x.date, sizeof(x.date), "%s", date);
    return todo_add_full(ts, title, summary, detail, &x);
}

gboolean todo_update(TodoStore *ts, const char *id, const char *title,
                     const char *summary, const char *detail, const char *date) {
    TodoExtra x;
    todo_extra_default(&x);
    if (date) g_snprintf(x.date, sizeof(x.date), "%s", date);
    return todo_update_full(ts, id, title, summary, detail, &x);
}

gboolean todo_set_done(TodoStore *ts, const char *id, gboolean done) {
    ensure_loaded(ts);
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

void todo_now_stamp(char *buf, size_t n) {
    if (!buf || n < 20) return;
    now_stamp(buf, n);
}

gboolean todo_set_done_at(TodoStore *ts, const char *id, const char *done_at) {
    ensure_loaded(ts);
    int idx = todo_find(ts, id);
    if (idx < 0) return FALSE;
    TodoItem *it = g_ptr_array_index(ts->items, (guint)idx);
    if (!done_at || !done_at[0]) {
        it->done = FALSE;
        it->done_at[0] = 0;
        store_save(ts);
        return TRUE;
    }
    char date[16] = "", hh[4] = "", mm[4] = "", ss[4] = "00";
    gchar **parts = g_strsplit(done_at, "T", 2);
    const char *dp = parts[0];
    const char *tp = parts[1];
    if (!tp) {
        g_strfreev(parts);
        parts = g_strsplit(done_at, " ", 2);
        dp = parts[0]; tp = parts[1];
    }
    g_snprintf(date, sizeof(date), "%s", dp ? dp : "");
    if (tp) {
        int h = -1, m = -1, s = 0;
        if (sscanf(tp, "%2d:%2d:%2d", &h, &m, &s) < 2 ||
            sscanf(tp, "%2d:%2d", &h, &m) != 2 ||
            h < 0 || h > 23 || m < 0 || m > 59 || s < 0 || s > 59) {
            g_strfreev(parts);
            return FALSE;
        }
        g_snprintf(hh, sizeof(hh), "%02d", h);
        g_snprintf(mm, sizeof(mm), "%02d", m);
        g_snprintf(ss, sizeof(ss), "%02d", s);
    }
    g_strfreev(parts);
    if (!todo_valid_date(date)) return FALSE;
    g_snprintf(it->done_at, sizeof(it->done_at), "%sT%s:%s:%s", date, hh, mm, ss);
    it->done = TRUE;
    store_save(ts);
    return TRUE;
}

gboolean todo_remove(TodoStore *ts, const char *id) {
    ensure_loaded(ts);
    int idx = todo_find(ts, id);
    if (idx < 0) return FALSE;
    g_ptr_array_remove_index(ts->items, (guint)idx);
    store_save(ts);
    return TRUE;
}

const char *todo_type_name(TodoType type) {
    switch (type) {
    case TODO_LONGTERM: return "长期";
    case TODO_RECURRING: return "每年";
    default: return "当日";
    }
}

const char *todo_type_key(TodoType type) {
    switch (type) {
    case TODO_LONGTERM: return "longterm";
    case TODO_RECURRING: return "recurring";
    default: return "daily";
    }
}

TodoType todo_type_from_key(const char *key, TodoType fallback) {
    if (!key) return fallback;
    if (strcmp(key, "longterm") == 0) return TODO_LONGTERM;
    if (strcmp(key, "recurring") == 0) return TODO_RECURRING;
    if (strcmp(key, "daily") == 0) return TODO_DAILY;
    return fallback;
}

const char *todo_cal_name(TodoCalendar cal) {
    switch (cal) {
    case TODO_CAL_LUNAR: return "农历";
    case TODO_CAL_TIBETAN: return "藏历";
    default: return "公历";
    }
}

const char *todo_cal_key(TodoCalendar cal) {
    switch (cal) {
    case TODO_CAL_LUNAR: return "lunar";
    case TODO_CAL_TIBETAN: return "tibetan";
    default: return "solar";
    }
}

TodoCalendar todo_cal_from_key(const char *key, TodoCalendar fallback) {
    if (!key || !key[0]) return fallback;
    if (strcmp(key, "lunar") == 0) return TODO_CAL_LUNAR;
    if (strcmp(key, "tibetan") == 0) return TODO_CAL_TIBETAN;
    if (strcmp(key, "solar") == 0) return TODO_CAL_SOLAR;
    return fallback;
}

gboolean todo_cal_md(const char *cal_json, TodoCalendar cal, int *month, int *day) {
    if (!cal_json || !month || !day) return FALSE;
    Json *j = json_parse(cal_json, NULL, 0);
    if (!j) return FALSE;
    const char *mk = cal == TODO_CAL_LUNAR ? "lunarMonth" :
                     cal == TODO_CAL_TIBETAN ? "tibetanMonth" : "solarMonth";
    const char *dk = cal == TODO_CAL_LUNAR ? "lunarDay" :
                     cal == TODO_CAL_TIBETAN ? "tibetanDay" : "solarDay";
    int m = json_get_int(j, mk);
    int d = json_get_int(j, dk);
    json_free(j);
    if (m < 1 || m > 12 || d < 1 || d > 31) return FALSE;
    *month = m; *day = d;
    return TRUE;
}

gboolean todo_recurring_active(const TodoItem *it, const char *cal_json) {
    if (!it || it->type != TODO_RECURRING) return FALSE;
    int fm = 0, fd = 0, tm = 0, td = 0;
    if (sscanf(it->from_md, "%d-%d", &fm, &fd) != 2 ||
        sscanf(it->to_md, "%d-%d", &tm, &td) != 2) return FALSE;
    int cm = 0, cd = 0;
    if (!todo_cal_md(cal_json, it->cal, &cm, &cd)) return FALSE;
    /* 把月日换成序号（月*100+日），支持跨年区间（起 > 止） */
    int cur = cm * 100 + cd, from = fm * 100 + fd, to = tm * 100 + td;
    if (from <= to) return cur >= from && cur <= to;
    return cur >= from || cur <= to;
}

/* 把 "YYYY-M-D" 之类的日期归一成补零的 "YYYY-MM-DD"，再做字典序比较。
 * 历史调用方（月历 key 等）可能传入未补零日期，按字符串比较时
 * "2026-12-3" 会落在 "2026-12-21"～"2026-12-30" 之间，误命中长期任务。 */
static void ymd_norm(const char *in, char *out, size_t n) {
    int y = 0, m = 0, d = 0;
    if (in && sscanf(in, "%d-%d-%d", &y, &m, &d) == 3 &&
        y >= 1900 && y <= 2200 && m >= 1 && m <= 12 && d >= 1 && d <= 31) {
        g_snprintf(out, n, "%04d-%02d-%02d", y, m, d);
    } else {
        g_snprintf(out, n, "%s", in ? in : "");
    }
}

GPtrArray *todo_list_for_date_full(TodoStore *ts, const char *ymd,
                                   gboolean include_done, const char *cal_json) {
    GPtrArray *out = g_ptr_array_new();
    ensure_loaded(ts);
    if (!ts || !ymd) return out;
    char key[16];
    ymd_norm(ymd, key, sizeof(key));
    for (int pass = 0; pass < 2; pass++) {
        for (guint i = 0; i < ts->items->len; i++) {
            TodoItem *it = g_ptr_array_index(ts->items, i);
            if (pass == 0 && it->done) continue;
            if (pass == 1 && (!it->done || !include_done)) continue;
            gboolean active = FALSE;
            switch (it->type) {
            case TODO_LONGTERM: {
                const char *end = it->due_date[0] ? it->due_date : it->date;
                active = strcmp(it->date, key) <= 0 && strcmp(end, key) >= 0;
                break;
            }
            case TODO_RECURRING:
                active = todo_recurring_active(it, cal_json);
                break;
            default:
                active = strcmp(it->date, key) == 0;
                break;
            }
            if (active) g_ptr_array_add(out, it);
        }
    }
    return out;
}

GPtrArray *todo_list_for_date(TodoStore *ts, const char *ymd, gboolean include_done) {
    return todo_list_for_date_full(ts, ymd, include_done, NULL);
}

char *todo_deadline_text(const TodoItem *it, int mode, int precision) {
    if (!it) return g_strdup("");
    /* 已完成的任务不再计算倒计时/逾期，统一显示「已完成」 */
    if (it->done) return g_strdup("已完成");
    if (it->type == TODO_RECURRING) {
        int fm = 0, fd = 0, tm = 0, td = 0;
        if (sscanf(it->from_md, "%d-%d", &fm, &fd) == 2 &&
            sscanf(it->to_md, "%d-%d", &tm, &td) == 2)
            return g_strdup_printf("每年 %d月%d日～%d月%d日（%s）",
                                   fm, fd, tm, td, todo_cal_name(it->cal));
        return g_strdup_printf("每年（%s）", todo_cal_name(it->cal));
    }
    const char *end = it->type == TODO_LONGTERM && it->due_date[0] ?
                      it->due_date : it->date;
    const char *hhmm = it->due_hhmm[0] ? it->due_hhmm : "17:30";
    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    if (sscanf(end, "%d-%d-%d", &y, &mo, &d) != 3 ||
        sscanf(hhmm, "%d:%d", &h, &mi) != 2)
        return g_strdup_printf("截止 %s %s", end, hhmm);

    if (mode == 1) { /* 终止日期 */
        gchar *ret = g_strdup_printf("截止 %04d-%02d-%02d %s", y, mo, d, hhmm);
        if (precision == 0 && g_str_has_suffix(ret, " 00:00")) {
            ret[strlen(ret) - 6] = 0;
        }
        return ret;
    }

    /* 倒计时 */
    GDateTime *due = g_date_time_new_local(y, mo, d, h, mi, 0);
    if (!due) return g_strdup_printf("截止 %s %s", end, hhmm);
    GDateTime *now = g_date_time_new_now_local();
    GTimeSpan span = g_date_time_difference(due, now);
    gint64 secs = (gint64)(span / G_TIME_SPAN_SECOND);
    g_date_time_unref(due);
    g_date_time_unref(now);

    gboolean overdue = secs < 0;
    if (overdue) secs = -secs;
    int days = (int)(secs / 86400);
    int hours = (int)((secs % 86400) / 3600);
    if (precision == 0) {
        if (days > 0)
            return g_strdup_printf(overdue ? "已逾期 %d 天" : "剩 %d 天", days);
        return g_strdup_printf(overdue ? "已逾期不足 1 天" : "今天 %s 截止", hhmm);
    }
    if (days > 0)
        return g_strdup_printf(overdue ? "已逾期 %d 天 %d 小时" : "剩 %d 天 %d 小时",
                               days, hours);
    if (hours > 0)
        return g_strdup_printf(overdue ? "已逾期 %d 小时" : "剩 %d 小时", hours);
    return g_strdup_printf(overdue ? "已逾期不足 1 小时" : "不足 1 小时");
}

GPtrArray *todo_list_unfinished_before(TodoStore *ts, const char *ymd) {
    GPtrArray *out = g_ptr_array_new();
    ensure_loaded(ts);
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

/* ---------- 导出（按创建时间 / 完成时间 / 最终期限 / 类型 / 状态） ---------- */

static void todo_csv_cell(GString *out, const char *s) {
    if (!s) return;
    gboolean need = FALSE;
    for (const char *p = s; *p; p++)
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') { need = TRUE; break; }
    if (need) g_string_append_c(out, '"');
    for (const char *p = s; *p; p++) {
        if (*p == '"') g_string_append_c(out, '"');
        if (*p == '\r') continue;
        g_string_append_c(out, *p == '\n' ? ' ' : *p);
    }
    if (need) g_string_append_c(out, '"');
}

static const char *todo_export_field_date(const TodoItem *it, const char *field,
                                          char *buf, size_t n) {
    const char *src = NULL;
    if (!g_strcmp0(field, "created")) src = it->created;
    else if (!g_strcmp0(field, "done_at")) src = it->done_at;
    else if (!g_strcmp0(field, "due_date"))
        src = (it->type == TODO_LONGTERM && it->due_date[0]) ? it->due_date : it->date;
    else if (!g_strcmp0(field, "date")) src = it->date;
    else return NULL;
    if (!src || !src[0]) return NULL;
    g_snprintf(buf, n, "%.10s", src);
    return todo_valid_date(buf) ? buf : NULL;
}

static gboolean todo_export_match(const TodoItem *it, const TodoExportFilter *f) {
    if (!f) return TRUE;
    if (f->type >= 0 && (int)it->type != f->type) return FALSE;
    if (f->done >= 0 && (it->done ? 1 : 0) != f->done) return FALSE;
    if (f->time_field && f->time_field[0] &&
        ((f->from && f->from[0]) || (f->to && f->to[0]))) {
        char fdate[16] = "";
        if (!todo_export_field_date(it, f->time_field, fdate, sizeof(fdate)))
            return FALSE;
        if (f->from && f->from[0] && strcmp(fdate, f->from) < 0) return FALSE;
        if (f->to && f->to[0] && strcmp(fdate, f->to) > 0) return FALSE;
    }
    if (f->keyword && f->keyword[0]) {
        char *kw = g_utf8_casefold(f->keyword, -1);
        const char *fields[3] = { it->title, it->summary,
                                  it->detail ? it->detail : "" };
        gboolean hit = FALSE;
        for (int i = 0; i < 3 && !hit; i++) {
            char *cf = g_utf8_casefold(fields[i], -1);
            if (cf && kw && strstr(cf, kw)) hit = TRUE;
            g_free(cf);
        }
        g_free(kw);
        if (!hit) return FALSE;
    }
    return TRUE;
}

static void todo_export_deadline(const TodoItem *it, char *buf, size_t n) {
    if (it->type == TODO_RECURRING) {
        g_snprintf(buf, n, "每年（%s）%s～%s",
                   todo_cal_name(it->cal), it->from_md, it->to_md);
        return;
    }
    const char *end = (it->type == TODO_LONGTERM && it->due_date[0])
                      ? it->due_date : NULL;
    g_snprintf(buf, n, "%s%s%s", it->date, end ? "～" : "", end ? end : "");
    if (it->due_hhmm[0]) {
        size_t L = strlen(buf);
        if (L + 1 < n) g_snprintf(buf + L, n - L, " %s", it->due_hhmm);
    }
}

char *todo_export(TodoStore *ts, const TodoExportFilter *f, TodoExportFormat fmt) {
    if (!ts) return g_strdup("");
    ensure_loaded(ts);
    GString *s = g_string_new(NULL);
    GPtrArray *hits = g_ptr_array_new();
    for (guint i = 0; i < ts->items->len; i++) {
        TodoItem *it = g_ptr_array_index(ts->items, i);
        if (todo_export_match(it, f)) g_ptr_array_add(hits, it);
    }

    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);

    if (fmt == TODO_EXPORT_MD) {
        g_string_append_printf(s, "# 藏汉双历 · 待办事项导出\n\n"
            "- 导出时间：%s\n- 共 %u 条\n\n", stamp, hits->len);
    } else if (fmt == TODO_EXPORT_CSV) {
        g_string_append(s, "\xEF\xBB\xBF"); /* UTF-8 BOM，Excel 打开不乱码 */
        g_string_append(s, "ID,标题,概要,类型,状态,归属日期,最终期限,创建时间,完成时间,详述(Markdown)\n");
    } else {
        g_string_append_printf(s,
            "{\n  \"app\": \"luntib\",\n  \"exported_at\": \"%s\",\n"
            "  \"next\": %ld,\n  \"items\": [", stamp, ts->next_id);
    }

    for (guint i = 0; i < hits->len; i++) {
        TodoItem *it = g_ptr_array_index(hits, i);
        char deadline[128] = "";
        todo_export_deadline(it, deadline, sizeof(deadline));
        const char *detail = it->detail ? it->detail : "";
        if (fmt == TODO_EXPORT_MD) {
            g_string_append_printf(s, "## %u. %s\n\n", i + 1, it->title);
            g_string_append_printf(s, "- 状态：%s\n- 类型：%s\n- 最终期限：%s\n",
                it->done ? "已完成" : "未完成", todo_type_name(it->type), deadline);
            g_string_append_printf(s, "- 创建时间：%s\n- 完成时间：%s\n",
                it->created[0] ? it->created : "—",
                it->done_at[0] ? it->done_at : "—");
            if (it->summary[0])
                g_string_append_printf(s, "- 概要：%s\n", it->summary);
            g_string_append_printf(s, "\n%s\n\n---\n\n", detail);
        } else if (fmt == TODO_EXPORT_CSV) {
            const char *cols[10] = {
                it->id, it->title, it->summary, todo_type_name(it->type),
                it->done ? "已完成" : "未完成", it->date, deadline,
                it->created, it->done_at, detail
            };
            for (int k = 0; k < 10; k++) {
                if (k) g_string_append_c(s, ',');
                todo_csv_cell(s, cols[k]);
            }
            g_string_append_c(s, '\n');
        } else {
            char *ti = json_escape(it->title);
            char *su = json_escape(it->summary);
            char *de = it->detail_raw
                ? g_strndup(it->detail_raw, it->detail_rawlen)
                : json_escape(detail);
            g_string_append_printf(s,
                "%s\n    {\"id\":\"%s\",\"type\":\"%s\",\"date\":\"%s\","
                "\"due_date\":\"%s\",\"due\":\"%s\",\"cal\":\"%s\","
                "\"from\":\"%s\",\"to\":\"%s\",\"done\":%s,"
                "\"created\":\"%s\",\"done_at\":\"%s\","
                "\"title\":\"%s\",\"summary\":\"%s\",\"detail\":\"%s\"}",
                i ? "," : "",
                it->id, todo_type_key(it->type), it->date,
                it->due_date, it->due_hhmm, todo_cal_key(it->cal),
                it->from_md, it->to_md, it->done ? "true" : "false",
                it->created, it->done_at, ti, su, de);
            g_free(ti); g_free(su); g_free(de);
        }
    }
    if (fmt == TODO_EXPORT_JSON)
        g_string_append(s, hits->len ? "\n  ]\n}\n" : "]\n}\n");
    g_ptr_array_free(hits, TRUE);
    return g_string_free(s, FALSE);
}
