/* settingsdlg.c —— 统一「系统设置」对话框（多 TAB）
 *
 * 把原先分散在系统配置菜单里的显示/历法/主题/背景设置，加上新增的节日
 * 字体与颜色，收拢到一个 GtkNotebook 的三个分页里。显示类设置通过 mainwin
 * 的公开接口写回 view.json；节日样式写回 feststyle.json。
 */
#include "settingsdlg.h"
#include "theme.h"
#include "feststyle.h"
#include "iconstyle.h"
#include "bg.h"
#include "todoview.h"
#include "jieqi.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct SettingsDlg {
    MainWin *mw;
    FestStyleModel *fest;
    void (*changed_cb)(void *);
    void *cb_data;
    GtkWidget *win;
    GtkCssProvider *css;         /* 对话框整体主题（可换肤） */
    gboolean loading;            /* 同步控件时抑制回调 */

    /* 页1：显示与历法 */
    GtkWidget *ck_lunar, *ck_tibetan, *ck_fest;
    GtkWidget *rb_mode[3];
    GtkWidget *ck_detail;
    /* 页1：24 节气独立配置 */
    JieqiModel *jieqi;
    GtkWidget *ck_jieqi_show, *ck_jieqi_remind;
    GtkWidget *jieqi_time;
    GtkWidget *ck_jieqi_color;
    GtkWidget *jieqi_color;

    /* 页2：主题与背景 */
    GtkWidget *rb_theme[8];
    GtkWidget *ck_bg;
    GtkWidget *bg_combo;
    GtkWidget *bg_current;

    /* 页3：类别字体与颜色 */
    GtkWidget *fest_kind;        /* 类别下拉（0 = 全部类别旧版兼容） */
    GtkWidget *fest_font;
    GtkWidget *fest_size;
    GtkWidget *fest_color_check;
    GtkWidget *fest_color;
    GtkWidget *fest_preview;
    GtkCssProvider *preview_css;

    /* 页4：待办事项显示 */
    TodoViewModel *tv;
    GtkWidget *ck_color[3];      /* 三类任务是否自定义颜色 */
    GtkWidget *color_btn[3];
    GtkWidget *cb_mode;          /* 倒计时 / 终止日期 */
    GtkWidget *cb_precision;     /* 天 / 天+小时 */
    GtkWidget *ck_show[TODOVIEW_SHOW_COUNT];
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
    GError *err = NULL;
    gtk_css_provider_load_from_data(p, text, -1, &err);
    if (err) { g_warning("设置对话框样式表解析失败: %s", err->message); g_clear_error(&err); }
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    d->css = p;
    g_free(text);
}

void settingsdlg_refresh_theme(SettingsDlg *d, const char *id) {
    if (d) apply_css(d, id);
}

/* ---------- 节日样式预览 ---------- */

static void rgba_hex(const GdkRGBA *c, char *out, size_t n) {
    snprintf(out, n, "#%02x%02x%02x",
             (int)(c->red * 255.0 + 0.5),
             (int)(c->green * 255.0 + 0.5),
             (int)(c->blue * 255.0 + 0.5));
}

/* 把当前控件里的字体/字号/颜色生成一份只作用于预览标签的 CSS。 */
static void refresh_fest_preview(SettingsDlg *d) {
    if (!d || !d->fest_preview) return;

    char fam[96] = "";
    const char *raw = gtk_entry_get_text(GTK_ENTRY(d->fest_font));
    feststyle_sanitize_font(raw, fam, sizeof(fam));

    int size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->fest_size));
    gboolean custom = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->fest_color_check));
    GdkRGBA rgba;
    gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(d->fest_color), &rgba);
    char hex[16];
    rgba_hex(&rgba, hex, sizeof(hex));

    GString *css = g_string_new(NULL);
    g_string_append_printf(css, "#sfpreview { font-family: '%s','Noto Serif CJK SC',serif; ",
                           fam[0] ? fam : "Noto Serif CJK SC");
    g_string_append_printf(css, "font-size: %dpx; ", size > 0 ? size : 13);
    int ki = d->fest_kind ? gtk_combo_box_get_active(GTK_COMBO_BOX(d->fest_kind)) : 0;
    const char *defcol = (ki >= 1 && ki <= FESTK_COUNT)
        ? feststyle_kind_color(d->fest, (FestKind)(ki - 1), theme_by_id(theme_saved_id()))
        : "#9a6b12";
    g_string_append_printf(css, "color: %s; font-weight: bold; }\n", custom ? hex : defcol);

    GtkStyleContext *sc = gtk_widget_get_style_context(d->fest_preview);
    if (d->preview_css) gtk_style_context_remove_provider(sc, GTK_STYLE_PROVIDER(d->preview_css));
    if (d->preview_css) g_object_unref(d->preview_css);
    d->preview_css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(d->preview_css, css->str, -1, NULL);
    gtk_style_context_add_provider(sc, GTK_STYLE_PROVIDER(d->preview_css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 4);
    g_string_free(css, TRUE);

    const char *sample = (ki >= 1 && ki <= FESTK_COUNT)
        ? feststyle_kind_name((FestKind)(ki - 1)) : "春节";
    gchar *pm = g_markup_printf_escaped(
        "<span size='large'>● %s</span>　<span size='small'>(%s)</span>",
        sample, ki > 0 ? "该类别文字预览" : "全部节日统一预览");
    gtk_label_set_markup(GTK_LABEL(d->fest_preview), pm);
    g_free(pm);
}

