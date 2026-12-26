/* panelviewdlg.c —— Panel 插件属性页实现（见 panelviewdlg.h）
 *
 * 配置方式参照 xfce4-weather-plugin 的「显示标签列表 + scrollbox 上下替换」：
 *   · 页1「显示内容与顺序」：逐项勾选，↑/↓ 调整在滚动框里的先后次序；
 *   · 页2「滚动与外观」：行数、上下替换动画、停留间隔/速度、字号/字体/颜色、左键行为。
 */
#include "panelviewdlg.h"
#include "iconstyle.h"
#include "theme.h"
#include "version.h"
#include <string.h>

/* Panel 属性对话框的主题样式（与主界面/其它对话框同源），关闭时移除 */
static void on_dlg_destroy_css(GtkWidget *dlg, gpointer data) {
    (void)data;
    GtkCssProvider *p = g_object_get_data(G_OBJECT(dlg), "theme-css");
    if (!p) return;
    GdkScreen *scr = gtk_widget_get_screen(dlg);
    if (scr) gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(p));
    g_object_set_data(G_OBJECT(dlg), "theme-css", NULL);
}

static void apply_dialog_theme(GtkWidget *dlg) {
    const Theme *t = theme_by_id(theme_saved_id());
    if (!t || !dlg) return;
    GdkScreen *scr = gtk_widget_get_screen(dlg);
    if (!scr) scr = gdk_screen_get_default();
    if (!scr) return;
    /* 与主界面设置页同源：同样以 #sdroot 为根、调用 theme_make_dialog_css，
     * 否则对话框控件名不匹配，主题色不会生效。另给逐项小图标开关加选中态高亮。 */
    char *css = theme_make_dialog_css(t);
    GString *sb = g_string_new(css ? css : "");
    g_free(css);
    g_string_append(sb,
        "#sdroot button#pvitemicon { padding: 1px; border-radius: 5px; }\n"
        "#sdroot button#pvitemicon:checked { background: rgba(173,59,44,0.22);"
        " border-color: #ad3b2c; }\n");
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, sb->str, -1, NULL);
    g_string_free(sb, TRUE);
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_set_data_full(G_OBJECT(dlg), "theme-css", p, g_object_unref);
    g_signal_connect(dlg, "destroy", G_CALLBACK(on_dlg_destroy_css), NULL);
}

typedef struct {
    PanelViewModel *pv;
    void (*changed_cb)(void *);
    void *cb_data;
    GtkWidget *order_box;      /* 页1：按 order 排列的条目行容器 */
    GtkWidget *checks[PANELVIEW_ITEM_COUNT];
    GtkWidget *icon_checks[PANELVIEW_ITEM_COUNT]; /* 页1：逐项小图标开关 */
    GtkWidget *scroll, *always_scroll, *pause_hover, *animate, *show_icon;
    GtkWidget *interval, *step, *marquee_speed, *refresh, *font_size, *lines, *box_width;
    GtkWidget *font, *sep, *color_on, *color_btn, *click;
    gboolean lock;             /* 回填控件时屏蔽 changed/toggled 回调 */
} CfgUi;

static void rebuild_order_box(CfgUi *ui);

static void save_from_ui(CfgUi *ui) {
    /* 回填或构建途中不得把尚未创建的控件值写回配置：
     * 否则打开属性页时会将已保存设置误覆盖成初始值。 */
    if (ui->lock || !ui->scroll || !ui->lines || !ui->box_width) return;
    PanelViewCfg cfg = *panelview_get(ui->pv);
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++) {
        if (ui->checks[i])
            cfg.show[i] = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->checks[i])) ? 1 : 0;
        if (ui->icon_checks[i])
            cfg.item_icon[i] = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->icon_checks[i])) ? 1 : 0;
    }
    cfg.scroll = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->scroll)) ? 1 : 0;
    cfg.always_scroll = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->always_scroll)) ? 1 : 0;
    cfg.pause_hover = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->pause_hover)) ? 1 : 0;
    cfg.animate = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->animate)) ? 1 : 0;
    cfg.show_icon = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->show_icon)) ? 1 : 0;
    cfg.interval_ms = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->interval));
    cfg.step_px = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->step));
    cfg.marquee_speed = gtk_spin_button_get_value(GTK_SPIN_BUTTON(ui->marquee_speed));
    cfg.refresh_sec = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->refresh));
    cfg.font_size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->font_size));
    cfg.lines = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->lines));
    cfg.box_width = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->box_width));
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
    CfgUi *ui = data;
    if (ui->lock) return;
    save_from_ui(ui);
}

