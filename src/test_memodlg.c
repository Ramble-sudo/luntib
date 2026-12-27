/* test_memodlg.c —— 备忘录对话框 GUI 测试 */
#include "memodlg.h"
#include "theme.h"
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

static void pump(int n) {
    for (int i = 0; i < n; i++) {
        while (gtk_events_pending()) gtk_main_iteration();
        g_usleep(10000);
    }
}

static GtkWidget *find_by_label(GtkWidget *w, const char *txt) {
    if (!w) return NULL;
    if (GTK_IS_BUTTON(w)) {
        const char *l = gtk_button_get_label(GTK_BUTTON(w));
        if (l && strstr(l, txt)) return w;
    }
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *r = find_by_label(GTK_WIDGET(l->data), txt);
            if (r) { g_list_free(ch); return r; }
        }
        g_list_free(ch);
    }
    return NULL;
}

static GtkWidget *find_by_name(GtkWidget *w, const char *name) {
    if (!w) return NULL;
    const char *n = gtk_widget_get_name(w);
    if (n && strcmp(n, name) == 0) return w;
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *r = find_by_name(GTK_WIDGET(l->data), name);
            if (r) { g_list_free(ch); return r; }
        }
        g_list_free(ch);
    }
    return NULL;
}

static GtkWidget *find_entry_by_placeholder(GtkWidget *w, const char *ph) {
    if (!w) return NULL;
    if (GTK_IS_ENTRY(w)) {
        const char *p = gtk_entry_get_placeholder_text(GTK_ENTRY(w));
        if (p && strstr(p, ph)) return w;
    }
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *r = find_entry_by_placeholder(GTK_WIDGET(l->data), ph);
            if (r) { g_list_free(ch); return r; }
        }
        g_list_free(ch);
    }
    return NULL;
}

static GtkWidget *find_text_label(GtkWidget *w, const char *txt) {
    if (!w) return NULL;
    if (GTK_IS_LABEL(w)) {
        const char *t = gtk_label_get_text(GTK_LABEL(w));
        if (t && strstr(t, txt)) return w;
    }
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *r = find_text_label(GTK_WIDGET(l->data), txt);
            if (r) { g_list_free(ch); return r; }
        }
        g_list_free(ch);
    }
    return NULL;
}

static GtkWidget *find_combo(GtkWidget *w) {
    if (!w) return NULL;
    if (GTK_IS_COMBO_BOX(w)) return w;
    if (GTK_IS_CONTAINER(w)) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *r = find_combo(GTK_WIDGET(l->data));
            if (r) { g_list_free(ch); return r; }
        }
        g_list_free(ch);
    }
    return NULL;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!gtk_init_check(&argc, &argv)) {
        printf("跳过备忘录 GUI 测试（无 DISPLAY）\n");
        return 0;
    }
    char *path = g_build_filename("/tmp", "luntib-test-memodlg.json", NULL);
    g_unlink(path);
    MemoStore *ms = memo_new(path);
    MemoDlg *d = memodlg_create(ms);
    CHECK(d && memodlg_window(d), "备忘录对话框创建成功");
    memodlg_present(d, FALSE);
    pump(3);
    CHECK(strcmp(gtk_window_get_title(GTK_WINDOW(memodlg_window(d))), "备忘录") == 0,
          "窗口标题为「备忘录」");
    GtkWidget *win = memodlg_window(d);
    CHECK(find_by_label(win, "＋ 新建") && find_by_label(win, "导出…") &&
          find_by_label(win, "删除"), "新建 / 导出 / 删除按钮齐全");
    CHECK(find_by_name(win, "sdroot"), "根容器使用统一主题样式名 sdroot");
    CHECK(find_entry_by_placeholder(win, "创建起") &&
          find_entry_by_placeholder(win, "创建止") &&
          find_combo(win) && find_by_label(win, "清除"),
          "左栏含创建日期范围、排序与清除筛选控件（v1.12.3）");

    /* 点「新建」→ 输入标题与 Markdown 正文 → 触发保存 */
    GtkWidget *bn = find_by_label(win, "＋ 新建");
    gtk_button_clicked(GTK_BUTTON(bn));
    pump(3);
    CHECK(memo_count(ms) == 1, "点击新建生成一条空白备忘录");
    GtkWidget *et = find_by_name(win, "tdform_title");
    GtkWidget *tv = find_by_name(win, "tdtext");
    CHECK(et && tv, "标题输入框与 Markdown 编辑区存在");
    GtkWidget *mdbar = find_by_name(win, "mditoolbar");
    CHECK(mdbar != NULL, "备忘录编辑区含 Markdown 格式工具栏");
    if (mdbar) {
        GList *tkids = gtk_container_get_children(GTK_CONTAINER(mdbar));
        CHECK(g_list_length(tkids) == 9, "工具栏含 9 个格式按钮");
        g_list_free(tkids);
    }
    gtk_entry_set_text(GTK_ENTRY(et), "测试灵感");
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_set_text(tb, "# 灵感\n\n**加粗** 与 `代码`", -1);
    pump(80);   /* 等待 600ms 防抖保存 */
    CHECK(memo_count(ms) == 1 && memo_get(ms, 0) &&
          strcmp(memo_get(ms, 0)->title, "测试灵感") == 0 &&
          strstr(memo_get(ms, 0)->content, "**加粗**"),
          "编辑内容自动保存");
    GtkWidget *pv = find_by_name(win, "tddetailbody");
    CHECK(pv && strstr(gtk_label_get_label(GTK_LABEL(pv)), "<b>加粗</b>"),
          "Markdown 预览渲染粗体");
    /* 搜索与清除筛选 */
    GtkWidget *es = find_entry_by_placeholder(win, "搜索标题");
    CHECK(es != NULL, "关键词搜索框存在");
    gtk_entry_set_text(GTK_ENTRY(es), "不存在的关键词");
    pump(3);
    CHECK(find_text_label(win, "没有匹配的备忘录"), "关键字搜索即时过滤列表");
    GtkWidget *bclear = find_by_label(win, "清除");
    gtk_button_clicked(GTK_BUTTON(bclear));
    pump(3);
    CHECK(find_by_label(win, "测试灵感"), "点击「清除」恢复完整列表");
    memodlg_refresh_theme(d, "cyan");
    CHECK(TRUE, "切换主题不崩溃");
    memodlg_destroy(d);
    memo_free(ms);
    g_unlink(path);
    g_free(path);
    printf("\n%s：%d 项失败\n", g_fail ? "失败" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
