/* feststyle.c —— 节日文字自定义样式实现（见 feststyle.h） */
#include "feststyle.h"
#include "json.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FestStyleModel {
    char *path;
    FestStyle style;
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

/* 与 quotes.c 同款 mtime 查询：用 Gio 避免 struct stat 的 libc 差异 */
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

static void model_from_json(FestStyleModel *fs, const char *txt) {
    memset(&fs->style, 0, sizeof(fs->style));
    if (!txt) return;
    Json *root = json_parse(txt, NULL, 0);
    if (!root) return;

    const char *fn = json_get_str(root, "font");
    if (fn[0]) snprintf(fs->style.font, sizeof(fs->style.font), "%s", fn);
    int sz = json_get_int(root, "size");
    if (sz > 0 && sz <= 96) fs->style.size = sz;
    const char *cl = json_get_str(root, "color");
    if (feststyle_valid_color(cl))
        snprintf(fs->style.color, sizeof(fs->style.color), "%s", cl);

    json_free(root);
}

static void model_save(FestStyleModel *fs) {
    char *font = json_escape(fs->style.font[0] ? fs->style.font : "");
    char *color = json_escape(fs->style.color[0] ? fs->style.color : "");
    GString *b = g_string_new(NULL);
    g_string_append_printf(b,
        "{\"font\":\"%s\",\"size\":%d,\"color\":\"%s\"}\n",
        font ? font : "", fs->style.size, color ? color : "");
    g_file_set_contents(fs->path, b->str, (gssize)b->len, NULL);
    g_string_free(b, TRUE);
    g_free(font);
    g_free(color);
    fs->mtime = file_mtime(fs->path);
}

static void model_reload(FestStyleModel *fs) {
    char *txt = NULL;
    if (g_file_get_contents(fs->path, &txt, NULL, NULL) && txt) {
        model_from_json(fs, txt);
        g_free(txt);
    } else {
        memset(&fs->style, 0, sizeof(fs->style));
    }
    fs->mtime = file_mtime(fs->path);
}

FestStyleModel *feststyle_new(const char *path) {
    FestStyleModel *fs = g_new0(FestStyleModel, 1);
    fs->path = g_strdup(path ? path : feststyle_default_path());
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
