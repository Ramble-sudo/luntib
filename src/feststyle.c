/* feststyle.c —— 按类别自定义字体与颜色（见 feststyle.h）
 *
 * 存储格式兼容旧版：顶层 font/size/color 三字段仍在，作为「全局兜底」；
 * 新增的 styles 对象按类别 id 存各自的覆盖。旧配置读进来后行为不变，
 * 新界面写 styles 后即按类别生效。
 */
#include "feststyle.h"
#include "json.h"
#include "filemtime.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 与 theme.c 的语义色保持一致；主题相关的公历/农历/提示语用 ink 标记，
 * 实际取主题的 ink / ink2 / ink3。sel 是该类文字控件的选择器列表。 */
typedef struct {
    const char *id;
    const char *name;
    const char *sel;
    const char *color;   /* 默认语义色（ink 非空时为 NULL） */
    const char *ink;     /* "ink" / "ink2" / "ink3"：随主题变化 */
} KindInfo;

static const KindInfo g_kinds[FESTK_COUNT] = {
    { "solar", "公历",
      "#cellday, #wsolar, #dbig, #dwday, #dtodaysolar", NULL, "ink" },
    { "lunar", "农历",
      "#celllunar, #wlunar, #dlunar, #dlunaryear", NULL, "ink2" },
    { "tibetan", "藏历",
      "#celltib, #wtibetan, #dtib", "#2f5d84", NULL },
    { "festlunar", "农历传统节日",
      "#cellfest.flunar, #dfest.flunar, #wfest.flunar", "#a97a1f", NULL },
    { "festtibetan", "藏历传统节日",
      "#cellfest.ftibetan, #dfest.ftibetan, #wfest.ftibetan", "#2f5d84", NULL },
    { "jieqi", "二十四节气",
      "#celljieqi, #wjieqi, #dfest.jieqi, #djieqi", "#4c7256", NULL },
    { "festhan", "汉传佛教节日",
      "#cellfest.fhan, #dfest.fhan, #wfest.fhan", "#7a4a8a", NULL },
    { "festhanfast", "汉传佛教每月斋日",
      "#cellfest.fhanfast, #dfest.fhanfast, #wfest.fhanfast", "#7a4a8a", NULL },
    { "festtibspecial", "藏传佛教殊胜日",
      "#cellfest.ftibspecial, #dfest.ftibspecial, #wfest.ftibspecial", "#2f5d84", NULL },
    { "festsolar", "公历节日与假期",
      "#cellfest.fsolar, #dfest.fsolar, #wfest.fsolar", "#b0523c", NULL },
    { "tododaily", "单日待办事项",
      "#celltodo.daily, #celltodo-full.daily, button#wtodotitle, #dtodotitle.daily, "
      "#wtododue", "#2f2b26", NULL },
    { "todolong", "长期待办事项",
      "#celltodo.long, #celltodo-full.long, button#wtodotitle-long, #dtodotitle.long",
      "#2f5d84", NULL },
    { "todorecur", "循环待办事项",
      "#celltodo.recur, #celltodo-full.recur, button#wtodotitle-recur, #dtodotitle.recur",
      "#7a4a86", NULL },
    { "quote", "浮窗提示语",
      "#wquote", NULL, "ink3" },
};

const char *feststyle_kind_id(FestKind k) {
    return (k >= 0 && k < FESTK_COUNT) ? g_kinds[k].id : "";
}
const char *feststyle_kind_name(FestKind k) {
    return (k >= 0 && k < FESTK_COUNT) ? g_kinds[k].name : "";
}
const char *feststyle_kind_default_color(FestKind k) {
    return (k >= 0 && k < FESTK_COUNT && g_kinds[k].color) ? g_kinds[k].color : "#2f2b26";
}
const char *feststyle_kind_selector(FestKind k) {
    return (k >= 0 && k < FESTK_COUNT) ? g_kinds[k].sel : "";
}
FestKind feststyle_kind_by_id(const char *id) {
    if (!id) return FESTK_COUNT;
    for (int i = 0; i < FESTK_COUNT; i++)
        if (strcmp(g_kinds[i].id, id) == 0) return (FestKind)i;
    return FESTK_COUNT;
}