/* 逐项小图标开关的视觉反馈：关闭时灰显、开启时全亮 */
static void on_item_icon_toggle(GtkToggleButton *tb, gpointer data) {
    (void)data;
    GtkWidget *img = g_object_get_data(G_OBJECT(tb), "icon-image");
    if (img)
        gtk_widget_set_opacity(img,
            gtk_toggle_button_get_active(tb) ? 1.0 : 0.30);
}

static void on_group_toggle(GtkWidget *w, gpointer data) {
    CfgUi *ui = g_object_get_data(G_OBJECT(w), "cfgui");
    int g = GPOINTER_TO_INT(data) / 2;
    gboolean on = GPOINTER_TO_INT(data) % 2;
    for (int i = 0; i < PANELVIEW_ITEM_COUNT; i++)
        if (panelview_item_group(i) == g)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->checks[i]), on);
}

static void on_order_move(GtkWidget *w, gpointer data) {
    (void)w;
    CfgUi *ui = g_object_get_data(G_OBJECT(w), "cfgui");
    int item = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "item"));
    int delta = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "delta"));
    PanelViewCfg cfg = *panelview_get(ui->pv);
    if (panelview_cfg_move(&cfg, item, delta)) {
        panelview_set(ui->pv, &cfg);
        rebuild_order_box(ui);
        if (ui->changed_cb) ui->changed_cb(ui->cb_data);
    }
}

