/* mainwin.c —— 主窗口：月历网格 + 当日详情
 *
 * 布局：
 *   ┌──────────────────────────────────────────────┐
 *   │ [今][月][周][日] «‹◂ 2026年12月 ▸›» [挂][显][跳][☰]     │  顶栏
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
 *   双击格子   月历→周历→日历逐级下钻
 *   单尖角/红三角/双尖角  翻月 / 按天翻 / 翻年（均为统一风格 PNG 图标）
 *   ←/→        按当前视图单位翻动（周/日视图逐周/逐日）  T  回到今天
 *   关闭窗口   只隐藏，程序继续在托盘/挂件驻留
 */
#include "mainwin.h"
#include "version.h"
#include "json.h"
#include "festdlg.h"
#include "quotedlg.h"
#include "settingsdlg.h"
#include "widgetdlg.h"
#include "tododlg.h"
#include "memodlg.h"
#include "todo.h"
#include "todoview.h"
#include "quotes.h"
#include "feststyle.h"
#include "detailstyle.h"
#include "iconstyle.h"
#include "jieqi.h"
#include "bg.h"
#include "widget.h"
#include "panelview.h"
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
    GtkWidget *week_head;     /* 月视图顶部星期表头（随每周第一天重排） */
    GtkWidget *gridwrap;      /* 网格 + 背景叠层的容器（背景画在它上面） */
    GtkWidget *detail_box;    /* 右侧详情容器 */
    GtkWidget *ym_label;      /* "2026 年 12 月" */
    GtkWidget *today_btn;     /* 回到今天（最左日历图标） */
    GtkWidget *view_month_btn;/* 月历视图切换图标 */
    GtkWidget *view_week_btn; /* 周历视图切换图标 */
    GtkWidget *view_day_btn;  /* 日历（日）视图切换图标 */
    GtkWidget *jump_btn;      /* 跳转到指定日期图标 */
    GtkWidget *display_btn;   /* 显示项显隐图标 */
    GtkWidget *panel_btn;     /* 桌面浮窗 / 面板挂靠 显隐图标（显示项左边） */
    GtkWidget *memo_btn;      /* 备忘录（Markdown 随手记）入口 */
    GtkWidget *todo_btn;      /* 待办事项管理入口 */
    gboolean show_todo;       /* 主界面三视图是否显示待办（需求5显示菜单控制） */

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
    void *quote_dlg;          /* 提示语管理对话框 QuoteDlg*（懒创建） */
    void *settings_dlg;       /* 系统设置对话框 SettingsDlg*（懒创建） */
    void *todo_dlg;           /* 待办事项对话框 TodoDlg*（懒创建） */
    WidgetCfgDlg *widget_cfg_dlg; /* 独立浮窗配置页（懒创建） */
    TodoStore *todos;         /* 待办数据（与浮窗共享文件） */
    TodoViewModel *tv;        /* 待办显示配置（类型颜色等，与浮窗共享文件） */
    Quotes *quotes;           /* 提示语语料模型（供对话框读写） */
    FestStyleModel *fest;     /* 节日字体/颜色配置（供浮窗/月历/详情共用） */

    /* ---- 显示设置 ---- */
    MainWinView view;
    MainViewMode mode;        /* 月 / 周 / 日 */
    gboolean show_detail;     /* 右侧详情栏是否展开 */
    BgSet *bg;                /* 背景纹样素材集（懒加载） */
    JieqiModel *jieqi;        /* 二十四节气显示/提醒/颜色配置 */
    DetailStyleModel *dstyle; /* 「当日详情」独立字体/字号配置 */
    GtkCssProvider *css;      /* 当前主题的样式表，切主题时替换 */
    GtkCssProvider *fest_css; /* 节日字体/颜色覆盖样式（高优先级） */
    GtkCssProvider *detail_css; /* 当日详情字体/字号覆盖样式（更高优先级） */
    char *asset_dir;          /* 资源根目录，用于找 daily/ 背景图 */

    /* ---- 视图容器 ---- */
    GtkWidget *month_view;    /* 月视图（星期表头 + 网格） */
    GtkWidget *week_view;     /* 周视图容器 */
    GtkWidget *day_view;      /* 日视图容器 */
    GtkWidget *detail_sw;     /* 右侧详情滚动窗，折叠时整体隐藏 */
    GtkWidget *detail_expand; /* 详情栏收起后，右缘的「展开」窄条按钮 */
    GtkWidget *hamburger;     /* 右上角 ☰ 菜单按钮 */
    GtkWidget *week_grid;     /* 周视图的格子容器 */
    GtkWidget *day_box;       /* 日视图的详情容器 */
    MainWinNotifyFn notify_cb;/* 桌面通知回调（tray 注册） */
    void *notify_data;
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
                   const char *color, const char *vname) {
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
    if (vname) gtk_widget_set_name(v, vname);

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

/* 带节气专属小图标的「键 值」行 */
static void add_jieqi_kv(MainWin *mw, GtkWidget *box, const char *key,
                         const char *val, const char *color) {
    if (!val || !*val) return;
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GdkPixbuf *jpb = iconstyle_pixbuf(FESTK_JIEQI, color, 14);
    if (jpb)
        gtk_box_pack_start(GTK_BOX(row),
                           gtk_image_new_from_pixbuf(jpb), FALSE, FALSE, 0);
    GtkWidget *k = gtk_label_new(key);
    gtk_widget_set_name(k, "dkey");
    gtk_widget_set_size_request(k, 40, -1);
    gtk_label_set_xalign(GTK_LABEL(k), 0.0);
    gtk_box_pack_start(GTK_BOX(row), k, FALSE, FALSE, 0);

    GtkWidget *v = gtk_label_new(NULL);
    gchar *m = g_markup_printf_escaped("<span foreground='%s'>%s</span>", color, val);
    gtk_label_set_markup(GTK_LABEL(v), m);
    g_free(m);
    gtk_widget_set_name(v, "djieqi");
    gtk_label_set_xalign(GTK_LABEL(v), 0.0);
    gtk_box_pack_start(GTK_BOX(row), v, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 1);
}

/* 某类别当前生效色：优先该类别自定义色，其次默认语义色（随主题 ink 变化）。
 * 节气额外兼容 jieqi.json 里的旧版自定义颜色，避免老配置突然失效。 */
static const char *kind_color(MainWin *mw, FestKind k) {
    const Theme *t = theme_by_id(mw->view.theme);
    const char *c = feststyle_kind_color(mw->fest, k, t);
    if (k == FESTK_JIEQI) {
        const FestStyle *r = feststyle_rule(mw->fest, k);
        const JieqiCfg *jc = jieqi_get(mw->jieqi);
        if (jc && jc->color[0] && (!r || !r->color[0])) c = jc->color;
    }
    return c;
}

/* 某类别是否应当显示：先受「显示节日」总开关约束，再受该类别的显示开关约束。
 * 自定义节日（生日/纪念日）不属于 13 类，只跟随总开关。 */
static gboolean fest_shown(MainWin *mw, FestKind k) {
    if (!mw || !mw->view.show_fest) return FALSE;
    if (k >= 0 && k < FESTK_COUNT && !feststyle_kind_visible(mw->fest, k))
        return FALSE;
    return TRUE;
}

/* 详情节日行的分类标签文字 */
static const char *fest_category_tag(const char *cal, const char *category,
                                     int custom, const char *type) {
    if (custom) {
        if (type && strcmp(type, "memorial") == 0) return "纪念日";
        if (type && strcmp(type, "birthday") == 0) return "生日";
        return "自定义";
    }
    if (category && strcmp(category, "jieqi") == 0) return "节气";
    if (category && strcmp(category, "han") == 0) return "汉传";
    if (category && strcmp(category, "hanfast") == 0) return "汉传斋日";
    if (category && strcmp(category, "tibspecial") == 0) return "藏传";
    if (category && strcmp(category, "solar") == 0) return "公历";
    if (cal && strcmp(cal, "tibetan") == 0) return "藏历";
    if (cal && strcmp(cal, "jieqi") == 0) return "节气";
    if (cal && strcmp(cal, "solar") == 0) return "公历";
    return "农历";
}

/* 详情区的一个节日条目：统一风格小图标 + 名称 + 分类标签 + 说明行。
 * 颜色、字体、字号全部按该节日所属类别取（自定义节日用全局兜底样式），
 * 与月历/周历/日视图/浮窗保持一致。 */
static void add_detail_fest(MainWin *mw, GtkWidget *box, const Json *f) {
    const char *name = json_get_str(f, "name");
    const char *cal = json_get_str(f, "calendar");
    const char *category = json_get_str(f, "category");
    const char *type = json_get_str(f, "type");
    const char *icon = json_get_str(f, "icon");
    int custom = json_get_int(f, "custom");
    int quiet = json_get_int(f, "quiet");

    FestKind kind = iconstyle_kind_for_fest(cal, category, custom);
    int ik = custom ? iconstyle_icon_kind(icon, type) : FESTK_COUNT;
    const char *color = custom ? iconstyle_custom_color(icon, type)
                               : kind_color(mw, kind);
    const char *tag = fest_category_tag(cal, category, custom, type);
    const FestStyle *rst = custom ? feststyle_get(mw->fest)
                                  : feststyle_rule(mw->fest, kind);
    if (custom && rst && rst->color[0]) color = rst->color;
    char fam[96] = "";
    /* 当日详情独立字体优先；未配置时沿用该节日所属类别的字体 */
    const char *dfont = detailstyle_font(mw->dstyle);
    if (dfont[0]) feststyle_sanitize_font(dfont, fam, sizeof(fam));
    else if (rst && rst->font[0]) feststyle_sanitize_font(rst->font, fam, sizeof(fam));
    double dscale = detailstyle_scale(mw->dstyle);

    GString *open = g_string_new(NULL);
    g_string_append_printf(open, "<span foreground='%s' weight='bold'", color);
    if (fam[0]) g_string_append_printf(open, " font_family='%s'", fam);
    if (rst && rst->size > 0)
        g_string_append_printf(open, " size='%d'",
                               (int)((double)rst->size * dscale * 1024 + 0.5));
    else if (dscale != 1.0)
        g_string_append_printf(open, " size='%d'", (int)(13.5 * dscale * 1024 + 0.5));
    g_string_append(open, ">");

    /* 类别标签小字随详情字号等比缩放（Pango 的 size='small' 是绝对值，不受 CSS 影响） */
    char tag_open[96];
    if (dscale != 1.0)
        snprintf(tag_open, sizeof(tag_open), "<span foreground='#9a9083' size='%d'>",
                 (int)(10.0 * dscale * 1024 + 0.5));
    else
        snprintf(tag_open, sizeof(tag_open), "<span foreground='#9a9083' size='small'>");

    /* 注意：open->str 是未转义的 <span …> 开标签，不能塞进
     * g_markup_printf_escaped（会被转义成 &lt;span… 导致整行消失）。 */
    char *ename = g_markup_escape_text(name, -1);
    gchar *m = g_strdup_printf(
        "%s%s</span>"
        "%s　%s</span>",
        open->str, ename, tag_open, tag);
    g_free(ename);
    g_string_free(open, TRUE);

    GdkPixbuf *pb = custom
        ? (ik != FESTK_COUNT ? iconstyle_pixbuf(ik, color, 14) : NULL)
        : iconstyle_pixbuf(kind, color, 14);
    GtkWidget *l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), m);
    if (pb) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
        gtk_box_pack_start(GTK_BOX(row), gtk_image_new_from_pixbuf(pb), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), l, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    } else {
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    }
    gtk_label_set_xalign(GTK_LABEL(l), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_widget_set_name(l, "dfest");
    const char *cls = iconstyle_kind_class(kind);
    if (cls[0]) gtk_style_context_add_class(gtk_widget_get_style_context(l), cls);
    /* 静斋类（汉传每月斋日）在详情里弱化显示 */
    if (quiet) {
        gtk_widget_set_name(l, "dquiet");
        gtk_style_context_add_class(gtk_widget_get_style_context(l), "quiet");
    }
    g_free(m);
}

static void render_detail(MainWin *mw, const char *ymd);
static void rebuild_grid(MainWin *mw);
static void rebuild_week(MainWin *mw);
static void rebuild_day(MainWin *mw);
static void schedule_upcoming(MainWin *mw, const char *ymd);
static void update_title(MainWin *mw);
static void save_view(MainWin *mw);
static void switch_month(MainWin *mw, int y, int m);
static void ensure_month_loaded(MainWin *mw);
static void on_detail_toggle(GtkCheckMenuItem *it, gpointer data);
static void on_mode_radio(GtkCheckMenuItem *it, gpointer data);
static void sync_detail_menu_check(MainWin *mw, gboolean on);
static void sync_mode_menu_radio(MainWin *mw);
static void on_detail_collapse(GtkButton *b, gpointer data);
static void on_detail_expand(GtkButton *b, gpointer data);
static void on_menu_quotes(GtkMenuItem *it, gpointer data);
static void on_settings_changed(void *data);
static void on_todo_dlg_changed(void *data);
static GPtrArray *todos_for_day(MainWin *mw, const char *ymd);
static void on_cell_todo_click(GtkButton *b, gpointer data);

/* 把某日详情渲染到指定容器。右侧详情栏与「日视图」共用这一套渲染，
 * async_upcoming=1 时占位并在 idle 里补算近期节日（详情栏），日视图可关掉。 */
/* 详情区（日视图/右侧栏）的待办区块：图标 + 标题 + 概要，点击弹详情。
 * 需求：日视图待办显示图标、标题和概要。 */
