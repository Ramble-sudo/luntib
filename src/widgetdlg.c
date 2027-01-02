/* widgetdlg.c —— 独立「桌面浮窗配置」对话框
 *
 * 把原先夹在「系统设置 → 待办事项显示」里的浮窗信息开关，以及新增的
 * 浮窗各组件独立字体/字号/颜色，收拢到独立配置页。存储：
 *   ~/.config/luntib/todoview.json   显示开关 / 任务类型色 / 期限样式
 *   ~/.config/luntib/widgetstyle.json 各组件独立字体/字号/颜色（留空=继承主界面）
 *   ~/.config/luntib/feststyle.json   节气行显示开关（与显示与历法页共享）
 *   ~/.config/luntib/jieqi.json       旧版节气显示开关（兼容）
 */
#include "widgetdlg.h"
#include "theme.h"
#include "feststyle.h"
#include "widgetstyle.h"
#include "todoview.h"
#include "jieqi.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct WidgetCfgDlg {
    MainWin *mw;
    FestStyleModel *fest;
    WidgetStyleModel *wstyle;
    TodoViewModel *tv;
    JieqiModel *jieqi;
    void (*changed_cb)(void *);
    void *cb_data;
    GtkWidget *win;
    GtkCssProvider *css;
    gboolean loading;
    WidgetCfgDlg **owner_ptr;  /* 宿主保存本对象的字段地址，窗口销毁时置 NULL */
    gboolean destroying;       /* 防止 destroy 重入 */

    /* 显示内容 */
    GtkWidget *ck_show[TODOVIEW_SHOW_COUNT];
    GtkWidget *ck_jieqi_show;

    /* 各组件字体 / 字号 / 颜色 */
    GtkWidget *w_font[WIDGETK_COUNT];
    GtkWidget *w_size[WIDGETK_COUNT];
    GtkWidget *w_color_ck[WIDGETK_COUNT];
    GtkWidget *w_color[WIDGETK_COUNT];

    /* 浮窗整体布局：透明度 + 宽度模式 + 模块次序 */
    GtkWidget *opacity_scale;
    GtkWidget *opacity_label;
    GtkWidget *cb_width_mode;
    GtkWidget *spin_width_min;
    GtkWidget *spin_width_max;
    GtkWidget *ord_list;
    int        ord[WIDGET_ORDER_COUNT];

    /* 待办显示 */
    GtkWidget *ck_color[3];
    GtkWidget *color_btn[3];
    GtkWidget *cb_mode;
    GtkWidget *cb_precision;
    GtkWidget *title_wrap_spin;
    GtkWidget *check_scale_spin;
    GtkWidget *memo_count_spin;

    /* 主界面待办 / 提示语的字体与颜色（feststyle 剩余 4 类） */
    GtkWidget *e_font[4];
    GtkWidget *e_size[4];
    GtkWidget *e_color_ck[4];
    GtkWidget *e_color[4];
};

static const FestKind g_extra_kinds[4] = {
    FESTK_TODO_DAILY, FESTK_TODO_LONGTERM, FESTK_TODO_RECURRING, FESTK_QUOTE
};

void widgetdlg_destroy(WidgetCfgDlg *d);
static void sync_controls(WidgetCfgDlg *d);
static void on_ord_move(GtkButton *b, gpointer data);
static void rebuild_order(WidgetCfgDlg *d);

static void apply_css(WidgetCfgDlg *d, const char *id) {
    GdkScreen *scr = (d->win && GTK_IS_WIDGET(d->win))
                     ? gtk_widget_get_screen(d->win)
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

void widgetdlg_refresh_theme(WidgetCfgDlg *d, const char *id) {
    if (d && d->win && GTK_IS_WIDGET(d->win)) apply_css(d, id);
}

static void rgba_hex(const GdkRGBA *c, char *out, size_t n) {
    snprintf(out, n, "#%02x%02x%02x",
             (int)(c->red * 255.0 + 0.5),
             (int)(c->green * 255.0 + 0.5),
             (int)(c->blue * 255.0 + 0.5));
}

static void notify_changed(WidgetCfgDlg *d) {
    if (d && d->changed_cb) d->changed_cb(d->cb_data);
}

/* ---------- 显示内容 ---------- */

static void commit_show(WidgetCfgDlg *d) {
    if (!d || d->loading) return;
    TodoViewCfg cfg = *todoview_get(d->tv);
    for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++)
        cfg.show[i] = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_show[i])) ? 1 : 0;
    todoview_set(d->tv, &cfg);
    notify_changed(d);
}

static void on_show_toggled(GtkWidget *w, gpointer data) {
    (void)w;
    commit_show((WidgetCfgDlg *)data);
}

static void on_jieqi_show_toggled(GtkWidget *w, gpointer data) {
    (void)w;
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    if (!d || d->loading) return;
    gboolean show = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_jieqi_show));
    feststyle_set_kind_visible(d->fest, FESTK_JIEQI, show);
    if (d->jieqi) {
        JieqiCfg cfg = *jieqi_get(d->jieqi);
        cfg.show = show;
        jieqi_set(d->jieqi, &cfg);
    }
    notify_changed(d);
}

/* ---------- 组件独立样式 ---------- */

