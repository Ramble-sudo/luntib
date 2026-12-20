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
#include "todoview.h"
#include "engine.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct TodoDlg {
    TodoStore *store;
    TodoViewModel *tv;       /* 显示配置（类型颜色等） */
    Engine *engine;          /* 可选：循环任务农历/藏历判断 */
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
    GtkWidget *cb_type;        /* 任务类型下拉 */
    GtkWidget *e_due;          /* 截止时刻 HH:MM */
    GtkWidget *lbl_due;        /* 截止时刻标签 */
    GtkWidget *e_end;          /* 长期任务终止日 */
    GtkWidget *lbl_end;
    GtkWidget *cb_cal;         /* 循环任务历法 */
    GtkWidget *e_from, *e_to;  /* 循环区间起止 MM-DD */
    GtkWidget *box_due, *box_long, *box_recur;
    GtkWidget *btn_save, *btn_cancel;
    GtkWidget *status;
};

/* 前置声明（表单相关函数在清单回调里用到） */
static char *dlg_cal_json(TodoDlg *d);
static void sync_form_type(TodoDlg *d);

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

    char meta[256];
    char dateinfo[128];
    if (it->type == TODO_LONGTERM)
        snprintf(dateinfo, sizeof(dateinfo), "%s ～ %s",
                 it->date, it->due_date[0] ? it->due_date : it->date);
    else if (it->type == TODO_RECURRING)
        snprintf(dateinfo, sizeof(dateinfo), "每年（%s）%s～%s",
                 todo_cal_name(it->cal), it->from_md, it->to_md);
    else
        snprintf(dateinfo, sizeof(dateinfo), "%s", it->date);
    const char *when = it->done && it->done_at[0] ? it->done_at :
                       it->created[0] ? it->created : "";
    if (when[0])
        snprintf(meta, sizeof(meta), "%s · %s · %s（%s）",
                 todo_type_name(it->type), dateinfo,
                 it->done ? "完成于" : "创建于", when);
    else
        snprintf(meta, sizeof(meta), "%s · %s", todo_type_name(it->type), dateinfo);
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

    char *cj = dlg_cal_json(d);
    GPtrArray *arr = todo_list_for_date_full(d->store, d->date, TRUE, cj);
    g_free(cj);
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
    if (d->cb_type)
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(d->cb_type), todo_type_key(it->type));
    if (d->e_due) gtk_entry_set_text(GTK_ENTRY(d->e_due), it->due_hhmm);
    if (d->e_end) gtk_entry_set_text(GTK_ENTRY(d->e_end),
                                     it->type == TODO_LONGTERM ? it->due_date : "");
    if (d->cb_cal)
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(d->cb_cal), todo_cal_key(it->cal));
    if (d->e_from) gtk_entry_set_text(GTK_ENTRY(d->e_from),
                                      it->from_md[0] ? it->from_md : "01-01");
    if (d->e_to) gtk_entry_set_text(GTK_ENTRY(d->e_to),
                                    it->to_md[0] ? it->to_md : "01-07");
    sync_form_type(d);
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

    char *cj = dlg_cal_json(d);
    GPtrArray *arr = todo_list_for_date_full(d->store, d->date, TRUE, cj);
    g_free(cj);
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

    /* 列表里每行都用同一份显示配置，循环外取一次即可 */
    const TodoViewCfg *tvc_cached = todoview_get(d->tv);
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
        /* 任务类型颜色（用户自定义；空则沿用主题） */
        const char *color = todoview_color_for(tvc_cached, (int)it->type);
        if (color && color[0]) {
            gchar *css = g_strdup_printf("* { color: %s; }", color);
            GtkCssProvider *p = gtk_css_provider_new();
            gtk_css_provider_load_from_data(p, css, -1, NULL);
            GtkStyleContext *sc = gtk_widget_get_style_context(open);
            gtk_style_context_add_provider(sc, GTK_STYLE_PROVIDER(p),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 4);
            g_object_unref(p);
            g_free(css);
        }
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

        /* 类型 + 期限（一行小字） */
        char *dlt = todo_deadline_text(it, tvc_cached ? tvc_cached->deadline_mode : 0,
                                       tvc_cached ? tvc_cached->precision : 0);
        gchar *metainfo = g_strdup_printf("%s · %s", todo_type_name(it->type),
                                          dlt ? dlt : "");
        GtkWidget *meta = gtk_label_new(metainfo);
        gtk_widget_set_name(meta, "tdmeta");
        gtk_label_set_xalign(GTK_LABEL(meta), 0.0);
        gtk_widget_set_margin_start(meta, 4);
        gtk_box_pack_start(GTK_BOX(mid), meta, FALSE, FALSE, 0);
        g_free(metainfo);
        g_free(dlt);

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

