/* tododlg.c —— 待办事项管理对话框与详情弹窗
 *
 * 布局：
 *   ┌──────────────────────────────────────────────────────────────┐
 *   │ [‹ 前一天]  2026-12-18 周五  [后一天 ›]  [今天]   共 3 项 完成 1 │
 *   ├───────────────────────────────┬──────────────────────────────┤
 *   │ [ ] 写周报          [编辑][删] │ 新建待办                      │
 *   │      给本周工作收个尾          │ 标题 [__________________]     │
 *   │      给本周工作收个尾          │ 概要 [__________________]     │
 *   │ [✓] 买菜            [编辑][删] │ 日期 [2026-12-18] [今天][明天]│
 *   │      …                        │ 详述（支持 Markdown）         │
 *   │                               │ ┌──────────────────────────┐  │
 *   │                               │ │ # 小标题                 │  │
 *   │                               │ └──────────────────────────┘  │
 *   │                               │              [保存] [取消]   │
 *   ├───────────────────────────────┴──────────────────────────────┤
 *   │ 状态文字                                    配置文件：…      │
 *   └──────────────────────────────────────────────────────────────┘
 *
 * 勾选左边的复选框即完成/取消完成；点标题打开只读详情弹窗（渲染
 * Markdown）；点「编辑」把条目载入右侧表单。
 */
#include "tododlg.h"
#include "theme.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct TodoDlg {
    TodoStore *store;
    void (*changed_cb)(void *);
    void *cb_data;

    GtkWidget *win;
    GtkCssProvider *css;
    char theme[24];

    char date[16];           /* 当前查看的日期 */
    char editing_id[24];     /* 非空 = 正在编辑既有条目 */
    guint rebuild_id;        /* 延迟重建清单的 idle 源 id */

    GtkWidget *date_label;
    GtkWidget *count_label;
    GtkWidget *list;         /* 待办清单容器 */
    GtkWidget *form_title;
    GtkWidget *e_title, *e_summary, *e_detail, *e_date;
    GtkWidget *btn_save, *btn_cancel;
    GtkWidget *status;
};

/* ============================================================
 *  Markdown → Pango markup（详述渲染）
 * ============================================================ */

static void md_esc(GString *out, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        switch (s[i]) {
        case '&': g_string_append(out, "&amp;"); break;
        case '<': g_string_append(out, "&lt;"); break;
        case '>': g_string_append(out, "&gt;"); break;
        case '"': g_string_append(out, "&quot;"); break;
        default: g_string_append_c(out, s[i]); break;
        }
    }
}

static size_t md_find(const char *s, size_t from, size_t n, const char *delim) {
    size_t dlen = strlen(delim);
    if (n < dlen || from > n) return (size_t)-1;
    for (size_t i = from; i + dlen <= n; i++)
        if (memcmp(s + i, delim, dlen) == 0) return i;
    return (size_t)-1;
}

static void md_inline(GString *out, const char *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        char c = s[i];
        if (c == '\\' && i + 1 < n) { md_esc(out, s + i + 1, 1); i += 2; continue; }
        /* 行内代码 */
        if (c == '`') {
            size_t e = md_find(s, i + 1, n, "`");
            if (e != (size_t)-1) {
                g_string_append(out, "<tt>");
                md_esc(out, s + i + 1, e - i - 1);
                g_string_append(out, "</tt>");
                i = e + 1;
                continue;
            }
        }
        /* 链接 / 图片：[文字](url) → 带下划线的文字 */
        if ((c == '!' && i + 1 < n && s[i + 1] == '[') || c == '[') {
            size_t b = (c == '!') ? i + 1 : i;
            size_t rb = md_find(s, b + 1, n, "]");
            if (rb != (size_t)-1 && rb + 1 < n && s[rb + 1] == '(') {
                size_t rp = md_find(s, rb + 2, n, ")");
                if (rp != (size_t)-1) {
                    g_string_append(out, "<u>");
                    md_inline(out, s + b + 1, rb - b - 1);
                    g_string_append(out, "</u>");
                    i = rp + 1;
                    continue;
                }
            }
        }
        /* 删除线 */
        if (c == '~' && i + 1 < n && s[i + 1] == '~') {
            size_t e = md_find(s, i + 2, n, "~~");
            if (e != (size_t)-1 && e > i + 2) {
                g_string_append(out, "<s>");
                md_inline(out, s + i + 2, e - i - 2);
                g_string_append(out, "</s>");
                i = e + 2;
                continue;
            }
        }
        /* 粗体 **text** / __text__ */
        if ((c == '*' && i + 1 < n && s[i + 1] == '*') ||
            (c == '_' && i + 1 < n && s[i + 1] == '_')) {
            char d[3] = { c, c, 0 };
            size_t e = md_find(s, i + 2, n, d);
            if (e != (size_t)-1 && e > i + 2) {
                g_string_append(out, "<b>");
                md_inline(out, s + i + 2, e - i - 2);
                g_string_append(out, "</b>");
                i = e + 2;
                continue;
            }
        }
        /* 斜体 *text* / _text_ */
        if (c == '*' || c == '_') {
            char d[2] = { c, 0 };
            size_t e = md_find(s, i + 1, n, d);
            if (e != (size_t)-1 && e > i + 1) {
                g_string_append(out, "<i>");
                md_inline(out, s + i + 1, e - i - 1);
                g_string_append(out, "</i>");
                i = e + 1;
                continue;
            }
        }
        switch (c) {
        case '&': g_string_append(out, "&amp;"); break;
        case '<': g_string_append(out, "&lt;"); break;
        case '>': g_string_append(out, "&gt;"); break;
        case '"': g_string_append(out, "&quot;"); break;
        default: g_string_append_c(out, c); break;
        }
        i++;
    }
}

