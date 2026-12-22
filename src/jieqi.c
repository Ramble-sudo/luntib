/* jieqi.c —— 二十四节气独立配置实现（见 jieqi.h） */
#include "jieqi.h"
#include "json.h"
#include "filemtime.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct JieqiModel {
    char *path;
    JieqiCfg cfg;
    gint64 mtime;
};

static const char *DEFAULT_JSON =
    "{\"show\":true,\"remind\":false,\"remindTime\":\"08:00\",\"color\":\"\"}\n";

char *jieqi_default_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, "jieqi.json", NULL);
    g_free(dir);
    return p;
}

const char *jieqi_path(JieqiModel *m) {
    return m ? m->path : "";
}

gboolean jieqi_valid_color(const char *color) {
    if (!color || !color[0]) return TRUE;   /* 空串 = 沿用默认 */
    if (color[0] != '#' || strlen(color) != 7) return FALSE;
    for (int i = 1; i < 7; i++) {
        char c = color[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) return FALSE;
    }
    return TRUE;
}

gboolean jieqi_valid_time(const char *s) {
    if (!s) return FALSE;
    int h = 0, m = 0;
    if (sscanf(s, "%d:%d", &h, &m) != 2) return FALSE;
    return h >= 0 && h <= 23 && m >= 0 && m <= 59 &&
           strlen(s) == 5 && s[2] == ':';
}

static void cfg_default(JieqiCfg *c) {
    memset(c, 0, sizeof(*c));
    c->show = TRUE;
    c->remind = FALSE;
    snprintf(c->remind_time, sizeof(c->remind_time), "%s", JIEQI_DEFAULT_TIME);
    c->color[0] = 0;
}

static void model_from_json(JieqiModel *m, const char *txt) {
    cfg_default(&m->cfg);
    if (!txt) return;
    Json *root = json_parse(txt, NULL, 0);
    if (!root) return;
    const Json *sh = json_get(root, "show");
    if (sh) m->cfg.show = json_bool_value(sh);
    const Json *re = json_get(root, "remind");
    if (re) m->cfg.remind = json_bool_value(re);
    const char *tm = json_get_str(root, "remindTime");
    if (jieqi_valid_time(tm))
        snprintf(m->cfg.remind_time, sizeof(m->cfg.remind_time), "%s", tm);
    const char *cl = json_get_str(root, "color");
    if (jieqi_valid_color(cl) && cl[0])
        snprintf(m->cfg.color, sizeof(m->cfg.color), "%s", cl);
    json_free(root);
}

static void model_save(JieqiModel *m) {
    char *cl = json_escape(m->cfg.color[0] ? m->cfg.color : "");
    char *tm = json_escape(m->cfg.remind_time[0] ? m->cfg.remind_time : JIEQI_DEFAULT_TIME);
    GString *b = g_string_new(NULL);
    g_string_append_printf(b,
        "{\"show\":%s,\"remind\":%s,\"remindTime\":\"%s\",\"color\":\"%s\"}\n",
        m->cfg.show ? "true" : "false",
        m->cfg.remind ? "true" : "false",
        tm ? tm : JIEQI_DEFAULT_TIME,
        cl ? cl : "");
    g_file_set_contents(m->path, b->str, (gssize)b->len, NULL);
    g_string_free(b, TRUE);
    g_free(cl);
    g_free(tm);
    m->mtime = luntib_file_mtime(m->path);
}

static void model_reload(JieqiModel *m) {
    char *txt = NULL;
    if (g_file_get_contents(m->path, &txt, NULL, NULL) && txt) {
        model_from_json(m, txt);
        g_free(txt);
    } else {
        cfg_default(&m->cfg);
    }
    m->mtime = luntib_file_mtime(m->path);
}

JieqiModel *jieqi_new(const char *path) {
    JieqiModel *m = g_new0(JieqiModel, 1);
    m->path = path ? g_strdup(path) : jieqi_default_path();
    cfg_default(&m->cfg);
    if (!g_file_test(m->path, G_FILE_TEST_EXISTS)) {
        gchar *dir = g_path_get_dirname(m->path);
        g_mkdir_with_parents(dir, 0700);
        g_free(dir);
        g_file_set_contents(m->path, DEFAULT_JSON, -1, NULL);
    }
    model_reload(m);
    return m;
}

void jieqi_free(JieqiModel *m) {
    if (!m) return;
    g_free(m->path);
    g_free(m);
}

const JieqiCfg *jieqi_get(JieqiModel *m) {
    if (!m) return NULL;
    gint64 mt = luntib_file_mtime(m->path);
    if (mt != m->mtime) model_reload(m);
    return &m->cfg;
}

void jieqi_set(JieqiModel *m, const JieqiCfg *cfg) {
    if (!m || !cfg) return;
    m->cfg.show = !!cfg->show;
    m->cfg.remind = !!cfg->remind;
    if (jieqi_valid_time(cfg->remind_time))
        snprintf(m->cfg.remind_time, sizeof(m->cfg.remind_time), "%s", cfg->remind_time);
    else
        snprintf(m->cfg.remind_time, sizeof(m->cfg.remind_time), "%s", JIEQI_DEFAULT_TIME);
    if (jieqi_valid_color(cfg->color) && cfg->color[0])
        snprintf(m->cfg.color, sizeof(m->cfg.color), "%s", cfg->color);
    else
        m->cfg.color[0] = 0;
    model_save(m);
}

void jieqi_reset(JieqiModel *m) {
    if (!m) return;
    cfg_default(&m->cfg);
    model_save(m);
}
