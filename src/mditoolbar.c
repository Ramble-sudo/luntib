/* mditoolbar.c —— 待办详述 / 备忘录共用的 Markdown 编辑工具栏
 *
 * 所有操作只改 GtkTextBuffer 的纯文本，不动数据结构和预览渲染；
 * 每次格式动作包在一个 user_action 里，保证 Ctrl+Z 一次撤销。
 */
#include "mditoolbar.h"
#include <string.h>

/* ---------- 底层文本工具（offset 均为 UTF-8 字符序号） ---------- */

static int utf8_chars(const char *s) {
    return s ? (int)g_utf8_strlen(s, -1) : 0;
}

static char *buffer_slice(GtkTextBuffer *buf, int from, int to) {
    GtkTextIter s, e;
    gtk_text_buffer_get_iter_at_offset(buf, &s, from);
    gtk_text_buffer_get_iter_at_offset(buf, &e, to);
    return gtk_text_buffer_get_text(buf, &s, &e, FALSE);
}

static gboolean slice_equals(GtkTextBuffer *buf, int from, int to, const char *mark) {
    if (from < 0 || to > gtk_text_buffer_get_char_count(buf)) return FALSE;
    char *t = buffer_slice(buf, from, to);
    gboolean ok = (t != NULL && strcmp(t, mark) == 0);
    g_free(t);
    return ok;
}

static void delete_range(GtkTextBuffer *buf, int from, int to) {
    int n = gtk_text_buffer_get_char_count(buf);
    if (from < 0) from = 0;
    if (to > n) to = n;
    if (from >= to) return;
    GtkTextIter s, e;
    gtk_text_buffer_get_iter_at_offset(buf, &s, from);
    gtk_text_buffer_get_iter_at_offset(buf, &e, to);
    gtk_text_buffer_delete(buf, &s, &e);
}

static void insert_at(GtkTextBuffer *buf, int off, const char *txt) {
    GtkTextIter it;
    gtk_text_buffer_get_iter_at_offset(buf, &it, off);
    gtk_text_buffer_insert(buf, &it, txt, -1);
}

static void select_offsets(GtkTextBuffer *buf, int from, int to) {
    int n = gtk_text_buffer_get_char_count(buf);
    if (from < 0) from = 0;
    if (to > n) to = n;
    if (from > to) from = to;
    GtkTextIter s, e;
    gtk_text_buffer_get_iter_at_offset(buf, &s, from);
    gtk_text_buffer_get_iter_at_offset(buf, &e, to);
    gtk_text_buffer_select_range(buf, &s, &e);
}

static void place_cursor_at(GtkTextBuffer *buf, int off) {
    GtkTextIter it;
    gtk_text_buffer_get_iter_at_offset(buf, &it, off);
    gtk_text_buffer_place_cursor(buf, &it);
}

/* ---------- 格式动作 ---------- */

/* 有选区：已被同一标记包围则取消包裹，否则两端加上标记；
 * 无选区：插入「标记 + 占位文字 + 标记」并选中占位文字便于直接输入。 */
static void apply_wrap(GtkTextView *view, const char *mark, const char *placeholder) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(view);
    int mlen = utf8_chars(mark), plen = utf8_chars(placeholder);
    GtkTextIter s, e;
    gboolean has_sel = gtk_text_buffer_get_selection_bounds(buf, &s, &e);
    int a = gtk_text_iter_get_offset(&s), b = gtk_text_iter_get_offset(&e);

    gtk_text_buffer_begin_user_action(buf);
    if (has_sel && a != b) {
        /* 标记均 ASCII，mlen 即字节数；外层若还是同一字符（如 ** 内的 *），
         * 说明这是嵌套加粗而非已加斜体，不能误判为「取消包裹」。 */
        char outer_l[2] = { mark[mlen - 1], 0 };
        char outer_r[2] = { mark[0], 0 };
        if (slice_equals(buf, a - mlen, a, mark) &&
            slice_equals(buf, b, b + mlen, mark) &&
            !slice_equals(buf, a - mlen - 1, a - mlen, outer_l) &&
            !slice_equals(buf, b + mlen, b + mlen + 1, outer_r)) {
            delete_range(buf, b, b + mlen);
            delete_range(buf, a - mlen, a);
            select_offsets(buf, a - mlen, b - mlen);
        } else {
            insert_at(buf, b, mark);
            insert_at(buf, a, mark);
            select_offsets(buf, a + mlen, b + mlen);
        }
    } else {
        char *txt = g_strdup_printf("%s%s%s", mark, placeholder, mark);
        insert_at(buf, a, txt);
        g_free(txt);
        select_offsets(buf, a + mlen, a + mlen + plen);
    }
    gtk_text_buffer_end_user_action(buf);
}