static void render_detail_todos(MainWin *mw, GtkWidget *box, const char *ymd) {
    if (!mw || !mw->show_todo) return;
    GPtrArray *arr = todos_for_day(mw, ymd);
    if (!arr || arr->len == 0) {
        if (arr) g_ptr_array_free(arr, TRUE);
        return;
    }
    const TodoViewCfg *tvc = mw->tv ? todoview_get(mw->tv) : NULL;
    add_sep(box);
    add_label(box, "待办事项", "dsection");
    for (guint i = 0; i < arr->len; i++) {
        const TodoItem *it = g_ptr_array_index(arr, i);
        FestKind tk = iconstyle_kind_for_todo((int)it->type);
        const char *color = todoview_color_for(tvc, (int)it->type);
        const char *col = (color && color[0]) ? color : kind_color(mw, tk);

        GtkWidget *tb = gtk_button_new();
        gtk_widget_set_name(tb, "dtodorow");
        gtk_button_set_relief(GTK_BUTTON(tb), GTK_RELIEF_NONE);
        GtkWidget *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GdkPixbuf *tpb = iconstyle_pixbuf(tk, col, 14);
        if (tpb)
            gtk_box_pack_start(GTK_BOX(hb), gtk_image_new_from_pixbuf(tpb),
                               FALSE, FALSE, 0);

        GtkWidget *vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *tl = gtk_label_new(it->title);
        gtk_widget_set_name(tl, "dtodotitle");
        gtk_style_context_add_class(gtk_widget_get_style_context(tl),
            tk == FESTK_TODO_LONGTERM ? "long" :
            tk == FESTK_TODO_RECURRING ? "recur" : "daily");
        gtk_label_set_xalign(GTK_LABEL(tl), 0.0);
        gtk_label_set_ellipsize(GTK_LABEL(tl), PANGO_ELLIPSIZE_END);
        gtk_box_pack_start(GTK_BOX(vb), tl, FALSE, FALSE, 0);
        if (it->summary[0]) {
            GtkWidget *sl = gtk_label_new(it->summary);
            gtk_widget_set_name(sl, "dtodosummary");
            gtk_label_set_xalign(GTK_LABEL(sl), 0.0);
            gtk_label_set_ellipsize(GTK_LABEL(sl), PANGO_ELLIPSIZE_END);
            gtk_box_pack_start(GTK_BOX(vb), sl, FALSE, FALSE, 0);
        }
        if (it->done) gtk_style_context_add_class(gtk_widget_get_style_context(tl), "done");
        gtk_box_pack_start(GTK_BOX(hb), vb, TRUE, TRUE, 0);
        gtk_container_add(GTK_CONTAINER(tb), hb);

        g_object_set_data(G_OBJECT(tb), "mw", mw);
        g_object_set_data_full(G_OBJECT(tb), "tid", g_strdup(it->id), g_free);
        g_signal_connect(tb, "clicked", G_CALLBACK(on_cell_todo_click), NULL);
        gtk_box_pack_start(GTK_BOX(box), tb, FALSE, FALSE, 0);
    }
    g_ptr_array_free(arr, TRUE);
}

static void render_detail_into(MainWin *mw, GtkWidget *box, const char *ymd,
                               gboolean async_upcoming) {
    mainwin_clear_box(box);

    char *js = engine_day_json(mw->engine, ymd);
    Json *j = json_parse(js, NULL, 0);
    free(js);
    if (!j) {
        add_label(box, "（日期数据不可用）", "dwarn");
        return;
    }

    /* 公历抬头：字号随「当日详情」独立缩放 */
    double dscale = detailstyle_scale(mw->dstyle);
    const char *dfont = detailstyle_font(mw->dstyle);
    char szattr[40];
    if (dscale == 1.0)
        snprintf(szattr, sizeof(szattr), "size='x-large'");
    else
        snprintf(szattr, sizeof(szattr), "size='%d'",
                 (int)(19.0 * dscale * 1024 + 0.5));
    char head_open[256];
    if (dfont[0]) {
        char fam[96];
        feststyle_sanitize_font(dfont, fam, sizeof(fam));
        snprintf(head_open, sizeof(head_open),
                 "<span %s weight='bold' font_family='%s'>", szattr, fam);
    } else {
        snprintf(head_open, sizeof(head_open), "<span %s weight='bold'>", szattr);
    }
    char *hsolar = g_markup_escape_text(json_get_str(j, "solar"), -1);
    gchar *head = g_strdup_printf("%s%s</span>", head_open, hsolar);
    add_markup(box, head);
    g_free(head);
    g_free(hsolar);
    /* 公历抬头挂上类别名，让该类别的字体/字号设置对它也生效 */
    {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(box));
        if (ch) gtk_widget_set_name(GTK_WIDGET(g_list_last(ch)->data), "dbig");
        g_list_free(ch);
    }

    gchar *sub = g_markup_printf_escaped(
        "<span foreground='#8b8275'>%s%s</span>",
        json_get_str(j, "weekday"),
        json_get_bool(j, "isToday") ? "　· 今天" : "");
    add_markup(box, sub);
    g_free(sub);

    /* 今日节日：按历法上色，与月历格子里的颜色对应
     *   农历红、藏历蓝、自定义绿 —— 一眼能看出是哪种历法的节日 */
    const Json *fs = json_get(j, "festivals");
    if (json_len(fs) > 0) {
        gboolean any = FALSE;
        /* 重要节日在前、静斋类在后（引擎 festivalsOn 已按等级排好）；
         * 被停用或被类别显示开关隐藏的节日不显示。 */
        for (int i = 0; i < json_len(fs); i++) {
            const Json *f = json_at(fs, i);
            if (!f) continue;
            FestKind fk = iconstyle_kind_for_fest(json_get_str(f, "calendar"),
                                                 json_get_str(f, "category"),
                                                 json_get_int(f, "custom"));
            if (!fest_shown(mw, fk)) continue;
            if (!any) { add_sep(box); any = TRUE; }
            add_detail_fest(mw, box, f);
        }
    }

    /* 农历 */
    add_sep(box);
    add_kv(box, "农历", json_get_str(j, "lunarMonthDay"),
           kind_color(mw, FESTK_LUNAR), "dlunar");
    add_kv(box, "年", json_get_str(j, "lunarYear"),
           kind_color(mw, FESTK_LUNAR), "dlunar");
    add_kv(box, "干支", json_get_str(j, "ganZhi"), NULL, NULL);
    const JieqiCfg *jc = jieqi_get(mw->jieqi);
    if ((!jc || jc->show) && fest_shown(mw, FESTK_JIEQI)) {
        add_jieqi_kv(mw, box, "节气", json_get_str(j, "jieQi"),
                     kind_color(mw, FESTK_JIEQI));
        add_kv(box, "下节气", json_get_str(j, "nextJieQi"),
               kind_color(mw, FESTK_JIEQI), "djieqi");
    }

    /* 藏历 */
    add_sep(box);
    add_kv(box, "藏历", json_get_str(j, "tibetanMonthDay"),
           kind_color(mw, FESTK_TIBETAN), "dtib");
    add_kv(box, "绕迥", json_get_str(j, "tibetanYear"),
           kind_color(mw, FESTK_TIBETAN), "dtib");
    add_kv(box, "标记", json_get_str(j, "tibetanFlags"), NULL, NULL);

    /* 黄历 */
    char yi[256], ji[256];
    join_array(j, "yi", 6, yi, sizeof(yi));
    join_array(j, "ji", 6, ji, sizeof(ji));
    if (yi[0] || ji[0]) {
        add_sep(box);
        add_kv(box, "宜", yi, "#3f7a4e", NULL);
        add_kv(box, "忌", ji, "#9a5b5b", NULL);
    }
    add_kv(box, "冲煞", json_get_str(j, "chong"), NULL, NULL);
    add_kv(box, "纳音", json_get_str(j, "wuXing"), NULL, NULL);

    /* 待办事项：图标 + 标题 + 概要（日视图与右侧详情栏共用） */
    render_detail_todos(mw, box, ymd);

    /* 近期节日：
     * 这段要向前扫 45 天，冷态约 450ms（每天 10ms），热态才几毫秒。
     * 直接在这里算会让每次点日期都顿一下，所以先占位，交给 idle 回调补上。 */
    if (async_upcoming) {
        add_sep(box);
        add_label(box, "近期节日", "dsection");
        GtkWidget *ph = gtk_label_new("计算中…");
        gtk_widget_set_name(ph, "dloading");
        gtk_label_set_xalign(GTK_LABEL(ph), 0.0);
        gtk_box_pack_start(GTK_BOX(box), ph, FALSE, FALSE, 0);
        /* 记住这个占位标签，异步结果回来后替换它前面的同名区块 */
        g_object_set_data(G_OBJECT(box), "placeholder", ph);
    }

    json_free(j);
    gtk_widget_show_all(box);

    if (async_upcoming) schedule_upcoming(mw, ymd);
}

