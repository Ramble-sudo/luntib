/* panelview.c —— XFCE Panel 插件显示配置（见 panelview.h）
 * 读用 json.h 解析，写手工序列化；与 todoview 同样的 mtime 重载模式。
 */
#include "panelview.h"
#include "iconstyle.h"
#include "json.h"
#include "filemtime.h"
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct PanelViewModel {
    char *path;
    PanelViewCfg cfg;
    gint64 mtime;
    char *text;        /* 上次载入/保存的原文，mtime 精度不足时兜底比对内容 */
};

static const char *item_ids[PANELVIEW_ITEM_COUNT] = {
    "solar", "lunar", "tibetan",
    "fest_lunar", "fest_tibetan", "jieqi",
    "fest_han", "fest_hanfast", "fest_tibspecial",
    "fest_solar", "custom", "upcoming",
    "quote", "todo", "todo_count", "todo_due", "memo"
};

static const char *item_names[PANELVIEW_ITEM_COUNT] = {
    "公历（月日 + 星期）",
    "农历（月日）",
    "藏历（月日）",
    "农历传统节日",
    "藏历传统节日",
    "二十四节气",
    "汉传佛教节日",
    "汉传每月斋日",
    "藏传佛教殊胜日",
    "公历节日与假期",
    "生日 / 纪念日",
    "临近节日",
    "提示语",
    "今日待办事项",
    "待办数量",
    "待办期限",
    "备忘录"
};

/* 「显示内容与顺序」页的说明：把三项待办、备忘录与浮窗相应区的分工讲清楚 */
static const char *todo_tips[3] = {
    "今天该做的待办事项标题，多条用「、」连接（只列未完成项；完整清单在桌面浮窗/主界面）",
    "今日未完成待办事项的条数",
    "每条今日未完成待办事项的截止时间/倒计时，按「标题：期限」成对显示"
};

/* 分组：0=日期，1=节日，2=其他 */
static const int item_groups[PANELVIEW_ITEM_COUNT] = {
    0, 0, 0,
    1, 1, 1, 1, 1, 1, 1, 1, 1,
    2, 2, 2, 2, 2
};

/* 对应 feststyle 的类别下标（FESTK_*），用于取该组件的语义色。
 * 与 feststyle.h 的枚举保持一致，避免依赖顺序漂移用显式初始化。
 * 备忘录沿用「浮窗提示语」类别色，不新增第 14 类字体颜色设置。 */
#include "feststyle.h"
static const int item_festkind[PANELVIEW_ITEM_COUNT] = {
    FESTK_SOLAR, FESTK_LUNAR, FESTK_TIBETAN,
    FESTK_FEST_LUNAR, FESTK_FEST_TIBETAN, FESTK_JIEQI,
    FESTK_FEST_HAN, FESTK_FEST_HANFAST, FESTK_FEST_TIBSPECIAL,
    FESTK_FEST_SOLAR, FESTK_FEST_LUNAR, FESTK_FEST_LUNAR,
    FESTK_QUOTE,
    FESTK_TODO_DAILY, FESTK_TODO_DAILY, FESTK_TODO_DAILY,
    FESTK_QUOTE
};

/* 图标类别：绝大多数组件与语义类别一致；三个待办显示项各有专属徽记，
 * 否则属性页与 Panel 上会出现三个一模一样的「对勾」，无法区分；
 * 备忘录用便签纸页徽记，颜色沿用 item_festkind（提示语类别色）。 */
static const int item_iconkind[PANELVIEW_ITEM_COUNT] = {
    FESTK_SOLAR, FESTK_LUNAR, FESTK_TIBETAN,
    FESTK_FEST_LUNAR, FESTK_FEST_TIBETAN, FESTK_JIEQI,
    FESTK_FEST_HAN, FESTK_FEST_HANFAST, FESTK_FEST_TIBSPECIAL,
    FESTK_FEST_SOLAR, FESTK_FEST_LUNAR, FESTK_FEST_LUNAR,
    FESTK_QUOTE,
    FESTK_TODO_DAILY, ICONK_TODO_COUNT, ICONK_TODO_DUE,
    ICONK_MEMO
};

/* 默认勾选的组件：日期三历 + 主要节日 + 提示语与待办标题；
 * 备忘录默认不勾选，避免老配置升级后面板凭空多出一项。 */
static const int item_default_show[PANELVIEW_ITEM_COUNT] = {
    1, 1, 1,
    1, 1, 1, 1, 0, 1, 1,
    1, 1,
    1, 1, 0, 0, 0
};

const char *panelview_item_id(int i) {
    return (i >= 0 && i < PANELVIEW_ITEM_COUNT) ? item_ids[i] : "";
}

