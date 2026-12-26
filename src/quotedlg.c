/* quotedlg.c —— 提示语管理对话框
 *
 * 布局：
 *   ┌──────────────────────────────────────────────────────┐
 *   │ 更新频率  每 [ 1 ] [分钟▾]   （秒 / 分钟 / 小时 / 天） │
 *   │ 提示语样式 字体 [______] 字号 [10] px  [ ] 斜体        │
 *   ├──────────────────┬───────────────────────────────────┤
 *   │ 语料组（复选）    │ 选中组的条目列表                   │
 *   │ ☑ 格言            │  · 勿以善小而不为…        [改][删] │
 *   │ ☑ 诗词            │  · 己所不欲…              [改][删] │
 *   │ ☐ 藏文            │                                   │
 *   │ [新建组][改名][删] │ [多行输入框 ..................]     │
 *   │                  │                    [添加]         │
 *   ├──────────────────┴───────────────────────────────────┤
 *   │ [预览] 点预览在浮窗展示  [编辑 JSON 文件][重新载入]      │
 *   │ 所有修改即时保存                          （状态文字）  │
 *   └──────────────────────────────────────────────────────┘
 *
 * 所有编辑操作直接改进内存模型（Quotes），每次改动后立即 quotes_save()
 * 落盘并通知宿主刷新浮窗 —— 不需要「保存」按钮也不会丢。
 *
 * 条目支持多行（在文本框里回车即可换行，例如一首完整的诗词）。
 * 高级用户可点「编辑 JSON 文件」用系统编辑器直接改 quotes.json，
 * 改完点「重新载入」或重新打开本窗口即可生效。
 */
#include "quotedlg.h"
#include "json.h"
#include "theme.h"
#include "export.h"
#include <string.h>

struct QuoteDlg {
    Quotes *q;
    void (*changed_cb)(void *);
    void *cb_data;

    GtkWidget *win;
    GtkWidget *unit_combo;    /* 更新单位：秒 / 分钟 / 小时 / 天 */
    GtkWidget *value_spin;    /* 更新数值：每 N 个时间单位换一条 */
    GtkWidget *font_entry;    /* 字体族，留空 = 默认 */
    GtkWidget *meta_font_entry; /* 出处/作者行字体族，留空 = 默认黑体 */
    GtkWidget *size_spin;     /* 字号（px），0 = 默认 */
    GtkWidget *italic_check;  /* 是否斜体 */
    GtkWidget *mode_combo;    /* 显示模式：随机 / 按顺序 */
    GtkWidget *cursor_label;  /* 顺序模式当前位置 */
    GtkWidget *cat_combo;     /* 当前选中组的类别 */
    GtkWidget *group_list;    /* GtkBox 装组行 */
    GtkWidget *item_title;    /* 右栏标题：当前组名 */
    GtkWidget *item_list;     /* GtkBox 装条目行 */
    GtkWidget *item_view;     /* 新条目输入（多行 GtkTextView） */
    GtkWidget *src_entry;     /* 新条目出处：作品 / 标题 / 典籍 */
    GtkWidget *aut_entry;     /* 新条目作者 */
    GtkWidget *preview;       /* 预览提示标签 */
    GtkWidget *preview_btn;   /* 底部「预览」按钮 */
    GtkWidget *status;        /* 底部小字提示 */
    void (*preview_cb)(const char *text, const QuotesStyle *style, void *data);
    QuoteDlgPreviewCb2 preview_cb2;
    void *preview_data;
    int sel_group;            /* 当前选中的组下标，-1 表示无 */
    gboolean lock;            /* 控件回填时屏蔽 changed 回调 */
    GtkCssProvider *css;      /* 当前主题的对话框样式，切主题时替换 */
    char theme[24];           /* 上次应用的主题 id */
};

static void rebuild_groups(QuoteDlg *d);
static void rebuild_items(QuoteDlg *d);
static void refresh_preview(QuoteDlg *d);
static void refresh_freq_controls(QuoteDlg *d);
static void refresh_style_controls(QuoteDlg *d);
static void refresh_mode_controls(QuoteDlg *d);
static void refresh_cat_controls(QuoteDlg *d);

void quotedlg_set_preview_cb(QuoteDlg *d,
                             void (*cb)(const char *text, const QuotesStyle *style, void *data),
                             void *data) {
    if (!d) return;
    d->preview_cb = cb;
    d->preview_cb2 = NULL;
    d->preview_data = data;
}

void quotedlg_set_preview_cb2(QuoteDlg *d, QuoteDlgPreviewCb2 cb, void *data) {
    if (!d) return;
    d->preview_cb2 = cb;
    d->preview_data = data;
}

/* 统一收尾：保存 + 通知 + 刷新预览与状态 */
static void commit(QuoteDlg *d, const char *msg) {
    quotes_save(d->q);
    refresh_preview(d);
    if (d->changed_cb) d->changed_cb(d->cb_data);
    if (d->status) {
        if (msg) gtk_label_set_text(GTK_LABEL(d->status), msg);
        else gtk_label_set_text(GTK_LABEL(d->status), "已保存");
    }
}

/* ---------- 频率 ---------- */

static const char *unit_label(QuotesUnit u) {
    switch (u) {
    case QUOTES_UNIT_SEC:  return "秒";
    case QUOTES_UNIT_MIN:  return "分钟";
    case QUOTES_UNIT_DAY:  return "天";
    case QUOTES_UNIT_HOUR:
    default:               return "小时";
    }
}

static void freq_desc(Quotes *q, char *buf, size_t n) {
    snprintf(buf, n, "每 %d %s", quotes_get_value(q), unit_label(quotes_get_unit(q)));
}

static void refresh_freq_controls(QuoteDlg *d) {
    if (!d || !d->unit_combo || !d->value_spin) return;
    gboolean old = d->lock;
    d->lock = TRUE;
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->unit_combo),
                             (int)quotes_get_unit(d->q));
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->value_spin),
                              quotes_get_value(d->q));
    d->lock = old;
    refresh_mode_controls(d);
}

/* ---------- 显示模式（随机 / 按顺序，顺序模式重启续播） ---------- */

static void refresh_mode_controls(QuoteDlg *d) {
    if (!d || !d->mode_combo) return;
    gboolean old = d->lock;
    d->lock = TRUE;
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->mode_combo),
                             quotes_get_mode(d->q) == QUOTES_MODE_ORDER ? 1 : 0);
    int n = 0;
    for (int gi = 0; gi < quotes_group_count(d->q); gi++)
        if (quotes_group_enabled(d->q, gi)) n += quotes_item_count(d->q, gi);
    int cur = quotes_get_cursor(d->q);
    char buf[80];
    if (n > 0) snprintf(buf, sizeof(buf), "顺序位置：%d / %d", (cur % n) + 1, n);
    else snprintf(buf, sizeof(buf), "顺序位置：—");
    if (d->cursor_label) gtk_label_set_text(GTK_LABEL(d->cursor_label), buf);
    d->lock = old;
}

static void on_mode_changed(GtkComboBox *c, gpointer data) {
    QuoteDlg *d = (QuoteDlg *)data;
    if (!d || d->lock) return;
    int idx = gtk_combo_box_get_active(c);
    quotes_set_mode(d->q, idx == 1 ? QUOTES_MODE_ORDER : QUOTES_MODE_RANDOM);
    refresh_mode_controls(d);
    commit(d, idx == 1 ? "已改为按顺序显示（重启后继续上次位置）" : "已改为随机显示");
}

static void on_cursor_reset(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    if (!d) return;
    quotes_set_cursor(d->q, 0);
    refresh_mode_controls(d);
    commit(d, "顺序显示已回到第一条");
}

/* ---------- 组类别 ---------- */