/* 当前表单选中的类型/历法 */
static TodoType form_type(TodoDlg *d) {
    if (!d || !d->cb_type) return TODO_DAILY;
    return todo_type_from_key(gtk_combo_box_get_active_id(
        GTK_COMBO_BOX(d->cb_type)), TODO_DAILY);
}

static TodoCalendar form_cal(TodoDlg *d) {
    if (!d || !d->cb_cal) return TODO_CAL_SOLAR;
    return todo_cal_from_key(gtk_combo_box_get_active_id(
        GTK_COMBO_BOX(d->cb_cal)), TODO_CAL_SOLAR);
}

/* 按类型显示/隐藏相关字段 */
static void sync_form_type(TodoDlg *d) {
    if (!d) return;
    TodoType t = form_type(d);
    if (d->box_due) gtk_widget_set_visible(d->box_due, t == TODO_DAILY || t == TODO_LONGTERM);
    if (d->box_long) gtk_widget_set_visible(d->box_long, t == TODO_LONGTERM);
    if (d->box_recur) gtk_widget_set_visible(d->box_recur, t == TODO_RECURRING);
    /* 日期：循环任务不用绝对日期，隐藏整行由调用方处理（保留控件便于编辑回填） */
    if (d->e_date) gtk_widget_set_sensitive(d->e_date, t != TODO_RECURRING);
}

static void on_type_changed(GtkComboBox *cb, gpointer data) {
    (void)cb;
    sync_form_type((TodoDlg *)data);
}