/* 从控件读回节日样式并落盘，然后通知外部刷新。 */
static void fest_commit(SettingsDlg *d) {
    if (!d || d->loading) return;
    FestStyle st;
    memset(&st, 0, sizeof(st));
    snprintf(st.font, sizeof(st.font), "%s",
             gtk_entry_get_text(GTK_ENTRY(d->fest_font)));
    st.size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->fest_size));
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->fest_color_check))) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(d->fest_color), &rgba);
        rgba_hex(&rgba, st.color, sizeof(st.color));
    }
    int ki = d->fest_kind ? gtk_combo_box_get_active(GTK_COMBO_BOX(d->fest_kind)) : 0;
    if (ki >= 1 && ki <= FESTK_COUNT)
        feststyle_set_rule(d->fest, (FestKind)(ki - 1), &st);
    else
        feststyle_set(d->fest, &st);
    refresh_fest_preview(d);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

static void on_fest_changed(GtkWidget *w, gpointer data) {
    (void)w;
    fest_commit((SettingsDlg *)data);
}

/* 切换类别：把该类已有的字体/字号/颜色填回控件，不写盘 */
static void on_fest_kind_changed(GtkComboBox *c, gpointer data) {
    (void)c;
    SettingsDlg *d = (SettingsDlg *)data;
    if (!d || d->loading) return;
    int ki = gtk_combo_box_get_active(GTK_COMBO_BOX(d->fest_kind));
    const FestStyle *st = (ki >= 1 && ki <= FESTK_COUNT)
        ? feststyle_rule(d->fest, (FestKind)(ki - 1)) : feststyle_get(d->fest);
    d->loading = TRUE;
    gtk_entry_set_text(GTK_ENTRY(d->fest_font), st && st->font[0] ? st->font : "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->fest_size), st ? st->size : 0);
    gboolean custom = st && st->color[0];
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->fest_color_check), custom);
    if (custom) {
        GdkRGBA rgba;
        if (gdk_rgba_parse(&rgba, st->color))
            gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(d->fest_color), &rgba);
    }
    gtk_widget_set_sensitive(d->fest_color, custom);
    d->loading = FALSE;
    refresh_fest_preview(d);
}