static void refresh_cat_controls(QuoteDlg *d) {
    if (!d || !d->cat_combo) return;
    gboolean old = d->lock;
    d->lock = TRUE;
    if (d->sel_group >= 0 && d->sel_group < quotes_group_count(d->q))
        gtk_combo_box_set_active(GTK_COMBO_BOX(d->cat_combo),
                                 (int)quotes_group_category(d->q, d->sel_group));
    d->lock = old;
}

static void on_cat_combo_changed(GtkComboBox *c, gpointer data) {
    QuoteDlg *d = (QuoteDlg *)data;
    if (!d || d->lock || d->sel_group < 0) return;
    int idx = gtk_combo_box_get_active(c);
    if (idx < 0 || idx >= QUOTES_CAT_COUNT) return;
    quotes_group_set_category(d->q, d->sel_group, (QuotesCategory)idx);
    rebuild_groups(d);
    rebuild_items(d);
    commit(d, "组类别已保存");
}

static void on_unit_changed(GtkComboBox *c, gpointer data) {
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->lock) return;
    int idx = gtk_combo_box_get_active(c);
    if (idx < 0) return;
    quotes_set_unit(d->q, (QuotesUnit)idx);
    char buf[64], msg[96];
    freq_desc(d->q, buf, sizeof(buf));
    snprintf(msg, sizeof(msg), "更新频率已改为：%s", buf);
    commit(d, msg);
}

static void on_value_changed(GtkSpinButton *s, gpointer data) {
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->lock) return;
    quotes_set_value(d->q, (int)gtk_spin_button_get_value(s));
    char buf[64], msg[96];
    freq_desc(d->q, buf, sizeof(buf));
    snprintf(msg, sizeof(msg), "更新频率已改为：%s", buf);
    commit(d, msg);
}

/* ---------- 样式 ---------- */

static void refresh_style_controls(QuoteDlg *d) {
    if (!d || !d->font_entry) return;
    gboolean old = d->lock;
    d->lock = TRUE;
    const QuotesStyle *st = quotes_get_style(d->q);
    gtk_entry_set_text(GTK_ENTRY(d->font_entry), st->font);
    if (d->meta_font_entry)
        gtk_entry_set_text(GTK_ENTRY(d->meta_font_entry), st->meta_font);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->size_spin), st->size);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->italic_check),
                                 st->italic ? TRUE : FALSE);
    d->lock = old;
}

/* 取当前控件值写入样式模型并保存 */
static void apply_style_from_controls(QuoteDlg *d, const char *msg) {
    QuotesStyle st;
    memset(&st, 0, sizeof(st));
    const char *f = gtk_entry_get_text(GTK_ENTRY(d->font_entry));
    snprintf(st.font, sizeof(st.font), "%s", f ? f : "");
    /* 去掉前后空白 */
    char *trim = g_strstrip(g_strdup(st.font));
    snprintf(st.font, sizeof(st.font), "%s", trim);
    g_free(trim);
    if (d->meta_font_entry) {
        const char *mf = gtk_entry_get_text(GTK_ENTRY(d->meta_font_entry));
        snprintf(st.meta_font, sizeof(st.meta_font), "%s", mf ? mf : "");
        char *mtrim = g_strstrip(g_strdup(st.meta_font));
        snprintf(st.meta_font, sizeof(st.meta_font), "%s", mtrim);
        g_free(mtrim);
    }
    st.size = (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(d->size_spin));
    st.italic = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->italic_check)) ? 1 : 0;
    quotes_set_style(d->q, &st);
    commit(d, msg);
}

static void on_font_changed(GtkEditable *e, gpointer data) {
    (void)e;
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->lock) return;
    apply_style_from_controls(d, "字体已保存");
}

static void on_size_changed(GtkSpinButton *s, gpointer data) {
    (void)s;
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->lock) return;
    apply_style_from_controls(d, "字号已保存");
}

static void on_italic_toggled(GtkToggleButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->lock) return;
    apply_style_from_controls(d, "斜体设置已保存");
}

static void on_style_reset(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    QuotesStyle st;
    memset(&st, 0, sizeof(st));
    quotes_set_style(d->q, &st);
    refresh_style_controls(d);
    commit(d, "已恢复默认样式");
}

/* ---------- 预览 ---------- */

/* 底部只写一行说明，真正的内容点「预览」后送到桌面浮窗上展示 */
static void refresh_preview(QuoteDlg *d) {
    if (!d->preview) return;
    if (d->preview_btn) {
        gboolean has = FALSE;
        for (int gi = 0; gi < quotes_group_count(d->q) && !has; gi++)
            if (quotes_group_enabled(d->q, gi) && quotes_item_count(d->q, gi) > 0)
                has = TRUE;
        gtk_widget_set_sensitive(d->preview_btn, has);
    }
    char fd[64];
    freq_desc(d->q, fd, sizeof(fd));
    gchar *t = g_strdup_printf("点「预览」把提示语显示到桌面浮窗（%s更新）", fd);
    gtk_label_set_text(GTK_LABEL(d->preview), t);
    g_free(t);
}

/* 把正文连同出处/作者送到浮窗预览；cb_data 由宿主注入 */
static void do_preview(QuoteDlg *d, const char *text,
                       const char *source, const char *author) {
    if (!d) return;
    if (!text || !text[0]) {
        if (d->status) gtk_label_set_text(GTK_LABEL(d->status), "没有可预览的提示语");
        return;
    }
    if (d->preview_cb2) {
        d->preview_cb2(text, source ? source : "", author ? author : "",
                       quotes_get_style(d->q), d->preview_data);
    } else if (d->preview_cb) {
        d->preview_cb(text, quotes_get_style(d->q), d->preview_data);
    }
    if (d->status) gtk_label_set_text(GTK_LABEL(d->status), "已在浮窗预览");
}

/* 底部「预览」：展示当前时段会被选中的那条（含作品/出处与作者，且不改变轮换游标） */
static void on_preview_pick(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    char *src = NULL, *aut = NULL;
    char *p = quotes_peek(d->q, &src, &aut);
    do_preview(d, p, src, aut);
    free(p); free(src); free(aut);
}

/* 条目行里的「预览」：展示指定条目（含作品/出处与作者） */
static void on_item_preview(GtkButton *b, gpointer data) {
    QuoteDlg *d = (QuoteDlg *)data;
    int ii = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "ii"));
    if (d->sel_group < 0) return;
    do_preview(d,
        quotes_item_get(d->q, d->sel_group, ii),
        quotes_item_source(d->q, d->sel_group, ii),
        quotes_item_author(d->q, d->sel_group, ii));
}

/* ---------- 多行文本框工具 ---------- */

static char *textview_get_text(GtkWidget *tv) {
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(b, &s, &e);
    return gtk_text_buffer_get_text(b, &s, &e, FALSE);
}

static void textview_set_text(GtkWidget *tv, const char *txt) {
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_set_text(b, txt ? txt : "", -1);
}

/* ---------- 左栏：组列表 ---------- */

static void on_group_check(GtkToggleButton *b, gpointer data) {
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->lock) return;
    int gi = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "gi"));
    quotes_group_set_enabled(d->q, gi, gtk_toggle_button_get_active(b));
    commit(d, "已切换组启用状态");
}

static void on_group_clicked(GtkButton *b, gpointer data) {
    QuoteDlg *d = (QuoteDlg *)data;
    int gi = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "gi"));
    if (gi < 0 || gi >= quotes_group_count(d->q)) return;
    if (d->sel_group == gi) return;
    d->sel_group = gi;
    rebuild_groups(d);
    rebuild_items(d);
}

/* 新建组 / 改名 / 删除组 —— 统一用一个小输入框弹窗 */
typedef enum { GR_OP_ADD, GR_OP_RENAME } GroupOp;

