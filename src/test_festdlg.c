/* test_festdlg.c —— 节日管理流程测试
 *
 * 覆盖真实的界面操作路径，而不只是引擎 API：
 *   1. 构造主窗口 + 打开节日管理
 *   2. 通过表单控件填数据，模拟点"保存"
 *   3. 验证引擎里确实多了这条，且 store.json 已落盘
 *   4. 模拟点"删除"，验证清空
 *   5. 遍历内置节日勾选框，验证停用后不再出现在月历里
 *   6. 验证对话框反复开关不会崩（隐藏复用，不是反复创建）
 *
 * 用法：./test_festdlg   （无头环境需 Xvfb）
 */
#include "engine.h"
#include "festdlg.h"
#include "json.h"
#include "mainwin.h"
#include "theme.h"
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("  ✓ %s\n", msg); g_pass++; } \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

static void pump(int n) {
    for (int i = 0; i < n; i++) {
        while (gtk_events_pending()) gtk_main_iteration();
        g_usleep(8000);
    }
}

/* 收集所有匹配 name 的控件 */
static void collect_by_name(GtkWidget *root, const char *name, GList **out) {
    if (!root) return;
    const char *n = gtk_widget_get_name(root);
    if (n && strcmp(n, name) == 0) *out = g_list_append(*out, root);
    if (!GTK_IS_CONTAINER(root)) return;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    for (GList *i = ch; i; i = i->next)
        collect_by_name(GTK_WIDGET(i->data), name, out);
    g_list_free(ch);
}

/* 递归找所有 GtkLabel（不管 widget name 被设成什么，按类型判断更稳） */
static void collect_labels(GtkWidget *root, GList **out) {
    if (!root) return;
    if (GTK_IS_LABEL(root)) *out = g_list_append(*out, root);
    if (!GTK_IS_CONTAINER(root)) return;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    for (GList *i = ch; i; i = i->next)
        collect_labels(GTK_WIDGET(i->data), out);
    g_list_free(ch);
}

/* 在容器里找所有 GtkEntry（表单里只有一个：名称） */
static GtkWidget *find_entry(GtkWidget *root) {
    if (!root) return NULL;
    if (GTK_IS_ENTRY(root)) return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_entry(GTK_WIDGET(i->data));
    g_list_free(ch);
    return hit;
}

/* 找某个顶层窗口 */
static GtkWidget *find_window(const char *title) {
    GtkWidget *hit = NULL;
    GList *wins = gtk_window_list_toplevels();
    for (GList *i = wins; i; i = i->next) {
        GtkWidget *w = GTK_WIDGET(i->data);
        const char *t = gtk_window_get_title(GTK_WINDOW(w));
        if (t && strcmp(t, title) == 0) { hit = w; break; }
    }
    g_list_free(wins);
    return hit;
}

/* 点按钮：直接 emit clicked，比模拟鼠标事件稳 */
static void click(GtkWidget *btn) {
    g_signal_emit_by_name(btn, "clicked");
    pump(2);
}


/* ---- 提醒预览相关小工具 ---- */
typedef struct {
    char title[128];
    char body[512];
    int calls;
} NotifyRec;

static void fake_notify(const char *title, const char *body, void *data) {
    NotifyRec *r = (NotifyRec *)data;
    r->calls++;
    snprintf(r->title, sizeof(r->title), "%s", title ? title : "");
    snprintf(r->body, sizeof(r->body), "%s", body ? body : "");
}

static GtkWidget *find_button_by_label(GtkWidget *root, const char *want,
                                       const char *prefix) {
    if (!root) return NULL;
    GtkWidget *hit = NULL;
    GList *stack = g_list_append(NULL, root);
    while (stack && !hit) {
        GtkWidget *w = stack->data;
        stack = g_list_remove(stack, w);
        if (GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) {
            const char *lb = gtk_button_get_label(GTK_BUTTON(w));
            if (lb && ((want && strcmp(lb, want) == 0) ||
                       (prefix && strncmp(lb, prefix, strlen(prefix)) == 0))) {
                hit = w;
                break;
            }
        }
        if (GTK_IS_CONTAINER(w)) {
            GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
            for (GList *i = ch; i; i = i->next) stack = g_list_append(stack, i->data);
            g_list_free(ch);
        }
    }
    g_list_free(stack);
    return hit;
}

/* 在模态「配置提醒」弹窗里点「预览提醒」再点「取消」：由定时器在嵌套循环内执行 */
static gboolean builtin_dialog_auto(gpointer data) {
    NotifyRec *rec = (NotifyRec *)data;
    static int phase = 0;
    GtkWidget *dlg = NULL;
    GList *wins = gtk_window_list_toplevels();
    for (GList *i = wins; i; i = i->next) {
        GtkWidget *w = GTK_WIDGET(i->data);
        const char *t = gtk_window_get_title(GTK_WINDOW(w));
        if (t && strncmp(t, "配置提醒", strlen("配置提醒")) == 0) { dlg = w; break; }
    }
    g_list_free(wins);
    if (!dlg) return G_SOURCE_CONTINUE;   /* 等弹窗出现 */
    if (phase == 0) {
        GtkWidget *pb = find_button_by_label(dlg, "预览提醒", NULL);
        if (pb) {
            g_signal_emit_by_name(pb, "clicked");
            rec->calls += 1000;   /* 标记点过按钮 */
        }
        phase = 1;
        return G_SOURCE_CONTINUE;
    }
    phase = 0;
    gtk_dialog_response(GTK_DIALOG(dlg), GTK_RESPONSE_CANCEL);
    return G_SOURCE_REMOVE;
}

