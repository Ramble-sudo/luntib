/* todoview.c —— 待办显示配置实现（见 todoview.h）
 * 读用 json.h 解析，写手工序列化；与 feststyle 同样的 mtime 重载模式。
 */
#include "todoview.h"
#include "json.h"
#include "filemtime.h"
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct TodoViewModel {
    char *path;
    TodoViewCfg cfg;
    gint64 mtime;
};

static const char *show_keys[TODOVIEW_SHOW_COUNT] = {
    "solar", "lunar", "tibetan", "fest", "quote",
    "todo", "todo_count", "deadline", "sep", "icon"
};

static gint64 file_mtime(const char *path) {
    return luntib_file_mtime(path);
}

char *todoview_default_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, "todoview.json", NULL);
    g_free(dir);
    return p;
}

gboolean todoview_valid_color(const char *color) {
    if (!color || color[0] != '#' || strlen(color) != 7) return FALSE;
    for (int i = 1; i < 7; i++)
        if (!g_ascii_isxdigit(color[i])) return FALSE;
    return TRUE;
}

#define TODOVIEW_DEFAULT_TITLE_WRAP 12
#define TODOVIEW_DEFAULT_CHECK_SCALE 1.0
#define TODOVIEW_DEFAULT_MEMO_SHOW_COUNT 5
#define TODOVIEW_MAX_MEMO_SHOW_COUNT 20

static void cfg_defaults(TodoViewCfg *c) {
    memset(c, 0, sizeof(*c));
    c->deadline_mode = 0;
    c->precision = 0;
    c->title_wrap = TODOVIEW_DEFAULT_TITLE_WRAP;
    c->check_scale = TODOVIEW_DEFAULT_CHECK_SCALE;
    c->memo_show_count = TODOVIEW_DEFAULT_MEMO_SHOW_COUNT;
    for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++) c->show[i] = 1;
}

static void cfg_load(TodoViewModel *tv) {
    cfg_defaults(&tv->cfg);
    char *txt = NULL;
    if (!g_file_get_contents(tv->path, &txt, NULL, NULL) || !txt) {
        tv->mtime = file_mtime(tv->path);
        return;
    }
    Json *root = json_parse(txt, NULL, 0);
    if (root) {
        const Json *colors = json_get(root, "colors");
        if (colors) {
            const char *v;
            v = json_get_str(colors, "daily");
            if (todoview_valid_color(v))
                g_snprintf(tv->cfg.color_daily, sizeof(tv->cfg.color_daily), "%s", v);
            v = json_get_str(colors, "longterm");
            if (todoview_valid_color(v))
                g_snprintf(tv->cfg.color_longterm, sizeof(tv->cfg.color_longterm), "%s", v);
            v = json_get_str(colors, "recurring");
            if (todoview_valid_color(v))
                g_snprintf(tv->cfg.color_recurring, sizeof(tv->cfg.color_recurring), "%s", v);
        }
        if (json_get(root, "deadline_mode")) {
            int m = json_get_int(root, "deadline_mode");
            if (m == 0 || m == 1) tv->cfg.deadline_mode = m;
        }
        if (json_get(root, "precision")) {
            int p = json_get_int(root, "precision");
            if (p == 0 || p == 1) tv->cfg.precision = p;
        }
        if (json_get(root, "title_wrap")) {
            int w = json_get_int(root, "title_wrap");
            if (w >= 0 && w <= 60) tv->cfg.title_wrap = w;
        }
        if (json_get(root, "check_scale")) {
            const Json *cs = json_get(root, "check_scale");
            double v = json_num_value(cs);
            if (v >= 0.6 && v <= 1.6) tv->cfg.check_scale = v;
        }
        if (json_get(root, "memo_show_count")) {
            int mc = json_get_int(root, "memo_show_count");
            if (mc >= 0 && mc <= TODOVIEW_MAX_MEMO_SHOW_COUNT)
                tv->cfg.memo_show_count = mc;
        }
        const Json *show = json_get(root, "show");
        if (show) {
            for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++)
                if (json_get(show, show_keys[i]))
                    tv->cfg.show[i] = json_get_bool(show, show_keys[i]) ? 1 : 0;
        }
        json_free(root);
    }
    g_free(txt);
    tv->mtime = file_mtime(tv->path);
}

