/* panel-plugin.c —— 藏汉双历 XFCE Panel 插件
 *
 * 展示与配置方式严格参照 xfce4-weather-plugin 的 scrollbox（weather-scrollbox.c）：
 *   · 勾选的每一项内容各自成为一条独立标签，按 order 顺序在滚动框里
 *     「上下替换」显示：与天气插件相同的 FADE_SLEEP → FADE_OUT → swap → FADE_IN
 *     状态机，旧标签向上移出、新标签自下方移入（animate=false 时整条瞬间替换）。
 *     绝不做水平跑马灯：文字完整显示、不横向移动，超宽按省略号截断，保证看清。
 *   · 与天气插件一样，悬停 tooltip 里给出全部条目，方便一次看全。
 *   · 右键菜单：XFCE 标准「属性」（configure-plugin）、「打开主界面」、
 *     「桌面浮窗」/「面板挂靠」单选切换，以及带版本号的「关于面板插件」。
 *
 * 数据从 engine_panel_json() / quotes / todos / memos 直接读取 ~/.config/luntib/，
 * 与常驻主程序共享同一套配置；点击通过 D-Bus org.luntib.Luntib 唤醒主程序
 * 或让浮窗紧贴 Panel 打开（主程序未运行时回退到命令行启动）。
 *
 * 右键「属性…」可勾选组件、调顺序/滚动/字号/颜色，配置保存到
 * ~/.config/luntib/panelview.json，主程序「设置 → Panel 插件」也能改。
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* dladdr / Dl_info：用于「关于」里显示实际加载的 .so 路径 */
#endif
#include <libxfce4panel/libxfce4panel.h>
#include <gtk/gtk.h>
#include "engine.h"
#include "json.h"
#include "quotes.h"
#include "todo.h"
#include "memo.h"
#include "feststyle.h"
#include "jieqi.h"
#include "todoview.h"
#include "theme.h"
#include "panelview.h"
#include "panelviewdlg.h"
#include "iconstyle.h"
#include "tibfont.h"
#include "version.h"

#include <string.h>
#include <stdio.h>
#include <math.h>
#include <dlfcn.h>

/* 嵌入二进制的版本串：strings libluntib-panel.so | grep 1.11 可直接核查
 * 当前被 XFCE 加载的插件版本（用户级/系统级覆盖时尤其有用）。 */
const char *luntib_panel_version = LUNTIB_VERSION;

typedef struct {
    char *markup;              /* 单条独立标签的 Pango markup */
    char *plain;               /* 纯文本，供 tooltip 用 */
    char color[32];            /* 该条的生效颜色 */
    int item_id;               /* PANELVIEW_*，决定图标类别 */
    GdkPixbuf *icon;           /* 类别小图标（show_icon 开启时） */
    int icon_w, icon_h;        /* 图标尺寸 */
    PangoLayout *layout;       /* 按当前字号/字体构造的布局 */
    int w, h;                  /* 布局像素尺寸 */
    int ink_top, ink_h;        /* 真实 ink 竖直范围（藏文上方元音可为负 ink_top） */
    int ink_span;              /* 完整 ink 竖直跨度，用于面板内垂直居中不裁切 */
    gboolean has_tibetan;      /* 含藏文字符，需要专用字体保证上方元音正确 */
    int nat_w;                 /* 文字自然宽度（未省略） */
    gboolean marquee;          /* 超出显示框长度，需条内从右往左走马灯 */
} PanelItem;

static void panel_item_measure(PanelItem *it) {
    if (!it || !it->layout) return;
    pango_layout_get_pixel_size(it->layout, &it->w, &it->h);
    it->ink_span = tibfont_ink_span(it->layout, &it->ink_top, &it->ink_h);
}

typedef struct {
    XfcePanelPlugin *plugin;
    GtkWidget *ebox;
    GtkWidget *da;
    GtkWidget *cfg_dlg;        /* 属性对话框（懒创建，销毁时清空） */
    Engine *engine;
    FestStyleModel *fest;
    JieqiModel *jieqi;
    TodoViewModel *tv;
    Quotes *quotes;
    TodoStore *todos;
    MemoStore *memos;
    PanelViewModel *pv;

    GPtrArray *items;          /* PanelItem*，按 cfg->order 排列的独立标签 */
    char *tip;                 /* 全部条目的纯文本（换行分隔） */
    /* weather scrollbox 状态机（上下替换，非水平跑马灯） */
    gint active;               /* 当前顶部可见标签下标 */
    gint phase;                /* 0=SLEEP 1=TRANSITION（上下替换） */
    gint frac;                 /* 当前替换进度千分比 0..1000 */
    gint64 phase_since;        /* 当前阶段起始单调时间(us) */
    gdouble marquee;           /* 单条超宽时的条内走马灯水平偏移(px，支持亚像素慢速) */
    gint64 marquee_full_since; /* 走马灯滚到「内容已显示全」的时刻(us)，据此计停留 */
    gboolean refresh_pending;  /* 到点的内容刷新挂起，等走马灯显示全再执行 */
    gboolean hovered;
    gboolean vertical;
    guint tick_id;
    guint tick_count;
    gint64 last_refresh;
    gint box_len;              /* 当前显示框沿文字方向长度（apply_cfg 计算） */

    /* 右键菜单的浮窗方式单选项 */
    GtkWidget *mi_desktop;
    GtkWidget *mi_panel;
} PanelCtx;

static void apply_cfg(PanelCtx *c);
static gboolean on_tick(gpointer data);
static void rebuild_content(PanelCtx *c);
static void sync_mode_menu(PanelCtx *c);

/* ---------- 工具 ---------- */

/* 从 engine_panel_json 的节日节点推断 FestKind（与 iconstyle.c 一致） */
static FestKind fest_kind_of(const Json *f) {
    const char *cat = json_get_str(f, "category");
    const char *cal = json_get_str(f, "calendar");
    if (cat[0]) {
        if (strcmp(cat, "jieqi") == 0)      return FESTK_JIEQI;
        if (strcmp(cat, "han") == 0)        return FESTK_FEST_HAN;
        if (strcmp(cat, "hanfast") == 0)    return FESTK_FEST_HANFAST;
        if (strcmp(cat, "tibspecial") == 0) return FESTK_FEST_TIBSPECIAL;
        if (strcmp(cat, "solar") == 0)      return FESTK_FEST_SOLAR;
    }
    if (strcmp(cal, "tibetan") == 0) return FESTK_FEST_TIBETAN;
    if (strcmp(cal, "jieqi") == 0)   return FESTK_JIEQI;
    if (strcmp(cal, "solar") == 0)   return FESTK_FEST_SOLAR;
    return FESTK_FEST_LUNAR;
}

static gboolean fest_is_custom(const Json *f) {
    const char *tp = json_get_str(f, "type");
    const char *ic = json_get_str(f, "icon");
    return strcmp(tp, "birthday") == 0 || strcmp(tp, "memorial") == 0 ||
           strcmp(ic, "birthday") == 0 || strcmp(ic, "memorial") == 0;
}

/* 组件对应的语义颜色（沿用 feststyle.json 类别色，与浮窗一致） */
static const char *item_color(PanelCtx *c, int item) {
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (cfg && cfg->color[0]) return cfg->color;
    const Theme *t = theme_by_id(theme_saved_id());
    int fk = panelview_item_festkind(item);
    const char *col = feststyle_kind_color(c->fest, fk, t);
    if (fk == FESTK_JIEQI) {
        const FestStyle *r = feststyle_rule(c->fest, FESTK_JIEQI);
        const JieqiCfg *jc = jieqi_get(c->jieqi);
        if (jc && jc->color[0] && (!r || !r->color[0])) return jc->color;
    }
    return col;
}

