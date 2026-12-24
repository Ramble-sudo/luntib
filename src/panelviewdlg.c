/* panelviewdlg.c —— Panel 插件属性页实现（见 panelviewdlg.h） */
#include "panelviewdlg.h"
#include <string.h>

typedef struct {
    PanelViewModel *pv;
    void (*changed_cb)(void *);
    void *cb_data;
    GtkWidget *checks[PANELVIEW_ITEM_COUNT];
    GtkWidget *scroll, *always_scroll, *pause_hover;
    GtkWidget *interval, *step, *refresh, *font_size;
    GtkWidget *font, *sep, *color_on, *color_btn, *click;
} CfgUi;

static void save_from_ui(CfgUi *ui) {
    PanelViewCfg cfg = *panelview_get(ui->pv);
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        cfg.show[i] = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->checks[i])) ? 1 : 0;
    cfg.scroll = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->scroll)) ? 1 : 0;
    cfg.always_scroll = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->always_scroll)) ? 1 : 0;
    cfg.pause_hover = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->pause_hover)) ? 1 : 0;
    cfg.interval_ms = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->interval));
    cfg.step_px = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->step));
    cfg.refresh_sec = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->refresh));
    cfg.font_size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->font_size));
    g_snprintf(cfg.font, sizeof(cfg.font), "%s",
               gtk_entry_get_text(GTK_ENTRY(ui->font)));
    g_snprintf(cfg.sep, sizeof(cfg.sep), "%s",
               gtk_entry_get_text(GTK_ENTRY(ui->sep)));
    cfg.click_action = gtk_combo_box_get_active(GTK_COMBO_BOX(ui->click));
    if (cfg.click_action < 0) cfg.click_action = 0;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->color_on))) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(ui->color_btn), &rgba);
        g_snprintf(cfg.color, sizeof(cfg.color), "#%02x%02x%02x",
                   (int)(rgba.red * 255 + 0.5),
                   (int)(rgba.green * 255 + 0.5),
                   (int)(rgba.blue * 255 + 0.5));
    } else cfg.color[0] = 0;
    panelview_set(ui->pv, &cfg);
    if (ui->changed_cb) ui->changed_cb(ui->cb_data);
}

static void on_cfg_changed(GtkWidget *w, gpointer data) {
    (void)w;
    save_from_ui((CfgUi *)data);
}

static void on_group_toggle(GtkWidget *w, gpointer data) {
    CfgUi *ui = g_object_get_data(G_OBJECT(w), "cfgui");
    int g = GPOINTER_TO_INT(data) / 2;
    gboolean on = GPOINTER_TO_INT(data) % 2;
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        if (panelview_item_group(i) == g)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->checks[i]), on);
}

static void fill_ui(CfgUi *ui, const PanelViewCfg *def) {
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->checks[i]), def->show[i]);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->scroll), def->scroll);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->always_scroll), def->always_scroll);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->pause_hover), def->pause_hover);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->interval), def->interval_ms);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->step), def->step_px);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->refresh), def->refresh_sec);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->font_size), def->font_size);
    gtk_entry_set_text(GTK_ENTRY(ui->font), def->font);
    gtk_entry_set_text(GTK_ENTRY(ui->sep), def->sep);
    gtk_combo_box_set_active(GTK_COMBO_BOX(ui->click), def->click_action);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->color_on), def->color[0] != 0);
    if (def->color[0]) {
        GdkRGBA rgba;
        if (gdk_rgba_parse(&rgba, def->color))
            gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(ui->color_btn), &rgba);
    }
}

static void on_cfg_reset(GtkWidget *w, gpointer data) {
    (void)w;
    CfgUi *ui = data;
    PanelViewCfg def;
    panelview_cfg_defaults(&def);
    panelview_set(ui->pv, &def);
    fill_ui(ui, &def);
    if (ui->changed_cb) ui->changed_cb(ui->cb_data);
}

static GtkWidget *make_spin(int lo, int hi, int val, const char *tip) {
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_widget_set_tooltip_text(s, tip);
    return s;
}