/* 右侧详情栏用的薄包装 */
static void render_detail(MainWin *mw, const char *ymd) {
    render_detail_into(mw, mw->detail_box, ymd, TRUE);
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
/* 按 mw->selected 同步月历网格里的选中样式（不重建网格） */
static void sync_selected_cell(MainWin *mw) {
    if (!mw || !mw->grid) return;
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

static void on_day_clicked(GtkButton *btn, gpointer data) {
    (void)data;
    MainWin *mw = (MainWin *)g_object_get_data(G_OBJECT(btn), "mw");
    const char *ymd = (const char *)g_object_get_data(G_OBJECT(btn), "ymd");
    if (!mw || !ymd) return;

    snprintf(mw->selected, sizeof(mw->selected), "%s", ymd);
    render_detail(mw, mw->selected);
    sync_selected_cell(mw);
}

/* 双击日期：月视图 → 周视图 → 日视图（日视图下只刷新详情）。
 * 单击仍由 on_day_clicked 负责选中；这里在第二次按下时先把选中日同步到
 * 被双击的格子，再切模式，保证新视图以该日为中心。返回 TRUE 吃掉本次
 * press，避免同一手势被重复处理。 */
static gboolean on_day_double_press(GtkWidget *btn, GdkEventButton *ev, gpointer data) {
    (void)data;
    if (!ev || ev->type != GDK_2BUTTON_PRESS || ev->button != 1) return FALSE;
    MainWin *mw = (MainWin *)g_object_get_data(G_OBJECT(btn), "mw");
    const char *ymd = (const char *)g_object_get_data(G_OBJECT(btn), "ymd");
    if (!mw || !ymd) return FALSE;

    snprintf(mw->selected, sizeof(mw->selected), "%s", ymd);
    int y = 0, m = 0;
    sscanf(ymd, "%d-%d-", &y, &m);
    mw->view_year = y;
    mw->view_month = m;

    if (mw->mode == MAINVIEW_MONTH)
        mainwin_set_mode(mw, MAINVIEW_WEEK);
    else if (mw->mode == MAINVIEW_WEEK)
        mainwin_set_mode(mw, MAINVIEW_DAY);
    else
        render_detail(mw, mw->selected);
    return TRUE;
}

/* 把某天填进一个格子里
 *
 * 行结构与旧 Web 版一致（这是本次补齐的重点）：
 *   14          ← 公历日，大号
 *   农·初七      ← 农历（初一显示月名；有节气时该行让位给节气）
 *   藏·庄严月初六 ← 藏历（初一显示月名，与农历同一天时自带区分）
 *   药师佛节日    ← 节日（农历红、藏历蓝、自定义绿），最多 2 条
 */
/* 取某日待办列表（含历法信息，供循环任务判断）。
 * todo_level: 0 不取；由调用方按需渲染。 */
static GPtrArray *todos_for_day(MainWin *mw, const char *ymd) {
    if (!mw || !mw->show_todo) return NULL;
    if (!mw->todos) mw->todos = todo_new(NULL);
    todo_reload_if_changed(mw->todos);
    char *cj = mw->engine ? engine_cal_json(mw->engine, ymd) : NULL;
    GPtrArray *arr = todo_list_for_date_full(mw->todos, ymd, TRUE, cj);
    g_free(cj);
    return arr;
}

/* 待办详情窗口点击回调：从按钮上取 tid，打开只读详情 */
static void on_cell_todo_click(GtkButton *b, gpointer data) {
    (void)data;
    MainWin *mw = (MainWin *)g_object_get_data(G_OBJECT(b), "mw");
    const char *tid = (const char *)g_object_get_data(G_OBJECT(b), "tid");
    if (!mw || !tid) return;
    if (!mw->todos) mw->todos = todo_new(NULL);
    todo_detail_dialog(mw->todos, tid, mw->win, on_todo_dlg_changed, mw);
}

/* 在格子底部追加待办行。
 * level 1=仅图标（月历，最多 3 枚挤一行）；
 *       2=图标+标题（周历，一行一个待办，点击标题打开详情）。 */
static void append_cell_todos(MainWin *mw, GtkWidget *box, const char *ymd, int level) {
    GPtrArray *arr = todos_for_day(mw, ymd);
    if (!arr || arr->len == 0) {
        if (arr) g_ptr_array_free(arr, TRUE);
        return;
    }
    const TodoViewCfg *tvc = mw->tv ? todoview_get(mw->tv) : NULL;
    const int max_items = (level >= 2) ? (int)arr->len : 3;
    for (guint i = 0; i < arr->len && (int)i < max_items; i++) {
    const TodoItem *it = g_ptr_array_index(arr, i);
    FestKind tk = iconstyle_kind_for_todo((int)it->type);
    const char *color = todoview_color_for(tvc, (int)it->type);
    const char *col = (color && color[0]) ? color : kind_color(mw, tk);
    GdkPixbuf *tpb = iconstyle_pixbuf(tk, col, 12);

    GtkWidget *tb = gtk_button_new();
    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, level >= 2 ? 2 : 0);
    if (tpb)
        gtk_box_pack_start(GTK_BOX(brow), gtk_image_new_from_pixbuf(tpb),
                           FALSE, FALSE, 0);
    GtkWidget *tlabel = NULL;
    if (level >= 2 && it->title[0]) {
        tlabel = gtk_label_new(it->title);
        gtk_label_set_xalign(GTK_LABEL(tlabel), 0.0);
        gtk_box_pack_start(GTK_BOX(brow), tlabel, TRUE, TRUE, 0);
    }
    gtk_container_add(GTK_CONTAINER(tb), brow);
    gtk_widget_set_name(tb, level >= 2 ? "celltodo-full" : "celltodo");
    if (level >= 2 && tlabel) {
        gtk_label_set_ellipsize(GTK_LABEL(tlabel), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(tlabel), 9);
    }
    gtk_button_set_relief(GTK_BUTTON(tb), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(tb,
        level >= 2 ? (it->summary[0] ? it->summary : it->title) : it->title);
    if (it->done) gtk_style_context_add_class(gtk_widget_get_style_context(tb), "done");
    gtk_style_context_add_class(gtk_widget_get_style_context(tb),
        tk == FESTK_TODO_LONGTERM ? "long" :
        tk == FESTK_TODO_RECURRING ? "recur" : "daily");
    gchar *css = g_strdup_printf("#celltodo, #celltodo-full { color: %s; }", col);
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1, NULL);
    gtk_style_context_add_provider(gtk_widget_get_style_context(tb),
        GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 5);
    g_object_unref(p);
    g_free(css);
    if (level >= 2) {
        g_object_set_data(G_OBJECT(tb), "mw", mw);
        g_object_set_data_full(G_OBJECT(tb), "tid", g_strdup(it->id), g_free);
        g_signal_connect(tb, "clicked", G_CALLBACK(on_cell_todo_click), NULL);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_name(row, "celltodos");
        gtk_box_pack_start(GTK_BOX(row), tb, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    } else {
        if (i == 0) {
            /* 月视图把最多 3 枚图标装进同一行 */
            GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 1);
            gtk_widget_set_name(row, "celltodos");
            g_object_set_data(G_OBJECT(box), "monthtodo-row", row);
            gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
        }
        GtkWidget *row = g_object_get_data(G_OBJECT(box), "monthtodo-row");
        gtk_box_pack_start(GTK_BOX(row), tb, FALSE, FALSE, 0);
    }
    }
    g_ptr_array_free(arr, TRUE);
}
/* 周视图：按类别各占一行、一行一个节日（小图标 + 节日名称）。
 * part=0 输出「农历节日 → 汉传佛教节日 → 节气 → 汉传佛教每月斋日」（排在农历后、藏历前）；
 * part=1 输出「藏历节日 → 藏传佛教殊胜日」（排在藏历后、待办前）。 */
static void append_week_fests(MainWin *mw, GtkWidget *box, const Json *day, int part) {
    if (!mw || !box || !day || !mw->view.show_fest) return;
    const Json *fs = json_get(day, "festivals");
    int n = json_len(fs);

    struct { int part; FestKind kind; const char *cls; } groups[] = {
        { 0, FESTK_FEST_LUNAR,     "flunar"     },
        { 0, FESTK_FEST_SOLAR,     "fsolar"     },
        { 0, FESTK_FEST_HAN,       "fhan"       },
        { 0, FESTK_JIEQI,          "jieqi"      },
        { 0, FESTK_FEST_HANFAST,   "fhanfast"   },
        { 1, FESTK_FEST_TIBETAN,   "ftibetan"   },
        { 1, FESTK_FEST_TIBSPECIAL,"ftibspecial"}
    };
    int jieqi_rows = 0;
    for (guint g = 0; g < G_N_ELEMENTS(groups); g++) {
        if (groups[g].part != part) continue;
        FestKind want = groups[g].kind;
        for (int i = 0; i < n; i++) {
            const Json *f = json_at(fs, i);
            if (!f) continue;
            const char *cal = json_get_str(f, "calendar");
            const char *category = json_get_str(f, "category");
            const char *icon = json_get_str(f, "icon");
            const char *type = json_get_str(f, "type");
            int custom = json_get_int(f, "custom");
            FestKind fk = iconstyle_kind_for_fest(cal, category, custom);
            /* 生日/纪念日等自定义节日归入农历节日组 */
            if (custom && want != FESTK_FEST_LUNAR) continue;
            if (!custom && fk != want) continue;
            if (!fest_shown(mw, fk)) continue;
            if (fk == FESTK_JIEQI) jieqi_rows++;

            const char *nm = json_get_str(f, "short");
            if (!nm || !nm[0]) nm = json_get_str(f, "name");
            if (!nm || !nm[0]) continue;

            int cik = custom ? iconstyle_icon_kind(icon, type) : FESTK_COUNT;
            GdkPixbuf *pb = custom
                ? (cik != FESTK_COUNT
                   ? iconstyle_pixbuf(cik, iconstyle_custom_color(icon, type), 12) : NULL)
                : iconstyle_pixbuf(fk, kind_color(mw, fk), 12);
            const char *color = custom ? iconstyle_custom_color(icon, type)
                                       : kind_color(mw, fk);

            GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
            gtk_widget_set_name(row, "weekfestrow");
            if (pb) {
                GtkWidget *iv = gtk_image_new_from_pixbuf(pb);
                gtk_widget_set_name(iv, "weekfesticon");
                gtk_box_pack_start(GTK_BOX(row), iv, FALSE, FALSE, 0);
            }
            GtkWidget *fl = gtk_label_new(nm);
            gtk_widget_set_name(fl, "weekfestname");
            GtkStyleContext *sc = gtk_widget_get_style_context(fl);
            gtk_style_context_add_class(sc, groups[g].cls);
            if (custom) gtk_style_context_add_class(sc, "cus");
            if (json_get_bool(f, "quiet")) gtk_style_context_add_class(sc, "quiet");
            gtk_label_set_xalign(GTK_LABEL(fl), 0.0);
            gtk_label_set_ellipsize(GTK_LABEL(fl), PANGO_ELLIPSIZE_END);
            gtk_widget_set_tooltip_text(fl, json_get_str(f, "name"));
            /* 按类别字体颜色着色，与月视图/详情栏一致 */
            gchar *css = g_strdup_printf("#weekfestname { color: %s; }", color);
            GtkCssProvider *p = gtk_css_provider_new();
            gtk_css_provider_load_from_data(p, css, -1, NULL);
            gtk_style_context_add_provider(sc, GTK_STYLE_PROVIDER(p),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 5);
            g_object_unref(p);
            g_free(css);
            gtk_box_pack_start(GTK_BOX(row), fl, TRUE, TRUE, 0);
            gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
        }
        /* 节气日：festivals 里没有节气条目时，用 day.jieQi 补一行 */
        if (part == 0 && want == FESTK_JIEQI && jieqi_rows == 0) {
            const JieqiCfg *jc = jieqi_get(mw->jieqi);
            const char *jq = json_get_str(day, "jieQi");
            if ((!jc || jc->show) && fest_shown(mw, FESTK_JIEQI) && jq[0]) {
                const char *color = kind_color(mw, FESTK_JIEQI);
                GdkPixbuf *pb = iconstyle_pixbuf(FESTK_JIEQI, color, 12);
                GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
                gtk_widget_set_name(row, "weekfestrow");
                if (pb) {
                    GtkWidget *iv = gtk_image_new_from_pixbuf(pb);
                    gtk_widget_set_name(iv, "weekfesticon");
                    gtk_box_pack_start(GTK_BOX(row), iv, FALSE, FALSE, 0);
                }
                GtkWidget *fl = gtk_label_new(jq);
                gtk_widget_set_name(fl, "weekfestname");
                gtk_style_context_add_class(gtk_widget_get_style_context(fl), "jieqi");
                gtk_label_set_xalign(GTK_LABEL(fl), 0.0);
                gtk_label_set_ellipsize(GTK_LABEL(fl), PANGO_ELLIPSIZE_END);
                gchar *css = g_strdup_printf("#weekfestname { color: %s; }", color);
                GtkCssProvider *p = gtk_css_provider_new();
                gtk_css_provider_load_from_data(p, css, -1, NULL);
                gtk_style_context_add_provider(
                    gtk_widget_get_style_context(fl), GTK_STYLE_PROVIDER(p),
                    GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 5);
                g_object_unref(p);
                g_free(css);
                gtk_box_pack_start(GTK_BOX(row), fl, TRUE, TRUE, 0);
                gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
            }
        }
    }
}

/* 月视图：在历法行的右侧图标组里追加一个带悬浮名称的节日徽记 */
static void add_month_cell_icon(GtkWidget *icons, GdkPixbuf *pb, const char *tip,
                                int *count, int max) {
    if (!icons || !pb || *count >= max) return;
    GtkWidget *iv = gtk_image_new_from_pixbuf(pb);
    gtk_widget_set_name(iv, "cellfesticon");
    gtk_widget_set_tooltip_text(iv, tip);
    gtk_box_pack_start(GTK_BOX(icons), iv, FALSE, FALSE, 0);
    (*count)++;
}

static void fill_cell(MainWin *mw, GtkWidget *btn, const Json *day, int todo_level) {
    g_object_set_data(G_OBJECT(btn), "mw", mw);
    g_object_set_data_full(G_OBJECT(btn), "ymd",
                           g_strdup(json_get_str(day, "key")), g_free);

    /* 月视图：所有节日/节气/待办一律以小图标显示在日期下方，独立成行
     * （农历节日行、藏历节日行、待办行），不在历法日期行内右对齐，避免一行
     * 内容过多把日期文字挤成省略号；周视图保留「小图标 + 节日名称」。 */
    gboolean month_mode = (mw->mode == MAINVIEW_MONTH);
    GtkWidget *lunar_icons = NULL, *tib_icons = NULL;
    if (month_mode) {
        lunar_icons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 1);
        gtk_widget_set_name(lunar_icons, "cellfesticonrow");
        tib_icons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 1);
        gtk_widget_set_name(tib_icons, "cellfesticonrow");
    }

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

    gboolean week_mode = (!month_mode && todo_level >= 2);

    /* ---- 第二行：农历（与藏历的「藏·」对称，统一加「农·」前缀）----
     * 二十四节气现在是独立一类，不再挤占农历行。 */
    if (mw->view.show_lunar) {
        int lday = json_get_int(day, "lunarDay");
        char lbl[96];
        const char *txt = (lday == 1) ? json_get_str(day, "lunarMonthLabel")
                                      : json_get_str(day, "lunarShort");
        if (json_get_bool(day, "lunarLeap"))
            snprintf(lbl, sizeof(lbl), "农·闰%s", txt);
        else
            snprintf(lbl, sizeof(lbl), "农·%s", txt);
        GtkWidget *lrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
        GtkWidget *ll = gtk_label_new(lbl);
        gtk_widget_set_name(ll, "celllunar");
        gtk_label_set_xalign(GTK_LABEL(ll), 0.0);
        gtk_label_set_ellipsize(GTK_LABEL(ll), PANGO_ELLIPSIZE_END);
        gtk_box_pack_start(GTK_BOX(lrow), ll, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), lrow, FALSE, FALSE, 0);
    }

    const JieqiCfg *jcfg = jieqi_get(mw->jieqi);
    const char *jq = json_get_str(day, "jieQi");

    /* 周视图：农历节日 → 汉传佛教节日 → 节气 → 汉传佛教每月斋日，
     * 每类一行、一行一个节日（小图标 + 名称）。 */
    if (week_mode) append_week_fests(mw, box, day, 0);

    /* ---- 第三行：藏历（初一显示"庄严月"这类月名）----
     * 与农历的「农·」对称，藏历也统一加「藏·」前缀。 */
    if (mw->view.show_tibetan && json_get_int(day, "tibetanDay") > 0) {
        char lbl[96];
        int tday = json_get_int(day, "tibetanDay");
        const char *theme = json_get_str(day, "tibetanMonthTheme");
        const char *tshort = json_get_str(day, "tibetanShort");
        const char *pfx = "藏·";
        if (tday == 1) snprintf(lbl, sizeof(lbl), "%s%s月", pfx, theme);
        else snprintf(lbl, sizeof(lbl), "%s%s", pfx, tshort);

        GtkWidget *trow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
        GtkWidget *tl = gtk_label_new(lbl);
        gtk_widget_set_name(tl, "celltib");
        gtk_label_set_xalign(GTK_LABEL(tl), 0.0);
        gtk_label_set_ellipsize(GTK_LABEL(tl), PANGO_ELLIPSIZE_END);
        gtk_box_pack_start(GTK_BOX(trow), tl, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), trow, FALSE, FALSE, 0);
    }

    /* 周视图：藏历节日 → 藏传佛教殊胜日，排在藏历之后、待办之前 */
    if (week_mode) append_week_fests(mw, box, day, 1);

    /* ---- 月视图：节日/节气图标按历法独立成行，排在日期下面 ----
     * 农历节日（含汉传节日/斋日、节气、自定义农历节日）一行；
     * 藏历节日（含藏传殊胜日）一行；待办事项另起一行（见下）。
     * 悬浮图标显示节日名称，每行最多 5 枚以免撑宽格子。 */
    if (month_mode) {
        const int max_ic = 5;
        int lcnt = 0, tcnt = 0;
        if (mw->view.show_fest) {
            const Json *fs = json_get(day, "festivals");
            for (int i = 0; i < json_len(fs); i++) {
                const Json *f = json_at(fs, i);
                if (!f) continue;
                const char *cal = json_get_str(f, "calendar");
                const char *category = json_get_str(f, "category");
                const char *icon = json_get_str(f, "icon");
                const char *type = json_get_str(f, "type");
                int custom = json_get_int(f, "custom");
                FestKind fk = iconstyle_kind_for_fest(cal, category, custom);
                if (!fest_shown(mw, fk)) continue;
                int cik = custom ? iconstyle_icon_kind(icon, type) : FESTK_COUNT;
                GdkPixbuf *cpb = custom
                    ? (cik != FESTK_COUNT ? iconstyle_pixbuf(cik,
                          iconstyle_custom_color(icon, type), 12) : NULL)
                    : iconstyle_pixbuf(fk, kind_color(mw, fk), 12);
                const char *tip = json_get_str(f, "name");
                if (!tip || !tip[0]) tip = json_get_str(f, "short");
                if (strcmp(cal, "tibetan") == 0)
                    add_month_cell_icon(tib_icons, cpb, tip, &tcnt, max_ic);
                else
                    add_month_cell_icon(lunar_icons, cpb, tip, &lcnt, max_ic);
            }
        }
        if ((!jcfg || jcfg->show) && fest_shown(mw, FESTK_JIEQI) && jq[0]) {
            GdkPixbuf *jpb = iconstyle_pixbuf(FESTK_JIEQI,
                                              kind_color(mw, FESTK_JIEQI), 12);
            add_month_cell_icon(lunar_icons, jpb, jq, &lcnt, max_ic);
        }
        /* 两组图标各自独立成行，排在日期下方（空行不占位） */
        if (lunar_icons && gtk_container_get_children(GTK_CONTAINER(lunar_icons)))
            gtk_box_pack_start(GTK_BOX(box), lunar_icons, FALSE, FALSE, 0);
        if (tib_icons && gtk_container_get_children(GTK_CONTAINER(tib_icons)))
            gtk_box_pack_start(GTK_BOX(box), tib_icons, FALSE, FALSE, 0);
    }

    /* ---- 待办图标行：月历仅图标、周历图标+标题 ---- */
    if (todo_level > 0)
        append_cell_todos(mw, box, json_get_str(day, "key"), todo_level);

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

    /* 周视图的 7 张卡片也是 button#cell，同样要跟着切底色策略 */
    if (mw->week_grid) {
        GList *wc = gtk_container_get_children(GTK_CONTAINER(mw->week_grid));
        for (GList *i = wc; i; i = i->next) {
            GtkWidget *c = GTK_WIDGET(i->data);
            if (!GTK_IS_BUTTON(c)) continue;
            GtkStyleContext *cs = gtk_widget_get_style_context(c);
            if (mw->view.show_bg) gtk_style_context_remove_class(cs, "nobg");
            else gtk_style_context_add_class(cs, "nobg");
        }
        g_list_free(wc);
    }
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

    /* 月视图按当月中天取图案（整月固定一张、翻月才换）；
     * 周/日视图按当前选中日取图，保证三视图用的是同一套纹样与纸色。
     * 支持按图形组选择、组内手动翻张与自定义纹样（见 bg.c）。 */
    int by = mw->view_year, bm = mw->view_month, bd = 15;
    if (w != mw->grid) {
        int sy = 0, sm = 0, sd = 0;
        if (sscanf(mw->selected, "%d-%d-%d", &sy, &sm, &sd) == 3) {
            by = sy; bm = sm; bd = sd;
        }
    }
    GdkPixbuf *pb = bg_pixbuf_select(mw->bg, by, bm, bd,
                                     mw->view.bg_group, mw->view.bg_pick,
                                     mw->view.bg_custom);
    if (pb) bg_draw_centered(cr, pb, 0, 0, a.width, a.height, t->card, 0.55);

    /* 纹样之后覆一层纸色薄纱。这一步很关键：
     * 格子本身在 CSS 里是透明的，若不压纱，格间距（gap）会露出
     * 未经稀释的纹样，形成一条条比格子内部更深的竖线；压纱后整块
     * 区域的浓度一致，gap 与格子内部无缝衔接。 */
    /* 日视图整屏是正文（没有格子做遮挡），薄纱再厚一点，保证文字清晰 */
    double veil = (w == mw->day_view) ? 0.78 : 0.62;
    bg_paint_veil(cr, t->card, veil, 0, 0, a.width, a.height);
    return FALSE;   /* 继续默认绘制，格子照常画在上面 */
}