static void panel_item_free(gpointer p) {
    PanelItem *it = p;
    if (!it) return;
    g_free(it->markup);
    g_free(it->plain);
    if (it->icon) g_object_unref(it->icon);
    if (it->layout) g_object_unref(it->layout);
    g_free(it);
}

/* 组装滚动条目：每个勾选组件生成一条独立标签，按 cfg->order 排列 */
static void rebuild_content(PanelCtx *c) {
    /* 定时刷新/配置热重载都会走到这里。若内容没变，必须保留轮换与走马灯
     * 进度，否则默认 60s 的刷新会把正在滚动的长提示语拨回起点、把 active
     * 拨回第一项，看起来就像「才显示一部分就切换了」。 */
    char *old_tip = c->tip ? g_strdup(c->tip) : NULL;
    gint old_active = c->active;
    gint old_phase = c->phase, old_frac = c->frac;
    gint64 old_since = c->phase_since;
    gint64 old_full_since = c->marquee_full_since;
    gdouble old_marquee = c->marquee;
    if (c->items) g_ptr_array_free(c->items, TRUE);
    c->items = NULL;
    g_free(c->tip);
    c->tip = NULL;

    /* 若外部改了 panelview.json，先重载配置；字号/顺序与定时器在 apply_cfg 里按新值重建 */
    panelview_reload_if_changed(c->pv);

    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg) return;
#define SHOW(i) (cfg->show[(i)] ? 1 : 0)

    char *text = engine_panel_json(c->engine);
    Json *root = json_parse(text ? text : "{}", NULL, 0);
    if (!text) text = g_strdup("{}");

    /* 先按组件下标生成文本，再按 order 决定滚动框中的显示顺序 */
    char *slot[PANELVIEW_ITEM_COUNT];
    memset(slot, 0, sizeof(slot));
#define SET_SLOT(item, txt) do { \
    if (SHOW(item)) { \
        const char *_t = (txt); \
        if (_t && _t[0]) slot[(item)] = g_strdup(_t); \
    } \
} while (0)

    /* 1. 公历（月日 + 星期）：把 "YYYY年M月D日" 缩成 "M月D日"，Panel 上更紧凑 */
    if (SHOW(PANELVIEW_SOLAR)) {
        const char *solar = json_get_str(root, "solar");
        const char *md = strstr(solar, "年");
        const char *wd = json_get_str(root, "weekday");
        char buf[96];
        /* "年" 是 3 字节 UTF-8，跳过整个字符而不是只跳 1 字节 */
        if (md && md[3]) snprintf(buf, sizeof(buf), "%s  %s", md + 3, wd);
        else snprintf(buf, sizeof(buf), "%s  %s", solar, wd);
        SET_SLOT(PANELVIEW_SOLAR, buf);
    }
    char buf_lunar[96] = "", buf_tib[96] = "";
    const char *ld = json_get_str(root, "lunarDay");
    const char *td = json_get_str(root, "tibetanDay");
    if (ld[0]) snprintf(buf_lunar, sizeof(buf_lunar), "农历 %s", ld);
    if (td[0]) snprintf(buf_tib, sizeof(buf_tib), "藏历 %s", td);
    SET_SLOT(PANELVIEW_LUNAR, buf_lunar);
    SET_SLOT(PANELVIEW_TIBETAN, buf_tib);

    /* 2. 今日节日：按类别归入对应组件 */
    char buf_fest[8][256];
    int len_fest[8];
    memset(buf_fest, 0, sizeof(buf_fest));
    memset(len_fest, 0, sizeof(len_fest));
    gboolean any_today = FALSE;
    const Json *tf = json_get(root, "todayFestivals");
    int tf_n = json_len(tf);
    for (int i = 0; i < tf_n; i++) {
        const Json *f = json_at(tf, i);
        if (!f) continue;
        const char *name = json_get_str(f, "name");
        if (!name[0]) continue;
        any_today = TRUE;
        int item = PANELVIEW_FEST_LUNAR;
        if (fest_is_custom(f)) item = PANELVIEW_CUSTOM;
        else {
            switch (fest_kind_of(f)) {
            case FESTK_FEST_TIBETAN:    item = PANELVIEW_FEST_TIBETAN; break;
            case FESTK_JIEQI:           item = PANELVIEW_JIEQI; break;
            case FESTK_FEST_HAN:        item = PANELVIEW_FEST_HAN; break;
            case FESTK_FEST_HANFAST:    item = PANELVIEW_FEST_HANFAST; break;
            case FESTK_FEST_TIBSPECIAL: item = PANELVIEW_FEST_TIBSPECIAL; break;
            case FESTK_FEST_SOLAR:      item = PANELVIEW_FEST_SOLAR; break;
            default:                    item = PANELVIEW_FEST_LUNAR; break;
            }
        }
        /* 节日类别总开关与主程序「显示与历法」保持一致（生日/纪念日除外） */
        if (item != PANELVIEW_CUSTOM &&
            !feststyle_kind_visible(c->fest, (FestKind)panelview_item_festkind(item)))
            continue;
        int idx = item - PANELVIEW_FEST_LUNAR;
        if (idx >= 0 && idx < 8) {
            if (len_fest[idx] > 0)
                g_strlcat(buf_fest[idx], "、", sizeof(buf_fest[idx]));
            g_strlcat(buf_fest[idx], name, sizeof(buf_fest[idx]));
            len_fest[idx] = strlen(buf_fest[idx]);
        }
    }
    /* 节气：引擎已按 jieqi.json 过滤，这里再做一次开关兼容 */
    const char *jq = json_get_str(root, "jieQi");
    const JieqiCfg *jc = jieqi_get(c->jieqi);
    if (jq[0] && (!jc || jc->show) &&
        feststyle_kind_visible(c->fest, FESTK_JIEQI)) {
        char *dst = buf_fest[PANELVIEW_JIEQI - PANELVIEW_FEST_LUNAR];
        if (dst[0]) g_strlcat(dst, "、", sizeof(buf_fest[0]));
        g_strlcat(dst, jq, sizeof(buf_fest[0]));
    }
    for (int i = PANELVIEW_FEST_LUNAR; i <= PANELVIEW_CUSTOM; i++)
        SET_SLOT(i, buf_fest[i - PANELVIEW_FEST_LUNAR]);

    /* 3. 临近节日（当天无节日时显示最近一个） */
    if (SHOW(PANELVIEW_UPCOMING) && !any_today) {
        const Json *up = json_get(root, "upcoming");
        int n = json_len(up);
        for (int i = 0; i < n; i++) {
            const Json *f = json_at(up, i);
            if (!f) continue;
            const char *name = json_get_str(f, "name");
            if (!name[0]) continue;
            int days = json_get_int(f, "days");
            char nx[256];
            if (days == 0)       snprintf(nx, sizeof(nx), "%s（今天）", name);
            else if (days == 1)  snprintf(nx, sizeof(nx), "%s（明天）", name);
            else if (days > 1)   snprintf(nx, sizeof(nx), "%s（%d天后）", name, days);
            else                 snprintf(nx, sizeof(nx), "%s", name);
            SET_SLOT(PANELVIEW_UPCOMING, nx);
            break;
        }
    }

    /* 4. 提示语：正文与出处/作者拼在同一条内（规则 A：仍只绘制一份文字，
     * 绝不另起一条单独显示出处/作者，否则会出现「提示语显示两次」）。 */
    if (SHOW(PANELVIEW_QUOTE) && c->quotes) {
        quotes_reload_if_changed(c->quotes);
        char *src = NULL, *aut = NULL;
        char *q = quotes_pick_ex(c->quotes, &src, &aut);
        GString *full = g_string_new(q ? q : "");
        if (src && src[0]) {
            if (full->len) g_string_append(full, "  ");
            g_string_append_printf(full, "《%s》", src);
        }
        if (aut && aut[0]) {
            if (full->len) g_string_append(full, "  ");
            g_string_append_printf(full, "—— %s", aut);
        }
        char one[1024];
        todo_oneline(full->str, one, sizeof(one));
        SET_SLOT(PANELVIEW_QUOTE, one);
        g_string_free(full, TRUE);
        g_free(src);
        g_free(aut);
        g_free(q);
    }

    /* 5. 今日待办：标题 / 数量 / 限期 */
    if (SHOW(PANELVIEW_TODO) || SHOW(PANELVIEW_TODO_COUNT) || SHOW(PANELVIEW_TODO_DUE)) {
        if (c->todos) todo_reload_if_changed(c->todos);
        char *cal = engine_cal_json(c->engine, NULL);
        char today[16];
        todo_date_today(today, sizeof(today));
        GPtrArray *arr = c->todos
            ? todo_list_for_date_full(c->todos, today, FALSE, cal)
            : g_ptr_array_new();
        /* 标题串与期限串各用 GString 累积：只在真正有内容时才加顿号，
         * 期限按「标题：期限」成对，避免出现一串认不出对应哪条的孤立期限
         * 或「、、」这类空分隔符。 */
        GString *ts = g_string_new(NULL), *ds = g_string_new(NULL);
        for (guint i = 0; i < arr->len; i++) {
            const TodoItem *it = g_ptr_array_index(arr, i);
            if (!it->title[0]) continue;
            if (ts->len) g_string_append(ts, "、");
            g_string_append(ts, it->title);
            if (SHOW(PANELVIEW_TODO_DUE)) {
                char *d = todo_deadline_text(it, 0, 0);
                if (d && d[0]) {
                    if (ds->len) g_string_append(ds, "、");
                    g_string_append_printf(ds, "%s：%s", it->title, d);
                }
                g_free(d);
            }
        }
        char *titles = g_string_free(ts, FALSE);
        char *dues = g_string_free(ds, FALSE);
        SET_SLOT(PANELVIEW_TODO, titles);
        if (SHOW(PANELVIEW_TODO_COUNT) && arr->len > 0) {
            char cnt[32];
            snprintf(cnt, sizeof(cnt), "待办 %u 项", arr->len);
            SET_SLOT(PANELVIEW_TODO_COUNT, cnt);
        }
        SET_SLOT(PANELVIEW_TODO_DUE, dues);
        g_free(titles);
        g_free(dues);
        g_ptr_array_free(arr, TRUE);
        free(cal);
    }

    /* 6. 最近改动的备忘录名称（与浮窗一致按 updated 倒序，只取标题不展示正文） */
    if (SHOW(PANELVIEW_MEMO) && c->memos) {
        memo_reload_if_changed(c->memos);
        MemoFilter f;
        memset(&f, 0, sizeof(f));
        f.sort = MEMO_SORT_UPDATED;
        int n = 0;
        int *idx = memo_sorted_indices(c->memos, &f, &n);
        if (idx && n > 0) {
            const MemoItem *m = memo_get(c->memos, idx[0]);
            if (m && m->title[0]) SET_SLOT(PANELVIEW_MEMO, m->title);
        }
        g_free(idx);
    }
