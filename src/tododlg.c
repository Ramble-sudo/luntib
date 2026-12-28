/* tododlg.c —— 待办事项管理对话框与详情弹窗
 *
 * 布局：
 *   ┌──────────────────────────────────────────────────────────────┐
 *   │ [‹ 前一天]  2026-12-18 周五  [后一天 ›]  [今天]   共 3 项 完成 1 │
 *   ├───────────────────────────────┬──────────────────────────────┤
 *   │ [快速添加: 标题…][＋ 添加]     │ 新建待办（表单区可滚动）      │
 *   │ [ ] 写周报          [编辑][删] │ 标题 [__________________]     │
 *   │      给本周工作收个尾          │ 概要 [__________________]     │
 *   │ [✓] 买菜            [编辑][删] │ 日期 [2026-12-18] [今天][明天]│
 *   │      …                        │ 详述（支持 Markdown）         │
 *   │                               │ ┌──────────────────────────┐  │
 *   │                               │ │ # 小标题                 │  │
 *   │                               │ └──────────────────────────┘  │
 *   │                               ├──────────────────────────────┤
 *   │                               │ [取消编辑]         [ 保 存 ]  │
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
#include "export.h"
#include "mditoolbar.h"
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
    double check_scale;      /* 上次应用样式时待办复选框的缩放系数 */

    char date[16];           /* 当前查看的日期 */
    char editing_id[24];     /* 非空 = 正在编辑既有条目 */
    guint rebuild_id;        /* 延迟重建清单的 idle 源 id */

    /* 范围 / 搜索 / 过滤 / 批量 */
    int range_mode;          /* 0=当天 1=本周 2=本月 3=本年 4=全部 */
    char keyword[128];       /* 关键字（标题/概要/详述） */
    int filter_type;         /* -1=全部 0=当日 1=长期 2=循环 */
    int filter_done;         /* -1=全部 0=未完成 1=已完成 */
    gboolean batch_mode;
    GPtrArray *selected;     /* 批量模式下选中的 id 字符串数组 */

    GtkWidget *prev_btn, *next_btn;
    GtkWidget *cb_range;
    GtkWidget *e_search;
    GtkWidget *cb_filter_type, *cb_filter_done;
    GtkWidget *batch_btn;
    GtkWidget *batch_bar;
    GtkWidget *batch_count;
    GtkWidget *btn_batch_all, *btn_batch_done, *btn_batch_undone;
    GtkWidget *btn_batch_due, *btn_batch_del, *btn_batch_exit;
    GtkWidget *filter_row;

    GtkWidget *date_label;
    GtkWidget *count_label;
    GtkWidget *e_quick, *btn_quick_add;  /* 左侧「快速添加」便捷栏 */
    GtkWidget *list;         /* 待办清单容器 */
    GtkWidget *form_sw;      /* 右侧表单滚动区，保证底部保存条始终可见 */
    GtkWidget *form_title;
    GtkWidget *e_title, *e_summary, *e_detail, *e_date;
    GtkWidget *cb_type;        /* 任务类型下拉 */
    GtkWidget *e_due;          /* 截止时刻 HH:MM */
    GtkWidget *lbl_due;        /* 截止时刻标签 */
    GtkWidget *e_end;          /* 长期任务终止日 */
    GtkWidget *lbl_end;
    GtkWidget *cb_cal;         /* 循环任务历法 */
    GtkWidget *e_from, *e_to;  /* 循环区间起止 MM-DD */
    GtkWidget *e_done_at;      /* 任务完成时间（可手动补录/更正，空=未完成） */
    GtkWidget *box_due, *box_long, *box_recur;
    GtkWidget *btn_save, *btn_cancel;
    GtkWidget *status;
};

/* 前置声明（表单相关函数在清单回调里用到） */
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
    GtkWidget *w_copy;
    guint copy_tid;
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
    char when[40] = "";
    const char *raw_when = it->done && it->done_at[0] ? it->done_at :
                           it->created[0] ? it->created : "";
    for (int k = 0; raw_when[k] && k < (int)sizeof(when) - 1; k++)
        when[k] = raw_when[k] == 'T' ? ' ' : raw_when[k];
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

static gboolean restore_copy_label(gpointer data) {
    DetailCtx *dc = (DetailCtx *)data;
    dc->copy_tid = 0;
    if (dc->w_copy && GTK_IS_BUTTON(dc->w_copy))
        gtk_button_set_label(GTK_BUTTON(dc->w_copy), "复制内容");
    return G_SOURCE_REMOVE;
}

static void on_detail_copy(GtkButton *b, gpointer data) {
    DetailCtx *dc = (DetailCtx *)data;
    const TodoItem *it = dc ? todo_find_ptr(dc->store, dc->id) : NULL;
    if (!it || !dc) return;
    GString *s = g_string_new(NULL);
    g_string_append_printf(s, "%s\n", it->title);
    if (it->summary[0]) g_string_append_printf(s, "%s\n", it->summary);
    char dateinfo[128];
    if (it->type == TODO_LONGTERM)
        snprintf(dateinfo, sizeof(dateinfo), "%s ～ %s",
                 it->date, it->due_date[0] ? it->due_date : it->date);
    else if (it->type == TODO_RECURRING)
        snprintf(dateinfo, sizeof(dateinfo), "每年（%s）%s～%s",
                 todo_cal_name(it->cal), it->from_md, it->to_md);
    else
        snprintf(dateinfo, sizeof(dateinfo), "%s", it->date);
    g_string_append_printf(s, "%s · %s\n", todo_type_name(it->type), dateinfo);
    if (it->detail && it->detail[0]) {
        g_string_append_c(s, '\n');
        g_string_append(s, it->detail);
    }
    GtkClipboard *clip = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gtk_clipboard_set_text(clip, s->str, -1);
    g_string_free(s, TRUE);
    gtk_button_set_label(b, "已复制 ✓");
    if (dc->copy_tid) g_source_remove(dc->copy_tid);
    dc->w_copy = GTK_WIDGET(b);
    dc->copy_tid = g_timeout_add(1500, restore_copy_label, dc);
}

static void on_detail_response(GtkDialog *dlg, gint resp, gpointer data) {
    if (resp == GTK_RESPONSE_NONE) return;   /* 「复制内容」不关闭弹窗 */
    DetailCtx *dc = (DetailCtx *)data;
    if (dc && dc->copy_tid) { g_source_remove(dc->copy_tid); dc->copy_tid = 0; }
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

    /* 详情内容允许鼠标选中复制（标题/概要/元信息/详述均可） */
    dc->w_title = gtk_label_new(NULL);
    gtk_widget_set_name(dc->w_title, "tddetailtitle");
    gtk_label_set_xalign(GTK_LABEL(dc->w_title), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(dc->w_title), TRUE);
    gtk_label_set_selectable(GTK_LABEL(dc->w_title), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(dc->w_title), 36);
    gtk_box_pack_start(GTK_BOX(root), dc->w_title, FALSE, FALSE, 0);

    dc->w_sum = gtk_label_new("");
    gtk_widget_set_name(dc->w_sum, "tddetailsum");
    gtk_label_set_xalign(GTK_LABEL(dc->w_sum), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(dc->w_sum), TRUE);
    gtk_label_set_selectable(GTK_LABEL(dc->w_sum), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(dc->w_sum), 40);
    gtk_box_pack_start(GTK_BOX(root), dc->w_sum, FALSE, FALSE, 0);

    dc->w_meta = gtk_label_new("");
    gtk_widget_set_name(dc->w_meta, "tddetailmeta");
    gtk_label_set_xalign(GTK_LABEL(dc->w_meta), 0.0);
    gtk_label_set_selectable(GTK_LABEL(dc->w_meta), TRUE);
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
    gtk_label_set_selectable(GTK_LABEL(dc->w_body), TRUE);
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

    GtkWidget *copy = gtk_dialog_add_button(GTK_DIALOG(dlg), "复制内容", GTK_RESPONSE_NONE);
    gtk_widget_set_name(copy, "tdcopybtn");
    g_signal_connect(copy, "clicked", G_CALLBACK(on_detail_copy), dc);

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
    double scale = d->tv ? todoview_get(d->tv)->check_scale : 1.0;
    char *text = theme_make_dialog_css_scale(t, scale);
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, text, -1, NULL);
    g_free(text);
    if (scr)
        gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(css),
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    d->css = css;
    snprintf(d->theme, sizeof(d->theme), "%s", t->id);
    d->check_scale = scale;
}

