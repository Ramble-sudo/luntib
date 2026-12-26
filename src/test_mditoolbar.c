/* test_mditoolbar.c —— Markdown 编辑工具栏的文本操作与交互测试 */
#include "mditoolbar.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("  ✗ %s (line %d)\n", (msg), __LINE__); fails++; } \
} while (0)

static char *buf_text(GtkTextBuffer *buf) {
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(buf, &s, &e);
    return gtk_text_buffer_get_text(buf, &s, &e, FALSE);
}
static void set_text(GtkTextBuffer *buf, const char *t) {
    gtk_text_buffer_set_text(buf, t, -1);
}
static void select_range(GtkTextBuffer *buf, int a, int b) {
    GtkTextIter s, e;
    gtk_text_buffer_get_iter_at_offset(buf, &s, a);
    gtk_text_buffer_get_iter_at_offset(buf, &e, b);
    gtk_text_buffer_select_range(buf, &s, &e);
}
static void expect_text(GtkTextView *view, const char *want, const char *msg) {
    char *got = buf_text(gtk_text_view_get_buffer(view));
    if (strcmp(got, want) != 0) {
        printf("  ✗ %s: 期望[%s] 实得[%s]\n", msg, want, got);
        fails++;
    }
    g_free(got);
}

static void pump(void) {
    while (gtk_events_pending()) gtk_main_iteration();
}

