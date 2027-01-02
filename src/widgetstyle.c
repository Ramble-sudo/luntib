/* widgetstyle.c —— 浮窗组件独立样式（见 widgetstyle.h）
 *
 * 与 feststyle / todoview 一致：各消费方各自持有模型，按 mtime 感知外部改动。
 * 未配置的组件不输出任何 CSS，自动继承主界面的 feststyle 规则。
 */
#include "widgetstyle.h"
#include "json.h"
#include "filemtime.h"
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *id;
    const char *name;
    const char *sel;
    FestKind inherit;
} WKindInfo;

static const WKindInfo g_kinds[WIDGETK_COUNT] = {
    { "solar",      "公历日期",   "#wsolar",                       FESTK_SOLAR },
    { "lunar",      "农历",       "#wlunar",                       FESTK_LUNAR },
    { "tibetan",    "藏历",       "#wtibetan",                     FESTK_TIBETAN },
    { "fest",       "节日行",     "#wfest, #wfestnear",            FESTK_FEST_LUNAR },
    { "jieqi",      "节气行",     "#wjieqi",                       FESTK_JIEQI },
    { "quote",      "提示语",     "#wquote",                       FESTK_QUOTE },
    { "todo_hdr",   "待办标题",   "#wtodohdr",                     FESTK_TODO_DAILY },
    { "todo_item",  "待办条目",   "button#wtodotitle, button#wtodotitle-long, "
                                  "button#wtodotitle-recur, #wtodoempty",
                                                                   FESTK_TODO_DAILY },
    { "todo_count", "待办计数",   "#wtodocount, #wtodocount.all",  FESTK_TODO_DAILY },
    { "todo_due",   "限期文字",   "#wtododue",                     FESTK_TODO_DAILY },
    { "sep",        "分隔线",     "#wsep",                         FESTK_COUNT }
};

const char *widgetstyle_kind_id(WidgetKind k) {
    return (k >= 0 && k < WIDGETK_COUNT) ? g_kinds[k].id : "";
}
const char *widgetstyle_kind_name(WidgetKind k) {
    return (k >= 0 && k < WIDGETK_COUNT) ? g_kinds[k].name : "";
}
const char *widgetstyle_kind_selector(WidgetKind k) {
    return (k >= 0 && k < WIDGETK_COUNT) ? g_kinds[k].sel : "";
}
FestKind widgetstyle_inherit_kind(WidgetKind k) {
    return (k >= 0 && k < WIDGETK_COUNT) ? g_kinds[k].inherit : FESTK_COUNT;
}

static const char *const g_block_ids[WIDGET_ORDER_COUNT] = {
    "solar", "lunar", "tibetan", "fest", "todo", "quote"
};
static const char *const g_block_names[WIDGET_ORDER_COUNT] = {
    "公历", "农历", "藏历", "节日", "待办事项", "提示语"
};

#define WIDGET_DEFAULT_OPACITY 0.94
#define WIDGET_DEFAULT_WIDTH_MIN 140
#define WIDGET_DEFAULT_WIDTH_MAX 720
#define WIDGET_WIDTH_MIN_LIMIT 80
#define WIDGET_WIDTH_MAX_LIMIT 4000

static void clamp_width_limits(int *mn, int *mx) {
    if (!mn || !mx) return;
    if (*mn < WIDGET_WIDTH_MIN_LIMIT) *mn = WIDGET_WIDTH_MIN_LIMIT;
    if (*mx > WIDGET_WIDTH_MAX_LIMIT) *mx = WIDGET_WIDTH_MAX_LIMIT;
    if (*mx < *mn) {
        /* 非法/颠倒时收拢成合法区间而不是拒绝保存 */
        if (*mn > WIDGET_WIDTH_MAX_LIMIT) *mn = WIDGET_WIDTH_MAX_LIMIT;
        *mx = *mn;
    }
}

struct WidgetStyleModel {
    char *path;
    FestStyle rules[WIDGETK_COUNT];
    gboolean has[WIDGETK_COUNT];
    double opacity;
    int order[WIDGET_ORDER_COUNT];
    WidgetWidthMode width_mode;
    int width_min;
    int width_max;
    gint64 mtime;
};

static gint64 file_mtime(const char *path) {
    return luntib_file_mtime(path);
}

char *widgetstyle_default_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, "widgetstyle.json", NULL);
    g_free(dir);
    return p;
}

