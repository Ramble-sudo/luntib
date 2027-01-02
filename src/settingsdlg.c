/* settingsdlg.c —— 「系统设置」对话框（显示与历法 / 主题与背景 / Panel 插件）
 *
 * 配置入口按职责归位：
 *   · 本页：显示与历法（历法行、7 类节日显隐、月/周/日视图与详情栏、
 *           公历/农历/藏历字体字号颜色、当日详情独立字体字号）、主题与背景、
 *           XFCE Panel 插件的勾选组合/滚动/字号/颜色/点击行为；
 *   · 节日管理 → 类别管理：7 类节日的字体/颜色/小图标/提醒/节日介绍；
 *   · 独立「桌面浮窗配置」：浮窗内容开关与各组件独立样式。
 *
 * 显示类设置通过 mainwin 的公开接口写回 view.json；类别显隐与公历/农历/藏历
 * 样式写回 feststyle.json；当日详情字体/字号写回 detailstyle.json。
 */
#include "settingsdlg.h"
#include "theme.h"
#include "feststyle.h"
#include "detailstyle.h"
#include "iconstyle.h"
#include "widgetdlg.h"
#include "widget.h"
#include "panelview.h"
#include "panelviewdlg.h"
#include "jieqi.h"
#include "bg.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 「显示与历法」页里的 7 个可独立显隐的节日类别 */
#define VIS_KIND_N 7
static const FestKind g_vis_kinds[VIS_KIND_N] = {
    FESTK_FEST_LUNAR, FESTK_FEST_TIBETAN, FESTK_JIEQI,
    FESTK_FEST_HAN,   FESTK_FEST_HANFAST, FESTK_FEST_TIBSPECIAL,
    FESTK_FEST_SOLAR
};
/* 公历 / 农历 / 藏历三行字体样式 */
static const FestKind g_cal_kinds[3] = {
    FESTK_SOLAR, FESTK_LUNAR, FESTK_TIBETAN
};

struct SettingsDlg {
    MainWin *mw;
    FestStyleModel *fest;
    DetailStyleModel *detail;    /* 当日详情独立字体/字号 */
    JieqiModel *jieqi;           /* 仅用于同步节气显示开关（旧版兼容） */
    PanelViewModel *pv;          /* XFCE Panel 插件显示配置 */
    void (*changed_cb)(void *);
    void *cb_data;
    GtkWidget *win;
    GtkCssProvider *css;         /* 对话框整体主题（可换肤） */
    gboolean loading;            /* 同步控件时抑制回调 */

    /* 页1：显示与历法 */
    GtkWidget *ck_lunar, *ck_tibetan;
    GtkWidget *week_start_combo; /* 每周第一天：周日 / 周一 / 周六 */
    GtkWidget *rb_mode[3];
    GtkWidget *ck_detail;
    GtkWidget *ck_kind[VIS_KIND_N]; /* 7 类节日显示开关 */
    GtkWidget *cal_font[3];      /* 公历 / 农历 / 藏历 字体 */
    GtkWidget *cal_size[3];      /* 字号 */
    GtkWidget *cal_color_ck[3];  /* 自定义颜色 */
    GtkWidget *cal_color[3];     /* 颜色按钮 */
    GtkWidget *detail_font;      /* 当日详情字体（空=默认） */
    GtkWidget *detail_size;      /* 当日详情基准字号（0=默认） */

    /* 页1：开机启动 */
    GtkWidget *ck_autostart;      /* 开机自动启动 */
    GtkWidget *ck_autostart_main; /* 开机启动时显示主界面（取消=仅托盘/浮窗） */

    /* 页2：主题与背景 */
    GtkWidget *rb_theme[8];
    GtkWidget *ck_bg;
    GtkWidget *bg_combo;
    GtkWidget *bg_current;
};

static void sync_controls(SettingsDlg *d);

/* ---------- 主题 ---------- */

static void apply_css(SettingsDlg *d, const char *id) {
    GdkScreen *scr = d->win ? gtk_widget_get_screen(d->win)
                            : gdk_screen_get_default();
    if (!scr) return;
    const Theme *t = theme_by_id(id ? id : theme_saved_id());
    char *text = theme_make_dialog_css(t);
    if (d->css) {
        gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(d->css));
        g_object_unref(d->css);
    }
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, text, -1, NULL);
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    d->css = p;
    g_free(text);
}