void tododlg_refresh_theme(TodoDlg *d, const char *id) {
    if (!d) return;
    const Theme *t = theme_by_id(id ? id : theme_saved_id());
    double scale = d->tv ? todoview_get(d->tv)->check_scale : 1.0;
    if (strcmp(d->theme, t->id) == 0 && d->css &&
        (d->check_scale - scale) > -0.01 && (d->check_scale - scale) < 0.01) return;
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

/* 一行清单项（条目 + 归属日期），用于分组展示与统计 */
typedef struct {
    const TodoItem *it;
    char date[16];
} TodoRow;

static void todo_row_free(gpointer p) { g_free(p); }

/* 范围起止（含端点） */
static void range_bounds(TodoDlg *d, char *start, char *end) {
    int y = 2026, m = 12, dd = 24;
    sscanf(d->date, "%d-%d-%d", &y, &m, &dd);
    if (y < 1900) y = 1900;
    if (y > 9999) y = 9999;
    if (m < 1) m = 1;
    if (m > 12) m = 12;
    switch (d->range_mode) {
    case 1: {   /* 本周：周日为一周起点 */
        GDateTime *dt = g_date_time_new_local(y, m, dd, 12, 0, 0);
        int wd = dt ? g_date_time_get_day_of_week(dt) % 7 : 0;
        if (dt) g_date_time_unref(dt);
        char s[16];
        todo_date_shift(d->date, -wd, s, sizeof(s));
        snprintf(start, 16, "%s", s);
        todo_date_shift(s, 6, end, 16);
        break;
    }
    case 2: {   /* 本月 */
        snprintf(start, 16, "%04d-%02d-01", y, m);
        static const int dm[] = {31,28,31,30,31,30,31,31,30,31,30,31};
        int days = (m >= 1 && m <= 12) ? dm[m - 1] : 31;
        if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) days = 29;
        snprintf(end, 16, "%04d-%02d-%02d", y, m, days);
        break;
    }
    case 3:     /* 本年 */
        snprintf(start, 16, "%04d-01-01", y);
        snprintf(end, 16, "%04d-12-31", y);
        break;
    case 4:     /* 全部 */
        snprintf(start, 16, "0000-01-01");
        snprintf(end, 16, "9999-12-31");
        break;
    default:    /* 当天 */
        snprintf(start, 16, "%s", d->date);
        snprintf(end, 16, "%s", d->date);
        break;
    }
}

/* 按范围前后翻一段 */
static void date_step_range(char *date, int mode, int delta) {
    int step = 1;
    if (mode == 1) step = 7;
    else if (mode == 4) return;
    if (mode == 2 || mode == 3) {
        int y = 2026, m = 12, dd = 24;
        sscanf(date, "%d-%d-%d", &y, &m, &dd);
        if (y < 1900) y = 1900;
        if (y > 9999) y = 9999;
        if (m < 1) m = 1;
        if (m > 12) m = 12;
        if (dd < 1) dd = 1;
        if (dd > 31) dd = 31;
        if (mode == 2) {
            m += delta;
            while (m < 1) { m += 12; y--; }
            while (m > 12) { m -= 12; y++; }
            if (y < 1900) y = 1900;
            if (y > 9999) y = 9999;
            static const int dm[] = {31,28,31,30,31,30,31,31,30,31,30,31};
            int days = (m >= 1 && m <= 12) ? dm[m - 1] : 31;
            if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) days = 29;
            if (dd > days) dd = days;
            char tmp[16];
            snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", y, m, dd);
            memcpy(date, tmp, 16);
        } else {
            y += delta;
            if (y < 1900) y = 1900;
            if (y > 9999) y = 9999;
            char tmp[16];
            snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", y, m, dd);
            memcpy(date, tmp, 16);
        }
        return;
    }
    char buf[16];
    todo_date_shift(date, step * delta, buf, sizeof(buf));
    snprintf(date, 16, "%s", buf);
}

/* 关键字匹配标题/概要/详述（UTF-8 大小写不敏感） */
static gboolean match_keyword(const TodoItem *it, const char *kw) {
    if (!kw || !kw[0]) return TRUE;
    char *needle = g_utf8_casefold(kw, -1);
    if (!needle) return TRUE;
    const char *fields[3] = { it->title, it->summary, it->detail ? it->detail : "" };
    gboolean hit = FALSE;
    for (int i = 0; i < 3 && !hit; i++) {
        char *hay = g_utf8_casefold(fields[i], -1);
        if (hay && strstr(hay, needle)) hit = TRUE;
        g_free(hay);
    }
    g_free(needle);
    return hit;
}

/* 条目是否落在 [start,end]（循环任务按区间内任一天激活判断） */
static gboolean item_in_range(TodoDlg *d, const TodoItem *it,
                              const char *start, const char *end,
                              GHashTable *cal_cache) {
    if (it->type != TODO_RECURRING) {
        const char *a = it->date;
        const char *b = (it->type == TODO_LONGTERM && it->due_date[0])
                        ? it->due_date : it->date;
        return strcmp(a, end) <= 0 && strcmp(b, start) >= 0;
    }
    if (strcmp(start, "0000-01-01") == 0) return TRUE;  /* 全部范围：循环每年都有 */
    char cur[16];
    snprintf(cur, sizeof(cur), "%s", start);
    if (strcmp(cur, end) > 0) return FALSE;
    while (strcmp(cur, end) <= 0) {
        char *cj = cal_cache ? g_hash_table_lookup(cal_cache, cur) : NULL;
        char *owned = NULL;
        if (!cj && d->engine) {
            owned = engine_cal_json(d->engine, cur);
            cj = owned;
            if (cal_cache && cj) g_hash_table_insert(cal_cache, g_strdup(cur), cj);
            else g_free(owned);
        }
        if (todo_recurring_active(it, cj)) return TRUE;
        char next[16];
        todo_date_shift(cur, 1, next, sizeof(next));
        snprintf(cur, sizeof(cur), "%s", next);
    }
    return FALSE;
}