#undef SET_SLOT

    /* 按 order 把非空的 slot 依次建成独立条目 */
    c->items = g_ptr_array_new_with_free_func(panel_item_free);
    GString *tip = g_string_new(NULL);
    for (int k = 0; k < PANELVIEW_ITEM_COUNT; k++) {
        int item = cfg->order[k];
        if (item < 0 || item >= PANELVIEW_ITEM_COUNT || !slot[item]) continue;
        PanelItem *it = g_new0(PanelItem, 1);
        it->item_id = item;
        char *esc = g_markup_escape_text(slot[item], -1);
        const char *col = item_color(c, item);
        it->markup = g_strdup_printf("<span foreground=\"%s\">%s</span>",
                                     col ? col : "#ffffff", esc);
        it->plain = g_strdup(slot[item]);
        g_snprintf(it->color, sizeof(it->color), "%s", col ? col : "");
        g_free(esc);
        g_ptr_array_add(c->items, it);
        if (tip->len) g_string_append(tip, "\n");
        g_string_append(tip, slot[item]);
    }
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++) g_free(slot[i]);

    /* 若一项都没勾，显示软件名，避免空面板 */
    if (c->items->len == 0) {
        PanelItem *it = g_new0(PanelItem, 1);
        it->item_id = PANELVIEW_SOLAR;
        const char *col = item_color(c, PANELVIEW_SOLAR);
        it->markup = g_strdup_printf("<span foreground=\"%s\">藏汉双历</span>",
                                     col ? col : "#ffffff");
        it->plain = g_strdup("藏汉双历");
        g_ptr_array_add(c->items, it);
        g_string_append(tip, "藏汉双历");
    }
    c->tip = g_string_free(tip, FALSE);
    gboolean changed = g_strcmp0(old_tip, c->tip) != 0;
    g_free(old_tip);
    if (!changed && c->items) {
        c->active = CLAMP(old_active, 0, (gint)c->items->len - 1);
        c->phase = old_phase;
        c->frac = old_frac;
        c->phase_since = old_since;
        c->marquee = old_marquee;
        c->marquee_full_since = old_full_since;
    } else {
        c->active = 0; c->phase = 0; c->frac = 0;
        c->marquee = 0; c->marquee_full_since = 0;
        c->phase_since = g_get_monotonic_time();
    }
    if (root) json_free(root);
    g_free(text);

    gtk_widget_set_tooltip_text(c->ebox, c->tip ? c->tip : "藏汉双历");
    apply_cfg(c);
}

/* 与 xfce4-weather-plugin weather-scrollbox.c 一致的参数 */
#define WEATHER_PAD        3      /* LABEL_PADDING */
#define WEATHER_SPEED_MS   25     /* LABEL_SPEED，动画帧间隔 */

/* 走马灯「滚完」所需位移：只滚动一份文字，从开头滚到末尾刚好进入显示框，
 * 即整条内容都在框里露过一遍，不需要滚到文字完全离开框（不走到头）。
 * travel = 文字自然宽度 - 一屏可见宽度；用实际绘制宽度 along 动态算，
 * 与 on_draw 的裁剪区严格一致。到头后停留设定时长，再切换下一条内容。 */
static gint marquee_travel_of(const PanelItem *it, gint along) {
    gint text_x = WEATHER_PAD + it->icon_w;
    gint clip_w = MAX(1, along - WEATHER_PAD - text_x);
    return MAX(0, it->nat_w - clip_w);
}