/* 行首前缀：对选区覆盖的每一行（或光标所在行）加前缀；若每行都已有则移除。 */
static void apply_prefix(GtkTextView *view, const char *prefix) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(view);
    int plen = utf8_chars(prefix);
    GtkTextIter s, e;
    gtk_text_buffer_get_selection_bounds(buf, &s, &e);
    int a = gtk_text_iter_get_offset(&s), b = gtk_text_iter_get_offset(&e);
    int first_line = gtk_text_iter_get_line(&s);
    int last_line = gtk_text_iter_get_line(&e);
    if (a != b && gtk_text_iter_starts_line(&e) && last_line > first_line)
        last_line--;
    int n = last_line - first_line + 1;
    int *starts = g_new0(int, n);
    for (int i = 0; i < n; i++) {
        GtkTextIter it;
        gtk_text_buffer_get_iter_at_line(buf, &it, first_line + i);
        starts[i] = gtk_text_iter_get_offset(&it);
    }

    gboolean all = TRUE;
    for (int i = 0; i < n; i++) {
        if (!slice_equals(buf, starts[i], starts[i] + plen, prefix)) {
            all = FALSE;
            break;
        }
    }

    gtk_text_buffer_begin_user_action(buf);
    if (all) {
        for (int i = n - 1; i >= 0; i--)
            delete_range(buf, starts[i], starts[i] + plen);
        int na = (a >= starts[0] + plen) ? (a - plen) : starts[0];
        int nb = b - plen * n;
        select_offsets(buf, na, nb);
    } else {
        for (int i = n - 1; i >= 0; i--)
            insert_at(buf, starts[i], prefix);
        select_offsets(buf, a + plen, b + plen * n);
    }
    gtk_text_buffer_end_user_action(buf);
    g_free(starts);
}

static void apply_link(GtkTextView *view) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(view);
    GtkTextIter s, e;
    gboolean has_sel = gtk_text_buffer_get_selection_bounds(buf, &s, &e);
    int a = gtk_text_iter_get_offset(&s), b = gtk_text_iter_get_offset(&e);

    gtk_text_buffer_begin_user_action(buf);
    if (has_sel && a != b) {
        insert_at(buf, b, "](https://)");
        insert_at(buf, a, "[");
        int url_start = b + 3;   /* '[' + 原选区 + ']' + '(' 之后即 URL 起点 */
        select_offsets(buf, url_start, url_start + utf8_chars("https://"));
    } else {
        const char *placeholder = "链接文字";
        char *txt = g_strdup_printf("[%s](https://)", placeholder);
        insert_at(buf, a, txt);
        g_free(txt);
        select_offsets(buf, a + 1, a + 1 + utf8_chars(placeholder));
    }
    gtk_text_buffer_end_user_action(buf);
}

static void apply_hr(GtkTextView *view) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(view);
    GtkTextIter s, e;
    gtk_text_buffer_get_selection_bounds(buf, &s, &e);
    int a = gtk_text_iter_get_offset(&s), b = gtk_text_iter_get_offset(&e);

    gtk_text_buffer_begin_user_action(buf);
    delete_range(buf, a, b);
    gtk_text_buffer_get_iter_at_offset(buf, &s, a);
    gboolean at_start = gtk_text_iter_starts_line(&s);
    gboolean line_empty = at_start && gtk_text_iter_ends_line(&s);
    GString *ins = g_string_new(NULL);
    if (!at_start && !line_empty) g_string_append_c(ins, '\n');
    g_string_append(ins, "---\n");
    insert_at(buf, a, ins->str);
    place_cursor_at(buf, a + utf8_chars(ins->str));
    g_string_free(ins, TRUE);
    gtk_text_buffer_end_user_action(buf);
}

