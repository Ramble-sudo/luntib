/* mainwin.c —— 主窗口：月历网格 + 当日详情
 *
 * 布局：
 *   ┌──────────────────────────────────────────────┐
 *   │  ‹  2026 年 12 月  ›      [今天]  [节日管理] │  顶栏
 *   ├───────────────────────────┬──────────────────┤
 *   │  日 一 二 三 四 五 六      │  2026年12月15日  │
 *   │  ┌──┬──┬──┬──┬──┬──┬──┐   │  周二 · 今天     │
 *   │  │  │  │  │  │  │  │  │   │  ─────────────   │
 *   │  └──┴──┴──┴──┴──┴──┴──┘   │  农历 冬月初七   │
 *   │   每格：公历日（大）       │  藏历 庄严月初六 │
 *   │         农历/藏历（小）    │  近期节日 …      │
 *   └───────────────────────────┴──────────────────┘
 *
 * 性能：Cal.info 单次约 10ms，整月约 380ms。为避免界面冻结，
 * 首次加载月份时先用 g_idle_add 分片预热（每次 3 天，单片约 34ms），
 * 预热完成后立即取数（此时命中缓存，仅几毫秒）。
 *
 * 交互：
 *   点击格子   切换选中日，只改样式类，不重建网格（重建会销毁信号源）
 *   ←/→        上/下月      T   回到今天
 *   关闭窗口   只隐藏，程序继续在托盘/挂件驻留
 */
#include "mainwin.h"
#include "json.h"
#include "festdlg.h"
#include "bg.h"
#include "theme.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 每次预热算 3 天，单片约 34ms，用户几乎无感 */
#define WARM_SLICE_DAYS 3

/* 网格几何常量：表头与格子必须用同一套，否则列会错位 */
#define CELL_SPACING 5
#define GRID_PAD 10

struct MainWin {
    Engine *engine;
    GtkWidget *win;
    GtkWidget *grid;          /* 月历网格容器 */
    GtkWidget *gridwrap;      /* 网格 + 背景叠层的容器（背景画在它上面） */
    GtkWidget *detail_box;    /* 右侧详情容器 */
    GtkWidget *ym_label;      /* "2026 年 12 月" */
    GtkWidget *today_btn;

    int view_year;            /* 当前显示的年 */
    int view_month;           /* 当前显示的月（1-12） */
    char selected[16];        /* 选中的日期 "YYYY-MM-DD" */

/* 缓存本月数据，避免重复取数 */
    Json *month_data;
    int month_loaded;

    /* 分片预热状态 */
    guint warm_id;
    int warm_day;

    /* 近期节日：单独异步算，跨度大时单次要 1 秒，不能塞进点击回调 */
    guint upc_id;
    char upc_key[16];         /* 正在算的起始日期，用于丢弃过期结果 */
    Json *upc_data;

    FestDlg *fest_dlg;        /* 节日管理对话框（懒创建，指针由它自己释放） */

    /* ---- 显示设置 ---- */
    MainWinView view;
    BgSet *bg;                /* 背景纹样素材集（懒加载） */
    GtkCssProvider *css;      /* 当前主题的样式表，切主题时替换 */
    char *asset_dir;          /* 资源根目录，用于找 daily/ 背景图 */
};

/* ---------- 工具 ---------- */

static void today_ymd(char *buf, size_t n) {
    GDateTime *dt = g_date_time_new_now_local();
    snprintf(buf, n, "%04d-%02d-%02d",
             g_date_time_get_year(dt), g_date_time_get_month(dt),
             g_date_time_get_day_of_month(dt));
    g_date_time_unref(dt);
}

/* 本月天数 */
static int days_in_month(int y, int m) {
    static const int dm[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2) {
        int leap = (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
        return leap ? 29 : 28;
    }
    return dm[(m - 1) % 12];
}

/* 清空容器里的所有子控件 */
void mainwin_clear_box(GtkWidget *box) {
    if (!box) return;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(box));
    for (GList *i = ch; i; i = i->next) gtk_widget_destroy(GTK_WIDGET(i->data));
    g_list_free(ch);
}

/* ---------- 详情渲染 ---------- */

static void add_label(GtkWidget *box, const char *text, const char *css_name) {
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    if (css_name) gtk_widget_set_name(l, css_name);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
}

static void add_markup(GtkWidget *box, const char *markup) {
    GtkWidget *l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), markup);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
}

static void add_sep(GtkWidget *box) {
    GtkWidget *s = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_name(s, "dsep");
    gtk_box_pack_start(GTK_BOX(box), s, FALSE, FALSE, 7);
}

/* 一行"键 值" */
static void add_kv(GtkWidget *box, const char *key, const char *val,
                   const char *color) {
    if (!val || !*val) return;
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    GtkWidget *k = gtk_label_new(key);
    gtk_widget_set_name(k, "dkey");
    gtk_widget_set_size_request(k, 40, -1);
    gtk_label_set_xalign(GTK_LABEL(k), 0.0);

    GtkWidget *v;
    if (color) {
        v = gtk_label_new(NULL);
        gchar *m = g_markup_printf_escaped("<span foreground='%s'>%s</span>",
                                           color, val);
        gtk_label_set_markup(GTK_LABEL(v), m);
        g_free(m);
    } else {
        v = gtk_label_new(val);
    }
    gtk_label_set_xalign(GTK_LABEL(v), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(v), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(v), 20);

    gtk_box_pack_start(GTK_BOX(row), k, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), v, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 1);
}

/* 把数组字段拼成"甲、乙、丙" */
static void join_array(const Json *root, const char *path, int maxn,
                       char *out, size_t n) {
    out[0] = 0;
    const Json *arr = json_path(root, path);
    int len = json_len(arr);
    if (len > maxn) len = maxn;
    size_t used = 0;
    for (int i = 0; i < len; i++) {
        const char *s = json_str_value(json_at(arr, i));
        if (!*s) continue;
        int wrote = snprintf(out + used, n - used, "%s%s",
                             used ? "、" : "", s);
        if (wrote < 0) break;
        used += (size_t)wrote;
        if (used >= n) break;
    }
}

