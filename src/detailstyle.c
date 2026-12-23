/* detailstyle.c —— 「当日详情」独立字体与字号（见 detailstyle.h）
 *
 * 与 feststyle / widgetstyle 一致：按 mtime 感知外部改动，单独存一份
 * detailstyle.json，样式只落在 #detail / #daydetail 正文区。
 */
#include "detailstyle.h"
#include "feststyle.h"
#include "json.h"
#include "filemtime.h"
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* theme.c 中详情正文各级文字的默认字号；自定义基准字号后按同一比例缩放 */
#define DETAIL_BASE_SIZE 14.5

struct DetailStyleModel {
    char *path;
    char font[64];
    int size;          /* 0 = 默认 */
    gint64 mtime;
};

static gint64 file_mtime(const char *path) {
    return luntib_file_mtime(path);
}

char *detailstyle_default_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, "detailstyle.json", NULL);
    g_free(dir);
    return p;
}

const char *detailstyle_path(DetailStyleModel *ds) {
    return ds ? ds->path : "";
}

static void model_load(DetailStyleModel *ds) {
    ds->font[0] = 0;
    ds->size = 0;
    char *txt = NULL;
    if (g_file_get_contents(ds->path, &txt, NULL, NULL) && txt) {
        Json *root = json_parse(txt, NULL, 0);
        if (root) {
            const char *fn = json_get_str(root, "font");
            if (fn && fn[0]) feststyle_sanitize_font(fn, ds->font, sizeof(ds->font));
            int sz = json_get_int(root, "size");
            if (sz >= 8 && sz <= 48) ds->size = sz;
            json_free(root);
        }
        g_free(txt);
    }
    ds->mtime = file_mtime(ds->path);
}

static void model_save(DetailStyleModel *ds) {
    char *font = json_escape(ds->font);
    GString *b = g_string_new(NULL);
    g_string_append_printf(b, "{\"font\":\"%s\",\"size\":%d}\n",
                           font ? font : "", ds->size);
    g_free(font);
    char *dir = g_path_get_dirname(ds->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    g_file_set_contents(ds->path, b->str, (gssize)b->len, NULL);
    g_string_free(b, TRUE);
    ds->mtime = file_mtime(ds->path);
}

DetailStyleModel *detailstyle_new(const char *path) {
    DetailStyleModel *ds = g_new0(DetailStyleModel, 1);
    ds->path = path ? g_strdup(path) : detailstyle_default_path();
    char *dir = g_path_get_dirname(ds->path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    if (!g_file_test(ds->path, G_FILE_TEST_EXISTS))
        g_file_set_contents(ds->path, "{\"font\":\"\",\"size\":0}\n", -1, NULL);
    model_load(ds);
    return ds;
}

void detailstyle_free(DetailStyleModel *ds) {
    if (!ds) return;
    g_free(ds->path);
    g_free(ds);
}

gboolean detailstyle_reload_if_changed(DetailStyleModel *ds) {
    if (!ds) return FALSE;
    gint64 m = file_mtime(ds->path);
    if (m == ds->mtime) return FALSE;
    model_load(ds);
    return TRUE;
}

const char *detailstyle_font(DetailStyleModel *ds) {
    if (!ds) return "";
    detailstyle_reload_if_changed(ds);
    return ds->font;
}

int detailstyle_size(DetailStyleModel *ds) {
    if (!ds) return 0;
    detailstyle_reload_if_changed(ds);
    return ds->size;
}

double detailstyle_scale(DetailStyleModel *ds) {
    int sz = detailstyle_size(ds);
    return sz > 0 ? (double)sz / DETAIL_BASE_SIZE : 1.0;
}

gboolean detailstyle_configured(DetailStyleModel *ds) {
    return detailstyle_font(ds)[0] || detailstyle_size(ds) > 0;
}

void detailstyle_set(DetailStyleModel *ds, const char *font, int size) {
    if (!ds) return;
    detailstyle_reload_if_changed(ds);
    feststyle_sanitize_font(font ? font : "", ds->font, sizeof(ds->font));
    ds->size = (size >= 8 && size <= 48) ? size : 0;
    model_save(ds);
}

void detailstyle_reset(DetailStyleModel *ds) {
    if (!ds) return;
    ds->font[0] = 0;
    ds->size = 0;
    model_save(ds);
}

char *detailstyle_make_css(DetailStyleModel *ds) {
    if (!ds) return g_strdup("");
    detailstyle_reload_if_changed(ds);
    if (!ds->font[0] && ds->size <= 0) return g_strdup("");

    GString *s = g_string_new(NULL);
    /* 仅当用户显式设了字体时输出 font-family；留空沿用主题默认，
     * 避免把带引号的默认字体族再嵌一层引号造成 CSS 解析错误。 */
    if (ds->font[0])
        g_string_append_printf(s, "#detail label, #daydetail label, #detailtitle { "
                                  "font-family: '%s', 'Noto Serif CJK SC', serif; }\n",
                               ds->font);

    if (ds->size > 0) {
        double k = (double)ds->size / DETAIL_BASE_SIZE;
        /* 各级文字等比缩放，保持标题/正文/小字的层次 */
        static const struct { const char *sel; double base; } lv[] = {
            { "#detail label, #daydetail label", DETAIL_BASE_SIZE },
            { "#detailtitle", 16.0 },
            { "#dbig", 19.0 },
            { "#dkey, #dwday, #dup, #dtoday, #dwarn", 13.0 },
            { "#dsection, #dloading", 12.5 },
            { "#dfest", 13.5 },
            { "#dfestintro", 12.0 },
            { "#dtodaysolar", 14.5 }
        };
        for (guint i = 0; i < G_N_ELEMENTS(lv); i++)
            g_string_append_printf(s, "%s { font-size: %.1fpx; }\n",
                                   lv[i].sel, lv[i].base * k);
    }
    return g_string_free(s, FALSE);
}