GtkWidget *panelviewdlg_build(PanelViewModel *pv,
                              void (*changed_cb)(void *), void *cb_data) {
    const PanelViewCfg *cfg = panelview_get(pv);
    CfgUi *ui = g_new0(CfgUi, 1);
    ui->pv = pv;
    ui->changed_cb = changed_cb;
    ui->cb_data = cb_data;

    GtkWidget *nb = gtk_notebook_new();
    g_object_set_data_full(G_OBJECT(nb), "cfgui", ui, g_free);

    /* ---- 页1：显示内容勾选组合 ---- */
    GtkWidget *page1 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(page1), 10);
    const char *gnames[3] = { "日期", "节日", "其他" };
    for (int g = 0; g < 3; g++) {
        GtkWidget *fr = gtk_frame_new(gnames[g]);
        GtkWidget *fb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_container_set_border_width(GTK_CONTAINER(fb), 6);
        gtk_container_add(GTK_CONTAINER(fr), fb);
        GtkWidget *gd = gtk_grid_new();
        gtk_grid_set_row_spacing(GTK_GRID(gd), 3);
        gtk_grid_set_column_spacing(GTK_GRID(gd), 10);
        gtk_box_pack_start(GTK_BOX(fb), gd, FALSE, FALSE, 0);
        int col = 0, row = 0;
        for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++) {
            if (panelview_item_group(i) != g) continue;
            GtkWidget *ck = gtk_check_button_new_with_label(panelview_item_name(i));
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ck), cfg->show[i]);
            ui->checks[i] = ck;
            gtk_grid_attach(GTK_GRID(gd), ck, col, row, 1, 1);
            g_signal_connect(ck, "toggled", G_CALLBACK(on_cfg_changed), ui);
            if (++col >= 2) { col = 0; row++; }
        }
        GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        for (int on = 1; on >= 0; on--) {
            GtkWidget *b = gtk_button_new_with_label(on ? "全选本组" : "清空本组");
            g_object_set_data(G_OBJECT(b), "cfgui", ui);
            g_signal_connect_data(b, "clicked", G_CALLBACK(on_group_toggle),
                GINT_TO_POINTER(g * 2 + on), NULL, 0);
            gtk_box_pack_start(GTK_BOX(bar), b, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(fb), bar, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(page1), fr, FALSE, FALSE, 0);
    }
    GtkWidget *lbl = gtk_label_new(
        "节日类别总开关仍在「主界面 → 设置 → 显示与历法」；此处按组件勾选滚动内容。");
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(page1), lbl, FALSE, FALSE, 2);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), page1, gtk_label_new("显示内容"));

    /* ---- 页2：滚动、字号、颜色与点击行为 ---- */
    GtkWidget *page2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(page2), 10);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_box_pack_start(GTK_BOX(page2), grid, FALSE, FALSE, 0);
    int r = 0;

    ui->scroll = gtk_check_button_new_with_label("滚动显示");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->scroll), cfg->scroll);
    ui->always_scroll = gtk_check_button_new_with_label("内容较短时也滚动");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->always_scroll), cfg->always_scroll);
    ui->pause_hover = gtk_check_button_new_with_label("鼠标悬停时暂停");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->pause_hover), cfg->pause_hover);
    gtk_grid_attach(GTK_GRID(grid), ui->scroll, 0, r, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->always_scroll, 0, r + 1, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->pause_hover, 0, r + 2, 2, 1);
    r += 3;
    g_signal_connect(ui->scroll, "toggled", G_CALLBACK(on_cfg_changed), ui);
    g_signal_connect(ui->always_scroll, "toggled", G_CALLBACK(on_cfg_changed), ui);
    g_signal_connect(ui->pause_hover, "toggled", G_CALLBACK(on_cfg_changed), ui);

#define ADD_ROW(label, widget, tip) do { \
    GtkWidget *_l = gtk_label_new(label); \
    gtk_widget_set_halign(_l, GTK_ALIGN_START); \
    gtk_widget_set_tooltip_text(widget, tip); \
    gtk_grid_attach(GTK_GRID(grid), _l, 0, r, 1, 1); \
    gtk_grid_attach(GTK_GRID(grid), widget, 1, r, 1, 1); \
    g_signal_connect(widget, "value-changed", G_CALLBACK(on_cfg_changed), ui); \
    r++; \
} while (0)

    ui->interval = make_spin(30, 500, cfg->interval_ms, "滚动每一步的时间间隔（毫秒），越小越快");
    ADD_ROW("滚动间隔 (ms)", ui->interval, "");
    ui->step = make_spin(1, 6, cfg->step_px, "每次滚动移动的像素数，越大越快");
    ADD_ROW("滚动步长 (px)", ui->step, "");
    ui->refresh = make_spin(10, 3600, cfg->refresh_sec, "重新读取农历/节日/提示语的秒数");
    ADD_ROW("内容刷新 (秒)", ui->refresh, "");
    ui->font_size = make_spin(0, 24, cfg->font_size, "0 = 按 Panel 高度自动适配");
    ADD_ROW("字体大小 (px，0=自动)", ui->font_size, "");