static void render_detail(MainWin *mw, const char *ymd);
static void schedule_upcoming(MainWin *mw, const char *ymd);

static void render_detail(MainWin *mw, const char *ymd) {
    mainwin_clear_box(mw->detail_box);

    char *js = engine_day_json(mw->engine, ymd);
    Json *j = json_parse(js, NULL, 0);
    free(js);
    if (!j) {
        add_label(mw->detail_box, "（日期数据不可用）", "dwarn");
        return;
    }

    /* 公历抬头 */
    gchar *head = g_markup_printf_escaped(
        "<span size='x-large' weight='bold'>%s</span>",
        json_get_str(j, "solar"));
    add_markup(mw->detail_box, head);
    g_free(head);

    gchar *sub = g_markup_printf_escaped(
        "<span foreground='#8b8275'>%s%s</span>",
        json_get_str(j, "weekday"),
        json_get_bool(j, "isToday") ? "　· 今天" : "");
    add_markup(mw->detail_box, sub);
    g_free(sub);

    /* 今日节日：按历法上色，与月历格子里的颜色对应
     *   农历红、藏历蓝、自定义绿 —— 一眼能看出是哪种历法的节日 */
    const Json *fs = json_get(j, "festivals");
    if (json_len(fs) > 0) {
        add_sep(mw->detail_box);
        for (int i = 0; i < json_len(fs); i++) {
            const Json *f = json_at(fs, i);
            if (!f) continue;
            const char *name = json_get_str(f, "name");
            const char *cal = json_get_str(f, "calendar");
            int custom = json_get_int(f, "custom");

            const char *color = custom ? "#4c7256"
                              : (strcmp(cal, "tibetan") == 0 ? "#2f5d84" : "#ad3b2c");
            const char *tag = custom ? "自定义"
                            : (strcmp(cal, "tibetan") == 0 ? "藏历" : "农历");
            gchar *m = g_markup_printf_escaped(
                "<span foreground='%s' weight='bold'>◆ %s</span>"
                "<span foreground='%s' size='small'>　%s</span>",
                color, name, "#9a9083", tag);
            add_markup(mw->detail_box, m);
            g_free(m);
        }
    }

    /* 农历 */
    add_sep(mw->detail_box);
    add_kv(mw->detail_box, "农历", json_get_str(j, "lunarMonthDay"), "#a63a2b");
    add_kv(mw->detail_box, "年", json_get_str(j, "lunarYear"), "#a63a2b");
    add_kv(mw->detail_box, "干支", json_get_str(j, "ganZhi"), NULL);
    add_kv(mw->detail_box, "节气", json_get_str(j, "jieQi"), "#3f7a4e");
    add_kv(mw->detail_box, "下节气", json_get_str(j, "nextJieQi"), "#3f7a4e");

    /* 藏历 */
    add_sep(mw->detail_box);
    add_kv(mw->detail_box, "藏历", json_get_str(j, "tibetanMonthDay"), "#2f5d84");
    add_kv(mw->detail_box, "绕迥", json_get_str(j, "tibetanYear"), "#2f5d84");
    add_kv(mw->detail_box, "标记", json_get_str(j, "tibetanFlags"), NULL);

    /* 黄历 */
    char yi[256], ji[256];
    join_array(j, "yi", 6, yi, sizeof(yi));
    join_array(j, "ji", 6, ji, sizeof(ji));
    if (yi[0] || ji[0]) {
        add_sep(mw->detail_box);
        add_kv(mw->detail_box, "宜", yi, "#3f7a4e");
        add_kv(mw->detail_box, "忌", ji, "#9a5b5b");
    }
    add_kv(mw->detail_box, "冲煞", json_get_str(j, "chong"), NULL);
    add_kv(mw->detail_box, "纳音", json_get_str(j, "wuXing"), NULL);

    /* 近期节日：
     * 这段要向前扫 45 天，冷态约 450ms（每天 10ms），热态才几毫秒。
     * 直接在这里算会让每次点日期都顿一下，所以先占位，交给 idle 回调补上。 */
    add_sep(mw->detail_box);
    add_label(mw->detail_box, "近期节日", "dsection");
    GtkWidget *ph = gtk_label_new("计算中…");
    gtk_widget_set_name(ph, "dloading");
    gtk_label_set_xalign(GTK_LABEL(ph), 0.0);
    gtk_box_pack_start(GTK_BOX(mw->detail_box), ph, FALSE, FALSE, 0);
    /* 记住这个占位标签，异步结果回来后替换它前面的同名区块 */
    g_object_set_data(G_OBJECT(mw->detail_box), "placeholder", ph);

    json_free(j);
    gtk_widget_show_all(mw->detail_box);

    schedule_upcoming(mw, ymd);
}

/* ---------- 近期节日（异步） ---------- */

/* 扫描跨度：45 天足够覆盖"下一个大节"，又不至于太慢 */
#define UPCOMING_DAYS 45

static gboolean upcoming_tick(gpointer data) {
    MainWin *mw = (MainWin *)data;
    mw->upc_id = 0;

    /* 用户可能已经换日期了，结果过期就丢弃 */
    if (strcmp(mw->upc_key, mw->selected) != 0) return G_SOURCE_REMOVE;

    char *js = engine_upcoming_json(mw->engine, mw->upc_key, UPCOMING_DAYS);
    if (mw->upc_data) { json_free(mw->upc_data); mw->upc_data = NULL; }
    mw->upc_data = json_parse(js, NULL, 0);
    free(js);

    /* 再检查一次：计算期间用户可能点了别的日期 */
    if (strcmp(mw->upc_key, mw->selected) != 0) return G_SOURCE_REMOVE;
    if (!gtk_widget_get_visible(mw->detail_box)) return G_SOURCE_REMOVE;

    GtkWidget *ph = g_object_get_data(G_OBJECT(mw->detail_box), "placeholder");
    int n = json_len(mw->upc_data);
    if (!ph || !gtk_widget_get_parent(ph)) return G_SOURCE_REMOVE;

    /* 最多列 8 条，同一天的多个节日合并成一行 */
    GString *txt = g_string_new(NULL);
    int shown = 0;
    for (int i = 0; i < n && shown < 8; i++) {
        const Json *e = json_at(mw->upc_data, i);
        int days = (int)json_num_value(json_get(e, "days"));
        if (days == 0) continue;         /* 今天的已在上面单独显示 */
        if (i > 0) {
            const Json *prev = json_at(mw->upc_data, i - 1);
            if ((int)json_num_value(json_get(prev, "days")) == days) continue;
        }
        const char *nm = json_get_str(e, "name");
        const char *dt = json_get_str(e, "date");
        if (days == 1)
            g_string_append_printf(txt, "%s· %s　明天（%s）\n", shown ? "" : "", nm, dt);
        else
            g_string_append_printf(txt, "%s· %s　%s（%d天后）\n", shown ? "" : "", nm, dt, days);
        shown++;
    }

    if (shown == 0) g_string_append(txt, "· 近期没有节日");
    gtk_label_set_text(GTK_LABEL(ph), txt->str);
    gtk_widget_set_name(ph, "dup");
    g_string_free(txt, TRUE);
    return G_SOURCE_REMOVE;
}