void settingsdlg_refresh_theme(SettingsDlg *d, const char *id) {
    if (d) apply_css(d, id);
}

static void rgba_hex(const GdkRGBA *c, char *out, size_t n) {
    snprintf(out, n, "#%02x%02x%02x",
             (int)(c->red * 255.0 + 0.5),
             (int)(c->green * 255.0 + 0.5),
             (int)(c->blue * 255.0 + 0.5));
}

/* ---------- 显示与历法（页1） ---------- */

static void view_changed(SettingsDlg *d) {
    if (!d || d->loading || !d->mw) return;
    MainWinView v;
    mainwin_get_view(d->mw, &v);
    v.show_lunar = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_lunar)) ? 1 : 0;
    v.show_tibetan = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_tibetan)) ? 1 : 0;
    if (d->week_start_combo) {
        int idx = gtk_combo_box_get_active(GTK_COMBO_BOX(d->week_start_combo));
        static const int ws_map[3] = { 0, 1, 6 };   /* 周日 / 周一 / 周六 */
        if (idx >= 0 && idx < 3) v.week_start = ws_map[idx];
    }
    mainwin_set_view(d->mw, &v);

    for (int i = 0; i < 3; i++) {
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->rb_mode[i]))) {
            mainwin_set_mode(d->mw, (MainViewMode)i);
            break;
        }
    }
    mainwin_set_detail_visible(d->mw,
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_detail)));
}

static void on_view_toggle(GtkWidget *w, gpointer data) {
    (void)w;
    view_changed((SettingsDlg *)data);
}

/* 7 类节日显示开关：写 feststyle.json 的 styles.<kind>.visible；
 * 节气同时同步 jieqi.json 的 show，兼容托盘旧版节气提醒判断。 */
static void on_kind_visible_toggled(GtkWidget *w, gpointer data) {
    (void)w;
    SettingsDlg *d = (SettingsDlg *)data;
    if (!d || d->loading) return;
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "vkind"));
    if (idx < 0 || idx >= VIS_KIND_N) return;
    FestKind k = g_vis_kinds[idx];
    gboolean show = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w));
    feststyle_set_kind_visible(d->fest, k, show);
    if (k == FESTK_JIEQI && d->jieqi) {
        JieqiCfg cfg = *jieqi_get(d->jieqi);
        cfg.show = show;
        jieqi_set(d->jieqi, &cfg);
    }
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

/* 公历 / 农历 / 藏历字体、字号、颜色 */
static void commit_cal_style(SettingsDlg *d, int row) {
    if (!d || d->loading) return;
    FestStyle st;
    memset(&st, 0, sizeof(st));
    snprintf(st.font, sizeof(st.font), "%s",
             gtk_entry_get_text(GTK_ENTRY(d->cal_font[row])));
    st.size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->cal_size[row]));
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->cal_color_ck[row]))) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(d->cal_color[row]), &rgba);
        rgba_hex(&rgba, st.color, sizeof(st.color));
    }
    feststyle_set_rule(d->fest, g_cal_kinds[row], &st);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

static void on_cal_changed(GtkWidget *w, gpointer data) {
    int row = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "calrow"));
    commit_cal_style((SettingsDlg *)data, row);
}

static void on_cal_color_ck(GtkWidget *w, gpointer data) {
    SettingsDlg *d = (SettingsDlg *)data;
    int row = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "calrow"));
    gboolean custom = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w));
    gtk_widget_set_sensitive(d->cal_color[row], custom);
    commit_cal_style(d, row);
}

static void on_cal_reset(GtkButton *b, gpointer data) {
    SettingsDlg *d = (SettingsDlg *)data;
    int row = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "calrow"));
    d->loading = TRUE;
    gtk_entry_set_text(GTK_ENTRY(d->cal_font[row]), "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->cal_size[row]), 0);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->cal_color_ck[row]), FALSE);
    gtk_widget_set_sensitive(d->cal_color[row], FALSE);
    d->loading = FALSE;
    feststyle_reset_rule(d->fest, g_cal_kinds[row]);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

/* 当日详情独立字体与字号 */
static void on_detail_changed(GtkWidget *w, gpointer data) {
    (void)w;
    SettingsDlg *d = (SettingsDlg *)data;
    if (!d || d->loading) return;
    const char *font = gtk_entry_get_text(GTK_ENTRY(d->detail_font));
    int size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->detail_size));
    detailstyle_set(d->detail, font, size);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