/* 收集当前范围 + 搜索 + 过滤后的清单，按日期升序、未完成在前 */
static GPtrArray *collect_rows(TodoDlg *d, char *start, char *end) {
    GPtrArray *rows = g_ptr_array_new_with_free_func(todo_row_free);
    if (!d || !d->store) return rows;
    todo_reload_if_changed(d->store);
    range_bounds(d, start, end);

    GHashTable *cal_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    int n = todo_count(d->store);
    for (int i = 0; i < n; i++) {
        const TodoItem *it = todo_get(d->store, i);
        if (!it) continue;
        if (d->filter_type >= 0 && (int)it->type != d->filter_type) continue;
        if (d->filter_done >= 0 && (it->done ? 1 : 0) != d->filter_done) continue;
        if (!match_keyword(it, d->keyword)) continue;
        if (!item_in_range(d, it, start, end, cal_cache)) continue;
        TodoRow *r = g_new0(TodoRow, 1);
        r->it = it;
        /* 循环任务归属日期取区间内第一个激活日；其余取起始日 */
        if (it->type == TODO_RECURRING) {
            char cur[16];
            snprintf(cur, sizeof(cur), "%s", start);
            while (strcmp(cur, end) <= 0) {
                char *cj = g_hash_table_lookup(cal_cache, cur);
                char *owned = NULL;
                if (!cj && d->engine) {
                    owned = engine_cal_json(d->engine, cur);
                    cj = owned;
                    if (cj) g_hash_table_insert(cal_cache, g_strdup(cur), cj);
                    else g_free(owned);
                }
                if (todo_recurring_active(it, cj)) break;
                char next[16];
                todo_date_shift(cur, 1, next, sizeof(next));
                snprintf(cur, sizeof(cur), "%s", next);
            }
            snprintf(r->date, sizeof(r->date), "%s", cur);
        } else {
            snprintf(r->date, sizeof(r->date), "%s", it->date);
        }
        g_ptr_array_add(rows, r);
    }
    g_hash_table_destroy(cal_cache);

    /* 稳定排序：日期升序，同日未完成在前，组内保持原顺序 */
    for (guint i = 1; i < rows->len; i++) {
        TodoRow *key = g_ptr_array_index(rows, i);
        guint j = i;
        while (j > 0) {
            TodoRow *prev = g_ptr_array_index(rows, j - 1);
            int cd = strcmp(prev->date, key->date);
            gboolean less = (cd > 0) || (cd == 0 && prev->it->done && !key->it->done);
            if (!less) break;
            g_ptr_array_index(rows, j) = prev;
            j--;
        }
        g_ptr_array_index(rows, j) = key;
    }
    return rows;
}

static void update_header(TodoDlg *d) {
    if (!d || !d->date_label) return;
    const char *wk[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    int wd = 0;
    {
        int y = 2026, m = 12, dd = 24;
        if (sscanf(d->date, "%d-%d-%d", &y, &m, &dd) == 3) {
            GDateTime *dt = g_date_time_new_local(y, m, dd, 12, 0, 0);
            if (dt) { wd = g_date_time_get_day_of_week(dt) % 7; g_date_time_unref(dt); }
        }
    }
    char today[16], s[16], e[16];
    todo_date_today(today, sizeof(today));
    range_bounds(d, s, e);
    char buf[128];
    if (d->range_mode == 0)
        snprintf(buf, sizeof(buf), "%s %s%s", d->date, wk[wd],
                 strcmp(d->date, today) == 0 ? " · 今天" : "");
    else if (d->range_mode == 4)
        snprintf(buf, sizeof(buf), "全部日期 · %s %s", d->date, wk[wd]);
    else
        snprintf(buf, sizeof(buf), "%s ～ %s", s, e);
    gtk_label_set_text(GTK_LABEL(d->date_label), buf);

    const char *prev_txt[] = {"‹ 前一天", "‹ 上一周", "‹ 上一月", "‹ 上一年", "‹"};
    const char *next_txt[] = {"后一天 ›", "下一周 ›", "下一月 ›", "下一年 ›", "›"};
    if (d->prev_btn) {
        gtk_button_set_label(GTK_BUTTON(d->prev_btn), prev_txt[d->range_mode]);
        gtk_widget_set_visible(d->prev_btn, d->range_mode != 4);
    }
    if (d->next_btn) {
        gtk_button_set_label(GTK_BUTTON(d->next_btn), next_txt[d->range_mode]);
        gtk_widget_set_visible(d->next_btn, d->range_mode != 4);
    }

    GPtrArray *rows = collect_rows(d, s, e);
    int total = (int)rows->len, done = 0;
    for (guint i = 0; i < rows->len; i++) {
        TodoRow *r = g_ptr_array_index(rows, i);
        if (r->it->done) done++;
    }
    g_ptr_array_free(rows, TRUE);
    snprintf(buf, sizeof(buf), "共 %d 项 · 完成 %d 项 · 未完成 %d 项",
             total, done, total - done);
    gtk_label_set_text(GTK_LABEL(d->count_label), buf);
    if (d->batch_count) {
        snprintf(buf, sizeof(buf), "已选 %u 项", d->selected ? d->selected->len : 0);
        gtk_label_set_text(GTK_LABEL(d->batch_count), buf);
    }
}

/* ---- 清单行回调 ---- */

static gboolean selected_has_id(TodoDlg *d, const char *id) {
    if (!d || !d->selected || !id) return FALSE;
    for (guint i = 0; i < d->selected->len; i++)
        if (strcmp((const char *)g_ptr_array_index(d->selected, i), id) == 0) return TRUE;
    return FALSE;
}

static void on_row_check(GtkButton *b, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "tid");
    if (!id) return;
    if (d->batch_mode) {
        if (!d->selected) d->selected = g_ptr_array_new_with_free_func(g_free);
        if (selected_has_id(d, id)) {
            for (guint i = 0; i < d->selected->len; i++) {
                if (strcmp((const char *)g_ptr_array_index(d->selected, i), id) == 0) {
                    g_ptr_array_remove_index(d->selected, i);
                    break;
                }
            }
        } else {
            g_ptr_array_add(d->selected, g_strdup(id));
        }
        queue_rebuild(d);
        return;
    }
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
    if (d->e_done_at)
        gtk_entry_set_text(GTK_ENTRY(d->e_done_at), it->done_at);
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

    char s[16], e[16];
    GPtrArray *arr = collect_rows(d, s, e);
    if (arr->len == 0) {
        const char *msg = (d->keyword[0] || d->filter_type >= 0 || d->filter_done >= 0)
            ? "当前范围内没有符合条件的待办。可调整搜索关键字或过滤条件。"
            : "当前范围内还没有待办。可在上方快速添加，或在右侧填表单后点「保存」。";
        GtkWidget *em = gtk_label_new(msg);
        gtk_widget_set_name(em, "tdempty");
        gtk_label_set_xalign(GTK_LABEL(em), 0.0);
        gtk_label_set_line_wrap(GTK_LABEL(em), TRUE);
        gtk_widget_set_margin_top(em, 8);
        gtk_box_pack_start(GTK_BOX(d->list), em, FALSE, FALSE, 0);
        gtk_widget_show_all(d->list);
        g_ptr_array_free(arr, TRUE);
        update_header(d);
        return;
    }

    /* 列表里每行都用同一份显示配置，循环外取一次即可 */
    const TodoViewCfg *tvc_cached = todoview_get(d->tv);
    static const char *wk[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char last_date[16] = "";
    for (guint i = 0; i < arr->len; i++) {
        TodoRow *r = g_ptr_array_index(arr, i);
        const TodoItem *it = r->it;

        /* 多日范围按日期分组，每天一个日期小标题 */
        if (d->range_mode != 0 && strcmp(r->date, last_date) != 0) {
            snprintf(last_date, sizeof(last_date), "%s", r->date);
            int y = 2026, m = 12, dd = 24, wd = 0;
            if (sscanf(r->date, "%d-%d-%d", &y, &m, &dd) == 3) {
                GDateTime *dt = g_date_time_new_local(y, m, dd, 12, 0, 0);
                if (dt) { wd = g_date_time_get_day_of_week(dt) % 7; g_date_time_unref(dt); }
            }
            char hbuf[80];
            snprintf(hbuf, sizeof(hbuf), "%s %s", r->date, wk[wd]);
            GtkWidget *dh = gtk_label_new(hbuf);
            gtk_widget_set_name(dh, "tddatehead");
            gtk_label_set_xalign(GTK_LABEL(dh), 0.0);
            gtk_widget_set_margin_top(dh, i ? 8 : 2);
            gtk_box_pack_start(GTK_BOX(d->list), dh, FALSE, FALSE, 0);
        }

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_name(row, "tdrow");

        gboolean picked = d->batch_mode && selected_has_id(d, it->id);
        GtkWidget *chk = gtk_button_new_with_label(
            d->batch_mode ? (picked ? "✓" : "") : (it->done ? "✓" : ""));
        gtk_widget_set_name(chk, "tdcheck");
        if (d->batch_mode ? picked : it->done)
            gtk_style_context_add_class(gtk_widget_get_style_context(chk),
                                        d->batch_mode ? "sel" : "done");
        gtk_widget_set_valign(chk, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(chk,
            d->batch_mode ? (picked ? "取消选中此项" : "选中此项以批量操作")
                          : (it->done ? "点击标记为未完成" : "点击标记为已完成"));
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

        if (!d->batch_mode) {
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
        }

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
    if (d->e_done_at) gtk_entry_set_text(GTK_ENTRY(d->e_done_at), "");
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->e_detail));
    gtk_text_buffer_set_text(tb, "", -1);
    gtk_button_set_label(GTK_BUTTON(d->btn_save), "保存");
    gtk_widget_set_visible(d->btn_cancel, FALSE);
    gtk_label_set_text(GTK_LABEL(d->status),
        "填好标题后点「保存」；标题栏回车或 Ctrl+Enter 也可保存");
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
    snprintf(buf, sizeof(buf), "%s", d->date);
    date_step_range(buf, d->range_mode, -1);
    set_date(d, buf);
}

static void on_next_day(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    char buf[16];
    snprintf(buf, sizeof(buf), "%s", d->date);
    date_step_range(buf, d->range_mode, 1);
    set_date(d, buf);
}

/* ---- 范围 / 搜索 / 过滤 ---- */

static void on_range_changed(GtkComboBox *cb, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    d->range_mode = gtk_combo_box_get_active(cb);
    if (d->range_mode < 0 || d->range_mode > 4) d->range_mode = 0;
    rebuild_list(d);
}

static void on_search_changed(GtkEntry *e, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    const char *t = gtk_entry_get_text(e);
    snprintf(d->keyword, sizeof(d->keyword), "%s", t ? t : "");
    rebuild_list(d);
}

static void on_filter_changed(GtkComboBox *cb, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    if (cb == GTK_COMBO_BOX(d->cb_filter_type))
        d->filter_type = gtk_combo_box_get_active(cb) - 1;  /* 0=全部 → -1 */
    else if (cb == GTK_COMBO_BOX(d->cb_filter_done))
        d->filter_done = gtk_combo_box_get_active(cb) - 1;
    rebuild_list(d);
}

/* ---- 批量管理 ---- */

static void clear_batch_selection(TodoDlg *d) {
    if (d->selected) {
        g_ptr_array_free(d->selected, TRUE);
        d->selected = NULL;
    }
}

static void on_batch_toggled(GtkButton *b, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    d->batch_mode = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(b));
    if (!d->batch_mode) clear_batch_selection(d);
    if (d->batch_bar) {
        gtk_widget_set_visible(d->batch_bar, d->batch_mode);
        /* batch_bar 设了 no_show_all，show_all(bar) 不会递归子控件；
         * 逐个子控件 show_all 才能让批量按钮显现。 */
        if (d->batch_mode) {
            GList *ch = gtk_container_get_children(GTK_CONTAINER(d->batch_bar));
            for (GList *i = ch; i; i = i->next)
                gtk_widget_show_all(GTK_WIDGET(i->data));
            g_list_free(ch);
        }
    }
    gtk_button_set_label(b, d->batch_mode ? "退出批量" : "批量管理");
    rebuild_list(d);
}