/* 为单条设置类别小图标（与文字颜色同源） */
static void panel_item_set_icon(PanelItem *it, gboolean show_icon, gint size) {
    if (it->icon) { g_object_unref(it->icon); it->icon = NULL; }
    it->icon_w = it->icon_h = 0;
    if (!show_icon || size <= 0) return;
    FestKind k = (FestKind)panelview_item_iconkind(it->item_id);
    GdkPixbuf *pb = iconstyle_pixbuf(k, it->color[0] ? it->color : NULL, size);
    if (pb) {
        it->icon = g_object_ref(pb);   /* iconstyle 缓存为借用，需自行增引用 */
        it->icon_w = gdk_pixbuf_get_width(pb);
        it->icon_h = gdk_pixbuf_get_height(pb);
    }
}

/* 按当前配置重建每条的 PangoLayout、类别小图标与定时器。
 * box_width==0 时按最长标签请求宽度并对超长内容加省略号；
 * box_width>0 时按指定长度请求宽度，超长内容在框内从右往左走马灯。
 * lines>1 时逐级缩小字号以保证多行真正同屏显示且不重叠。 */
static void apply_cfg(PanelCtx *c) {
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg || !c->da || !c->items) return;

    gint psize = xfce_panel_plugin_get_size(c->plugin);
    /* 尽量贴合面板实际厚度：此前固定减去 4px 留白，使藏文上方元音与
     * 下伸笔画更容易被上下裁切；少减一点可完整容纳默认字号藏文。 */
    gint thick = CLAMP(psize - 1, 12, 34);
    gint rows = CLAMP(cfg->lines, 1, 3);
    gint row_budget = MAX(6, thick / rows);
    /* 字体尽量大：自动字号从「单行预算 + 2」起（上限 22px），随后按所有条目
     * 的真实 ink 高度逐级收敛到不超过 row_budget 的最大可用字号；因为
     * draw_row_uv 按真实 ink 上下对称居中，只要 ink_span <= row_budget，
     * 藏文上方元音与下方元音/下加字都能完整显示，不会再被裁切。 */
    gint font_px = cfg->font_size > 0 ? cfg->font_size
                                      : CLAMP(row_budget + 2, 9, 22);
    gint icon_size = cfg->show_icon
        ? CLAMP(MIN(font_px + 2, row_budget - 1), 8, 16) : 0;

    PangoContext *pc = gtk_widget_get_pango_context(c->da);
    /* 藏文走专用字体（Jomolhari 等），与主界面/浮窗回退一致；
     * 默认 Sans 回退到 Monlam Sans Serif Bold 时上方元音会错位分离。 */
    const char *tib_font = tibfont_preferred(pc);
    PangoFontDescription *desc =
        pango_font_description_copy(pango_context_get_font_description(pc));
    pango_font_description_set_absolute_size(desc, font_px * PANGO_SCALE);
    if (cfg->font[0]) pango_font_description_set_family(desc, cfg->font);

    gint max_w = 64;
    for (guint i = 0; i < c->items->len; i++) {
        PanelItem *it = g_ptr_array_index(c->items, i);
        if (it->layout) { g_object_unref(it->layout); it->layout = NULL; }
        it->layout = pango_layout_new(pc);
        /* PANGO_WRAP_NONE 自 Pango 1.56 才有；旧版 Pango（如 Debian bookworm
         * 的 1.50）默认宽度 -1 即不换行，保持单行排版 */
#if PANGO_VERSION_CHECK(1, 56, 0)
        pango_layout_set_wrap(it->layout, PANGO_WRAP_NONE);
#endif
        pango_layout_set_font_description(it->layout, desc);
        pango_layout_set_markup(it->layout, it->markup, -1);
        it->has_tibetan = tib_font
            ? tibfont_apply(it->layout, it->plain, tib_font) : FALSE;
        panel_item_measure(it);
        it->nat_w = it->w;
        panel_item_set_icon(it,
            cfg->show_icon && cfg->item_icon[it->item_id], icon_size);
        max_w = MAX(max_w, it->w + (it->icon_w > 0 ? it->icon_w + 3 : 0));
    }

    /* 逐级缩小字号，确保所有条目真实 ink 高度不超过单行预算：
     * 单行时同样收敛，否则藏文下方元音/下加字会越出行底被裁掉；
     * 多行时同时防止行间重叠。统一缩放整条文本，藏文与中文保持同一字号。 */
    for (int guard = 0; font_px > 6 && guard < 20; guard++) {
        gint max_h = 0;
        for (guint i = 0; i < c->items->len; i++) {
            PanelItem *it = g_ptr_array_index(c->items, i);
            max_h = MAX(max_h, MAX(it->ink_span, it->icon_h));
        }
        if (max_h <= row_budget) break;
        font_px--;
        pango_font_description_set_absolute_size(desc, font_px * PANGO_SCALE);
        icon_size = cfg->show_icon
            ? CLAMP(MIN(font_px + 2, row_budget - 1), 8, 16) : 0;
        max_w = 64;
        for (guint i = 0; i < c->items->len; i++) {
            PanelItem *it = g_ptr_array_index(c->items, i);
            pango_layout_set_font_description(it->layout, desc);
            panel_item_measure(it);
            it->nat_w = it->w;
            panel_item_set_icon(it,
                cfg->show_icon && cfg->item_icon[it->item_id], icon_size);
            max_w = MAX(max_w, it->w + (it->icon_w > 0 ? it->icon_w + 3 : 0));
        }
    }

    /* 藏文与中文统一字号，只在上一步真实 ink 高度超出 row_budget 时才整体
     * 缩小，避免为凑预算把藏文单独缩得发虚；draw_row_uv 按真实 ink 上下
     * 对称居中，保证上方元音与下方元音/下加字都不被裁。 */
    pango_font_description_free(desc);

    /* 显示框长度：0=按最长标签自动适配（上限 360px）；>0=固定长度。
     * 同时向 da 与外层 ebox 请求尺寸并触发重新分配，确保 XFCE Panel 真正
     * 按设定长度给插件分配空间（此前只设 da 时面板可能仍沿用旧分配宽度）。 */
    gint want_len = cfg->box_width > 0
        ? CLAMP(cfg->box_width, 20, 1200)
        : CLAMP(max_w + 2 * WEATHER_PAD, 96, 360);
    c->box_len = want_len;
    if (c->vertical) {
        gtk_widget_set_size_request(c->da, thick, want_len);
        gtk_widget_set_size_request(c->ebox, thick, want_len);
    } else {
        gtk_widget_set_size_request(c->da, want_len, thick);
        gtk_widget_set_size_request(c->ebox, want_len, thick);
    }
    gtk_widget_queue_resize(c->ebox);

    /* 显示框沿文字方向的长度用上面已算好的 c->box_len（固定长度即设定值，
     * 自动长度即最长标签），不读 gtk_widget_get_allocated_width()：插件刚
     * 构造、尺寸分配尚未稳定时该值偏小，会把正常条目误判为超宽走马灯，
     * 与 on_draw 中按 c->box_len 裁剪的可见宽度保持一致。 */
    gint along = c->box_len;
    for (guint i = 0; i < c->items->len; i++) {
        PanelItem *it = g_ptr_array_index(c->items, i);
        gint cap = MAX(1, along - 2 * WEATHER_PAD
                           - (it->icon_w > 0 ? it->icon_w + 3 : 0));
        it->marquee = FALSE;
        if (it->nat_w > cap) {
            if (cfg->box_width > 0) {
                /* 固定显示框长度：保留自然宽度，由 draw_row 做从右往左走马灯 */
                pango_layout_set_width(it->layout, -1);
                pango_layout_set_ellipsize(it->layout, PANGO_ELLIPSIZE_NONE);
                it->w = it->nat_w;
                it->marquee = TRUE;
            } else {
                pango_layout_set_width(it->layout, cap * PANGO_SCALE);
                pango_layout_set_ellipsize(it->layout, PANGO_ELLIPSIZE_END);
                panel_item_measure(it);
            }
        }
    }

    sync_mode_menu(c);   /* 主程序设置页改了 click_action 时，右键单选同步 */

    if (c->tick_id) { g_source_remove(c->tick_id); c->tick_id = 0; }
    c->tick_id = g_timeout_add(WEATHER_SPEED_MS, on_tick, c);
    c->last_refresh = g_get_monotonic_time();
    gtk_widget_queue_draw(c->da);
}