#undef ADD_ROW

    ui->font = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(ui->font), cfg->font);
    gtk_entry_set_placeholder_text(GTK_ENTRY(ui->font), "留空 = 主题默认字体");
    GtkWidget *fl = gtk_label_new("字体族");
    gtk_widget_set_halign(fl, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), fl, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->font, 1, r, 1, 1);
    g_signal_connect(ui->font, "changed", G_CALLBACK(on_cfg_changed), ui);
    r++;

    ui->sep = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(ui->sep), cfg->sep);
    GtkWidget *sl = gtk_label_new("组件分隔符");
    gtk_widget_set_halign(sl, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), sl, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->sep, 1, r, 1, 1);
    g_signal_connect(ui->sep, "changed", G_CALLBACK(on_cfg_changed), ui);
    r++;

    GtkWidget *cbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ui->color_on = gtk_check_button_new_with_label("统一文字颜色");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->color_on), cfg->color[0] != 0);
    ui->color_btn = gtk_color_button_new();
    GdkRGBA rgba = { 0.9, 0.9, 0.9, 1.0 };
    if (cfg->color[0]) gdk_rgba_parse(&rgba, cfg->color);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(ui->color_btn), &rgba);
    gtk_box_pack_start(GTK_BOX(cbox), ui->color_on, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(cbox), ui->color_btn, FALSE, FALSE, 0);
    GtkWidget *cl = gtk_label_new("颜色");
    gtk_widget_set_halign(cl, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), cl, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), cbox, 1, r, 1, 1);
    g_signal_connect(ui->color_on, "toggled", G_CALLBACK(on_cfg_changed), ui);
    g_signal_connect(ui->color_btn, "color-set", G_CALLBACK(on_cfg_changed), ui);
    r++;

    ui->click = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(ui->click), "打开主界面");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(ui->click), "在 Panel 旁打开浮窗");
    gtk_combo_box_set_active(GTK_COMBO_BOX(ui->click), cfg->click_action);
    gtk_widget_set_tooltip_text(ui->click,
        "选「在 Panel 旁打开浮窗」时，桌面浮窗平时隐藏，左键点击 Panel 弹出、"
        "再点收起，避免与 Panel 同时显示两份内容；仍可在托盘菜单勾选「显示桌面挂件」恢复常驻。");
    GtkWidget *al = gtk_label_new("左键点击");
    gtk_widget_set_halign(al, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), al, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->click, 1, r, 1, 1);
    g_signal_connect(ui->click, "changed", G_CALLBACK(on_cfg_changed), ui);

    gtk_notebook_append_page(GTK_NOTEBOOK(nb), page2, gtk_label_new("滚动与外观"));
    return nb;
}

static void on_dialog_response(GtkDialog *dlg, gint response, gpointer data) {
    (void)dlg; (void)response;
    CfgUi *ui = data;
    if (response == 1) on_cfg_reset(NULL, ui);
}

GtkWidget *panelviewdlg_show(GtkWindow *parent, PanelViewModel *pv,
                             void (*changed_cb)(void *), void *cb_data) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons("藏汉双历 · Panel 插件属性",
        parent, GTK_DIALOG_DESTROY_WITH_PARENT,
        "恢复默认", 1, "关闭", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 470, 540);
    GtkWidget *nb = panelviewdlg_build(pv, changed_cb, cb_data);
    CfgUi *ui = g_object_get_data(G_OBJECT(nb), "cfgui");
    g_object_set_data(G_OBJECT(dlg), "cfgui", ui);
    g_signal_connect(dlg, "response", G_CALLBACK(on_dialog_response), ui);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dlg))),
                       nb, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    return dlg;
}
