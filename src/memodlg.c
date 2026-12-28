/* memodlg.c —— 灵感备忘录管理对话框
 *
 * 左栏：搜索 + 新建 + 按修改时间倒序的备忘录列表；
 * 右栏：标题 + Markdown 编辑区 + 实时预览（编辑 / 分栏 / 预览），
 *       底部固定「保存」按钮（与待办一致），改动亦自动防抖保存，
 *       支持按关键词与格式导出。
 * 无提醒、无结束时间、无完成状态 —— 随时记录灵感。
 */
#include "memodlg.h"
#include "tododlg.h"     /* tododlg_markdown_to_markup */
#include "theme.h"
#include "export.h"
#include "mditoolbar.h"
#include <stdio.h>
#include <string.h>

struct MemoDlg {
    MemoStore *ms;
    GtkWidget *win;
    GtkCssProvider *css;
    char theme[24];

    GtkWidget *e_search;
    GtkWidget *e_from;        /* 创建起始日期 */
    GtkWidget *e_to;          /* 创建截止日期 */
    GtkWidget *c_sort;        /* 排序方式 */
    GtkWidget *list;
    GtkWidget *e_title;
    GtkWidget *e_body;
    GtkWidget *preview;
    GtkWidget *paned;
    GtkWidget *mdi_bar;       /* Markdown 格式工具栏（预览模式下隐藏） */
    GtkWidget *sw_edit, *sw_preview;
    GtkWidget *rb_edit, *rb_split, *rb_preview;
    GtkWidget *btn_del;
    GtkWidget *btn_save;
    GtkWidget *status;

    char editing_id[24];
    gboolean editing_blank;   /* 当前是尚未写入内容的新条目 */
    gboolean syncing;
    guint save_tid;
};

/* ---------- 样式 ---------- */