/* ---------- 绘制与「上下替换」（对齐 weather-scrollbox.c） ----------
 *
 * 一次显示 1~3 行完整标签（lines），每条停留 3s（关闭动画 6s）后整组沿
 * 面板厚度方向上移一行：旧行移出、新行自下方移入（animate=false 瞬间替换）。
 * 水平面板上即直观的「上下替换」，文字默认水平静止；若设置了 box_width
 * 且某条超出该长度，仅该条在框内从右往左走马灯滚动。
 * 竖直面板整体旋转 -90°，替换方向沿面板宽度，与天气插件一致。
 */

typedef struct {
    gint w, h;          /* drawing area 尺寸 */
    gint along;         /* 文字走向尺寸 */
    gint across;        /* 替换方向（面板厚度）尺寸 */
    gint rows;          /* 同屏可见行数 1~3 */
    gint row_h;         /* 单行高度 */
} WeatherGeom;

static WeatherGeom weather_geom(PanelCtx *c, GtkWidget *da, const PanelViewCfg *cfg) {
    WeatherGeom g = { 0 };
    g.w = gtk_widget_get_allocated_width(da);
    g.h = gtk_widget_get_allocated_height(da);
    g.along = c->vertical ? g.h : g.w;
    g.across = c->vertical ? g.w : g.h;
    g.rows = CLAMP(cfg->lines, 1, 3);
    /* 仅当面板厚度连最小行高都不足时降级；正常严格按 lines 同屏显示 */
    while (g.rows > 1 && g.across / g.rows < 6) g.rows--;
    g.row_h = MAX(1, g.across / g.rows);
    return g;
}

/* 在统一局部坐标 (u=沿文字走向 0..along, v=沿替换方向 0..across) 里画一行 */
static void draw_row_uv(cairo_t *cr, PanelItem *it, gint top, gint row_h,
                        gint along, gdouble marquee) {
    if (!it || !it->layout) return;
    /* 按真实 ink 上下对称居中：藏文上方元音伸出 logical 顶边（ink_top < 0），
     * 下方元音/下加字可伸出底边；用真实 ink 跨度居中（允许余量为负）并把
     * layout 顶边下移 -ink_top，使 ink 顶/底分别落在 top+(row_h-ink_span)/2
     * 与 top+(row_h+ink_span)/2，不再把溢出全堆到行底裁掉下方元音。 */
    gint center = tibfont_ink_center(top, row_h, it->ink_top, it->ink_span);
    gint text_x = WEATHER_PAD + it->icon_w;
    /* 只绘制一份文字：滚到「内容显示全」即停（shift 钳制在 travel），
     * 绝不画第二份，因此框内不可能出现同一段文字两次。
     * 保留浮点偏移，慢速 0.1px/帧时也能逐帧亚像素推进。 */
    gdouble shift = 0.0;
    if (it->marquee) {
        gint travel = marquee_travel_of(it, along);
        shift = CLAMP(marquee, 0.0, (gdouble)travel);
    }

    cairo_save(cr);
    if (it->marquee) {
        /* 裁剪到图标右侧的框内：文字从右往左滚动时不覆盖固定图标 */
        cairo_rectangle(cr, text_x, top,
                        MAX(1, along - WEATHER_PAD - text_x), row_h);
        cairo_clip(cr);
    }
    if (it->icon) {
        gint iy = top + MAX(0, (row_h - it->icon_h) / 2);
        gdk_cairo_set_source_pixbuf(cr, it->icon, WEATHER_PAD, iy);
        cairo_paint(cr);
    }
    cairo_move_to(cr, text_x - shift, center);
    pango_cairo_show_layout(cr, it->layout);
    cairo_restore(cr);
}

/* 画一条完整标签：top 为该行在替换方向上的起始坐标 */
static void draw_row(cairo_t *cr, PanelItem *it, gint top, gint row_h,
                     gboolean vertical, gint along, gdouble marquee) {
    if (vertical) {
        /* 旋转 -90°：局部 u 自下而上、v 向右，与水平面板语义完全一致 */
        cairo_save(cr);
        cairo_translate(cr, 0, along);
        cairo_rotate(cr, -G_PI / 2);
        draw_row_uv(cr, it, top, row_h, along, marquee);
        cairo_restore(cr);
    } else {
        draw_row_uv(cr, it, top, row_h, along, marquee);
    }
}

static gboolean on_draw(GtkWidget *da, cairo_t *cr, gpointer data) {
    PanelCtx *c = data;
    if (!c->items || c->items->len == 0) return FALSE;
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg) return FALSE;

    cairo_save(cr);
    cairo_rectangle(cr, 0, 0,
                    gtk_widget_get_allocated_width(da),
                    gtk_widget_get_allocated_height(da));
    cairo_clip(cr);

    WeatherGeom g = weather_geom(c, da, cfg);
    if (cfg->box_width > 0 && c->box_len > 0)
        g.along = MIN(g.along, c->box_len);
    gint n = (gint)c->items->len;
    gint frac = cfg->scroll ? CLAMP(c->frac, 0, 1000) : 0;
    /* 整组上移 frac*row_h：多画一行供从下方移入，衔接无缝 */
    for (gint r = 0; r <= g.rows; r++) {
        gint pos = r * g.row_h - (frac * g.row_h) / 1000;
        if (pos + g.row_h <= 0 || pos >= g.across) continue;
        PanelItem *it = g_ptr_array_index(c->items, (c->active + r) % n);
        draw_row(cr, it, pos, g.row_h, c->vertical, g.along, c->marquee);
    }
    cairo_restore(cr);
    return FALSE;
}