/* 换主题：重新 load 一份样式表替换旧的 */
static void apply_fest_style(MainWin *mw);
static void apply_detail_style(MainWin *mw);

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

    /* 「当日详情」独立字体/字号：以最高优先级覆盖主题与类别样式 */
    apply_detail_style(mw);
    /* 节日管理、提示语管理、系统设置也要跟着换肤，不能仍是默认淡黄 */
    if (mw->fest_dlg) festdlg_refresh_theme(mw->fest_dlg, mw->view.theme);
    if (mw->quote_dlg) quotedlg_refresh_theme(mw->quote_dlg, mw->view.theme);
    if (mw->settings_dlg) settingsdlg_refresh_theme((SettingsDlg *)mw->settings_dlg,
                                                    mw->view.theme);
    if (mw->todo_dlg) tododlg_refresh_theme((TodoDlg *)mw->todo_dlg, mw->view.theme);
    memodlg_refresh_global_theme(mw->view.theme);
    if (mw->widget_cfg_dlg) widgetdlg_refresh_theme(mw->widget_cfg_dlg, mw->view.theme);
    /* 浮窗与各类别的默认色（ink 相关）也要一起换，避免只有主窗变色 */
    widget_refresh_theme(mw->view.theme);
    iconstyle_clear_cache();
    apply_fest_style(mw);
    if (mw->gridwrap) gtk_widget_queue_draw(mw->gridwrap);
    if (mw->week_view) gtk_widget_queue_draw(mw->week_view);
    if (mw->day_view) gtk_widget_queue_draw(mw->day_view);
}

/* 把 feststyle.json 的「按类别」字体/字号/颜色生成统一覆盖 CSS。
 * 主窗、周/日视图、右侧详情与浮窗共用同一份生成逻辑与同一优先级，
 * 同一个类别在所有界面里颜色/字体一致。 */
static void apply_fest_style(MainWin *mw) {
    if (!mw || !mw->win) return;
    const Theme *t = theme_by_id(mw->view.theme);
    char *css = feststyle_make_css(mw->fest, t);

    GdkScreen *scr = gtk_widget_get_screen(mw->win);
    if (mw->fest_css) {
        if (scr) gtk_style_context_remove_provider_for_screen(scr,
            GTK_STYLE_PROVIDER(mw->fest_css));
        g_object_unref(mw->fest_css);
        mw->fest_css = NULL;
    }
    if (!scr) { g_free(css); return; }
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1, NULL);
    g_free(css);
    /* 比主题样式（APPLICATION）高一级，覆盖 theme_make_css 里的语义色 */
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 3);
    mw->fest_css = p;
    iconstyle_clear_cache();
}

/* 把 detailstyle.json 的「当日详情」字体/字号生成覆盖 CSS。
 * 只作用于 #detail / #daydetail 正文，优先级 APPLICATION+4（高于 feststyle
 * 的 +3），使详情可以独立于月视图格子调节字体和大小。 */
static void apply_detail_style(MainWin *mw) {
    if (!mw || !mw->win) return;
    GdkScreen *scr = gtk_widget_get_screen(mw->win);
    if (mw->detail_css) {
        if (scr) gtk_style_context_remove_provider_for_screen(scr,
            GTK_STYLE_PROVIDER(mw->detail_css));
        g_object_unref(mw->detail_css);
        mw->detail_css = NULL;
    }
    if (!scr || !mw->dstyle) return;
    char *css = detailstyle_make_css(mw->dstyle);
    if (!css[0]) { g_free(css); return; }
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1, NULL);
    g_free(css);
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 4);
    mw->detail_css = p;
}

/* 系统设置对话框里任一设置变更后调用。 */
static void on_settings_changed(void *data) {
    mainwin_style_changed((MainWin *)data);
}

void mainwin_style_changed(MainWin *mw) {
    if (!mw) return;
    /* apply_fest_style 内的 feststyle_get 会按 mtime 自行重载 */
    apply_fest_style(mw);
    apply_detail_style(mw);
    /* 详情栏节日文字用 markup 画的，需重建才能带上新颜色/字体 */
    render_detail(mw, mw->selected);
    /* 节气/节日配置改动后立即重建当前视图格子，显隐与颜色即时生效 */
    if (mw->mode == MAINVIEW_MONTH) rebuild_grid(mw);
    else if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
    else rebuild_day(mw);
    /* 浮窗下一次刷新会自行通过 mtime 重载配置；这里主动触发一次 */
    widget_refresh_last();
}


/* 月视图星期表头：列 i 对应实际星期 (week_start + i) % 7，
 * 周末（周六/周日）按实际星期标 .we，随「每周第一天」设置重排。 */
static void rebuild_month_head(MainWin *mw) {
    if (!mw->week_head) return;
    mainwin_clear_box(mw->week_head);
    static const char *WN[] = {"日", "一", "二", "三", "四", "五", "六"};
    int ws = CLAMP(mw->view.week_start, 0, 6);
    for (int i = 0; i < 7; i++) {
        int wd = (ws + i) % 7;
        GtkWidget *l = gtk_label_new(WN[wd]);
        gtk_widget_set_halign(l, GTK_ALIGN_START);
        gtk_widget_set_margin_start(l, 6);
        if (wd == 0 || wd == 6)
            gtk_style_context_add_class(gtk_widget_get_style_context(l), "we");
        gtk_grid_attach(GTK_GRID(mw->week_head), l, i, 0, 1, 1);
    }
    gtk_widget_show_all(mw->week_head);
}

static void rebuild_grid(MainWin *mw) {
    mainwin_clear_box(mw->grid);
    /* 分片预热还没结束：保持空白，等 warm_tick 收尾后 load_month_now 会再调回来，
     * 不能在这里自行发起第二份预热。 */
    if (!mw->month_data) {
        if (!mw->warm_id && mw->engine && mw->mode == MAINVIEW_MONTH)
            ensure_month_loaded(mw);
        return;
    }

    int fw = json_get_int(mw->month_data, "firstWeekday");
    int nd = json_get_int(mw->month_data, "daysInMonth");
    const Json *days = json_get(mw->month_data, "days");
    if (nd <= 0 || json_len(days) < nd) nd = json_len(days);

    /* 前导空白格，让 1 号落在以「每周第一天」为起点的正确列 */
    int ws = CLAMP(mw->view.week_start, 0, 6);
    int lead = (fw - ws + 7) % 7;
    for (int i = 0; i < lead; i++) {
        GtkWidget *e = gtk_label_new("");
        gtk_widget_set_size_request(e, 1, 1);
        gtk_grid_attach(GTK_GRID(mw->grid), e, i, 0, 1, 1);
    }

    for (int i = 0; i < nd; i++) {
        const Json *day = json_at(days, i);
        if (!day) break;
        int cell = lead + i;

        GtkWidget *btn = gtk_button_new();
        gtk_widget_set_name(btn, "cell");
        gtk_button_set_relief(GTK_BUTTON(btn), GTK_RELIEF_NONE);
        /* 只给最小尺寸，让网格均分撑满可用空间 */
        gtk_widget_set_size_request(btn, 62, 54);
        gtk_widget_set_hexpand(btn, TRUE);
        gtk_widget_set_vexpand(btn, TRUE);
        fill_cell(mw, btn, day, 1);   /* 月历：待办仅显示类型颜色图标 */
        g_signal_connect(btn, "clicked", G_CALLBACK(on_day_clicked), NULL);
        g_signal_connect(btn, "button-press-event",
                         G_CALLBACK(on_day_double_press), NULL);
        gtk_grid_attach(GTK_GRID(mw->grid), btn, cell % 7, cell / 7, 1, 1);
    }

    gtk_widget_show_all(mw->grid);
    apply_bg_class(mw);
    /* 背景随月份变化，强制重画 */
    if (mw->gridwrap) gtk_widget_queue_draw(mw->gridwrap);
}

/* ---------- 周视图 / 日视图 ----------
 * 周视图：以选中日所在周为基准取连续 7 天，排成横向七张卡片。
 * 日视图：把选中日的完整详情直接铺在主区域（复用详情渲染）。 */

/* 从 "YYYY-MM-DD" 解析出 y/m/d 并加 offset 天，写回 buf */
static void ymd_shift(const char *src, int offset, char *buf, size_t n) {
    int y = 2026, m = 1, d = 1;
    sscanf(src, "%d-%d-%d", &y, &m, &d);
    GDateTime *dt = g_date_time_new_local(y, m, d, 0, 0, 0);
    if (!dt) { snprintf(buf, n, "%s", src); return; }
    GDateTime *to = g_date_time_add_days(dt, offset);
    g_date_time_unref(dt);
    if (!to) { snprintf(buf, n, "%s", src); return; }
    snprintf(buf, n, "%04d-%02d-%02d",
             g_date_time_get_year(to), g_date_time_get_month(to),
             g_date_time_get_day_of_month(to));
    g_date_time_unref(to);
}

/* 选中日期是周几（0=周日 … 6=周六） */
static int ymd_weekday(const char *src) {
    int y = 2026, m = 1, d = 1;
    sscanf(src, "%d-%d-%d", &y, &m, &d);
    GDateTime *dt = g_date_time_new_local(y, m, d, 0, 0, 0);
    if (!dt) return 0;
    int wd = g_date_time_get_day_of_week(dt) % 7; /* GLib: 1=周一..7=周日 → 转成 0=周日 */
    g_date_time_unref(dt);
    return wd;
}

/* 周视图里的一张日卡片，比月格子大，历法两行都完整显示 */
static GtkWidget *build_week_card(MainWin *mw, const Json *day) {
    GtkWidget *btn = gtk_button_new();
    gtk_widget_set_name(btn, "cell");
    gtk_button_set_relief(GTK_BUTTON(btn), GTK_RELIEF_NONE);
    /* 周视图按类别逐行显示节日/待办，卡片比月格宽以容纳「图标+节日名」；
     * 7×72 + 间距/边距 ≈ 554，加右侧详情 284 后不超过默认 880 窗口宽，
     * 避免切到周视图把窗口撑宽（回归 1377px 问题）。 */
    gtk_widget_set_size_request(btn, 72, 60);
    gtk_widget_set_hexpand(btn, TRUE);
    gtk_widget_set_vexpand(btn, FALSE);
    fill_cell(mw, btn, day, 2);   /* 周历：待办显示图标+标题，点击弹详情 */
    g_signal_connect(btn, "clicked", G_CALLBACK(on_day_clicked), NULL);
    g_signal_connect(btn, "button-press-event",
                     G_CALLBACK(on_day_double_press), NULL);
    return btn;
}

static void rebuild_week(MainWin *mw) {
    if (!mw->week_grid) return;
    mainwin_clear_box(mw->week_grid);

    /* 取选中日所在周：以「每周第一天」为起点（0=周日 / 1=周一 / 6=周六） */
    int ws = CLAMP(mw->view.week_start, 0, 6);
    int wd = ymd_weekday(mw->selected);
    char start[16];
    ymd_shift(mw->selected, -((wd - ws + 7) % 7), start, sizeof(start));
    int y = 2026, m = 1, d = 1;
    sscanf(start, "%d-%d-%d", &y, &m, &d);

    char *js = engine_range_json(mw->engine, y, m, d, 7);
    Json *root = json_parse(js, NULL, 0);
    free(js);
    const Json *days = root ? json_get(root, "days") : NULL;

    /* 星期表头：与周起始日一致，周末按实际星期标 .we */
    static const char *WN[] = {"日", "一", "二", "三", "四", "五", "六"};
    for (int i = 0; i < 7; i++) {
        int day_wd = (ws + i) % 7;
        GtkWidget *l = gtk_label_new(WN[day_wd]);
        gtk_widget_set_name(l, "weekheadlabel");
        if (day_wd == 0 || day_wd == 6)
            gtk_style_context_add_class(gtk_widget_get_style_context(l), "we");
        gtk_grid_attach(GTK_GRID(mw->week_grid), l, i, 0, 1, 1);
    }
    for (int i = 0; i < json_len(days); i++) {
        const Json *day = json_at(days, i);
        if (!day) continue;
        gtk_grid_attach(GTK_GRID(mw->week_grid), build_week_card(mw, day), i, 1, 1, 1);
    }
    if (root) json_free(root);
    gtk_widget_show_all(mw->week_grid);

    /* 标题显示本周区间 */
    char end[16];
    ymd_shift(start, 6, end, sizeof(end));
    int ey = 2026, em = 1, ed = 1;
    sscanf(end, "%d-%d-%d", &ey, &em, &ed);
    char buf[80];
    snprintf(buf, sizeof(buf), "%d/%d/%d — %d/%d/%d", y, m, d, ey, em, ed);
    gtk_label_set_text(GTK_LABEL(mw->ym_label), buf);
}

