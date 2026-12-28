/* test_tododlg.c —— 待办事项 GUI 测试（需要 X display 或 Xvfb）
 *
 * 覆盖：
 *   1. 主窗口菜单入口「待办事项」能创建并显示对话框
 *   2. 对话框内可新建待办（标题/概要/详述/日期），写盘为合法 JSON
 *   3. 清单行勾选按钮切换完成状态并更新计数
 *   4. 从浮窗也能看到今日待办（标题 + 悬停提示为概要）
 *   5. 浮窗勾选完成 → 数据落盘、浮窗重绘
 *   6. 详情弹窗渲染 Markdown（标题/粗体/列表/引用/代码）
 *   7. 跨日未完成提醒（widget 通知回调收到、同日去重）
 *
 * 用法：./test_tododlg   （无头环境用 xvfb-run）
 */
#include "engine.h"
#include "json.h"
#include "mainwin.h"
#include "widget.h"
#include "todo.h"
#include "tododlg.h"
#include "todoview.h"
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  ✓ %s\n", msg); \
    else { printf("  ✗ %s\n", msg); g_fail++; } \
} while (0)

static void pump(int n) {
    for (int i = 0; i < n; i++) {
        while (gtk_events_pending()) gtk_main_iteration();
        g_usleep(8000);
    }
}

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

static void collect_name(GtkWidget *root, const char *name, GList **out) {
    if (!root) return;
    const char *n = gtk_widget_get_name(root);
    if (n && strcmp(n, name) == 0) *out = g_list_append(*out, root);
    if (!GTK_IS_CONTAINER(root)) return;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    for (GList *i = ch; i; i = i->next) collect_name(GTK_WIDGET(i->data), name, out);
    g_list_free(ch);
}

static GtkWidget *find_named(GtkWidget *root, const char *name) {
    GList *l = NULL;
    collect_name(root, name, &l);
    GtkWidget *w = l ? GTK_WIDGET(l->data) : NULL;
    g_list_free(l);
    return w;
}

/* 找到表单里的第 n 个 GtkEntry（标题、概要、日期） */
static void collect_entries(GtkWidget *root, GList **out) {
    if (!root) return;
    if (GTK_IS_ENTRY(root) && !GTK_IS_SPIN_BUTTON(root)) *out = g_list_append(*out, root);
    if (!GTK_IS_CONTAINER(root)) return;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    for (GList *i = ch; i; i = i->next) collect_entries(GTK_WIDGET(i->data), out);
    g_list_free(ch);
}

static GtkWidget *find_textview(GtkWidget *root) {
    if (!root) return NULL;
    if (GTK_IS_TEXT_VIEW(root)) return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next) hit = find_textview(GTK_WIDGET(i->data));
    g_list_free(ch);
    return hit;
}

/* 模拟点击：直接 emit clicked */
static void click(GtkWidget *b) {
    g_signal_emit_by_name(b, "clicked");
}

/* 判断控件是否完整落在窗口内容区内（用于验证保存按钮没有被裁切） */
static gboolean inside_content(GtkWidget *w, GtkWidget *content) {
    if (!w || !content || !gtk_widget_get_mapped(w) || !gtk_widget_get_mapped(content))
        return FALSE;
    GdkWindow *ww = gtk_widget_get_window(w);
    GdkWindow *cw = gtk_widget_get_window(content);
    if (!ww || !cw) return FALSE;
    int wx, wy, cx, cy;
    gdk_window_get_origin(ww, &wx, &wy);
    gdk_window_get_origin(cw, &cx, &cy);
    GtkAllocation a, ca;
    gtk_widget_get_allocation(w, &a);
    gtk_widget_get_allocation(content, &ca);
    return wx >= cx - 2 && wy >= cy - 2 &&
           wx + a.width <= cx + ca.width + 2 &&
           wy + a.height <= cy + ca.height + 2;
}

/* 从统计标签「共 N 项 · 完成 X 项 · 未完成 Y 项」里取总数 */
static int parse_total(const char *s) {
    if (!s) return -1;
    const char *p = strstr(s, "共 ");
    return p ? atoi(p + 3) : -1;
}