static void on_detail_reset(GtkButton *b, gpointer data) {
    (void)b;
    SettingsDlg *d = (SettingsDlg *)data;
    if (!d) return;
    d->loading = TRUE;
    gtk_entry_set_text(GTK_ENTRY(d->detail_font), "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->detail_size), 0);
    d->loading = FALSE;
    detailstyle_reset(d->detail);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

/* ---------- 主题与背景（页2） ---------- */

static void on_theme_toggled(GtkToggleButton *b, gpointer data) {
    SettingsDlg *d = (SettingsDlg *)data;
    if (d->loading || !gtk_toggle_button_get_active(b) || !d->mw) return;
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "tid");
    if (!id) return;
    MainWinView v;
    mainwin_get_view(d->mw, &v);
    snprintf(v.theme, sizeof(v.theme), "%s", id);
    mainwin_set_view(d->mw, &v);   /* theme 变化会触发 apply_theme */
}

static void bg_changed(SettingsDlg *d) {
    if (!d || d->loading || !d->mw) return;
    MainWinView v;
    mainwin_get_view(d->mw, &v);
    v.show_bg = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_bg)) ? 1 : 0;
    int grp = gtk_combo_box_get_active(GTK_COMBO_BOX(d->bg_combo));
    if (grp < 0) grp = 0;
    if (grp != v.bg_group) v.bg_pick = -1;   /* 换组后回到轮换 */
    v.bg_group = grp;
    mainwin_set_view(d->mw, &v);
    sync_controls(d);
}

static void on_bg_toggle(GtkWidget *w, gpointer data) {
    (void)w;
    bg_changed((SettingsDlg *)data);
}
static void on_bg_combo(GtkComboBox *cb, gpointer data) {
    (void)cb;
    bg_changed((SettingsDlg *)data);
}

static void on_bg_step_btn(GtkButton *b, gpointer data) {
    SettingsDlg *d = (SettingsDlg *)data;
    int delta = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "step"));
    mainwin_bg_step(d->mw, delta);
    sync_controls(d);
}

static void on_bg_reset(GtkButton *b, gpointer data) {
    (void)b;
    SettingsDlg *d = (SettingsDlg *)data;
    MainWinView v;
    mainwin_get_view(d->mw, &v);
    v.bg_group = 0;
    v.bg_pick = -1;
    v.bg_custom[0] = 0;
    v.show_bg = 1;
    mainwin_set_view(d->mw, &v);
    sync_controls(d);
}

static void on_bg_custom(GtkButton *b, gpointer data) {
    (void)b;
    SettingsDlg *d = (SettingsDlg *)data;
    GtkWidget *fc = gtk_file_chooser_dialog_new("选择背景纹样图片",
        GTK_WINDOW(d->win), GTK_FILE_CHOOSER_ACTION_OPEN,
        "取消", GTK_RESPONSE_CANCEL, "使用", GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, "图片（SVG / PNG / JPG / WebP）");
    const char *pats[] = {"*.svg","*.SVG","*.png","*.PNG","*.jpg","*.jpeg",
                          "*.JPG","*.JPEG","*.webp","*.WEBP"};
    for (unsigned i = 0; i < sizeof(pats)/sizeof(pats[0]); i++)
        gtk_file_filter_add_pattern(ff, pats[i]);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    char *chosen = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT)
        chosen = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!chosen) return;
    if (!mainwin_set_bg_custom(d->mw, chosen)) {
        GtkWidget *msg = gtk_message_dialog_new(GTK_WINDOW(d->win),
            GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
            GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
            "所选文件无法作为背景纹样使用：\n%s\n\n支持 SVG / PNG / JPG / JPEG / WebP。",
            chosen);
        gtk_window_set_title(GTK_WINDOW(msg), "背景纹样");
        gtk_dialog_run(GTK_DIALOG(msg));
        gtk_widget_destroy(msg);
    }
    g_free(chosen);
    sync_controls(d);
}

static void on_autostart_toggled(GtkWidget *w, gpointer data) {
    (void)w;
    SettingsDlg *d = data;
    if (!d || d->loading) return;
    widget_autostart_set_enabled(
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_autostart)));
    if (d->ck_autostart_main)
        gtk_widget_set_sensitive(d->ck_autostart_main,
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_autostart)));
}

static void on_autostart_main_toggled(GtkWidget *w, gpointer data) {
    (void)w;
    SettingsDlg *d = data;
    if (!d || d->loading) return;
    widget_autostart_set_show_main(
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_autostart_main)));
}