static void rebuild_day(MainWin *mw) {
    if (!mw->day_box) return;
    render_detail_into(mw, mw->day_box, mw->selected, FALSE);
    gtk_widget_show_all(mw->day_box);
    /* 标题显示当天日期 */
    int y = 0, mo = 0, d = 0;
    sscanf(mw->selected, "%d-%d-%d", &y, &mo, &d);
    int wd = ymd_weekday(mw->selected);
    static const char *WD[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char buf[64];
    snprintf(buf, sizeof(buf), "%d 年 %d 月 %d 日　%s", y, mo, d, WD[wd]);
    gtk_label_set_text(GTK_LABEL(mw->ym_label), buf);
}

/* 把当前模式对应的视图显示出来，其余隐藏 */
static void apply_mode(MainWin *mw) {
    if (!mw->month_view || !mw->week_view || !mw->day_view) return;

    /* no-show-all 必须同步设置：mainwin_show() 里的 gtk_widget_show_all()
     * 会无视 set_visible(FALSE) 把隐藏视图重新显示出来，从而让月/周/日
     * 三视图并排参与自然宽度计算，窗口被撑成三倍宽。 */
    gtk_widget_set_no_show_all(mw->month_view, mw->mode != MAINVIEW_MONTH);
    gtk_widget_set_no_show_all(mw->week_view,  mw->mode != MAINVIEW_WEEK);
    gtk_widget_set_no_show_all(mw->day_view,   mw->mode != MAINVIEW_DAY);

    gtk_widget_set_visible(mw->month_view, mw->mode == MAINVIEW_MONTH);
    gtk_widget_set_visible(mw->week_view,  mw->mode == MAINVIEW_WEEK);
    gtk_widget_set_visible(mw->day_view,   mw->mode == MAINVIEW_DAY);

    /* 日视图本身已铺满完整详情，右侧栏若再显示就是重复，自动收起。
     * 注意不写 show_detail，用户退出日视图后仍恢复原来的选择。 */
    gboolean show_d = mw->show_detail && mw->mode != MAINVIEW_DAY;
    gboolean show_expand = !show_d && mw->mode != MAINVIEW_DAY;
    if (mw->detail_sw) {
        gtk_widget_set_no_show_all(mw->detail_sw, !show_d);
        gtk_widget_set_visible(mw->detail_sw, show_d);
    }
    /* 详情栏收起时，右缘显示「展开」窄条；日视图下不需要 */
    if (mw->detail_expand) {
        gtk_widget_set_no_show_all(mw->detail_expand, !show_expand);
        gtk_widget_set_visible(mw->detail_expand, show_expand);
    }

    if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
    else if (mw->mode == MAINVIEW_DAY) rebuild_day(mw);
    else {
        update_title(mw);
        ensure_month_loaded(mw);
    }
}

/* 月视图真正渲染前，必须保证 month_data 属于「当前 view_year/view_month」。
 * 之前从周/日视图切回月视图、或先看完配置再点月历，会走 apply_mode 的
 * 月视图分支：update_title 改了标题却没加载数据，而 rebuild_grid 看到
 * month_data == NULL 直接 return，于是网格被清空后一片空白。 */
static void ensure_month_loaded(MainWin *mw) {
    if (!mw || !mw->engine) return;
    if (mw->warm_id) return;          /* 正在预热，等 warm_tick 收尾即可 */
    if (mw->month_data && mw->month_loaded) {
        /* 数据月份与当前显示月份不一致时也要重载 */
        int my = json_get_int(mw->month_data, "year");
        int mm = json_get_int(mw->month_data, "month");
        if (my == mw->view_year && mm == mw->view_month) return;
    }
    switch_month(mw, mw->view_year, mw->view_month);
}

void mainwin_set_mode(MainWin *mw, MainViewMode mode) {
    if (!mw || mode < MAINVIEW_MONTH || mode > MAINVIEW_DAY) return;
    mw->mode = mode;
    save_view(mw);
    /* 顶栏按钮或设置对话框改了模式，同步汉堡菜单里的单选项，避免勾选状态脱节 */
    sync_mode_menu_radio(mw);
    apply_mode(mw);
}

MainViewMode mainwin_get_mode(MainWin *mw) {
    return mw ? mw->mode : MAINVIEW_MONTH;
}

void mainwin_set_detail_visible(MainWin *mw, gboolean visible) {
    if (!mw) return;
    mw->show_detail = !!visible;
    gboolean show_d = mw->show_detail && mw->mode != MAINVIEW_DAY;
    gboolean show_expand = !mw->show_detail && mw->mode != MAINVIEW_DAY;
    if (mw->detail_sw) {
        gtk_widget_set_no_show_all(mw->detail_sw, !show_d);
        gtk_widget_set_visible(mw->detail_sw, show_d);
    }
    if (mw->detail_expand) {
        gtk_widget_set_no_show_all(mw->detail_expand, !show_expand);
        gtk_widget_set_visible(mw->detail_expand, show_expand);
    }
    sync_detail_menu_check(mw, mw->show_detail);
    save_view(mw);
}

/* 同步汉堡菜单里的「月/周/日视图」单选项 */
static void sync_mode_menu_radio(MainWin *mw) {
    if (!mw || !mw->hamburger) return;
    GtkMenu *pop = gtk_menu_button_get_popup(GTK_MENU_BUTTON(mw->hamburger));
    if (!pop) return;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(pop));
    for (GList *i = ch; i; i = i->next) {
        GtkWidget *w = GTK_WIDGET(i->data);
        if (GTK_IS_RADIO_MENU_ITEM(w) &&
            g_object_get_data(G_OBJECT(w), "mode")) {
            int m = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "mode"));
            g_signal_handlers_block_by_func(w, on_mode_radio, mw);
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(w), m == (int)mw->mode);
            g_signal_handlers_unblock_by_func(w, on_mode_radio, mw);
        }
    }
    g_list_free(ch);
}

/* 让汉堡菜单里的「显示详情栏」勾选框与当前状态保持一致。
 * 从按钮改可见性时调用，避免菜单里还打着勾、看起来自相矛盾。 */
static void sync_detail_menu_check(MainWin *mw, gboolean on) {
    if (!mw->hamburger) return;
    GtkMenu *pop = gtk_menu_button_get_popup(GTK_MENU_BUTTON(mw->hamburger));
    if (!pop) return;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(pop));
    for (GList *i = ch; i; i = i->next) {
        GtkWidget *w = GTK_WIDGET(i->data);
        if (GTK_IS_CHECK_MENU_ITEM(w) &&
            g_object_get_data(G_OBJECT(w), "is_detail")) {
            g_signal_handlers_block_by_func(w, on_detail_toggle, mw);
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(w), on);
            g_signal_handlers_unblock_by_func(w, on_detail_toggle, mw);
        }
    }
    g_list_free(ch);
}

/* 详情栏上的「收起」按钮 */
static void on_detail_collapse(GtkButton *b, gpointer data) {
    (void)b;
    MainWin *mw = (MainWin *)data;
    mainwin_set_detail_visible(mw, FALSE);
    sync_detail_menu_check(mw, FALSE);
}

/* 右缘窄条上的「展开」按钮 */
static void on_detail_expand(GtkButton *b, gpointer data) {
    (void)b;
    MainWin *mw = (MainWin *)data;
    mainwin_set_detail_visible(mw, TRUE);
    sync_detail_menu_check(mw, TRUE);
}