static void commit_one_widget_style(WidgetCfgDlg *d, WidgetKind k) {
    if (!d || d->loading) return;
    FestStyle st;
    memset(&st, 0, sizeof(st));
    snprintf(st.font, sizeof(st.font), "%s",
             gtk_entry_get_text(GTK_ENTRY(d->w_font[k])));
    st.size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->w_size[k]));
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->w_color_ck[k]))) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(d->w_color[k]), &rgba);
        rgba_hex(&rgba, st.color, sizeof(st.color));
    }
    /* 全空 = 与主界面相同，清掉该组件的覆盖规则 */
    if (!st.font[0] && st.size <= 0 && !st.color[0])
        widgetstyle_reset_rule(d->wstyle, k);
    else
        widgetstyle_set_rule(d->wstyle, k, &st);
    notify_changed(d);
}

static void on_wstyle_changed(GtkWidget *w, gpointer data) {
    WidgetKind k = (WidgetKind)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "wk"));
    commit_one_widget_style((WidgetCfgDlg *)data, k);
}

static void on_wstyle_color_ck(GtkWidget *w, gpointer data) {
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    WidgetKind k = (WidgetKind)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "wk"));
    gboolean custom = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w));
    gtk_widget_set_sensitive(d->w_color[k], custom);
    on_wstyle_changed(w, data);
}

static void on_wstyle_reset_row(GtkButton *b, gpointer data) {
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    WidgetKind k = (WidgetKind)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "wk"));
    d->loading = TRUE;
    gtk_entry_set_text(GTK_ENTRY(d->w_font[k]), "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->w_size[k]), 0);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->w_color_ck[k]), FALSE);
    gtk_widget_set_sensitive(d->w_color[k], FALSE);
    d->loading = FALSE;
    widgetstyle_reset_rule(d->wstyle, k);
    notify_changed(d);
}

static void on_wstyle_reset_all(GtkButton *b, gpointer data) {
    (void)b;
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    d->loading = TRUE;
    for (int k = 0; k < WIDGETK_COUNT; k++) {
        gtk_entry_set_text(GTK_ENTRY(d->w_font[k]), "");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->w_size[k]), 0);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->w_color_ck[k]), FALSE);
        gtk_widget_set_sensitive(d->w_color[k], FALSE);
    }
    d->loading = FALSE;
    widgetstyle_reset_all(d->wstyle);
    notify_changed(d);
}

/* ---------- 待办显示 ---------- */

static void commit_todo(WidgetCfgDlg *d) {
    if (!d || d->loading || !d->tv) return;
    TodoViewCfg cfg = *todoview_get(d->tv);
    GdkRGBA rgba;
    for (int i = 0; i < 3; i++) {
        char *field = i == 0 ? cfg.color_daily :
                      i == 1 ? cfg.color_longterm : cfg.color_recurring;
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->ck_color[i])) &&
            d->color_btn[i]) {
            gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(d->color_btn[i]), &rgba);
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
    cfg.title_wrap = d->title_wrap_spin
        ? gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->title_wrap_spin)) : 12;
    cfg.check_scale = d->check_scale_spin
        ? gtk_spin_button_get_value(GTK_SPIN_BUTTON(d->check_scale_spin)) : 1.0;
    cfg.memo_show_count = d->memo_count_spin
        ? gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->memo_count_spin)) : 5;
    todoview_set(d->tv, &cfg);
    notify_changed(d);
}

static void on_todo_changed(GtkWidget *w, gpointer data) {
    (void)w;
    commit_todo((WidgetCfgDlg *)data);
}

static void on_todo_reset(GtkButton *b, gpointer data) {
    (void)b;
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    todoview_reset(d->tv);
    sync_controls(d);
    notify_changed(d);
}

/* ---------- 待办 / 提示语主界面样式（feststyle 剩余 4 类） ---------- */

static void commit_extra_style(WidgetCfgDlg *d, int row) {
    if (!d || d->loading) return;
    FestStyle st;
    memset(&st, 0, sizeof(st));
    snprintf(st.font, sizeof(st.font), "%s",
             gtk_entry_get_text(GTK_ENTRY(d->e_font[row])));
    st.size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->e_size[row]));
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->e_color_ck[row]))) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(d->e_color[row]), &rgba);
        rgba_hex(&rgba, st.color, sizeof(st.color));
    }
    feststyle_set_rule(d->fest, g_extra_kinds[row], &st);
    notify_changed(d);
}

static void on_extra_changed(GtkWidget *w, gpointer data) {
    int row = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "exrow"));
    commit_extra_style((WidgetCfgDlg *)data, row);
}

static void on_extra_color_ck(GtkWidget *w, gpointer data) {
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    int row = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "exrow"));
    gboolean custom = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w));
    gtk_widget_set_sensitive(d->e_color[row], custom);
    commit_extra_style(d, row);
}

static void on_extra_reset_row(GtkButton *b, gpointer data) {
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    int row = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "exrow"));
    d->loading = TRUE;
    gtk_entry_set_text(GTK_ENTRY(d->e_font[row]), "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->e_size[row]), 0);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->e_color_ck[row]), FALSE);
    gtk_widget_set_sensitive(d->e_color[row], FALSE);
    d->loading = FALSE;
    feststyle_reset_rule(d->fest, g_extra_kinds[row]);
    notify_changed(d);
}

/* ---------- 控件同步 ---------- */