static void schedule_upcoming(MainWin *mw, const char *ymd) {
    snprintf(mw->upc_key, sizeof(mw->upc_key), "%s", ymd);
    if (mw->upc_id) { g_source_remove(mw->upc_id); mw->upc_id = 0; }
    mw->upc_id = g_idle_add_full(G_PRIORITY_LOW, upcoming_tick, mw, NULL);
}

/* ---------- 月历网格 ---------- */

/* 点击格子：只换选中样式，不重建网格 ——
 * 在按钮自己的 clicked 回调里销毁该按钮会拿到野指针。 */
static void on_day_clicked(GtkButton *btn, gpointer data) {
    (void)data;
    MainWin *mw = (MainWin *)g_object_get_data(G_OBJECT(btn), "mw");
    const char *ymd = (const char *)g_object_get_data(G_OBJECT(btn), "ymd");
    if (!mw || !ymd) return;

    snprintf(mw->selected, sizeof(mw->selected), "%s", ymd);
    render_detail(mw, mw->selected);

    GList *ch = gtk_container_get_children(GTK_CONTAINER(mw->grid));
    for (GList *i = ch; i; i = i->next) {
        GtkWidget *w = GTK_WIDGET(i->data);
        const char *k = (const char *)g_object_get_data(G_OBJECT(w), "ymd");
        if (!k) continue;
        GtkStyleContext *sc = gtk_widget_get_style_context(w);
        if (strcmp(k, mw->selected) == 0) gtk_style_context_add_class(sc, "selected");
        else gtk_style_context_remove_class(sc, "selected");
    }
    g_list_free(ch);
}

/* 把某天填进一个格子里
 *
 * 行结构与旧 Web 版一致（这是本次补齐的重点）：
 *   14          ← 公历日，大号
 *   农·初七      ← 农历（初一显示月名；有节气时该行让位给节气）
 *   藏·庄严月初六 ← 藏历（初一显示月名，与农历同一天时自带区分）
 *   药师佛节日    ← 节日（农历红、藏历蓝、自定义绿），最多 2 条
 */