gboolean mainwin_get_detail_visible(MainWin *mw) {
    return mw ? mw->show_detail : TRUE;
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

/* 按当前模式前进/后退一个单位：月视图翻月，周视图翻周，日视图翻日 */
static void navigate(MainWin *mw, int delta) {
    if (mw->mode == MAINVIEW_MONTH) {
        switch_month(mw, mw->view_year, mw->view_month + delta);
        return;
    }
    char next[16];
    int step = (mw->mode == MAINVIEW_WEEK) ? 7 * delta : delta;
    ymd_shift(mw->selected, step, next, sizeof(next));
    snprintf(mw->selected, sizeof(mw->selected), "%s", next);

    /* 同步 view_year/view_month 到新日期，供切回月视图时定位 */
    int y = 0, m = 0;
    sscanf(next, "%d-%d-", &y, &m);
    mw->view_year = y;
    mw->view_month = m;

    if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
    else rebuild_day(mw);
    render_detail(mw, mw->selected);
}

/* 月份跳转：与 «»（年）、◂▸（日）一致，‹› 始终按「整月」翻动，
 * 不随当前视图单位变化。这样三级导航语义清晰、互相独立：
 * 年 «» / 月 ‹› / 日 ◂▸。键盘 ←/→ 则保留 navigate() 的「按视图单位」行为。 */
static void navigate_month(MainWin *mw, int delta) {
    if (!mw) return;

    if (mw->mode == MAINVIEW_MONTH) {
        switch_month(mw, mw->view_year, mw->view_month + delta);
        return;
    }

    /* 周/日视图：把选中日按「整月」平移，日号超出目标月时钳到月末，
     * 再同步 view_year/view_month 并重建当前视图。 */
    int y = 0, m = 0, d = 0;
    if (sscanf(mw->selected, "%d-%d-%d", &y, &m, &d) != 3) return;
    GDateTime *dt = g_date_time_new_local(y, m, 1, 0, 0, 0);
    if (!dt) return;
    GDateTime *to = g_date_time_add_months(dt, delta);
    g_date_time_unref(dt);
    if (!to) return;
    int ny = g_date_time_get_year(to), nm = g_date_time_get_month(to);
    int last = days_in_month(ny, nm);
    if (d < 1) d = 1;
    if (d > last) d = last;
    g_date_time_unref(to);

    /* 用钳位后的日期重建，再取字段格式化，避免 %02d 截断告警 */
    GDateTime *fixed = g_date_time_new_local(ny, nm, d, 0, 0, 0);
    if (!fixed) return;
    snprintf(mw->selected, sizeof(mw->selected), "%04d-%02d-%02d",
             g_date_time_get_year(fixed), g_date_time_get_month(fixed),
             g_date_time_get_day_of_month(fixed));
    g_date_time_unref(fixed);
    mw->view_year = ny;
    mw->view_month = nm;

    if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
    else rebuild_day(mw);
    render_detail(mw, mw->selected);
}

static void on_prev(GtkButton *b, gpointer data) {
    (void)b;
    navigate_month((MainWin *)data, -1);
}

static void on_next(GtkButton *b, gpointer data) {
    (void)b;
    navigate_month((MainWin *)data, 1);
}

/* 年份跳转：月视图直接切到同月的上/下一年（月份不变）；周/日视图把
 * 选中日整体平移一年，再重建视图。 */
static void navigate_year(MainWin *mw, int delta) {
    if (!mw) return;
    if (mw->mode == MAINVIEW_MONTH) {
        switch_month(mw, mw->view_year + delta, mw->view_month);
        return;
    }
    int y = 0, m = 0, d = 0;
    if (sscanf(mw->selected, "%d-%d-%d", &y, &m, &d) != 3) return;
    GDateTime *dt = g_date_time_new_local(y, m, d, 0, 0, 0);
    if (!dt) return;
    GDateTime *to = g_date_time_add_years(dt, delta);
    g_date_time_unref(dt);
    if (!to) return;
    snprintf(mw->selected, sizeof(mw->selected), "%04d-%02d-%02d",
             g_date_time_get_year(to), g_date_time_get_month(to),
             g_date_time_get_day_of_month(to));
    mw->view_year = g_date_time_get_year(to);
    mw->view_month = g_date_time_get_month(to);
    g_date_time_unref(to);
    if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
    else rebuild_day(mw);
    render_detail(mw, mw->selected);
}

static void on_prev_year(GtkButton *b, gpointer data) {
    (void)b;
    navigate_year((MainWin *)data, -1);
}

static void on_next_year(GtkButton *b, gpointer data) {
    (void)b;
    navigate_year((MainWin *)data, 1);
}

/* 按「天」移动选中日：与 ‹ › 按当前视图单位翻动不同，◂ ▸ 始终移动一天。
 * 月视图跨月时重新预热目标月；其余情况原地更新选中态、视图与详情。 */
static void navigate_day(MainWin *mw, int delta) {
    if (!mw) return;
    char next[16];
    ymd_shift(mw->selected, delta, next, sizeof(next));
    int ny = 0, nm = 0;
    sscanf(next, "%d-%d-", &ny, &nm);

    snprintf(mw->selected, sizeof(mw->selected), "%s", next);
    mw->view_year = ny;
    mw->view_month = nm;

    if (mw->mode == MAINVIEW_MONTH && mw->month_data &&
        (json_get_int(mw->month_data, "year") != ny ||
         json_get_int(mw->month_data, "month") != nm)) {
        switch_month(mw, ny, nm);   /* 跨月：重渲染网格，内部会取数与渲染详情 */
        return;
    }
    if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
    else if (mw->mode == MAINVIEW_DAY) rebuild_day(mw);
    else sync_selected_cell(mw);    /* 月视图同月内：只挪动高亮格 */
    render_detail(mw, mw->selected);
}

static void on_prev_day(GtkButton *b, gpointer data) {
    (void)b;
    navigate_day((MainWin *)data, -1);
}

static void on_next_day(GtkButton *b, gpointer data) {
    (void)b;
    navigate_day((MainWin *)data, 1);
}

static void go_today(MainWin *mw) {
    GDateTime *dt = g_date_time_new_now_local();
    int y = g_date_time_get_year(dt), m = g_date_time_get_month(dt);
    g_date_time_unref(dt);

    /* 无论当前选中哪天、视图停在哪个月，回今天都必须把 selected 真正
     * 置为今天。之前月视图只调 switch_month()，而同月时 switch_month
     * 不会改写 selected，于是点「回到今天」毫无反应。 */
    today_ymd(mw->selected, sizeof(mw->selected));

    if (mw->mode == MAINVIEW_MONTH) {
        if (mw->view_year == y && mw->view_month == m && mw->month_loaded && !mw->warm_id) {
            /* 已在当月且网格就绪：只需把选中样式与详情切到今天，免去闪一下白屏 */
            update_title(mw);
            sync_selected_cell(mw);
            render_detail(mw, mw->selected);
        } else {
            switch_month(mw, y, m);
            sync_selected_cell(mw);
        }
    } else {
        mw->view_year = y;
        mw->view_month = m;
        if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
        else rebuild_day(mw);
        render_detail(mw, mw->selected);
    }
}

static void on_today(GtkButton *b, gpointer data) {
    (void)b;
    go_today((MainWin *)data);
}

/* 键盘：←/→ 翻动（按当前模式），T 回今天 */
static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer data) {
    (void)w;
    MainWin *mw = (MainWin *)data;
    switch (e->keyval) {
    case GDK_KEY_Left:  case GDK_KEY_Page_Up:
        navigate(mw, -1);
        return TRUE;
    case GDK_KEY_Right: case GDK_KEY_Page_Down:
        navigate(mw, 1);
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
    /* 主题 id 只允许安全字符（theme.c 的提取逻辑也只认 "theme" 后的字符串） */
    char theme[24];
    snprintf(theme, sizeof(theme), "%s", mw->view.theme);
    for (char *p = theme; *p; p++)
        if (*p == '"' || *p == '\\' || (unsigned char)*p < 0x20) *p = '_';
    char *cust = json_escape(mw->view.bg_custom[0] ? mw->view.bg_custom : "");
    /* 路径可能很长（最多 512 字节，转义后翻倍），缓冲区按需分配 */
    GString *b = g_string_new(NULL);
    g_string_append_printf(b,
        "{\"lunar\":%s,\"tibetan\":%s,\"fest\":%s,\"bg\":%s,\"todo\":%s,\"weekStart\":%d,\"theme\":\"%s\","
        "\"mode\":%d,\"detail\":%s,\"bggroup\":%d,\"bgpick\":%d,\"bgcustom\":\"%s\"}\n",
        mw->view.show_lunar ? "true" : "false",
        mw->view.show_tibetan ? "true" : "false",
        mw->view.show_fest ? "true" : "false",
        mw->view.show_bg ? "true" : "false",
        mw->show_todo ? "true" : "false",
        mw->view.week_start,
        theme,
        (int)mw->mode,
        mw->show_detail ? "true" : "false",
        mw->view.bg_group, mw->view.bg_pick,
        cust ? cust : "");
    g_file_set_contents(path, b->str, (gssize)b->len, NULL);
    g_string_free(b, TRUE);
    free(cust);
    g_free(path);
}

static void load_view(MainWin *mw) {
    /* 默认全开，与旧 Web 版首次打开的状态一致 */
    mw->view.show_lunar = 1;
    mw->view.show_tibetan = 1;
    mw->view.show_fest = 1;
    mw->view.show_bg = 1;
    mw->view.week_start = 0;   /* 默认周日为一周第一天 */
    mw->show_todo = TRUE;
    mw->mode = MAINVIEW_MONTH;
    mw->show_detail = TRUE;
    snprintf(mw->view.theme, sizeof(mw->view.theme), "%s", theme_default()->id);
    mw->view.bg_group = 0;
    mw->view.bg_pick = -1;
    mw->view.bg_custom[0] = 0;

    char *path = view_cfg_path();
    char *txt = NULL;
    if (g_file_get_contents(path, &txt, NULL, NULL) && txt) {
        Json *j = json_parse(txt, NULL, 0);
        if (j) {
            if (json_get(j, "lunar")) mw->view.show_lunar = json_get_bool(j, "lunar");
            if (json_get(j, "tibetan")) mw->view.show_tibetan = json_get_bool(j, "tibetan");
            if (json_get(j, "fest")) mw->view.show_fest = json_get_bool(j, "fest");
            if (json_get(j, "bg")) mw->view.show_bg = json_get_bool(j, "bg");
            if (json_get(j, "todo")) mw->show_todo = json_get_bool(j, "todo");
            if (json_get(j, "weekStart")) {
                int ws = json_get_int(j, "weekStart");
                if (ws == 0 || ws == 1 || ws == 6) mw->view.week_start = ws;
            }
            if (json_get(j, "mode")) {
                int md = json_get_int(j, "mode");
                if (md >= MAINVIEW_MONTH && md <= MAINVIEW_DAY) mw->mode = (MainViewMode)md;
            }
            if (json_get(j, "detail")) mw->show_detail = json_get_bool(j, "detail");
            const char *th = json_get_str(j, "theme");
            if (th[0]) snprintf(mw->view.theme, sizeof(mw->view.theme), "%s", th);
            if (json_get(j, "bggroup")) {
                int g = json_get_int(j, "bggroup");
                if (g >= 1 && g <= BG_GROUP_COUNT) mw->view.bg_group = g;
            }
            if (json_get(j, "bgpick")) {
                int pk = json_get_int(j, "bgpick");
                if (pk >= 0 && pk < BG_PER_GROUP) mw->view.bg_pick = pk;
            }
            if (json_get(j, "bgcustom")) {
                const char *bc = json_get_str(j, "bgcustom");
                if (bc[0]) snprintf(mw->view.bg_custom, sizeof(mw->view.bg_custom), "%s", bc);
            }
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

    /* 行数或每周第一天变了要重排表头与格子，所以整个网格重建 */
    rebuild_month_head(mw);
    rebuild_grid(mw);
    if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
    if (mw->gridwrap) gtk_widget_queue_draw(mw->gridwrap);
}

/* ---------- 背景纹样组 / 自定义纹样 ---------- */

static void bg_apply(MainWin *mw) {
    if (!mw) return;
    save_view(mw);
    if (mw->gridwrap) gtk_widget_queue_draw(mw->gridwrap);
}

void mainwin_set_bg_group(MainWin *mw, int group) {
    if (!mw) return;
    if (group < 0 || group > BG_GROUP_COUNT) group = 0;
    mw->view.bg_group = group;
    mw->view.bg_pick = -1;          /* 换组后恢复按日期轮换 */
    mw->view.bg_custom[0] = 0;      /* 选内置组即退出自定义纹样 */
    bg_apply(mw);
}

void mainwin_bg_step(MainWin *mw, int delta) {
    if (!mw) return;
    mw->view.bg_custom[0] = 0;      /* 翻张针对内置纹样，退出自定义 */
    int cur = mw->view.bg_pick;
    int y = 0, m = 0, d = 0;
    GDateTime *dt = g_date_time_new_now_local();
    y = g_date_time_get_year(dt); m = g_date_time_get_month(dt);
    d = g_date_time_get_day_of_month(dt);
    g_date_time_unref(dt);
    int dg = 1, di = 0;
    bg_day_slot(y, m, d, &dg, &di);

    int fixed_group = (dg >= 1 && dg <= BG_GROUP_COUNT) ? dg : 1;
    if (cur < 0) {
        /* 自动模式下按"当天实际显示的那张"为基准翻页，并固定到具体组；
         * 当天落在自动轮换槽位(dg=0)时固定到第一组，否则 bg_pick 会被忽略。 */
        cur = di;
        mw->view.bg_group = fixed_group;
    }
    int n = cur + (delta >= 0 ? 1 : -1);
    if (n < 0) n = BG_PER_GROUP - 1;
    if (n >= BG_PER_GROUP) n = 0;
    mw->view.bg_pick = n;
    if (mw->view.bg_group < 1) mw->view.bg_group = fixed_group;
    bg_apply(mw);
}

gboolean mainwin_set_bg_custom(MainWin *mw, const char *path) {
    if (!mw) return FALSE;
    if (!path || !path[0]) {
        mw->view.bg_custom[0] = 0;
        bg_apply(mw);
        return TRUE;
    }
    if (!bg_custom_valid(path)) return FALSE;
    if (strlen(path) >= sizeof(mw->view.bg_custom)) return FALSE;
    snprintf(mw->view.bg_custom, sizeof(mw->view.bg_custom), "%s", path);
    bg_apply(mw);
    return TRUE;
}

const char *mainwin_bg_custom(MainWin *mw) {
    return mw ? mw->view.bg_custom : "";
}

/* ---------- 右上角 ☰ 菜单 ---------- */

static void on_mode_radio(GtkCheckMenuItem *it, gpointer data) {
    MainWin *mw = (MainWin *)data;
    if (!gtk_check_menu_item_get_active(it)) return;
    MainViewMode mode = (MainViewMode)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(it), "mode"));
    mainwin_set_mode(mw, mode);
}

static void on_detail_toggle(GtkCheckMenuItem *it, gpointer data) {
    MainWin *mw = (MainWin *)data;
    mainwin_set_detail_visible(mw, gtk_check_menu_item_get_active(it));
    /* 日视图把详情直接铺在主区，不依赖右侧栏，这里无需重建 */
}

static void on_menu_festivals(GtkMenuItem *it, gpointer data) {
    (void)it;
    mainwin_open_festivals((MainWin *)data);
}

/* 打开统一系统设置对话框（懒创建，整个进程共用一份设置状态） */
void mainwin_open_settings(MainWin *mw) {
    if (!mw) return;
    if (!mw->settings_dlg) {
        mw->settings_dlg = settingsdlg_create(mw, mw->fest,
                                              on_settings_changed, mw);
        GtkWidget *sw = settingsdlg_window((SettingsDlg *)mw->settings_dlg);
        if (mw->win && sw)
            gtk_window_set_transient_for(GTK_WINDOW(sw), GTK_WINDOW(mw->win));
    }
    settingsdlg_present((SettingsDlg *)mw->settings_dlg);
}

static void on_menu_settings(GtkMenuItem *it, gpointer data) {
    (void)it;
    mainwin_open_settings((MainWin *)data);
}

static void on_menu_widget_cfg(GtkMenuItem *it, gpointer data) {
    (void)it;
    mainwin_open_widget_cfg((MainWin *)data);
}

/* 提示语保存后：通知浮窗重载语料并刷新 */
static void on_quote_dlg_changed(void *data) {
    (void)data;
    widget_refresh_last();
}

/* 点「预览」：把选中的提示语连同作品/出处与作者送到浮窗展示 */
static void on_quote_preview(const char *text, const char *source,
                             const char *author, const QuotesStyle *style,
                             void *data) {
    (void)style; (void)data;
    widget_preview_quote_text_with_meta(text, source, author);
}

static void on_menu_quotes(GtkMenuItem *it, gpointer data) {
    (void)it;
    MainWin *mw = (MainWin *)data;
    if (!mw) return;
    /* 懒创建，整个进程共用一份语料模型 —— 浮窗那边也用同一个 quotes.json，
     * 所以这里改完，浮窗下一次刷新会通过 mtime 检测到并重载。 */
    if (!mw->quote_dlg) {
        char *qp = quotes_default_path();
        mw->quotes = quotes_new(qp);
        g_free(qp);
        mw->quote_dlg = quotedlg_create(mw->quotes, on_quote_dlg_changed, mw);
        quotedlg_set_preview_cb2(mw->quote_dlg, on_quote_preview, mw);
        if (mw->win && quotedlg_window(mw->quote_dlg))
            gtk_window_set_transient_for(GTK_WINDOW(quotedlg_window(mw->quote_dlg)),
                GTK_WINDOW(mw->win));
    }
    quotedlg_reload(mw->quote_dlg);
    quotedlg_present(mw->quote_dlg);
}

static void on_todo_dlg_changed(void *data) {
    MainWin *mw = (MainWin *)data;
    /* 待办增删改后主界面的月历图标/周历卡片/详情栏都要跟着刷新，
     * 不能只刷浮窗，否则主窗仍显示旧待办（或已删除的待办）。 */
    if (mw) {
        if (mw->mode == MAINVIEW_MONTH) rebuild_grid(mw);
        else if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
        else rebuild_day(mw);
        render_detail(mw, mw->selected);
    }
    widget_refresh_last();
}

void mainwin_open_todos(MainWin *mw, const char *ymd, gboolean focus_new) {
    if (!mw) return;
    if (!mw->todos) mw->todos = todo_new(NULL);
    if (!mw->todo_dlg) {
        mw->todo_dlg = tododlg_create(mw->todos, on_todo_dlg_changed, mw);
        tododlg_set_engine((TodoDlg *)mw->todo_dlg, mw->engine);
        GtkWidget *tw = tododlg_window((TodoDlg *)mw->todo_dlg);
        if (mw->win && tw)
            gtk_window_set_transient_for(GTK_WINDOW(tw), GTK_WINDOW(mw->win));
    }
    tododlg_present((TodoDlg *)mw->todo_dlg, ymd, focus_new);
}

static void on_menu_todos(GtkMenuItem *it, gpointer data) {
    (void)it;
    mainwin_open_todos((MainWin *)data, NULL, FALSE);
}

static void on_menu_about(GtkMenuItem *it, gpointer data) {
    (void)it; (void)data;
    mainwin_open_about(NULL);
}

/* ---------- 顶栏图标按钮：视图切换 / 跳转 / 显隐 ---------- */

/* 跳到指定年月日：设置选中日，同步 view_year/month，再按当前模式重建 */
static void jump_to_date(MainWin *mw, int y, int m, int d) {
    if (!mw) return;
    if (m < 1 || m > 12) return;
    int last = days_in_month(y, m);
    if (d < 1) d = 1;
    if (d > last) d = last;
    snprintf(mw->selected, sizeof(mw->selected), "%04d-%02d-%02d", y, m, d);
    mw->view_year = y;
    mw->view_month = m;
    if (mw->mode == MAINVIEW_MONTH) {
        switch_month(mw, y, m);
        sync_selected_cell(mw);
    } else {
        if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
        else rebuild_day(mw);
        render_detail(mw, mw->selected);
    }
}

/* 月历视图图标 / 日历（日）视图图标 */
static void on_view_month_btn(GtkButton *b, gpointer data) {
    (void)b;
    mainwin_set_mode((MainWin *)data, MAINVIEW_MONTH);
}
static void on_view_week_btn(GtkButton *b, gpointer data) {
    (void)b;
    mainwin_set_mode((MainWin *)data, MAINVIEW_WEEK);
}

static void on_view_day_btn(GtkButton *b, gpointer data) {
    (void)b;
    mainwin_set_mode((MainWin *)data, MAINVIEW_DAY);
}

/* 跳转图标：弹出年月日对话框，确定后跳到该日 */
static void on_jump_btn(GtkButton *b, gpointer data) {
    (void)b;
    MainWin *mw = (MainWin *)data;
    if (!mw) return;

    GtkWidget *dlg = gtk_dialog_new_with_buttons("跳转到日期",
        GTK_WINDOW(mw->win), GTK_DIALOG_MODAL,
        "_取消", GTK_RESPONSE_CANCEL,
        "_跳转", GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_OK);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));

    int y = 0, m = 0, d = 0;
    sscanf(mw->selected, "%d-%d-%d", &y, &m, &d);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 12);
    GtkWidget *sy = gtk_spin_button_new_with_range(1900, 2100, 1);
    GtkWidget *sm = gtk_spin_button_new_with_range(1, 12, 1);
    GtkWidget *sd = gtk_spin_button_new_with_range(1, 31, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(sy), y);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(sm), m);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(sd), d);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("年"), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), sy, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("月"), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), sm, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("日"), 0, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), sd, 1, 2, 1, 1);
    gtk_box_pack_start(GTK_BOX(area), grid, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        jump_to_date(mw,
            (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(sy)),
            (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(sm)),
            (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(sd)));
    }
    gtk_widget_destroy(dlg);
}