static void clear_form(TodoDlg *d) {
    if (!d) return;
    d->editing_id[0] = 0;
    gtk_label_set_text(GTK_LABEL(d->form_title), "新建待办");
    gtk_entry_set_text(GTK_ENTRY(d->e_title), "");
    gtk_entry_set_text(GTK_ENTRY(d->e_summary), "");
    gtk_entry_set_text(GTK_ENTRY(d->e_date), d->date);
    if (d->cb_type) gtk_combo_box_set_active_id(GTK_COMBO_BOX(d->cb_type), "daily");
    if (d->e_due) gtk_entry_set_text(GTK_ENTRY(d->e_due), "17:30");
    if (d->e_end) gtk_entry_set_text(GTK_ENTRY(d->e_end), "");
    if (d->cb_cal) gtk_combo_box_set_active_id(GTK_COMBO_BOX(d->cb_cal), "solar");
    if (d->e_from) gtk_entry_set_text(GTK_ENTRY(d->e_from), "01-01");
    if (d->e_to) gtk_entry_set_text(GTK_ENTRY(d->e_to), "01-07");
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->e_detail));
    gtk_text_buffer_set_text(tb, "", -1);
    gtk_button_set_label(GTK_BUTTON(d->btn_save), "保存");
    gtk_widget_set_visible(d->btn_cancel, FALSE);
    gtk_label_set_text(GTK_LABEL(d->status), "所有修改即时保存");
    sync_form_type(d);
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
    TodoExtra x;
    todo_extra_default(&x);
    x.type = form_type(d);

    if (x.type == TODO_RECURRING) {
        /* 循环任务：校验月日 "MM-DD" */
        const char *from = d->e_from ? gtk_entry_get_text(GTK_ENTRY(d->e_from)) : "01-01";
        const char *to = d->e_to ? gtk_entry_get_text(GTK_ENTRY(d->e_to)) : "01-07";
        int fm = 0, fd = 0, tm = 0, td = 0;
        if (sscanf(from, "%d-%d", &fm, &fd) != 2 ||
            sscanf(to, "%d-%d", &tm, &td) != 2 ||
            fm < 1 || fm > 12 || tm < 1 || tm > 12 ||
            fd < 1 || fd > 31 || td < 1 || td > 31) {
            gtk_label_set_text(GTK_LABEL(d->status), "循环区间格式应为 MM-DD（如 01-21）");
            gtk_widget_grab_focus(d->e_from);
            return;
        }
        g_snprintf(x.from_md, sizeof(x.from_md), "%s", from);
        g_snprintf(x.to_md, sizeof(x.to_md), "%s", to);
        x.cal = form_cal(d);
        /* 循环任务不依赖绝对日期，用当前查看日作占位 */
        g_snprintf(x.date, sizeof(x.date), "%s", d->date);
    } else {
        const char *date = gtk_entry_get_text(GTK_ENTRY(d->e_date));
        if (!todo_valid_date(date)) {
            gtk_label_set_text(GTK_LABEL(d->status), "日期格式应为 YYYY-MM-DD");
            gtk_widget_grab_focus(d->e_date);
            return;
        }
        g_snprintf(x.date, sizeof(x.date), "%s", date);
        if (x.type == TODO_LONGTERM) {
            const char *end = d->e_end ? gtk_entry_get_text(GTK_ENTRY(d->e_end)) : "";
            if (end[0] && !todo_valid_date(end)) {
                gtk_label_set_text(GTK_LABEL(d->status), "终止日格式应为 YYYY-MM-DD");
                gtk_widget_grab_focus(d->e_end);
                return;
            }
            if (end[0] && strcmp(end, date) < 0) {
                gtk_label_set_text(GTK_LABEL(d->status), "终止日不能早于起始日");
                gtk_widget_grab_focus(d->e_end);
                return;
            }
            g_snprintf(x.due_date, sizeof(x.due_date), "%s", end[0] ? end : date);
            g_snprintf(x.due_hhmm, sizeof(x.due_hhmm), "00:00");
        }
        const char *hhmm = d->e_due ? gtk_entry_get_text(GTK_ENTRY(d->e_due)) : "17:30";
        int h = 0, mi = 0;
        if (sscanf(hhmm, "%d:%d", &h, &mi) != 2 || h < 0 || h > 23 || mi < 0 || mi > 59) {
            gtk_label_set_text(GTK_LABEL(d->status), "截止时刻格式应为 HH:MM（如 17:30）");
            gtk_widget_grab_focus(d->e_due);
            return;
        }
        g_snprintf(x.due_hhmm, sizeof(x.due_hhmm), "%s", hhmm);
    }

    const char *summary = gtk_entry_get_text(GTK_ENTRY(d->e_summary));
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->e_detail));
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(tb, &s, &e);
    char *detail = gtk_text_buffer_get_text(tb, &s, &e, FALSE);

    gboolean ok;
    if (d->editing_id[0]) {
        ok = todo_update_full(d->store, d->editing_id, t, summary, detail, &x);
        gtk_label_set_text(GTK_LABEL(d->status), ok ? "修改已保存" : "保存失败：条目不存在");
    } else {
        char *nid = todo_add_full(d->store, t, summary, detail, &x);
        ok = nid != NULL;
        g_free(nid);
        gtk_label_set_text(GTK_LABEL(d->status), ok ? "已添加" : "添加失败");
    }
    g_free(detail);

    snprintf(d->date, sizeof(d->date), "%s", x.date);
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

/* 当前查看日的历法 JSON（循环任务区间判断用；无引擎时只按公历） */
static char *dlg_cal_json(TodoDlg *d) {
    if (!d || !d->engine) return NULL;
    return engine_cal_json(d->engine, d->date);
}

void tododlg_set_engine(TodoDlg *d, Engine *e) {
    if (!d) return;
    d->engine = e;
    rebuild_list(d);
}

/* ---- 创建 ---- */