static int g_notify_count = 0;
static gboolean g_notify_ok = TRUE;   /* 模拟通知发送失败（libnotify 未初始化） */
static char g_notify_body[1024] = "";
static gboolean test_notify(const char *title, const char *body, void *data) {
    (void)title; (void)data;
    g_notify_count++;
    snprintf(g_notify_body, sizeof(g_notify_body), "%s", body ? body : "");
    return g_notify_ok;
}

int main(int argc, char **argv) {
    const char *cfg = "/tmp/luntib-todo-test";
    g_setenv("XDG_CONFIG_HOME", cfg, TRUE);
    g_mkdir_with_parents(cfg, 0700);
    char *tp = g_build_filename(cfg, "luntib", "todos.json", NULL);
    g_unlink(tp);
    g_free(tp);

    gtk_init(&argc, &argv);
    Engine *e = engine_new("/tmp/luntib-todo-engine");
    if (!e) { fprintf(stderr, "引擎初始化失败\n"); return 1; }

    printf("\n[1] 主窗口入口打开待办对话框\n");
    MainWin *mw = mainwin_create(e);
    mainwin_show(mw);
    pump(20);
    mainwin_open_todos(mw, "2026-12-18", TRUE);
    pump(6);
    GtkWidget *win = find_window("待办事项");
    CHECK(win != NULL, "待办事项对话框已创建");
    if (!win) { mainwin_destroy(mw); engine_free(e); return 1; }

    printf("\n[2] 在对话框里新建待办\n");
    /* 表单输入框按专用名称定位，避免与顶部搜索框混淆 */
    GtkWidget *e_title = find_named(win, "tdform_title");
    GtkWidget *e_sum = find_named(win, "tdform_summary");
    GtkWidget *e_date = find_named(win, "tdform_date");
    GtkWidget *tv = find_textview(win);
    CHECK(e_title && e_sum && e_date && tv, "标题/概要/日期/详述控件齐全");
    GtkWidget *mdbar = find_named(win, "mditoolbar");
    CHECK(mdbar != NULL, "详述编辑区含 Markdown 格式工具栏");
    if (mdbar) {
        GList *tkids = gtk_container_get_children(GTK_CONTAINER(mdbar));
        CHECK(g_list_length(tkids) == 9, "工具栏含 9 个格式按钮");
        g_list_free(tkids);
    }

    gtk_entry_set_text(GTK_ENTRY(e_title), "写周报");
    gtk_entry_set_text(GTK_ENTRY(e_sum), "给本周工作收个尾");
    gtk_entry_set_text(GTK_ENTRY(e_date), "2026-12-18");
    GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_set_text(tb,
        "# 周报\n\n- 完成 A\n- 进行中 B\n\n> 引用一句\n\n`代码` 与 **粗体**", -1);
    /* 保存按钮固定可见、命名 tdsave */
    GtkWidget *btn_save = find_named(win, "tdsave");
    CHECK(btn_save != NULL, "找到固定可见的「保存」按钮（tdsave）");
    if (btn_save) { click(btn_save); pump(4); }

    char *jp = g_build_filename(cfg, "luntib", "todos.json", NULL);
    char *txt = NULL;
    gboolean ok = g_file_get_contents(jp, &txt, NULL, NULL);
    CHECK(ok && txt != NULL, "todos.json 已写入");
    if (ok && txt) {
        Json *j = json_parse(txt, NULL, 0);
        CHECK(j && json_len(json_get(j, "items")) == 1, "JSON 中有一条待办");
        if (j) {
            const Json *it = json_path(j, "items.0");
            CHECK(strcmp(json_get_str(it, "title"), "写周报") == 0 &&
                  strcmp(json_get_str(it, "summary"), "给本周工作收个尾") == 0 &&
                  strcmp(json_get_str(it, "date"), "2026-12-18") == 0,
                  "标题/概要/日期写入正确");
            CHECK(strstr(json_get_str(it, "detail"), "# 周报") != NULL,
                  "Markdown 详述完整保存");
            CHECK(!json_get_bool(it, "done"), "新待办默认未完成");
            json_free(j);
        }
        g_free(txt);
    }

    printf("\n[3] 清单行完成勾选与计数\n");
    GList *checks = NULL;
    collect_name(win, "tdcheck", &checks);
    CHECK(g_list_length(checks) == 1, "清单里出现一行（带完成勾）");
    GtkWidget *cnt = find_named(win, "tdcount");
    CHECK(cnt && strstr(gtk_label_get_text(GTK_LABEL(cnt)), "共 1 项 · 完成 0 项"),
          "头部计数：共 1 项 · 完成 0 项");
    if (checks) {
        click(GTK_WIDGET(checks->data));
        pump(6);
    }
    g_list_free(checks);
    CHECK(cnt && strstr(gtk_label_get_text(GTK_LABEL(cnt)), "完成 1 项") != NULL,
          "勾选后计数变为完成 1 项");

    printf("\n[4] 详情弹窗渲染 Markdown\n");
    {
        char *mk = tododlg_markdown_to_markup(
            "# 周报\n\n- 完成 A\n\n> 引用一句\n\n`代码` 与 **粗体** 和 *斜体*");
        CHECK(mk && strstr(mk, "size='xx-large'") && strstr(mk, "<b>粗体</b>") &&
              strstr(mk, "• 完成 A") && strstr(mk, "<tt>代码</tt>") &&
              strstr(mk, "<i>") && !strstr(mk, "**"),
              "Markdown 转 Pango markup：标题/粗体/列表/代码/斜体");
        g_free(mk);
        char *mk2 = tododlg_markdown_to_markup("原样 <b>不解释</b> & \"引号\"");
        CHECK(mk2 && strstr(mk2, "&lt;b&gt;") && strstr(mk2, "&amp;"),
              "HTML 特殊字符被转义，不会注入标签");
        g_free(mk2);
    }

    printf("\n[4b] 详情弹窗里的标题/概要转义正确（不出现字面 &amp; &lt;）\n");
    {
        char tid[24] = "";
        {
            GList *opens = NULL;
            collect_name(win, "tdopen", &opens);
            if (opens) {
                const char *p = (const char *)g_object_get_data(G_OBJECT(opens->data), "tid");
                if (p) snprintf(tid, sizeof(tid), "%s", p);
            }
            g_list_free(opens);
        }
        CHECK(tid[0] != 0, "从清单行拿到待办 id");
        TodoStore *tsd = todo_new(todo_default_path());
        if (tid[0]) {
            todo_update(tsd, tid, "写周报", "任务 <A&B> 说明", "详述", "2026-12-18");
            todo_detail_dialog(tsd, tid, NULL, NULL, NULL);
            pump(6);
            GtkWidget *dw = find_window("待办详情");
            CHECK(dw != NULL, "详情弹窗已打开");
            if (dw) {
                GtkWidget *sum = find_named(dw, "tddetailsum");
                GtkWidget *ttl = find_named(dw, "tddetailtitle");
                const char *st = sum ? gtk_label_get_text(GTK_LABEL(sum)) : "";
                const char *tt = ttl ? gtk_label_get_text(GTK_LABEL(ttl)) : "";
                printf("     概要: %s\n", st);
                CHECK(strcmp(st, "任务 <A&B> 说明") == 0,
                      "概要原文显示（没有二次转义成 &amp; / &lt;）");
                CHECK(strcmp(tt, "写周报") == 0, "标题原文显示");
                GtkWidget *bd = find_named(dw, "tddetailbody");
                CHECK(ttl && gtk_label_get_selectable(GTK_LABEL(ttl)) &&
                      sum && gtk_label_get_selectable(GTK_LABEL(sum)) &&
                      bd && gtk_label_get_selectable(GTK_LABEL(bd)),
                      "待办详情标题/概要/详述均可选中复制");
                GList *dws = NULL, *cur = NULL;
                collect_name(dw, "tdcopybtn", &cur);
                (void)dws;
                CHECK(cur != NULL, "详情弹窗提供「复制内容」按钮");
                g_list_free(cur);
                gtk_dialog_response(GTK_DIALOG(dw), GTK_RESPONSE_CLOSE);
                pump(4);
                CHECK(find_window("待办详情") == NULL, "点关闭后详情弹窗销毁");
            }
        }
        todo_free(tsd);
    }

    printf("\n[5] 浮窗显示今日待办 + 悬停概要\n");
    widget_refresh_last();
    /* 造一个浮窗（mainwin 场景下没有 widget_create 过也照样建一个） */
    GtkWidget *wg = widget_create(e, NULL, NULL);
    gtk_widget_show_all(wg);
    pump(4);
    /* 先把 18 日那条改回未完成，浮窗只显示「今天」的待办，需以真实今天为准 */
    char today[16];
    todo_date_today(today, sizeof(today));
    {
        TodoStore *ts = todo_new(NULL);
        char *tid = todo_add(ts, "浮窗里的今日待办", "悬停看到的概要", "**详述**", today);
        /* 把上一步那条 18 日待办改回未完成并清掉其它今日项，保证只剩本条 */
        TodoStore *all = todo_new(todo_default_path());
        for (int i = todo_count(all) - 1; i >= 0; i--) {
            const TodoItem *x = todo_get(all, i);
            if (!x) continue;
            if (strcmp(x->date, today) == 0 && strcmp(x->id, tid) != 0)
                todo_remove(all, x->id);
        }
        todo_free(all);
        widget_refresh(wg);
        pump(4);
        GList *titles = NULL;
        collect_name(wg, "wtodotitle", &titles);
        gboolean found_title = FALSE, found_tip = FALSE;
        for (GList *i = titles; i; i = i->next) {
            GtkWidget *b = GTK_WIDGET(i->data);
            const char *lab = gtk_button_get_label(GTK_BUTTON(b));
            const char *tip = gtk_widget_get_tooltip_text(b);
            if (lab && strcmp(lab, "浮窗里的今日待办") == 0) found_title = TRUE;
            if (tip && strstr(tip, "悬停看到的概要") != NULL) found_tip = TRUE;
        }
        g_list_free(titles);
        CHECK(found_title, "浮窗显示今日待办标题");
        CHECK(found_tip, "浮窗待办悬停提示为概要");
        todo_free(ts);
        g_free(tid);
    }

    printf("\n[6] 浮窗勾选完成 → 落盘\n");
    {
        GList *wchecks = NULL;
        collect_name(wg, "wtodocheck", &wchecks);
        CHECK(g_list_length(wchecks) >= 1, "浮窗待办行带完成勾");
        if (wchecks) {
            GtkWidget *b = GTK_WIDGET(wchecks->data);
            char id[24] = "";
            const char *idp = (const char *)g_object_get_data(G_OBJECT(b), "tid");
            if (idp) snprintf(id, sizeof(id), "%s", idp);
            click(b);
            pump(8);
            /* 数据文件里该条目应变为 done=true（或已被重新建表移除） */
            TodoStore *chk = todo_new(todo_default_path());
            const TodoItem *it = todo_find_ptr(chk, id);
            CHECK(it != NULL && it->done, "点击浮窗勾后条目落盘为已完成");
            todo_free(chk);
        }
        g_list_free(wchecks);
    }

    printf("\n[7] 昨日未完成提醒（去重 / 发送失败可重试）\n");
    {
        char yest[16];
        todo_date_shift(today, -1, yest, sizeof(yest));
        TodoStore *ts = todo_new(NULL);
        char *oid = todo_add(ts, "昨天没做完的事", "概要", "", yest);
        /* 先让通知回调"发失败"：既不能写去重标记，也不能把内存里标成已提醒 */
        g_notify_ok = FALSE;
        g_notify_count = 0;
        widget_set_notify_cb(wg, test_notify, NULL);
        widget_refresh(wg);
        pump(4);
        CHECK(g_notify_count == 1, "回调失败前仍会尝试通知");
        char *rp0 = g_build_filename(cfg, "luntib", "todo-remind.txt", NULL);
        CHECK(!g_file_test(rp0, G_FILE_TEST_EXISTS), "通知没发出去时不写去重标记文件");
        g_notify_ok = TRUE;
        widget_refresh(wg);
        pump(4);
        CHECK(g_notify_count == 2 && strstr(g_notify_body, "昨天没做完的事") != NULL,
              "下次刷新重试并成功发出「昨日未完成」通知且含条目");
        CHECK(g_file_test(rp0, G_FILE_TEST_EXISTS), "发送成功后落去重标记文件");
        int c1 = g_notify_count;
        widget_refresh(wg);
        pump(4);
        CHECK(g_notify_count == c1, "同一天重复刷新不重复提醒");
        g_free(rp0);
        todo_remove(ts, oid);
        todo_free(ts);
        g_free(oid);
    }

    printf("\n[8] 三类任务表单与类型选择\n");
    {
        GtkWidget *cb_type = find_named(win, "tdtype");
        GtkWidget *e_due = find_named(win, "tdduerow");
        GtkWidget *box_long = find_named(win, "tdlongrow");
        GtkWidget *box_recur = find_named(win, "tdrecurrow");
        CHECK(cb_type != NULL && e_due != NULL && box_long != NULL && box_recur != NULL,
              "表单含任务类型与三类字段容器");
        if (cb_type && e_due && box_long && box_recur) {
            /* 切到长期：长期字段显示，循环隐藏 */
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(cb_type), "longterm");
            pump(2);
            CHECK(gtk_widget_get_visible(box_long) && !gtk_widget_get_visible(box_recur),
                  "长期类型只显示起止字段");
            /* 切到循环 */
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(cb_type), "recurring");
            pump(2);
            CHECK(gtk_widget_get_visible(box_recur) && !gtk_widget_get_visible(box_long),
                  "循环类型只显示历法/区间字段");
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(cb_type), "daily");
            pump(2);
        }

        /* 用完整 API 建三类任务并验证列表过滤 */
        TodoStore *tx = todo_new(NULL);
        TodoExtra x;
        todo_extra_default(&x);
        char *a = todo_add_full(tx, "当日计划", "", "", &x);
        todo_extra_default(&x);
        x.type = TODO_LONGTERM;
        g_snprintf(x.date, sizeof(x.date), "2026-12-10");
        g_snprintf(x.due_date, sizeof(x.due_date), "2026-12-31");
        char *b = todo_add_full(tx, "长期计划", "", "", &x);
        todo_extra_default(&x);
        x.type = TODO_RECURRING;
        g_snprintf(x.from_md, sizeof(x.from_md), "12-01");
        g_snprintf(x.to_md, sizeof(x.to_md), "12-31");
        char *c = todo_add_full(tx, "每年计划", "", "", &x);
        const char *cal = "{\"solarMonth\":12,\"solarDay\":18,"
                          "\"lunarMonth\":11,\"lunarDay\":1,"
                          "\"tibetanMonth\":10,\"tibetanDay\":10}";
        GPtrArray *l = todo_list_for_date_full(tx, "2026-12-18", TRUE, cal);
        int na = 0, nb = 0, nc = 0;
        for (guint i = 0; i < l->len; i++) {
            const TodoItem *it = g_ptr_array_index(l, i);
            if (it->type == TODO_DAILY) na++;
            if (it->type == TODO_LONGTERM) nb++;
            if (it->type == TODO_RECURRING) nc++;
        }
        CHECK(na == 1 && nb == 1 && nc == 1, "三类任务同日都进入浮窗列表");
        g_ptr_array_free(l, TRUE);

        /* 期限文字三种模式 */
        const TodoItem *itb = todo_find_ptr(tx, b);
        char *d1 = todo_deadline_text(itb, 0, 0);
        char *d2 = todo_deadline_text(itb, 1, 1);
        CHECK(d1 && d2 && strstr(d2, "截止") != NULL, "期限文字倒计时/终止日期均生成");
        g_free(d1); g_free(d2);

        todo_remove(tx, a); todo_remove(tx, b); todo_remove(tx, c);
        g_free(a); g_free(b); g_free(c);
        todo_free(tx);
    }

    printf("\n[8b] 待办显示配置（颜色/期限样式/信息开关）\n");
    {
        char *vp = g_build_filename(cfg, "luntib", "todoview.json", NULL);
        g_unlink(vp);
        TodoViewModel *tv = todoview_new(vp);
        const TodoViewCfg *c0 = todoview_get(tv);
        CHECK(c0 && c0->deadline_mode == 0 && c0->precision == 0 &&
              c0->show[TODOVIEW_SHOW_SOLAR] == 1, "默认配置：倒计时/天/全显示");
        TodoViewCfg c = *c0;
        g_snprintf(c.color_daily, sizeof(c.color_daily), "#112233");
        g_snprintf(c.color_longterm, sizeof(c.color_longterm), "#445566");
        c.deadline_mode = 1;
        c.precision = 1;
        c.show[TODOVIEW_SHOW_LUNAR] = 0;
        c.show[TODOVIEW_SHOW_QUOTE] = 0;
        todoview_set(tv, &c);
        TodoViewModel *tv2 = todoview_new(vp);
        const TodoViewCfg *c2 = todoview_get(tv2);
        CHECK(strcmp(c2->color_daily, "#112233") == 0 &&
              strcmp(c2->color_longterm, "#445566") == 0 &&
              c2->deadline_mode == 1 && c2->precision == 1,
              "颜色与期限样式落盘并可读回");
        CHECK(c2->show[TODOVIEW_SHOW_LUNAR] == 0 &&
              c2->show[TODOVIEW_SHOW_QUOTE] == 0 &&
              c2->show[TODOVIEW_SHOW_SOLAR] == 1,
              "信息开关分别保存");
        CHECK(todoview_valid_color("#AABBCC") && !todoview_valid_color("red"),
              "颜色合法性校验");
        todoview_reset(tv);
        CHECK(todoview_get(tv)->show[TODOVIEW_SHOW_LUNAR] == 1, "恢复默认");
        todoview_free(tv);
        todoview_free(tv2);
        g_unlink(vp);
        g_free(vp);
    }

    printf("\n[8c] 范围查看 / 关键字搜索 / 过滤 / 批量管理\n");
    {
        TodoStore *ts = todo_new(todo_default_path());
        TodoExtra x;
        todo_extra_default(&x);
        snprintf(x.date, sizeof(x.date), "2026-12-20");
        char *id1 = todo_add_full(ts, "诗词测验", "李白", "静夜思全文", &x);
        snprintf(x.date, sizeof(x.date), "2026-12-15");
        snprintf(x.due_date, sizeof(x.due_date), "2026-12-28");
        x.type = TODO_LONGTERM;
        char *id2 = todo_add_full(ts, "长期计划", "年度", "完成项目", &x);
        todo_extra_default(&x);
        x.type = TODO_RECURRING;
        x.cal = TODO_CAL_SOLAR;
        snprintf(x.from_md, sizeof(x.from_md), "12-01");
        snprintf(x.to_md, sizeof(x.to_md), "12-31");
        char *id3 = todo_add_full(ts, "每年体检", "年度体检", "", &x);
        todo_free(ts);

        /* 找到筛选栏控件 */
        GtkWidget *cb_range = find_named(win, "tdrange");
        GtkWidget *e_search = find_named(win, "tdsearch");
        GtkWidget *cb_ftype = find_named(win, "tdftype");
        GtkWidget *cb_fdone = find_named(win, "tdfdone");
        CHECK(cb_range && e_search && cb_ftype && cb_fdone,
              "筛选栏含范围/搜索/类型/状态四个控件");

        GtkWidget *cnt = find_named(win, "tdcount");
        /* 按周：2026-12-13~12-19，命中 写周报 + 长期计划 + 每年体检 */
        if (cb_range) gtk_combo_box_set_active(GTK_COMBO_BOX(cb_range), 1);
        pump(4);
        const char *ct = cnt ? gtk_label_get_text(GTK_LABEL(cnt)) : "";
        CHECK(strstr(ct, "共 3 项") != NULL, "按周查看统计本周所有待办与完成情况");
        printf("     按周统计: %s\n", ct ? ct : "(null)");

        /* 按月：全部 4 条都落入 12 月 */
        if (cb_range) gtk_combo_box_set_active(GTK_COMBO_BOX(cb_range), 2);
        pump(4);
        ct = cnt ? gtk_label_get_text(GTK_LABEL(cnt)) : "";
        printf("     按月统计: %s\n", ct);
        int month_n = parse_total(ct);
        CHECK(month_n >= 4, "按月查看包含当月长期与循环待办");

        /* 关键字搜索命中详述中的「静夜思」 */
        if (e_search) gtk_entry_set_text(GTK_ENTRY(e_search), "静夜思");
        pump(4);
        ct = cnt ? gtk_label_get_text(GTK_LABEL(cnt)) : "";
        CHECK(strstr(ct, "共 1 项") != NULL, "关键字搜索覆盖详述内容");
        if (e_search) gtk_entry_set_text(GTK_ENTRY(e_search), "");
        pump(4);

        /* 过滤：仅长期任务 */
        if (cb_ftype) gtk_combo_box_set_active(GTK_COMBO_BOX(cb_ftype), 2);
        pump(4);
        ct = cnt ? gtk_label_get_text(GTK_LABEL(cnt)) : "";
        CHECK(strstr(ct, "共 1 项") != NULL, "按任务类型过滤（长期任务）");
        if (cb_ftype) gtk_combo_box_set_active(GTK_COMBO_BOX(cb_ftype), 0);
        pump(4);

        /* 过滤：仅已完成（写周报在 [3] 已勾选） */
        if (cb_fdone) gtk_combo_box_set_active(GTK_COMBO_BOX(cb_fdone), 2);
        pump(4);
        ct = cnt ? gtk_label_get_text(GTK_LABEL(cnt)) : "";
        printf("     状态过滤: %s\n", ct);
        CHECK(strstr(ct, "未完成 0 项") != NULL && strstr(ct, "共 1 项") == NULL,
              "按完成状态过滤（只显示已完成）");
        if (cb_fdone) gtk_combo_box_set_active(GTK_COMBO_BOX(cb_fdone), 0);
        pump(4);

        /* 批量：进入批量模式、全选、标记完成、再标记未完成 */
        GtkWidget *bbtn = find_named(win, "tdbatchbar");
        GtkWidget *batch_toggle = find_named(win, "tdbatchtoggle");
        CHECK(batch_toggle != NULL, "存在「批量管理」切换按钮");
        if (batch_toggle) click(batch_toggle);
        pump(4);
        CHECK(bbtn && gtk_widget_get_visible(bbtn), "批量工具栏进入批量模式后显示");

        GtkWidget *allb = find_named(win, "tdbatchall");
        GtkWidget *bdone = find_named(win, "tdbatchdone");
        GtkWidget *bundone = find_named(win, "tdbatchundone");
        GtkWidget *bdue = find_named(win, "tdbatchdue");
        GtkWidget *bdel = find_named(win, "tdbatchdel");
        CHECK(allb && bdone && bundone && bdue && bdel,
              "批量工具栏含全选/完成/未完成/改期限/删除");
        if (allb) click(allb);
        pump(4);
        GtkWidget *bnum = find_named(win, "tdbatchcount");
        const char *bs = bnum ? gtk_label_get_text(GTK_LABEL(bnum)) : "";
        printf("     批量全选: %s\n", bs);
        char want[32];
        snprintf(want, sizeof(want), "已选 %d 项", month_n);
        CHECK(bs && strstr(bs, want) != NULL, "批量全选覆盖当前范围全部待办");
        if (bdone) click(bdone);
        pump(4);
        {
            TodoStore *ts = todo_new(todo_default_path());
            int done_n = 0;
            for (int i = 0; i < todo_count(ts); i++)
                if (todo_get(ts, i)->done) done_n++;
            CHECK(done_n >= 4, "批量标记完成写入全部所选待办");
            todo_free(ts);
        }
        if (allb) click(allb);   /* 重新全选 */
        pump(4);
        if (bundone) click(bundone);
        pump(4);
        {
            TodoStore *ts = todo_new(todo_default_path());
            int done_n = 0;
            for (int i = 0; i < todo_count(ts); i++)
                if (todo_get(ts, i)->done) done_n++;
            CHECK(done_n == 0, "批量标记未完成写入全部所选待办");
            todo_free(ts);
        }

        /* 恢复默认筛选与视图状态 */
        if (batch_toggle) click(batch_toggle);
        if (cb_range) gtk_combo_box_set_active(GTK_COMBO_BOX(cb_range), 0);
        pump(4);
        /* 清理本段新增的三条 */
        {
            TodoStore *ts = todo_new(todo_default_path());
            todo_remove(ts, id1 ? id1 : "");
            todo_remove(ts, id2 ? id2 : "");
            todo_remove(ts, id3 ? id3 : "");
            todo_free(ts);
        }
    }

    printf("\n[9] 独立「桌面浮窗配置」页面\n");
    {
        mainwin_open_settings(mw);
        pump(6);
        GtkWidget *sd = find_window("系统设置");
        CHECK(sd != NULL, "系统设置对话框已创建");
        if (sd) {
            GtkWidget *nb = find_named(sd, "settingsnb");
            CHECK(nb != NULL, "设置对话框有 Notebook");
            if (nb) {
                gint pages = gtk_notebook_get_n_pages(GTK_NOTEBOOK(nb));
                CHECK(pages == 3, "系统设置共 3 个 TAB（含 Panel 插件页）");
            }
            gtk_widget_hide(sd);   /* 由主窗口持有，交给 mainwin_destroy 释放 */
            pump(3);
        }
        mainwin_open_widget_cfg(mw);
        pump(6);
        GtkWidget *wd = find_window("桌面浮窗配置");
        CHECK(wd != NULL, "独立浮窗配置对话框已创建");
        if (wd) {
            GtkWidget *wf = find_named(wd, "wstylefont");
            CHECK(wf != NULL, "浮窗配置含组件独立字体设置");
            gtk_widget_hide(wd);
            pump(3);
        }
    }

    printf("\n[10] 保存按钮始终可见 + 左侧快速添加\n");
    {
        GtkWidget *save = find_named(win, "tdsave");
        GtkWidget *form_sw = find_named(win, "tdformsw");
        GtkWidget *q = find_named(win, "tdquick");
        GtkWidget *qadd = find_named(win, "tdquickadd");
        CHECK(save && form_sw && q && qadd,
              "右侧表单滚动区、固定保存按钮与快速添加栏齐全");
        GtkWidget *content = gtk_bin_get_child(GTK_BIN(win));
        /* 把窗口压到较矮尺寸，验证保存按钮仍不被裁掉 */
        gtk_window_resize(GTK_WINDOW(win), 780, 460);
        pump(10);
        CHECK(inside_content(save, content),
              "窗口缩至 460px 高时「保存」按钮仍完整可见");
        gtk_window_resize(GTK_WINDOW(win), 860, 620);
        pump(6);

        /* 快速添加：回车即建一条当日待办 */
        /* 当前对话框查看日为 2026-12-18，快速添加应落在该日 */
        const char *view_date = "2026-12-18";
        gtk_entry_set_text(GTK_ENTRY(q), "快速记一件事");
        g_signal_emit_by_name(q, "activate");
        pump(6);
        TodoStore *ts = todo_new(todo_default_path());
        int found = 0;
        char qid[24] = "";
        for (int i = 0; i < todo_count(ts); i++) {
            const TodoItem *it = todo_get(ts, i);
            if (it && strcmp(it->title, "快速记一件事") == 0) {
                found++;
                snprintf(qid, sizeof(qid), "%s", it->id);
                CHECK(strcmp(it->date, view_date) == 0 && it->type == TODO_DAILY,
                      "快速添加创建当前查看日期的当日待办");
            }
        }
        CHECK(found == 1, "快速添加写入一条待办");
        CHECK(strcmp(gtk_entry_get_text(GTK_ENTRY(q)), "") == 0,
              "快速添加后输入框自动清空");
        if (qid[0]) todo_remove(ts, qid);
        todo_free(ts);
        pump(4);
    }

    g_free(jp);
    gtk_widget_destroy(wg);
    mainwin_destroy(mw);
    engine_free(e);
    g_unlink(todo_default_path());
    char *rp = g_build_filename(cfg, "luntib", "todo-remind.txt", NULL);
    g_unlink(rp);
    g_free(rp);

    printf("\n%s (失败 %d 项)\n\n", g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