struct FestStyleModel {
    char *path;
    FestStyle style;                 /* 全局兜底（旧三字段） */
    FestStyle rules[FESTK_COUNT];   /* 各类别自定义 */
    gboolean has[FESTK_COUNT];      /* styles 里是否显式写了字体/字号/颜色 */
    gboolean hidden[FESTK_COUNT];   /* 类别显示开关：TRUE=隐藏（visible:false） */
    gint64 mtime;
};

static const char *DEFAULT_JSON =
    "{\"font\":\"\",\"size\":0,\"color\":\"\"}\n";

char *feststyle_default_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, "feststyle.json", NULL);
    g_free(dir);
    return p;
}

const char *feststyle_path(FestStyleModel *fs) {
    return fs ? fs->path : "";
}

static gint64 file_mtime(const char *path) {
    return luntib_file_mtime(path);
}

gboolean feststyle_valid_color(const char *color) {
    if (!color || color[0] != '#') return FALSE;
    if (strlen(color) != 7) return FALSE;
    for (int i = 1; i < 7; i++) {
        char c = color[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) return FALSE;
    }
    return TRUE;
}

void feststyle_sanitize_font(const char *font, char *out, size_t n) {
    memset(out, 0, n);
    if (!font || n < 2) return;
    size_t k = 0;
    for (const char *p = font; *p && k + 1 < n; p++) {
        if (*p == '\'' || *p == '"' || *p == ';' || *p == '{' ||
            *p == '}' || *p == ',' || (unsigned char)*p < 0x20) continue;
        out[k++] = *p;
    }
    out[k] = 0;
    char *s = out;
    while (*s == ' ') s++;
    memmove(out, s, strlen(s) + 1);
    size_t l = strlen(out);
    while (l && out[l - 1] == ' ') out[--l] = 0;
}

/* 从单个 JSON 对象节点读 font/size/color 到 FestStyle */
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

static void model_from_json(FestStyleModel *fs, const char *txt) {
    memset(&fs->style, 0, sizeof(fs->style));
    memset(fs->rules, 0, sizeof(fs->rules));
    memset(fs->has, 0, sizeof(fs->has));
    memset(fs->hidden, 0, sizeof(fs->hidden));
    if (!txt) return;
    Json *root = json_parse(txt, NULL, 0);
    if (!root) return;

    style_from_json(root, &fs->style);
    const Json *styles = json_get(root, "styles");
    for (int i = 0; i < json_len(styles); i++) {
        const char *key = json_key_at(styles, i);
        const Json *v = json_value_at(styles, i);
        FestKind k = feststyle_kind_by_id(key);
        if (k >= FESTK_COUNT || !v) continue;
        style_from_json(v, &fs->rules[k]);
        fs->has[k] = TRUE;
        /* visible 可独立存在（只隐藏类别而不改字体/颜色） */
        if (json_get(v, "visible"))
            fs->hidden[k] = json_get_bool(v, "visible") ? FALSE : TRUE;
    }
    json_free(root);
}

static void append_rule_json(GString *b, const FestStyle *st, gboolean hidden) {
    char *font = json_escape(st->font[0] ? st->font : "");
    char *color = json_escape(st->color[0] ? st->color : "");
    g_string_append_printf(b, "{\"font\":\"%s\",\"size\":%d,\"color\":\"%s\"",
                           font ? font : "", st->size, color ? color : "");
    if (hidden) g_string_append(b, ",\"visible\":false");
    g_string_append(b, "}");
    g_free(font);
    g_free(color);
}

static void model_save(FestStyleModel *fs) {
    GString *b = g_string_new(NULL);
    char *font = json_escape(fs->style.font[0] ? fs->style.font : "");
    char *color = json_escape(fs->style.color[0] ? fs->style.color : "");
    g_string_append_printf(b, "{\"font\":\"%s\",\"size\":%d,\"color\":\"%s\"",
                           font ? font : "", fs->style.size, color ? color : "");
    g_free(font);
    g_free(color);
    int n = 0;
    for (int i = 0; i < FESTK_COUNT; i++) if (fs->has[i] || fs->hidden[i]) n++;
    if (n) {
        g_string_append(b, ",\"styles\":{");
        int first = 1;
        for (int i = 0; i < FESTK_COUNT; i++) {
            if (!fs->has[i] && !fs->hidden[i]) continue;
            if (!first) g_string_append(b, ",");
            first = 0;
            g_string_append_printf(b, "\"%s\":", g_kinds[i].id);
            append_rule_json(b, &fs->rules[i], fs->hidden[i]);
        }
        g_string_append(b, "}");
    }
    g_string_append(b, "}\n");
    g_file_set_contents(fs->path, b->str, (gssize)b->len, NULL);
    g_string_free(b, TRUE);
    fs->mtime = file_mtime(fs->path);
}