char *tododlg_markdown_to_markup(const char *md) {
    GString *out = g_string_new(NULL);
    if (!md) return g_string_free(out, FALSE);

    char **lines = g_strsplit(md, "\n", -1);
    gboolean in_code = FALSE;
    gboolean first_out = TRUE;

    for (int li = 0; lines[li]; li++) {
        char *line = lines[li];
        size_t len = strlen(line);
        if (len && line[len - 1] == '\r') line[--len] = 0;

        char *t = line;
        while (*t == ' ' || *t == '\t') t++;

        if (strncmp(t, "```", 3) == 0) { in_code = !in_code; continue; }

        if (!first_out) g_string_append_c(out, '\n');
        first_out = FALSE;

        if (in_code) {
            g_string_append(out, "<tt>");
            md_esc(out, line, len);
            g_string_append(out, "</tt>");
            continue;
        }
        if (!*t) continue;

        /* 分隔线 --- / *** / ___ */
        {
            gboolean hr = TRUE;
            int k = 0;
            for (const char *p = t; *p; p++) {
                if (*p == ' ') continue;
                if (*p != '-' && *p != '*' && *p != '_') { hr = FALSE; break; }
                k++;
            }
            if (hr && k >= 3) {
                g_string_append(out, "<span foreground='#b9ab93'>────────────────</span>");
                continue;
            }
        }

        /* 标题 # ~ ###### */
        {
            int h = 0;
            while (t[h] == '#') h++;
            if (h >= 1 && h <= 6 && (t[h] == ' ' || t[h] == 0)) {
                const char *body = t + h;
                while (*body == ' ') body++;
                const char *sz = h == 1 ? "xx-large" :
                                 h == 2 ? "x-large" :
                                 h == 3 ? "large" : "medium";
                g_string_append_printf(out, "<span size='%s' weight='bold'>", sz);
                md_inline(out, body, strlen(body));
                g_string_append(out, "</span>");
                continue;
            }
        }

        /* 引用 > */
        if (*t == '>') {
            const char *body = t + 1;
            while (*body == ' ') body++;
            g_string_append(out, "<span foreground='#9a9083'>▎ </span><i>");
            md_inline(out, body, strlen(body));
            g_string_append(out, "</i>");
            continue;
        }

        /* 无序列表 / 任务列表 */
        {
            int indent = (int)(t - line);
            char c0 = t[0];
            if ((c0 == '-' || c0 == '*' || c0 == '+') && t[1] == ' ') {
                const char *body = t + 2;
                const char *prefix = "• ";
                if (strncmp(body, "[ ]", 3) == 0) {
                    prefix = "☐ ";
                    body += 3;
                    while (*body == ' ') body++;
                } else if (body[0] == '[' && (body[1] == 'x' || body[1] == 'X') &&
                           body[2] == ']') {
                    prefix = "☑ ";
                    body += 3;
                    while (*body == ' ') body++;
                }
                for (int s = 0; s < indent / 2; s++) g_string_append(out, "  ");
                g_string_append(out, prefix);
                md_inline(out, body, strlen(body));
                continue;
            }
        }

        md_inline(out, t, strlen(t));
    }
    g_strfreev(lines);
    return g_string_free(out, FALSE);
}

/* ============================================================
 *  详情弹窗（只读 + 一键完成）
 * ============================================================ */

typedef struct {
    TodoStore *store;
    char id[24];
    void (*changed_cb)(void *);
    void *cb_data;
    GtkWidget *dlg;
    GtkWidget *w_title;
    GtkWidget *w_sum;
    GtkWidget *w_meta;
    GtkWidget *w_body;
    GtkWidget *w_check;
    gboolean syncing;
} DetailCtx;