/* 显示图标：勾选当前视图里显示哪些历法/节日/待办 */
static void on_show_lunar_toggle(GtkCheckMenuItem *it, gpointer data) {
    MainWin *mw = (MainWin *)data;
    mw->view.show_lunar = gtk_check_menu_item_get_active(it) ? 1 : 0;
    save_view(mw);
    rebuild_grid(mw);
}
static void on_show_tibetan_toggle(GtkCheckMenuItem *it, gpointer data) {
    MainWin *mw = (MainWin *)data;
    mw->view.show_tibetan = gtk_check_menu_item_get_active(it) ? 1 : 0;
    save_view(mw);
    rebuild_grid(mw);
}
static void on_show_fest_toggle(GtkCheckMenuItem *it, gpointer data) {
    MainWin *mw = (MainWin *)data;
    mw->view.show_fest = gtk_check_menu_item_get_active(it) ? 1 : 0;
    save_view(mw);
    rebuild_grid(mw);
}
static void on_show_todo_toggle(GtkCheckMenuItem *it, gpointer data) {
    MainWin *mw = (MainWin *)data;
    mw->show_todo = gtk_check_menu_item_get_active(it) ? TRUE : FALSE;
    save_view(mw);
    /* 待办图标随显隐重建：月历/周历重排格子，日视图重铺详情 */
    if (mw->mode == MAINVIEW_MONTH) rebuild_grid(mw);
    else if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
    else rebuild_day(mw);
}

static void on_show_jieqi_toggle(GtkCheckMenuItem *it, gpointer data) {
    MainWin *mw = (MainWin *)data;
    gboolean show = gtk_check_menu_item_get_active(it) ? TRUE : FALSE;
    JieqiCfg cfg = *jieqi_get(mw->jieqi);
    cfg.show = show;
    jieqi_set(mw->jieqi, &cfg);
    /* 与「显示与历法」页的类别显示开关保持同步 */
    feststyle_set_kind_visible(mw->fest, FESTK_JIEQI, show);
    if (mw->mode == MAINVIEW_MONTH) rebuild_grid(mw);
    else if (mw->mode == MAINVIEW_WEEK) rebuild_week(mw);
    else rebuild_day(mw);
    widget_refresh_last();
}

static void on_display_btn(GtkButton *b, gpointer data) {
    MainWin *mw = (MainWin *)data;
    GtkWidget *menu = gtk_menu_new();
    const JieqiCfg *jc = jieqi_get(mw->jieqi);
    struct { const char *label; gboolean active; GCallback cb; } items[] = {
        {"显示农历",   mw->view.show_lunar,   G_CALLBACK(on_show_lunar_toggle)},
        {"显示藏历",   mw->view.show_tibetan, G_CALLBACK(on_show_tibetan_toggle)},
        {"显示节日",   mw->view.show_fest,    G_CALLBACK(on_show_fest_toggle)},
        {"显示节气",   (jc ? jc->show : TRUE) &&
                       feststyle_kind_visible(mw->fest, FESTK_JIEQI),
                       G_CALLBACK(on_show_jieqi_toggle)},
        {"显示待办事项", mw->show_todo,        G_CALLBACK(on_show_todo_toggle)},
    };
    for (guint i = 0; i < G_N_ELEMENTS(items); i++) {
        GtkWidget *it = gtk_check_menu_item_new_with_label(items[i].label);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), items[i].active);
        g_signal_connect(it, "toggled", items[i].cb, mw);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }
    gtk_widget_show_all(menu);
    gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(b),
        GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

/* 桌面浮窗 / 面板挂靠 单选：浮窗常驻显示即桌面浮窗、隐藏即面板挂靠，
 * 统一经 widget_set_panel_mode 写 click_action、显隐浮窗并同步托盘勾选，
 * Panel 插件通过 mtime 热重载同步右键单选项。 */
static void on_panel_mode_radio(GtkMenuItem *it, gpointer data) {
    (void)data;
    if (!gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(it))) return;
    gboolean panel_mode =
        GPOINTER_TO_INT(g_object_get_data(G_OBJECT(it), "managed")) != 0;
    widget_set_panel_mode(panel_mode);
}

/* 顶栏备忘录按钮：打开 Markdown 随手记 */
static void on_memo_btn(GtkButton *b, gpointer data) {
    (void)b; (void)data;
    memodlg_open_global(FALSE);
}

static void on_todo_btn(GtkButton *b, gpointer data) {
    (void)b;
    MainWin *mw = (MainWin *)data;
    if (!mw) return;
    mainwin_open_todos(mw, NULL, TRUE);
}

/* 显示项左边的桌面浮窗 / 面板挂靠按钮：单一单选切换模式，外加面板属性入口 */
static void on_panel_btn(GtkButton *b, gpointer data) {
    MainWin *mw = (MainWin *)data;
    GtkWidget *menu = gtk_menu_new();

    PanelViewModel *pv = panelview_new(NULL);
    gboolean managed = panelview_get(pv)->click_action == 1;
    panelview_free(pv);

    GSList *group = NULL;
    GtkWidget *mi_desk = gtk_radio_menu_item_new_with_label(group, "桌面浮窗（显示浮窗）");
    group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(mi_desk));
    GtkWidget *mi_panel = gtk_radio_menu_item_new_with_label(group, "面板挂靠（隐藏浮窗）");
    gtk_widget_set_tooltip_text(mi_desk, "浮窗常驻桌面，左键打开主界面");
    gtk_widget_set_tooltip_text(mi_panel, "浮窗隐藏，由面板左键按需弹出/收起");
    g_object_set_data(G_OBJECT(mi_desk), "managed", GINT_TO_POINTER(0));
    g_object_set_data(G_OBJECT(mi_panel), "managed", GINT_TO_POINTER(1));
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi_desk), !managed);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi_panel), managed);
    g_signal_connect(mi_desk, "activate", G_CALLBACK(on_panel_mode_radio), NULL);
    g_signal_connect(mi_panel, "activate", G_CALLBACK(on_panel_mode_radio), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi_desk);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi_panel);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    GtkWidget *mi_cfg = gtk_menu_item_new_with_label("面板插件属性…");
    g_signal_connect_swapped(mi_cfg, "activate",
                             G_CALLBACK(mainwin_open_widget_cfg), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi_cfg);

    gtk_widget_show_all(menu);
    gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(b),
        GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

static GtkWidget *build_hamburger_menu(MainWin *mw) {
    GtkWidget *menu = gtk_menu_new();
    GSList *group = NULL;
    static const char *labels[] = {"月视图", "周视图", "日视图"};

    for (int i = 0; i < 3; i++) {
        GtkWidget *it = gtk_radio_menu_item_new_with_label(group, labels[i]);
        group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(it));
        g_object_set_data(G_OBJECT(it), "mode", GINT_TO_POINTER(i));
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), (int)mw->mode == i);
        g_signal_connect(it, "toggled", G_CALLBACK(on_mode_radio), mw);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    GtkWidget *ck = gtk_check_menu_item_new_with_label("显示详情栏");
    g_object_set_data(G_OBJECT(ck), "is_detail", GINT_TO_POINTER(1));
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ck), mw->show_detail);
    g_signal_connect(ck, "toggled", G_CALLBACK(on_detail_toggle), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), ck);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    GtkWidget *it = gtk_menu_item_new_with_label("节日管理");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_festivals), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    it = gtk_menu_item_new_with_label("待办事项");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_todos), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    it = gtk_menu_item_new_with_label("提示语管理");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_quotes), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    GtkWidget *cfg = gtk_menu_item_new_with_label("系统设置…");
    g_signal_connect(cfg, "activate", G_CALLBACK(on_menu_settings), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), cfg);

    it = gtk_menu_item_new_with_label("桌面浮窗配置…");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_widget_cfg), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    it = gtk_menu_item_new_with_label("关于");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_about), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    gtk_widget_show_all(menu);
    return menu;
}

/* ---------- 创建 ---------- */

MainWin *mainwin_create(Engine *engine) {
    MainWin *mw = g_new0(MainWin, 1);
    mw->engine = engine;
    load_view(mw);
    mw->tv = todoview_new(NULL);   /* 待办类型颜色（与浮窗共享 todoview.json） */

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

    /* 节日字体/颜色：共享配置文件，覆盖月历格子节日文字 */
    mw->fest = feststyle_new(NULL);
    apply_fest_style(mw);
    /* 当日详情独立字体/字号 */
    mw->dstyle = detailstyle_new(NULL);
    apply_detail_style(mw);

    /* 二十四节气独立配置；各类别小图标统一由 iconstyle 现画并取类别色 */
    mw->jieqi = jieqi_new(NULL);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "mwroot");
    gtk_container_add(GTK_CONTAINER(win), root);

    /* ---- 顶栏：最左 [回到今天] 图标，正中 « ‹ ◂ 年月 ▸ › »，最右 [☰] ----
     * 功能项收进右上角 ☰。导航组用 GtkOverlay 严格居中（盒模型两端控件
     * 宽度不等，单靠弹簧会偏）；图标是 GtkImage，无独立 GdkWindow，
     * 离屏渲染也能正常画出。 */
    GtkWidget *topov = gtk_overlay_new();
    gtk_widget_set_name(topov, "topbar");
    gtk_box_pack_start(GTK_BOX(root), topov, FALSE, FALSE, 0);

    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_name(top, "topbarrow");
    gtk_container_add(GTK_CONTAINER(topov), top);

    /* 顶栏图标按钮统一用 topicon 样式（圆角方形，形状一致）。
     * 图标为 PNG（本机 gdk-pixbuf 无 SVG loader，SVG 会退化成文字）。 */