static gboolean on_tick(gpointer data) {
    PanelCtx *c = data;
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg || !c->items) return TRUE;
    c->tick_count++;
    /* 约每 0.5s 检测一次配置文件变化（主程序设置页改了即时生效） */
    if (c->tick_count % 20 == 0 && panelview_reload_if_changed(c->pv)) {
        rebuild_content(c);
        return TRUE;
    }
    gint64 now = g_get_monotonic_time();
    /* 到点的内容刷新先挂起：等本组走马灯完整跑完一轮再执行，绝不中途打断 */
    if (now - c->last_refresh >= (gint64)cfg->refresh_sec * G_USEC_PER_SEC)
        c->refresh_pending = TRUE;

    gint n = (gint)c->items->len;
    WeatherGeom g = weather_geom(c, c->da, cfg);
    /* 与 on_draw 完全一致地限制可见长度，保证位移判定与绘制裁剪区同步 */
    if (cfg->box_width > 0 && c->box_len > 0)
        g.along = MIN(g.along, c->box_len);
    /* 全部条目已经同屏可见时不轮换，除非勾选了「内容较短时也轮换」 */
    gboolean need_swap = n > 1 && (n > g.rows || cfg->always_scroll);
    gboolean swapping = cfg->scroll && need_swap;
    gboolean paused = cfg->pause_hover && c->hovered;

    /* 当前可见行里若有超宽走马灯条目，取「滚到内容显示全」所需的最大位移。
     * 只滚一份文字，滚到末尾进入框内即停，再按设定时长停留后切换下一条。 */
    gint vis_travel = 0;
    if (c->phase == 0) {
        for (gint r = 0; r < g.rows && r < n; r++) {
            PanelItem *it = g_ptr_array_index(c->items, (c->active + r) % n);
            if (it->marquee)
                vis_travel = MAX(vis_travel, marquee_travel_of(it, g.along));
        }
    }
    gboolean wait_marquee = vis_travel > 0;

    /* 走马灯推进：按速度自右向左滚动一份文字，悬停暂停，速度支持 0.1px/帧
     * 亚像素慢速。滚到 travel 即停（不取模、不循环第二份）。
     * 关键：只有真正滚到「内容显示全」(marquee >= vis_travel) 才记录到达时刻；
     * 未滚完时 marquee_full_since 必须为 0，绝不能让停留计时提前启动。 */
    if (wait_marquee && c->phase == 0) {
        if (c->marquee < (gdouble)vis_travel) {
            c->marquee_full_since = 0;
            if (!paused) {
                c->marquee = MIN((gdouble)vis_travel,
                                 c->marquee + MAX(0.1, cfg->marquee_speed));
                if (c->marquee >= (gdouble)vis_travel)
                    c->marquee_full_since = now;
            }
        } else if (!c->marquee_full_since) {
            c->marquee_full_since = now;
        }
    }
    gtk_widget_queue_draw(c->da);

    /* 挂起的刷新：当前可见组含走马灯条目时等它显示全再刷新；不含则立即刷新。
     * rebuild_content 已改为「内容未变则保留轮换/滚动进度」，双重保险。 */
    if (c->refresh_pending &&
        (!wait_marquee || c->marquee >= (gdouble)vis_travel)) {
        c->refresh_pending = FALSE;
        rebuild_content(c);
        return TRUE;   /* rebuild_content 已重启定时器，终止本次旧源 */
    }

    if (!swapping) {
        c->active = 0; c->frac = 0; c->phase = 0;
        c->phase_since = now;
        return TRUE;
    }
    if (paused) {
        /* 悬停暂停：冻结阶段计时，恢复后从头停留，避免突然跳行 */
        c->phase_since = now;
        if (c->marquee_full_since) c->marquee_full_since = now;
        return TRUE;
    }

    /* 每条停留时长由「滚动间隔」决定：默认 60 -> 3s（与天气插件 LABEL_SLEEP 一致）；
     * 关闭动画时按天气插件 LABEL_SLEEP_LONG 翻倍。 */
    gint64 hold = (gint64)CLAMP(cfg->interval_ms, 30, 500) * 50 * 1000;
    if (!cfg->animate) hold *= 2;
    /* 整体替换过渡时长，步长越大越快（1~6 -> 550..150ms） */
    gint fade_ms = CLAMP(600 - cfg->step_px * 75, 150, 550);
    if (c->phase == 0) {
        /* 有走马灯条目：先把一份内容滚到显示全，再停留「显示时长」后切换；
         * 其余条目仍按「显示时长」轮换。 */
        gboolean ready;
        if (wait_marquee) {
            /* 长提示语严格等「从右到左跑马灯全部显示完」才开始计停留时长，
             * 不受设置的切换时间提前打断；滚完前 marquee_full_since=0 恒不就绪。 */
            ready = c->marquee_full_since > 0 &&
                    (now - c->marquee_full_since >= hold);
        } else {
            ready = (now - c->phase_since >= hold);
            c->marquee_full_since = 0;
        }
        if (ready) {
            c->marquee = 0;
            c->marquee_full_since = 0;
            if (cfg->animate) {
                c->phase = 1;
                c->phase_since = now;
                c->frac = 0;
            } else {
                /* 关闭动画：瞬间上移替换一行（weather 的 FADE_NONE → swap） */
                c->active = (c->active + 1) % n;
                c->frac = 0;
                c->phase_since = now;
            }
        }
    } else {
        gint elapsed = (gint)((now - c->phase_since) / 1000);
        c->frac = CLAMP(elapsed * 1000 / fade_ms, 0, 1000);
        if (c->frac >= 1000) {
            c->active = (c->active + 1) % n;
            c->frac = 0;
            c->phase = 0;
            c->phase_since = now;
            c->marquee = 0;              /* 新一组从起点开始滚动 */
            c->marquee_full_since = 0;
        }
    }
    return TRUE;
}

/* ---------- D-Bus 唤醒主程序（未运行时回退命令行） ---------- */

static gboolean dbus_call(const char *method, GVariant *params) {
    if (params) g_variant_ref_sink(params);   /* 无论连接成功与否都由这里负责释放 */
    GDBusConnection *conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!conn) {
        if (params) g_variant_unref(params);
        return FALSE;
    }
    GError *err = NULL;
    GVariant *ret = g_dbus_connection_call_sync(conn,
        "org.luntib.Luntib", "/org/luntib/Luntib", "org.luntib.Luntib",
        method, params, NULL, G_DBUS_CALL_FLAGS_NONE, 1500, NULL, &err);
    g_object_unref(conn);
    if (params) g_variant_unref(params);
    if (err) { g_clear_error(&err); return FALSE; }
    if (ret) g_variant_unref(ret);
    return TRUE;
}

static void spawn_luntib(const char *arg) {
    gchar *exe = g_find_program_in_path("luntib");
    if (!exe) exe = g_strdup("/usr/bin/luntib");
    gchar *qexe = g_shell_quote(exe);
    gchar *cmd = arg && arg[0]
        ? g_strdup_printf("%s %s", qexe, arg)
        : g_strdup(qexe);
    g_spawn_command_line_async(cmd, NULL);
    g_free(cmd);
    g_free(qexe);
    g_free(exe);
}

/* Panel 屏幕位置 → widget.c 的 side 编码 */
static int side_for_position(XfceScreenPosition pos, gboolean vertical) {
    switch (pos) {
    case XFCE_SCREEN_POSITION_N:
    case XFCE_SCREEN_POSITION_NW_H:
    case XFCE_SCREEN_POSITION_NE_H: return 1;  /* 顶部 → 浮窗在其下方 */
    case XFCE_SCREEN_POSITION_NW_V:
    case XFCE_SCREEN_POSITION_W:
    case XFCE_SCREEN_POSITION_SW_V: return 2;  /* 左侧 → 浮窗在其右侧 */
    case XFCE_SCREEN_POSITION_NE_V:
    case XFCE_SCREEN_POSITION_E:
    case XFCE_SCREEN_POSITION_SE_V: return 3;  /* 右侧 → 浮窗在其左侧 */
    default: return vertical ? 2 : 0;          /* 底部 → 浮窗在其上方 */
    }
}

/* 右键菜单「打开藏汉双历主界面」始终走 ShowMain，不受左键行为影响 */
static void activate_main(PanelCtx *c) {
    (void)c;
    if (!dbus_call("ShowMain", NULL)) spawn_luntib("--show");
}