static void apply_css(MemoDlg *d, const Theme *t) {
    if (!t) t = theme_default();
    char *css = theme_make_dialog_css_scale(t, 1.0);
    if (d->css) gtk_style_context_remove_provider_for_screen(
        gdk_screen_get_default(), GTK_STYLE_PROVIDER(d->css));
    if (d->css) g_object_unref(d->css);
    d->css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(d->css, css, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
        GTK_STYLE_PROVIDER(d->css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_free(css);
    snprintf(d->theme, sizeof(d->theme), "%s", t->id ? t->id : "");
}

void memodlg_refresh_theme(MemoDlg *d, const char *id) {
    if (!d) return;
    const Theme *t = id ? theme_by_id(id) : theme_by_id(theme_saved_id());
    apply_css(d, t);
}

/* ---------- 表单读写与防抖保存 ---------- */

static char *textview_get_text(GtkWidget *tv) {
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(tb, &s, &e);
    return gtk_text_buffer_get_text(tb, &s, &e, FALSE);
}

static void textview_set_text(GtkWidget *tv, const char *txt) {
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_set_text(tb, txt ? txt : "", -1);
}

static void update_preview(MemoDlg *d) {
    char *md = textview_get_text(d->e_body);
    char *mk = tododlg_markdown_to_markup(md ? md : "");
    if (mk && mk[0]) gtk_label_set_markup(GTK_LABEL(d->preview), mk);
    else gtk_label_set_text(GTK_LABEL(d->preview), "（空白，直接在左侧输入 Markdown）");
    g_free(mk);
    g_free(md);
}

static void clear_box(GtkWidget *box) {
    GList *ch = gtk_container_get_children(GTK_CONTAINER(box));
    for (GList *l = ch; l; l = l->next)
        gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(ch);
}

static void rebuild_list(MemoDlg *d);

/* 立即落盘当前编辑内容（切换条目 / 关闭窗口 / 导出前调用） */
static void flush_save(MemoDlg *d) {
    if (d->save_tid) { g_source_remove(d->save_tid); d->save_tid = 0; }
    if (!d || !d->editing_id[0] || d->syncing) return;
    char *body = textview_get_text(d->e_body);
    const char *title = gtk_entry_get_text(GTK_ENTRY(d->e_title));
    gboolean empty = (!title || !title[0]) && (!body || !body[0]);
    if (d->editing_blank && empty) {
        /* 新建后一个字也没写就切走/关闭：不留下空白垃圾条目 */
        memo_remove(d->ms, d->editing_id);
        d->editing_id[0] = 0;
        d->editing_blank = FALSE;
    } else {
        memo_update(d->ms, d->editing_id, title, body);
        d->editing_blank = FALSE;
    }
    g_free(body);
}

static gboolean save_timeout(gpointer data) {
    MemoDlg *d = (MemoDlg *)data;
    d->save_tid = 0;
    flush_save(d);
    if (d->status) gtk_label_set_text(GTK_LABEL(d->status), "已自动保存（也可点「保存」立即写入）");
    return G_SOURCE_REMOVE;
}

static void schedule_save(MemoDlg *d) {
    if (d->syncing) return;
    if (d->save_tid) g_source_remove(d->save_tid);
    d->save_tid = g_timeout_add(600, save_timeout, d);
}

static void on_field_changed(GtkWidget *w, gpointer data) {
    (void)w;
    MemoDlg *d = (MemoDlg *)data;
    update_preview(d);
    schedule_save(d);
}

/* GtkTextBuffer::changed 只有一个参数，用普通 connect + 专用回调，
 * 不能对两参回调用 connect_swapped（那会把 MemoDlg* 当成第一参 GtkWidget*）。 */
static void on_body_changed(GtkTextBuffer *tb, gpointer data) {
    (void)tb;
    on_field_changed(NULL, data);
}

static void load_memo(MemoDlg *d, const MemoItem *it) {
    d->syncing = TRUE;
    d->editing_blank = FALSE;
    if (!it) {
        d->editing_id[0] = 0;
        gtk_entry_set_text(GTK_ENTRY(d->e_title), "");
        textview_set_text(d->e_body, "");
        gtk_widget_set_sensitive(d->btn_del, FALSE);
        gtk_label_set_text(GTK_LABEL(d->status), "点「＋ 新建」开始记录灵感，完成后点「保存」");
    } else {
        snprintf(d->editing_id, sizeof(d->editing_id), "%s", it->id);
        gtk_entry_set_text(GTK_ENTRY(d->e_title), it->title);
        textview_set_text(d->e_body, it->content ? it->content : "");
        gtk_widget_set_sensitive(d->btn_del, TRUE);
        char buf[128];
        snprintf(buf, sizeof(buf), "创建：%s  ·  修改：%s",
                 it->created[0] ? it->created : "—",
                 it->updated[0] ? it->updated : "—");
        gtk_label_set_text(GTK_LABEL(d->status), buf);
    }
    update_preview(d);
    d->syncing = FALSE;
}

static void on_row_click(GtkButton *b, gpointer data) {
    MemoDlg *d = (MemoDlg *)data;
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "mid");
    if (!id) return;
    if (strcmp(id, d->editing_id) == 0) return;
    flush_save(d);
    load_memo(d, memo_find_ptr(d->ms, id));
    rebuild_list(d);
}

static gboolean on_search_changed(GtkEntry *e, gpointer data) {
    (void)e;
    rebuild_list((MemoDlg *)data);
    return FALSE;
}

static void on_sort_changed(GtkComboBox *c, gpointer data) {
    (void)c;
    rebuild_list((MemoDlg *)data);
}

static void on_clear_filter(GtkButton *b, gpointer data) {
    (void)b;
    MemoDlg *d = (MemoDlg *)data;
    gtk_entry_set_text(GTK_ENTRY(d->e_search), "");
    gtk_entry_set_text(GTK_ENTRY(d->e_from), "");
    gtk_entry_set_text(GTK_ENTRY(d->e_to), "");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->c_sort), MEMO_SORT_UPDATED);
    rebuild_list(d);
}