const char *panelview_item_name(int i) {
    return (i >= 0 && i < PANELVIEW_ITEM_COUNT) ? item_names[i] : "";
}

int panelview_item_group(int i) {
    return (i >= 0 && i < PANELVIEW_ITEM_COUNT) ? item_groups[i] : -1;
}

int panelview_item_festkind(int i) {
    return (i >= 0 && i < PANELVIEW_ITEM_COUNT) ? item_festkind[i] : FESTK_COUNT;
}

int panelview_item_iconkind(int i) {
    return (i >= 0 && i < PANELVIEW_ITEM_COUNT) ? item_iconkind[i] : FESTK_COUNT;
}

const char *panelview_item_tip(int i) {
    if (i >= PANELVIEW_TODO && i <= PANELVIEW_TODO_DUE)
        return todo_tips[i - PANELVIEW_TODO];
    if (i == PANELVIEW_MEMO)
        return "最近改动的备忘录名称（只显示标题，不展示正文；完整清单在桌面浮窗/主界面）";
    return NULL;
}

int panelview_item_from_id(const char *id) {
    if (!id) return -1;
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        if (strcmp(id, item_ids[i]) == 0) return i;
    return -1;
}

void panelview_cfg_defaults(PanelViewCfg *c) {
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++) {
        c->show[i] = item_default_show[i];
        c->item_icon[i] = 1;
    }
    g_snprintf(c->sep, sizeof(c->sep), "  ·  ");
    c->scroll = TRUE;
    c->always_scroll = FALSE;
    c->pause_hover = TRUE;
    c->interval_ms = 60;
    c->step_px = 2;
    c->marquee_speed = 4;
    c->refresh_sec = 60;
    c->font_size = 0;
    c->click_action = 0;
    c->lines = 1;
    c->animate = TRUE;
    c->box_width = 0;
    c->show_icon = TRUE;
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++) c->order[i] = i;
}

gboolean panelview_cfg_move(PanelViewCfg *c, int item, int delta) {
    if (!c || item < 0 || item >= PANELVIEW_ITEM_COUNT) return FALSE;
    int pos = -1;
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        if (c->order[i] == item) { pos = i; break; }
    int nxt = pos + delta;
    if (pos < 0 || nxt < 0 || nxt >= PANELVIEW_ITEM_COUNT) return FALSE;
    int t = c->order[pos];
    c->order[pos] = c->order[nxt];
    c->order[nxt] = t;
    return TRUE;
}

char *panelview_default_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, "panelview.json", NULL);
    g_free(dir);
    return p;
}

gboolean panelview_valid_color(const char *color) {
    if (!color || color[0] != '#' || strlen(color) != 7) return FALSE;
    for (int i = 1; i < 7; i++)
        if (!g_ascii_isxdigit(color[i])) return FALSE;
    return TRUE;
}