/* 右键「关于面板插件」：显示内嵌版本与当前实际加载的 .so 路径，
 * 便于核对用户级插件是否覆盖了系统包里的新版。 */
static void show_about(GtkMenuItem *mi, gpointer data) {
    (void)mi;
    (void)data;
    Dl_info info;
    const char *mod = "<未知>";
    if (dladdr((void *)luntib_panel_version, &info) && info.dli_fname)
        mod = info.dli_fname;
    char *msg = g_strdup_printf(
        "<b>luntib · 藏汉双历 XFCE 面板插件</b>\n\n"
        "面板插件版本 %s　·　MIT 许可\n"
        "已加载模块：%s\n"
        "配置文件：~/.config/luntib/panelview.json\n\n"
        "若与主程序「关于」里的版本不一致，请更新用户级插件并重启面板：\n"
        "PREFIX=\"$HOME/.local\" ./build.sh install-panel &amp;&amp; xfce4-panel --restart",
        LUNTIB_VERSION, mod);
    GtkWidget *dlg = gtk_message_dialog_new(NULL, GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_INFO, GTK_BUTTONS_CLOSE, "%s", "");
    gtk_window_set_title(GTK_WINDOW(dlg), "关于面板插件");
    gtk_window_set_icon_name(GTK_WINDOW(dlg), "luntib");
    gtk_message_dialog_set_markup(GTK_MESSAGE_DIALOG(dlg), msg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    g_free(msg);
}

static void activate_click(PanelCtx *c) {
    const PanelViewCfg *cfg = panelview_get(c->pv);
    if (!cfg || cfg->click_action == 0) {
        activate_main(c);
        return;
    }
    GdkWindow *win = gtk_widget_get_window(c->da);
    gint ox = 0, oy = 0, pw = 24, ph = 24;
    if (win) gdk_window_get_origin(win, &ox, &oy);
    pw = gtk_widget_get_allocated_width(c->da);
    ph = gtk_widget_get_allocated_height(c->da);
    int side = side_for_position(
        xfce_panel_plugin_get_screen_position(c->plugin), c->vertical);
    GVariant *params = g_variant_new("(iiiii)", ox, oy, pw, ph, side);
    if (!dbus_call("ShowWidgetNear", params)) {
        gchar *arg = g_strdup_printf("--widget-near=%d,%d,%d,%d,%d",
                                     ox, oy, pw, ph, side);
        spawn_luntib(arg);
        g_free(arg);
    }
}

/* ---------- 右键菜单：浮窗显示方式切换 ---------- */

/* 把浮窗方式写入配置并同步主程序（桌面浮窗常驻 ↔ 面板挂靠自动隐藏） */
static void set_widget_mode(PanelCtx *c, int click_action) {
    const PanelViewCfg *old = panelview_get(c->pv);
    PanelViewCfg cfg = old ? *old : (PanelViewCfg){ 0 };
    cfg.click_action = click_action ? 1 : 0;
    panelview_set(c->pv, &cfg);
    if (!dbus_call("PanelAttached", g_variant_new("(b)", cfg.click_action == 1))) {
        if (cfg.click_action == 1) spawn_luntib("--panel-managed");
    }
    sync_mode_menu(c);
    if (c->cfg_dlg) {
        gtk_widget_destroy(c->cfg_dlg);   /* 让属性页下次打开时回填新值 */
        c->cfg_dlg = NULL;
    }
}

static void on_mode_desktop(GtkMenuItem *mi, gpointer data) {
    (void)mi;
    set_widget_mode((PanelCtx *)data, 0);
}

static void on_mode_panel(GtkMenuItem *mi, gpointer data) {
    (void)mi;
    set_widget_mode((PanelCtx *)data, 1);
}

/* 同步右键单选项到磁盘上的 click_action（主程序或设置页改动后由热重载调用）。
 * 关键：GTK3 中 gtk_check_menu_item_set_active() 会让同组 radio 菜单项联动，
 * 并给「被取消选中的那一项」发 "activate"。如果只屏蔽当前正在 set_active 的
 * 那一项，另一项的 on_mode_desktop/on_mode_panel 仍会被误触发，反向写回旧
 * click_action 并回发 PanelAttached(false) —— 表现为隐藏浮窗后立刻又弹出来
 * （「闪一下」）。因此必须在两次 set_active 之前同时屏蔽两个回调，之后统一解除。 */
static void sync_mode_menu(PanelCtx *c) {
    const PanelViewCfg *cfg = panelview_get(c->pv);
    gboolean panel_mode = cfg && cfg->click_action == 1;
    if (c->mi_desktop)
        g_signal_handlers_block_by_func(c->mi_desktop, on_mode_desktop, c);
    if (c->mi_panel)
        g_signal_handlers_block_by_func(c->mi_panel, on_mode_panel, c);
    if (c->mi_desktop)
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(c->mi_desktop), !panel_mode);
    if (c->mi_panel)
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(c->mi_panel), panel_mode);
    if (c->mi_desktop)
        g_signal_handlers_unblock_by_func(c->mi_desktop, on_mode_desktop, c);
    if (c->mi_panel)
        g_signal_handlers_unblock_by_func(c->mi_panel, on_mode_panel, c);
}

/* ---------- 事件 ---------- */

static gboolean on_button_press(GtkWidget *w, GdkEventButton *ev, gpointer data) {
    PanelCtx *c = data;
    (void)w;
    if (ev->type != GDK_BUTTON_PRESS) return FALSE;
    if (ev->button == 1) {
        activate_click(c);
        return TRUE;
    }
    return FALSE;   /* 右键交给 XFCE 显示插件菜单 */
}

static gboolean on_enter(GtkWidget *w, GdkEventCrossing *ev, gpointer data) {
    PanelCtx *c = data;
    (void)w; (void)ev;
    c->hovered = TRUE;
    return FALSE;
}

static gboolean on_leave(GtkWidget *w, GdkEventCrossing *ev, gpointer data) {
    PanelCtx *c = data;
    (void)w; (void)ev;
    c->hovered = FALSE;
    return FALSE;
}

static gboolean on_size_changed(XfcePanelPlugin *plugin, gint size, gpointer data) {
    PanelCtx *c = data;
    (void)plugin; (void)size;
    c->vertical = !xfce_screen_position_is_horizontal(
        xfce_panel_plugin_get_screen_position(c->plugin));
    /* 长度方向由 apply_cfg 按标签内容请求，这里只同步方向并重排 */
    apply_cfg(c);
    return TRUE;
}

static void on_orientation_changed(XfcePanelPlugin *plugin,
                                   GtkOrientation orientation, gpointer data) {
    (void)orientation;
    on_size_changed(plugin, xfce_panel_plugin_get_size(plugin), data);
}

/* ---------- 属性对话框（与系统设置页共用 panelviewdlg） ---------- */

static void on_panel_cfg_changed(void *data) {
    PanelCtx *c = data;
    rebuild_content(c);
    const PanelViewCfg *cfg = panelview_get(c->pv);
    /* 切到「面板挂靠」时，让主程序收起常驻浮窗，避免与面板重复 */
    gboolean managed = cfg && cfg->click_action == 1;
    if (!dbus_call("PanelAttached", g_variant_new("(b)", managed ? TRUE : FALSE))) {
        if (managed) spawn_luntib("--panel-managed");
    }
    sync_mode_menu(c);
}