static void on_batch_all(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    char s[16], e[16];
    GPtrArray *rows = collect_rows(d, s, e);
    gboolean all = d->selected && d->selected->len == rows->len && rows->len > 0;
    clear_batch_selection(d);
    if (!all) {
        d->selected = g_ptr_array_new_with_free_func(g_free);
        for (guint i = 0; i < rows->len; i++) {
            TodoRow *r = g_ptr_array_index(rows, i);
            g_ptr_array_add(d->selected, g_strdup(r->it->id));
        }
    }
    g_ptr_array_free(rows, TRUE);
    rebuild_list(d);
}

static void on_batch_mark(GtkButton *b, gpointer data) {
    TodoDlg *d = (TodoDlg *)data;
    gboolean done = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "mark_done"));
    if (!d->selected || d->selected->len == 0) return;
    for (guint i = 0; i < d->selected->len; i++)
        todo_set_done(d->store, (const char *)g_ptr_array_index(d->selected, i), done);
    clear_batch_selection(d);
    dlg_notify(d);
}

static void on_batch_delete(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    if (!d->selected || d->selected->len == 0) return;
    char msg[128];
    snprintf(msg, sizeof(msg), "确定删除选中的 %u 项待办？此操作不可撤销。",
             d->selected->len);
    GtkWidget *q = gtk_message_dialog_new(GTK_WINDOW(d->win),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_QUESTION, GTK_BUTTONS_OK_CANCEL, "%s", msg);
    gtk_window_set_title(GTK_WINDOW(q), "批量删除待办");
    gboolean ok = (gtk_dialog_run(GTK_DIALOG(q)) == GTK_RESPONSE_OK);
    gtk_widget_destroy(q);
    if (!ok) return;
    for (guint i = 0; i < d->selected->len; i++) {
        const char *id = (const char *)g_ptr_array_index(d->selected, i);
        if (strcmp(d->editing_id, id) == 0) clear_form(d);
        todo_remove(d->store, id);
    }
    clear_batch_selection(d);
    gtk_label_set_text(GTK_LABEL(d->status), "已批量删除所选待办");
    dlg_notify(d);
}

static gboolean valid_hhmm(const char *s) {
    if (!s || strlen(s) != 5 || s[2] != ':') return FALSE;
    for (int i = 0; i < 5; i++) if (i != 2 && !g_ascii_isdigit(s[i])) return FALSE;
    int hh = (s[0] - '0') * 10 + (s[1] - '0');
    int mm = (s[3] - '0') * 10 + (s[4] - '0');
    return hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59;
}