static void cfg_load(PanelViewModel *pv) {
    panelview_cfg_defaults(&pv->cfg);
    char *txt = NULL;
    if (!g_file_get_contents(pv->path, &txt, NULL, NULL) || !txt) {
        g_free(txt);
        g_free(pv->text);
        pv->text = NULL;
        pv->mtime = luntib_file_mtime(pv->path);
        return;
    }
    g_free(pv->text);
    pv->text = g_strdup(txt);
    Json *root = json_parse(txt, NULL, 0);
    if (root) {
        const char *v;
        v = json_get_str(root, "sep");
        if (v && v[0]) g_snprintf(pv->cfg.sep, sizeof(pv->cfg.sep), "%s", v);
        if (json_get(root, "scroll"))
            pv->cfg.scroll = json_get_bool(root, "scroll") ? 1 : 0;
        if (json_get(root, "always_scroll"))
            pv->cfg.always_scroll = json_get_bool(root, "always_scroll") ? 1 : 0;
        if (json_get(root, "pause_hover"))
            pv->cfg.pause_hover = json_get_bool(root, "pause_hover") ? 1 : 0;
        if (json_get(root, "interval_ms")) {
            int n = json_get_int(root, "interval_ms");
            if (n >= 30 && n <= 500) pv->cfg.interval_ms = n;
        }
        if (json_get(root, "step_px")) {
            int n = json_get_int(root, "step_px");
            if (n >= 1 && n <= 6) pv->cfg.step_px = n;
        }
        if (json_get(root, "marquee_speed")) {
            double n = json_get_num(root, "marquee_speed");
            if (n >= 0.1 && n <= 20) pv->cfg.marquee_speed = n;
        }
        if (json_get(root, "refresh_sec")) {
            int n = json_get_int(root, "refresh_sec");
            if (n >= 10 && n <= 3600) pv->cfg.refresh_sec = n;
        }
        if (json_get(root, "font_size")) {
            int n = json_get_int(root, "font_size");
            if (n == 0 || (n >= 8 && n <= 24)) pv->cfg.font_size = n;
        }
        v = json_get_str(root, "font");
        if (v && v[0]) g_snprintf(pv->cfg.font, sizeof(pv->cfg.font), "%s", v);
        v = json_get_str(root, "color");
        if (panelview_valid_color(v))
            g_snprintf(pv->cfg.color, sizeof(pv->cfg.color), "%s", v);
        if (json_get(root, "click_action")) {
            int n = json_get_int(root, "click_action");
            if (n == 0 || n == 1) pv->cfg.click_action = n;
        }
        if (json_get(root, "lines")) {
            int n = json_get_int(root, "lines");
            if (n >= 1 && n <= 3) pv->cfg.lines = n;
        }
        if (json_get(root, "animate"))
            pv->cfg.animate = json_get_bool(root, "animate") ? 1 : 0;
        if (json_get(root, "box_width")) {
            int n = json_get_int(root, "box_width");
            if (n == 0 || (n >= 20 && n <= 1200)) pv->cfg.box_width = n;
        }
        if (json_get(root, "show_icon"))
            pv->cfg.show_icon = json_get_bool(root, "show_icon") ? 1 : 0;
        const Json *show = json_get(root, "show");
        if (show) {
            for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
                if (json_get(show, item_ids[i]))
                    pv->cfg.show[i] = json_get_bool(show, item_ids[i]) ? 1 : 0;
        }
        const Json *iico = json_get(root, "item_icon");
        if (iico) {
            for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
                if (json_get(iico, item_ids[i]))
                    pv->cfg.item_icon[i] = json_get_bool(iico, item_ids[i]) ? 1 : 0;
        }
        /* order：组件 id 的排列；允许旧版较短的排列（如 16 项升级到 17 项），
         * 校验已存在项合法且不重复后，把新增项按默认顺序追加到末尾，
         * 以保留用户原有排列而不是整表重置为默认。非法 id / 重复项仍回退默认。 */
        const Json *ord = json_get(root, "order");
        if (ord && json_len(ord) > 0) {
            int tmp[PANELVIEW_ITEM_COUNT];
            int seen[PANELVIEW_ITEM_COUNT];
            memset(seen, 0, sizeof(seen));
            gboolean ok = TRUE;
            int k = 0;
            for (int i = 0; i < json_len(ord); i++) {
                if (k >= PANELVIEW_ITEM_COUNT) { ok = FALSE; break; }
                int id = panelview_item_from_id(json_str_value(json_at(ord, i)));
                if (id < 0 || seen[id]) { ok = FALSE; break; }
                seen[id] = 1;
                tmp[k++] = id;
            }
            if (ok) {
                for (int id = 0; id < PANELVIEW_ITEM_COUNT && k < PANELVIEW_ITEM_COUNT; id++)
                    if (!seen[id]) tmp[k++] = id;
                memcpy(pv->cfg.order, tmp, sizeof(tmp));
            }
        }
        json_free(root);
    }
    g_free(txt);
    pv->mtime = luntib_file_mtime(pv->path);
}

static void cfg_save(PanelViewModel *pv) {
    PanelViewCfg *c = &pv->cfg;
    GString *b = g_string_new(NULL);
    g_string_append_printf(b,
        "{\n  \"show\": {\n");
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        g_string_append_printf(b, "    \"%s\": %d%s\n", item_ids[i],
                               c->show[i] ? 1 : 0,
                               i + 1 < PANELVIEW_ITEM_COUNT ? "," : "");
    g_string_append(b, "  },\n  \"item_icon\": {\n");
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        g_string_append_printf(b, "    \"%s\": %d%s\n", item_ids[i],
                               c->item_icon[i] ? 1 : 0,
                               i + 1 < PANELVIEW_ITEM_COUNT ? "," : "");
    char *sep_esc = json_escape(c->sep);
    char *font_esc = json_escape(c->font);
    g_string_append_printf(b,
        "  },\n"
        "  \"sep\": \"%s\",\n"
        "  \"scroll\": %s,\n"
        "  \"always_scroll\": %s,\n"
        "  \"pause_hover\": %s,\n"
        "  \"interval_ms\": %d,\n"
        "  \"step_px\": %d,\n"
        "  \"marquee_speed\": %g,\n"
        "  \"refresh_sec\": %d,\n"
        "  \"font_size\": %d,\n"
        "  \"font\": \"%s\",\n"
        "  \"color\": \"%s\",\n"
        "  \"click_action\": %d,\n"
        "  \"lines\": %d,\n"
        "  \"animate\": %s,\n"
        "  \"box_width\": %d,\n"
        "  \"show_icon\": %s,\n"
        "  \"order\": [",
        sep_esc ? sep_esc : "",
        c->scroll ? "true" : "false",
        c->always_scroll ? "true" : "false",
        c->pause_hover ? "true" : "false",
        c->interval_ms, c->step_px, c->marquee_speed, c->refresh_sec,
        c->font_size, font_esc ? font_esc : "",
        c->color, c->click_action, c->lines,
        c->animate ? "true" : "false", c->box_width,
        c->show_icon ? "true" : "false");
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        g_string_append_printf(b, "%s\"%s\"", i ? ", " : "",
                               panelview_item_id(c->order[i]));
    g_string_append(b, "]\n}\n");
    g_free(sep_esc);
    g_free(font_esc);
    g_file_set_contents(pv->path, b->str, (gssize)b->len, NULL);
    g_free(pv->text);
    pv->text = g_strdup(b->str);
    g_string_free(b, TRUE);
    pv->mtime = luntib_file_mtime(pv->path);
}