static void detail_render(DetailCtx *dc) {
    if (!dc || !dc->dlg) return;
    const TodoItem *it = todo_find_ptr(dc->store, dc->id);
    dc->syncing = TRUE;
    if (!it) {
        gtk_label_set_markup(GTK_LABEL(dc->w_title),
            "<span size='large' weight='bold'>（待办已删除）</span>");
        gtk_label_set_text(GTK_LABEL(dc->w_sum), "");
        gtk_widget_hide(dc->w_sum);
        gtk_label_set_text(GTK_LABEL(dc->w_meta), "");
        gtk_label_set_text(GTK_LABEL(dc->w_body), "");
        gtk_widget_set_sensitive(dc->w_check, FALSE);
        dc->syncing = FALSE;
        return;
    }

    char *et = g_markup_escape_text(it->title, -1);
    GString *tm = g_string_new(NULL);
    g_string_append_printf(tm, "<span size='large' weight='bold'");
    if (it->done) g_string_append(tm, " strikethrough='true'");
    g_string_append_printf(tm, ">%s</span>", et);
    gtk_label_set_markup(GTK_LABEL(dc->w_title), tm->str);
    g_string_free(tm, TRUE);
    g_free(et);

    if (it->summary[0]) {
        /* g_markup_printf_escaped 自己会转义 %s，别先 escape 再传进来
         * （那样含 & < > 的概要会被二次转义成字面 &amp; 等） */
        gchar *sm = g_markup_printf_escaped("<i>%s</i>", it->summary);
        gtk_label_set_markup(GTK_LABEL(dc->w_sum), sm);
        g_free(sm);
        gtk_widget_show(dc->w_sum);
    } else {
        gtk_label_set_text(GTK_LABEL(dc->w_sum), "");
        gtk_widget_hide(dc->w_sum);
    }

    char meta[160];
    if (it->done && it->done_at[0])
        snprintf(meta, sizeof(meta), "日期 %s · 完成于 %s",
                 it->date, it->done_at);
    else if (it->created[0])
        snprintf(meta, sizeof(meta), "日期 %s · 创建于 %s", it->date, it->created);
    else
        snprintf(meta, sizeof(meta), "日期 %s", it->date);
    gtk_label_set_text(GTK_LABEL(dc->w_meta), meta);

    char *mk = tododlg_markdown_to_markup(it->detail ? it->detail : "");
    if (mk && mk[0]) {
        gtk_label_set_markup(GTK_LABEL(dc->w_body), mk);
        gtk_widget_show(dc->w_body);
    } else {
        gtk_label_set_markup(GTK_LABEL(dc->w_body),
            "<span foreground='#9a9083'>（没有详述）</span>");
        gtk_widget_show(dc->w_body);
    }
    g_free(mk);

    gtk_widget_set_sensitive(dc->w_check, TRUE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(dc->w_check), it->done);
    gtk_button_set_label(GTK_BUTTON(dc->w_check),
                         it->done ? "已完成（点击取消）" : "标记为已完成");
    dc->syncing = FALSE;
}

static void on_detail_check(GtkToggleButton *b, gpointer data) {
    DetailCtx *dc = (DetailCtx *)data;
    if (dc->syncing) return;
    todo_set_done(dc->store, dc->id, gtk_toggle_button_get_active(b));
    detail_render(dc);
    if (dc->changed_cb) dc->changed_cb(dc->cb_data);
}

static void on_detail_response(GtkDialog *dlg, gint resp, gpointer data) {
    (void)resp; (void)data;
    gtk_widget_destroy(GTK_WIDGET(dlg));
}

void todo_detail_dialog(TodoStore *store, const char *id, GtkWidget *parent,
                        void (*changed_cb)(void *), void *cb_data) {
    if (!store || !id || !id[0]) return;
    todo_reload_if_changed(store);
    const TodoItem *it = todo_find_ptr(store, id);
    if (!it) return;

    DetailCtx *dc = g_new0(DetailCtx, 1);
    dc->store = store;
    snprintf(dc->id, sizeof(dc->id), "%s", id);
    dc->changed_cb = changed_cb;
    dc->cb_data = cb_data;

    GtkWidget *dlg = gtk_dialog_new_with_buttons("待办详情",
        parent ? GTK_WINDOW(parent) : NULL,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "关闭", GTK_RESPONSE_CLOSE, NULL);
    dc->dlg = dlg;
    gtk_window_set_default_size(GTK_WINDOW(dlg), 460, 420);
    gtk_window_set_position(GTK_WINDOW(dlg), GTK_WIN_POS_CENTER);
    gtk_window_set_icon_name(GTK_WINDOW(dlg), "luntib");
    g_signal_connect(dlg, "response", G_CALLBACK(on_detail_response), dc);
    g_object_set_data_full(G_OBJECT(dlg), "dc", dc, g_free);

    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(area), 0);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(root, "tdroot");
    gtk_container_set_border_width(GTK_CONTAINER(root), 16);
    gtk_box_pack_start(GTK_BOX(area), root, TRUE, TRUE, 0);

    dc->w_title = gtk_label_new(NULL);
    gtk_widget_set_name(dc->w_title, "tddetailtitle");
    gtk_label_set_xalign(GTK_LABEL(dc->w_title), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(dc->w_title), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(dc->w_title), 36);
    gtk_box_pack_start(GTK_BOX(root), dc->w_title, FALSE, FALSE, 0);

    dc->w_sum = gtk_label_new("");
    gtk_widget_set_name(dc->w_sum, "tddetailsum");
    gtk_label_set_xalign(GTK_LABEL(dc->w_sum), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(dc->w_sum), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(dc->w_sum), 40);
    gtk_box_pack_start(GTK_BOX(root), dc->w_sum, FALSE, FALSE, 0);

    dc->w_meta = gtk_label_new("");
    gtk_widget_set_name(dc->w_meta, "tddetailmeta");
    gtk_label_set_xalign(GTK_LABEL(dc->w_meta), 0.0);
    gtk_box_pack_start(GTK_BOX(root), dc->w_meta, FALSE, FALSE, 0);

    GtkWidget *sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_pack_start(GTK_BOX(root), sep, FALSE, FALSE, 2);

    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_name(sw, "tdtextsw");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(sw, -1, 170);
    dc->w_body = gtk_label_new(NULL);
    gtk_widget_set_name(dc->w_body, "tddetailbody");
    gtk_label_set_xalign(GTK_LABEL(dc->w_body), 0.0);
    gtk_label_set_yalign(GTK_LABEL(dc->w_body), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(dc->w_body), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(dc->w_body), 42);
    gtk_widget_set_margin_start(dc->w_body, 10);
    gtk_widget_set_margin_end(dc->w_body, 10);
    gtk_widget_set_margin_top(dc->w_body, 8);
    gtk_widget_set_margin_bottom(dc->w_body, 8);
    gtk_container_add(GTK_CONTAINER(sw), dc->w_body);
    gtk_box_pack_start(GTK_BOX(root), sw, TRUE, TRUE, 0);

    dc->w_check = gtk_check_button_new_with_label("标记为已完成");
    g_signal_connect(dc->w_check, "toggled", G_CALLBACK(on_detail_check), dc);
    gtk_box_pack_start(GTK_BOX(root), dc->w_check, FALSE, FALSE, 2);

    detail_render(dc);
    gtk_widget_show_all(dlg);
    gtk_window_present(GTK_WINDOW(dlg));
}