/* ---------- 控件同步 ---------- */

static void sync_controls(SettingsDlg *d) {
    if (!d || !d->mw) return;
    d->loading = TRUE;
    MainWinView v;
    mainwin_get_view(d->mw, &v);

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_lunar), v.show_lunar);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_tibetan), v.show_tibetan);
    if (d->week_start_combo) {
        int ws_idx = (v.week_start == 1) ? 1 : (v.week_start == 6 ? 2 : 0);
        gtk_combo_box_set_active(GTK_COMBO_BOX(d->week_start_combo), ws_idx);
    }
    gboolean auto_on = widget_autostart_enabled();
    if (d->ck_autostart) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_autostart), auto_on);
        if (d->ck_autostart_main) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_autostart_main),
                widget_autostart_show_main());
            gtk_widget_set_sensitive(d->ck_autostart_main, auto_on);
        }
    }
    MainViewMode m = mainwin_get_mode(d->mw);
    if (m >= 0 && m < 3)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->rb_mode[m]), TRUE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_detail),
        mainwin_get_detail_visible(d->mw));

    for (int i = 0; i < VIS_KIND_N; i++)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_kind[i]),
            feststyle_kind_visible(d->fest, g_vis_kinds[i]));

    const Theme *t = theme_by_id(v.theme);
    for (int row = 0; row < 3; row++) {
        const FestStyle *st = feststyle_rule(d->fest, g_cal_kinds[row]);
        gtk_entry_set_text(GTK_ENTRY(d->cal_font[row]), st->font[0] ? st->font : "");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->cal_size[row]), st->size);
        gboolean custom = st->color[0] ? TRUE : FALSE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->cal_color_ck[row]), custom);
        GdkRGBA rgba = {0.35, 0.30, 0.25, 1.0};
        if (custom) gdk_rgba_parse(&rgba, st->color);
        else {
            const char *inh = feststyle_kind_color(d->fest, g_cal_kinds[row], t);
            if (inh && inh[0]) gdk_rgba_parse(&rgba, inh);
        }
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(d->cal_color[row]), &rgba);
        gtk_widget_set_sensitive(d->cal_color[row], custom);
    }

    if (d->detail_font && d->detail_size) {
        const char *df = detailstyle_font(d->detail);
        gtk_entry_set_text(GTK_ENTRY(d->detail_font), df ? df : "");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->detail_size), detailstyle_size(d->detail));
    }

    for (int i = 0; i < 8 && d->rb_theme[i]; i++) {
        const char *id = (const char *)g_object_get_data(G_OBJECT(d->rb_theme[i]), "tid");
        if (id && strcmp(id, v.theme) == 0)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->rb_theme[i]), TRUE);
    }

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_bg), v.show_bg);
    int grp = v.bg_group < 0 ? 0 : (v.bg_group > BG_GROUP_COUNT ? 0 : v.bg_group);
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->bg_combo), grp);
    const char *cust = mainwin_bg_custom(d->mw);
    if (cust && cust[0]) {
        char *base = g_path_get_basename(cust);
        char *lb = g_strdup_printf("当前自定义：%s", base);
        gtk_label_set_text(GTK_LABEL(d->bg_current), lb);
        g_free(lb);
        g_free(base);
    } else if (v.bg_pick >= 0) {
        char lb[64];
        snprintf(lb, sizeof(lb), "%s · 第 %d 张", bg_group_label(grp ? grp : 1), v.bg_pick + 1);
        gtk_label_set_text(GTK_LABEL(d->bg_current), lb);
    } else {
        gtk_label_set_text(GTK_LABEL(d->bg_current), "按日期自动轮换");
    }
    d->loading = FALSE;
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e; (void)data;
    gtk_widget_hide(w);
    return TRUE;   /* 不销毁，供下次 present 复用 */
}

static GtkWidget *section(GtkWidget *parent, const char *title) {
    GtkWidget *l = gtk_label_new(title);
    gtk_widget_set_name(l, "qhead");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0);
    gtk_widget_set_margin_top(l, 10);
    gtk_widget_set_margin_bottom(l, 4);
    gtk_box_pack_start(GTK_BOX(parent), l, FALSE, FALSE, 0);
    return l;
}