static void fill_cell(MainWin *mw, GtkWidget *btn, const Json *day) {
    g_object_set_data(G_OBJECT(btn), "mw", mw);
    g_object_set_data_full(G_OBJECT(btn), "ymd",
                           g_strdup(json_get_str(day, "key")), g_free);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(box, "cellbox");
    gtk_container_add(GTK_CONTAINER(btn), box);

    /* ---- 第一行：公历日 + 今日角标 ---- */
    GtkWidget *dayrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    char db[8];
    snprintf(db, sizeof(db), "%d", json_get_int(day, "d"));
    GtkWidget *dl = gtk_label_new(db);
    gtk_widget_set_name(dl, "cellday");
    gtk_label_set_xalign(GTK_LABEL(dl), 0.0);
    gtk_box_pack_start(GTK_BOX(dayrow), dl, FALSE, FALSE, 0);
    if (json_get_bool(day, "isToday")) {
        GtkWidget *badge = gtk_label_new("今");
        gtk_widget_set_name(badge, "todaybadge");
        gtk_widget_set_valign(badge, GTK_ALIGN_CENTER);
        /* 靠右对齐，与旧版右上角徽标位置一致 */
        gtk_box_pack_end(GTK_BOX(dayrow), badge, FALSE, FALSE, 0);
    } else {
        gtk_box_pack_end(GTK_BOX(dayrow), gtk_label_new(""), TRUE, TRUE, 0);
    }
    gtk_box_pack_start(GTK_BOX(box), dayrow, FALSE, FALSE, 0);

    /* ---- 第二行：农历（节气优先，其次农历节日，最后农历日名）---- */
    if (mw->view.show_lunar) {
        const char *jq = json_get_str(day, "jieQi");
        int lday = json_get_int(day, "lunarDay");
        char lbl[96];

        if (jq[0]) {
            snprintf(lbl, sizeof(lbl), "%s", jq);
            GtkWidget *jl = gtk_label_new(lbl);
            gtk_widget_set_name(jl, "celllunar");
            gtk_widget_set_tooltip_text(jl, "节气");
            gtk_label_set_xalign(GTK_LABEL(jl), 0.0);
            gtk_label_set_ellipsize(GTK_LABEL(jl), PANGO_ELLIPSIZE_END);
            gtk_box_pack_start(GTK_BOX(box), jl, FALSE, FALSE, 0);
        } else {
            const char *txt = (lday == 1) ? json_get_str(day, "lunarMonthLabel")
                                          : json_get_str(day, "lunarShort");
            if (json_get_bool(day, "lunarLeap"))
                snprintf(lbl, sizeof(lbl), "闰%s", txt);
            else
                snprintf(lbl, sizeof(lbl), "%s", txt);
            GtkWidget *ll = gtk_label_new(lbl);
            gtk_widget_set_name(ll, "celllunar");
            gtk_label_set_xalign(GTK_LABEL(ll), 0.0);
            gtk_label_set_ellipsize(GTK_LABEL(ll), PANGO_ELLIPSIZE_END);
            gtk_box_pack_start(GTK_BOX(box), ll, FALSE, FALSE, 0);
        }
    }

    /* ---- 第三行：藏历（初一显示"庄严月"这类月名）----
     * 两行历法同时开启时，只靠颜色区分不够（尤其色弱用户），
     * 所以与旧 Web 版一致，用「藏·」前缀明确标出历法。 */
    if (mw->view.show_tibetan && json_get_int(day, "tibetanDay") > 0) {
        char lbl[96];
        int tday = json_get_int(day, "tibetanDay");
        const char *theme = json_get_str(day, "tibetanMonthTheme");
        const char *tshort = json_get_str(day, "tibetanShort");
        const char *pfx = mw->view.show_lunar ? "藏·" : "";
        if (tday == 1) snprintf(lbl, sizeof(lbl), "%s%s月", pfx, theme);
        else snprintf(lbl, sizeof(lbl), "%s%s", pfx, tshort);

        GtkWidget *tl = gtk_label_new(lbl);
        gtk_widget_set_name(tl, "celltib");
        gtk_label_set_xalign(GTK_LABEL(tl), 0.0);
        gtk_label_set_ellipsize(GTK_LABEL(tl), PANGO_ELLIPSIZE_END);
        gtk_box_pack_start(GTK_BOX(box), tl, FALSE, FALSE, 0);
    }

    /* ---- 第四行起：节日，最多两条，按历法上色 ---- */
    if (mw->view.show_fest) {
        const Json *fs = json_get(day, "festivals");
        int n = json_len(fs);
        int shown = 0;
        for (int i = 0; i < n && shown < 2; i++) {
            const Json *f = json_at(fs, i);
            if (!f) continue;
            const char *shortname = json_get_str(f, "short");
            const char *cal = json_get_str(f, "calendar");
            int custom = json_get_int(f, "custom");

            char lbl[96];
            /* 藏历节日带「藏·」前缀，与农历节日在同一格里也能分辨；
             * 最后一条且还有剩余时标出 +N */
            const char *pfx = (custom || strcmp(cal, "tibetan") != 0) ? "" : "藏·";
            if (shown == 1 && n > shown + 1)
                snprintf(lbl, sizeof(lbl), "%s%s +%d", pfx, shortname, n - shown - 1);
            else
                snprintf(lbl, sizeof(lbl), "%s%s", pfx, shortname);

            GtkWidget *fl = gtk_label_new(lbl);
            gtk_widget_set_name(fl, "cellfest");
            if (custom) gtk_style_context_add_class(gtk_widget_get_style_context(fl), "cus");
            else if (strcmp(cal, "tibetan") == 0)
                gtk_style_context_add_class(gtk_widget_get_style_context(fl), "tib");
            gtk_label_set_xalign(GTK_LABEL(fl), 0.0);
            gtk_label_set_ellipsize(GTK_LABEL(fl), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(fl), 9);
            gtk_box_pack_start(GTK_BOX(box), fl, FALSE, FALSE, 0);
            shown++;
        }
    }

    /* ---- 样式类：今天 / 选中 / 非本月 ---- */
    GtkStyleContext *sc = gtk_widget_get_style_context(btn);
    if (json_get_bool(day, "isToday")) gtk_style_context_add_class(sc, "today");
    if (strcmp(json_get_str(day, "key"), mw->selected) == 0)
        gtk_style_context_add_class(sc, "selected");
}

/* ---------- 背景纹样 ---------- */

/* 背景开关同时要切换格子的底色策略：
 *   开背景 → 格子透明，让底下的纹样透出
 *   关背景 → 格子实底，避免整片糊成一块 */
static void apply_bg_class(MainWin *mw) {
    GtkStyleContext *sc = gtk_widget_get_style_context(mw->grid);
    if (mw->view.show_bg) gtk_style_context_remove_class(sc, "nobg");
    else gtk_style_context_add_class(sc, "nobg");

    /* 逐格同步：格子是 button，类要加在每个格子上 */
    GList *ch = gtk_container_get_children(GTK_CONTAINER(mw->grid));
    for (GList *i = ch; i; i = i->next) {
        GtkWidget *c = GTK_WIDGET(i->data);
        if (g_object_get_data(G_OBJECT(c), "ymd")) {
            GtkStyleContext *cs = gtk_widget_get_style_context(c);
            if (mw->view.show_bg) gtk_style_context_remove_class(cs, "nobg");
            else gtk_style_context_add_class(cs, "nobg");
        }
    }
    g_list_free(ch);
}

/* 绘制前置：在 draw 信号的 "pre" 阶段用 g_signal_connect_after 不行，
 * 因为默认绘制（含子控件）是在 draw 处理器里完成的。改用绘制钩子：
 * 把纹样画到 grid 自己的 GdkWindow 上会与子控件争用同一层，
 * 因此这里改为在 grid 内放一个覆盖全区的 GtkDrawingArea 作底层，
 * 由 gtk_overlay 保证格子在上 —— 见 mainwin_create 里的叠层结构。 */

/* 网格的背景纹样
 *
 * 关键：这个处理器用普通 g_signal_connect 连接（不是 _after）。
 * GTK3 的 draw 信号默认处理器负责"画自身背景 + 画子控件"，普通连接
 * 先于默认处理器执行 —— 于是纹样先铺上去，格子随后叠在上面，正好是
 * 想要的层次。若用 _after，纹样会盖住日期文字。
 *
 * 不用 GtkOverlay 的原因：overlay 的子控件带独立 GdkWindow，离屏渲染
 * （render_test 用 gtk_widget_draw 出图）时画不出来，线上和离屏表现
 * 不一致，很难验证。直接画在同一个 GdkWindow 上没有这个问题。 */