/* ============================================================
 *  管理对话框
 * ============================================================ */

static void rebuild_list(TodoDlg *d);
static void clear_form(TodoDlg *d);

static void apply_css(TodoDlg *d, const Theme *t) {
    if (!d || !t) return;
    GdkScreen *scr = d->win ? gtk_widget_get_screen(d->win) : gdk_screen_get_default();
    if (d->css) {
        if (scr) gtk_style_context_remove_provider_for_screen(scr,
            GTK_STYLE_PROVIDER(d->css));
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

void tododlg_refresh_theme(TodoDlg *d, const char *id) {
    if (!d) return;
    const Theme *t = theme_by_id(id ? id : theme_saved_id());
    if (strcmp(d->theme, t->id) == 0 && d->css) return;
    apply_css(d, t);
}

static void clear_box_children(GtkWidget *box) {
    if (!box) return;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(box));
    for (GList *i = ch; i; i = i->next) gtk_widget_destroy(GTK_WIDGET(i->data));
    g_list_free(ch);
}

static gboolean rebuild_idle(gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    d->rebuild_id = 0;
    if (!d->win) return G_SOURCE_REMOVE;
    rebuild_list(d);
    return G_SOURCE_REMOVE;
}

/* 在控件自己的回调里重建会销毁信号源，统一推迟到 idle 再做 */
static void queue_rebuild(TodoDlg *d) {
    if (!d) return;
    if (!d->rebuild_id) d->rebuild_id = g_idle_add(rebuild_idle, d);
}

/* 清单内任何改动后的通知：刷新自己的清单 + 通知宿主 */
static void dlg_notify(TodoDlg *d) {
    if (!d) return;
    queue_rebuild(d);
    if (d->changed_cb) d->changed_cb(d->cb_data);
}

static void update_header(TodoDlg *d) {
    /* 日期 + 星期 */
    const char *wk[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    const char *w = "";
    int y = 0, m = 0, dd = 0;
    if (sscanf(d->date, "%d-%d-%d", &y, &m, &dd) == 3) {
        GDateTime *dt = g_date_time_new_local(y, m, dd, 12, 0, 0);
        if (dt) {
            w = wk[g_date_time_get_day_of_week(dt) % 7];
            g_date_time_unref(dt);
        }
    }
    char today[16];
    todo_date_today(today, sizeof(today));
    char buf[96];
    if (strcmp(d->date, today) == 0)
        snprintf(buf, sizeof(buf), "%s %s · 今天", d->date, w);
    else
        snprintf(buf, sizeof(buf), "%s %s", d->date, w);
    gtk_label_set_text(GTK_LABEL(d->date_label), buf);

    GPtrArray *arr = todo_list_for_date(d->store, d->date, TRUE);
    int total = (int)arr->len, done = 0;
    for (guint i = 0; i < arr->len; i++) {
        const TodoItem *it = g_ptr_array_index(arr, i);
        if (it->done) done++;
    }
    g_ptr_array_free(arr, TRUE);
    snprintf(buf, sizeof(buf), "共 %d 项 · 完成 %d 项", total, done);
    gtk_label_set_text(GTK_LABEL(d->count_label), buf);
}

/* ---- 清单行回调 ---- */

static void on_row_check(GtkButton *b, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "tid");
    if (!id) return;
    const TodoItem *it = todo_find_ptr(d->store, id);
    if (!it) return;
    todo_set_done(d->store, id, !it->done);
    update_header(d);
    dlg_notify(d);
}

static void on_row_open(GtkButton *b, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "tid");
    if (!id) return;
    todo_detail_dialog(d->store, id, d->win, (void (*)(void *))dlg_notify, d);
}