TodoDlg *tododlg_create(TodoStore *store,
                        void (*changed_cb)(void *), void *cb_data) {
    TodoDlg *d = g_new0(TodoDlg, 1);
    d->store = store;
    d->tv = todoview_new(NULL);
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

    /* 任务类型 */
    GtkWidget *lt = gtk_label_new("任务类型");
    gtk_widget_set_name(lt, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(lt), 0.0);
    gtk_box_pack_start(GTK_BOX(right), lt, FALSE, FALSE, 0);
    d->cb_type = gtk_combo_box_text_new();
    gtk_widget_set_name(d->cb_type, "tdtype");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_type), "daily", "当日任务（当天截止）");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_type), "longterm", "长期任务（起止日期）");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_type), "recurring", "循环任务（每年重复）");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_type), 0);
    g_signal_connect(d->cb_type, "changed", G_CALLBACK(on_type_changed), d);
    gtk_box_pack_start(GTK_BOX(right), d->cb_type, FALSE, FALSE, 0);

    GtkWidget *l3 = gtk_label_new("日期（起始日）；循环任务不用填");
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

    /* 当日/长期：截止时刻 */
    d->box_due = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_name(d->box_due, "tdduerow");
    d->lbl_due = gtk_label_new("截止时刻 HH:MM");
    gtk_widget_set_name(d->lbl_due, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(d->lbl_due), 0.0);
    gtk_box_pack_start(GTK_BOX(d->box_due), d->lbl_due, FALSE, FALSE, 0);
    d->e_due = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(d->e_due), 6);
    gtk_entry_set_max_length(GTK_ENTRY(d->e_due), 5);
    gtk_entry_set_text(GTK_ENTRY(d->e_due), "17:30");
    gtk_box_pack_start(GTK_BOX(d->box_due), d->e_due, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), d->box_due, FALSE, FALSE, 0);

    /* 长期：终止日 */
    d->box_long = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_name(d->box_long, "tdlongrow");
    d->lbl_end = gtk_label_new("终止日 YYYY-MM-DD（截止时刻用上面的 HH:MM）");
    gtk_widget_set_name(d->lbl_end, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(d->lbl_end), 0.0);
    gtk_box_pack_start(GTK_BOX(d->box_long), d->lbl_end, FALSE, FALSE, 0);
    d->e_end = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(d->e_end), 11);
    gtk_entry_set_max_length(GTK_ENTRY(d->e_end), 10);
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_end), "YYYY-MM-DD");
    gtk_box_pack_start(GTK_BOX(d->box_long), d->e_end, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), d->box_long, FALSE, FALSE, 0);

    /* 循环：历法 + 起止月日 */
    d->box_recur = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_set_name(d->box_recur, "tdrecurrow");
    GtkWidget *lcal = gtk_label_new("历法（农历/藏历的日期每年不同）");
    gtk_widget_set_name(lcal, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(lcal), 0.0);
    gtk_box_pack_start(GTK_BOX(d->box_recur), lcal, FALSE, FALSE, 0);
    d->cb_cal = gtk_combo_box_text_new();
    gtk_widget_set_name(d->cb_cal, "tdcal");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_cal), "solar", "公历");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_cal), "lunar", "农历");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_cal), "tibetan", "藏历");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_cal), 0);
    gtk_box_pack_start(GTK_BOX(d->box_recur), d->cb_cal, FALSE, FALSE, 0);
    GtkWidget *mrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d->e_from = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(d->e_from), 6);
    gtk_entry_set_max_length(GTK_ENTRY(d->e_from), 5);
    gtk_entry_set_text(GTK_ENTRY(d->e_from), "01-21");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_from), "起 MM-DD");
    gtk_box_pack_start(GTK_BOX(mrow), d->e_from, FALSE, FALSE, 0);
    GtkWidget *dash = gtk_label_new("～");
    gtk_box_pack_start(GTK_BOX(mrow), dash, FALSE, FALSE, 0);
    d->e_to = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(d->e_to), 6);
    gtk_entry_set_max_length(GTK_ENTRY(d->e_to), 5);
    gtk_entry_set_text(GTK_ENTRY(d->e_to), "01-27");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_to), "止 MM-DD");
    gtk_box_pack_start(GTK_BOX(mrow), d->e_to, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(d->box_recur), mrow, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), d->box_recur, FALSE, FALSE, 0);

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
    sync_form_type(d);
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
    sync_form_type(d);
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
    todoview_free(d->tv);
    g_free(d);
}