static void sync_controls(WidgetCfgDlg *d) {
    if (!d) return;
    d->loading = TRUE;
    const TodoViewCfg *tc = todoview_get(d->tv);
    if (tc) {
        for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_show[i]),
                                         tc->show[i] ? TRUE : FALSE);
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
        if (d->title_wrap_spin)
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->title_wrap_spin),
                                      tc->title_wrap);
        if (d->check_scale_spin)
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->check_scale_spin),
                                      tc->check_scale);
        if (d->memo_count_spin)
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->memo_count_spin),
                                      tc->memo_show_count);
    }
    if (d->opacity_scale) {
        double op = widgetstyle_opacity(d->wstyle);
        gtk_range_set_value(GTK_RANGE(d->opacity_scale), op);
        char buf[32];
        snprintf(buf, sizeof(buf), "%d%%", (int)(op * 100.0 + 0.5));
        if (d->opacity_label) gtk_label_set_text(GTK_LABEL(d->opacity_label), buf);
    }
    if (d->cb_width_mode)
        gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_width_mode),
            widgetstyle_width_mode(d->wstyle) == WIDGET_WIDTH_FIXED ? 1 : 0);
    if (d->spin_width_min)
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->spin_width_min),
                                  widgetstyle_width_min(d->wstyle));
    if (d->spin_width_max)
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->spin_width_max),
                                  widgetstyle_width_max(d->wstyle));
    rebuild_order(d);
    const JieqiCfg *jc = d->jieqi ? jieqi_get(d->jieqi) : NULL;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_jieqi_show),
        (jc ? jc->show : TRUE) &&
        feststyle_kind_visible(d->fest, FESTK_JIEQI));

    const Theme *t = theme_by_id(theme_saved_id());
    for (int k = 0; k < WIDGETK_COUNT; k++) {
        const FestStyle *r = widgetstyle_rule(d->wstyle, (WidgetKind)k);
        gtk_entry_set_text(GTK_ENTRY(d->w_font[k]), r->font[0] ? r->font : "");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->w_size[k]), r->size);
        gboolean custom = r->color[0] ? TRUE : FALSE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->w_color_ck[k]), custom);
        GdkRGBA rgba = {0.35, 0.30, 0.25, 1.0};
        if (custom) gdk_rgba_parse(&rgba, r->color);
        else {
            FestKind ik = widgetstyle_inherit_kind((WidgetKind)k);
            if (ik < FESTK_COUNT) {
                const char *inh = feststyle_kind_color(d->fest, ik, t);
                if (inh && inh[0]) gdk_rgba_parse(&rgba, inh);
            }
        }
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(d->w_color[k]), &rgba);
        gtk_widget_set_sensitive(d->w_color[k], custom);
    }
    for (int row = 0; row < 4; row++) {
        const FestStyle *r = feststyle_rule(d->fest, g_extra_kinds[row]);
        gtk_entry_set_text(GTK_ENTRY(d->e_font[row]), r->font[0] ? r->font : "");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->e_size[row]), r->size);
        gboolean custom = r->color[0] ? TRUE : FALSE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->e_color_ck[row]), custom);
        GdkRGBA rgba = {0.35, 0.30, 0.25, 1.0};
        if (custom) gdk_rgba_parse(&rgba, r->color);
        else {
            const char *inh = feststyle_kind_color(d->fest, g_extra_kinds[row], t);
            if (inh && inh[0]) gdk_rgba_parse(&rgba, inh);
        }
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(d->e_color[row]), &rgba);
        gtk_widget_set_sensitive(d->e_color[row], custom);
    }
    d->loading = FALSE;
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e; (void)data;
    gtk_widget_hide(w);
    return TRUE;
}

/* 窗口被 X/WM 强制销毁（非 delete-event）时同步清理宿主指针，
 * 防止下次配置变更刷新到已释放的控件上导致崩溃。 */
static void on_win_destroy(GtkWidget *w, gpointer data) {
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    (void)w;
    d->win = NULL;
    if (d->owner_ptr) *d->owner_ptr = NULL;
    if (!d->destroying) widgetdlg_destroy(d);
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

static void clear_container(GtkWidget *box) {
    GList *ch = gtk_container_get_children(GTK_CONTAINER(box));
    for (GList *i = ch; i; i = i->next) gtk_widget_destroy(GTK_WIDGET(i->data));
    g_list_free(ch);
}

/* ---------- 浮窗背景透明度 ---------- */

static void on_opacity_changed(GtkWidget *w, gpointer data) {
    (void)w;
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    if (!d || d->loading) return;
    double v = gtk_range_get_value(GTK_RANGE(d->opacity_scale));
    widgetstyle_set_opacity(d->wstyle, v);
    char buf[32];
    snprintf(buf, sizeof(buf), "%d%%", (int)(v * 100.0 + 0.5));
    if (d->opacity_label) gtk_label_set_text(GTK_LABEL(d->opacity_label), buf);
    notify_changed(d);
}

static void on_opacity_reset(GtkButton *b, gpointer data) {
    (void)b;
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    if (!d) return;
    d->loading = TRUE;
    gtk_range_set_value(GTK_RANGE(d->opacity_scale), 0.94);
    d->loading = FALSE;
    widgetstyle_set_opacity(d->wstyle, 0.94);
    notify_changed(d);
}

/* ---------- 浮窗宽度模式（自动贴合提示语 / 固定宽度） ---------- */

static void on_width_mode_changed(GtkComboBox *cb, gpointer data) {
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    if (!d || d->loading) return;
    int act = gtk_combo_box_get_active(cb);
    widgetstyle_set_width_mode(d->wstyle,
        act == 1 ? WIDGET_WIDTH_FIXED : WIDGET_WIDTH_AUTO);
    notify_changed(d);
}

/* 自动贴合宽度上下限：仅约束「自动」模式，人工拖拽不受其限制 */
static void on_width_limits_changed(GtkSpinButton *spin, gpointer data) {
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    if (!d || d->loading) return;
    int mn = d->spin_width_min
        ? gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->spin_width_min)) : 140;
    int mx = d->spin_width_max
        ? gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->spin_width_max)) : 720;
    d->loading = TRUE;
    if (mn > mx) {
        if (GTK_WIDGET(spin) == d->spin_width_min) {
            mx = mn;
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->spin_width_max), mx);
        } else {
            mn = mx;
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->spin_width_min), mn);
        }
    }
    d->loading = FALSE;
    widgetstyle_set_width_limits(d->wstyle, mn, mx);
    notify_changed(d);
}