static void do_group_op(QuoteDlg *d, GroupOp op) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        op == GR_OP_ADD ? "新建组" : "改组名",
        GTK_WINDOW(d->win), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "取消", GTK_RESPONSE_CANCEL, "确定", GTK_RESPONSE_OK, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 300, -1);

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_pack_start(GTK_BOX(area), box, TRUE, TRUE, 0);

    GtkWidget *lab = gtk_label_new(op == GR_OP_ADD ? "组名（例如：格言、诗词、藏文）"
                                                   : "新的组名");
    gtk_label_set_xalign(GTK_LABEL(lab), 0.0);
    gtk_box_pack_start(GTK_BOX(box), lab, FALSE, FALSE, 0);

    GtkWidget *ent = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(ent), "组名");
    if (op == GR_OP_RENAME && d->sel_group >= 0) {
        gtk_entry_set_text(GTK_ENTRY(ent),
                           quotes_group_name(d->q, d->sel_group));
        gtk_editable_select_region(GTK_EDITABLE(ent), 0, -1);
    }
    gtk_box_pack_start(GTK_BOX(box), ent, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    gboolean ok = FALSE;
    char *new_name = NULL;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        const char *t = gtk_entry_get_text(GTK_ENTRY(ent));
        if (t && *t) new_name = g_strdup(t);
    }

    if (new_name) {
        if (op == GR_OP_ADD) {
            int idx = quotes_group_add(d->q, new_name);
            if (idx >= 0) {
                d->sel_group = idx;
                ok = TRUE;
                commit(d, "已新建组");
            } else {
                commit(d, "新建失败：组名为空或与已有组重名");
            }
        } else if (d->sel_group >= 0) {
            if (quotes_group_rename(d->q, d->sel_group, new_name)) {
                ok = TRUE;
                commit(d, "已改名");
            } else {
                commit(d, "改名失败：组名为空或与已有组重名");
            }
        }
        g_free(new_name);
    }
    gtk_widget_destroy(dlg);

    if (ok) {
        rebuild_groups(d);
        rebuild_items(d);
    }
}

static void on_group_add(GtkButton *b, gpointer data) {
    (void)b;
    do_group_op((QuoteDlg *)data, GR_OP_ADD);
}

static void on_group_rename(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->sel_group < 0) return;
    do_group_op(d, GR_OP_RENAME);
}

static void on_group_remove(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->sel_group < 0) return;
    int gi = d->sel_group;
    const char *name = quotes_group_name(d->q, gi);
    GtkWidget *dlg = gtk_message_dialog_new(GTK_WINDOW(d->win),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL,
        "删除「%s」整组（含其中所有条目）？", name);
    gtk_window_set_title(GTK_WINDOW(dlg), "删除组");
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        if (quotes_group_remove(d->q, gi)) {
            if (d->sel_group >= quotes_group_count(d->q))
                d->sel_group = quotes_group_count(d->q) - 1;
            commit(d, "已删除组");
            rebuild_groups(d);
            rebuild_items(d);
        } else {
            commit(d, "至少需要保留一个组，不能删");
        }
    }
    gtk_widget_destroy(dlg);
}

static void clear_box(GtkWidget *box) {
    GList *ch = gtk_container_get_children(GTK_CONTAINER(box));
    for (GList *i = ch; i; i = i->next) gtk_widget_destroy(GTK_WIDGET(i->data));
    g_list_free(ch);
}

static void rebuild_groups(QuoteDlg *d) {
    /* 选中的组已被删掉时修正下标 */
    int n = quotes_group_count(d->q);
    if (d->sel_group < 0 || d->sel_group >= n) d->sel_group = n > 0 ? 0 : -1;

    gboolean old_lock = d->lock;
    d->lock = TRUE;
    clear_box(d->group_list);
    for (int gi = 0; gi < n; gi++) {
        GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
        gtk_widget_set_name(line, "qline");

        /* 复选框只管启用/停用，不带文字 */
        GtkWidget *ck = gtk_check_button_new();
        gtk_widget_set_name(ck, "qcheck");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ck),
                                     quotes_group_enabled(d->q, gi));
        gtk_widget_set_tooltip_text(ck, "勾选后该组参与随机抽取");
        g_object_set_data(G_OBJECT(ck), "gi", GINT_TO_POINTER(gi));
        g_signal_connect(ck, "toggled", G_CALLBACK(on_group_check), d);
        gtk_box_pack_start(GTK_BOX(line), ck, FALSE, FALSE, 0);

        /* 组名按钮：点击选中该组，选中态加 on 类高亮 */
        GtkWidget *sel = gtk_button_new_with_label(quotes_group_name(d->q, gi));
        gtk_widget_set_name(sel, "qselect");
        /* 组名统一左对齐，配合右侧类别标签排成整齐两列 */
        {
            GtkWidget *slab = gtk_bin_get_child(GTK_BIN(sel));
            if (slab && GTK_IS_LABEL(slab)) {
                gtk_label_set_xalign(GTK_LABEL(slab), 0.0);
                gtk_label_set_ellipsize(GTK_LABEL(slab), PANGO_ELLIPSIZE_END);
            }
        }
        g_object_set_data(G_OBJECT(sel), "gi", GINT_TO_POINTER(gi));
        g_signal_connect(sel, "clicked", G_CALLBACK(on_group_clicked), d);
        if (gi == d->sel_group) {
            GtkStyleContext *sc = gtk_widget_get_style_context(sel);
            gtk_style_context_add_class(sc, "on");
        }
        gtk_box_pack_start(GTK_BOX(line), sel, TRUE, TRUE, 0);

        GtkWidget *cl = gtk_label_new(
            quotes_category_name(quotes_group_category(d->q, gi)));
        gtk_widget_set_name(cl, "qstatus");
        gtk_box_pack_start(GTK_BOX(line), cl, FALSE, FALSE, 2);

        gtk_box_pack_start(GTK_BOX(d->group_list), line, FALSE, FALSE, 0);
        gtk_widget_show_all(line);
    }
    d->lock = old_lock;
    refresh_cat_controls(d);
}

/* ---------- 右栏：条目列表 ---------- */

static void on_item_edit_open(GtkButton *b, gpointer data) {
    QuoteDlg *d = (QuoteDlg *)data;
    int ii = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "ii"));
    if (d->sel_group < 0) return;
    const char *cur = quotes_item_get(d->q, d->sel_group, ii);
    const char *csrc = quotes_item_source(d->q, d->sel_group, ii);
    const char *caut = quotes_item_author(d->q, d->sel_group, ii);
    QuotesCategory cat = quotes_group_category(d->q, d->sel_group);
    const char *src_label = (cat == QUOTES_CAT_POEM) ? "标题" :
                            (cat == QUOTES_CAT_GATHA) ? "典籍" : "作品";

    GtkWidget *dlg = gtk_dialog_new_with_buttons("编辑条目（正文 / 出处 / 作者）",
        GTK_WINDOW(d->win),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "取消", GTK_RESPONSE_CANCEL, "确定", GTK_RESPONSE_OK, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 460, 300);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_pack_start(GTK_BOX(area), box, TRUE, TRUE, 0);

    GtkWidget *hint = gtk_label_new("回车换行，可写整首诗词；「确定」即保存");
    gtk_widget_set_name(hint, "qlabel");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0);
    gtk_box_pack_start(GTK_BOX(box), hint, FALSE, FALSE, 0);

    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(sw, -1, 100);
    GtkWidget *tv = gtk_text_view_new();
    gtk_widget_set_name(tv, "qtext");
    gtk_widget_set_name(sw, "qtvsw");
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 4);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 4);
    textview_set_text(tv, cur);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);

    GtkWidget *mrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *sl = gtk_label_new(src_label);
    gtk_widget_set_name(sl, "qlabel");
    gtk_box_pack_start(GTK_BOX(mrow), sl, FALSE, FALSE, 0);
    GtkWidget *se = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(se), csrc ? csrc : "");
    gtk_entry_set_placeholder_text(GTK_ENTRY(se), "作品 / 标题 / 典籍（可留空）");
    gtk_box_pack_start(GTK_BOX(mrow), se, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), mrow, FALSE, FALSE, 0);

    GtkWidget *arow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *al = gtk_label_new("作者");
    gtk_widget_set_name(al, "qlabel");
    gtk_box_pack_start(GTK_BOX(arow), al, FALSE, FALSE, 0);
    GtkWidget *ae = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(ae), caut ? caut : "");
    gtk_entry_set_placeholder_text(GTK_ENTRY(ae), "作者（可留空）");
    gtk_box_pack_start(GTK_BOX(arow), ae, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), arow, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        char *txt = textview_get_text(tv);
        if (quotes_item_set_full(d->q, d->sel_group, ii, txt,
                                 gtk_entry_get_text(GTK_ENTRY(se)),
                                 gtk_entry_get_text(GTK_ENTRY(ae)))) {
            commit(d, "已修改");
        }
        g_free(txt);
    }
    gtk_widget_destroy(dlg);
    rebuild_items(d);
}