static void on_batch_due(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    if (!d->selected || d->selected->len == 0) return;
    GtkWidget *q = gtk_dialog_new_with_buttons("批量修改结束日期 / 时间",
        GTK_WINDOW(d->win), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "取消", GTK_RESPONSE_CANCEL, "应用", GTK_RESPONSE_OK, NULL);
    gtk_window_set_default_size(GTK_WINDOW(q), 320, -1);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(q));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_box_pack_start(GTK_BOX(area), box, TRUE, TRUE, 0);

    GtkWidget *l1 = gtk_label_new(
        "留空表示不改。当日任务改归属日，长期任务改终止日；循环任务将跳过。");
    gtk_label_set_xalign(GTK_LABEL(l1), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(l1), TRUE);
    gtk_box_pack_start(GTK_BOX(box), l1, FALSE, FALSE, 0);

    GtkWidget *l2 = gtk_label_new("结束日期 YYYY-MM-DD");
    gtk_label_set_xalign(GTK_LABEL(l2), 0.0);
    gtk_box_pack_start(GTK_BOX(box), l2, FALSE, FALSE, 0);
    GtkWidget *ed = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(ed), "YYYY-MM-DD（可留空）");
    gtk_entry_set_max_length(GTK_ENTRY(ed), 10);
    gtk_box_pack_start(GTK_BOX(box), ed, FALSE, FALSE, 0);

    GtkWidget *l3 = gtk_label_new("截止时刻 HH:MM");
    gtk_label_set_xalign(GTK_LABEL(l3), 0.0);
    gtk_box_pack_start(GTK_BOX(box), l3, FALSE, FALSE, 0);
    GtkWidget *et = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(et), "HH:MM（可留空）");
    gtk_entry_set_max_length(GTK_ENTRY(et), 5);
    gtk_box_pack_start(GTK_BOX(box), et, FALSE, FALSE, 0);
    gtk_widget_show_all(q);

    if (gtk_dialog_run(GTK_DIALOG(q)) != GTK_RESPONSE_OK) {
        gtk_widget_destroy(q);
        return;
    }
    const char *date_txt = gtk_entry_get_text(GTK_ENTRY(ed));
    const char *time_txt = gtk_entry_get_text(GTK_ENTRY(et));
    gboolean has_date = date_txt && date_txt[0];
    gboolean has_time = time_txt && time_txt[0];
    if (has_date && !todo_valid_date(date_txt)) {
        gtk_label_set_text(GTK_LABEL(d->status), "日期格式无效，应为 YYYY-MM-DD");
        gtk_widget_destroy(q);
        return;
    }
    if (has_time && !valid_hhmm(time_txt)) {
        gtk_label_set_text(GTK_LABEL(d->status), "时刻格式无效，应为 HH:MM");
        gtk_widget_destroy(q);
        return;
    }
    if (!has_date && !has_time) {
        gtk_label_set_text(GTK_LABEL(d->status), "未填写任何要修改的日期或时间");
        gtk_widget_destroy(q);
        return;
    }

    int changed = 0, skipped = 0;
    for (guint i = 0; i < d->selected->len; i++) {
        const char *id = (const char *)g_ptr_array_index(d->selected, i);
        const TodoItem *it = todo_find_ptr(d->store, id);
        if (!it) continue;
        if (it->type == TODO_RECURRING) { skipped++; continue; }
        TodoExtra x;
        todo_extra_default(&x);
        x.type = it->type;
        snprintf(x.date, sizeof(x.date), "%s", it->date);
        snprintf(x.due_date, sizeof(x.due_date), "%s", it->due_date);
        snprintf(x.due_hhmm, sizeof(x.due_hhmm), "%s", it->due_hhmm);
        x.cal = it->cal;
        snprintf(x.from_md, sizeof(x.from_md), "%s", it->from_md);
        snprintf(x.to_md, sizeof(x.to_md), "%s", it->to_md);
        if (has_date) {
            if (it->type == TODO_LONGTERM)
                snprintf(x.due_date, sizeof(x.due_date), "%s", date_txt);
            else
                snprintf(x.date, sizeof(x.date), "%s", date_txt);
        }
        if (has_time) snprintf(x.due_hhmm, sizeof(x.due_hhmm), "%s", time_txt);
        if (todo_update_full(d->store, id, it->title, it->summary,
                             it->detail ? it->detail : "", &x))
            changed++;
    }
    gtk_widget_destroy(q);
    clear_batch_selection(d);
    char msg[128];
    snprintf(msg, sizeof(msg), "已修改 %d 项结束日期 / 时间%s", changed,
             skipped ? "（跳过循环任务）" : "");
    gtk_label_set_text(GTK_LABEL(d->status), msg);
    dlg_notify(d);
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

static void on_fill_done_now(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    char buf[32];
    todo_now_stamp(buf, sizeof(buf));
    if (d->e_done_at) gtk_entry_set_text(GTK_ENTRY(d->e_done_at), buf);
}

static void on_clear_done_at(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    if (d->e_done_at) gtk_entry_set_text(GTK_ENTRY(d->e_done_at), "");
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

    const char *done_at = d->e_done_at
                          ? gtk_entry_get_text(GTK_ENTRY(d->e_done_at)) : "";
    if (done_at[0]) {
        char datepart[16] = "";
        g_snprintf(datepart, sizeof(datepart), "%.10s", done_at);
        int h = 0, mi = 0, sec = 0;
        char sep = 0;
        int n = sscanf(done_at + 10, "%c%2d:%2d:%2d", &sep, &h, &mi, &sec);
        if (!todo_valid_date(datepart) || (sep != 'T' && sep != ' ') ||
            n < 3 || h < 0 || h > 23 || mi < 0 || mi > 59 || sec < 0 || sec > 59) {
            gtk_label_set_text(GTK_LABEL(d->status),
                "完成时间格式应为 YYYY-MM-DD HH:MM:SS（留空表示未完成）");
            gtk_widget_grab_focus(d->e_done_at);
            return;
        }
    }

    const char *summary = gtk_entry_get_text(GTK_ENTRY(d->e_summary));
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->e_detail));
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(tb, &s, &e);
    char *detail = gtk_text_buffer_get_text(tb, &s, &e, FALSE);

    gboolean ok;
    char *saved_id = NULL;
    if (d->editing_id[0]) {
        ok = todo_update_full(d->store, d->editing_id, t, summary, detail, &x);
        saved_id = ok ? g_strdup(d->editing_id) : NULL;
        gtk_label_set_text(GTK_LABEL(d->status), ok ? "修改已保存" : "保存失败：条目不存在");
    } else {
        saved_id = todo_add_full(d->store, t, summary, detail, &x);
        ok = saved_id != NULL;
        gtk_label_set_text(GTK_LABEL(d->status), ok ? "已添加" : "添加失败");
    }
    if (ok && saved_id) todo_set_done_at(d->store, saved_id, done_at);
    g_free(saved_id);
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

/* 左侧「快速添加」：输入标题 + 回车（或点＋添加）即刻建一条当日任务，
 * 不需要填写类型/日期/详述；需要更多字段时仍可用右侧完整表单。 */
static void quick_add(TodoDlg *d) {
    if (!d || !d->e_quick) return;
    const char *raw = gtk_entry_get_text(GTK_ENTRY(d->e_quick));
    char t[256];
    todo_oneline(raw, t, sizeof(t));
    if (!t[0]) {
        gtk_label_set_text(GTK_LABEL(d->status), "请输入待办标题");
        gtk_widget_grab_focus(d->e_quick);
        return;
    }
    TodoExtra x;
    todo_extra_default(&x);
    x.type = TODO_DAILY;
    snprintf(x.date, sizeof(x.date), "%s", d->date);
    char *id = todo_add_full(d->store, t, "", "", &x);
    if (!id) {
        gtk_label_set_text(GTK_LABEL(d->status), "快速添加失败");
        return;
    }
    g_free(id);
    char msg[420];
    snprintf(msg, sizeof(msg), "已快速添加「%s」到 %s，可在右侧表单补充概要与详述",
             t, d->date);
    gtk_label_set_text(GTK_LABEL(d->status), msg);
    gtk_entry_set_text(GTK_ENTRY(d->e_quick), "");
    rebuild_list(d);
    update_header(d);
    if (d->changed_cb) d->changed_cb(d->cb_data);
    gtk_widget_grab_focus(d->e_quick);
}

static void on_quick_add(GtkButton *b, gpointer data) {
    (void)b;
    quick_add((TodoDlg *)data);
}

static void on_quick_activate(GtkEntry *e, gpointer data) {
    (void)e;
    quick_add((TodoDlg *)data);
}

/* 详述区 Ctrl+Enter 保存（Enter 仍用于换行） */
static gboolean on_detail_key(GtkWidget *w, GdkEventKey *ev, gpointer data) {
    if (ev->state & GDK_CONTROL_MASK && (ev->keyval == GDK_KEY_Return ||
                                         ev->keyval == GDK_KEY_KP_Enter)) {
        on_save(NULL, data);
        return TRUE;
    }
    return FALSE;
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e; (void)data;
    gtk_widget_hide(w);
    return TRUE;
}

/* 当前查看日的历法 JSON（循环任务区间判断用；无引擎时只按公历） */

void tododlg_set_engine(TodoDlg *d, Engine *e) {
    if (!d) return;
    d->engine = e;
    rebuild_list(d);
}

/* ---- 导出（按创建时间 / 完成时间 / 最终期限 / 类型 / 状态） ---- */