static void collect_filter(MemoDlg *d, MemoFilter *f) {
    memset(f, 0, sizeof(*f));
    f->keyword = gtk_entry_get_text(GTK_ENTRY(d->e_search));
    f->created_from = gtk_entry_get_text(GTK_ENTRY(d->e_from));
    f->created_to = gtk_entry_get_text(GTK_ENTRY(d->e_to));
    f->sort = gtk_combo_box_get_active(GTK_COMBO_BOX(d->c_sort));
    if (f->sort < 0) f->sort = MEMO_SORT_UPDATED;
}

static void rebuild_list(MemoDlg *d) {
    clear_box(d->list);
    MemoFilter f;
    collect_filter(d, &f);
    int n = 0;
    int *idx = memo_sorted_indices(d->ms, &f, &n);
    const char *kw = f.keyword;

    int shown = 0;
    for (int k = 0; k < n; k++) {
        const MemoItem *it = memo_get(d->ms, idx[k]);
        shown++;
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_name(row, "tdrow");
        gchar *label = g_strdup_printf("%s%s",
            strcmp(it->id, d->editing_id) == 0 ? "● " : "   ", it->title);
        GtkWidget *b = gtk_button_new_with_label(label);
        gtk_widget_set_name(b, "tdopen");
        gtk_widget_set_tooltip_text(b, it->updated[0] ? it->updated : it->created);
        gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
        gtk_label_set_xalign(GTK_LABEL(gtk_bin_get_child(GTK_BIN(b))), 0.0);
        g_object_set_data_full(G_OBJECT(b), "mid", g_strdup(it->id), g_free);
        g_signal_connect(b, "clicked", G_CALLBACK(on_row_click), d);
        gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
        const char *show_time = (f.sort == MEMO_SORT_CREATED) ? it->created : it->updated;
        GtkWidget *tm = gtk_label_new(show_time[0] ? show_time : it->created);
        gtk_widget_set_name(tm, "tdhint");
        gtk_label_set_xalign(GTK_LABEL(tm), 0.0);
        gtk_box_pack_start(GTK_BOX(row), tm, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(d->list), row, FALSE, FALSE, 2);
        g_free(label);
    }
    g_free(idx);
    if (shown == 0) {
        GtkWidget *empty = gtk_label_new(
            kw && kw[0] ? "没有匹配的备忘录" : "还没有备忘录，点「新建」记录第一条灵感");
        gtk_widget_set_name(empty, "tdempty");
        gtk_label_set_xalign(GTK_LABEL(empty), 0.0);
        gtk_box_pack_start(GTK_BOX(d->list), empty, FALSE, FALSE, 8);
    }
    gtk_widget_show_all(d->list);
}

static void on_new(GtkButton *b, gpointer data) {
    (void)b;
    MemoDlg *d = (MemoDlg *)data;
    if (d->editing_blank) {
        /* 当前已是空白新条目：只聚焦正文，避免连续点新建产生空记录 */
        gtk_widget_grab_focus(d->e_body);
        return;
    }
    flush_save(d);
    char *id = memo_add(d->ms, "", "");
    load_memo(d, memo_find_ptr(d->ms, id));
    d->editing_blank = TRUE;
    g_free(id);
    rebuild_list(d);
    gtk_widget_grab_focus(d->e_body);
}

static void on_delete(GtkButton *b, gpointer data) {
    (void)b;
    MemoDlg *d = (MemoDlg *)data;
    if (!d->editing_id[0]) return;
    GtkWidget *msg = gtk_message_dialog_new(GTK_WINDOW(d->win),
        GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
        "确定删除这条备忘录吗？此操作不可撤销。");
    gboolean yes = gtk_dialog_run(GTK_DIALOG(msg)) == GTK_RESPONSE_YES;
    gtk_widget_destroy(msg);
    if (!yes) return;
    if (d->save_tid) { g_source_remove(d->save_tid); d->save_tid = 0; }
    memo_remove(d->ms, d->editing_id);
    load_memo(d, NULL);
    rebuild_list(d);
}