static void on_fest_reset(GtkButton *b, gpointer data) {
    (void)b;
    SettingsDlg *d = (SettingsDlg *)data;
    d->loading = TRUE;
    gtk_entry_set_text(GTK_ENTRY(d->fest_font), "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->fest_size), 0);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->fest_color_check), FALSE);
    d->loading = FALSE;
    int ki = d->fest_kind ? gtk_combo_box_get_active(GTK_COMBO_BOX(d->fest_kind)) : 0;
    if (ki >= 1 && ki <= FESTK_COUNT)
        feststyle_reset_rule(d->fest, (FestKind)(ki - 1));
    else
        feststyle_reset(d->fest);
    refresh_fest_preview(d);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

static void on_fest_reset_all(GtkButton *b, gpointer data) {
    (void)b;
    SettingsDlg *d = (SettingsDlg *)data;
    d->loading = TRUE;
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->fest_kind), 0);
    gtk_entry_set_text(GTK_ENTRY(d->fest_font), "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->fest_size), 0);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->fest_color_check), FALSE);
    d->loading = FALSE;
    feststyle_reset_all(d->fest);
    refresh_fest_preview(d);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

/* ---------- 待办显示（页4） ---------- */

/* 把页4控件状态写回 todoview.json */
static void todo_commit(SettingsDlg *d) {
    if (!d || d->loading || !d->tv) return;
    TodoViewCfg cfg = *todoview_get(d->tv);
    GdkRGBA rgba;
    for (int i = 0; i < 3; i++) {
        char *field = i == 0 ? cfg.color_daily :
                      i == 1 ? cfg.color_longterm : cfg.color_recurring;
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_color[i])) &&
            d->color_btn[i]) {
            gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(d->color_btn[i]), &rgba);
            /* #RRGGBB from GdkRGBA */
            snprintf(field, 32, "#%02X%02X%02X",
                     (int)(rgba.red * 255 + 0.5),
                     (int)(rgba.green * 255 + 0.5),
                     (int)(rgba.blue * 255 + 0.5));
        } else {
            field[0] = 0;
        }
    }
    cfg.deadline_mode = gtk_combo_box_get_active(GTK_COMBO_BOX(d->cb_mode)) == 1 ? 1 : 0;
    cfg.precision = gtk_combo_box_get_active(GTK_COMBO_BOX(d->cb_precision)) == 1 ? 1 : 0;
    for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++)
        cfg.show[i] = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_show[i])) ? 1 : 0;
    todoview_set(d->tv, &cfg);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

static void on_todo_changed(GtkWidget *w, gpointer data) {
    (void)w;
    todo_commit((SettingsDlg *)data);
}

static void on_todo_reset(GtkButton *b, gpointer data) {
    (void)b;
    SettingsDlg *d = (SettingsDlg *)data;
    todoview_reset(d->tv);
    sync_controls(d);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

/* ---------- 显示与历法（页1） ---------- */

static void view_changed(SettingsDlg *d) {
    if (!d || d->loading || !d->mw) return;
    MainWinView v;
    mainwin_get_view(d->mw, &v);
    v.show_lunar = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_lunar)) ? 1 : 0;
    v.show_tibetan = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_tibetan)) ? 1 : 0;
    v.show_fest = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_fest)) ? 1 : 0;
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

/* ---------- 24 节气（显示 / 提醒 / 颜色，见 jieqi.json） ---------- */

static void on_jieqi_changed(GtkWidget *w, gpointer data) {
    (void)w;
    SettingsDlg *d = (SettingsDlg *)data;
    if (!d || d->loading || !d->jieqi) return;

    JieqiCfg cfg = *jieqi_get(d->jieqi);
    cfg.show = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_jieqi_show));
    cfg.remind = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_jieqi_remind));
    const char *tm = gtk_entry_get_text(GTK_ENTRY(d->jieqi_time));
    if (jieqi_valid_time(tm))
        snprintf(cfg.remind_time, sizeof(cfg.remind_time), "%s", tm);
    gboolean custom = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_jieqi_color));
    if (custom) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(d->jieqi_color), &rgba);
        char hex[16];
        rgba_hex(&rgba, hex, sizeof(hex));
        snprintf(cfg.color, sizeof(cfg.color), "%s", hex);
    } else {
        cfg.color[0] = 0;
    }
    jieqi_set(d->jieqi, &cfg);
    gtk_widget_set_sensitive(d->jieqi_color, custom);
    gtk_widget_set_sensitive(d->jieqi_time, cfg.remind);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