static void on_row_edit(GtkButton *b, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "tid");
    const TodoItem *it = todo_find_ptr(d->store, id);
    if (!it) return;
    snprintf(d->editing_id, sizeof(d->editing_id), "%s", it->id);
    gtk_label_set_text(GTK_LABEL(d->form_title), "编辑待办");
    gtk_entry_set_text(GTK_ENTRY(d->e_title), it->title);
    gtk_entry_set_text(GTK_ENTRY(d->e_summary), it->summary);
    gtk_entry_set_text(GTK_ENTRY(d->e_date), it->date);
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->e_detail));
    gtk_text_buffer_set_text(tb, it->detail ? it->detail : "", -1);
    gtk_button_set_label(GTK_BUTTON(d->btn_save), "保存修改");
    gtk_widget_set_visible(d->btn_cancel, TRUE);
    gtk_label_set_text(GTK_LABEL(d->status), "正在编辑，改完点「保存修改」");
    gtk_widget_grab_focus(d->e_title);
}

static void on_row_delete(GtkButton *b, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "tid");
    const TodoItem *it = todo_find_ptr(d->store, id);
    if (!it) return;
    char msg[320];
    snprintf(msg, sizeof(msg), "已删除「%s」", it->title);
    if (strcmp(d->editing_id, id) == 0) clear_form(d);
    todo_remove(d->store, id);
    gtk_label_set_text(GTK_LABEL(d->status), msg);
    update_header(d);
    dlg_notify(d);
}

/* ---- 清单重建 ---- */

static void rebuild_list(TodoDlg *d) {
    if (!d || !d->list) return;
    clear_box_children(d->list);

    GPtrArray *arr = todo_list_for_date(d->store, d->date, TRUE);
    if (arr->len == 0) {
        GtkWidget *e = gtk_label_new("这一天还没有待办。在右侧填标题和概要，点「保存」即可添加。");
        gtk_widget_set_name(e, "tdempty");
        gtk_label_set_xalign(GTK_LABEL(e), 0.0);
        gtk_label_set_line_wrap(GTK_LABEL(e), TRUE);
        gtk_widget_set_margin_top(e, 8);
        gtk_box_pack_start(GTK_BOX(d->list), e, FALSE, FALSE, 0);
        gtk_widget_show_all(d->list);
        g_ptr_array_free(arr, TRUE);
        return;
    }

    for (guint i = 0; i < arr->len; i++) {
        const TodoItem *it = g_ptr_array_index(arr, i);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_name(row, "tdrow");

        GtkWidget *chk = gtk_button_new_with_label(it->done ? "✓" : "");
        gtk_widget_set_name(chk, "tdcheck");
        if (it->done)
            gtk_style_context_add_class(gtk_widget_get_style_context(chk), "done");
        gtk_widget_set_valign(chk, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(chk, it->done ? "点击标记为未完成" : "点击标记为已完成");
        g_object_set_data_full(G_OBJECT(chk), "tid", g_strdup(it->id), g_free);
        g_signal_connect(chk, "clicked", G_CALLBACK(on_row_check), d);
        gtk_box_pack_start(GTK_BOX(row), chk, FALSE, FALSE, 0);

        GtkWidget *mid = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *open = gtk_button_new_with_label(it->title);
        gtk_widget_set_name(open, "tdopen");
        if (it->done)
            gtk_style_context_add_class(gtk_widget_get_style_context(open), "done");
        {
            GtkWidget *lab = gtk_bin_get_child(GTK_BIN(open));
            if (lab && GTK_IS_LABEL(lab)) {
                gtk_label_set_xalign(GTK_LABEL(lab), 0.0);
                gtk_label_set_line_wrap(GTK_LABEL(lab), TRUE);
                gtk_label_set_max_width_chars(GTK_LABEL(lab), 30);
            }
        }
        gtk_widget_set_halign(open, GTK_ALIGN_START);
        gtk_widget_set_tooltip_text(open, it->summary[0] ? it->summary : "点击查看详情");
        g_object_set_data_full(G_OBJECT(open), "tid", g_strdup(it->id), g_free);
        g_signal_connect(open, "clicked", G_CALLBACK(on_row_open), d);
        gtk_box_pack_start(GTK_BOX(mid), open, FALSE, FALSE, 0);

        if (it->summary[0]) {
            GtkWidget *sm = gtk_label_new(it->summary);
            gtk_widget_set_name(sm, "tdsummary");
            gtk_label_set_xalign(GTK_LABEL(sm), 0.0);
            gtk_label_set_line_wrap(GTK_LABEL(sm), TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(sm), 34);
            gtk_widget_set_margin_start(sm, 4);
            gtk_box_pack_start(GTK_BOX(mid), sm, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(row), mid, TRUE, TRUE, 0);

        GtkWidget *eb = gtk_button_new_with_label("编辑");
        gtk_widget_set_name(eb, "mini");
        gtk_widget_set_valign(eb, GTK_ALIGN_CENTER);
        g_object_set_data_full(G_OBJECT(eb), "tid", g_strdup(it->id), g_free);
        g_signal_connect(eb, "clicked", G_CALLBACK(on_row_edit), d);
        gtk_box_pack_end(GTK_BOX(row), eb, FALSE, FALSE, 0);

        GtkWidget *db = gtk_button_new_with_label("删除");
        gtk_widget_set_name(db, "mini_danger");
        gtk_widget_set_valign(db, GTK_ALIGN_CENTER);
        g_object_set_data_full(G_OBJECT(db), "tid", g_strdup(it->id), g_free);
        g_signal_connect(db, "clicked", G_CALLBACK(on_row_delete), d);
        gtk_box_pack_end(GTK_BOX(row), db, FALSE, FALSE, 0);

        gtk_widget_set_margin_bottom(row, 2);
        gtk_box_pack_start(GTK_BOX(d->list), row, FALSE, FALSE, 0);
        gtk_widget_show_all(row);
    }
    g_ptr_array_free(arr, TRUE);
    update_header(d);
}

/* ---- 表单 ---- */

static void clear_form(TodoDlg *d) {
    if (!d) return;
    d->editing_id[0] = 0;
    gtk_label_set_text(GTK_LABEL(d->form_title), "新建待办");
    gtk_entry_set_text(GTK_ENTRY(d->e_title), "");
    gtk_entry_set_text(GTK_ENTRY(d->e_summary), "");
    gtk_entry_set_text(GTK_ENTRY(d->e_date), d->date);
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->e_detail));
    gtk_text_buffer_set_text(tb, "", -1);
    gtk_button_set_label(GTK_BUTTON(d->btn_save), "保存");
    gtk_widget_set_visible(d->btn_cancel, FALSE);
    gtk_label_set_text(GTK_LABEL(d->status), "所有修改即时保存");
}