static gboolean on_bg_draw(GtkWidget *w, cairo_t *cr, gpointer data) {
    MainWin *mw = (MainWin *)data;
    if (!mw || !mw->view.show_bg || !mw->bg) return FALSE;

    GtkAllocation a;
    gtk_widget_get_allocation(w, &a);
    if (a.width <= 1 || a.height <= 1) return FALSE;

    const Theme *t = theme_by_id(mw->view.theme);

    /* 用当月中天的日期取图案：整月固定一张，翻月才换 */
    GdkPixbuf *pb = bg_pixbuf_for(mw->bg, mw->view_year, mw->view_month, 15);
    if (pb) bg_draw_centered(cr, pb, 0, 0, a.width, a.height, t->card, 0.55);

    /* 纹样之后覆一层纸色薄纱。这一步很关键：
     * 格子本身在 CSS 里是透明的，若不压纱，格间距（gap）会露出
     * 未经稀释的纹样，形成一条条比格子内部更深的竖线；压纱后整块
     * 区域的浓度一致，gap 与格子内部无缝衔接。 */
    bg_paint_veil(cr, t->card, 0.62, 0, 0, a.width, a.height);
    return FALSE;   /* 继续默认绘制，格子照常画在上面 */
}

/* 换主题：重新 load 一份样式表替换旧的 */
static void apply_theme(MainWin *mw, const char *id) {
    const Theme *t = theme_by_id(id);
    snprintf(mw->view.theme, sizeof(mw->view.theme), "%s", t->id);

    char *css = theme_make_css(t);
    GtkCssProvider *p = gtk_css_provider_new();
    GError *err = NULL;
    gtk_css_provider_load_from_data(p, css, -1, &err);
    if (err) {
        g_warning("主题样式表解析失败: %s", err->message);
        g_clear_error(&err);
    }
    g_free(css);

    GdkScreen *scr = gtk_widget_get_screen(mw->win);
    if (mw->css) {
        gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(mw->css));
        g_object_unref(mw->css);
    }
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    mw->css = p;
}


static void rebuild_grid(MainWin *mw) {
    mainwin_clear_box(mw->grid);
    if (!mw->month_data) return;

    int fw = json_get_int(mw->month_data, "firstWeekday");
    int nd = json_get_int(mw->month_data, "daysInMonth");
    const Json *days = json_get(mw->month_data, "days");
    if (nd <= 0 || json_len(days) < nd) nd = json_len(days);

    /* 前导空白格，让 1 号落在正确的星期列 */
    for (int i = 0; i < fw; i++) {
        GtkWidget *e = gtk_label_new("");
        gtk_widget_set_size_request(e, 1, 1);
        gtk_grid_attach(GTK_GRID(mw->grid), e, i, 0, 1, 1);
    }

    for (int i = 0; i < nd; i++) {
        const Json *day = json_at(days, i);
        if (!day) break;
        int cell = fw + i;

        GtkWidget *btn = gtk_button_new();
        gtk_widget_set_name(btn, "cell");
        gtk_button_set_relief(GTK_BUTTON(btn), GTK_RELIEF_NONE);
        /* 只给最小尺寸，让网格均分撑满可用空间 */
        gtk_widget_set_size_request(btn, 62, 54);
        gtk_widget_set_hexpand(btn, TRUE);
        gtk_widget_set_vexpand(btn, TRUE);
        fill_cell(mw, btn, day);
        g_signal_connect(btn, "clicked", G_CALLBACK(on_day_clicked), NULL);
        gtk_grid_attach(GTK_GRID(mw->grid), btn, cell % 7, cell / 7, 1, 1);
    }

    gtk_widget_show_all(mw->grid);
    apply_bg_class(mw);
    /* 背景随月份变化，强制重画 */
    if (mw->gridwrap) gtk_widget_queue_draw(mw->gridwrap);
}

/* 更新月份标题 */
static void update_title(MainWin *mw) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%d 年 %d 月", mw->view_year, mw->view_month);
    gtk_label_set_text(GTK_LABEL(mw->ym_label), buf);
}

/* 真正加载某月数据并渲染（调用时缓存应已热） */
static void load_month_now(MainWin *mw, int y, int m) {
    if (mw->month_data) { json_free(mw->month_data); mw->month_data = NULL; }

    char *js = engine_month_json(mw->engine, y, m);
    mw->month_data = json_parse(js, NULL, 0);
    free(js);

    mw->month_loaded = (mw->month_data != NULL);
    rebuild_grid(mw);
}

/* 分片预热回调：每次算几天，算完再取数 */
static gboolean warm_tick(gpointer data) {
    MainWin *mw = (MainWin *)data;
    int nd = days_in_month(mw->view_year, mw->view_month);

    if (mw->warm_day <= nd) {
        engine_warm_slice(mw->engine, mw->view_year, mw->view_month,
                          mw->warm_day, WARM_SLICE_DAYS);
        mw->warm_day += WARM_SLICE_DAYS;
        return G_SOURCE_CONTINUE;
    }

    /* 预热完成，正式取数（全部命中缓存） */
    mw->warm_id = 0;
    load_month_now(mw, mw->view_year, mw->view_month);
    return G_SOURCE_REMOVE;
}

/* 切月：先清空网格，再分片预热，预热完成后渲染。
 * 这样界面永不冻结，首屏约 1 秒内逐步出现完整月历。 */
static void switch_month(MainWin *mw, int y, int m) {
    while (m < 1) { m += 12; y--; }
    while (m > 12) { m -= 12; y++; }

    mw->view_year = y;
    mw->view_month = m;
    update_title(mw);

    /* 选中日若不在新月份里，自动落到该月：当月选今天，跨月选 1 号。
     * 否则右侧会显示别的月份的日子，与左侧网格对不上。 */
    int sel_y = 0, sel_m = 0, sel_d = 0;
    if (sscanf(mw->selected, "%d-%d-%d", &sel_y, &sel_m, &sel_d) != 3 ||
        sel_y != y || sel_m != m) {
        GDateTime *now = g_date_time_new_now_local();
        int ty = g_date_time_get_year(now), tm = g_date_time_get_month(now);
        g_date_time_unref(now);
        if (ty == y && tm == m) today_ymd(mw->selected, sizeof(mw->selected));
        else snprintf(mw->selected, sizeof(mw->selected), "%04d-%02d-01", y, m);
    }

    if (mw->warm_id) { g_source_remove(mw->warm_id); mw->warm_id = 0; }

    /* 清掉旧数据，网格留白，避免显示上个月的内容 */
    if (mw->month_data) { json_free(mw->month_data); mw->month_data = NULL; }
    mw->month_loaded = 0;
    mainwin_clear_box(mw->grid);

    /* 详情区跟着换成新选中的日期，不必等月历预热完成 */
    render_detail(mw, mw->selected);

    mw->warm_day = 1;
    mw->warm_id = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, warm_tick, mw, NULL);
}