static void rebuild_order_box(CfgUi *ui) {
    /* 支持在 fill_ui 的 lock 内嵌套调用：保存并恢复原状态，避免提前解锁 */
    gboolean prev_lock = ui->lock;
    ui->lock = TRUE;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(ui->order_box));
    for (GList *l = ch; l; l = l->next)
        gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(ch);
    memset(ui->checks, 0, sizeof(ui->checks));
    memset(ui->icon_checks, 0, sizeof(ui->icon_checks));

    const PanelViewCfg *cfg = panelview_get(ui->pv);
    const char *gnames[3] = { "日期", "节日", "其他" };
    for (int k = 0; k < PANELVIEW_ITEM_COUNT; k++) {
        int i = cfg->order[k];
        if (i < 0 || i >= PANELVIEW_ITEM_COUNT) continue;
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *ck = gtk_check_button_new_with_label(panelview_item_name(i));
        gtk_widget_set_size_request(ck, 178, -1);
        const char *tip = panelview_item_tip(i);
        if (tip) gtk_widget_set_tooltip_text(ck, tip);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ck), cfg->show[i]);
        ui->checks[i] = ck;
        g_signal_connect(ck, "toggled", G_CALLBACK(on_cfg_changed), ui);
        gtk_box_pack_start(GTK_BOX(row), ck, FALSE, FALSE, 0);

        /* 红框列：该项在 Panel 上是否显示对应的圆形类别小图标 */
        GtkWidget *ic = gtk_toggle_button_new();
        gtk_widget_set_name(ic, "pvitemicon");
        /* 与 Panel 上真正绘制的徽记同源：见 panelview_item_iconkind() */
        GdkPixbuf *pb = iconstyle_pixbuf(
            (FestKind)panelview_item_iconkind(i), NULL, 14);
        GtkWidget *img = NULL;
        if (pb) {
            img = gtk_image_new_from_pixbuf(pb);
            gtk_container_add(GTK_CONTAINER(ic), img);
        }
        gtk_button_set_relief(GTK_BUTTON(ic), GTK_RELIEF_HALF);
        gtk_widget_set_size_request(ic, 28, 22);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ic), cfg->item_icon[i]);
        /* 关闭时图标灰显，开启时全亮，使逐项开关状态一眼可辨 */
        if (img) gtk_widget_set_opacity(img, cfg->item_icon[i] ? 1.0 : 0.30);
        g_object_set_data(G_OBJECT(ic), "icon-image", img);
        g_signal_connect(ic, "toggled", G_CALLBACK(on_item_icon_toggle), NULL);
        gchar *itip = g_strdup_printf(
            "在 Panel 上为「%s」显示类别小图标（总开关：上下替换与外观 → 显示类别小图标）%s%s",
            panelview_item_name(i), tip ? "\n" : "", tip ? tip : "");
        gtk_widget_set_tooltip_text(ic, itip);
        g_free(itip);
        ui->icon_checks[i] = ic;
        g_signal_connect(ic, "toggled", G_CALLBACK(on_item_icon_toggle), NULL);
        g_signal_connect(ic, "toggled", G_CALLBACK(on_cfg_changed), ui);
        gtk_box_pack_start(GTK_BOX(row), ic, FALSE, FALSE, 0);

        GtkWidget *gt = gtk_label_new(gnames[panelview_item_group(i)]);
        gtk_widget_set_name(gt, "qlabel");
        gtk_box_pack_start(GTK_BOX(row), gt, FALSE, FALSE, 4);

        for (int d = -1; d <= 1; d += 2) {
            GtkWidget *b = gtk_button_new_with_label(d < 0 ? "↑" : "↓");
            gtk_widget_set_size_request(b, 30, 22);
            g_object_set_data(G_OBJECT(b), "cfgui", ui);
            g_object_set_data(G_OBJECT(b), "item", GINT_TO_POINTER(i));
            g_object_set_data(G_OBJECT(b), "delta", GINT_TO_POINTER(d));
            g_signal_connect(b, "clicked", G_CALLBACK(on_order_move), NULL);
            gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(ui->order_box), row, FALSE, FALSE, 1);
    }
    gtk_widget_show_all(ui->order_box);
    ui->lock = prev_lock;
}

static void fill_ui(CfgUi *ui, const PanelViewCfg *def) {
    ui->lock = TRUE;
    rebuild_order_box(ui);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->scroll), def->scroll);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->always_scroll), def->always_scroll);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->pause_hover), def->pause_hover);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->animate), def->animate);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->interval), def->interval_ms);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->step), def->step_px);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->marquee_speed), def->marquee_speed);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->refresh), def->refresh_sec);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->font_size), def->font_size);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->lines), def->lines);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui->box_width), def->box_width);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->show_icon), def->show_icon);
    gtk_entry_set_text(GTK_ENTRY(ui->font), def->font);
    gtk_entry_set_text(GTK_ENTRY(ui->sep), def->sep);
    gtk_combo_box_set_active(GTK_COMBO_BOX(ui->click), def->click_action);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->color_on), def->color[0] != 0);
    if (def->color[0]) {
        GdkRGBA rgba;
        if (gdk_rgba_parse(&rgba, def->color))
            gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(ui->color_btn), &rgba);
    }
    ui->lock = FALSE;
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

static GtkWidget *make_spin_dbl(double lo, double hi, double val,
                                double step, int digits, const char *tip) {
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), digits);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), val);
    gtk_widget_set_tooltip_text(s, tip);
    return s;
}