static void set_date(TodoDlg *d, const char *ymd) {
    if (!todo_valid_date(ymd)) return;
    snprintf(d->date, sizeof(d->date), "%s", ymd);
    clear_form(d);
    rebuild_list(d);
    update_header(d);
}

static void on_prev_day(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    char buf[16];
    todo_date_shift(d->date, -1, buf, sizeof(buf));
    set_date(d, buf);
}

static void on_next_day(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    char buf[16];
    todo_date_shift(d->date, 1, buf, sizeof(buf));
    set_date(d, buf);
}

static void on_today_btn(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    char buf[16];
    todo_date_today(buf, sizeof(buf));
    set_date(d, buf);
}

static void on_fill_today(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    char buf[16];
    todo_date_today(buf, sizeof(buf));
    gtk_entry_set_text(GTK_ENTRY(d->e_date), buf);
}

static void on_fill_tomorrow(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    char buf[16];
    todo_date_today(buf, sizeof(buf));
    todo_date_shift(buf, 1, buf, sizeof(buf));
    gtk_entry_set_text(GTK_ENTRY(d->e_date), buf);
}

static void on_save(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    const char *title = gtk_entry_get_text(GTK_ENTRY(d->e_title));
    char t[256];
    todo_oneline(title, t, sizeof(t));
    if (!t[0]) {
        gtk_label_set_text(GTK_LABEL(d->status), "标题不能为空");
        gtk_widget_grab_focus(d->e_title);
        return;
    }
    const char *date = gtk_entry_get_text(GTK_ENTRY(d->e_date));
    if (!todo_valid_date(date)) {
        gtk_label_set_text(GTK_LABEL(d->status), "日期格式应为 YYYY-MM-DD");
        gtk_widget_grab_focus(d->e_date);
        return;
    }
    const char *summary = gtk_entry_get_text(GTK_ENTRY(d->e_summary));
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->e_detail));
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(tb, &s, &e);
    char *detail = gtk_text_buffer_get_text(tb, &s, &e, FALSE);

    gboolean ok;
    if (d->editing_id[0]) {
        ok = todo_update(d->store, d->editing_id, t, summary, detail, date);
        gtk_label_set_text(GTK_LABEL(d->status), ok ? "修改已保存" : "保存失败：条目不存在");
    } else {
        char *nid = todo_add(d->store, t, summary, detail, date);
        ok = nid != NULL;
        g_free(nid);
        gtk_label_set_text(GTK_LABEL(d->status), ok ? "已添加" : "添加失败");
    }
    g_free(detail);

    snprintf(d->date, sizeof(d->date), "%s", date);
    clear_form(d);
    if (ok) {
        rebuild_list(d);
        update_header(d);
        if (d->changed_cb) d->changed_cb(d->cb_data);
        gtk_widget_grab_focus(d->e_title);
    }
}

static void on_cancel_edit(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    clear_form(d);
    gtk_label_set_text(GTK_LABEL(d->status), "已取消编辑");
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e; (void)data;
    gtk_widget_hide(w);
    return TRUE;
}

/* ---- 创建 ---- */