/* ---------- 浮窗模块上下次序 ---------- */

static void rebuild_order(WidgetCfgDlg *d) {
    if (!d || !d->ord_list) return;
    widgetstyle_order(d->wstyle, d->ord);
    clear_container(d->ord_list);
    for (int i = 0; i < WIDGET_ORDER_COUNT; i++) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        char buf[64];
        snprintf(buf, sizeof(buf), "%d. %s", i + 1,
                 widgetstyle_block_name(d->ord[i]));
        GtkWidget *l = gtk_label_new(buf);
        gtk_widget_set_name(l, "qlabel");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_box_pack_start(GTK_BOX(row), l, TRUE, TRUE, 0);

        GtkWidget *up = gtk_button_new_with_label("↑");
        gtk_widget_set_name(up, "ord_up");
        gtk_widget_set_sensitive(up, i > 0);
        g_object_set_data(G_OBJECT(up), "pos", GINT_TO_POINTER(i));
        g_object_set_data(G_OBJECT(up), "delta", GINT_TO_POINTER(-1));
        g_signal_connect(up, "clicked", G_CALLBACK(on_ord_move), d);
        gtk_box_pack_start(GTK_BOX(row), up, FALSE, FALSE, 0);

        GtkWidget *dn = gtk_button_new_with_label("↓");
        gtk_widget_set_name(dn, "ord_down");
        gtk_widget_set_sensitive(dn, i + 1 < WIDGET_ORDER_COUNT);
        g_object_set_data(G_OBJECT(dn), "pos", GINT_TO_POINTER(i));
        g_object_set_data(G_OBJECT(dn), "delta", GINT_TO_POINTER(1));
        g_signal_connect(dn, "clicked", G_CALLBACK(on_ord_move), d);
        gtk_box_pack_start(GTK_BOX(row), dn, FALSE, FALSE, 0);

        gtk_box_pack_start(GTK_BOX(d->ord_list), row, FALSE, FALSE, 0);
        gtk_widget_show_all(row);
    }
}

static void on_ord_move(GtkButton *b, gpointer data) {
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    if (!d || d->loading) return;
    int pos = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "pos"));
    int delta = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "delta"));
    int target = pos + delta;
    if (pos < 0 || pos >= WIDGET_ORDER_COUNT ||
        target < 0 || target >= WIDGET_ORDER_COUNT) return;
    widgetstyle_order(d->wstyle, d->ord);
    int tmp = d->ord[pos];
    d->ord[pos] = d->ord[target];
    d->ord[target] = tmp;
    widgetstyle_set_order(d->wstyle, d->ord);
    rebuild_order(d);
    notify_changed(d);
}

static void on_ord_reset(GtkButton *b, gpointer data) {
    (void)b;
    WidgetCfgDlg *d = (WidgetCfgDlg *)data;
    if (!d) return;
    widgetstyle_reset_order(d->wstyle);
    rebuild_order(d);
    notify_changed(d);
}