GtkWidget *panelviewdlg_build(PanelViewModel *pv,
                              void (*changed_cb)(void *), void *cb_data) {
    panelview_reload_if_changed(pv);   /* 回填前同步磁盘最新值 */
    const PanelViewCfg *cfg = panelview_get(pv);
    CfgUi *ui = g_new0(CfgUi, 1);
    ui->pv = pv;
    ui->changed_cb = changed_cb;
    ui->cb_data = cb_data;

    GtkWidget *nb = gtk_notebook_new();
    g_object_set_data_full(G_OBJECT(nb), "cfgui", ui, g_free);

    /* ---- 页1：显示内容与滚动顺序（仿 xfce4-weather-plugin 的标签列表） ---- */
    GtkWidget *page1 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(page1), 10);
    GtkWidget *hint = gtk_label_new(
        "勾选要在 Panel 滚动框里显示的内容；圆形图标按钮逐项控制小图标显隐；↑/↓ 调整次序。");
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_widget_set_halign(hint, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(page1), hint, FALSE, FALSE, 0);

    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    for (int g = 0; g < 3; g++) {
        const char *gnames[3] = { "日期", "节日", "其他" };
        for (int on = 1; on >= 0; on--) {
            char lb[48];
            snprintf(lb, sizeof(lb), "%s%s", on ? "全选" : "清空", gnames[g]);
            GtkWidget *b = gtk_button_new_with_label(lb);
            g_object_set_data(G_OBJECT(b), "cfgui", ui);
            g_signal_connect_data(b, "clicked", G_CALLBACK(on_group_toggle),
                GINT_TO_POINTER(g * 2 + on), NULL, 0);
            gtk_box_pack_start(GTK_BOX(bar), b, FALSE, FALSE, 0);
        }
    }
    gtk_box_pack_start(GTK_BOX(page1), bar, FALSE, FALSE, 2);

    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    ui->order_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(sw), ui->order_box);
    gtk_box_pack_start(GTK_BOX(page1), sw, TRUE, TRUE, 0);

    GtkWidget *lbl = gtk_label_new(
        "节日类别总开关仍在「主界面 → 设置 → 显示与历法」；此处按条目勾选并排序。");
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(page1), lbl, FALSE, FALSE, 2);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), page1, gtk_label_new("显示内容与顺序"));

    /* ---- 页2：滚动框、字号、颜色与点击行为 ---- */
    GtkWidget *page2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(page2), 10);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_box_pack_start(GTK_BOX(page2), grid, FALSE, FALSE, 0);
    int r = 0;

    ui->scroll = gtk_check_button_new_with_label("上下替换显示（滚动框）");
    ui->always_scroll = gtk_check_button_new_with_label("内容较短时也轮换");
    ui->pause_hover = gtk_check_button_new_with_label("鼠标悬停时暂停");
    ui->animate = gtk_check_button_new_with_label("平滑上下替换动画");
    ui->show_icon = gtk_check_button_new_with_label("显示类别小图标（圆形徽记）");
    gtk_grid_attach(GTK_GRID(grid), ui->scroll, 0, r, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->always_scroll, 0, r + 1, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->pause_hover, 0, r + 2, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->animate, 0, r + 3, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->show_icon, 0, r + 4, 2, 1);
    r += 5;
    g_signal_connect(ui->scroll, "toggled", G_CALLBACK(on_cfg_changed), ui);
    g_signal_connect(ui->always_scroll, "toggled", G_CALLBACK(on_cfg_changed), ui);
    g_signal_connect(ui->pause_hover, "toggled", G_CALLBACK(on_cfg_changed), ui);
    g_signal_connect(ui->animate, "toggled", G_CALLBACK(on_cfg_changed), ui);
    g_signal_connect(ui->show_icon, "toggled", G_CALLBACK(on_cfg_changed), ui);