TodoDlg *tododlg_create(TodoStore *store,
                        void (*changed_cb)(void *), void *cb_data) {
    TodoDlg *d = g_new0(TodoDlg, 1);
    d->store = store;
    d->changed_cb = changed_cb;
    d->cb_data = cb_data;
    todo_date_today(d->date, sizeof(d->date));

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    d->win = win;
    apply_css(d, theme_by_id(theme_saved_id()));
    gtk_window_set_title(GTK_WINDOW(win), "待办事项");
    gtk_window_set_default_size(GTK_WINDOW(win), 780, 560);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
    gtk_window_set_icon_name(GTK_WINDOW(win), "luntib");
    g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), d);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "tdroot");
    gtk_container_add(GTK_CONTAINER(win), root);

    /* ---- 顶栏：日期切换 + 统计 ---- */
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(top, 12);
    gtk_widget_set_margin_end(top, 12);
    gtk_widget_set_margin_top(top, 10);
    gtk_widget_set_margin_bottom(top, 4);

    GtkWidget *prev = gtk_button_new_with_label("‹ 前一天");
    gtk_widget_set_name(prev, "mini");
    g_signal_connect(prev, "clicked", G_CALLBACK(on_prev_day), d);
    gtk_box_pack_start(GTK_BOX(top), prev, FALSE, FALSE, 0);

    d->date_label = gtk_label_new("");
    gtk_widget_set_name(d->date_label, "tddatelabel");
    gtk_box_pack_start(GTK_BOX(top), d->date_label, FALSE, FALSE, 4);

    GtkWidget *next = gtk_button_new_with_label("后一天 ›");
    gtk_widget_set_name(next, "mini");
    g_signal_connect(next, "clicked", G_CALLBACK(on_next_day), d);
    gtk_box_pack_start(GTK_BOX(top), next, FALSE, FALSE, 0);

    GtkWidget *todayb = gtk_button_new_with_label("今天");
    gtk_widget_set_name(todayb, "mini");
    g_signal_connect(todayb, "clicked", G_CALLBACK(on_today_btn), d);
    gtk_box_pack_start(GTK_BOX(top), todayb, FALSE, FALSE, 0);

    d->count_label = gtk_label_new("");
    gtk_widget_set_name(d->count_label, "tdcount");
    gtk_box_pack_end(GTK_BOX(top), d->count_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), top, FALSE, FALSE, 0);

    /* ---- 主体：左清单 + 右表单 ---- */
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_start(body, 12);
    gtk_widget_set_margin_end(body, 12);
    gtk_widget_set_margin_top(body, 4);
    gtk_widget_set_margin_bottom(body, 4);
    gtk_box_pack_start(GTK_BOX(root), body, TRUE, TRUE, 0);

    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_name(left, "tdpanel");
    gtk_box_pack_start(GTK_BOX(body), left, TRUE, TRUE, 0);

    GtkWidget *lsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(lsw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    d->list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_name(d->list, "tdlist");
    gtk_container_add(GTK_CONTAINER(lsw), d->list);
    gtk_box_pack_start(GTK_BOX(left), lsw, TRUE, TRUE, 0);

    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(right, "tdpanel");
    gtk_widget_set_size_request(right, 300, -1);
    gtk_box_pack_start(GTK_BOX(body), right, FALSE, FALSE, 0);

    d->form_title = gtk_label_new("新建待办");
    gtk_widget_set_name(d->form_title, "tdformtitle");
    gtk_label_set_xalign(GTK_LABEL(d->form_title), 0.0);
    gtk_box_pack_start(GTK_BOX(right), d->form_title, FALSE, FALSE, 0);

    GtkWidget *l1 = gtk_label_new("标题（浮窗列表只显示这一行）");
    gtk_widget_set_name(l1, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(l1), 0.0);
    gtk_box_pack_start(GTK_BOX(right), l1, FALSE, FALSE, 0);
    d->e_title = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_title), "例如：写周报");
    gtk_entry_set_max_length(GTK_ENTRY(d->e_title), 64);
    g_signal_connect(d->e_title, "activate", G_CALLBACK(on_save), d);
    gtk_box_pack_start(GTK_BOX(right), d->e_title, FALSE, FALSE, 0);

    GtkWidget *l2 = gtk_label_new("概要（悬停浮窗时以提示显示）");
    gtk_widget_set_name(l2, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(l2), 0.0);
    gtk_box_pack_start(GTK_BOX(right), l2, FALSE, FALSE, 0);
    d->e_summary = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_summary), "一句话说明要做什么");
    gtk_entry_set_max_length(GTK_ENTRY(d->e_summary), 120);
    gtk_box_pack_start(GTK_BOX(right), d->e_summary, FALSE, FALSE, 0);

    GtkWidget *l3 = gtk_label_new("日期");
    gtk_widget_set_name(l3, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(l3), 0.0);
    gtk_box_pack_start(GTK_BOX(right), l3, FALSE, FALSE, 0);
    GtkWidget *drow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d->e_date = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(d->e_date), 11);
    gtk_entry_set_max_length(GTK_ENTRY(d->e_date), 10);
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_date), "YYYY-MM-DD");
    gtk_box_pack_start(GTK_BOX(drow), d->e_date, FALSE, FALSE, 0);
    GtkWidget *bt = gtk_button_new_with_label("今天");
    gtk_widget_set_name(bt, "mini");
    g_signal_connect(bt, "clicked", G_CALLBACK(on_fill_today), d);
    gtk_box_pack_start(GTK_BOX(drow), bt, FALSE, FALSE, 0);
    GtkWidget *bm = gtk_button_new_with_label("明天");
    gtk_widget_set_name(bm, "mini");
    g_signal_connect(bm, "clicked", G_CALLBACK(on_fill_tomorrow), d);
    gtk_box_pack_start(GTK_BOX(drow), bm, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), drow, FALSE, FALSE, 0);

    GtkWidget *l4 = gtk_label_new("详述（支持 Markdown）");
    gtk_widget_set_name(l4, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(l4), 0.0);
    gtk_box_pack_start(GTK_BOX(right), l4, FALSE, FALSE, 0);
    GtkWidget *dsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_name(dsw, "tdtextsw");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(dsw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    d->e_detail = gtk_text_view_new();
    gtk_widget_set_name(d->e_detail, "tdtext");
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(d->e_detail), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(d->e_detail), 6);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(d->e_detail), 6);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(d->e_detail), 6);
    gtk_container_add(GTK_CONTAINER(dsw), d->e_detail);
    gtk_box_pack_start(GTK_BOX(right), dsw, TRUE, TRUE, 0);

    GtkWidget *mh = gtk_label_new("支持：# 标题  **粗体**  *斜体*  `代码`\n- 列表  > 引用  ``` 代码块");
    gtk_widget_set_name(mh, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(mh), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(mh), TRUE);
    gtk_box_pack_start(GTK_BOX(right), mh, FALSE, FALSE, 0);

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d->btn_cancel = gtk_button_new_with_label("取消编辑");
    gtk_widget_set_name(d->btn_cancel, "mini");
    g_signal_connect(d->btn_cancel, "clicked", G_CALLBACK(on_cancel_edit), d);
    gtk_box_pack_start(GTK_BOX(brow), d->btn_cancel, FALSE, FALSE, 0);
    d->btn_save = gtk_button_new_with_label("保存");
    gtk_widget_set_name(d->btn_save, "mini");
    g_signal_connect(d->btn_save, "clicked", G_CALLBACK(on_save), d);
    gtk_box_pack_end(GTK_BOX(brow), d->btn_save, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), brow, FALSE, FALSE, 0);

    /* ---- 底栏：状态 + 配置文件路径 ---- */
    GtkWidget *foot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_start(foot, 14);
    gtk_widget_set_margin_end(foot, 14);
    gtk_widget_set_margin_top(foot, 2);
    gtk_widget_set_margin_bottom(foot, 8);
    d->status = gtk_label_new("所有修改即时保存");
    gtk_widget_set_name(d->status, "tdstatus");
    gtk_label_set_xalign(GTK_LABEL(d->status), 0.0);
    gtk_box_pack_start(GTK_BOX(foot), d->status, TRUE, TRUE, 0);
    char *pathline = g_strdup_printf("配置文件：%s", todo_path(store));
    GtkWidget *pl = gtk_label_new(pathline);
    g_free(pathline);
    gtk_widget_set_name(pl, "tdstatus");
    gtk_label_set_ellipsize(GTK_LABEL(pl), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(pl), 40);
    gtk_box_pack_end(GTK_BOX(foot), pl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), foot, FALSE, FALSE, 0);

    clear_form(d);
    rebuild_list(d);
    return d;
}