WidgetCfgDlg *widgetdlg_create(MainWin *mw, void (*changed_cb)(void *), void *cb_data) {
    WidgetCfgDlg *d = g_new0(WidgetCfgDlg, 1);
    d->mw = mw;
    d->fest = feststyle_new(NULL);
    d->wstyle = widgetstyle_new(NULL);
    d->tv = todoview_new(NULL);
    d->jieqi = jieqi_new(NULL);
    d->changed_cb = changed_cb;
    d->cb_data = cb_data;

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    d->win = win;
    apply_css(d, NULL);
    gtk_window_set_title(GTK_WINDOW(win), "桌面浮窗配置");
    gtk_window_set_default_size(GTK_WINDOW(win), 700, 640);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
    gtk_window_set_icon_name(GTK_WINDOW(win), "luntib");
    GtkWidget *parent = mw ? mainwin_widget(mw) : NULL;
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(parent));
    g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), d);
    g_signal_connect(win, "destroy", G_CALLBACK(on_win_destroy), d);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "sdroot");
    gtk_container_add(GTK_CONTAINER(win), root);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_box_pack_start(GTK_BOX(root), sw, TRUE, TRUE, 0);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(box), 16);
    gtk_container_add(GTK_CONTAINER(sw), box);

    GtkWidget *hint = gtk_label_new(
        "单独配置桌面浮窗显示的内容和各组件字体、字号、颜色。\n"
        "组件样式留空 / 0 = 与主界面相同；自定义后只影响浮窗，不改变月/周/日视图。");
    gtk_widget_set_name(hint, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_box_pack_start(GTK_BOX(box), hint, FALSE, FALSE, 0);

    /* ===== 显示内容 ===== */
    section(box, "显示内容");
    static const char *show_names[TODOVIEW_SHOW_COUNT] = {
        "公历日期", "农历", "藏历", "节日行", "提示语",
        "待办事项", "待办计数", "限期文字", "分隔线", "小图标"
    };
    GtkWidget *grid_show = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid_show), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid_show), 18);
    for (int i = 0; i < TODOVIEW_SHOW_COUNT; i++) {
        d->ck_show[i] = gtk_check_button_new_with_label(show_names[i]);
        if (i == TODOVIEW_SHOW_ICON)
            gtk_widget_set_name(d->ck_show[i], "show_icon");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->ck_show[i]), TRUE);
        g_signal_connect(d->ck_show[i], "toggled", G_CALLBACK(on_show_toggled), d);
        gtk_grid_attach(GTK_GRID(grid_show), d->ck_show[i], i % 3, i / 3, 1, 1);
    }
    d->ck_jieqi_show = gtk_check_button_new_with_label("节气行");
    g_signal_connect(d->ck_jieqi_show, "toggled",
                     G_CALLBACK(on_jieqi_show_toggled), d);
    gtk_grid_attach(GTK_GRID(grid_show), d->ck_jieqi_show, 1, 3, 1, 1);
    gtk_box_pack_start(GTK_BOX(box), grid_show, FALSE, FALSE, 0);

    /* ===== 浮窗背景透明度 ===== */
    section(box, "浮窗背景透明度");
    GtkWidget *orow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *ol = gtk_label_new("不透明度");
    gtk_widget_set_name(ol, "qlabel");
    gtk_box_pack_start(GTK_BOX(orow), ol, FALSE, FALSE, 0);
    d->opacity_scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL,
                                                0.30, 1.00, 0.01);
    gtk_scale_set_draw_value(GTK_SCALE(d->opacity_scale), FALSE);
    gtk_widget_set_size_request(d->opacity_scale, 220, -1);
    g_signal_connect(d->opacity_scale, "value-changed",
                     G_CALLBACK(on_opacity_changed), d);
    gtk_box_pack_start(GTK_BOX(orow), d->opacity_scale, FALSE, FALSE, 0);
    d->opacity_label = gtk_label_new("94%");
    gtk_widget_set_name(d->opacity_label, "qlabel");
    gtk_box_pack_start(GTK_BOX(orow), d->opacity_label, FALSE, FALSE, 4);
    GtkWidget *orst = gtk_button_new_with_label("恢复默认");
    gtk_widget_set_name(orst, "mini");
    g_signal_connect(orst, "clicked", G_CALLBACK(on_opacity_reset), d);
    gtk_box_pack_start(GTK_BOX(orow), orst, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), orow, FALSE, FALSE, 0);

    /* ===== 浮窗宽度模式 ===== */
    section(box, "浮窗宽度模式");
    GtkWidget *wrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *wlabel = gtk_label_new("宽度");
    gtk_widget_set_name(wlabel, "qlabel");
    gtk_box_pack_start(GTK_BOX(wrow), wlabel, FALSE, FALSE, 0);
    d->cb_width_mode = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_width_mode),
                                   "自动贴合提示语宽度（随提示语变化）");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_width_mode),
                                   "固定宽度（拖到满意宽度后保持，重启仍生效）");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_width_mode),
        widgetstyle_width_mode(d->wstyle) == WIDGET_WIDTH_FIXED ? 1 : 0);
    g_signal_connect(d->cb_width_mode, "changed",
                     G_CALLBACK(on_width_mode_changed), d);
    gtk_box_pack_start(GTK_BOX(wrow), d->cb_width_mode, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), wrow, FALSE, FALSE, 0);

    GtkWidget *lrow2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *lmin = gtk_label_new("自动贴合最小宽度");
    gtk_widget_set_name(lmin, "qlabel");
    gtk_box_pack_start(GTK_BOX(lrow2), lmin, FALSE, FALSE, 0);
    d->spin_width_min = gtk_spin_button_new_with_range(80, 4000, 10);
    gtk_entry_set_width_chars(GTK_ENTRY(d->spin_width_min), 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->spin_width_min),
                              widgetstyle_width_min(d->wstyle));
    g_signal_connect(d->spin_width_min, "value-changed",
                     G_CALLBACK(on_width_limits_changed), d);
    gtk_box_pack_start(GTK_BOX(lrow2), d->spin_width_min, FALSE, FALSE, 0);
    GtkWidget *px1 = gtk_label_new("px");
    gtk_widget_set_name(px1, "qlabel");
    gtk_box_pack_start(GTK_BOX(lrow2), px1, FALSE, FALSE, 0);
    GtkWidget *lmax = gtk_label_new("最大宽度");
    gtk_widget_set_name(lmax, "qlabel");
    gtk_box_pack_start(GTK_BOX(lrow2), lmax, FALSE, FALSE, 8);
    d->spin_width_max = gtk_spin_button_new_with_range(80, 4000, 10);
    gtk_entry_set_width_chars(GTK_ENTRY(d->spin_width_max), 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->spin_width_max),
                              widgetstyle_width_max(d->wstyle));
    g_signal_connect(d->spin_width_max, "value-changed",
                     G_CALLBACK(on_width_limits_changed), d);
    gtk_box_pack_start(GTK_BOX(lrow2), d->spin_width_max, FALSE, FALSE, 0);
    GtkWidget *px2 = gtk_label_new("px（仅自动贴合模式生效；人工拖拽不受限）");
    gtk_widget_set_name(px2, "qlabel");
    gtk_box_pack_start(GTK_BOX(lrow2), px2, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), lrow2, FALSE, FALSE, 0);

    /* ===== 模块排列次序 ===== */
    section(box, "信息模块排列次序（从上到下，点击 ↑ ↓ 调整）");
    d->ord_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_pack_start(GTK_BOX(box), d->ord_list, FALSE, FALSE, 0);
    GtkWidget *orow2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *ordrst = gtk_button_new_with_label("恢复默认次序");
    gtk_widget_set_name(ordrst, "mini");
    g_signal_connect(ordrst, "clicked", G_CALLBACK(on_ord_reset), d);
    gtk_box_pack_start(GTK_BOX(orow2), ordrst, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), orow2, FALSE, FALSE, 0);

    /* ===== 组件独立样式 ===== */
    section(box, "各组件字体 / 字号 / 颜色（留空 = 与主界面相同）");
    GtkWidget *gstyle = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(gstyle), 5);
    gtk_grid_set_column_spacing(GTK_GRID(gstyle), 8);
    const char *heads[] = {"组件", "字体", "字号", "自定义颜色", "颜色", "恢复"};
    for (int c = 0; c < 6; c++) {
        GtkWidget *l = gtk_label_new(heads[c]);
        gtk_widget_set_name(l, "qlabel");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_grid_attach(GTK_GRID(gstyle), l, c, 0, 1, 1);
    }
    GdkRGBA def = {0.35, 0.30, 0.25, 1.0};
    for (int k = 0; k < WIDGETK_COUNT; k++) {
        int row = k + 1;
        GtkWidget *l = gtk_label_new(widgetstyle_kind_name((WidgetKind)k));
        gtk_widget_set_name(l, "qlabel");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_grid_attach(GTK_GRID(gstyle), l, 0, row, 1, 1);

        d->w_font[k] = gtk_entry_new();
        gtk_widget_set_name(d->w_font[k], "wstylefont");
        gtk_entry_set_placeholder_text(GTK_ENTRY(d->w_font[k]), "默认");
        gtk_entry_set_width_chars(GTK_ENTRY(d->w_font[k]), 14);
        g_object_set_data(G_OBJECT(d->w_font[k]), "wk", GINT_TO_POINTER(k));
        g_signal_connect(d->w_font[k], "changed", G_CALLBACK(on_wstyle_changed), d);
        gtk_grid_attach(GTK_GRID(gstyle), d->w_font[k], 1, row, 1, 1);

        d->w_size[k] = gtk_spin_button_new_with_range(0, 48, 1);
        gtk_entry_set_width_chars(GTK_ENTRY(d->w_size[k]), 3);
        g_object_set_data(G_OBJECT(d->w_size[k]), "wk", GINT_TO_POINTER(k));
        g_signal_connect(d->w_size[k], "value-changed", G_CALLBACK(on_wstyle_changed), d);
        gtk_grid_attach(GTK_GRID(gstyle), d->w_size[k], 2, row, 1, 1);

        d->w_color_ck[k] = gtk_check_button_new();
        g_object_set_data(G_OBJECT(d->w_color_ck[k]), "wk", GINT_TO_POINTER(k));
        g_signal_connect(d->w_color_ck[k], "toggled",
                         G_CALLBACK(on_wstyle_color_ck), d);
        gtk_grid_attach(GTK_GRID(gstyle), d->w_color_ck[k], 3, row, 1, 1);

        d->w_color[k] = gtk_color_button_new_with_rgba(&def);
        g_object_set_data(G_OBJECT(d->w_color[k]), "wk", GINT_TO_POINTER(k));
        g_signal_connect(d->w_color[k], "color-set", G_CALLBACK(on_wstyle_changed), d);
        gtk_grid_attach(GTK_GRID(gstyle), d->w_color[k], 4, row, 1, 1);

        GtkWidget *rst = gtk_button_new_with_label("恢复");
        gtk_widget_set_name(rst, "mini");
        g_object_set_data(G_OBJECT(rst), "wk", GINT_TO_POINTER(k));
        g_signal_connect(rst, "clicked", G_CALLBACK(on_wstyle_reset_row), d);
        gtk_grid_attach(GTK_GRID(gstyle), rst, 5, row, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(box), gstyle, FALSE, FALSE, 0);
    GtkWidget *allrst = gtk_button_new_with_label("全部组件恢复默认（与主界面相同）");
    gtk_widget_set_name(allrst, "mini");
    gtk_widget_set_halign(allrst, GTK_ALIGN_START);
    g_signal_connect(allrst, "clicked", G_CALLBACK(on_wstyle_reset_all), d);
    gtk_box_pack_start(GTK_BOX(box), allrst, FALSE, FALSE, 6);

    /* ===== 待办显示 ===== */
    section(box, "待办类型颜色与期限样式");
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
        gtk_box_pack_start(GTK_BOX(box), r, FALSE, FALSE, 0);
    }
    GtkWidget *mr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *ml = gtk_label_new("期限显示");
    gtk_widget_set_name(ml, "qlabel");
    gtk_box_pack_start(GTK_BOX(mr), ml, FALSE, FALSE, 0);
    d->cb_mode = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_mode), "0", "倒计时（剩余/逾期）");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_mode), "1", "终止日期");
    g_signal_connect(d->cb_mode, "changed", G_CALLBACK(on_todo_changed), d);
    gtk_box_pack_start(GTK_BOX(mr), d->cb_mode, FALSE, FALSE, 0);
    GtkWidget *pl = gtk_label_new("精度");
    gtk_widget_set_name(pl, "qlabel");
    gtk_box_pack_start(GTK_BOX(mr), pl, FALSE, FALSE, 4);
    d->cb_precision = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_precision), "0", "精确到天");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_precision), "1", "天 + 小时");
    g_signal_connect(d->cb_precision, "changed", G_CALLBACK(on_todo_changed), d);
    gtk_box_pack_start(GTK_BOX(mr), d->cb_precision, FALSE, FALSE, 0);
    GtkWidget *trst = gtk_button_new_with_label("恢复待办默认");
    gtk_widget_set_name(trst, "mini");
    g_signal_connect(trst, "clicked", G_CALLBACK(on_todo_reset), d);
    gtk_box_pack_start(GTK_BOX(mr), trst, FALSE, FALSE, 8);
    gtk_box_pack_start(GTK_BOX(box), mr, FALSE, FALSE, 0);

    /* 待办标题超过设定字数时，限期文字才另起一行（默认同行） */
    GtkWidget *wr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *wl = gtk_label_new("标题与限期同行，标题超过字数时限期换行");
    gtk_widget_set_name(wl, "qlabel");
    gtk_box_pack_start(GTK_BOX(wr), wl, FALSE, FALSE, 0);
    d->title_wrap_spin = gtk_spin_button_new_with_range(0, 60, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(d->title_wrap_spin), 3);
    gtk_widget_set_tooltip_text(d->title_wrap_spin,
        "标题超过此字数时限期文字换行；0 = 始终同行，默认 12 字");
    g_signal_connect(d->title_wrap_spin, "value-changed",
                     G_CALLBACK(on_todo_changed), d);
    gtk_box_pack_start(GTK_BOX(wr), d->title_wrap_spin, FALSE, FALSE, 0);
    GtkWidget *wul = gtk_label_new("字（0 = 不换行）");
    gtk_widget_set_name(wul, "qlabel");
    gtk_box_pack_start(GTK_BOX(wr), wul, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), wr, FALSE, FALSE, 0);

    /* 待办管理窗的完成复选框随标题字号自动缩放，比例可微调 */
    GtkWidget *cr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *cl = gtk_label_new("待办管理窗复选框大小（随标题字号自动缩放）");
    gtk_widget_set_name(cl, "qlabel");
    gtk_box_pack_start(GTK_BOX(cr), cl, FALSE, FALSE, 0);
    d->check_scale_spin = gtk_spin_button_new_with_range(0.6, 1.6, 0.05);
    gtk_entry_set_width_chars(GTK_ENTRY(d->check_scale_spin), 4);
    gtk_widget_set_tooltip_text(d->check_scale_spin,
        "复选框尺寸 = 标题字号 × 1.15 × 此比例；默认 1.0（约 15px），0.6 最小，1.6 最大");
    g_signal_connect(d->check_scale_spin, "value-changed",
                     G_CALLBACK(on_todo_changed), d);
    gtk_box_pack_start(GTK_BOX(cr), d->check_scale_spin, FALSE, FALSE, 0);
    GtkWidget *cul = gtk_label_new("倍");
    gtk_widget_set_name(cul, "qlabel");
    gtk_box_pack_start(GTK_BOX(cr), cul, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), cr, FALSE, FALSE, 0);

    /* 浮窗备忘录只列最近改动的名称，条数可配置，避免长正文撑坏浮窗布局 */
    section(box, "浮窗备忘录显示");
    GtkWidget *mcr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *mcl = gtk_label_new("浮窗显示最近改动的备忘录名称");
    gtk_widget_set_name(mcl, "qlabel");
    gtk_box_pack_start(GTK_BOX(mcr), mcl, FALSE, FALSE, 0);
    d->memo_count_spin = gtk_spin_button_new_with_range(0, 20, 1);
    gtk_widget_set_name(d->memo_count_spin, "memocountspin");
    gtk_entry_set_width_chars(GTK_ENTRY(d->memo_count_spin), 3);
    gtk_widget_set_tooltip_text(d->memo_count_spin,
        "按最近改动排序，只显示备忘录名称；0 = 浮窗不显示备忘录条目，默认 5 条，最多 20 条");
    g_signal_connect(d->memo_count_spin, "value-changed",
                     G_CALLBACK(on_todo_changed), d);
    gtk_box_pack_start(GTK_BOX(mcr), d->memo_count_spin, FALSE, FALSE, 0);
    GtkWidget *mcul = gtk_label_new("条（0 = 不显示）");
    gtk_widget_set_name(mcul, "qlabel");
    gtk_box_pack_start(GTK_BOX(mcr), mcul, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), mcr, FALSE, FALSE, 0);

    /* ===== 主界面待办 / 提示语字体与颜色 ===== */
    section(box, "待办与提示语字体 / 颜色（主界面，浮窗各组件可单独覆盖）");
    GtkWidget *eg = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(eg), 5);
    gtk_grid_set_column_spacing(GTK_GRID(eg), 8);
    for (int c = 0; c < 6; c++) {
        GtkWidget *l = gtk_label_new(heads[c]);
        gtk_widget_set_name(l, "qlabel");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_grid_attach(GTK_GRID(eg), l, c, 0, 1, 1);
    }
    for (int row = 0; row < 4; row++) {
        GtkWidget *l = gtk_label_new(feststyle_kind_name(g_extra_kinds[row]));
        gtk_widget_set_name(l, "qlabel");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_grid_attach(GTK_GRID(eg), l, 0, row + 1, 1, 1);

        d->e_font[row] = gtk_entry_new();
        gtk_widget_set_name(d->e_font[row], "wstylefont");
        gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_font[row]), "默认");
        gtk_entry_set_width_chars(GTK_ENTRY(d->e_font[row]), 14);
        g_object_set_data(G_OBJECT(d->e_font[row]), "exrow", GINT_TO_POINTER(row));
        g_signal_connect(d->e_font[row], "changed", G_CALLBACK(on_extra_changed), d);
        gtk_grid_attach(GTK_GRID(eg), d->e_font[row], 1, row + 1, 1, 1);

        d->e_size[row] = gtk_spin_button_new_with_range(0, 48, 1);
        gtk_entry_set_width_chars(GTK_ENTRY(d->e_size[row]), 3);
        g_object_set_data(G_OBJECT(d->e_size[row]), "exrow", GINT_TO_POINTER(row));
        g_signal_connect(d->e_size[row], "value-changed", G_CALLBACK(on_extra_changed), d);
        gtk_grid_attach(GTK_GRID(eg), d->e_size[row], 2, row + 1, 1, 1);

        d->e_color_ck[row] = gtk_check_button_new();
        g_object_set_data(G_OBJECT(d->e_color_ck[row]), "exrow", GINT_TO_POINTER(row));
        g_signal_connect(d->e_color_ck[row], "toggled",
                         G_CALLBACK(on_extra_color_ck), d);
        gtk_grid_attach(GTK_GRID(eg), d->e_color_ck[row], 3, row + 1, 1, 1);

        d->e_color[row] = gtk_color_button_new_with_rgba(&def);
        g_object_set_data(G_OBJECT(d->e_color[row]), "exrow", GINT_TO_POINTER(row));
        g_signal_connect(d->e_color[row], "color-set", G_CALLBACK(on_extra_changed), d);
        gtk_grid_attach(GTK_GRID(eg), d->e_color[row], 4, row + 1, 1, 1);

        GtkWidget *rst = gtk_button_new_with_label("恢复");
        gtk_widget_set_name(rst, "mini");
        g_object_set_data(G_OBJECT(rst), "exrow", GINT_TO_POINTER(row));
        g_signal_connect(rst, "clicked", G_CALLBACK(on_extra_reset_row), d);
        gtk_grid_attach(GTK_GRID(eg), rst, 5, row + 1, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(box), eg, FALSE, FALSE, 0);

    /* 底部关闭 */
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