const char *widgetstyle_path(WidgetStyleModel *ws) {
    return ws ? ws->path : "";
}

static void style_from_json(const Json *node, FestStyle *out) {
    memset(out, 0, sizeof(*out));
    if (!node) return;
    const char *fn = json_get_str(node, "font");
    if (fn[0]) snprintf(out->font, sizeof(out->font), "%s", fn);
    int sz = json_get_int(node, "size");
    if (sz > 0 && sz <= 96) out->size = sz;
    const char *cl = json_get_str(node, "color");
    if (feststyle_valid_color(cl))
        snprintf(out->color, sizeof(out->color), "%s", cl);
}

static void default_order(int out[WIDGET_ORDER_COUNT]) {
    for (int i = 0; i < WIDGET_ORDER_COUNT; i++) out[i] = i;
}

/* 把 JSON 里的 order 数组规整成 0..5 的一个排列：去重 + 补齐缺省模块 */
static void parse_order(const Json *node, int out[WIDGET_ORDER_COUNT]) {
    default_order(out);
    if (!node) return;
    int res[WIDGET_ORDER_COUNT];
    gboolean used[WIDGET_ORDER_COUNT] = { FALSE };
    int n = 0;
    for (int i = 0; i < json_len(node); i++) {
        const char *id = json_get_str(json_at(node, i), "");
        for (int b = 0; b < WIDGET_ORDER_COUNT; b++) {
            if (strcmp(id, g_block_ids[b]) == 0 && !used[b]) {
                used[b] = TRUE;
                res[n++] = b;
                break;
            }
        }
    }
    for (int b = 0; b < WIDGET_ORDER_COUNT; b++)
        if (!used[b]) res[n++] = b;
    memcpy(out, res, sizeof(res));
}

static void model_load(WidgetStyleModel *ws) {
    memset(ws->rules, 0, sizeof(ws->rules));
    memset(ws->has, 0, sizeof(ws->has));
    ws->opacity = WIDGET_DEFAULT_OPACITY;
    default_order(ws->order);
    ws->width_mode = WIDGET_WIDTH_AUTO;
    ws->width_min = WIDGET_DEFAULT_WIDTH_MIN;
    ws->width_max = WIDGET_DEFAULT_WIDTH_MAX;
    char *txt = NULL;
    if (g_file_get_contents(ws->path, &txt, NULL, NULL) && txt) {
        Json *root = json_parse(txt, NULL, 0);
        if (root) {
            const Json *op = json_get(root, "opacity");
            if (op && json_type(op) == JSON_NUM) {
                double v = json_num_value(op);
                if (v > 1.0) v /= 100.0;    /* 兼容 0~100 百分比写法 */
                if (v < 0.30) v = 0.30;
                if (v > 1.00) v = 1.00;
                ws->opacity = v;
            }
            parse_order(json_get(root, "order"), ws->order);
            const char *wm = json_get_str(root, "width_mode");
            if (strcmp(wm, "fixed") == 0) ws->width_mode = WIDGET_WIDTH_FIXED;
            else ws->width_mode = WIDGET_WIDTH_AUTO;
            if (json_get(root, "width_min"))
                ws->width_min = json_get_int(root, "width_min");
            if (json_get(root, "width_max"))
                ws->width_max = json_get_int(root, "width_max");
            clamp_width_limits(&ws->width_min, &ws->width_max);
            const Json *styles = json_get(root, "styles");
            for (int i = 0; i < json_len(styles); i++) {
                const char *key = json_key_at(styles, i);
                const Json *v = json_value_at(styles, i);
                if (!v) continue;
                for (int k = 0; k < WIDGETK_COUNT; k++) {
                    if (strcmp(key, g_kinds[k].id) == 0) {
                        style_from_json(v, &ws->rules[k]);
                        ws->has[k] = TRUE;
                        break;
                    }
                }
            }
            json_free(root);
        }
        g_free(txt);
    }
    ws->mtime = file_mtime(ws->path);
}