void tododlg_present(TodoDlg *d, const char *ymd, gboolean focus_new) {
    if (!d) return;
    tododlg_refresh_theme(d, NULL);
    todo_reload_if_changed(d->store);
    if (todo_valid_date(ymd))
        snprintf(d->date, sizeof(d->date), "%s", ymd);
    else if (!ymd || !ymd[0])
        todo_date_today(d->date, sizeof(d->date));
    if (focus_new) clear_form(d);
    else if (d->editing_id[0]) clear_form(d);
    gtk_widget_show_all(d->win);
    rebuild_list(d);
    update_header(d);
    gtk_window_present(GTK_WINDOW(d->win));
    if (focus_new) gtk_widget_grab_focus(d->e_title);
}

GtkWidget *tododlg_window(TodoDlg *d) {
    return d ? d->win : NULL;
}

void tododlg_destroy(TodoDlg *d) {
    if (!d) return;
    if (d->rebuild_id) { g_source_remove(d->rebuild_id); d->rebuild_id = 0; }
    if (d->css) {
        GdkScreen *scr = d->win ? gtk_widget_get_screen(d->win) : gdk_screen_get_default();
        if (scr) gtk_style_context_remove_provider_for_screen(scr,
            GTK_STYLE_PROVIDER(d->css));
        g_object_unref(d->css);
        d->css = NULL;
    }
    if (d->win) gtk_widget_destroy(d->win);
    g_free(d);
}