static void on_item_remove(GtkButton *b, gpointer data) {
    QuoteDlg *d = (QuoteDlg *)data;
    int ii = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "ii"));
    if (d->sel_group < 0) return;
    if (quotes_item_remove(d->q, d->sel_group, ii)) {
        commit(d, "已删除条目");
        rebuild_items(d);
    }
}

static void on_item_add(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->sel_group < 0 || !d->item_view) return;
    char *t = textview_get_text(d->item_view);
    if (t && *t) {
        const char *src = d->src_entry ? gtk_entry_get_text(GTK_ENTRY(d->src_entry)) : "";
        const char *aut = d->aut_entry ? gtk_entry_get_text(GTK_ENTRY(d->aut_entry)) : "";
        if (quotes_item_add_full(d->q, d->sel_group, t, src, aut) >= 0) {
            textview_set_text(d->item_view, "");
            if (d->src_entry) gtk_entry_set_text(GTK_ENTRY(d->src_entry), "");
            if (d->aut_entry) gtk_entry_set_text(GTK_ENTRY(d->aut_entry), "");
            commit(d, "已添加条目");
            rebuild_items(d);
            refresh_mode_controls(d);
        } else {
            commit(d, "添加失败：内容为空白");
        }
    }
    g_free(t);
}

/* ---------- 文本导入 ---------- */

/* 选择纯文本文件，把内容填进导入文本框（不关闭上层弹窗） */
static void on_pick_text_file(GtkButton *b, gpointer data) {
    GtkWidget *tv = (GtkWidget *)data;
    GtkWidget *top = gtk_widget_get_toplevel(tv);
    GtkWidget *fc = gtk_file_chooser_dialog_new("选择提示语文本文件",
        GTK_WINDOW(top), GTK_FILE_CHOOSER_ACTION_OPEN,
        "取消", GTK_RESPONSE_CANCEL, "打开", GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, "文本文件 (*.txt)");
    gtk_file_filter_add_pattern(ff, "*.txt");
    gtk_file_filter_add_pattern(ff, "*.text");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    GtkFileFilter *fall = gtk_file_filter_new();
    gtk_file_filter_set_name(fall, "所有文件");
    gtk_file_filter_add_pattern(fall, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), fall);

    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        char *txt = NULL;
        if (path && g_file_get_contents(path, &txt, NULL, NULL)) {
            textview_set_text(tv, txt);
        }
        g_free(txt);
        g_free(path);
    }
    gtk_widget_destroy(fc);
    (void)b;
}

/* 弹出文本框让用户粘贴/输入批量文本，条目间用独立一行 "---" 分隔。
 * 也支持读取一个 .txt 文件：选文件后内容直接填进文本框，可再编辑后确认。 */
static void on_import_text(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    if (d->sel_group < 0 || d->sel_group >= quotes_group_count(d->q)) {
        if (d->status)
            gtk_label_set_text(GTK_LABEL(d->status), "请先选择要导入到哪个组");
        return;
    }
    const char *gname = quotes_group_name(d->q, d->sel_group);

    GtkWidget *dlg = gtk_dialog_new_with_buttons("导入提示语文本",
        GTK_WINDOW(d->win),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "取消", GTK_RESPONSE_CANCEL, "导入", GTK_RESPONSE_OK, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 560, 420);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_pack_start(GTK_BOX(area), box, TRUE, TRUE, 0);

    char hint[512];
    snprintf(hint, sizeof(hint),
        "导入到组「%s」：条目间用单独一行 --- 分隔。每条可另起一行写 "
        "「作品/标题/典籍：…」「作者：…」，或末行落款「—— 作者《作品》」；"
        "其余行保留为正文（适合整首诗词、佛语偈颂）。\n"
        "例：\n春有百花秋有月，夏有凉风冬有雪\n《颂平常心是道》\n作者：无门慧开",
        gname);
    GtkWidget *hl = gtk_label_new(hint);
    gtk_widget_set_name(hl, "qlabel");
    gtk_label_set_xalign(GTK_LABEL(hl), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(hl), TRUE);
    gtk_box_pack_start(GTK_BOX(box), hl, FALSE, FALSE, 0);

    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_name(sw, "qtvsw");
    GtkWidget *tv = gtk_text_view_new();
    gtk_widget_set_name(tv, "qtext");
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 4);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 4);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *bfile = gtk_button_new_with_label("从文件读取…");
    gtk_widget_set_name(bfile, "mini");
    gtk_widget_set_tooltip_text(bfile, "读取一个纯文本文件，内容填入上面的文本框");
    gtk_box_pack_start(GTK_BOX(row), bfile, FALSE, FALSE, 0);
    GtkWidget *filehint = gtk_label_new("也可直接在上框粘贴文本");
    gtk_widget_set_name(filehint, "qlabel");
    gtk_label_set_xalign(GTK_LABEL(filehint), 0.0);
    gtk_box_pack_start(GTK_BOX(row), filehint, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);

    /* 「从文件读取」不关闭当前弹窗，只把文件内容填进文本框 */
    g_signal_connect(bfile, "clicked", G_CALLBACK(on_pick_text_file), tv);

    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        char *txt = textview_get_text(tv);
        int added = quotes_import_text(d->q, d->sel_group, txt ? txt : "");
        g_free(txt);
        if (added > 0) {
            char msg[96];
            snprintf(msg, sizeof(msg), "已导入 %d 条到「%s」", added, gname);
            commit(d, msg);
            rebuild_items(d);
        } else if (added == 0) {
            if (d->status)
                gtk_label_set_text(GTK_LABEL(d->status), "没有可导入的内容");
        } else {
            if (d->status)
                gtk_label_set_text(GTK_LABEL(d->status), "导入失败：参数无效");
        }
    }
    gtk_widget_destroy(dlg);
}

/* ---------- 导出（整体 / 当前组 / 按类型） ---------- */
static void on_combo_sensitive(GtkComboBox *combo, gpointer data) {
    gtk_widget_set_sensitive(GTK_WIDGET(data),
                             gtk_combo_box_get_active(combo) == 2);
}