PanelViewModel *panelview_new(const char *path) {
    PanelViewModel *pv = g_new0(PanelViewModel, 1);
    pv->path = path ? g_strdup(path) : panelview_default_path();
    cfg_load(pv);
    return pv;
}

void panelview_free(PanelViewModel *pv) {
    if (!pv) return;
    g_free(pv->text);
    g_free(pv->path);
    g_free(pv);
}

const PanelViewCfg *panelview_get(PanelViewModel *pv) {
    return pv ? &pv->cfg : NULL;
}

gboolean panelview_reload_if_changed(PanelViewModel *pv) {
    if (!pv) return FALSE;
    gint64 now = luntib_file_mtime(pv->path);
    /* 某些文件系统（overlayfs / 低精度时钟）mtime 粒度可粗到 1 秒，
     * 同一秒内连续写入会导致 mtime 不变而漏检；再比对一次原文内容兜底。 */
    char *cur = NULL;
    gboolean ok = g_file_get_contents(pv->path, &cur, NULL, NULL);
    gboolean content_changed = ok
        ? (g_strcmp0(cur, pv->text) != 0)
        : (pv->text != NULL);
    g_free(cur);
    if (now == pv->mtime && !content_changed) return FALSE;
    cfg_load(pv);
    return TRUE;
}

void panelview_set(PanelViewModel *pv, const PanelViewCfg *cfg) {
    if (!pv || !cfg) return;
    pv->cfg = *cfg;
    /* 数值越界兜底，保证无论从哪个界面写入都安全 */
    if (pv->cfg.interval_ms < 30 || pv->cfg.interval_ms > 500)
        pv->cfg.interval_ms = 60;
    if (pv->cfg.step_px < 1 || pv->cfg.step_px > 6) pv->cfg.step_px = 2;
    if (pv->cfg.marquee_speed < 0.1 || pv->cfg.marquee_speed > 20)
        pv->cfg.marquee_speed = 4;
    if (pv->cfg.refresh_sec < 10 || pv->cfg.refresh_sec > 3600)
        pv->cfg.refresh_sec = 60;
    if (pv->cfg.font_size != 0 && (pv->cfg.font_size < 8 || pv->cfg.font_size > 24))
        pv->cfg.font_size = 0;
    if (pv->cfg.click_action < 0 || pv->cfg.click_action > 1)
        pv->cfg.click_action = 0;
    if (pv->cfg.lines < 1 || pv->cfg.lines > 3) pv->cfg.lines = 1;
    if (pv->cfg.box_width != 0 &&
        (pv->cfg.box_width < 20 || pv->cfg.box_width > 1200))
        pv->cfg.box_width = 0;
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        pv->cfg.item_icon[i] = pv->cfg.item_icon[i] ? 1 : 0;
    if (!panelview_valid_color(pv->cfg.color)) pv->cfg.color[0] = 0;
    /* 校验 order 是完整排列，非法则复位 */
    int seen[PANELVIEW_ITEM_COUNT];
    memset(seen, 0, sizeof(seen));
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++) {
        int v = pv->cfg.order[i];
        if (v < 0 || v >= PANELVIEW_ITEM_COUNT || seen[v]) {
            for (int k = 0; k < PANELVIEW_ITEM_COUNT; k++) pv->cfg.order[k] = k;
            break;
        }
        seen[v] = 1;
    }
    cfg_save(pv);
}

void panelview_reset(PanelViewModel *pv) {
    if (!pv) return;
    panelview_cfg_defaults(&pv->cfg);
    cfg_save(pv);
}

const char *panelview_path(PanelViewModel *pv) {
    return pv ? pv->path : NULL;
}