gboolean mdi_toolbar_apply(GtkTextView *view, const char *action) {
    if (!view || !action) return FALSE;
    if (!g_strcmp0(action, "bold"))        apply_wrap(view, "**", "粗体");
    else if (!g_strcmp0(action, "italic")) apply_wrap(view, "*", "斜体");
    else if (!g_strcmp0(action, "strike")) apply_wrap(view, "~~", "删除线");
    else if (!g_strcmp0(action, "code"))   apply_wrap(view, "`", "代码");
    else if (!g_strcmp0(action, "h1"))     apply_prefix(view, "# ");
    else if (!g_strcmp0(action, "list"))   apply_prefix(view, "- ");
    else if (!g_strcmp0(action, "quote"))  apply_prefix(view, "> ");
    else if (!g_strcmp0(action, "link"))   apply_link(view);
    else if (!g_strcmp0(action, "hr"))     apply_hr(view);
    else return FALSE;
    return TRUE;
}

/* ---------- 工具栏与快捷键 ---------- */

static gboolean on_key_press(GtkWidget *view, GdkEventKey *ev, gpointer data) {
    (void)data;
    guint st = ev->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SHIFT_MASK);
    guint k = gdk_keyval_to_lower(ev->keyval);
    const char *act = NULL;
    if (st == GDK_CONTROL_MASK) {
        if (k == 'b') act = "bold";
        else if (k == 'i') act = "italic";
        else if (k == 'k') act = "link";
    } else if (st == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) {
        if (k == 'c') act = "code";
    } else if (st == GDK_MOD1_MASK) {
        if (k == '1') act = "h1";
        else if (k == '2') act = "list";
        else if (k == '3') act = "quote";
        else if (k == '4') act = "strike";
        else if (k == '5') act = "hr";
    }
    if (act) return mdi_toolbar_apply(GTK_TEXT_VIEW(view), act);
    return FALSE;
}

typedef struct {
    const char *label;
    const char *action;
    const char *tip;
} MdiBtnDef;

static const MdiBtnDef mdi_btns[] = {
    { "<b>B</b>", "bold",  "粗体（Ctrl+B）" },
    { "<i>I</i>", "italic","斜体（Ctrl+I）" },
    { "<s>S</s>", "strike","删除线（Alt+4）" },
    { "代码",     "code",  "行内代码（Ctrl+Shift+C）" },
    { "H1",       "h1",    "一级标题（Alt+1）" },
    { "列表",     "list",  "无序列表（Alt+2）" },
    { "引用",     "quote", "引用（Alt+3）" },
    { "链接",     "link",  "插入链接（Ctrl+K）" },
    { "分隔",     "hr",    "分隔线（Alt+5）" }
};

static void on_btn_clicked(GtkButton *b, gpointer data) {
    GtkWidget *bar = GTK_WIDGET(data);
    GtkTextView *view = g_object_get_data(G_OBJECT(bar), "mdi-view");
    const char *act = g_object_get_data(G_OBJECT(b), "mdi-action");
    if (view && act) mdi_toolbar_apply(view, act);
}

GtkWidget *mdi_toolbar_new(GtkTextView *view) {
    g_return_val_if_fail(GTK_IS_TEXT_VIEW(view), NULL);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    gtk_widget_set_name(bar, "mditoolbar");
    g_object_set_data(G_OBJECT(bar), "mdi-view", view);

    for (guint i = 0; i < G_N_ELEMENTS(mdi_btns); i++) {
        const MdiBtnDef *def = &mdi_btns[i];
        GtkWidget *b = gtk_button_new();
        gtk_widget_set_name(b, "mditool");
        gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
        GtkWidget *lbl = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(lbl), def->label);
        gtk_container_add(GTK_CONTAINER(b), lbl);
        gtk_widget_set_tooltip_text(b, def->tip);
        g_object_set_data(G_OBJECT(b), "mdi-action", (gpointer)def->action);
        g_signal_connect(b, "clicked", G_CALLBACK(on_btn_clicked), bar);
        gtk_box_pack_start(GTK_BOX(bar), b, FALSE, FALSE, 0);
    }
    g_signal_connect(view, "key-press-event", G_CALLBACK(on_key_press), NULL);
    return bar;
}