static void on_jieqi_reset(GtkButton *b, gpointer data) {
    (void)b;
    SettingsDlg *d = (SettingsDlg *)data;
    if (!d || !d->jieqi) return;
    jieqi_reset(d->jieqi);
    sync_controls(d);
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

/* ---------- 控件同步 ---------- */

static void sync_controls(SettingsDlg *d) {
    if (!d || !d->mw) return;
    d->loading = TRUE;
    MainWinView v;
    mainwin_get_view(d->mw, &v);

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_lunar), v.show_lunar);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_tibetan), v.show_tibetan);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_fest), v.show_fest);
    MainViewMode m = mainwin_get_mode(d->mw);
    if (m >= 0 && m < 3)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->rb_mode[m]), TRUE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_detail),
        mainwin_get_detail_visible(d->mw));

    const JieqiCfg *jc = d->jieqi ? jieqi_get(d->jieqi) : NULL;
    if (jc) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_jieqi_show), jc->show);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_jieqi_remind), jc->remind);
        gtk_entry_set_text(GTK_ENTRY(d->jieqi_time), jc->remind_time);
        gtk_widget_set_sensitive(d->jieqi_time, jc->remind);
        gboolean custom = jc->color[0] ? TRUE : FALSE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_jieqi_color), custom);
        GdkRGBA jrgba;
        gdk_rgba_parse(&jrgba, custom ? jc->color : JIEQI_DEFAULT_COLOR);
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(d->jieqi_color), &jrgba);
        gtk_widget_set_sensitive(d->jieqi_color, custom);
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

    int ki = d->fest_kind ? gtk_combo_box_get_active(GTK_COMBO_BOX(d->fest_kind)) : 0;
    const FestStyle *st = (ki >= 1 && ki <= FESTK_COUNT)
        ? feststyle_rule(d->fest, (FestKind)(ki - 1)) : feststyle_get(d->fest);
    gtk_entry_set_text(GTK_ENTRY(d->fest_font), st->font[0] ? st->font : "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->fest_size), st->size);
    gboolean custom_color = st->color[0] ? TRUE : FALSE;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->fest_color_check), custom_color);
    GdkRGBA rgba = {0.60, 0.42, 0.07, 1.0};  /* 默认金 #9a6b12 */
    if (custom_color) gdk_rgba_parse(&rgba, st->color);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(d->fest_color), &rgba);
    gtk_widget_set_sensitive(d->fest_color, custom_color);

    /* 页4：待办显示配置 */
    if (d->tv) {
        const TodoViewCfg *tc = todoview_get(d->tv);
        const char *cols[3] = { tc->color_daily, tc->color_longterm, tc->color_recurring };
        const char *defs[3] = { "#37312a", "#2f5d84", "#7a4a86" };
        GdkRGBA rgba;
        gboolean custom;
        for (int i = 0; i < 3; i++) {
            custom = cols[i][0] ? TRUE : FALSE;
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_color[i]), custom);
            gdk_rgba_parse(&rgba, custom ? cols[i] : defs[i]);
            gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(d->color_btn[i]), &rgba);
            gtk_widget_set_sensitive(d->color_btn[i], custom);
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_mode), tc->deadline_mode);
        gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_precision), tc->precision);
        for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_show[i]),
                                         tc->show[i] ? TRUE : FALSE);
    }
    d->loading = FALSE;
    refresh_fest_preview(d);
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e; (void)data;
    gtk_widget_hide(w);
    return TRUE;   /* 不销毁，供下次 present 复用 */
}