static void on_export_quotes(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    GtkWidget *dlg = gtk_dialog_new_with_buttons("导出提示语",
        GTK_WINDOW(d->win), GTK_DIALOG_MODAL,
        "取消", GTK_RESPONSE_CANCEL, "导出…", GTK_RESPONSE_OK, NULL);
    gtk_widget_set_name(dlg, "sdroot");
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 14);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dlg))), box);

    GtkWidget *sc = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(sc), "整体导出（全部组）");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(sc), "仅导出当前组");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(sc), "按类型导出");
    gtk_combo_box_set_active(GTK_COMBO_BOX(sc), 0);
    GtkWidget *cat = gtk_combo_box_text_new();
    for (int i = 0; i < QUOTES_CAT_COUNT; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cat), quotes_category_name(i));
    gtk_combo_box_set_active(GTK_COMBO_BOX(cat), 0);
    GtkWidget *fmt = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fmt), "Markdown (.md)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fmt), "JSON (.json)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fmt), "纯文本 (.txt)");
    gtk_combo_box_set_active(GTK_COMBO_BOX(fmt), 0);

    GtkWidget *r1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *l1 = gtk_label_new("导出范围");
    gtk_box_pack_start(GTK_BOX(r1), l1, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(r1), sc, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), r1, FALSE, FALSE, 0);

    GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *l2 = gtk_label_new("提示语类型");
    gtk_box_pack_start(GTK_BOX(r2), l2, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(r2), cat, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), r2, FALSE, FALSE, 0);
    gtk_widget_set_sensitive(r2, FALSE);

    GtkWidget *r3 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *l3 = gtk_label_new("文件格式");
    gtk_box_pack_start(GTK_BOX(r3), l3, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(r3), fmt, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), r3, FALSE, FALSE, 0);

    g_signal_connect(sc, "changed", G_CALLBACK(on_combo_sensitive), cat);
    gtk_widget_show_all(dlg);
    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    int scope_i = gtk_combo_box_get_active(GTK_COMBO_BOX(sc));
    int cat_i = gtk_combo_box_get_active(GTK_COMBO_BOX(cat));
    int fmt_i = gtk_combo_box_get_active(GTK_COMBO_BOX(fmt));
    gtk_widget_destroy(dlg);
    if (resp != GTK_RESPONSE_OK) return;

    static const char *exts[] = {"md", "json", "txt"};
    char *stamp = export_date_stamp();
    char *def = g_strdup_printf("luntib-quotes-%s.%s",
                                stamp ? stamp : "export", exts[CLAMP(fmt_i, 0, 2)]);
    char *path = export_choose_path(GTK_WINDOW(d->win), "保存导出的提示语", def);
    g_free(def); g_free(stamp);
    if (!path) return;
    QuotesExportScope scope = scope_i == 1 ? QUOTES_EXPORT_GROUP
                            : scope_i == 2 ? QUOTES_EXPORT_CATEGORY
                                           : QUOTES_EXPORT_ALL;
    char *content = quotes_export(d->q, scope, d->sel_group,
                                  (QuotesCategory)CLAMP(cat_i, 0, QUOTES_CAT_COUNT - 1),
                                  (QuotesExportFormat)CLAMP(fmt_i, 0, 2));
    if (export_write_file(path, content, d->win) && d->status) {
        char msg[256];
        snprintf(msg, sizeof(msg), "已导出提示语到：%s", path);
        gtk_label_set_text(GTK_LABEL(d->status), msg);
    }
    g_free(content);
    g_free(path);
}

static void rebuild_items(QuoteDlg *d) {
    clear_box(d->item_list);
    if (d->sel_group < 0 || d->sel_group >= quotes_group_count(d->q)) {
        gtk_label_set_text(GTK_LABEL(d->item_title), "（请选择左侧的组）");
        return;
    }
    char buf[160];
    snprintf(buf, sizeof(buf), "%s（共 %d 条）",
             quotes_group_name(d->q, d->sel_group),
             quotes_item_count(d->q, d->sel_group));
    gtk_label_set_text(GTK_LABEL(d->item_title), buf);

    int n = quotes_item_count(d->q, d->sel_group);
    if (n == 0) {
        GtkWidget *empty = gtk_label_new("这一组还没有条目，在下方输入框里添加");
        gtk_widget_set_name(empty, "qempty");
        gtk_label_set_xalign(GTK_LABEL(empty), 0.0);
        gtk_box_pack_start(GTK_BOX(d->item_list), empty, FALSE, FALSE, 4);
        gtk_widget_show(empty);
        return;
    }
    for (int ii = 0; ii < n; ii++) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_widget_set_name(row, "qrow");

        /* 行号单独成列：右对齐等宽，多行条目时只对齐首行，不污染正文 */
        char numbuf[24];
        snprintf(numbuf, sizeof(numbuf), "%d.", ii + 1);
        GtkWidget *num = gtk_label_new(numbuf);
        gtk_widget_set_name(num, "qnum");
        gtk_label_set_xalign(GTK_LABEL(num), 1.0);
        gtk_widget_set_valign(num, GTK_ALIGN_START);
        gtk_box_pack_start(GTK_BOX(row), num, FALSE, FALSE, 2);

        const char *src = quotes_item_source(d->q, d->sel_group, ii);
        const char *aut = quotes_item_author(d->q, d->sel_group, ii);
        gchar *meta = NULL;
        if (src && src[0] && aut && aut[0])
            meta = g_strdup_printf("《%s》 · %s", src, aut);
        else if (src && src[0])
            meta = g_strdup_printf("《%s》", src);
        else if (aut && aut[0])
            meta = g_strdup(aut);
        const char *body = quotes_item_get(d->q, d->sel_group, ii);
        gchar *disp = meta ? g_strdup_printf("%s\n%s", body, meta) : g_strdup(body);
        g_free(meta);
        GtkWidget *lab = gtk_label_new(disp);
        g_free(disp);
        gtk_widget_set_name(lab, "qitem");
        gtk_label_set_xalign(GTK_LABEL(lab), 0.0);
        gtk_label_set_line_wrap(GTK_LABEL(lab), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(lab), 40);
        gtk_label_set_selectable(GTK_LABEL(lab), FALSE);
        gtk_widget_set_valign(lab, GTK_ALIGN_START);
        gtk_box_pack_start(GTK_BOX(row), lab, TRUE, TRUE, 0);

        /* pack_end 从右往左排：先塞「删」，再塞「改」，最终自左向右
         * 就是「改 · 删」—— 右侧是破坏性操作，符合习惯。 */
        GtkWidget *bd = gtk_button_new_with_label("删");
        gtk_widget_set_name(bd, "mini_danger");
        gtk_widget_set_valign(bd, GTK_ALIGN_START);
        g_object_set_data(G_OBJECT(bd), "ii", GINT_TO_POINTER(ii));
        g_signal_connect(bd, "clicked", G_CALLBACK(on_item_remove), d);
        gtk_box_pack_end(GTK_BOX(row), bd, FALSE, FALSE, 0);

        GtkWidget *be = gtk_button_new_with_label("改");
        gtk_widget_set_name(be, "mini");
        gtk_widget_set_valign(be, GTK_ALIGN_START);
        g_object_set_data(G_OBJECT(be), "ii", GINT_TO_POINTER(ii));
        g_signal_connect(be, "clicked", G_CALLBACK(on_item_edit_open), d);
        gtk_box_pack_end(GTK_BOX(row), be, FALSE, FALSE, 0);

        GtkWidget *bp = gtk_button_new_with_label("预览");
        gtk_widget_set_name(bp, "mini");
        gtk_widget_set_valign(bp, GTK_ALIGN_START);
        gtk_widget_set_tooltip_text(bp, "在桌面浮窗上预览这一条");
        g_object_set_data(G_OBJECT(bp), "ii", GINT_TO_POINTER(ii));
        g_signal_connect(bp, "clicked", G_CALLBACK(on_item_preview), d);
        gtk_box_pack_end(GTK_BOX(row), bp, FALSE, FALSE, 0);

        gtk_box_pack_start(GTK_BOX(d->item_list), row, FALSE, FALSE, 0);
        gtk_widget_show_all(row);
    }
}

/* ---------- 直接编辑 JSON 文件 ---------- */