static GtkWidget *export_form_row(GtkWidget *box, const char *label, GtkWidget *w) {
    GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *l = gtk_label_new(label);
    gtk_widget_set_size_request(l, 100, -1);
    gtk_label_set_xalign(GTK_LABEL(l), 1.0);
    gtk_box_pack_start(GTK_BOX(r), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(r), w, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), r, FALSE, FALSE, 0);
    return r;
}

static void on_export_todos(GtkButton *b, gpointer data) {
    (void)b;
    TodoDlg *d = (TodoDlg *)data;
    GtkWidget *dlg = gtk_dialog_new_with_buttons("导出待办事项",
        GTK_WINDOW(d->win), GTK_DIALOG_MODAL,
        "取消", GTK_RESPONSE_CANCEL, "导出…", GTK_RESPONSE_OK, NULL);
    gtk_widget_set_name(dlg, "sdroot");
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 14);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dlg))), box);

    GtkWidget *cb_time = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_time), "不按时间筛选");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_time), "按创建时间");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_time), "按完成时间");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_time), "按最终期限");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_time), "按归属日期");
    gtk_combo_box_set_active(GTK_COMBO_BOX(cb_time), 0);
    export_form_row(box, "时间维度", cb_time);

    GtkWidget *e_from = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(e_from), "YYYY-MM-DD（含，可留空）");
    export_form_row(box, "起始日期", e_from);
    GtkWidget *e_to = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(e_to), "YYYY-MM-DD（含，可留空）");
    export_form_row(box, "截止日期", e_to);

    GtkWidget *cb_type = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_type), "全部类型");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_type), "当日任务");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_type), "长期任务");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_type), "循环任务");
    gtk_combo_box_set_active(GTK_COMBO_BOX(cb_type), 0);
    export_form_row(box, "任务类型", cb_type);

    GtkWidget *cb_done = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_done), "全部状态");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_done), "未完成");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_done), "已完成");
    gtk_combo_box_set_active(GTK_COMBO_BOX(cb_done), 0);
    export_form_row(box, "完成状态", cb_done);

    GtkWidget *cb_fmt = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_fmt), "Markdown (.md)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_fmt), "CSV (.csv)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_fmt), "JSON (.json)");
    gtk_combo_box_set_active(GTK_COMBO_BOX(cb_fmt), 0);
    export_form_row(box, "文件格式", cb_fmt);

    GtkWidget *hint = gtk_label_new(
        "按时间筛选需同时选择「时间维度」并填写起始或截止日期；留空则导出全部。");
    gtk_widget_set_name(hint, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0);
    gtk_box_pack_start(GTK_BOX(box), hint, FALSE, FALSE, 4);

    gtk_widget_show_all(dlg);
    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    int ti = gtk_combo_box_get_active(GTK_COMBO_BOX(cb_time));
    int type_i = gtk_combo_box_get_active(GTK_COMBO_BOX(cb_type));
    int done_i = gtk_combo_box_get_active(GTK_COMBO_BOX(cb_done));
    int fmt_i = gtk_combo_box_get_active(GTK_COMBO_BOX(cb_fmt));
    char *from = gtk_entry_get_text(GTK_ENTRY(e_from))
                 ? g_strdup(gtk_entry_get_text(GTK_ENTRY(e_from))) : NULL;
    char *to = gtk_entry_get_text(GTK_ENTRY(e_to))
               ? g_strdup(gtk_entry_get_text(GTK_ENTRY(e_to))) : NULL;
    gtk_widget_destroy(dlg);
    if (resp != GTK_RESPONSE_OK) { g_free(from); g_free(to); return; }

    if ((from && from[0] && !todo_valid_date(from)) ||
        (to && to[0] && !todo_valid_date(to))) {
        GtkWidget *msg = gtk_message_dialog_new(GTK_WINDOW(d->win),
            GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
            "日期格式应为 YYYY-MM-DD");
        gtk_dialog_run(GTK_DIALOG(msg));
        gtk_widget_destroy(msg);
        g_free(from); g_free(to);
        return;
    }

    static const char *fields[] = {"", "created", "done_at", "due_date", "date"};
    static const char *exts[] = {"md", "csv", "json"};
    TodoExportFilter f = {0};
    f.time_field = fields[CLAMP(ti, 0, 4)];
    f.from = from;
    f.to = to;
    f.type = type_i - 1;   /* -1=全部 */
    f.done = done_i - 1;   /* -1=全部 */
    char *stamp = export_date_stamp();
    char *def = g_strdup_printf("luntib-todos-%s.%s",
                                stamp ? stamp : "export", exts[CLAMP(fmt_i, 0, 2)]);
    char *path = export_choose_path(GTK_WINDOW(d->win), "保存导出的待办事项", def);
    g_free(def); g_free(stamp);
    if (path) {
        char *content = todo_export(d->store, &f, (TodoExportFormat)CLAMP(fmt_i, 0, 2));
        if (export_write_file(path, content, d->win)) {
            char msg[256];
            snprintf(msg, sizeof(msg), "已导出待办事项到：%s", path);
            gtk_label_set_text(GTK_LABEL(d->status), msg);
        }
        g_free(content);
        g_free(path);
    }
    g_free(from); g_free(to);
}

/* ---- 创建 ---- */