static void on_prev(GtkButton *b, gpointer data) {
    (void)b;
    MainWin *mw = (MainWin *)data;
    switch_month(mw, mw->view_year, mw->view_month - 1);
}

static void on_next(GtkButton *b, gpointer data) {
    (void)b;
    MainWin *mw = (MainWin *)data;
    switch_month(mw, mw->view_year, mw->view_month + 1);
}

static void go_today(MainWin *mw) {
    GDateTime *dt = g_date_time_new_now_local();
    int y = g_date_time_get_year(dt), m = g_date_time_get_month(dt);
    g_date_time_unref(dt);

    /* switch_month 里会判断"选中的日期是否在新月份"，今天必然同月，
     * 于是它自己就会把 selected 设成今天并刷新详情，这里不用再补。 */
    switch_month(mw, y, m);
}

static void on_today(GtkButton *b, gpointer data) {
    (void)b;
    go_today((MainWin *)data);
}

static void on_festivals(GtkButton *b, gpointer data) {
    (void)b;
    mainwin_open_festivals((MainWin *)data);
}

/* 键盘：←/→ 翻月，T 回今天 */
static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer data) {
    (void)w;
    MainWin *mw = (MainWin *)data;
    switch (e->keyval) {
    case GDK_KEY_Left:  case GDK_KEY_Page_Up:
        switch_month(mw, mw->view_year, mw->view_month - 1);
        return TRUE;
    case GDK_KEY_Right: case GDK_KEY_Page_Down:
        switch_month(mw, mw->view_year, mw->view_month + 1);
        return TRUE;
    case GDK_KEY_t: case GDK_KEY_T: case GDK_KEY_Home:
        go_today(mw);
        return TRUE;
    default:
        return FALSE;
    }
}

/* 关闭窗口只隐藏：程序要继续在托盘/挂件驻留 */
static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e; (void)data;
    gtk_widget_hide(w);
    return TRUE;
}

/* ---------- 创建 ---------- */


/* ---------- 显示设置 ---------- */

/* 把设置持久化到 config 目录下的 view.json，下次启动沿用 */
static char *view_cfg_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *p = g_build_filename(dir, "view.json", NULL);
    g_free(dir);
    return p;
}

static void save_view(MainWin *mw) {
    char *path = view_cfg_path();
    char buf[512];
    snprintf(buf, sizeof(buf),
        "{\"lunar\":%s,\"tibetan\":%s,\"fest\":%s,\"bg\":%s,\"theme\":\"%s\"}\n",
        mw->view.show_lunar ? "true" : "false",
        mw->view.show_tibetan ? "true" : "false",
        mw->view.show_fest ? "true" : "false",
        mw->view.show_bg ? "true" : "false",
        mw->view.theme);
    g_file_set_contents(path, buf, -1, NULL);
    g_free(path);
}

static void load_view(MainWin *mw) {
    /* 默认全开，与旧 Web 版首次打开的状态一致 */
    mw->view.show_lunar = 1;
    mw->view.show_tibetan = 1;
    mw->view.show_fest = 1;
    mw->view.show_bg = 1;
    snprintf(mw->view.theme, sizeof(mw->view.theme), "%s", theme_default()->id);

    char *path = view_cfg_path();
    char *txt = NULL;
    if (g_file_get_contents(path, &txt, NULL, NULL) && txt) {
        Json *j = json_parse(txt, NULL, 0);
        if (j) {
            if (json_get(j, "lunar")) mw->view.show_lunar = json_get_bool(j, "lunar");
            if (json_get(j, "tibetan")) mw->view.show_tibetan = json_get_bool(j, "tibetan");
            if (json_get(j, "fest")) mw->view.show_fest = json_get_bool(j, "fest");
            if (json_get(j, "bg")) mw->view.show_bg = json_get_bool(j, "bg");
            const char *th = json_get_str(j, "theme");
            if (th[0]) snprintf(mw->view.theme, sizeof(mw->view.theme), "%s", th);
            json_free(j);
        }
        g_free(txt);
    }
    g_free(path);
}

void mainwin_get_view(MainWin *mw, MainWinView *out) {
    if (!mw || !out) return;
    *out = mw->view;
}

void mainwin_set_view(MainWin *mw, const MainWinView *v) {
    if (!mw || !v) return;
    int theme_changed = strcmp(mw->view.theme, v->theme) != 0;
    mw->view = *v;
    if (theme_changed) apply_theme(mw, mw->view.theme);
    save_view(mw);

    /* 行数变了要重排格子，所以整个网格重建，不是只改样式 */
    rebuild_grid(mw);
    if (mw->gridwrap) gtk_widget_queue_draw(mw->gridwrap);
}

/* ---------- 工具栏回调 ---------- */

static void on_toggle_lunar(GtkCheckMenuItem *i, gpointer d) {
    MainWin *mw = (MainWin *)d;
    mw->view.show_lunar = gtk_check_menu_item_get_active(i) ? 1 : 0;
    save_view(mw); rebuild_grid(mw);
}
static void on_toggle_tibetan(GtkCheckMenuItem *i, gpointer d) {
    MainWin *mw = (MainWin *)d;
    mw->view.show_tibetan = gtk_check_menu_item_get_active(i) ? 1 : 0;
    save_view(mw); rebuild_grid(mw);
}
static void on_toggle_fest(GtkCheckMenuItem *i, gpointer d) {
    MainWin *mw = (MainWin *)d;
    mw->view.show_fest = gtk_check_menu_item_get_active(i) ? 1 : 0;
    save_view(mw); rebuild_grid(mw);
}
static void on_toggle_bg(GtkCheckMenuItem *i, gpointer d) {
    MainWin *mw = (MainWin *)d;
    mw->view.show_bg = gtk_check_menu_item_get_active(i) ? 1 : 0;
    save_view(mw);
    apply_bg_class(mw);
    if (mw->gridwrap) gtk_widget_queue_draw(mw->gridwrap);
}
static void on_pick_theme(GtkCheckMenuItem *i, gpointer d) {
    MainWin *mw = (MainWin *)d;
    if (!gtk_check_menu_item_get_active(i)) return;
    const char *id = (const char *)g_object_get_data(G_OBJECT(i), "tid");
    if (!id) return;
    apply_theme(mw, id);
    save_view(mw);
}