static void on_open_json(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    quotes_save(d->q);   /* 先把当前模型落盘，避免编辑器里看到旧内容 */

    const char *path = quotes_path(d->q);
    if (!path || !path[0]) return;
    char *qpath = g_shell_quote(path);
    char *cmd = g_strdup_printf("xdg-open %s", qpath);
    GError *err = NULL;
    if (!g_spawn_command_line_async(cmd, &err)) {
        if (err) g_error_free(err);
        if (d->status)
            gtk_label_set_text(GTK_LABEL(d->status), "打开失败：请手动编辑 quotes.json");
    } else if (d->status) {
        gtk_label_set_text(GTK_LABEL(d->status),
            "已用默认程序打开 quotes.json；改完请点「重新载入」");
    }
    g_free(cmd);
    g_free(qpath);
}

static void on_reload_json(GtkButton *b, gpointer data) {
    (void)b;
    QuoteDlg *d = (QuoteDlg *)data;
    quotes_reload(d->q);
    /* 组数可能变了，修正选中下标，再整体回填 */
    if (d->sel_group >= quotes_group_count(d->q))
        d->sel_group = quotes_group_count(d->q) - 1;
    if (d->sel_group < 0 && quotes_group_count(d->q) > 0) d->sel_group = 0;
    refresh_freq_controls(d);
    refresh_style_controls(d);
    rebuild_groups(d);
    rebuild_items(d);
    refresh_preview(d);
    if (d->changed_cb) d->changed_cb(d->cb_data);
    if (d->status)
        gtk_label_set_text(GTK_LABEL(d->status), "已从 quotes.json 重新载入");
}

/* ---------- 创建 ---------- */

static void apply_css(QuoteDlg *d, const Theme *t) {
    if (!d || !t) return;
    GdkScreen *scr = d->win ? gtk_widget_get_screen(d->win) : gdk_screen_get_default();
    if (d->css) {
        if (scr) gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(d->css));
        g_object_unref(d->css);
        d->css = NULL;
    }
    char *text = theme_make_dialog_css(t);
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, text, -1, NULL);
    g_free(text);
    if (scr)
        gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(css),
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    d->css = css;
    snprintf(d->theme, sizeof(d->theme), "%s", t->id);
}

void quotedlg_refresh_theme(QuoteDlg *d, const char *id) {
    if (!d) return;
    const Theme *t = theme_by_id(id ? id : theme_saved_id());
    if (strcmp(d->theme, t->id) == 0 && d->css) return;
    apply_css(d, t);
}

static gboolean on_win_delete(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e; (void)data;
    gtk_widget_hide(w);
    return TRUE;
}