TodoDlg *tododlg_create(TodoStore *store,
                        void (*changed_cb)(void *), void *cb_data) {
    TodoDlg *d = g_new0(TodoDlg, 1);
    d->store = store;
    d->tv = todoview_new(NULL);
    d->changed_cb = changed_cb;
    d->cb_data = cb_data;
    d->filter_type = -1;
    d->filter_done = -1;
    todo_date_today(d->date, sizeof(d->date));

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    d->win = win;
    apply_css(d, theme_by_id(theme_saved_id()));
    gtk_window_set_title(GTK_WINDOW(win), "待办事项");
    gtk_window_set_default_size(GTK_WINDOW(win), 860, 620);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
    gtk_window_set_icon_name(GTK_WINDOW(win), "luntib");
    g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), d);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "tdroot");
    gtk_container_add(GTK_CONTAINER(win), root);

    /* ---- 顶栏：范围切换 + 统计 ---- */
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(top, 12);
    gtk_widget_set_margin_end(top, 12);
    gtk_widget_set_margin_top(top, 8);
    gtk_widget_set_margin_bottom(top, 4);

    d->prev_btn = gtk_button_new_with_label("‹ 前一天");
    gtk_widget_set_name(d->prev_btn, "mini");
    g_signal_connect(d->prev_btn, "clicked", G_CALLBACK(on_prev_day), d);
    gtk_box_pack_start(GTK_BOX(top), d->prev_btn, FALSE, FALSE, 0);

    d->date_label = gtk_label_new("");
    gtk_widget_set_name(d->date_label, "tddatelabel");
    gtk_box_pack_start(GTK_BOX(top), d->date_label, FALSE, FALSE, 4);

    d->next_btn = gtk_button_new_with_label("后一天 ›");
    gtk_widget_set_name(d->next_btn, "mini");
    g_signal_connect(d->next_btn, "clicked", G_CALLBACK(on_next_day), d);
    gtk_box_pack_start(GTK_BOX(top), d->next_btn, FALSE, FALSE, 0);

    GtkWidget *todayb = gtk_button_new_with_label("今天");
    gtk_widget_set_name(todayb, "mini");
    g_signal_connect(todayb, "clicked", G_CALLBACK(on_today_btn), d);
    gtk_box_pack_start(GTK_BOX(top), todayb, FALSE, FALSE, 0);

    d->batch_btn = gtk_toggle_button_new_with_label("批量管理");
    gtk_widget_set_name(d->batch_btn, "tdbatchtoggle");
    g_signal_connect(d->batch_btn, "toggled", G_CALLBACK(on_batch_toggled), d);
    gtk_box_pack_end(GTK_BOX(top), d->batch_btn, FALSE, FALSE, 0);

    d->count_label = gtk_label_new("");
    gtk_widget_set_name(d->count_label, "tdcount");
    gtk_box_pack_end(GTK_BOX(top), d->count_label, FALSE, FALSE, 8);

    GtkWidget *bexp = gtk_button_new_with_label("导出…");
    gtk_widget_set_name(bexp, "mini");
    gtk_widget_set_tooltip_text(bexp,
        "导出待办：可按创建时间、完成时间、最终期限、类型与状态筛选");
    g_signal_connect(bexp, "clicked", G_CALLBACK(on_export_todos), d);
    gtk_box_pack_end(GTK_BOX(top), bexp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), top, FALSE, FALSE, 0);

    /* ---- 筛选栏：范围（天/周/月/年/全部）+ 关键字 + 类型/状态过滤 ---- */
    d->filter_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_name(d->filter_row, "tdfilterrow");
    gtk_widget_set_margin_start(d->filter_row, 12);
    gtk_widget_set_margin_end(d->filter_row, 12);
    gtk_widget_set_margin_bottom(d->filter_row, 4);

    d->cb_range = gtk_combo_box_text_new();
    gtk_widget_set_name(d->cb_range, "tdrange");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_range), "按天");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_range), "按周");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_range), "按月");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_range), "按年");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_range), "全部");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_range), 0);
    g_signal_connect(d->cb_range, "changed", G_CALLBACK(on_range_changed), d);
    gtk_box_pack_start(GTK_BOX(d->filter_row), d->cb_range, FALSE, FALSE, 0);

    d->e_search = gtk_entry_new();
    gtk_widget_set_name(d->e_search, "tdsearch");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_search),
                                   "搜索标题 / 概要 / 详述…");
    gtk_entry_set_width_chars(GTK_ENTRY(d->e_search), 20);
    g_signal_connect(d->e_search, "changed", G_CALLBACK(on_search_changed), d);
    gtk_box_pack_start(GTK_BOX(d->filter_row), d->e_search, TRUE, TRUE, 0);

    d->cb_filter_type = gtk_combo_box_text_new();
    gtk_widget_set_name(d->cb_filter_type, "tdftype");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_filter_type), "全部类型");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_filter_type), "当日任务");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_filter_type), "长期任务");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_filter_type), "循环任务");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_filter_type), 0);
    g_signal_connect(d->cb_filter_type, "changed", G_CALLBACK(on_filter_changed), d);
    gtk_box_pack_start(GTK_BOX(d->filter_row), d->cb_filter_type, FALSE, FALSE, 0);

    d->cb_filter_done = gtk_combo_box_text_new();
    gtk_widget_set_name(d->cb_filter_done, "tdfdone");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_filter_done), "全部状态");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_filter_done), "未完成");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->cb_filter_done), "已完成");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_filter_done), 0);
    g_signal_connect(d->cb_filter_done, "changed", G_CALLBACK(on_filter_changed), d);
    gtk_box_pack_start(GTK_BOX(d->filter_row), d->cb_filter_done, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), d->filter_row, FALSE, FALSE, 0);

    /* ---- 批量工具栏（进入批量模式才显示） ---- */
    d->batch_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_name(d->batch_bar, "tdbatchbar");
    gtk_widget_set_margin_start(d->batch_bar, 12);
    gtk_widget_set_margin_end(d->batch_bar, 12);
    gtk_widget_set_margin_bottom(d->batch_bar, 4);
    d->batch_count = gtk_label_new("已选 0 项");
    gtk_widget_set_name(d->batch_count, "tdbatchcount");
    gtk_box_pack_start(GTK_BOX(d->batch_bar), d->batch_count, FALSE, FALSE, 4);

    d->btn_batch_all = gtk_button_new_with_label("全选 / 取消全选");
    gtk_widget_set_name(d->btn_batch_all, "tdbatchall");
    g_signal_connect(d->btn_batch_all, "clicked", G_CALLBACK(on_batch_all), d);
    gtk_box_pack_start(GTK_BOX(d->batch_bar), d->btn_batch_all, FALSE, FALSE, 0);

    d->btn_batch_done = gtk_button_new_with_label("标记完成");
    gtk_widget_set_name(d->btn_batch_done, "tdbatchdone");
    g_object_set_data(G_OBJECT(d->btn_batch_done), "mark_done", GINT_TO_POINTER(1));
    g_signal_connect(d->btn_batch_done, "clicked", G_CALLBACK(on_batch_mark), d);
    gtk_box_pack_start(GTK_BOX(d->batch_bar), d->btn_batch_done, FALSE, FALSE, 0);

    d->btn_batch_undone = gtk_button_new_with_label("标记未完成");
    gtk_widget_set_name(d->btn_batch_undone, "tdbatchundone");
    g_object_set_data(G_OBJECT(d->btn_batch_undone), "mark_done", GINT_TO_POINTER(0));
    g_signal_connect(d->btn_batch_undone, "clicked", G_CALLBACK(on_batch_mark), d);
    gtk_box_pack_start(GTK_BOX(d->batch_bar), d->btn_batch_undone, FALSE, FALSE, 0);

    d->btn_batch_due = gtk_button_new_with_label("改结束日期 / 时间");
    gtk_widget_set_name(d->btn_batch_due, "tdbatchdue");
    g_signal_connect(d->btn_batch_due, "clicked", G_CALLBACK(on_batch_due), d);
    gtk_box_pack_start(GTK_BOX(d->batch_bar), d->btn_batch_due, FALSE, FALSE, 0);

    d->btn_batch_del = gtk_button_new_with_label("删除所选");
    gtk_widget_set_name(d->btn_batch_del, "tdbatchdel");
    g_signal_connect(d->btn_batch_del, "clicked", G_CALLBACK(on_batch_delete), d);
    gtk_box_pack_start(GTK_BOX(d->batch_bar), d->btn_batch_del, FALSE, FALSE, 0);
    gtk_widget_set_no_show_all(d->batch_bar, TRUE);
    gtk_widget_set_visible(d->batch_bar, FALSE);
    gtk_box_pack_start(GTK_BOX(root), d->batch_bar, FALSE, FALSE, 0);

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

    /* 左侧顶部：快速添加（回车即建当日待办，右侧表单留给精细编辑） */
    GtkWidget *qrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_name(qrow, "tdquickbar");
    d->e_quick = gtk_entry_new();
    gtk_widget_set_name(d->e_quick, "tdquick");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_quick),
                                   "快速添加：输入标题，回车即建当日待办…");
    gtk_entry_set_max_length(GTK_ENTRY(d->e_quick), 64);
    g_signal_connect(d->e_quick, "activate", G_CALLBACK(on_quick_activate), d);
    gtk_box_pack_start(GTK_BOX(qrow), d->e_quick, TRUE, TRUE, 0);
    d->btn_quick_add = gtk_button_new_with_label("＋ 添加");
    gtk_widget_set_name(d->btn_quick_add, "tdquickadd");
    gtk_widget_set_tooltip_text(d->btn_quick_add, "按当前查看日期立即新建一条当日待办");
    g_signal_connect(d->btn_quick_add, "clicked", G_CALLBACK(on_quick_add), d);
    gtk_box_pack_start(GTK_BOX(qrow), d->btn_quick_add, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(left), qrow, FALSE, FALSE, 0);

    GtkWidget *lsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(lsw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    d->list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_name(d->list, "tdlist");
    gtk_container_add(GTK_CONTAINER(lsw), d->list);
    gtk_box_pack_start(GTK_BOX(left), lsw, TRUE, TRUE, 0);

    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(right, "tdpanel");
    gtk_widget_set_size_request(right, 320, -1);
    gtk_box_pack_start(GTK_BOX(body), right, FALSE, FALSE, 0);

    /* 表单内容可滚动；[取消编辑][保存] 固定在滚动区外、始终可见。
     * 此前表单整列直接塞进 560px 高的窗口，末端的「保存」被裁到可视区外，
     * 让人误以为「新建待办没有保存按钮」。 */
    d->form_sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_name(d->form_sw, "tdformsw");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(d->form_sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(d->form_sw), GTK_SHADOW_NONE);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(d->form_sw), 140);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(d->form_sw), FALSE);
    GtkWidget *form = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_name(form, "tdform");
    gtk_container_add(GTK_CONTAINER(d->form_sw), form);
    gtk_box_pack_start(GTK_BOX(right), d->form_sw, TRUE, TRUE, 0);

    d->form_title = gtk_label_new("新建待办");
    gtk_widget_set_name(d->form_title, "tdformtitle");
    gtk_label_set_xalign(GTK_LABEL(d->form_title), 0.0);
    gtk_box_pack_start(GTK_BOX(form), d->form_title, FALSE, FALSE, 0);

    GtkWidget *l1 = gtk_label_new("标题（浮窗列表只显示这一行）");
    gtk_widget_set_name(l1, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(l1), 0.0);
    gtk_box_pack_start(GTK_BOX(form), l1, FALSE, FALSE, 0);
    d->e_title = gtk_entry_new();
    gtk_widget_set_name(d->e_title, "tdform_title");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_title), "例如：写周报");
    gtk_entry_set_max_length(GTK_ENTRY(d->e_title), 64);
    g_signal_connect(d->e_title, "activate", G_CALLBACK(on_save), d);
    gtk_box_pack_start(GTK_BOX(form), d->e_title, FALSE, FALSE, 0);

    GtkWidget *l2 = gtk_label_new("概要（悬停浮窗时以提示显示）");
    gtk_widget_set_name(l2, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(l2), 0.0);
    gtk_box_pack_start(GTK_BOX(form), l2, FALSE, FALSE, 0);
    d->e_summary = gtk_entry_new();
    gtk_widget_set_name(d->e_summary, "tdform_summary");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_summary), "一句话说明要做什么");
    gtk_entry_set_max_length(GTK_ENTRY(d->e_summary), 120);
    gtk_box_pack_start(GTK_BOX(form), d->e_summary, FALSE, FALSE, 0);

    /* 任务类型 */
    GtkWidget *lt = gtk_label_new("任务类型");
    gtk_widget_set_name(lt, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(lt), 0.0);
    gtk_box_pack_start(GTK_BOX(form), lt, FALSE, FALSE, 0);
    d->cb_type = gtk_combo_box_text_new();
    gtk_widget_set_name(d->cb_type, "tdtype");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_type), "daily", "当日任务（当天截止）");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_type), "longterm", "长期任务（起止日期）");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(d->cb_type), "recurring", "循环任务（每年重复）");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->cb_type), 0);
    g_signal_connect(d->cb_type, "changed", G_CALLBACK(on_type_changed), d);
    gtk_box_pack_start(GTK_BOX(form), d->cb_type, FALSE, FALSE, 0);

    GtkWidget *l3 = gtk_label_new("日期（起始日）；循环任务不用填");
    gtk_widget_set_name(l3, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(l3), 0.0);
    gtk_box_pack_start(GTK_BOX(form), l3, FALSE, FALSE, 0);
    GtkWidget *drow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d->e_date = gtk_entry_new();
    gtk_widget_set_name(d->e_date, "tdform_date");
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
    gtk_box_pack_start(GTK_BOX(form), drow, FALSE, FALSE, 0);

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
    gtk_box_pack_start(GTK_BOX(form), d->box_due, FALSE, FALSE, 0);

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
    gtk_box_pack_start(GTK_BOX(form), d->box_long, FALSE, FALSE, 0);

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
    gtk_box_pack_start(GTK_BOX(form), d->box_recur, FALSE, FALSE, 0);

    /* 完成时间：勾选复选框时自动填此刻；这里可手动补录/更正，留空=未完成 */
    GtkWidget *ldone = gtk_label_new("完成时间（可补录/更正；留空表示未完成）");
    gtk_widget_set_name(ldone, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(ldone), 0.0);
    gtk_box_pack_start(GTK_BOX(form), ldone, FALSE, FALSE, 0);
    GtkWidget *done_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d->e_done_at = gtk_entry_new();
    gtk_widget_set_name(d->e_done_at, "tdform_date");
    gtk_entry_set_width_chars(GTK_ENTRY(d->e_done_at), 19);
    gtk_entry_set_max_length(GTK_ENTRY(d->e_done_at), 19);
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_done_at), "YYYY-MM-DD HH:MM:SS");
    gtk_box_pack_start(GTK_BOX(done_row), d->e_done_at, TRUE, TRUE, 0);
    GtkWidget *bnow = gtk_button_new_with_label("此刻");
    gtk_widget_set_name(bnow, "mini");
    gtk_widget_set_tooltip_text(bnow, "把完成时间设为当前时刻");
    g_signal_connect(bnow, "clicked", G_CALLBACK(on_fill_done_now), d);
    gtk_box_pack_start(GTK_BOX(done_row), bnow, FALSE, FALSE, 0);
    GtkWidget *bclr = gtk_button_new_with_label("清除");
    gtk_widget_set_name(bclr, "mini");
    gtk_widget_set_tooltip_text(bclr, "清空完成时间（保存后标记为未完成）");
    g_signal_connect(bclr, "clicked", G_CALLBACK(on_clear_done_at), d);
    gtk_box_pack_start(GTK_BOX(done_row), bclr, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(form), done_row, FALSE, FALSE, 0);

    GtkWidget *l4 = gtk_label_new("详述（支持 Markdown）");
    gtk_widget_set_name(l4, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(l4), 0.0);
    gtk_box_pack_start(GTK_BOX(form), l4, FALSE, FALSE, 0);
    GtkWidget *dsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_name(dsw, "tdtextsw");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(dsw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(dsw, -1, 110);
    d->e_detail = gtk_text_view_new();
    gtk_widget_set_name(d->e_detail, "tdtext");
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(d->e_detail), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(d->e_detail), 6);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(d->e_detail), 6);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(d->e_detail), 6);
    g_signal_connect(d->e_detail, "key-press-event", G_CALLBACK(on_detail_key), d);
    gtk_container_add(GTK_CONTAINER(dsw), d->e_detail);
    gtk_box_pack_start(GTK_BOX(form),
                       mdi_toolbar_new(GTK_TEXT_VIEW(d->e_detail)), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(form), dsw, FALSE, FALSE, 0);

    GtkWidget *mh = gtk_label_new("支持：# 标题  **粗体**  *斜体*  `代码`\n- 列表  > 引用  ``` 代码块");
    gtk_widget_set_name(mh, "tdhint");
    gtk_label_set_xalign(GTK_LABEL(mh), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(mh), TRUE);
    gtk_box_pack_start(GTK_BOX(form), mh, FALSE, FALSE, 0);

    /* 固定操作条：无论表单怎么滚动，「保存」都在右下角一眼可见 */
    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_name(brow, "tdformactions");
    gtk_widget_set_margin_top(brow, 2);
    d->btn_cancel = gtk_button_new_with_label("取消编辑");
    gtk_widget_set_name(d->btn_cancel, "mini");
    g_signal_connect(d->btn_cancel, "clicked", G_CALLBACK(on_cancel_edit), d);
    gtk_box_pack_start(GTK_BOX(brow), d->btn_cancel, FALSE, FALSE, 0);
    d->btn_save = gtk_button_new_with_label("保存");
    gtk_widget_set_name(d->btn_save, "tdsave");
    gtk_widget_set_size_request(d->btn_save, 128, 32);
    gtk_widget_set_tooltip_text(d->btn_save, "保存当前待办（标题栏回车 / Ctrl+Enter 亦可）");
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
    clear_batch_selection(d);
    todoview_free(d->tv);
    g_free(d);
}