static void cfg_save(TodoViewModel *tv) {
    GString *b = g_string_new(NULL);
    g_string_append_printf(b,
        "{\n  \"colors\": {\n"
        "    \"daily\": \"%s\",\n    \"longterm\": \"%s\",\n"
        "    \"recurring\": \"%s\"\n  },\n"
        "  \"deadline_mode\": %d,\n  \"precision\": %d,\n"
        "  \"title_wrap\": %d,\n  \"check_scale\": %.2f,\n"
        "  \"memo_show_count\": %d,\n  \"show\": {\n",
        tv->cfg.color_daily, tv->cfg.color_longterm, tv->cfg.color_recurring,
        tv->cfg.deadline_mode, tv->cfg.precision, tv->cfg.title_wrap,
        tv->cfg.check_scale, tv->cfg.memo_show_count);
    for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++)
        g_string_append_printf(b, "    \"%s\": %d%s\n", show_keys[i],
                               tv->cfg.show[i] ? 1 : 0,
                               i + 1 < TODOVIEW_SHOW_COUNT ? "," : "");
    g_string_append(b, "  }\n}\n");
    char *dir = g_path_get_dirname(tv->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    g_file_set_contents(tv->path, b->str, (gssize)b->len, NULL);
    g_string_free(b, TRUE);
    tv->mtime = file_mtime(tv->path);
}

TodoViewModel *todoview_new(const char *path) {
    TodoViewModel *tv = g_new0(TodoViewModel, 1);
    tv->path = g_strdup(path ? path : todoview_default_path());
    char *dir = g_path_get_dirname(tv->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    if (!g_file_test(tv->path, G_FILE_TEST_EXISTS)) {
        cfg_defaults(&tv->cfg);   /* 首次运行写全显示默认值 */
        cfg_save(tv);
    } else cfg_load(tv);
    return tv;
}

void todoview_free(TodoViewModel *tv) {
    if (!tv) return;
    g_free(tv->path);
    g_free(tv);
}

const TodoViewCfg *todoview_get(TodoViewModel *tv) {
    if (!tv) return NULL;
    todoview_reload_if_changed(tv);
    return &tv->cfg;
}

gboolean todoview_reload_if_changed(TodoViewModel *tv) {
    if (!tv) return FALSE;
    gint64 m = file_mtime(tv->path);
    if (m == tv->mtime) return FALSE;
    cfg_load(tv);
    return TRUE;
}

void todoview_set(TodoViewModel *tv, const TodoViewCfg *cfg) {
    if (!tv || !cfg) return;
    tv->cfg = *cfg;
    /* 颜色字段过滤非法值 */
    if (!todoview_valid_color(tv->cfg.color_daily)) tv->cfg.color_daily[0] = 0;
    if (!todoview_valid_color(tv->cfg.color_longterm)) tv->cfg.color_longterm[0] = 0;
    if (!todoview_valid_color(tv->cfg.color_recurring)) tv->cfg.color_recurring[0] = 0;
    if (tv->cfg.deadline_mode != 0 && tv->cfg.deadline_mode != 1)
        tv->cfg.deadline_mode = 0;
    if (tv->cfg.precision != 0 && tv->cfg.precision != 1)
        tv->cfg.precision = 0;
    if (tv->cfg.title_wrap < 0 || tv->cfg.title_wrap > 60)
        tv->cfg.title_wrap = TODOVIEW_DEFAULT_TITLE_WRAP;
    if (tv->cfg.check_scale < 0.6 || tv->cfg.check_scale > 1.6)
        tv->cfg.check_scale = TODOVIEW_DEFAULT_CHECK_SCALE;
    if (tv->cfg.memo_show_count < 0 ||
        tv->cfg.memo_show_count > TODOVIEW_MAX_MEMO_SHOW_COUNT)
        tv->cfg.memo_show_count = TODOVIEW_DEFAULT_MEMO_SHOW_COUNT;
    for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++)
        tv->cfg.show[i] = tv->cfg.show[i] ? 1 : 0;
    cfg_save(tv);
}

void todoview_reset(TodoViewModel *tv) {
    if (!tv) return;
    cfg_defaults(&tv->cfg);
    cfg_save(tv);
}

const char *todoview_path(TodoViewModel *tv) {
    return tv ? tv->path : "";
}

const char *todoview_color_for(const TodoViewCfg *cfg, int type) {
    if (!cfg) return "";
    switch (type) {
    case 1: return cfg->color_longterm;
    case 2: return cfg->color_recurring;
    default: return cfg->color_daily;
    }
}