QuoteDlg *quotedlg_create(Quotes *q, void (*changed_cb)(void *), void *cb_data) {
    QuoteDlg *d = g_new0(QuoteDlg, 1);
    d->q = q;
    d->changed_cb = changed_cb;
    d->cb_data = cb_data;
    d->sel_group = quotes_group_count(q) > 0 ? 0 : -1;

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    d->win = win;
    apply_css(d, theme_by_id(theme_saved_id()));
    gtk_window_set_title(GTK_WINDOW(win), "提示语管理");
    gtk_window_set_default_size(GTK_WINDOW(win), 760, 580);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
    gtk_window_set_icon_name(GTK_WINDOW(win), "luntib");
    g_signal_connect(win, "delete-event", G_CALLBACK(on_win_delete), d);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "qdroot");
    gtk_container_add(GTK_CONTAINER(win), root);

    /* ---- 设置区：频率 + 样式 ---- */
    GtkWidget *cfg = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(cfg), 12);

    /* 第一行：更新频率 —— 每 [数值] [单位] */
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *fl = gtk_label_new("更新频率");
    gtk_widget_set_name(fl, "qhead");
    gtk_box_pack_start(GTK_BOX(top), fl, FALSE, FALSE, 0);

    GtkWidget *every = gtk_label_new("每");
    gtk_widget_set_name(every, "qlabel");
    gtk_box_pack_start(GTK_BOX(top), every, FALSE, FALSE, 4);

    d->value_spin = gtk_spin_button_new_with_range(1, 999, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->value_spin), quotes_get_value(q));
    gtk_entry_set_width_chars(GTK_ENTRY(d->value_spin), 3);
    gtk_widget_set_tooltip_text(d->value_spin, "每隔多少个时间单位换一条提示语");
    gtk_box_pack_start(GTK_BOX(top), d->value_spin, FALSE, FALSE, 0);

    d->unit_combo = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->unit_combo), "秒");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->unit_combo), "分钟");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->unit_combo), "小时");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->unit_combo), "天");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->unit_combo), (int)quotes_get_unit(q));
    gtk_widget_set_tooltip_text(d->unit_combo, "更新周期单位：秒 / 分钟 / 小时 / 天");
    g_signal_connect(d->value_spin, "value-changed", G_CALLBACK(on_value_changed), d);
    g_signal_connect(d->unit_combo, "changed", G_CALLBACK(on_unit_changed), d);
    gtk_box_pack_start(GTK_BOX(top), d->unit_combo, FALSE, FALSE, 0);

    GtkWidget *fhint = gtk_label_new("换一条提示语（例如：每 5 分钟、每 1 小时、每 1 天）");
    gtk_widget_set_name(fhint, "qlabel");
    gtk_box_pack_start(GTK_BOX(top), fhint, FALSE, FALSE, 10);
    gtk_box_pack_start(GTK_BOX(cfg), top, FALSE, FALSE, 0);

    /* 第二行：提示语样式 —— 字体 / 字号 / 斜体 */
    GtkWidget *srow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *sl = gtk_label_new("提示语样式");
    gtk_widget_set_name(sl, "qhead");
    gtk_box_pack_start(GTK_BOX(srow), sl, FALSE, FALSE, 0);

    GtkWidget *fontl = gtk_label_new("字体");
    gtk_widget_set_name(fontl, "qlabel");
    gtk_box_pack_start(GTK_BOX(srow), fontl, FALSE, FALSE, 4);

    d->font_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->font_entry),
                                   "留空 = 默认字体");
    gtk_entry_set_width_chars(GTK_ENTRY(d->font_entry), 22);
    gtk_widget_set_tooltip_text(d->font_entry,
        "字体族名称，例如 Noto Serif CJK SC、Noto Sans CJK SC、KaiTi、serif；留空用默认");
    g_signal_connect(d->font_entry, "changed", G_CALLBACK(on_font_changed), d);
    gtk_box_pack_start(GTK_BOX(srow), d->font_entry, FALSE, FALSE, 0);

    GtkWidget *sizel = gtk_label_new("字号");
    gtk_widget_set_name(sizel, "qlabel");
    gtk_box_pack_start(GTK_BOX(srow), sizel, FALSE, FALSE, 4);

    d->size_spin = gtk_spin_button_new_with_range(0, 48, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->size_spin),
                              quotes_get_style(q)->size);
    gtk_entry_set_width_chars(GTK_ENTRY(d->size_spin), 3);
    gtk_widget_set_tooltip_text(d->size_spin, "字号（像素）；0 = 默认 10.5px");
    g_signal_connect(d->size_spin, "value-changed", G_CALLBACK(on_size_changed), d);
    gtk_box_pack_start(GTK_BOX(srow), d->size_spin, FALSE, FALSE, 0);

    GtkWidget *pxl = gtk_label_new("px（0 = 默认）");
    gtk_widget_set_name(pxl, "qlabel");
    gtk_box_pack_start(GTK_BOX(srow), pxl, FALSE, FALSE, 0);

    d->italic_check = gtk_check_button_new_with_label("斜体");
    gtk_widget_set_name(d->italic_check, "qitalic");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->italic_check),
                                 quotes_get_style(q)->italic ? TRUE : FALSE);
    g_signal_connect(d->italic_check, "toggled", G_CALLBACK(on_italic_toggled), d);
    gtk_box_pack_start(GTK_BOX(srow), d->italic_check, FALSE, FALSE, 6);

    GtkWidget *breset = gtk_button_new_with_label("恢复默认");
    gtk_widget_set_name(breset, "mini");
    g_signal_connect(breset, "clicked", G_CALLBACK(on_style_reset), d);
    gtk_box_pack_start(GTK_BOX(srow), breset, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(cfg), srow, FALSE, FALSE, 0);

    /* 出处/作者行字体：与正文分开，默认黑体（Noto Sans CJK SC） */
    GtkWidget *mrow2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *ml3 = gtk_label_new("出处 / 作者行");
    gtk_widget_set_name(ml3, "qhead");
    gtk_box_pack_start(GTK_BOX(mrow2), ml3, FALSE, FALSE, 0);
    GtkWidget *mf_l = gtk_label_new("字体");
    gtk_widget_set_name(mf_l, "qlabel");
    gtk_box_pack_start(GTK_BOX(mrow2), mf_l, FALSE, FALSE, 4);
    d->meta_font_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->meta_font_entry),
                                   "留空 = 默认黑体（Noto Sans CJK SC）");
    gtk_entry_set_width_chars(GTK_ENTRY(d->meta_font_entry), 22);
    gtk_widget_set_tooltip_text(d->meta_font_entry,
        "作品/出处与「—— 作者」两行独立使用的字体；留空用黑体 Noto Sans CJK SC");
    g_signal_connect(d->meta_font_entry, "changed", G_CALLBACK(on_font_changed), d);
    gtk_box_pack_start(GTK_BOX(mrow2), d->meta_font_entry, FALSE, FALSE, 0);
    GtkWidget *mnote = gtk_label_new("（作品/出处 与 —— 作者 分两行显示）");
    gtk_widget_set_name(mnote, "qlabel");
    gtk_box_pack_start(GTK_BOX(mrow2), mnote, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(cfg), mrow2, FALSE, FALSE, 0);

    /* 第三行：显示模式 —— 随机 / 按顺序（顺序模式跨重启续播） */
    GtkWidget *mrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *ml2 = gtk_label_new("显示模式");
    gtk_widget_set_name(ml2, "qhead");
    gtk_box_pack_start(GTK_BOX(mrow), ml2, FALSE, FALSE, 0);
    d->mode_combo = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->mode_combo), "随机显示");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->mode_combo), "按顺序显示（重启续播）");
    gtk_widget_set_tooltip_text(d->mode_combo,
        "按顺序显示时每隔一个周期推进一条，并记住位置，下次启动从上次继续");
    g_signal_connect(d->mode_combo, "changed", G_CALLBACK(on_mode_changed), d);
    gtk_box_pack_start(GTK_BOX(mrow), d->mode_combo, FALSE, FALSE, 0);
    d->cursor_label = gtk_label_new("");
    gtk_widget_set_name(d->cursor_label, "qlabel");
    gtk_box_pack_start(GTK_BOX(mrow), d->cursor_label, FALSE, FALSE, 6);
    GtkWidget *bcurst = gtk_button_new_with_label("从头开始");
    gtk_widget_set_name(bcurst, "mini");
    g_signal_connect(bcurst, "clicked", G_CALLBACK(on_cursor_reset), d);
    gtk_box_pack_start(GTK_BOX(mrow), bcurst, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(cfg), mrow, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(root), cfg, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),
                       FALSE, FALSE, 0);

    /* ---- 主体：左组 / 右条目 ---- */
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(body), 8);
    gtk_box_pack_start(GTK_BOX(root), body, TRUE, TRUE, 0);

    /* 左栏 */
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(left, "qdcol");
    gtk_widget_set_size_request(left, 220, -1);
    gtk_box_pack_start(GTK_BOX(body), left, FALSE, FALSE, 0);

    GtkWidget *lh = gtk_label_new("语料组");
    gtk_widget_set_name(lh, "qhead");
    gtk_label_set_xalign(GTK_LABEL(lh), 0.5);
    gtk_box_pack_start(GTK_BOX(left), lh, FALSE, FALSE, 0);

    GtkWidget *lsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(lsw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *glist = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    d->group_list = glist;
    gtk_container_add(GTK_CONTAINER(lsw), glist);
    gtk_box_pack_start(GTK_BOX(left), lsw, TRUE, TRUE, 0);

    GtkWidget *gb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *badd = gtk_button_new_with_label("新建组");
    gtk_widget_set_name(badd, "mini");
    g_signal_connect(badd, "clicked", G_CALLBACK(on_group_add), d);
    gtk_box_pack_start(GTK_BOX(gb), badd, FALSE, FALSE, 0);
    GtkWidget *bren = gtk_button_new_with_label("改名");
    gtk_widget_set_name(bren, "mini");
    g_signal_connect(bren, "clicked", G_CALLBACK(on_group_rename), d);
    gtk_box_pack_start(GTK_BOX(gb), bren, FALSE, FALSE, 0);
    GtkWidget *bdel = gtk_button_new_with_label("删除组");
    gtk_widget_set_name(bdel, "mini_danger");
    g_signal_connect(bdel, "clicked", G_CALLBACK(on_group_remove), d);
    gtk_box_pack_start(GTK_BOX(gb), bdel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(left), gb, FALSE, FALSE, 0);

    /* 当前选中组的类别（决定出处/作者标签与归类） */
    GtkWidget *catrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *catl = gtk_label_new("组类别");
    gtk_widget_set_name(catl, "qlabel");
    gtk_box_pack_start(GTK_BOX(catrow), catl, FALSE, FALSE, 0);
    d->cat_combo = gtk_combo_box_text_new();
    for (int c = 0; c < QUOTES_CAT_COUNT; c++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cat_combo),
                                       quotes_category_name((QuotesCategory)c));
    gtk_widget_set_tooltip_text(d->cat_combo,
        "名言类=作品+作者；格言/谚语一般无出处；诗词类=标题+作者；佛语偈颂=典籍+作者");
    g_signal_connect(d->cat_combo, "changed", G_CALLBACK(on_cat_combo_changed), d);
    gtk_box_pack_start(GTK_BOX(catrow), d->cat_combo, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(left), catrow, FALSE, FALSE, 0);

    /* 右栏 */
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(right, "qdcol");
    gtk_box_pack_start(GTK_BOX(body), right, TRUE, TRUE, 0);

    d->item_title = gtk_label_new("");
    gtk_widget_set_name(d->item_title, "qhead");
    gtk_label_set_xalign(GTK_LABEL(d->item_title), 0.0);
    gtk_box_pack_start(GTK_BOX(right), d->item_title, FALSE, FALSE, 0);

    GtkWidget *isw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(isw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *ilist = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    d->item_list = ilist;
    gtk_container_add(GTK_CONTAINER(isw), ilist);
    gtk_box_pack_start(GTK_BOX(right), isw, TRUE, TRUE, 0);

    /* 新条目：多行文本框（回车换行，例如整首诗词） */
    GtkWidget *addhint = gtk_label_new("新条目（可多行：回车换行，例如一首完整的诗词）");
    gtk_widget_set_name(addhint, "qlabel");
    gtk_label_set_xalign(GTK_LABEL(addhint), 0.0);
    gtk_box_pack_start(GTK_BOX(right), addhint, FALSE, FALSE, 0);

    GtkWidget *addrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *tvs = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(tvs),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(tvs, -1, 64);
    GtkWidget *tv = gtk_text_view_new();
    gtk_widget_set_name(tv, "qtext");
    gtk_widget_set_name(tvs, "qtvsw");
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 4);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 4);
    d->item_view = tv;
    gtk_container_add(GTK_CONTAINER(tvs), tv);
    gtk_box_pack_start(GTK_BOX(addrow), tvs, TRUE, TRUE, 0);

    GtkWidget *badditem = gtk_button_new_with_label("添加");
    gtk_widget_set_name(badditem, "mini");
    gtk_widget_set_valign(badditem, GTK_ALIGN_END);
    g_signal_connect(badditem, "clicked", G_CALLBACK(on_item_add), d);
    gtk_box_pack_start(GTK_BOX(addrow), badditem, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), addrow, FALSE, FALSE, 0);

    /* 新条目的出处（作品/标题/典籍）与作者：留空表示不显示 */
    GtkWidget *metarow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *srcl = gtk_label_new("作品 / 标题 / 典籍");
    gtk_widget_set_name(srcl, "qlabel");
    gtk_box_pack_start(GTK_BOX(metarow), srcl, FALSE, FALSE, 0);
    d->src_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->src_entry), "可留空");
    gtk_box_pack_start(GTK_BOX(metarow), d->src_entry, TRUE, TRUE, 0);
    GtkWidget *autl = gtk_label_new("作者");
    gtk_widget_set_name(autl, "qlabel");
    gtk_box_pack_start(GTK_BOX(metarow), autl, FALSE, FALSE, 4);
    d->aut_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->aut_entry), "可留空");
    gtk_box_pack_start(GTK_BOX(metarow), d->aut_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(right), metarow, FALSE, FALSE, 0);

    /* 批量导入：文本框/文件，按独立一行 "---" 分隔条目 */
    GtkWidget *improw = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *bimp = gtk_button_new_with_label("导入文本…");
    gtk_widget_set_name(bimp, "mini");
    gtk_widget_set_tooltip_text(bimp,
        "从文本或 .txt 文件批量导入到当前选中的组：条目之间用单独一行 --- 分隔");
    g_signal_connect(bimp, "clicked", G_CALLBACK(on_import_text), d);
    gtk_box_pack_start(GTK_BOX(improw), bimp, FALSE, FALSE, 0);
    GtkWidget *bexp = gtk_button_new_with_label("导出…");
    gtk_widget_set_name(bexp, "mini");
    gtk_widget_set_tooltip_text(bexp,
        "导出提示语：整体、当前组或按类型；支持 Markdown / JSON / 纯文本");
    g_signal_connect(bexp, "clicked", G_CALLBACK(on_export_quotes), d);
    gtk_box_pack_start(GTK_BOX(improw), bexp, FALSE, FALSE, 0);
    GtkWidget *imp_hint = gtk_label_new(
        "条目间单独一行 --- 分隔；条目内另起一行写「作者：」「作品：」或末行「—— 作者《作品》」区分出处与作者");
    gtk_widget_set_name(imp_hint, "qlabel");
    gtk_label_set_xalign(GTK_LABEL(imp_hint), 0.0);
    gtk_box_pack_start(GTK_BOX(improw), imp_hint, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(right), improw, FALSE, FALSE, 0);

    /* ---- 底部：预览 + JSON 编辑入口 + 状态 ---- */
    GtkWidget *foot = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(foot), 10);

    GtkWidget *prow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    d->preview_btn = gtk_button_new_with_label("预览");
    gtk_widget_set_name(d->preview_btn, "mini");
    gtk_widget_set_tooltip_text(d->preview_btn,
        "按更新频率选出下一条提示语，立即在桌面浮窗上展示（应用当前字体/字号/斜体）");
    g_signal_connect(d->preview_btn, "clicked", G_CALLBACK(on_preview_pick), d);
    gtk_box_pack_start(GTK_BOX(prow), d->preview_btn, FALSE, FALSE, 0);

    d->preview = gtk_label_new("点「预览」把提示语显示到桌面浮窗");
    gtk_widget_set_name(d->preview, "qpreview");
    gtk_label_set_xalign(GTK_LABEL(d->preview), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(d->preview), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(d->preview), 46);
    gtk_box_pack_start(GTK_BOX(prow), d->preview, TRUE, TRUE, 0);

    /* 直接编辑 quotes.json 的入口放在这里（原来在浮窗右键菜单里） */
    GtkWidget *bjson = gtk_button_new_with_label("编辑 JSON 文件…");
    gtk_widget_set_name(bjson, "mini");
    gtk_widget_set_tooltip_text(bjson,
        "用系统默认编辑器打开 quotes.json，直接改配置；改完点「重新载入」");
    g_signal_connect(bjson, "clicked", G_CALLBACK(on_open_json), d);
    gtk_box_pack_end(GTK_BOX(prow), bjson, FALSE, FALSE, 0);

    GtkWidget *breload = gtk_button_new_with_label("重新载入");
    gtk_widget_set_name(breload, "mini");
    gtk_widget_set_tooltip_text(breload, "从 quotes.json 重新读取配置（外部改完后点这里）");
    g_signal_connect(breload, "clicked", G_CALLBACK(on_reload_json), d);
    gtk_box_pack_end(GTK_BOX(prow), breload, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(foot), prow, FALSE, FALSE, 0);

    GtkWidget *srow2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    d->status = gtk_label_new("所有修改即时保存");
    gtk_widget_set_name(d->status, "qstatus");
    gtk_label_set_xalign(GTK_LABEL(d->status), 0.0);
    gtk_box_pack_start(GTK_BOX(srow2), d->status, TRUE, TRUE, 0);
    GtkWidget *jpath = gtk_label_new("");
    {
        const char *pp = quotes_path(q);
        if (pp) {
            char *t = g_strdup_printf("配置文件：%s", pp);
            gtk_label_set_text(GTK_LABEL(jpath), t);
            gtk_widget_set_tooltip_text(jpath, pp);
            g_free(t);
        }
    }
    gtk_widget_set_name(jpath, "qstatus");
    gtk_label_set_ellipsize(GTK_LABEL(jpath), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(jpath), 46);
    gtk_box_pack_end(GTK_BOX(srow2), jpath, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(foot), srow2, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), foot, FALSE, FALSE, 0);

    d->lock = TRUE;
    refresh_freq_controls(d);
    refresh_style_controls(d);
    rebuild_groups(d);
    rebuild_items(d);
    refresh_preview(d);
    d->lock = FALSE;
    return d;
}