/* ---------- 创建 ---------- */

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
    d->jieqi = jieqi_new(NULL);
    d->tv = todoview_new(NULL);
    d->changed_cb = changed_cb;
    d->cb_data = cb_data;

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    d->win = win;
    apply_css(d, NULL);
    gtk_window_set_title(GTK_WINDOW(win), "系统设置");
    gtk_window_set_default_size(GTK_WINDOW(win), 640, 480);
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
    d->ck_lunar = gtk_check_button_new_with_label("显示农历");
    d->ck_tibetan = gtk_check_button_new_with_label("显示藏历");
    d->ck_fest = gtk_check_button_new_with_label("显示节日");
    g_signal_connect(d->ck_lunar, "toggled", G_CALLBACK(on_view_toggle), d);
    g_signal_connect(d->ck_tibetan, "toggled", G_CALLBACK(on_view_toggle), d);
    g_signal_connect(d->ck_fest, "toggled", G_CALLBACK(on_view_toggle), d);
    gtk_box_pack_start(GTK_BOX(b1), d->ck_lunar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b1), d->ck_tibetan, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b1), d->ck_fest, FALSE, FALSE, 0);

    section(b1, "视图");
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
    d->ck_detail = gtk_check_button_new_with_label("显示右侧详情栏");
    g_signal_connect(d->ck_detail, "toggled", G_CALLBACK(on_view_toggle), d);
    gtk_box_pack_start(GTK_BOX(b1), d->ck_detail, FALSE, FALSE, 0);

    section(b1, "24 节气（已并入节日管理）");
    GtkWidget *jtip = gtk_label_new(
        "节气与农历节日、藏历节日并列，可在「节日管理 → 内置节日 → 二十四节气」"
        "里逐项停用或单独配置提醒（提前天数 / 时刻 / 语句 / 重复）。"
        "这里的总开关与旧版兼容。");
    gtk_label_set_xalign(GTK_LABEL(jtip), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(jtip), TRUE);
    gtk_widget_set_name(jtip, "qlabel");
    gtk_box_pack_start(GTK_BOX(b1), jtip, FALSE, FALSE, 0);
    GtkWidget *jrow1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    d->ck_jieqi_show = gtk_check_button_new_with_label("显示节气（专属小图标）");
    gtk_widget_set_name(d->ck_jieqi_show, "jieqishow");
    d->ck_jieqi_remind = gtk_check_button_new_with_label("旧版节气总提醒（兼容）");
    gtk_widget_set_tooltip_text(d->ck_jieqi_remind,
        "旧版统一开关：开启后当天节气仍会按下方时刻提醒一次；"
        "新配置建议到「节日管理 → 内置节日」逐项设置");
    g_signal_connect(d->ck_jieqi_show, "toggled", G_CALLBACK(on_jieqi_changed), d);
    g_signal_connect(d->ck_jieqi_remind, "toggled", G_CALLBACK(on_jieqi_changed), d);
    gtk_box_pack_start(GTK_BOX(jrow1), d->ck_jieqi_show, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(jrow1), d->ck_jieqi_remind, FALSE, FALSE, 0);

    GtkWidget *tlabel = gtk_label_new("提醒时刻");
    gtk_widget_set_name(tlabel, "qlabel");
    gtk_box_pack_start(GTK_BOX(jrow1), tlabel, FALSE, FALSE, 0);
    d->jieqi_time = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(d->jieqi_time), 5);
    gtk_widget_set_tooltip_text(d->jieqi_time, "格式 HH:MM，默认 08:00");
    g_signal_connect(d->jieqi_time, "changed", G_CALLBACK(on_jieqi_changed), d);
    gtk_box_pack_start(GTK_BOX(jrow1), d->jieqi_time, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b1), jrow1, FALSE, FALSE, 0);

    GtkWidget *jrow2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    d->ck_jieqi_color = gtk_check_button_new_with_label("自定义节气字体颜色");
    g_signal_connect(d->ck_jieqi_color, "toggled", G_CALLBACK(on_jieqi_changed), d);
    gtk_box_pack_start(GTK_BOX(jrow2), d->ck_jieqi_color, FALSE, FALSE, 0);
    d->jieqi_color = gtk_color_button_new();
    gtk_color_button_set_title(GTK_COLOR_BUTTON(d->jieqi_color), "选择节气文字颜色");
    g_signal_connect(d->jieqi_color, "color-set", G_CALLBACK(on_jieqi_changed), d);
    gtk_box_pack_start(GTK_BOX(jrow2), d->jieqi_color, FALSE, FALSE, 0);

    GtkWidget *jrst = gtk_button_new_with_label("恢复节气默认");
    gtk_widget_set_name(jrst, "mini");
    g_signal_connect(jrst, "clicked", G_CALLBACK(on_jieqi_reset), d);
    gtk_box_pack_start(GTK_BOX(jrow2), jrst, FALSE, FALSE, 6);
    gtk_box_pack_start(GTK_BOX(b1), jrow2, FALSE, FALSE, 0);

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

    /* ===== 页3：节日字体与颜色 ===== */
    GtkWidget *p3 = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p3),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *b3 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(b3), 16);
    gtk_container_add(GTK_CONTAINER(p3), b3);

    GtkWidget *hint = gtk_label_new(
        "按类别分别设置字体、字号与颜色，作用于月历/周历/日视图、右侧详情栏与桌面浮窗；\n"
        "小图标与对应文字用同一颜色，颜色留空 = 该类别默认语义色（随主题变化）。\n"
        "「全部类别」是旧版统一设置，作为未单独配置类别的兜底。");
    gtk_widget_set_name(hint, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_box_pack_start(GTK_BOX(b3), hint, FALSE, FALSE, 0);

    section(b3, "类别");
    GtkWidget *krow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    d->fest_kind = gtk_combo_box_text_new();
    gtk_widget_set_name(d->fest_kind, "festkindcombo");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->fest_kind), "全部类别（统一设置）");
    for (int i = 0; i < FESTK_COUNT; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->fest_kind),
                                      feststyle_kind_name((FestKind)i));
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->fest_kind), 0);
    gtk_widget_set_tooltip_text(d->fest_kind,
        "选择要单独设置字体/颜色的类别；不选「全部类别」时只影响所选类别");
    g_signal_connect(d->fest_kind, "changed", G_CALLBACK(on_fest_kind_changed), d);
    gtk_box_pack_start(GTK_BOX(krow), d->fest_kind, FALSE, FALSE, 0);
    GtkWidget *allreset = gtk_button_new_with_label("全部类别恢复默认");
    gtk_widget_set_name(allreset, "mini");
    g_signal_connect(allreset, "clicked", G_CALLBACK(on_fest_reset_all), d);
    gtk_box_pack_start(GTK_BOX(krow), allreset, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b3), krow, FALSE, FALSE, 0);

    section(b3, "字体与字号");
    GtkWidget *frow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *fl = gtk_label_new("字体");
    gtk_widget_set_name(fl, "qlabel");
    gtk_box_pack_start(GTK_BOX(frow), fl, FALSE, FALSE, 0);
    d->fest_font = gtk_entry_new();
    gtk_widget_set_name(d->fest_font, "festfont");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->fest_font), "留空 = 默认字体");
    gtk_entry_set_width_chars(GTK_ENTRY(d->fest_font), 22);
    gtk_widget_set_tooltip_text(d->fest_font,
        "字体族名称，例如 Noto Serif CJK SC、KaiTi；留空用默认");
    g_signal_connect(d->fest_font, "changed", G_CALLBACK(on_fest_changed), d);
    gtk_box_pack_start(GTK_BOX(frow), d->fest_font, FALSE, FALSE, 0);
    GtkWidget *sl = gtk_label_new("字号");
    gtk_widget_set_name(sl, "qlabel");
    gtk_box_pack_start(GTK_BOX(frow), sl, FALSE, FALSE, 4);
    d->fest_size = gtk_spin_button_new_with_range(0, 48, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(d->fest_size), 3);
    gtk_widget_set_tooltip_text(d->fest_size, "字号（像素）；0 = 默认");
    g_signal_connect(d->fest_size, "value-changed", G_CALLBACK(on_fest_changed), d);
    gtk_box_pack_start(GTK_BOX(frow), d->fest_size, FALSE, FALSE, 0);
    GtkWidget *px = gtk_label_new("px（0 = 默认）");
    gtk_widget_set_name(px, "qlabel");
    gtk_box_pack_start(GTK_BOX(frow), px, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b3), frow, FALSE, FALSE, 0);

    section(b3, "颜色");
    GtkWidget *crow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    d->fest_color_check = gtk_check_button_new_with_label("自定义颜色");
    g_signal_connect(d->fest_color_check, "toggled", G_CALLBACK(on_fest_changed), d);
    gtk_box_pack_start(GTK_BOX(crow), d->fest_color_check, FALSE, FALSE, 0);
    GdkRGBA def = {0.60, 0.42, 0.07, 1.0};
    d->fest_color = gtk_color_button_new_with_rgba(&def);
    g_signal_connect(d->fest_color, "color-set", G_CALLBACK(on_fest_changed), d);
    gtk_box_pack_start(GTK_BOX(crow), d->fest_color, FALSE, FALSE, 0);
    GtkWidget *resetf = gtk_button_new_with_label("恢复默认");
    gtk_widget_set_name(resetf, "mini");
    g_signal_connect(resetf, "clicked", G_CALLBACK(on_fest_reset), d);
    gtk_box_pack_start(GTK_BOX(crow), resetf, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b3), crow, FALSE, FALSE, 0);

    section(b3, "预览");
    d->fest_preview = gtk_label_new("");
    gtk_widget_set_name(d->fest_preview, "sfpreview");
    gtk_label_set_xalign(GTK_LABEL(d->fest_preview), 0.0);
    gtk_box_pack_start(GTK_BOX(b3), d->fest_preview, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p3, gtk_label_new("节日字体与颜色"));

    /* ===== 页4：待办事项显示 ===== */
    GtkWidget *p4 = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p4),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *b4 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(b4), 16);
    gtk_container_add(GTK_CONTAINER(p4), b4);

    GtkWidget *h4 = gtk_label_new(
        "设置浮窗里待办的类型颜色、期限样式，以及各信息块的显示/隐藏。\n"
        "三类任务：当日（当天截止）、长期（起止日期）、循环（每年重复）。");
    gtk_widget_set_name(h4, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(h4), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(h4), TRUE);
    gtk_box_pack_start(GTK_BOX(b4), h4, FALSE, FALSE, 0);

    section(b4, "任务类型颜色");
    const char *tnames[3] = { "当日任务", "长期任务", "循环任务" };
    GdkRGBA defc[3] = { {0.215,0.192,0.165,1}, {0.184,0.364,0.518,1}, {0.478,0.290,0.525,1} };
    for (int i = 0; i < 3; i++) {
        GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        d->ck_color[i] = gtk_check_button_new_with_label(tnames[i]);
        g_signal_connect(d->ck_color[i], "toggled", G_CALLBACK(on_todo_changed), d);
        gtk_box_pack_start(GTK_BOX(r), d->ck_color[i], FALSE, FALSE, 0);
        d->color_btn[i] = gtk_color_button_new_with_rgba(&defc[i]);
        g_signal_connect(d->color_btn[i], "color-set", G_CALLBACK(on_todo_changed), d);
        gtk_box_pack_start(GTK_BOX(r), d->color_btn[i], FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(b4), r, FALSE, FALSE, 0);
    }

    section(b4, "期限显示");
    GtkWidget *mr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *ml = gtk_label_new("显示方式");
    gtk_widget_set_name(ml, "qlabel");
    gtk_box_pack_start(GTK_BOX(mr), ml, FALSE, FALSE, 0);
    d->cb_mode = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_mode), "0", "倒计时（剩余/逾期）");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_mode), "1", "终止日期");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_mode), 0);
    g_signal_connect(d->cb_mode, "changed", G_CALLBACK(on_todo_changed), d);
    gtk_box_pack_start(GTK_BOX(mr), d->cb_mode, FALSE, FALSE, 0);
    GtkWidget *pl = gtk_label_new("精度");
    gtk_widget_set_name(pl, "qlabel");
    gtk_box_pack_start(GTK_BOX(mr), pl, FALSE, FALSE, 4);
    d->cb_precision = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_precision), "0", "精确到天");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_precision), "1", "天 + 小时");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_precision), 0);
    g_signal_connect(d->cb_precision, "changed", G_CALLBACK(on_todo_changed), d);
    gtk_box_pack_start(GTK_BOX(mr), d->cb_precision, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b4), mr, FALSE, FALSE, 0);

    section(b4, "浮窗信息显示 / 隐藏");
    static const char *show_names[TODOVIEW_SHOW_COUNT] = {
        "公历日期", "农历", "藏历", "节日行", "提示语",
        "待办整块", "待办计数", "期限文字", "分隔线"
    };
    for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++) {
        d->ck_show[i] = gtk_check_button_new_with_label(show_names[i]);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_show[i]), TRUE);
        g_signal_connect(d->ck_show[i], "toggled", G_CALLBACK(on_todo_changed), d);
        gtk_box_pack_start(GTK_BOX(b4), d->ck_show[i], FALSE, FALSE, 0);
    }

    GtkWidget *rst = gtk_button_new_with_label("恢复默认显示");
    gtk_widget_set_name(rst, "mini");
    g_signal_connect(rst, "clicked", G_CALLBACK(on_todo_reset), d);
    gtk_box_pack_start(GTK_BOX(b4), rst, FALSE, FALSE, 8);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p4, gtk_label_new("待办事项显示"));

    /* 底部关闭按钮 */
    GtkWidget *cb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_top(cb, 8);
    gtk_widget_set_margin_bottom(cb, 10);
    gtk_widget_set_margin_end(cb, 14);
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
    if (d->preview_css) {
        if (d->fest_preview)
            gtk_style_context_remove_provider(
                gtk_widget_get_style_context(d->fest_preview),
                GTK_STYLE_PROVIDER(d->preview_css));
        g_object_unref(d->preview_css);
    }
    if (d->css) {
        GdkScreen *scr = d->win ? gtk_widget_get_screen(d->win) : gdk_screen_get_default();
        if (scr) gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(d->css));
        g_object_unref(d->css);
    }
    if (d->win) gtk_widget_destroy(d->win);
    if (d->jieqi) { jieqi_free(d->jieqi); d->jieqi = NULL; }
    todoview_free(d->tv);
    g_free(d);
}