SettingsDlg *settingsdlg_create(MainWin *mw, FestStyleModel *fest,
                                void (*changed_cb)(void *), void *cb_data) {
    SettingsDlg *d = g_new0(SettingsDlg, 1);
    d->mw = mw;
    d->fest = fest;
    d->detail = detailstyle_new(NULL);
    d->jieqi = jieqi_new(NULL);
    d->pv = panelview_new(NULL);
    d->changed_cb = changed_cb;
    d->cb_data = cb_data;

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    d->win = win;
    apply_css(d, NULL);
    gtk_window_set_title(GTK_WINDOW(win), "系统设置");
    gtk_window_set_default_size(GTK_WINDOW(win), 680, 560);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
    gtk_window_set_icon_name(GTK_WINDOW(win), "luntib");
    GtkWidget *parent = mainwin_widget(mw);
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(parent));
    g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), d);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "sdroot");
    gtk_container_add(GTK_CONTAINER(win), root);

    GtkWidget *nb = gtk_notebook_new();
    gtk_widget_set_name(nb, "settingsnb");
    gtk_box_pack_start(GTK_BOX(root), nb, TRUE, TRUE, 0);

    /* ===== 页1：显示与历法 ===== */
    GtkWidget *p1 = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p1),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *b1 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(b1), 16);
    gtk_container_add(GTK_CONTAINER(p1), b1);

    section(b1, "历法显示");
    GtkWidget *lrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
    d->ck_lunar = gtk_check_button_new_with_label("显示农历");
    d->ck_tibetan = gtk_check_button_new_with_label("显示藏历");
    g_signal_connect(d->ck_lunar, "toggled", G_CALLBACK(on_view_toggle), d);
    g_signal_connect(d->ck_tibetan, "toggled", G_CALLBACK(on_view_toggle), d);
    gtk_box_pack_start(GTK_BOX(lrow), d->ck_lunar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lrow), d->ck_tibetan, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b1), lrow, FALSE, FALSE, 0);

    GtkWidget *wsrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *wslab = gtk_label_new("每周第一天（月视图、周视图同步生效）");
    gtk_widget_set_name(wslab, "qlabel");
    gtk_box_pack_start(GTK_BOX(wsrow), wslab, FALSE, FALSE, 0);
    d->week_start_combo = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->week_start_combo), "周日");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->week_start_combo), "周一");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->week_start_combo), "周六");
    gtk_widget_set_name(d->week_start_combo, "weekstartcombo");
    g_signal_connect(d->week_start_combo, "changed", G_CALLBACK(on_view_toggle), d);
    gtk_box_pack_start(GTK_BOX(wsrow), d->week_start_combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b1), wsrow, FALSE, FALSE, 0);

    section(b1, "节日类别显示（月/周/日视图、当日详情与浮窗同步生效）");
    static const char *vkind_names[VIS_KIND_N] = {
        "农历传统节日", "藏历传统节日", "二十四节气",
        "汉传佛教节日", "汉传佛教每月斋日", "藏传佛教殊胜日",
        "公历节日与假期"
    };
    GtkWidget *kg = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(kg), 4);
    gtk_grid_set_column_spacing(GTK_GRID(kg), 18);
    for (int i = 0; i < VIS_KIND_N; i++) {
        d->ck_kind[i] = gtk_check_button_new_with_label(vkind_names[i]);
        char vn[40];
        snprintf(vn, sizeof(vn), "vis_%s", feststyle_kind_id(g_vis_kinds[i]));
        gtk_widget_set_name(d->ck_kind[i], vn);
        g_object_set_data(G_OBJECT(d->ck_kind[i]), "vkind", GINT_TO_POINTER(i));
        g_signal_connect(d->ck_kind[i], "toggled",
                         G_CALLBACK(on_kind_visible_toggled), d);
        gtk_grid_attach(GTK_GRID(kg), d->ck_kind[i], i % 3, i / 3, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(b1), kg, FALSE, FALSE, 0);
    GtkWidget *ktip = gtk_label_new(
        "各节日的字体、颜色、小图标、提醒与节日介绍请到「节日管理 → 类别管理」统一设置。");
    gtk_widget_set_name(ktip, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(ktip), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(ktip), TRUE);
    gtk_box_pack_start(GTK_BOX(b1), ktip, FALSE, FALSE, 0);

    section(b1, "视图与详情栏");
    GtkWidget *mrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    GSList *gmode = NULL;
    const char *modes[] = {"月视图", "周视图", "日视图"};
    for (int i = 0; i < 3; i++) {
        d->rb_mode[i] = gtk_radio_button_new_with_label(gmode, modes[i]);
        gmode = gtk_radio_button_get_group(GTK_RADIO_BUTTON(d->rb_mode[i]));
        g_signal_connect(d->rb_mode[i], "toggled", G_CALLBACK(on_view_toggle), d);
        gtk_box_pack_start(GTK_BOX(mrow), d->rb_mode[i], FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(b1), mrow, FALSE, FALSE, 0);
    d->ck_detail = gtk_check_button_new_with_label("月视图 / 周视图显示右侧详情栏（当日详情）");
    g_signal_connect(d->ck_detail, "toggled", G_CALLBACK(on_view_toggle), d);
    gtk_box_pack_start(GTK_BOX(b1), d->ck_detail, FALSE, FALSE, 0);

    section(b1, "当日详情字体与字号（仅右侧详情栏 / 日视图正文，独立于月视图）");
    GtkWidget *dg = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(dg), 6);
    gtk_grid_set_column_spacing(GTK_GRID(dg), 8);
    const char *dheads[] = {"字体", "基准字号(px)", "恢复"};
    for (int c = 0; c < 3; c++) {
        GtkWidget *l = gtk_label_new(dheads[c]);
        gtk_widget_set_name(l, "qlabel");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_grid_attach(GTK_GRID(dg), l, c, 0, 1, 1);
    }
    d->detail_font = gtk_entry_new();
    gtk_widget_set_name(d->detail_font, "detailfont");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->detail_font), "默认字体");
    gtk_entry_set_width_chars(GTK_ENTRY(d->detail_font), 20);
    gtk_widget_set_tooltip_text(d->detail_font,
        "仅影响当日详情正文；留空沿用主题默认字体。例：Noto Sans CJK SC");
    g_signal_connect(d->detail_font, "changed", G_CALLBACK(on_detail_changed), d);
    gtk_grid_attach(GTK_GRID(dg), d->detail_font, 0, 1, 1, 1);

    d->detail_size = gtk_spin_button_new_with_range(0, 48, 1);
    gtk_widget_set_name(d->detail_size, "detailsize");
    gtk_entry_set_width_chars(GTK_ENTRY(d->detail_size), 3);
    gtk_widget_set_tooltip_text(d->detail_size,
        "详情正文基准字号；0=默认14.5px，其余各级文字按比例缩放");
    g_signal_connect(d->detail_size, "value-changed", G_CALLBACK(on_detail_changed), d);
    gtk_grid_attach(GTK_GRID(dg), d->detail_size, 1, 1, 1, 1);

    GtkWidget *drst = gtk_button_new_with_label("恢复默认");
    gtk_widget_set_name(drst, "mini");
    g_signal_connect(drst, "clicked", G_CALLBACK(on_detail_reset), d);
    gtk_grid_attach(GTK_GRID(dg), drst, 2, 1, 1, 1);
    gtk_box_pack_start(GTK_BOX(b1), dg, FALSE, FALSE, 0);

    section(b1, "公历 / 农历 / 藏历 字体与颜色");
    GtkWidget *cg = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(cg), 6);
    gtk_grid_set_column_spacing(GTK_GRID(cg), 8);
    const char *cheads[] = {"类别", "字体", "字号", "自定义颜色", "颜色", "恢复"};
    for (int c = 0; c < 6; c++) {
        GtkWidget *l = gtk_label_new(cheads[c]);
        gtk_widget_set_name(l, "qlabel");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_grid_attach(GTK_GRID(cg), l, c, 0, 1, 1);
    }
    GdkRGBA def = {0.35, 0.30, 0.25, 1.0};
    for (int row = 0; row < 3; row++) {
        GtkWidget *l = gtk_label_new(feststyle_kind_name(g_cal_kinds[row]));
        gtk_widget_set_name(l, "qlabel");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_grid_attach(GTK_GRID(cg), l, 0, row + 1, 1, 1);

        d->cal_font[row] = gtk_entry_new();
        gtk_widget_set_name(d->cal_font[row], "calfont");
        gtk_entry_set_placeholder_text(GTK_ENTRY(d->cal_font[row]), "默认字体");
        gtk_entry_set_width_chars(GTK_ENTRY(d->cal_font[row]), 14);
        g_object_set_data(G_OBJECT(d->cal_font[row]), "calrow", GINT_TO_POINTER(row));
        g_signal_connect(d->cal_font[row], "changed", G_CALLBACK(on_cal_changed), d);
        gtk_grid_attach(GTK_GRID(cg), d->cal_font[row], 1, row + 1, 1, 1);

        d->cal_size[row] = gtk_spin_button_new_with_range(0, 48, 1);
        gtk_widget_set_name(d->cal_size[row], "calsize");
        gtk_entry_set_width_chars(GTK_ENTRY(d->cal_size[row]), 3);
        g_object_set_data(G_OBJECT(d->cal_size[row]), "calrow", GINT_TO_POINTER(row));
        g_signal_connect(d->cal_size[row], "value-changed", G_CALLBACK(on_cal_changed), d);
        gtk_grid_attach(GTK_GRID(cg), d->cal_size[row], 2, row + 1, 1, 1);

        d->cal_color_ck[row] = gtk_check_button_new();
        g_object_set_data(G_OBJECT(d->cal_color_ck[row]), "calrow", GINT_TO_POINTER(row));
        g_signal_connect(d->cal_color_ck[row], "toggled",
                         G_CALLBACK(on_cal_color_ck), d);
        gtk_grid_attach(GTK_GRID(cg), d->cal_color_ck[row], 3, row + 1, 1, 1);

        d->cal_color[row] = gtk_color_button_new_with_rgba(&def);
        g_object_set_data(G_OBJECT(d->cal_color[row]), "calrow", GINT_TO_POINTER(row));
        g_signal_connect(d->cal_color[row], "color-set", G_CALLBACK(on_cal_changed), d);
        gtk_grid_attach(GTK_GRID(cg), d->cal_color[row], 4, row + 1, 1, 1);

        GtkWidget *rst = gtk_button_new_with_label("恢复");
        gtk_widget_set_name(rst, "mini");
        g_object_set_data(G_OBJECT(rst), "calrow", GINT_TO_POINTER(row));
        g_signal_connect(rst, "clicked", G_CALLBACK(on_cal_reset), d);
        gtk_grid_attach(GTK_GRID(cg), rst, 5, row + 1, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(b1), cg, FALSE, FALSE, 0);

    section(b1, "开机启动");
    d->ck_autostart = gtk_check_button_new_with_label("开机自动启动藏汉双历");
    g_signal_connect(d->ck_autostart, "toggled", G_CALLBACK(on_autostart_toggled), d);
    gtk_box_pack_start(GTK_BOX(b1), d->ck_autostart, FALSE, FALSE, 0);
    d->ck_autostart_main = gtk_check_button_new_with_label("开机启动时同时显示主界面（不勾选则仅驻留托盘 / 桌面浮窗）");
    g_signal_connect(d->ck_autostart_main, "toggled",
                     G_CALLBACK(on_autostart_main_toggled), d);
    gtk_box_pack_start(GTK_BOX(b1), d->ck_autostart_main, FALSE, FALSE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p1, gtk_label_new("显示与历法"));

    /* ===== 页2：主题与背景 ===== */
    GtkWidget *p2 = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p2),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *b2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(b2), 16);
    gtk_container_add(GTK_CONTAINER(p2), b2);

    section(b2, "配色主题");
    GtkWidget *trow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GSList *gtheme = NULL;
    const Theme *all = theme_all();
    for (int i = 0; i < theme_count() && i < 8; i++) {
        d->rb_theme[i] = gtk_radio_button_new_with_label(gtheme, all[i].name);
        gtheme = gtk_radio_button_get_group(GTK_RADIO_BUTTON(d->rb_theme[i]));
        g_object_set_data_full(G_OBJECT(d->rb_theme[i]), "tid", g_strdup(all[i].id), g_free);
        g_signal_connect(d->rb_theme[i], "toggled", G_CALLBACK(on_theme_toggled), d);
        gtk_box_pack_start(GTK_BOX(trow), d->rb_theme[i], FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(b2), trow, FALSE, FALSE, 0);

    section(b2, "背景纹样");
    d->ck_bg = gtk_check_button_new_with_label("显示背景纹样");
    g_signal_connect(d->ck_bg, "toggled", G_CALLBACK(on_bg_toggle), d);
    gtk_box_pack_start(GTK_BOX(b2), d->ck_bg, FALSE, FALSE, 0);

    GtkWidget *grow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *gl = gtk_label_new("图形组");
    gtk_widget_set_name(gl, "qlabel");
    gtk_box_pack_start(GTK_BOX(grow), gl, FALSE, FALSE, 0);
    d->bg_combo = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->bg_combo), bg_group_label(0));
    for (int g = 1; g <= BG_GROUP_COUNT; g++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->bg_combo), bg_group_label(g));
    g_signal_connect(d->bg_combo, "changed", G_CALLBACK(on_bg_combo), d);
    gtk_box_pack_start(GTK_BOX(grow), d->bg_combo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b2), grow, FALSE, FALSE, 0);

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *prev = gtk_button_new_with_label("上一张");
    gtk_widget_set_name(prev, "mini");
    g_object_set_data(G_OBJECT(prev), "step", GINT_TO_POINTER(-1));
    g_signal_connect(prev, "clicked", G_CALLBACK(on_bg_step_btn), d);
    GtkWidget *next = gtk_button_new_with_label("下一张");
    gtk_widget_set_name(next, "mini");
    g_object_set_data(G_OBJECT(next), "step", GINT_TO_POINTER(1));
    g_signal_connect(next, "clicked", G_CALLBACK(on_bg_step_btn), d);
    GtkWidget *customb = gtk_button_new_with_label("自定义纹样…");
    gtk_widget_set_name(customb, "mini");
    g_signal_connect(customb, "clicked", G_CALLBACK(on_bg_custom), d);
    GtkWidget *resetb = gtk_button_new_with_label("恢复自动轮换");
    gtk_widget_set_name(resetb, "mini");
    g_signal_connect(resetb, "clicked", G_CALLBACK(on_bg_reset), d);
    gtk_box_pack_start(GTK_BOX(brow), prev, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(brow), next, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(brow), customb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(brow), resetb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b2), brow, FALSE, FALSE, 0);

    d->bg_current = gtk_label_new("按日期自动轮换");
    gtk_widget_set_name(d->bg_current, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(d->bg_current), 0.0);
    gtk_box_pack_start(GTK_BOX(b2), d->bg_current, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p2, gtk_label_new("主题与背景"));

    /* ===== 页3：XFCE Panel 插件（与插件右键属性共用同一套控件） ===== */
    GtkWidget *p3 = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p3),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *b3 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(b3), 10);
    gtk_container_add(GTK_CONTAINER(p3), b3);
    GtkWidget *pv_ui = panelviewdlg_build(d->pv, NULL, NULL);
    gtk_box_pack_start(GTK_BOX(b3), pv_ui, TRUE, TRUE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p3, gtk_label_new("Panel 插件"));

    /* 底部：独立浮窗配置入口 + 关闭 */
    GtkWidget *cb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(cb, 8);
    gtk_widget_set_margin_bottom(cb, 10);
    gtk_widget_set_margin_end(cb, 14);
    GtkWidget *wcfg = gtk_button_new_with_label("桌面浮窗配置…");
    gtk_widget_set_name(wcfg, "mini");
    g_signal_connect_swapped(wcfg, "clicked",
                             G_CALLBACK(mainwin_open_widget_cfg), mw);
    gtk_box_pack_start(GTK_BOX(cb), wcfg, FALSE, FALSE, 0);
    GtkWidget *closeb = gtk_button_new_with_label("关闭");
    gtk_widget_set_name(closeb, "mini");
    g_signal_connect_swapped(closeb, "clicked", G_CALLBACK(gtk_widget_hide), win);
    gtk_box_pack_end(GTK_BOX(cb), closeb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), cb, FALSE, FALSE, 0);

    sync_controls(d);
    return d;
}

void settingsdlg_present(SettingsDlg *d) {
    if (!d) return;
    sync_controls(d);
    gtk_widget_show_all(d->win);
    gtk_window_present(GTK_WINDOW(d->win));
}

GtkWidget *settingsdlg_window(SettingsDlg *d) {
    return d ? d->win : NULL;
}

void settingsdlg_destroy(SettingsDlg *d) {
    if (!d) return;
    if (d->css) {
        GdkScreen *scr = d->win ? gtk_widget_get_screen(d->win) : gdk_screen_get_default();
        if (scr) gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(d->css));
        g_object_unref(d->css);
    }
    if (d->win) gtk_widget_destroy(d->win);
    if (d->jieqi) { jieqi_free(d->jieqi); d->jieqi = NULL; }
    if (d->pv) { panelview_free(d->pv); d->pv = NULL; }
    if (d->detail) { detailstyle_free(d->detail); d->detail = NULL; }
    g_free(d);
}