/* 显式「保存」按钮：立即落盘并回显结果（与待办一致） */
static void on_save_clicked(GtkButton *b, gpointer data) {
    (void)b;
    MemoDlg *d = (MemoDlg *)data;
    if (!d->editing_id[0]) {
        gtk_label_set_text(GTK_LABEL(d->status), "请先点「＋ 新建」再保存");
        return;
    }
    flush_save(d);
    if (!d->editing_id[0]) {
        /* 空白新条目：flush_save 已回收，同步清空表单 */
        gtk_entry_set_text(GTK_ENTRY(d->e_title), "");
        textview_set_text(d->e_body, "");
        gtk_widget_set_sensitive(d->btn_del, FALSE);
        update_preview(d);
        gtk_label_set_text(GTK_LABEL(d->status), "空白内容不保存，已取消新条目");
        rebuild_list(d);
        return;
    }
    const MemoItem *it = memo_find_ptr(d->ms, d->editing_id);
    if (it) {
        char buf[320];
        snprintf(buf, sizeof(buf), "已保存「%s」 · 修改：%s",
                 it->title[0] ? it->title : "无标题",
                 it->updated[0] ? it->updated : "—");
        gtk_label_set_text(GTK_LABEL(d->status), buf);
    }
    rebuild_list(d);
}

static void on_title_activate(GtkEntry *e, gpointer data) {
    (void)e;
    on_save_clicked(NULL, data);
}

/* 标题栏回车 / 正文 Ctrl+Enter 均可保存（正文 Enter 仍用于换行） */
static gboolean on_body_key(GtkWidget *w, GdkEventKey *ev, gpointer data) {
    (void)w;
    if (ev->state & GDK_CONTROL_MASK &&
        (ev->keyval == GDK_KEY_Return || ev->keyval == GDK_KEY_KP_Enter)) {
        on_save_clicked(NULL, data);
        return TRUE;
    }
    return FALSE;
}

/* ---------- 显示模式（编辑 / 分栏 / 预览） ---------- */

static void apply_view_mode(MemoDlg *d) {
    gboolean edit = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->rb_edit)) ||
                    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->rb_split));
    gboolean prev = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->rb_preview)) ||
                    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->rb_split));
    gtk_widget_set_visible(d->sw_edit, edit);
    gtk_widget_set_visible(d->mdi_bar, edit);
    gtk_widget_set_visible(d->sw_preview, prev);
}

static void sync_view_mode(GtkToggleButton *tb, gpointer data) {
    MemoDlg *d = (MemoDlg *)data;
    if (!gtk_toggle_button_get_active(tb)) return;
    apply_view_mode(d);
}

static gboolean on_body_focus_out(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)w; (void)e;
    flush_save((MemoDlg *)data);
    return FALSE;
}

/* ---------- 导出 ---------- */

static GtkWidget *export_row(GtkWidget *box, const char *label, GtkWidget *field) {
    GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *l = gtk_label_new(label);
    gtk_widget_set_size_request(l, 68, -1);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0);
    gtk_box_pack_start(GTK_BOX(r), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(r), field, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), r, FALSE, FALSE, 0);
    return r;
}

static GtkWidget *export_date_pair(GtkWidget **e_from, GtkWidget **e_to,
                                   const char *ph_from, const char *ph_to) {
    GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    *e_from = gtk_entry_new();
    *e_to = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(*e_from), ph_from);
    gtk_entry_set_placeholder_text(GTK_ENTRY(*e_to), ph_to);
    gtk_box_pack_start(GTK_BOX(r), *e_from, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(r), *e_to, TRUE, TRUE, 0);
    return r;
}