#define NEW_ICON_BTN(var, file, tip, fallback) do { \
        (var) = gtk_button_new(); \
        gtk_widget_set_name((var), "topicon"); \
        gtk_widget_set_tooltip_text((var), (tip)); \
        GdkPixbuf *pb_ = NULL; \
        if (mw->asset_dir) { \
            char *tp_ = g_build_filename(mw->asset_dir, (file), NULL); \
            pb_ = gdk_pixbuf_new_from_file_at_size(tp_, 18, 18, NULL); \
            g_free(tp_); \
        } \
        if (pb_) { \
            gtk_button_set_image(GTK_BUTTON(var), gtk_image_new_from_pixbuf(pb_)); \
            g_object_unref(pb_); \
        } else gtk_button_set_label(GTK_BUTTON(var), (fallback)); \
    } while (0)

    /* 最左：回到今天 */
    NEW_ICON_BTN(mw->today_btn, "today.png", "回到今天（T）", "今");
    g_signal_connect(mw->today_btn, "clicked", G_CALLBACK(on_today), mw);
    gtk_box_pack_start(GTK_BOX(top), mw->today_btn, FALSE, FALSE, 0);

    /* 回到今天右侧：月历 / 周历 / 日历（日）视图 切换图标，顺序与视图一致 */
    NEW_ICON_BTN(mw->view_month_btn, "view-month.png", "月历视图", "月");
    g_signal_connect(mw->view_month_btn, "clicked", G_CALLBACK(on_view_month_btn), mw);
    gtk_box_pack_start(GTK_BOX(top), mw->view_month_btn, FALSE, FALSE, 0);

    NEW_ICON_BTN(mw->view_week_btn, "view-week.png", "周历视图", "周");
    g_signal_connect(mw->view_week_btn, "clicked", G_CALLBACK(on_view_week_btn), mw);
    gtk_box_pack_start(GTK_BOX(top), mw->view_week_btn, FALSE, FALSE, 0);

    NEW_ICON_BTN(mw->view_day_btn, "view-day.png", "日历（日）视图", "日");
    g_signal_connect(mw->view_day_btn, "clicked", G_CALLBACK(on_view_day_btn), mw);
    gtk_box_pack_start(GTK_BOX(top), mw->view_day_btn, FALSE, FALSE, 0);

    /* 日期跳转移到日视图图标右边，与视图切换同在一组 */
    NEW_ICON_BTN(mw->jump_btn, "jump.png", "跳转到指定日期", "跳");
    g_signal_connect(mw->jump_btn, "clicked", G_CALLBACK(on_jump_btn), mw);
    gtk_box_pack_start(GTK_BOX(top), mw->jump_btn, FALSE, FALSE, 0);

    /* 居中的导航组：年双尖角 / 月单尖角 / 日红三角，标题夹在日的中间。
     * 六个翻页按钮统一走 NEW_ICON_BTN（18x18 PNG + topicon 圆角方形），
     * 与回到今天、视图切换、跳转、显隐、汉堡菜单图标风格完全一致；
     * 不再用 « ‹ ◂ ▸ › » 字形，避免字体度量导致的形态/大小不统一。 */
    GtkWidget *nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_name(nav, "navgroup");
    gtk_widget_set_halign(nav, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(nav, GTK_ALIGN_CENTER);

    GtkWidget *yprev = NULL, *prev = NULL, *dprev = NULL;
    GtkWidget *dnext = NULL, *next = NULL, *ynext = NULL;

    NEW_ICON_BTN(yprev, "nav-prev-year.png", "上一年", "«");
    g_signal_connect(yprev, "clicked", G_CALLBACK(on_prev_year), mw);
    gtk_box_pack_start(GTK_BOX(nav), yprev, FALSE, FALSE, 0);

    NEW_ICON_BTN(prev, "nav-prev-month.png", "上一月", "‹");
    g_signal_connect(prev, "clicked", G_CALLBACK(on_prev), mw);
    gtk_box_pack_start(GTK_BOX(nav), prev, FALSE, FALSE, 0);

    /* 上一日：始终按天移动，与按视图单位翻动的单尖角不同（朱红三角） */
    NEW_ICON_BTN(dprev, "nav-prev-day.png", "上一日", "◂");
    g_signal_connect(dprev, "clicked", G_CALLBACK(on_prev_day), mw);
    gtk_box_pack_start(GTK_BOX(nav), dprev, FALSE, FALSE, 0);

    mw->ym_label = gtk_label_new("");
    gtk_widget_set_name(mw->ym_label, "ymlabel");
    gtk_box_pack_start(GTK_BOX(nav), mw->ym_label, FALSE, FALSE, 0);

    NEW_ICON_BTN(dnext, "nav-next-day.png", "下一日", "▸");
    g_signal_connect(dnext, "clicked", G_CALLBACK(on_next_day), mw);
    gtk_box_pack_start(GTK_BOX(nav), dnext, FALSE, FALSE, 0);

    NEW_ICON_BTN(next, "nav-next-month.png", "下一月", "›");
    g_signal_connect(next, "clicked", G_CALLBACK(on_next), mw);
    gtk_box_pack_start(GTK_BOX(nav), next, FALSE, FALSE, 0);

    NEW_ICON_BTN(ynext, "nav-next-year.png", "下一年", "»");
    g_signal_connect(ynext, "clicked", G_CALLBACK(on_next_year), mw);
    gtk_box_pack_start(GTK_BOX(nav), ynext, FALSE, FALSE, 0);

    /* 主 child 中间留弹簧撑开两端，导航组由 overlay 覆盖居中 */
    gtk_box_pack_start(GTK_BOX(top), gtk_label_new(""), TRUE, TRUE, 0);

    /* 右侧：备忘录 / 待办事项 / 桌面浮窗显隐 / 显示项显隐 / 汉堡菜单。
     * pack_end 的调用顺序与视觉左右相反（后调用的更靠左），
     * 所以按 hamburger → display → panel → todo → memo 调用，
     * 得到视觉顺序 memo, todo, panel, display, hamburger：
     * 备忘录位于桌面浮窗图标左边，待办事项位于备忘录右边。 */

    /* 右上角汉堡菜单：与其他顶栏按钮同样用 PNG 图标，尺寸形状严格一致。
     * 之前用「☰」字形，受字体度量影响会比其余图标按钮大一圈。 */
    GtkWidget *hb = gtk_menu_button_new();
    gtk_widget_set_name(hb, "hamburger");
    gtk_widget_set_size_request(hb, 26, 26);
    {
        GdkPixbuf *pb = NULL;
        if (mw->asset_dir) {
            char *tp = g_build_filename(mw->asset_dir, "menu.png", NULL);
            pb = gdk_pixbuf_new_from_file_at_size(tp, 18, 18, NULL);
            g_free(tp);
        }
        if (pb) {
            gtk_button_set_image(GTK_BUTTON(hb), gtk_image_new_from_pixbuf(pb));
            g_object_unref(pb);
        } else gtk_button_set_label(GTK_BUTTON(hb), "☰");
    }
    gtk_widget_set_tooltip_text(hb, "菜单：视图 / 节日管理 / 系统配置 / 关于");
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(hb), build_hamburger_menu(mw));
    gtk_box_pack_end(GTK_BOX(top), hb, FALSE, FALSE, 0);
    mw->hamburger = hb;

    /* 显示图标（汉堡左边） */
    NEW_ICON_BTN(mw->display_btn, "display.png", "显示项（农历/藏历/节日/待办）", "显");
    g_signal_connect(mw->display_btn, "clicked", G_CALLBACK(on_display_btn), mw);
    gtk_box_pack_end(GTK_BOX(top), mw->display_btn, FALSE, FALSE, 0);

    /* 桌面浮窗 / 面板挂靠 显示控制图标（显示项左边） */
    NEW_ICON_BTN(mw->panel_btn, "panel.png", "桌面浮窗 / 面板挂靠 显示与切换（含属性）", "挂");
    g_signal_connect(mw->panel_btn, "clicked", G_CALLBACK(on_panel_btn), mw);
    gtk_box_pack_end(GTK_BOX(top), mw->panel_btn, FALSE, FALSE, 0);

    /* 待办事项管理图标（备忘录右边） */
    NEW_ICON_BTN(mw->todo_btn, "todo.png", "待办事项管理", "办");
    g_signal_connect(mw->todo_btn, "clicked", G_CALLBACK(on_todo_btn), mw);
    gtk_box_pack_end(GTK_BOX(top), mw->todo_btn, FALSE, FALSE, 0);

    /* 备忘录图标（桌面浮窗图标左边、待办事项左边） */
    NEW_ICON_BTN(mw->memo_btn, "memo.png", "备忘录（Markdown 随手记）", "记");
    g_signal_connect(mw->memo_btn, "clicked", G_CALLBACK(on_memo_btn), mw);
    gtk_box_pack_end(GTK_BOX(top), mw->memo_btn, FALSE, FALSE, 0);

    /* 导航组作为 overlay 覆盖层：相对窗口严格居中，且保持可点击 */
    gtk_overlay_add_overlay(GTK_OVERLAY(topov), nav);

    /* ---- 主体：视图区（月/周/日三选一）+ 右详情 ---- */
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(root), body, TRUE, TRUE, 0);

    /* 月视图：星期表头 + 网格 */
    GtkWidget *month_view = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    mw->month_view = month_view;
    gtk_box_pack_start(GTK_BOX(body), month_view, TRUE, TRUE, 0);

    GtkWidget *wh = gtk_grid_new();
    mw->week_head = wh;
    gtk_widget_set_name(wh, "weekhead");
    gtk_grid_set_column_homogeneous(GTK_GRID(wh), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(wh), CELL_SPACING);
    gtk_widget_set_margin_start(wh, GRID_PAD);
    gtk_widget_set_margin_end(wh, GRID_PAD);
    rebuild_month_head(mw);
    gtk_box_pack_start(GTK_BOX(month_view), wh, FALSE, FALSE, 0);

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
    gtk_box_pack_start(GTK_BOX(month_view), grid, TRUE, TRUE, 0);

    /* 周视图：七张横向日卡片 */
    GtkWidget *week_view = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(week_view, "weekview");
    mw->week_view = week_view;
    GtkWidget *wgrid = gtk_grid_new();
    gtk_widget_set_name(wgrid, "weekgrid");
    mw->week_grid = wgrid;
    gtk_grid_set_column_homogeneous(GTK_GRID(wgrid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(wgrid), CELL_SPACING);
    gtk_widget_set_margin_start(wgrid, GRID_PAD);
    gtk_widget_set_margin_end(wgrid, GRID_PAD);
    gtk_widget_set_margin_top(wgrid, 14);
    gtk_widget_set_margin_bottom(wgrid, 12);
    gtk_box_pack_start(GTK_BOX(week_view), wgrid, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(body), week_view, TRUE, TRUE, 0);
    g_signal_connect(week_view, "draw", G_CALLBACK(on_bg_draw), mw);

    /* 日视图：把选中日详情铺满主区 */
    GtkWidget *day_view = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_name(day_view, "dayview");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(day_view),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    mw->day_view = day_view;
    GtkWidget *day_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    mw->day_box = day_box;
    gtk_widget_set_name(day_box, "detail");
    gtk_widget_set_margin_start(day_box, 24);
    gtk_widget_set_margin_end(day_box, 24);
    gtk_widget_set_margin_top(day_box, 16);
    gtk_container_add(GTK_CONTAINER(day_view), day_box);
    gtk_box_pack_start(GTK_BOX(body), day_view, TRUE, TRUE, 0);
    g_signal_connect(day_view, "draw", G_CALLBACK(on_bg_draw), mw);

    /* 右侧详情：头部（标题 + 收起按钮）+ 可滚动正文。
     * 收起按钮放在这里而不是详情正文里 —— 详情正文每次渲染都会被
     * mainwin_clear_box() 清空重建，放进去的按钮会被一起销毁。 */
    GtkWidget *dwrap = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(dwrap, "detailwrap");
    gtk_widget_set_size_request(dwrap, 284, -1);
    mw->detail_sw = dwrap;
    gtk_box_pack_end(GTK_BOX(body), dwrap, FALSE, FALSE, 0);

    /* 详情头：「当日详情」在整行居中显示；gtk_box_set_center_widget 以整行
     * 宽度为基准放置中间控件，不受右侧收起按钮宽度影响。 */
    GtkWidget *dhead = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_name(dhead, "detailhead");
    /* 左端放等宽的不可见占位，与右侧收起按钮对称，保证标题视觉居中 */
    GtkWidget *lpad = gtk_label_new("");
    gtk_widget_set_size_request(lpad, 26, -1);
    gtk_box_pack_start(GTK_BOX(dhead), lpad, FALSE, FALSE, 0);
    GtkWidget *dtitle = gtk_label_new("当日详情");
    gtk_widget_set_name(dtitle, "detailtitle");
    gtk_label_set_xalign(GTK_LABEL(dtitle), 0.5);
    gtk_box_set_center_widget(GTK_BOX(dhead), dtitle);

    GtkWidget *collapse = gtk_button_new_with_label("›");
    gtk_widget_set_name(collapse, "detailcollapse");
    gtk_widget_set_tooltip_text(collapse, "收起详情栏（也可在 ☰ 菜单里开关）");
    g_signal_connect(collapse, "clicked", G_CALLBACK(on_detail_collapse), mw);
    gtk_box_pack_end(GTK_BOX(dhead), collapse, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(dwrap), dhead, FALSE, FALSE, 0);

    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_box_pack_start(GTK_BOX(dwrap), sw, TRUE, TRUE, 0);

    GtkWidget *detail = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    mw->detail_box = detail;
    gtk_widget_set_name(detail, "detail");
    gtk_container_add(GTK_CONTAINER(sw), detail);

    /* 详情栏收起后贴在窗口右缘的展开窄条。
     * 没有它的话，收起后用户只能去 ☰ 菜单里重新勾「显示详情栏」，
     * 不够直白。 */
    GtkWidget *dexp = gtk_button_new_with_label("‹");
    gtk_widget_set_name(dexp, "detailexpand");
    gtk_widget_set_tooltip_text(dexp, "展开详情栏");
    g_signal_connect(dexp, "clicked", G_CALLBACK(on_detail_expand), mw);
    mw->detail_expand = dexp;
    gtk_box_pack_end(GTK_BOX(body), dexp, FALSE, FALSE, 0);

    /* 初始定位到今天 */
    GDateTime *dt = g_date_time_new_now_local();
    mw->view_year = g_date_time_get_year(dt);
    mw->view_month = g_date_time_get_month(dt);
    g_date_time_unref(dt);
    today_ymd(mw->selected, sizeof(mw->selected));
    update_title(mw);

    /* 应用持久化的视图模式与详情栏可见性（只切控件可见性，不重建数据） */
    gtk_widget_set_visible(mw->detail_sw, mw->show_detail);
    apply_mode(mw);

    return mw;
}

void mainwin_destroy(MainWin *mw) {
    if (!mw) return;
    if (mw->warm_id) { g_source_remove(mw->warm_id); mw->warm_id = 0; }
    if (mw->upc_id) { g_source_remove(mw->upc_id); mw->upc_id = 0; }
    if (mw->fest_dlg) { festdlg_destroy(mw->fest_dlg); mw->fest_dlg = NULL; }
    if (mw->quote_dlg) { quotedlg_destroy(mw->quote_dlg); mw->quote_dlg = NULL; }
    if (mw->settings_dlg) {
        settingsdlg_destroy((SettingsDlg *)mw->settings_dlg);
        mw->settings_dlg = NULL;
    }
    if (mw->todo_dlg) {
        tododlg_destroy((TodoDlg *)mw->todo_dlg);
        mw->todo_dlg = NULL;
    }
    if (mw->widget_cfg_dlg) {
        widgetdlg_destroy(mw->widget_cfg_dlg);
        mw->widget_cfg_dlg = NULL;
    }
    if (mw->todos) { todo_free(mw->todos); mw->todos = NULL; }
    if (mw->tv) { todoview_free(mw->tv); mw->tv = NULL; }
    if (mw->quotes) { quotes_free(mw->quotes); mw->quotes = NULL; }
    if (mw->fest) { feststyle_free(mw->fest); mw->fest = NULL; }
    if (mw->dstyle) { detailstyle_free(mw->dstyle); mw->dstyle = NULL; }
    if (mw->jieqi) { jieqi_free(mw->jieqi); mw->jieqi = NULL; }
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
    if (mw->fest_css) {
        GdkScreen *scr = mw->win ? gtk_widget_get_screen(mw->win)
                                 : gdk_screen_get_default();
        if (scr) gtk_style_context_remove_provider_for_screen(
            scr, GTK_STYLE_PROVIDER(mw->fest_css));
        g_object_unref(mw->fest_css);
        mw->fest_css = NULL;
    }
    if (mw->detail_css) {
        GdkScreen *scr = mw->win ? gtk_widget_get_screen(mw->win)
                                 : gdk_screen_get_default();
        if (scr) gtk_style_context_remove_provider_for_screen(
            scr, GTK_STYLE_PROVIDER(mw->detail_css));
        g_object_unref(mw->detail_css);
        mw->detail_css = NULL;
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
    /* 关键：show_all 会递归把所有子控件置为可见，把 apply_mode() 里对
     * month_view / week_view / day_view / detail_sw 的 set_visible(FALSE)
     * 全部覆盖掉 —— 于是月 / 周 / 日三个视图同时摊在一屏上，右侧详情栏
     * 也收不起来，还因为三视图瓜分宽度被挤成一条一字一行的窄条。
     *
     * 所以 show_all 之后必须重新 apply_mode() 一次，把「当前视图 + 详情栏」
     * 的可见性重建为唯一真相。 */
    apply_mode(mw);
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

const char *mainwin_asset_dir(MainWin *mw) {
    return mw ? mw->asset_dir : NULL;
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

void mainwin_open_widget_cfg(MainWin *mw) {
    if (!mw) return;
    if (!mw->widget_cfg_dlg) {
        mw->widget_cfg_dlg = widgetdlg_create(mw, on_settings_changed, mw);
        /* 窗口被强制销毁时置空宿主指针，避免配置刷新访问已释放控件 */
        widgetdlg_set_owner_ptr(mw->widget_cfg_dlg, &mw->widget_cfg_dlg);
    }
    widgetdlg_present(mw->widget_cfg_dlg);
}

void mainwin_set_notify_cb(MainWin *mw, MainWinNotifyFn fn, void *data) {
    if (!mw) return;
    mw->notify_cb = fn;
    mw->notify_data = data;
}

gboolean mainwin_preview_notification(MainWin *mw, const char *title, const char *body) {
    if (!mw || !mw->notify_cb) return FALSE;
    mw->notify_cb(title ? title : "", body ? body : "", mw->notify_data);
    return TRUE;
}

void mainwin_open_about(MainWin *mw) {
    GtkWidget *parent = mw ? mw->win : NULL;
    GtkWidget *dlg = gtk_message_dialog_new_with_markup(
        parent ? GTK_WINDOW(parent) : NULL,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_INFO, GTK_BUTTONS_CLOSE,
        "<b>luntib · 藏汉双历</b>\n\n"
        "公历 + 农历 + 藏历 + 节日的 Linux 桌面历法程序。\n"
        "名称取自 lunar（农历）与 tibetan（藏历）。\n\n"
        "纯 C + GTK3 + Duktape，无浏览器内核。\n"
        "历法算法基于 lunar-javascript（MIT）。\n\n"
        "版本 " LUNTIB_VERSION "　·　MIT 许可");
    gtk_window_set_title(GTK_WINDOW(dlg), "关于");
    gtk_window_set_icon_name(GTK_WINDOW(dlg), "luntib");
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}