static void model_save(WidgetStyleModel *ws) {
    GString *b = g_string_new(NULL);
    g_string_append_printf(b, "{\"opacity\":%.2f,\"order\":[", ws->opacity);
    for (int i = 0; i < WIDGET_ORDER_COUNT; i++) {
        if (i) g_string_append(b, ",");
        g_string_append_printf(b, "\"%s\"", g_block_ids[ws->order[i]]);
    }
    g_string_append_printf(b, "],\"width_mode\":\"%s\",\"width_min\":%d,\"width_max\":%d,\"styles\":{",
                           ws->width_mode == WIDGET_WIDTH_FIXED ? "fixed" : "auto",
                           ws->width_min, ws->width_max);
    int first = 1;
    for (int k = 0; k < WIDGETK_COUNT; k++) {
        if (!ws->has[k]) continue;
        if (!first) g_string_append(b, ",");
        first = 0;
        char *font = json_escape(ws->rules[k].font[0] ? ws->rules[k].font : "");
        char *color = json_escape(ws->rules[k].color[0] ? ws->rules[k].color : "");
        g_string_append_printf(b, "\"%s\":{\"font\":\"%s\",\"size\":%d,\"color\":\"%s\"}",
                               g_kinds[k].id, font ? font : "",
                               ws->rules[k].size, color ? color : "");
        g_free(font);
        g_free(color);
    }
    g_string_append(b, "}}\n");
    char *dir = g_path_get_dirname(ws->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    g_file_set_contents(ws->path, b->str, (gssize)b->len, NULL);
    g_string_free(b, TRUE);
    ws->mtime = file_mtime(ws->path);
}

WidgetStyleModel *widgetstyle_new(const char *path) {
    WidgetStyleModel *ws = g_new0(WidgetStyleModel, 1);
    ws->path = path ? g_strdup(path) : widgetstyle_default_path();
    char *dir = g_path_get_dirname(ws->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    if (!g_file_test(ws->path, G_FILE_TEST_EXISTS))
        g_file_set_contents(ws->path, "{\"styles\":{}}\n", -1, NULL);
    model_load(ws);
    return ws;
}

void widgetstyle_free(WidgetStyleModel *ws) {
    if (!ws) return;
    g_free(ws->path);
    g_free(ws);
}

gboolean widgetstyle_reload_if_changed(WidgetStyleModel *ws) {
    if (!ws) return FALSE;
    gint64 m = file_mtime(ws->path);
    if (m == ws->mtime) return FALSE;
    model_load(ws);
    return TRUE;
}

const FestStyle *widgetstyle_rule(WidgetStyleModel *ws, WidgetKind k) {
    static const FestStyle empty = { "", 0, "" };
    if (!ws || k < 0 || k >= WIDGETK_COUNT) return &empty;
    widgetstyle_reload_if_changed(ws);
    return &ws->rules[k];
}

gboolean widgetstyle_kind_configured(WidgetStyleModel *ws, WidgetKind k) {
    if (!ws || k < 0 || k >= WIDGETK_COUNT) return FALSE;
    widgetstyle_reload_if_changed(ws);
    return ws->has[k];
}

void widgetstyle_set_rule(WidgetStyleModel *ws, WidgetKind k, const FestStyle *st) {
    if (!ws || k < 0 || k >= WIDGETK_COUNT || !st) return;
    widgetstyle_reload_if_changed(ws);
    snprintf(ws->rules[k].font, sizeof(ws->rules[k].font), "%s", st->font);
    ws->rules[k].size = st->size < 0 ? 0 : (st->size > 96 ? 96 : st->size);
    if (feststyle_valid_color(st->color))
        snprintf(ws->rules[k].color, sizeof(ws->rules[k].color), "%s", st->color);
    else
        ws->rules[k].color[0] = 0;
    ws->has[k] = TRUE;
    model_save(ws);
}

void widgetstyle_reset_rule(WidgetStyleModel *ws, WidgetKind k) {
    if (!ws || k < 0 || k >= WIDGETK_COUNT || !ws->has[k]) return;
    ws->has[k] = FALSE;
    memset(&ws->rules[k], 0, sizeof(ws->rules[k]));
    model_save(ws);
}

void widgetstyle_reset_all(WidgetStyleModel *ws) {
    if (!ws) return;
    memset(ws->rules, 0, sizeof(ws->rules));
    memset(ws->has, 0, sizeof(ws->has));
    model_save(ws);
}

const char *widgetstyle_block_id(int b) {
    return (b >= 0 && b < WIDGET_ORDER_COUNT) ? g_block_ids[b] : "";
}

const char *widgetstyle_block_name(int b) {
    return (b >= 0 && b < WIDGET_ORDER_COUNT) ? g_block_names[b] : "";
}

void widgetstyle_order(WidgetStyleModel *ws, int out[WIDGET_ORDER_COUNT]) {
    if (!out) return;
    if (!ws) { default_order(out); return; }
    widgetstyle_reload_if_changed(ws);
    memcpy(out, ws->order, sizeof(ws->order));
}

void widgetstyle_set_order(WidgetStyleModel *ws, const int *order) {
    if (!ws || !order) return;
    widgetstyle_reload_if_changed(ws);
    gboolean used[WIDGET_ORDER_COUNT] = { FALSE };
    int n = 0;
    for (int i = 0; i < WIDGET_ORDER_COUNT; i++) {
        int b = order[i];
        if (b >= 0 && b < WIDGET_ORDER_COUNT && !used[b]) {
            used[b] = TRUE;
            ws->order[n++] = b;
        }
    }
    for (int b = 0; b < WIDGET_ORDER_COUNT; b++)
        if (!used[b]) ws->order[n++] = b;
    model_save(ws);
}

void widgetstyle_reset_order(WidgetStyleModel *ws) {
    if (!ws) return;
    widgetstyle_reload_if_changed(ws);
    default_order(ws->order);
    model_save(ws);
}

double widgetstyle_opacity(WidgetStyleModel *ws) {
    if (!ws) return WIDGET_DEFAULT_OPACITY;
    widgetstyle_reload_if_changed(ws);
    return ws->opacity;
}

void widgetstyle_set_opacity(WidgetStyleModel *ws, double opacity) {
    if (!ws) return;
    widgetstyle_reload_if_changed(ws);
    if (opacity < 0.30) opacity = 0.30;
    if (opacity > 1.00) opacity = 1.00;
    ws->opacity = opacity;
    model_save(ws);
}

WidgetWidthMode widgetstyle_width_mode(WidgetStyleModel *ws) {
    if (!ws) return WIDGET_WIDTH_AUTO;
    widgetstyle_reload_if_changed(ws);
    return ws->width_mode;
}

void widgetstyle_set_width_mode(WidgetStyleModel *ws, WidgetWidthMode mode) {
    if (!ws) return;
    widgetstyle_reload_if_changed(ws);
    ws->width_mode = (mode == WIDGET_WIDTH_FIXED)
        ? WIDGET_WIDTH_FIXED : WIDGET_WIDTH_AUTO;
    model_save(ws);
}

int widgetstyle_width_min(WidgetStyleModel *ws) {
    if (!ws) return WIDGET_DEFAULT_WIDTH_MIN;
    widgetstyle_reload_if_changed(ws);
    return ws->width_min;
}

int widgetstyle_width_max(WidgetStyleModel *ws) {
    if (!ws) return WIDGET_DEFAULT_WIDTH_MAX;
    widgetstyle_reload_if_changed(ws);
    return ws->width_max;
}

void widgetstyle_set_width_limits(WidgetStyleModel *ws, int min_w, int max_w) {
    if (!ws) return;
    widgetstyle_reload_if_changed(ws);
    clamp_width_limits(&min_w, &max_w);
    ws->width_min = min_w;
    ws->width_max = max_w;
    model_save(ws);
}

char *widgetstyle_make_css(WidgetStyleModel *ws) {
    if (!ws) return g_strdup("");
    widgetstyle_reload_if_changed(ws);
    GString *s = g_string_new(NULL);
    for (int k = 0; k < WIDGETK_COUNT; k++) {
        if (!ws->has[k]) continue;
        const FestStyle *r = &ws->rules[k];
        if (!r->font[0] && r->size <= 0 && !r->color[0]) continue;
        char fam[96] = "";
        if (r->font[0]) feststyle_sanitize_font(r->font, fam, sizeof(fam));
        g_string_append_printf(s, "%s { ", g_kinds[k].sel);
        if (fam[0])
            g_string_append_printf(s, "font-family: '%s', 'Noto Serif CJK SC', serif; ", fam);
        if (r->size > 0)
            g_string_append_printf(s, "font-size: %dpx; ", r->size);
        if (r->color[0]) {
            /* 分隔线用背景色着色，其余组件用文字色 */
            if (k == WIDGETK_SEP)
                g_string_append_printf(s, "background: %s; ", r->color);
            else
                g_string_append_printf(s, "color: %s; ", r->color);
        }
        g_string_append(s, "}\n");
    }
    return g_string_free(s, FALSE);
}