/* 生成"历法"菜单：三个勾选项，对应旧 Web 版的三个 checkbox */
static GtkWidget *build_view_menu(MainWin *mw) {
    GtkWidget *menu = gtk_menu_new();

    GtkWidget *i = gtk_check_menu_item_new_with_label("农历");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), mw->view.show_lunar);
    g_signal_connect(i, "toggled", G_CALLBACK(on_toggle_lunar), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), i);

    i = gtk_check_menu_item_new_with_label("藏历");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), mw->view.show_tibetan);
    g_signal_connect(i, "toggled", G_CALLBACK(on_toggle_tibetan), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), i);

    i = gtk_check_menu_item_new_with_label("节日");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), mw->view.show_fest);
    g_signal_connect(i, "toggled", G_CALLBACK(on_toggle_fest), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), i);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    i = gtk_check_menu_item_new_with_label("背景纹样");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), mw->view.show_bg);
    g_signal_connect(i, "toggled", G_CALLBACK(on_toggle_bg), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), i);

    gtk_widget_show_all(menu);
    return menu;
}

/* 配色菜单：四套纸张基调 */
static GtkWidget *build_theme_menu(MainWin *mw) {
    GtkWidget *menu = gtk_menu_new();
    GSList *group = NULL;
    const Theme *all = theme_all();
    for (int i = 0; i < theme_count(); i++) {
        GtkWidget *it = gtk_radio_menu_item_new_with_label(group, all[i].name);
        group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(it));
        g_object_set_data_full(G_OBJECT(it), "tid", g_strdup(all[i].id), g_free);
        if (strcmp(all[i].id, mw->view.theme) == 0)
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), TRUE);
        g_signal_connect(it, "toggled", G_CALLBACK(on_pick_theme), mw);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }
    gtk_widget_show_all(menu);
    return menu;
}

/* ---------- 创建 ---------- */