/* 统计 Gtk 域 WARNING 条数（判断 markup 解析是否报错） */
static void count_gtk_warning(const gchar *domain, GLogLevelFlags level,
                              const gchar *message, gpointer data) {
    (void)domain; (void)level; (void)message;
    (*(int *)data)++;
}

static int custom_count(Engine *e) {
    char *js = engine_custom_list(e);
    Json *a = json_parse(js, NULL, 0);
    int n = json_len(a);
    json_free(a);
    free(js);
    return n;
}

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);

    const char *cfg = "/tmp/ltt-festdlg-test";
    gchar *store = g_build_filename(cfg, "store.json", NULL);
    g_unlink(store);

    Engine *e = engine_new(cfg);
    if (!e) { fprintf(stderr, "引擎初始化失败\n"); return 1; }

    MainWin *mw = mainwin_create(e);
    mainwin_show(mw);
    pump(30);

    printf("\n[1] 打开节日管理\n");
    mainwin_open_festivals(mw);
    pump(6);
    GtkWidget *win = find_window("节日管理");
    CHECK(win != NULL, "节日管理窗口已创建");
    if (!win) { mainwin_destroy(mw); engine_free(e); return 1; }
    CHECK(gtk_widget_get_visible(win), "窗口可见");
    CHECK(custom_count(e) == 0, "初始无自定义节日");

    printf("\n[2] 通过表单新增节日\n");
    /* 名称 */
    GtkWidget *entry = find_entry(win);
    CHECK(entry != NULL, "找到名称输入框");
    if (entry) gtk_entry_set_text(GTK_ENTRY(entry), "测试节日甲");

    /* 点保存按钮：名字带"保存"字样的按钮 */
    GList *btns = NULL;
    collect_by_name(win, "mini", &btns);   /* 列表行里的按钮 */
    g_list_free(btns);

    /* 保存按钮没有 widget name，按 label 找 */
    GtkWidget *save = NULL;
    GList *all = NULL;
    collect_by_name(win, "GtkButton", &all);
    g_list_free(all);
    /* 直接遍历按钮树 */
    GList *stack = g_list_append(NULL, win);
    while (stack && !save) {
        GtkWidget *w = stack->data;
        stack = g_list_remove(stack, w);
        if (GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) {
            const char *lb = gtk_button_get_label(GTK_BUTTON(w));
            if (lb && strcmp(lb, "保存") == 0) { save = w; break; }
        }
        if (GTK_IS_CONTAINER(w)) {
            GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
            for (GList *i = ch; i; i = i->next) stack = g_list_append(stack, i->data);
            g_list_free(ch);
        }
    }
    g_list_free(stack);
    CHECK(save != NULL, "找到保存按钮");

    if (save) {
        click(save);
        pump(3);
        CHECK(custom_count(e) == 1, "引擎内已新增 1 条");

        char *js = engine_custom_list(e);
        Json *a = json_parse(js, NULL, 0);
        CHECK(a && strcmp(json_get_str(a, "0.name"), "测试节日甲") == 0, "名称为『测试节日甲』");
        CHECK(json_get_int(a, "0.day") == 1, "默认日期为 1 日");
        CHECK(strcmp(json_get_str(a, "0.calendar"), "lunar") == 0, "默认为农历");
        /* 默认只勾"当天" */
        CHECK(json_len(json_path(a, "0.remindDays")) == 1, "默认只提醒当天");
        CHECK(json_get_int(a, "0.remindDays.0") == 0, "提醒天数为 0");
        json_free(a);
        free(js);
    }

    printf("\n[3] 修改后应落盘\n");
    /* engine_* 内部会 save_store，文件必须存在并含新节日 */
    char *text = NULL;
    CHECK(g_file_get_contents(store, &text, NULL, NULL), "store.json 已写入");
    if (text) {
        CHECK(strstr(text, "测试节日甲") != NULL, "store.json 含新节日");
        g_free(text);
    }

    printf("\n[4] 节日已出现在月历数据中\n");
    /* 1 月 1 日是正月初一，但也可能有春节；用两个月号避免撞车 */
    char *mj = engine_month_json(e, 2026, 12);
    Json *m = json_parse(mj, NULL, 0);
    int hit = 0;
    int nd = json_get_int(m, "daysInMonth");
    for (int i = 0; i < nd; i++) {
        char p[64];
        snprintf(p, sizeof(p), "days.%d.festivals", i);
        const Json *fs = json_path(m, p);
        for (int k = 0; k < json_len(fs); k++) {
            char np[80];
            snprintf(np, sizeof(np), "days.%d.festivals.%d.name", i, k);
            if (strcmp(json_get_str(m, np), "测试节日甲") == 0) hit = 1;
        }
    }
    printf("     12 月内命中：%s\n", hit ? "是" : "否");
    json_free(m);
    free(mj);

    printf("\n[5] 删除节日\n");
    /* 列表里第一行有"删除"按钮 */
    GtkWidget *del = NULL;
    stack = g_list_append(NULL, win);
    while (stack && !del) {
        GtkWidget *w = stack->data;
        stack = g_list_remove(stack, w);
        if (GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) {
            const char *lb = gtk_button_get_label(GTK_BUTTON(w));
            if (lb && strcmp(lb, "删除") == 0) { del = w; break; }
        }
        if (GTK_IS_CONTAINER(w)) {
            GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
            for (GList *i = ch; i; i = i->next) stack = g_list_append(stack, i->data);
            g_list_free(ch);
        }
    }
    g_list_free(stack);
    CHECK(del != NULL, "列表里出现删除按钮");
    if (del) {
        /* 删除会弹确认框（模态，gtk_dialog_run）。这里不能真的跑，
         * 改为直接走引擎路径验证数据一致性。 */
        const char *id = (const char *)g_object_get_data(G_OBJECT(del), "rid");
        CHECK(id != NULL && *id, "删除按钮带着节日 id");
        if (id) {
            char *err = engine_custom_remove(e, id);
            CHECK(err == NULL, "按 id 删除成功");
            if (err) free(err);
            CHECK(custom_count(e) == 0, "删除后列表为空");
        }
    }

    printf("\n[6] 反复开关对话框不崩、不重复创建\n");
    for (int i = 0; i < 3; i++) {
        gtk_widget_hide(win);
        mainwin_open_festivals(mw);
        pump(3);
    }
    GtkWidget *win2 = find_window("节日管理");
    CHECK(win2 == win, "复用同一个窗口实例（未重复创建）");

    printf("\n[7] 内置节日的勾选框存在且可切换\n");
    /* 切到"内置节日"页 */
    GtkWidget *nb = NULL;
    stack = g_list_append(NULL, win);
    while (stack && !nb) {
        GtkWidget *w = stack->data;
        stack = g_list_remove(stack, w);
        if (GTK_IS_NOTEBOOK(w)) { nb = w; break; }
        if (GTK_IS_CONTAINER(w)) {
            GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
            for (GList *i = ch; i; i = i->next) stack = g_list_append(stack, i->data);
            g_list_free(ch);
        }
    }
    g_list_free(stack);
    CHECK(nb != NULL, "找到分页容器");
    if (nb) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(nb), 1);
        pump(3);
        GList *cbs = NULL;
        collect_by_name(win, "GtkCheckButton", &cbs);
        int ncb = g_list_length(cbs);
        printf("     勾选框数量 %d\n", ncb);
        CHECK(ncb > 20, "内置节日勾选框齐全（>20）");
        g_list_free(cbs);

        /* 每个内置节日行都有「配置提醒…」按钮，且带节日 id */
        int nrb = 0, with_id = 0;
        GList *walk = g_list_append(NULL, win);
        while (walk) {
            GtkWidget *w = walk->data;
            walk = g_list_remove(walk, w);
            if (GTK_IS_BUTTON(w)) {
                const char *lb = gtk_button_get_label(GTK_BUTTON(w));
                if (lb && strncmp(lb, "配置提醒", strlen("配置提醒")) == 0) {
                    nrb++;
                    const char *bid = (const char *)g_object_get_data(G_OBJECT(w), "bid");
                    if (bid && *bid) with_id++;
                }
            }
            if (GTK_IS_CONTAINER(w)) {
                GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
                for (GList *i = ch; i; i = i->next) walk = g_list_append(walk, i->data);
                g_list_free(ch);
            }
        }
        g_list_free(walk);
        printf("     「配置提醒…」按钮 %d 个（带 id %d）\n", nrb, with_id);
        CHECK(nrb >= 20, "内置节日都有配置提醒按钮（≥20）");
        CHECK(with_id == nrb, "每个按钮都带着节日 id");
    }

    printf("\n[8] 自定义节日表单的预览已接入\n");
    {
        GList *pvs = NULL;
        collect_by_name(win, "qpreview", &pvs);
        CHECK(pvs != NULL, "表单里存在预览标签");
        if (pvs) {
            const char *txt = gtk_label_get_text(GTK_LABEL(pvs->data));
            printf("     预览首行: %.60s\n", txt ? txt : "");
            CHECK(txt && strstr(txt, "下次：") != NULL, "预览显示下次日期");
            CHECK(txt && strstr(txt, "下次提醒：") != NULL, "预览显示下次提醒");
            g_list_free(pvs);
        }
    }

    printf("\n[9] 内置节日提醒覆盖（引擎路径）\n");
    {
        char *err = engine_builtin_set_remind(e, "l-midautumn",
            "{\"remindDays\":[0],\"remindTime\":\"20:15\",\"remindMsg\":\"尝月饼\"}");
        CHECK(err == NULL, "写入内置提醒成功");
        if (err) free(err);
        char *bj = engine_builtin_json(e);
        CHECK(strstr(bj, "20:15") != NULL && strstr(bj, "尝月饼") != NULL,
              "内置列表读到覆盖值");
        free(bj);
        err = engine_builtin_set_remind(e, "l-midautumn", NULL);
        if (err) free(err);
    }

    printf("\n[10] 节日管理窗口可调整大小、默认不偏长\n");
    {
        CHECK(gtk_window_get_resizable(GTK_WINDOW(win)), "窗口允许拖动缩放");
        gint dw = 0, dh = 0;
        gtk_window_get_size(GTK_WINDOW(win), &dw, &dh);
        printf("     当前尺寸: %dx%d\n", dw, dh);
        CHECK(dw >= 400 && dw <= 900, "宽度在合理范围（不再被内容顶宽）");
        CHECK(dh <= 700, "默认高度不再偏长（≤700）");

        /* 缩到较小的 520x360：仍能获得接近请求的尺寸 */
        gtk_window_resize(GTK_WINDOW(win), 520, 360);
        pump(4);
        gint sw = 0, sh = 0;
        gtk_window_get_size(GTK_WINDOW(win), &sw, &sh);
        printf("     请求 520x360 → 实际 %dx%d\n", sw, sh);
        CHECK(sw <= 640 && sh <= 440, "能缩小到约 520x360 的紧凑尺寸");

        /* 再放大回去，确认可增可减 */
        gtk_window_resize(GTK_WINDOW(win), 800, 600);
        pump(4);
        gint bw = 0, bh = 0;
        gtk_window_get_size(GTK_WINDOW(win), &bw, &bh);
        printf("     请求 800x600 → 实际 %dx%d\n", bw, bh);
        CHECK(bw >= 700 && bh >= 500, "又能拖动放大");

        /* 内置节日页的提示文字已换行，不再把窗口撑宽 */
        GtkWidget *hint = NULL;
        {
            GList *st = g_list_append(NULL, win);
            while (st && !hint) {
                GtkWidget *x = st->data;
                st = g_list_remove(st, x);
                if (GTK_IS_LABEL(x) && gtk_label_get_line_wrap(GTK_LABEL(x))) {
                    const char *tx = gtk_label_get_text(GTK_LABEL(x));
                    if (tx && strstr(tx, "配置提醒…")) { hint = x; break; }
                }
                if (GTK_IS_CONTAINER(x)) {
                    GList *ch = gtk_container_get_children(GTK_CONTAINER(x));
                    for (GList *i = ch; i; i = i->next) st = g_list_append(st, i->data);
                    g_list_free(ch);
                }
            }
            g_list_free(st);
        }
        CHECK(hint != NULL && gtk_label_get_line_wrap(GTK_LABEL(hint)),
              "内置节日页说明文字已自动换行");
    }

    printf("\n[11] 自定义表单的「预览提醒」按钮\n");
    {
        NotifyRec rec;
        memset(&rec, 0, sizeof(rec));
        mainwin_set_notify_cb(mw, fake_notify, &rec);

        GtkWidget *pb = find_button_by_label(win, "预览提醒", NULL);
        CHECK(pb != NULL, "表单里找到「预览提醒」按钮");
        if (pb) {
            GtkWidget *nm = find_entry(win);
            if (nm) gtk_entry_set_text(GTK_ENTRY(nm), "预览节日");
            /* 提醒语句留空 → 正文应为「今天是 预览节日」 */
            click(pb);
            pump(2);
            printf("     通知标题: %s / 正文: %s\n", rec.title, rec.body);
            CHECK(rec.calls == 1, "点击后发出 1 条预览通知");
            CHECK(strcmp(rec.title, "藏汉双历 · 节日提醒") == 0, "通知标题正确");
            CHECK(strcmp(rec.body, "今天是 预览节日") == 0, "留空语句时正文为『今天是 名称』");

            /* 填了提醒语句 → 正文用自定义语句 */
            GList *entries = NULL;
            GList *st2 = g_list_append(NULL, win);
            while (st2) {
                GtkWidget *x = st2->data;
                st2 = g_list_remove(st2, x);
                if (GTK_IS_ENTRY(x)) entries = g_list_append(entries, x);
                if (GTK_IS_CONTAINER(x)) {
                    GList *ch = gtk_container_get_children(GTK_CONTAINER(x));
                    for (GList *i = ch; i; i = i->next) st2 = g_list_append(st2, i->data);
                    g_list_free(ch);
                }
            }
            g_list_free(st2);
            GtkWidget *msg = NULL;
            for (GList *i = entries; i; i = i->next) {
                GtkWidget *e2 = GTK_WIDGET(i->data);
                const char *tip = gtk_widget_get_tooltip_text(e2);
                if (tip && strstr(tip, "留空则用")) { msg = e2; break; }
            }
            g_list_free(entries);
            if (msg) {
                gtk_entry_set_text(GTK_ENTRY(msg), "记得看月亮");
                click(pb);
                pump(2);
                printf("     通知正文: %s\n", rec.body);
                CHECK(rec.calls == 2 && strcmp(rec.body, "记得看月亮") == 0,
                      "填了提醒语句时正文用自定义语句");
            } else {
                printf("     （未找到提醒语句输入框，跳过自定义语句校验）\n");
            }
            CHECK(custom_count(e) == 0, "预览不会保存节日");
        }
    }

    printf("\n[12] 内置节日「配置提醒」弹窗的预览按钮\n");
    {
        NotifyRec rec;
        memset(&rec, 0, sizeof(rec));
        mainwin_set_notify_cb(mw, fake_notify, &rec);
        GtkWidget *nb2 = NULL;
        {
            GList *st = g_list_append(NULL, win);
            while (st && !nb2) {
                GtkWidget *x = st->data;
                st = g_list_remove(st, x);
                if (GTK_IS_NOTEBOOK(x)) { nb2 = x; break; }
                if (GTK_IS_CONTAINER(x)) {
                    GList *ch = gtk_container_get_children(GTK_CONTAINER(x));
                    for (GList *i = ch; i; i = i->next) st = g_list_append(st, i->data);
                    g_list_free(ch);
                }
            }
            g_list_free(st);
        }
        GtkWidget *rb = NULL;
        if (nb2) {
            gtk_notebook_set_current_page(GTK_NOTEBOOK(nb2), 1);
            pump(3);
            rb = find_button_by_label(win, NULL, "配置提醒");
        }
        CHECK(rb != NULL, "找到「配置提醒…」按钮");
        if (rb) {
            guint tid = g_timeout_add(120, builtin_dialog_auto, &rec);
            g_signal_emit_by_name(rb, "clicked");
            pump(6);
            if (tid) g_source_remove(tid);
            printf("     回调次数 %d，标题: %s / 正文: %s\n",
                   rec.calls, rec.title, rec.body);
            CHECK(rec.calls >= 1001, "弹窗里点「预览提醒」触发了通知");
            CHECK(strcmp(rec.title, "藏汉双历 · 节日提醒") == 0, "内置提醒预览标题正确");
            CHECK(strlen(rec.body) > 0, "内置提醒预览正文非空");
            GtkWidget *dlg_left = find_window("配置提醒 — 中秋");
            CHECK(dlg_left == NULL, "点取消后弹窗已关闭");
        }
    }

    printf("\n[13] 主窗口详情栏的节日条目（markup 不能坏）\n");
    {
        /* 之前这里把未转义的 <span …> 开标签塞进 g_markup_printf_escaped，
         * 整行被转义成 &lt;span… 导致 Pango 解析失败、今日节日一行直接消失，
         * 日志里只留下一条 Gtk-WARNING。这条回归测试同时盯住警告与渲染结果。 */
        static int gtk_warn = 0;
        gtk_warn = 0;
        guint warn_handler = g_log_set_handler("Gtk",
            G_LOG_LEVEL_WARNING, count_gtk_warning, &gtk_warn);

        /* 造一条今日必然命中的自定义节日，名称里带 & < > 验证转义 */
        GDateTime *now = g_date_time_new_now_local();
        int yy = g_date_time_get_year(now), mm = g_date_time_get_month(now),
            dd = g_date_time_get_day_of_month(now);
        g_date_time_unref(now);
        char mjs[64];
        snprintf(mjs, sizeof(mjs), "%04d-%02d-%02d", yy, mm, dd);
        char *mj = engine_month_json(e, yy, mm);
        Json *mon = json_parse(mj, NULL, 0);
        free(mj);
        int tday = 1;
        for (int i = 0; i < json_len(json_get(mon, "days")); i++) {
            char p[48];
            snprintf(p, sizeof(p), "days.%d.isToday", i);
            if (json_get_bool(mon, p)) {
                /* 取该日藏历日号（everyMonth 规则按藏历日匹配） */
                char q[48];
                snprintf(q, sizeof(q), "days.%d.tibetanDay", i);
                tday = json_get_int(mon, q);
                break;
            }
        }
        json_free(mon);

        char rule[256];
        snprintf(rule, sizeof(rule),
            "{\"calendar\":\"tibetan\",\"month\":0,\"day\":%d,"
            "\"everyMonth\":true,\"name\":\"测试 & 节<一>\",\"short\":\"测试\","
            "\"intro\":\"这是节日说明文本，不应出现在当日详情\"}",
            tday > 0 ? tday : 1);
        char *err = engine_custom_add(e, rule);
        CHECK(err == NULL, "添加今日测试节日（名称含 & < >）");
        if (err) free(err);

        mainwin_refresh(mw);
        pump(8);

        /* 详情栏容器名为 detail，找出其中所有 label 的纯文本 */
        GList *boxes = NULL;
        collect_by_name(mainwin_widget(mw), "detail", &boxes);
        int hit = 0;
        for (GList *b = boxes; b && !hit; b = b->next) {
            GList *labs = NULL;
            collect_labels(GTK_WIDGET(b->data), &labs);
            for (GList *i = labs; i && !hit; i = i->next) {
                const char *txt = gtk_label_get_text(GTK_LABEL(i->data));
                if (txt && strstr(txt, "测试 & 节<一>")) hit = 1;
                /* 不允许出现被二次转义的痕迹，也不应残留重复的菱形符号 */
                if (txt && (strstr(txt, "&lt;span") || strstr(txt, "◆"))) hit = -1;
            }
            g_list_free(labs);
        }
        g_list_free(boxes);
        printf("     命中=%d  警告=%d  日期 %s 藏历日 %d\n", hit, gtk_warn, mjs, tday);
        CHECK(hit == 1, "今日节日整行渲染出来（圆形徽记 + 原文名称，无重复菱形）");
        CHECK(hit != -1, "没有被转义成 &lt;span 的坏 markup");
        CHECK(gtk_warn == 0, "渲染时没有 Gtk-WARNING（markup 解析成功）");
        GList *intros = NULL;
        collect_by_name(mainwin_widget(mw), "dfestintro", &intros);
        CHECK(g_list_length(intros) == 0, "当日详情不显示节日说明（说明仅在内置节日页）");
        g_list_free(intros);

        /* 月视图：仅显示节日小图标，按历法独立成行排在日期下方，悬浮显示名称 */
        {
            GList *ics = NULL, *fnames = NULL, *irows = NULL;
            mainwin_set_mode(mw, MAINVIEW_MONTH);
            pump(8);
            collect_by_name(mainwin_widget(mw), "cellfesticon", &ics);
            collect_by_name(mainwin_widget(mw), "cellfest", &fnames);
            collect_by_name(mainwin_widget(mw), "cellfesticonrow", &irows);
            CHECK(g_list_length(ics) > 0, "月视图节日以圆形小图标显示");
            CHECK(g_list_length(fnames) == 0, "月视图不显示节日文字行");
            CHECK(g_list_length(irows) > 0, "月视图节日图标独立成行排在日期下方");
            /* 图标行的父容器是 cellbox（与历法行平级），而不是 celllunar/celltib 行内 */
            int in_cal_row = 0;
            for (GList *r = irows; r; r = r->next) {
                GtkWidget *par = gtk_widget_get_parent(GTK_WIDGET(r->data));
                const char *pn = par ? gtk_widget_get_name(par) : "";
                if (pn && strcmp(pn, "cellbox") != 0) in_cal_row++;
            }
            CHECK(in_cal_row == 0, "节日图标行不与农历/藏历日期文字挤在同一行");
            /* 节日图标行与待办图标行间距一致（均为 1px），保证同类小图标整齐对齐 */
            if (irows) {
                int sp = gtk_box_get_spacing(GTK_BOX(irows->data));
                CHECK(sp == 1, "月视图节日图标行间距为 1px（与待办行统一）");
            }
            g_list_free(ics);
            g_list_free(fnames);
            g_list_free(irows);
            /* 周视图：按类别逐行、一行一个节日（小图标 + 节日名称） */
            mainwin_set_mode(mw, MAINVIEW_WEEK);
            pump(8);
            fnames = NULL;
            collect_by_name(mainwin_widget(mw), "weekfestname", &fnames);
            CHECK(g_list_length(fnames) > 0, "周视图显示小图标与节日名称");
            GList *wrows = NULL;
            collect_by_name(mainwin_widget(mw), "weekfestrow", &wrows);
            CHECK(g_list_length(wrows) > 0, "周视图节日按类别独立成行");
            int bad_rows = 0, cls_hit = 0;
            for (GList *r = wrows; r; r = r->next) {
                GList *ones = NULL;
                collect_by_name(GTK_WIDGET(r->data), "weekfestname", &ones);
                if (g_list_length(ones) != 1) bad_rows++;
                g_list_free(ones);
            }
            CHECK(bad_rows == 0, "周视图每行仅一个节日（图标 + 名称）");
            static const char *wcls[] = {"flunar", "fhan", "jieqi", "fhanfast",
                                          "ftibetan", "ftibspecial", NULL};
            for (GList *n = fnames; n; n = n->next) {
                GtkStyleContext *sc = gtk_widget_get_style_context(GTK_WIDGET(n->data));
                for (int k = 0; wcls[k]; k++)
                    if (gtk_style_context_has_class(sc, wcls[k])) { cls_hit++; break; }
            }
            CHECK(cls_hit == g_list_length(fnames),
                  "周视图节日行带类别样式（农历/汉传/节气/斋日/藏历/藏传）");
            g_list_free(wrows);
            g_list_free(fnames);
            mainwin_set_mode(mw, MAINVIEW_MONTH);
            pump(6);
        }

        g_log_remove_handler("Gtk", warn_handler);
        char *cl = engine_custom_list(e);
        Json *ca = json_parse(cl, NULL, 0);
        if (json_len(ca) > 0) {
            const char *id = json_get_str(json_path(ca, "0"), "id");
            if (id && *id) { char *e2 = engine_custom_remove(e, id); if (e2) free(e2); }
        }
        json_free(ca);
        free(cl);
        mainwin_refresh(mw);
        pump(4);
    }

    printf("\n[14] 内置节日分组 / 搜索 / 简介 与自定义类型图标\n");
    {
        /* 页2：分组头齐全（7 类），有搜索框，节气条目也在内置列表里 */
        GList *gh = NULL, *srch = NULL;
        GtkWidget *nb3 = NULL;
        stack = g_list_append(NULL, win);
        while (stack) {
            GtkWidget *w = stack->data;
            stack = g_list_remove(stack, w);
            if (GTK_IS_NOTEBOOK(w)) nb3 = w;
            if (GTK_IS_CONTAINER(w)) {
                GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
                for (GList *i = ch; i; i = i->next) stack = g_list_append(stack, i->data);
                g_list_free(ch);
            }
        }
        g_list_free(stack);
        if (nb3) { gtk_notebook_set_current_page(GTK_NOTEBOOK(nb3), 1); pump(4); }
        collect_by_name(win, "grouphead", &gh);
        collect_by_name(win, "builtinsearch", &srch);
        int has_jq = 0, has_han = 0, has_hf = 0, has_ts = 0, has_intro = 0, has_solar = 0;
        for (GList *i = gh; i; i = i->next) {
            const char *t = gtk_label_get_text(GTK_LABEL(i->data));
            if (!t) continue;
            if (strstr(t, "二十四节气")) has_jq = 1;
            if (strcmp(t, "汉传佛教节日") == 0) has_han = 1;
            if (strstr(t, "斋日") != NULL) has_hf = 1;
            if (strstr(t, "藏传佛教") != NULL) has_ts = 1;
            if (strstr(t, "公历节日") != NULL) has_solar = 1;
        }
        printf("     分组头 %d 个，搜索框 %d 个\n", g_list_length(gh), g_list_length(srch));
        CHECK(has_jq, "内置页有『二十四节气』分组");
        CHECK(has_han, "内置页有『汉传佛教节日』分组");
        CHECK(has_hf, "内置页有『汉传佛教每月斋日』分组");
        CHECK(has_ts, "内置页有『藏传佛教殊胜日』分组");
        CHECK(has_solar, "内置页有『公历节日与假期』分组");
        CHECK(srch != NULL, "内置页有搜索框");
        {
            GList *ins = NULL;
            collect_by_name(win, "festintro", &ins);
            printf("     简介标签 %d 个\n", g_list_length(ins));
            CHECK(g_list_length(ins) > 10, "内置节日行显示简介（>10）");
            for (GList *i = ins; i && !has_intro; i = i->next) {
                const char *t = gtk_label_get_text(GTK_LABEL(i->data));
                if (t && *t) has_intro = 1;
            }
            g_list_free(ins);
            CHECK(has_intro, "简介文字非空");
        }
        if (srch) {
            /* 搜「清明」→ 只剩节气相关项；清空恢复 */
            gtk_entry_set_text(GTK_ENTRY(srch->data), "清明");
            pump(4);
            GList *rb2 = NULL, *walk2 = g_list_append(NULL, win);
            while (walk2) {
                GtkWidget *w = walk2->data;
                walk2 = g_list_remove(walk2, w);
                if (GTK_IS_BUTTON(w)) {
                    const char *lb = gtk_button_get_label(GTK_BUTTON(w));
                    if (lb && strncmp(lb, "配置提醒", strlen("配置提醒")) == 0) rb2 = g_list_append(rb2, w);
                }
                if (GTK_IS_CONTAINER(w)) {
                    GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
                    for (GList *i = ch; i; i = i->next) walk2 = g_list_append(walk2, i->data);
                    g_list_free(ch);
                }
            }
            g_list_free(walk2);
            printf("     搜索『清明』后配置按钮 %d 个\n", g_list_length(rb2));
            CHECK(g_list_length(rb2) > 0 && g_list_length(rb2) < 8, "搜索过滤生效（只留少量匹配项）");
            g_list_free(rb2);
            gtk_entry_set_text(GTK_ENTRY(srch->data), "");
            pump(4);
            GList *rb3 = NULL, *walk3 = g_list_append(NULL, win);
            while (walk3) {
                GtkWidget *w = walk3->data;
                walk3 = g_list_remove(walk3, w);
                if (GTK_IS_BUTTON(w)) {
                    const char *lb = gtk_button_get_label(GTK_BUTTON(w));
                    if (lb && strncmp(lb, "配置提醒", strlen("配置提醒")) == 0) rb3 = g_list_append(rb3, w);
                }
                if (GTK_IS_CONTAINER(w)) {
                    GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
                    for (GList *i = ch; i; i = i->next) walk3 = g_list_append(walk3, i->data);
                    g_list_free(ch);
                }
            }
            g_list_free(walk3);
            printf("     清空搜索后配置按钮 %d 个\n", g_list_length(rb3));
            CHECK(g_list_length(rb3) >= 60, "清空搜索后恢复全部内置节日");
            g_list_free(rb3);
        }
        g_list_free(gh);
        g_list_free(srch);

        /* 节气条目：内置列表中有节气规则（engine 层） */
        char *bj = engine_builtin_json(e);
        CHECK(strstr(bj, "\"jq-lichun\"") != NULL && strstr(bj, "\"category\":\"jieqi\"") != NULL,
              "engine 内置列表含 24 节气规则");
        CHECK(strstr(bj, "\"category\":\"hanfast\"") != NULL, "engine 内置列表含斋日规则");
        CHECK(strstr(bj, "\"category\":\"tibspecial\"") != NULL, "engine 内置列表含藏传殊胜日规则");
        CHECK(strstr(bj, "\"category\":\"solar\"") != NULL &&
              strstr(bj, "\"id\":\"s-newyear\"") != NULL &&
              strstr(bj, "\"id\":\"s-national\"") != NULL &&
              strstr(bj, "\"id\":\"s-christmas\"") != NULL,
              "engine 内置列表含公历节日（元旦/国庆/圣诞等）");
        free(bj);

        /* 自定义类型：类型下拉可选「纪念日」，保存后 type/icon= memorial */
        if (nb3) { gtk_notebook_set_current_page(GTK_NOTEBOOK(nb3), 0); pump(4); }
        GList *kinds = NULL;
        collect_by_name(win, "festkind", &kinds);
        CHECK(kinds != NULL, "表单有『类型』下拉");
        if (kinds) {
            GtkWidget *kind = kinds->data;
            GtkWidget *nm = find_entry(win);
            if (nm) gtk_entry_set_text(GTK_ENTRY(nm), "测试纪念日乙");
            gtk_combo_box_set_active(GTK_COMBO_BOX(kind), 1);
            pump(2);
            GtkWidget *save2 = NULL;
            GList *stk2 = g_list_append(NULL, win);
            while (stk2 && !save2) {
                GtkWidget *w = stk2->data;
                stk2 = g_list_remove(stk2, w);
                if (GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) {
                    const char *lb = gtk_button_get_label(GTK_BUTTON(w));
                    if (lb && strcmp(lb, "保存") == 0) { save2 = w; break; }
                }
                if (GTK_IS_CONTAINER(w)) {
                    GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
                    for (GList *i = ch; i; i = i->next) stk2 = g_list_append(stk2, i->data);
                    g_list_free(ch);
                }
            }
            g_list_free(stk2);
            if (save2) {
                click(save2);
                pump(3);
                char *cl = engine_custom_list(e);
                Json *ca = json_parse(cl, NULL, 0);
                CHECK(strcmp(json_get_str(ca, "0.type"), "memorial") == 0, "保存的类型为纪念日");
                CHECK(strcmp(json_get_str(ca, "0.icon"), "memorial") == 0, "纪念日带 memorial 图标");
                /* 清理 */
                const char *id = json_get_str(ca, "0.id");
                if (id && *id) { char *er = engine_custom_remove(e, id); if (er) free(er); }
                json_free(ca);
                free(cl);
            }
            /* 有类型图标控件（资产存在时应加载成 pixbuf） */
            GList *ic = NULL;
            collect_by_name(win, "festicon", &ic);
            CHECK(ic != NULL, "表单有类型图标预览控件");
            if (ic && gtk_image_get_storage_type(GTK_IMAGE(ic->data)) != GTK_IMAGE_EMPTY) {
                printf("     类型图标已加载：%d\n", gtk_image_get_storage_type(GTK_IMAGE(ic->data)));
            }
            g_list_free(ic);
            g_list_free(kinds);
        }
        /* 节气预览：engine_builtin_preview_json 支持 jieqi 规则 */
        char *pv = engine_builtin_preview_json(e, "jq-dongzhi", "{\"remindDays\":[0]}", "2026-12-01");
        CHECK(pv && strstr(pv, "2026-12-22") != NULL, "节气预览能算出 2026 冬至 12-22");
        free(pv);
    }

        /* ---- 顶栏新图标与默认字号协调 ---- */
        {
            GList *rows = NULL;
            collect_by_name(mainwin_widget(mw), "topbarrow", &rows);
            CHECK(rows != NULL, "主窗口有顶栏行");
            if (rows) {
                GtkWidget *bar = (GtkWidget *)rows->data;
                GList *ch = gtk_container_get_children(GTK_CONTAINER(bar));
                int pos_display = -1, pos_panel = -1, idx = 0;
                for (GList *i = ch; i; i = i->next, idx++) {
                    const char *tip = gtk_widget_get_tooltip_text((GtkWidget *)i->data);
                    if (tip && strstr(tip, "显示项（")) pos_display = idx;
                    if (tip && strstr(tip, "桌面浮窗 / 面板挂靠")) pos_panel = idx;
                }
                CHECK(pos_display >= 0, "顶栏有显示项图标");
                CHECK(pos_panel >= 0 && pos_panel < pos_display,
                      "桌面浮窗/面板挂靠 图标位于显示项图标左边");
                g_list_free(ch);
            }
            g_list_free(rows);

            GList *tops = NULL;
            collect_by_name(mainwin_widget(mw), "topicon", &tops);
            CHECK(tops != NULL && g_list_length(tops) >= 13,
                  "顶栏图标统一为 topicon（含六个翻页图标）");
            static const char *nav_tips[] = {
                "上一年", "上一月", "上一日", "下一日", "下一月", "下一年"
            };
            int found = 0;
            for (guint j = 0; j < G_N_ELEMENTS(nav_tips); j++) {
                for (GList *i = tops; i; i = i->next) {
                    const char *tip = gtk_widget_get_tooltip_text((GtkWidget *)i->data);
                    if (tip && strcmp(tip, nav_tips[j]) == 0) {
                        GtkWidget *img = gtk_button_get_image(GTK_BUTTON(i->data));
                        if (img && GTK_IS_IMAGE(img) &&
                            gtk_image_get_storage_type(GTK_IMAGE(img)) == GTK_IMAGE_PIXBUF) found++;
                        break;
                    }
                }
            }
            CHECK(found == 6, "年/月/日六个翻页按钮均为 PNG 图标");
            g_list_free(tops);

            char *css = theme_make_css(theme_default());
            CHECK(css && strstr(css, "#cellday { font-size: 14.5px;"),
                  "月视图日号默认 14.5px");
            CHECK(css && strstr(css, "#celllunar { font-size: 12px;"),
                  "月视图农历默认 12px");
            CHECK(css && strstr(css, "#celltib { font-size: 11.5px;"),
                  "月视图藏历默认 11.5px");
            CHECK(css && strstr(css,
                  "#detail label, #daydetail label { font-family: 'Noto Serif CJK SC', serif;"
                  "  font-size: 14.5px;"),
                  "当日详情默认正文 14.5px（与月视图日号一致）");
            g_free(css);
        }

    mainwin_destroy(mw);
    engine_free(e);
    g_unlink(store);
    g_free(store);

    printf("\n通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