static void on_cfg_destroy(GtkWidget *w, gpointer data) {
    PanelCtx *c = data;
    (void)w;
    c->cfg_dlg = NULL;
}

static void on_configure_plugin(XfcePanelPlugin *plugin, gpointer data) {
    (void)plugin;
    PanelCtx *c = data;
    if (c->cfg_dlg) {
        gtk_window_present(GTK_WINDOW(c->cfg_dlg));
        return;
    }
    /* 打开属性页前先同步磁盘上的最新配置：主程序设置页或上次关闭前的
     * 改动不必等定时器轮询，否则对话框会回填成过期值。 */
    if (panelview_reload_if_changed(c->pv)) rebuild_content(c);
    c->cfg_dlg = panelviewdlg_show(NULL, c->pv, on_panel_cfg_changed, c);
    g_signal_connect(c->cfg_dlg, "destroy", G_CALLBACK(on_cfg_destroy), c);
}

static void on_free_data(XfcePanelPlugin *plugin, gpointer data) {
    PanelCtx *c = data;
    (void)plugin;
    if (c->tick_id) g_source_remove(c->tick_id);
    c->tick_id = 0;
    if (c->cfg_dlg) gtk_widget_destroy(c->cfg_dlg);
    c->cfg_dlg = NULL;
    if (c->items) g_ptr_array_free(c->items, TRUE);
    c->items = NULL;
    g_free(c->tip);
    if (c->quotes) quotes_free(c->quotes);
    if (c->todos) todo_free(c->todos);
    if (c->memos) memo_free(c->memos);
    if (c->pv) panelview_free(c->pv);
    if (c->tv) todoview_free(c->tv);
    if (c->jieqi) jieqi_free(c->jieqi);
    if (c->fest) feststyle_free(c->fest);
    if (c->engine) engine_free(c->engine);
    g_free(c);
}

/* ---------- 插件入口 ---------- */

static void panel_plugin_construct(XfcePanelPlugin *plugin) {
    PanelCtx *c = g_new0(PanelCtx, 1);
    c->plugin = plugin;
    gchar *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    c->engine = engine_new(dir);
    g_free(dir);
    c->fest = feststyle_new(NULL);
    c->jieqi = jieqi_new(NULL);
    c->tv = todoview_new(NULL);
    c->quotes = quotes_new(NULL);
    c->todos = todo_new(NULL);
    c->memos = memo_new(NULL);
    c->pv = panelview_new(NULL);
    if (!c->engine) {
        g_warning("藏汉双历 Panel 插件：历法引擎初始化失败");
        on_free_data(plugin, c);
        return;
    }

    /* 与天气插件一致：不抢占全部剩余空间，按标签内容请求宽度 */
    xfce_panel_plugin_set_expand(plugin, FALSE);
    xfce_panel_plugin_set_small(plugin, FALSE);

    c->ebox = gtk_event_box_new();
    gtk_widget_set_name(c->ebox, "luntib-panel");
    c->da = gtk_drawing_area_new();
    gtk_widget_add_events(c->ebox,
        GDK_BUTTON_PRESS_MASK | GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK);
    gtk_container_add(GTK_CONTAINER(c->ebox), c->da);
    xfce_panel_plugin_add_action_widget(plugin, c->ebox);
    gtk_container_add(GTK_CONTAINER(plugin), c->ebox);

    g_signal_connect(c->da, "draw", G_CALLBACK(on_draw), c);
    g_signal_connect(c->ebox, "button-press-event", G_CALLBACK(on_button_press), c);
    g_signal_connect(c->ebox, "enter-notify-event", G_CALLBACK(on_enter), c);
    g_signal_connect(c->ebox, "leave-notify-event", G_CALLBACK(on_leave), c);
    g_signal_connect(plugin, "size-changed", G_CALLBACK(on_size_changed), c);
    g_signal_connect(plugin, "orientation-changed", G_CALLBACK(on_orientation_changed), c);
    g_signal_connect(plugin, "free-data", G_CALLBACK(on_free_data), c);

    /* XFCE 标准「属性」菜单项：必须先启用并连接 configure-plugin 信号，
     * 否则右键菜单里不会出现任何属性/配置入口。 */
    xfce_panel_plugin_menu_show_configure(plugin);
    g_signal_connect(plugin, "configure-plugin", G_CALLBACK(on_configure_plugin), c);

    /* 浮窗显示方式（统一命名：桌面浮窗 / 面板挂靠） */
    GSList *group = NULL;
    c->mi_desktop = gtk_radio_menu_item_new_with_label(group, "桌面浮窗");
    group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(c->mi_desktop));
    c->mi_panel = gtk_radio_menu_item_new_with_label(group, "面板挂靠");
    gtk_widget_set_tooltip_text(c->mi_desktop, "常驻桌面，左键打开主界面");
    gtk_widget_set_tooltip_text(c->mi_panel, "自动隐藏，左键弹出/收起浮窗");
    g_signal_connect(c->mi_desktop, "activate", G_CALLBACK(on_mode_desktop), c);
    g_signal_connect(c->mi_panel, "activate", G_CALLBACK(on_mode_panel), c);
    GtkWidget *sep = gtk_separator_menu_item_new();
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(sep));
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(c->mi_desktop));
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(c->mi_panel));
    GtkWidget *mi_main = gtk_menu_item_new_with_label("打开藏汉双历主界面");
    g_signal_connect_swapped(mi_main, "activate", G_CALLBACK(activate_main), c);
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(mi_main));
    char *about_label = g_strdup_printf("关于面板插件 %s", LUNTIB_VERSION);
    GtkWidget *mi_about = gtk_menu_item_new_with_label(about_label);
    g_free(about_label);
    g_signal_connect(mi_about, "activate", G_CALLBACK(show_about), c);
    xfce_panel_plugin_menu_insert_item(plugin, GTK_MENU_ITEM(mi_about));
    /* XFCE 的 menu_get() 只 append 自定义项、不会替插件 gtk_widget_show()，
     * 而 show_all(c->ebox) 也不覆盖这些 menu item；必须逐项显式 show 才会出现。 */
    gtk_widget_show(sep);
    gtk_widget_show(c->mi_desktop);
    gtk_widget_show(c->mi_panel);
    gtk_widget_show(mi_main);
    gtk_widget_show(mi_about);
    sync_mode_menu(c);

    /* 先建条目再按实际尺寸排版，避免 on_size_changed 里访问空 items */
    rebuild_content(c);
    c->vertical = !xfce_screen_position_is_horizontal(
        xfce_panel_plugin_get_screen_position(plugin));
    on_size_changed(plugin, xfce_panel_plugin_get_size(plugin), c);
    gtk_widget_show_all(c->ebox);

    /* 告知主程序「Panel 插件已就绪」：
     * click_action==1 时让常驻浮窗隐藏，改由 Panel 左键按需弹出；
     * 主程序尚未运行时，用 --panel-managed 拉起以保持同样的初始状态。 */
    const PanelViewCfg *cfg = panelview_get(c->pv);
    gboolean managed = cfg && cfg->click_action == 1;
    if (!dbus_call("PanelAttached", g_variant_new("(b)", managed ? TRUE : FALSE))) {
        if (managed) spawn_luntib("--panel-managed");
    }
}

XFCE_PANEL_PLUGIN_REGISTER(panel_plugin_construct);