GtkWidget *quotedlg_window(QuoteDlg *d) {
    return d ? d->win : NULL;
}

void quotedlg_present(QuoteDlg *d) {
    if (!d) return;
    quotedlg_refresh_theme(d, NULL);
    gtk_widget_show_all(d->win);
    /* show_all 会把锁状态重置，重新回填一次选中态 */
    d->lock = TRUE;
    refresh_freq_controls(d);
    refresh_style_controls(d);
    rebuild_groups(d);
    rebuild_items(d);
    refresh_preview(d);
    d->lock = FALSE;
    gtk_window_present(GTK_WINDOW(d->win));
}

void quotedlg_destroy(QuoteDlg *d) {
    if (!d) return;
    if (d->css) {
        GdkScreen *scr = d->win ? gtk_widget_get_screen(d->win) : gdk_screen_get_default();
        if (scr) gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(d->css));
        g_object_unref(d->css);
        d->css = NULL;
    }
    if (d->win) gtk_widget_destroy(d->win);
    g_free(d);
}

void quotedlg_reload(QuoteDlg *d) {
    if (!d) return;
    /* 外部可能改过 quotes.json，先重读文件再回填界面 */
    quotes_reload(d->q);
    if (d->sel_group >= quotes_group_count(d->q))
        d->sel_group = quotes_group_count(d->q) - 1;
    if (d->sel_group < 0 && quotes_group_count(d->q) > 0) d->sel_group = 0;
    d->lock = TRUE;
    refresh_freq_controls(d);
    refresh_style_controls(d);
    rebuild_groups(d);
    rebuild_items(d);
    refresh_preview(d);
    d->lock = FALSE;
}