static void on_export(GtkButton *b, gpointer data) {
    (void)b;
    MemoDlg *d = (MemoDlg *)data;
    flush_save(d);
    MemoFilter base;
    collect_filter(d, &base);

    GtkWidget *dlg = gtk_dialog_new_with_buttons("导出备忘录",
        GTK_WINDOW(d->win), GTK_DIALOG_MODAL,
        "取消", GTK_RESPONSE_CANCEL, "导出…", GTK_RESPONSE_OK, NULL);
    gtk_widget_set_name(dlg, "sdroot");
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 14);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dlg))), box);

    GtkWidget *fmt = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fmt), "Markdown (.md)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fmt), "JSON (.json)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fmt), "纯文本 (.txt)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(fmt), "CSV (.csv)");
    gtk_combo_box_set_active(GTK_COMBO_BOX(fmt), 0);
    export_row(box, "文件格式", fmt);

    GtkWidget *ekw = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(ekw), base.keyword ? base.keyword : "");
    gtk_entry_set_placeholder_text(GTK_ENTRY(ekw), "留空 = 不限关键词");
    export_row(box, "关键词", ekw);

    GtkWidget *cf, *ct, *uf, *ut;
    export_row(box, "创建日期", export_date_pair(&cf, &ct,
        "起始 YYYY-MM-DD", "截止 YYYY-MM-DD"));
    gtk_entry_set_text(GTK_ENTRY(cf), base.created_from ? base.created_from : "");
    gtk_entry_set_text(GTK_ENTRY(ct), base.created_to ? base.created_to : "");
    export_row(box, "修改日期", export_date_pair(&uf, &ut,
        "起始 YYYY-MM-DD", "截止 YYYY-MM-DD"));

    GtkWidget *sort = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(sort), "按修改时间倒序");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(sort), "按创建时间倒序");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(sort), "按标题升序");
    gtk_combo_box_set_active(GTK_COMBO_BOX(sort), CLAMP(base.sort, 0, 2));
    export_row(box, "排序", sort);

    GtkWidget *hint = gtk_label_new("默认继承左栏搜索条件，可在此调整；留空表示不限");
    gtk_widget_set_name(hint, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0);
    gtk_box_pack_start(GTK_BOX(box), hint, FALSE, FALSE, 0);

    gtk_widget_show_all(dlg);
    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    char *kw = g_strdup(gtk_entry_get_text(GTK_ENTRY(ekw)));
    char *cfs = g_strdup(gtk_entry_get_text(GTK_ENTRY(cf)));
    char *cts = g_strdup(gtk_entry_get_text(GTK_ENTRY(ct)));
    char *ufs = g_strdup(gtk_entry_get_text(GTK_ENTRY(uf)));
    char *uts = g_strdup(gtk_entry_get_text(GTK_ENTRY(ut)));
    MemoFilter f = {0};
    f.keyword = kw;
    f.created_from = cfs;
    f.created_to = cts;
    f.updated_from = ufs;
    f.updated_to = uts;
    f.sort = gtk_combo_box_get_active(GTK_COMBO_BOX(sort));
    int fmt_i = gtk_combo_box_get_active(GTK_COMBO_BOX(fmt));
    gtk_widget_destroy(dlg);
    if (resp != GTK_RESPONSE_OK) {
        g_free(kw); g_free(cfs); g_free(cts); g_free(ufs); g_free(uts);
        return;
    }

    static const char *exts[] = {"md", "json", "txt", "csv"};
    char *stamp = export_date_stamp();
    char *def = g_strdup_printf("luntib-memos-%s.%s",
                                stamp ? stamp : "export", exts[CLAMP(fmt_i, 0, 3)]);
    char *path = export_choose_path(GTK_WINDOW(d->win), "保存导出的备忘录", def);
    g_free(def); g_free(stamp);
    if (path) {
        char *content = memo_export_filtered(d->ms, &f,
                                             (MemoExportFormat)CLAMP(fmt_i, 0, 3));
        if (export_write_file(path, content, d->win)) {
            char msg[256];
            snprintf(msg, sizeof(msg), "已导出备忘录到：%s", path);
            gtk_label_set_text(GTK_LABEL(d->status), msg);
        }
        g_free(content);
        g_free(path);
    }
    g_free(kw); g_free(cfs); g_free(cts); g_free(ufs); g_free(uts);
}

static gboolean on_win_delete(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e;
    MemoDlg *d = (MemoDlg *)data;
    flush_save(d);
    gtk_widget_hide(w);
    return TRUE;
}

/* ---------- 创建 / 呈现 / 销毁 ---------- */