static void model_reload(FestStyleModel *fs) {
    char *txt = NULL;
    if (g_file_get_contents(fs->path, &txt, NULL, NULL) && txt) {
        model_from_json(fs, txt);
        g_free(txt);
    } else {
        memset(&fs->style, 0, sizeof(fs->style));
        memset(fs->rules, 0, sizeof(fs->rules));
        memset(fs->has, 0, sizeof(fs->has));
        memset(fs->hidden, 0, sizeof(fs->hidden));
    }
    fs->mtime = file_mtime(fs->path);
}

FestStyleModel *feststyle_new(const char *path) {
    FestStyleModel *fs = g_new0(FestStyleModel, 1);
    fs->path = path ? g_strdup(path) : feststyle_default_path();
    char *dir = g_path_get_dirname(fs->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    if (!g_file_test(fs->path, G_FILE_TEST_EXISTS))
        g_file_set_contents(fs->path, DEFAULT_JSON, -1, NULL);
    model_reload(fs);
    return fs;
}

void feststyle_free(FestStyleModel *fs) {
    if (!fs) return;
    g_free(fs->path);
    g_free(fs);
}

const FestStyle *feststyle_get(FestStyleModel *fs) {
    if (!fs) return NULL;
    feststyle_reload_if_changed(fs);
    return &fs->style;
}

gboolean feststyle_reload_if_changed(FestStyleModel *fs) {
    if (!fs) return FALSE;
    gint64 m = file_mtime(fs->path);
    if (m == fs->mtime) return FALSE;
    model_reload(fs);
    return TRUE;
}

void feststyle_set(FestStyleModel *fs, const FestStyle *style) {
    if (!fs || !style) return;
    snprintf(fs->style.font, sizeof(fs->style.font), "%s", style->font);
    fs->style.size = style->size < 0 ? 0 : (style->size > 96 ? 96 : style->size);
    if (feststyle_valid_color(style->color))
        snprintf(fs->style.color, sizeof(fs->style.color), "%s", style->color);
    else
        fs->style.color[0] = 0;
    model_save(fs);
}

void feststyle_reset(FestStyleModel *fs) {
    if (!fs) return;
    memset(&fs->style, 0, sizeof(fs->style));
    model_save(fs);
}

/* ---- 类别样式 ---- */
const FestStyle *feststyle_rule(FestStyleModel *fs, FestKind k) {
    static const FestStyle empty = { "", 0, "" };
    if (!fs || k < 0 || k >= FESTK_COUNT) return &empty;
    feststyle_reload_if_changed(fs);
    /* 类别未单独配置时回退到全局三字段（兼容旧配置） */
    return fs->has[k] ? &fs->rules[k] : &fs->style;
}

void feststyle_set_rule(FestStyleModel *fs, FestKind k, const FestStyle *style) {
    if (!fs || k < 0 || k >= FESTK_COUNT || !style) return;
    snprintf(fs->rules[k].font, sizeof(fs->rules[k].font), "%s", style->font);
    fs->rules[k].size = style->size < 0 ? 0 : (style->size > 96 ? 96 : style->size);
    if (feststyle_valid_color(style->color))
        snprintf(fs->rules[k].color, sizeof(fs->rules[k].color), "%s", style->color);
    else
        fs->rules[k].color[0] = 0;
    fs->has[k] = TRUE;
    model_save(fs);
}

void feststyle_reset_rule(FestStyleModel *fs, FestKind k) {
    if (!fs || k < 0 || k >= FESTK_COUNT || (!fs->has[k] && !fs->hidden[k])) return;
    fs->has[k] = FALSE;
    fs->hidden[k] = FALSE;
    memset(&fs->rules[k], 0, sizeof(fs->rules[k]));
    model_save(fs);
}

void feststyle_reset_all(FestStyleModel *fs) {
    if (!fs) return;
    memset(&fs->style, 0, sizeof(fs->style));
    memset(fs->rules, 0, sizeof(fs->rules));
    memset(fs->has, 0, sizeof(fs->has));
    memset(fs->hidden, 0, sizeof(fs->hidden));
    model_save(fs);
}

gboolean feststyle_kind_visible(FestStyleModel *fs, FestKind k) {
    if (!fs || k < 0 || k >= FESTK_COUNT) return TRUE;
    feststyle_reload_if_changed(fs);
    return !fs->hidden[k];
}

void feststyle_set_kind_visible(FestStyleModel *fs, FestKind k, gboolean visible) {
    if (!fs || k < 0 || k >= FESTK_COUNT) return;
    feststyle_reload_if_changed(fs);
    gboolean hidden = visible ? FALSE : TRUE;
    if (fs->hidden[k] == hidden) return;
    fs->hidden[k] = hidden;
    model_save(fs);
}

gboolean feststyle_kind_configured(FestStyleModel *fs, FestKind k) {
    if (!fs || k < 0 || k >= FESTK_COUNT) return FALSE;
    feststyle_reload_if_changed(fs);
    return fs->has[k] || fs->hidden[k];
}

const char *feststyle_kind_color(FestStyleModel *fs, FestKind k, const Theme *t) {
    if (k < 0 || k >= FESTK_COUNT) return "#2f2b26";
    const FestStyle *r = feststyle_rule(fs, k);
    if (r && r->color[0]) return r->color;
    const char *ink = g_kinds[k].ink;
    if (ink && t) {
        if (strcmp(ink, "ink2") == 0) return t->ink2;
        if (strcmp(ink, "ink3") == 0) return t->ink3;
        return t->ink;
    }
    return g_kinds[k].color ? g_kinds[k].color : "#2f2b26";
}

char *feststyle_make_css(FestStyleModel *fs, const Theme *t) {
    if (!t) t = theme_default();
    GString *s = g_string_new(NULL);

    /* 旧格式全局三字段：仍作用于所有「节日类」文字（含浮窗旧控件名），
     * 保证旧配置行为不变；新格式按类别写的规则选择器更具体，优先于它。 */
    const FestStyle *g = fs ? feststyle_get(fs) : NULL;
    if (g && (g->font[0] || g->size > 0 || g->color[0])) {
        char fam[96] = "";
        if (g->font[0]) feststyle_sanitize_font(g->font, fam, sizeof(fam));
        g_string_append(s, "#cellfest, #dfest, #wfest, #wfestnear { ");
        if (fam[0])
            g_string_append_printf(s, "font-family: '%s','Noto Serif CJK SC',serif; ", fam);
        if (g->size > 0) g_string_append_printf(s, "font-size: %dpx; ", g->size);
        if (g->color[0]) g_string_append_printf(s, "color: %s; ", g->color);
        g_string_append(s, "}\n");
    }

    for (int i = 0; i < FESTK_COUNT; i++) {
        const FestStyle *r = feststyle_rule(fs, (FestKind)i);
        char fam[96] = "";
        if (r && r->font[0]) feststyle_sanitize_font(r->font, fam, sizeof(fam));
        g_string_append_printf(s, "%s { ", g_kinds[i].sel);
        if (fam[0])
            g_string_append_printf(s, "font-family: '%s','Noto Serif CJK SC',serif; ", fam);
        if (r && r->size > 0)
            g_string_append_printf(s, "font-size: %dpx; ", r->size);
        /* 节日类没有单独配色时，若旧格式全局色存在就让全局规则生效
         * （本规则选择器更具体，不写 color 才不会被它盖掉）。 */
        gboolean is_fest_kind = (i >= FESTK_FEST_LUNAR && i <= FESTK_FEST_SOLAR);
        gboolean has_custom = r && r->color[0];
        gboolean use_global = g && g->color[0] && is_fest_kind && !has_custom;
        if (!use_global)
            g_string_append_printf(s, "color: %s; ",
                                   feststyle_kind_color(fs, (FestKind)i, t));
        g_string_append(s, "}\n");
    }
    return g_string_free(s, FALSE);
}