#define ADD_ROW(label, widget, tip) do { \
    GtkWidget *_l = gtk_label_new(label); \
    gtk_widget_set_halign(_l, GTK_ALIGN_START); \
    if ((tip) && (tip)[0]) gtk_widget_set_tooltip_text(widget, tip); \
    gtk_grid_attach(GTK_GRID(grid), _l, 0, r, 1, 1); \
    gtk_grid_attach(GTK_GRID(grid), widget, 1, r, 1, 1); \
    g_signal_connect(widget, "value-changed", G_CALLBACK(on_cfg_changed), ui); \
    r++; \
} while (0)

    ui->lines = make_spin(1, 3, cfg->lines, "滚动框里一次同时显示几条独立标签（类似天气插件的 scrollbox lines）");
    ADD_ROW("一次显示行数", ui->lines, "");
    ui->box_width = make_spin(0, 1200, cfg->box_width,
        "显示框长度(px)：0=按最长标签自动适配；20~1200=固定长度，超长内容在框内从右往左走马灯滚动");
    ADD_ROW("显示框长度 (px，0=自动)", ui->box_width, "");
    ui->interval = make_spin(30, 500, cfg->interval_ms, "每条标签停留约 间隔×50 毫秒（默认 60→3 秒，与天气插件一致）");
    ADD_ROW("显示时长 (ms×50)", ui->interval, "");
    ui->step = make_spin(1, 6, cfg->step_px, "上下替换动画的速度档位 1~6，越大切换越快");
    ADD_ROW("替换速度 (1~6)", ui->step, "");
    ui->marquee_speed = make_spin_dbl(0.1, 20.0, cfg->marquee_speed, 0.1, 1,
        "超长信息在固定显示框内从右向左走马灯的速度（每帧像素数 0.1~20，越小越慢，越大越快）；"
        "当显示项走马灯时，需完整滚动一轮才会切换到下一项");
    ADD_ROW("走马灯速度 (px/帧)", ui->marquee_speed, "");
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
    GtkWidget *sl = gtk_label_new("组件分隔符（tooltip）");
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
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(ui->click), "桌面浮窗");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(ui->click), "面板挂靠");
    gtk_combo_box_set_active(GTK_COMBO_BOX(ui->click), cfg->click_action);
    gtk_widget_set_tooltip_text(ui->click,
        "桌面浮窗＝常驻桌面，左键打开主界面；面板挂靠＝自动隐藏，左键弹出/收起浮窗。"
        "也可在面板插件右键菜单直接切换，两处与托盘菜单保持同步。");
    GtkWidget *al = gtk_label_new("浮窗显示方式");
    gtk_widget_set_halign(al, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), al, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), ui->click, 1, r, 1, 1);
    g_signal_connect(ui->click, "changed", G_CALLBACK(on_cfg_changed), ui);

    gtk_notebook_append_page(GTK_NOTEBOOK(nb), page2, gtk_label_new("上下替换与外观"));
    /* 统一回填已保存的配置：此前只靠创建控件时的初值，且页1勾选回调会在
     * 其余控件尚未创建时误触发 save_from_ui，把设置覆盖回初始状态。 */
    fill_ui(ui, cfg);
    return nb;
}

static void on_dialog_response(GtkDialog *dlg, gint response, gpointer data) {
    CfgUi *ui = data;
    if (response == 1) on_cfg_reset(NULL, ui);
    else gtk_widget_destroy(GTK_WIDGET(dlg));  /* 「关闭」与标题栏 X 真正关闭对话框 */
}

GtkWidget *panelviewdlg_show(GtkWindow *parent, PanelViewModel *pv,
                             void (*changed_cb)(void *), void *cb_data) {
    char *title = g_strdup_printf("藏汉双历 · 面板插件属性（%s）", LUNTIB_VERSION);
    GtkWidget *dlg = gtk_dialog_new_with_buttons(title,
        parent, GTK_DIALOG_DESTROY_WITH_PARENT,
        "恢复默认", 1, "关闭", GTK_RESPONSE_CLOSE, NULL);
    g_free(title);
    /* 与主界面设置页同用 sdroot 根名，theme_make_dialog_css 的配色才能匹配 */
    gtk_widget_set_name(dlg, "sdroot");
    gtk_window_set_default_size(GTK_WINDOW(dlg), 500, 560);
    GtkWidget *nb = panelviewdlg_build(pv, changed_cb, cb_data);
    CfgUi *ui = g_object_get_data(G_OBJECT(nb), "cfgui");
    g_object_set_data(G_OBJECT(dlg), "cfgui", ui);
    g_signal_connect(dlg, "response", G_CALLBACK(on_dialog_response), ui);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dlg))),
                       nb, TRUE, TRUE, 0);
    apply_dialog_theme(dlg);
    gtk_widget_show_all(dlg);
    return dlg;
}