MemoDlg *memodlg_create(MemoStore *ms) {
    if (!ms) return NULL;
    MemoDlg *d = g_new0(MemoDlg, 1);
    d->ms = ms;
    apply_css(d, theme_by_id(theme_saved_id()));

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    d->win = win;
    gtk_window_set_title(GTK_WINDOW(win), "备忘录");
    gtk_window_set_default_size(GTK_WINDOW(win), 860, 600);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
    gtk_window_set_icon_name(GTK_WINDOW(win), "luntib");
    g_signal_connect(win, "delete-event", G_CALLBACK(on_win_delete), d);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "sdroot");
    gtk_container_add(GTK_CONTAINER(win), root);

    /* ---- 顶栏 ---- */
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(top, 12);
    gtk_widget_set_margin_end(top, 12);
    gtk_widget_set_margin_top(top, 8);
    gtk_widget_set_margin_bottom(top, 6);
    GtkWidget *t = gtk_label_new("备忘录 · 随时记录灵感（Markdown，无需提醒与期限）");
    gtk_widget_set_name(t, "tdformtitle");
    gtk_label_set_xalign(GTK_LABEL(t), 0.0);
    gtk_box_pack_start(GTK_BOX(top), t, TRUE, TRUE, 0);

    GtkWidget *be = gtk_button_new_with_label("导出…");
    gtk_widget_set_name(be, "mini");
    gtk_widget_set_tooltip_text(be, "按关键词、创建/修改日期与排序筛选后导出备忘录");
    g_signal_connect(be, "clicked", G_CALLBACK(on_export), d);
    gtk_box_pack_end(GTK_BOX(top), be, FALSE, FALSE, 0);

    d->btn_del = gtk_button_new_with_label("删除");
    gtk_widget_set_name(d->btn_del, "mini_danger");
    g_signal_connect(d->btn_del, "clicked", G_CALLBACK(on_delete), d);
    gtk_box_pack_end(GTK_BOX(top), d->btn_del, FALSE, FALSE, 0);

    GtkWidget *bn = gtk_button_new_with_label("＋ 新建");
    gtk_widget_set_name(bn, "mini");
    g_signal_connect(bn, "clicked", G_CALLBACK(on_new), d);
    gtk_box_pack_end(GTK_BOX(top), bn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), top, FALSE, FALSE, 0);

    /* ---- 主体：左列表 + 右编辑/预览 ---- */
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(body, 12);
    gtk_widget_set_margin_end(body, 12);
    gtk_widget_set_margin_bottom(body, 10);
    gtk_box_pack_start(GTK_BOX(root), body, TRUE, TRUE, 0);

    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(left, "tdpanel");
    gtk_widget_set_size_request(left, 230, -1);
    gtk_box_pack_start(GTK_BOX(body), left, FALSE, FALSE, 0);
    d->e_search = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_search), "搜索标题 / 正文…");
    g_signal_connect(d->e_search, "changed", G_CALLBACK(on_search_changed), d);
    gtk_box_pack_start(GTK_BOX(left), d->e_search, FALSE, FALSE, 0);

    /* 创建时间范围筛选（YYYY-MM-DD，含当天），与导出共用 MemoFilter */
    GtkWidget *dates = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    d->e_from = gtk_entry_new();
    d->e_to = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_from), "创建起 YYYY-MM-DD");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_to), "创建止 YYYY-MM-DD");
    gtk_entry_set_width_chars(GTK_ENTRY(d->e_from), 10);
    gtk_entry_set_width_chars(GTK_ENTRY(d->e_to), 10);
    g_signal_connect(d->e_from, "changed", G_CALLBACK(on_search_changed), d);
    g_signal_connect(d->e_to, "changed", G_CALLBACK(on_search_changed), d);
    gtk_box_pack_start(GTK_BOX(dates), d->e_from, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(dates), d->e_to, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(left), dates, FALSE, FALSE, 0);

    GtkWidget *sortrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    d->c_sort = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->c_sort), "修改时间倒序");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->c_sort), "创建时间倒序");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->c_sort), "标题升序");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->c_sort), MEMO_SORT_UPDATED);
    g_signal_connect(d->c_sort, "changed", G_CALLBACK(on_sort_changed), d);
    GtkWidget *b_clear = gtk_button_new_with_label("清除");
    gtk_widget_set_name(b_clear, "mini");
    gtk_widget_set_tooltip_text(b_clear, "清除关键字、日期筛选并恢复默认排序");
    g_signal_connect(b_clear, "clicked", G_CALLBACK(on_clear_filter), d);
    gtk_box_pack_start(GTK_BOX(sortrow), d->c_sort, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(sortrow), b_clear, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(left), sortrow, FALSE, FALSE, 0);

    GtkWidget *lsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(lsw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    d->list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(d->list, "tdlist");
    gtk_container_add(GTK_CONTAINER(lsw), d->list);
    gtk_box_pack_start(GTK_BOX(left), lsw, TRUE, TRUE, 0);

    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(right, "tdpanel");
    gtk_box_pack_start(GTK_BOX(body), right, TRUE, TRUE, 0);

    GtkWidget *rhead = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d->e_title = gtk_entry_new();
    gtk_widget_set_name(d->e_title, "tdform_title");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_title), "标题（留空自动取正文首行）");
    g_signal_connect(d->e_title, "changed", G_CALLBACK(on_field_changed), d);
    g_signal_connect(d->e_title, "activate", G_CALLBACK(on_title_activate), d);
    gtk_box_pack_start(GTK_BOX(rhead), d->e_title, TRUE, TRUE, 0);
    GSList *grp = NULL;
    d->rb_edit = gtk_radio_button_new_with_label(grp, "编辑");
    grp = gtk_radio_button_get_group(GTK_RADIO_BUTTON(d->rb_edit));
    d->rb_split = gtk_radio_button_new_with_label(grp, "分栏");
    grp = gtk_radio_button_get_group(GTK_RADIO_BUTTON(d->rb_split));
    d->rb_preview = gtk_radio_button_new_with_label(grp, "预览");
    gtk_button_set_relief(GTK_BUTTON(d->rb_edit), GTK_RELIEF_NONE);
    gtk_button_set_relief(GTK_BUTTON(d->rb_split), GTK_RELIEF_NONE);
    gtk_button_set_relief(GTK_BUTTON(d->rb_preview), GTK_RELIEF_NONE);
    g_signal_connect(d->rb_edit, "toggled", G_CALLBACK(sync_view_mode), d);
    g_signal_connect(d->rb_split, "toggled", G_CALLBACK(sync_view_mode), d);
    g_signal_connect(d->rb_preview, "toggled", G_CALLBACK(sync_view_mode), d);
    gtk_box_pack_end(GTK_BOX(rhead), d->rb_preview, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(rhead), d->rb_split, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(rhead), d->rb_edit, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), rhead, FALSE, FALSE, 0);

    d->paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    d->sw_edit = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_name(d->sw_edit, "tdtextsw");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(d->sw_edit),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    d->e_body = gtk_text_view_new();
    gtk_widget_set_name(d->e_body, "tdtext");
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(d->e_body), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(d->e_body), 6);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(d->e_body), 6);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(d->e_body), 6);
    g_signal_connect(d->e_body, "focus-out-event", G_CALLBACK(on_body_focus_out), d);
    g_signal_connect(d->e_body, "key-press-event", G_CALLBACK(on_body_key), d);
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->e_body));
    g_signal_connect(tb, "changed", G_CALLBACK(on_body_changed), d);
    gtk_container_add(GTK_CONTAINER(d->sw_edit), d->e_body);
    gtk_paned_pack1(GTK_PANED(d->paned), d->sw_edit, TRUE, FALSE);

    d->sw_preview = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(d->sw_preview),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    d->preview = gtk_label_new("（空白，直接在左侧输入 Markdown）");
    gtk_widget_set_name(d->preview, "tddetailbody");
    gtk_label_set_xalign(GTK_LABEL(d->preview), 0.0);
    gtk_label_set_yalign(GTK_LABEL(d->preview), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(d->preview), TRUE);
    gtk_widget_set_margin_start(d->preview, 8);
    gtk_widget_set_margin_end(d->preview, 8);
    gtk_widget_set_margin_top(d->preview, 6);
    gtk_container_add(GTK_CONTAINER(d->sw_preview), d->preview);
    gtk_paned_pack2(GTK_PANED(d->paned), d->sw_preview, TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(d->paned), 380);
    d->mdi_bar = mdi_toolbar_new(GTK_TEXT_VIEW(d->e_body));
    gtk_box_pack_start(GTK_BOX(right), d->mdi_bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), d->paned, TRUE, TRUE, 0);

    /* 固定操作条：与待办一致，右下角始终是醒目的「保存」按钮 */
    GtkWidget *actrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_name(actrow, "tdformactions");
    gtk_widget_set_margin_top(actrow, 2);
    d->status = gtk_label_new("点「＋ 新建」开始记录灵感，完成后点「保存」");
    gtk_widget_set_name(d->status, "tdstatus");
    gtk_label_set_xalign(GTK_LABEL(d->status), 0.0);
    gtk_label_set_ellipsize(GTK_LABEL(d->status), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(actrow), d->status, TRUE, TRUE, 0);
    d->btn_save = gtk_button_new_with_label("保存");
    gtk_widget_set_name(d->btn_save, "tdsave");
    gtk_widget_set_size_request(d->btn_save, 128, 32);
    gtk_widget_set_tooltip_text(d->btn_save,
        "立即保存当前备忘录（标题栏回车 / 正文 Ctrl+Enter 亦可；改动也会自动保存）");
    g_signal_connect(d->btn_save, "clicked", G_CALLBACK(on_save_clicked), d);
    gtk_box_pack_end(GTK_BOX(actrow), d->btn_save, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), actrow, FALSE, FALSE, 0);

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->rb_split), TRUE);
    load_memo(d, NULL);
    rebuild_list(d);
    return d;
}