void widgetdlg_set_owner_ptr(WidgetCfgDlg *d, WidgetCfgDlg **owner) {
    if (d) d->owner_ptr = owner;
}

void widgetdlg_present(WidgetCfgDlg *d) {
    if (!d || !d->win || !GTK_IS_WIDGET(d->win)) return;
    sync_controls(d);
    gtk_widget_show_all(d->win);
    gtk_window_present(GTK_WINDOW(d->win));
}

GtkWidget *widgetdlg_window(WidgetCfgDlg *d) {
    return d ? d->win : NULL;
}

void widgetdlg_destroy(WidgetCfgDlg *d) {
    if (!d || d->destroying) return;
    d->destroying = TRUE;
    if (d->css) {
        GdkScreen *scr = (d->win && GTK_IS_WIDGET(d->win))
                         ? gtk_widget_get_screen(d->win)
                         : gdk_screen_get_default();
        if (scr) gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(d->css));
        g_object_unref(d->css);
        d->css = NULL;
    }
    if (d->win) {
        GtkWidget *win = d->win;
        d->win = NULL;
        gtk_widget_destroy(win);
    }
    if (d->fest) { feststyle_free(d->fest); d->fest = NULL; }
    if (d->wstyle) { widgetstyle_free(d->wstyle); d->wstyle = NULL; }
    if (d->jieqi) { jieqi_free(d->jieqi); d->jieqi = NULL; }
    if (d->tv) { todoview_free(d->tv); d->tv = NULL; }
    if (d->owner_ptr) *d->owner_ptr = NULL;
    g_free(d);
}