int main(int argc, char **argv) {
    if (!gtk_init_check(&argc, &argv)) {
        printf("跳过 Markdown 工具栏测试：无显示环境\n");
        return 0;
    }
    printf("===== Markdown 编辑工具栏 =====\n");

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWidget *view = gtk_text_view_new();
    gtk_container_add(GTK_CONTAINER(win), view);
    gtk_widget_show_all(win);
    pump();   /* 让 view 完成 realize，避免 GDK 关键告警 */
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    GtkWidget *bar = mdi_toolbar_new(GTK_TEXT_VIEW(view));
    CHECK(GTK_IS_BOX(bar), "工具栏为 GtkBox");
    GList *kids = gtk_container_get_children(GTK_CONTAINER(bar));
    CHECK(g_list_length(kids) == 9, "工具栏有 9 个格式按钮");
    g_list_free(kids);

    /* 1. 无选区粗体：插入占位并选中占位文字 */
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "bold");
    expect_text(GTK_TEXT_VIEW(view), "**粗体**", "无选区插入粗体占位");
    {
        GtkTextIter s, e;
        gtk_text_buffer_get_selection_bounds(buf, &s, &e);
        CHECK(gtk_text_iter_get_offset(&s) == 2 &&
              gtk_text_iter_get_offset(&e) == 4, "选中占位文字「粗体」");
    }
    /* 直接输入替换占位（真实 UI 中键入会替换选区） */
    gtk_text_buffer_delete_selection(buf, TRUE, TRUE);
    gtk_text_buffer_insert_at_cursor(buf, "重点", -1);
    expect_text(GTK_TEXT_VIEW(view), "**重点**", "占位被输入替换");

    /* 2. 有选区包裹 + 再次点击取消 */
    set_text(buf, "今天写周报");
    select_range(buf, 2, 6);            /* 选中「写周报」3 字 */
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "bold");
    expect_text(GTK_TEXT_VIEW(view), "今天**写周报**", "选区加粗");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "bold");
    expect_text(GTK_TEXT_VIEW(view), "今天写周报", "再次加粗取消包裹");

    /* 3. 斜体 / 删除线 / 行内代码 */
    select_range(buf, 2, 5);
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "italic");
    expect_text(GTK_TEXT_VIEW(view), "今天*写周报*", "选区斜体");
    set_text(buf, "abc");
    select_range(buf, 0, 3);
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "strike");
    expect_text(GTK_TEXT_VIEW(view), "~~abc~~", "删除线");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "strike");
    expect_text(GTK_TEXT_VIEW(view), "abc", "删除线取消");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "code");
    expect_text(GTK_TEXT_VIEW(view), "`abc`", "行内代码");

    /* 4. 行首前缀：多行选区 + 再次点击取消 */
    set_text(buf, "一行\n二行\n三行");
    select_range(buf, 0, 9);
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "list");
    expect_text(GTK_TEXT_VIEW(view), "- 一行\n- 二行\n- 三行", "多行列表前缀");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "list");
    expect_text(GTK_TEXT_VIEW(view), "一行\n二行\n三行", "多行列表前缀取消");
    select_range(buf, 0, 9);
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "quote");
    expect_text(GTK_TEXT_VIEW(view), "> 一行\n> 二行\n> 三行", "多行引用前缀");
    set_text(buf, "标题");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "h1");
    expect_text(GTK_TEXT_VIEW(view), "# 标题", "一级标题");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "h1");
    expect_text(GTK_TEXT_VIEW(view), "标题", "一级标题取消");

    /* 5. 链接：有选区 / 无选区 */
    set_text(buf, "藏汉双历");
    select_range(buf, 0, 4);
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "link");
    expect_text(GTK_TEXT_VIEW(view), "[藏汉双历](https://)", "选区转链接");
    {
        GtkTextIter s, e;
        gtk_text_buffer_get_selection_bounds(buf, &s, &e);
        CHECK(gtk_text_iter_get_offset(&s) == 7 &&
              gtk_text_iter_get_offset(&e) == 15, "链接光标选中 URL 便于替换");
    }
    set_text(buf, "");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "link");
    expect_text(GTK_TEXT_VIEW(view), "[链接文字](https://)", "无选区插入链接占位");

    /* 6. 分隔线：空行 / 非空行 */
    set_text(buf, "上文");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "hr");
    expect_text(GTK_TEXT_VIEW(view), "上文\n---\n", "非空行后插入分隔线");
    set_text(buf, "");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "hr");
    expect_text(GTK_TEXT_VIEW(view), "---\n", "空行插入分隔线");

    /* 7. 按钮点击实际生效 */
    set_text(buf, "abc");
    select_range(buf, 0, 3);
    kids = gtk_container_get_children(GTK_CONTAINER(bar));
    gtk_button_clicked(GTK_BUTTON((GtkWidget *)kids->data));   /* 粗体 */
    expect_text(GTK_TEXT_VIEW(view), "**abc**", "工具栏按钮点击生效");
    g_list_free(kids);

    /* 8. 快捷键 Ctrl+B */
    set_text(buf, "xyz");
    select_range(buf, 0, 3);
    {
        GdkEventKey ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = GDK_KEY_PRESS;
        ev.window = gtk_widget_get_window(view);
        ev.keyval = 'b';
        ev.state = GDK_CONTROL_MASK;
        gboolean handled = FALSE;
        g_signal_emit_by_name(view, "key-press-event", &ev, &handled);
        CHECK(handled, "Ctrl+B 被工具栏处理");
        expect_text(GTK_TEXT_VIEW(view), "**xyz**", "Ctrl+B 加粗");
    }
    /* Alt+2 列表快捷键 */
    set_text(buf, "甲\n乙");
    select_range(buf, 0, 3);
    {
        GdkEventKey ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = GDK_KEY_PRESS;
        ev.window = gtk_widget_get_window(view);
        ev.keyval = '2';
        ev.state = GDK_MOD1_MASK;
        gboolean handled = FALSE;
        g_signal_emit_by_name(view, "key-press-event", &ev, &handled);
        CHECK(handled, "Alt+2 被工具栏处理");
        expect_text(GTK_TEXT_VIEW(view), "- 甲\n- 乙", "Alt+2 列表");
    }

    /* 9. 连续叠加格式动作（每次都包在 user_action 中，UI 里 Ctrl+Z 可逐次撤销） */
    set_text(buf, "xyz");
    select_range(buf, 0, 3);
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "bold");
    mdi_toolbar_apply(GTK_TEXT_VIEW(view), "italic");
    expect_text(GTK_TEXT_VIEW(view), "***xyz***", "粗体与斜体叠加");

    /* 10. 未知动作返回 FALSE */
    CHECK(!mdi_toolbar_apply(GTK_TEXT_VIEW(view), "nonexistent"), "未知动作返回 FALSE");

    pump();
    gtk_widget_destroy(win);
    printf("Markdown 工具栏：%s\n", fails ? "有失败" : "全部通过");
    return fails ? 1 : 0;
}