GtkWidget *memodlg_window(MemoDlg *d) {
    return d ? d->win : NULL;
}

void memodlg_present(MemoDlg *d, gboolean focus_new) {
    if (!d) return;
    memodlg_refresh_theme(d, NULL);
    memo_reload_if_changed(d->ms);
    rebuild_list(d);
    gtk_widget_show_all(d->win);
    /* show_all 会把隐藏的 pane 重新显示，按当前模式纠正一次 */
    apply_view_mode(d);
    if (focus_new) on_new(NULL, d);
    gtk_window_present(GTK_WINDOW(d->win));
}

void memodlg_destroy(MemoDlg *d) {
    if (!d) return;
    flush_save(d);
    if (d->css) {
        gtk_style_context_remove_provider_for_screen(gdk_screen_get_default(),
            GTK_STYLE_PROVIDER(d->css));
        g_object_unref(d->css);
    }
    gtk_widget_destroy(d->win);
    g_free(d);
}

/* ---------- 进程级单例入口 ---------- */

static MemoStore *g_global_ms = NULL;
static MemoDlg *g_global_dlg = NULL;

void memodlg_open_global(gboolean focus_new) {
    if (!g_global_ms) g_global_ms = memo_new(NULL);
    if (!g_global_dlg) g_global_dlg = memodlg_create(g_global_ms);
    memodlg_present(g_global_dlg, focus_new);
}

void memodlg_open_global_id(const char *id) {
    if (!id || !id[0]) { memodlg_open_global(FALSE); return; }
    if (!g_global_ms) g_global_ms = memo_new(NULL);
    if (!g_global_dlg) g_global_dlg = memodlg_create(g_global_ms);
    flush_save(g_global_dlg);
    memodlg_present(g_global_dlg, FALSE);
    const MemoItem *it = memo_find_ptr(g_global_ms, id);
    if (it) load_memo(g_global_dlg, it);
    rebuild_list(g_global_dlg);
}

void memodlg_refresh_global_theme(const char *id) {
    if (g_global_dlg) memodlg_refresh_theme(g_global_dlg, id);
}

void memodlg_shutdown_global(void) {
    if (g_global_dlg) { memodlg_destroy(g_global_dlg); g_global_dlg = NULL; }
    if (g_global_ms) { memo_free(g_global_ms); g_global_ms = NULL; }
}