MainWin *mainwin_create(Engine *engine) {
    MainWin *mw = g_new0(MainWin, 1);
    mw->engine = engine;
    load_view(mw);

    /* 资源根目录：优先源码树里的 assets，其次安装位置 */
    {
        char *exe = g_file_read_link("/proc/self/exe", NULL);
        char *exedir = exe ? g_path_get_dirname(exe) : g_strdup(g_get_current_dir());
        char *cand = g_build_filename(exedir, "assets", NULL);
        if (g_file_test(cand, G_FILE_TEST_IS_DIR)) mw->asset_dir = cand;
        else {
            g_free(cand);
            /* 安装布局：<prefix>/bin/luntib → <prefix>/share/luntib */
            char *up = g_build_filename(exedir, "..", "share", "luntib", NULL);
            char *canon = g_canonicalize_filename(up, NULL);
            if (g_file_test(canon, G_FILE_TEST_IS_DIR)) mw->asset_dir = canon;
            else { g_free(canon); mw->asset_dir = g_strdup("assets"); }
            g_free(up);
        }
        g_free(exedir);
        if (exe) g_free(exe);
    }
    mw->bg = bg_new(mw->asset_dir);

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    mw->win = win;
    gtk_window_set_title(GTK_WINDOW(win), "藏汉双历");
    gtk_window_set_default_size(GTK_WINDOW(win), 880, 620);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
    gtk_window_set_icon_name(GTK_WINDOW(win), "luntib");
    g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), mw);
    g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), mw);

    /* 样式表要等窗口存在后才有 screen 可用 */
    apply_theme(mw, mw->view.theme);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "mwroot");
    gtk_container_add(GTK_CONTAINER(win), root);

    /* ---- 顶栏：‹ 年月 › ... [今天] [历法▾] [配色▾] [节日管理] ---- */
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_name(top, "topbar");
    gtk_box_pack_start(GTK_BOX(root), top, FALSE, FALSE, 0);

    GtkWidget *prev = gtk_button_new_with_label("‹");
    gtk_widget_set_name(prev, "nav");
    g_signal_connect(prev, "clicked", G_CALLBACK(on_prev), mw);
    gtk_box_pack_start(GTK_BOX(top), prev, FALSE, FALSE, 0);

    mw->ym_label = gtk_label_new("");
    gtk_widget_set_name(mw->ym_label, "ymlabel");
    gtk_box_pack_start(GTK_BOX(top), mw->ym_label, FALSE, FALSE, 0);

    GtkWidget *next = gtk_button_new_with_label("›");
    gtk_widget_set_name(next, "nav");
    g_signal_connect(next, "clicked", G_CALLBACK(on_next), mw);
    gtk_box_pack_start(GTK_BOX(top), next, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(top), gtk_label_new(""), TRUE, TRUE, 0);

    mw->today_btn = gtk_button_new_with_label("回到今天");
    gtk_widget_set_name(mw->today_btn, "pill");
    g_signal_connect(mw->today_btn, "clicked", G_CALLBACK(on_today), mw);
    gtk_box_pack_start(GTK_BOX(top), mw->today_btn, FALSE, FALSE, 0);

    /* 历法显示：下拉开关（旧版是三个 checkbox，这里收进菜单省横向空间） */
    GtkWidget *vmb = gtk_menu_button_new();
    gtk_widget_set_name(vmb, "pill");
    gtk_button_set_label(GTK_BUTTON(vmb), "历法 ▾");
    gtk_widget_set_tooltip_text(vmb, "显示或隐藏农历 / 藏历 / 节日");
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(vmb), build_view_menu(mw));
    gtk_box_pack_start(GTK_BOX(top), vmb, FALSE, FALSE, 0);

    GtkWidget *tmb = gtk_menu_button_new();
    gtk_widget_set_name(tmb, "pill");
    gtk_button_set_label(GTK_BUTTON(tmb), "配色 ▾");
    gtk_widget_set_tooltip_text(tmb, "切换纸张配色");
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(tmb), build_theme_menu(mw));
    gtk_box_pack_start(GTK_BOX(top), tmb, FALSE, FALSE, 0);

    GtkWidget *fb = gtk_button_new_with_label("节日管理");
    gtk_widget_set_name(fb, "pill");
    g_signal_connect(fb, "clicked", G_CALLBACK(on_festivals), mw);
    gtk_box_pack_start(GTK_BOX(top), fb, FALSE, FALSE, 0);

    /* ---- 主体：左网格 + 右详情 ---- */
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(root), body, TRUE, TRUE, 0);

    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(body), left, TRUE, TRUE, 0);

    /* 星期表头（与网格同列宽） */
    GtkWidget *wh = gtk_grid_new();
    gtk_widget_set_name(wh, "weekhead");
    gtk_grid_set_column_homogeneous(GTK_GRID(wh), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(wh), CELL_SPACING);
    gtk_widget_set_margin_start(wh, GRID_PAD);
    gtk_widget_set_margin_end(wh, GRID_PAD);
    static const char *WN[] = {"日", "一", "二", "三", "四", "五", "六"};
    for (int i = 0; i < 7; i++) {
        GtkWidget *l = gtk_label_new(WN[i]);
        gtk_widget_set_halign(l, GTK_ALIGN_START);
        gtk_widget_set_margin_start(l, 6);
        if (i == 0 || i == 6)
            gtk_style_context_add_class(gtk_widget_get_style_context(l), "we");
        gtk_grid_attach(GTK_GRID(wh), l, i, 0, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(left), wh, FALSE, FALSE, 0);

    /* 网格区：背景纹样直接画在网格的 draw 前置阶段（见 on_bg_draw），
     * 不套 GtkOverlay —— overlay 的叠加子控件有独立 GdkWindow，
     * 离屏渲染时画不出来，无法验证效果。 */
    GtkWidget *grid = gtk_grid_new();
    mw->grid = grid;
    mw->gridwrap = grid;
    gtk_widget_set_name(grid, "calgrid");
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid), CELL_SPACING);
    gtk_grid_set_row_spacing(GTK_GRID(grid), CELL_SPACING);
    gtk_widget_set_margin_start(grid, GRID_PAD);
    gtk_widget_set_margin_end(grid, GRID_PAD);
    gtk_widget_set_margin_bottom(grid, 12);
    g_signal_connect(grid, "draw", G_CALLBACK(on_bg_draw), mw);
    gtk_box_pack_start(GTK_BOX(left), grid, TRUE, TRUE, 0);

    /* 右侧详情（可滚动） */
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(sw, 268, -1);
    gtk_box_pack_end(GTK_BOX(body), sw, FALSE, FALSE, 0);

    GtkWidget *detail = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    mw->detail_box = detail;
    gtk_widget_set_name(detail, "detail");
    gtk_container_add(GTK_CONTAINER(sw), detail);

    /* 初始定位到今天 */
    GDateTime *dt = g_date_time_new_now_local();
    mw->view_year = g_date_time_get_year(dt);
    mw->view_month = g_date_time_get_month(dt);
    g_date_time_unref(dt);
    today_ymd(mw->selected, sizeof(mw->selected));
    update_title(mw);

    return mw;
}

void mainwin_destroy(MainWin *mw) {
    if (!mw) return;
    if (mw->warm_id) { g_source_remove(mw->warm_id); mw->warm_id = 0; }
    if (mw->upc_id) { g_source_remove(mw->upc_id); mw->upc_id = 0; }
    if (mw->fest_dlg) { festdlg_destroy(mw->fest_dlg); mw->fest_dlg = NULL; }
    if (mw->month_data) { json_free(mw->month_data); mw->month_data = NULL; }
    if (mw->upc_data) { json_free(mw->upc_data); mw->upc_data = NULL; }
    if (mw->css) {
        GdkScreen *scr = mw->win ? gtk_widget_get_screen(mw->win)
                                 : gdk_screen_get_default();
        if (scr) gtk_style_context_remove_provider_for_screen(
            scr, GTK_STYLE_PROVIDER(mw->css));
        g_object_unref(mw->css);
        mw->css = NULL;
    }
    if (mw->bg) { bg_free(mw->bg); mw->bg = NULL; }
    g_free(mw->asset_dir);
    if (mw->win) gtk_widget_destroy(mw->win);
    g_free(mw);
}

void mainwin_show(MainWin *mw) {
    if (!mw) return;
    /* 首次显示才加载数据，避免启动时白算 */
    if (!mw->month_loaded && !mw->warm_id) {
        go_today(mw);
    }
    gtk_widget_show_all(mw->win);
    gtk_window_present(GTK_WINDOW(mw->win));
}

void mainwin_refresh(MainWin *mw) {
    if (!mw) return;
    /* 只重载日历与详情：节日改了，这一天可能新增/减少了节日 */
    load_month_now(mw, mw->view_year, mw->view_month);
    render_detail(mw, mw->selected);
}

void mainwin_goto(MainWin *mw, int year, int month) {
    if (!mw) return;
    switch_month(mw, year, month);
}

GtkWidget *mainwin_widget(MainWin *mw) {
    return mw ? mw->win : NULL;
}

Engine *mainwin_engine(MainWin *mw) {
    return mw ? mw->engine : NULL;
}

void mainwin_open_festivals(MainWin *mw) {
    if (!mw) return;
    if (!mw->fest_dlg) {
        mw->fest_dlg = festdlg_create(mw);
        /* 对话框自己销毁时把这里的指针清空，避免悬空 */
        festdlg_set_owner_ptr(mw->fest_dlg, &mw->fest_dlg);
    }
    festdlg_present(mw->fest_dlg);
}
