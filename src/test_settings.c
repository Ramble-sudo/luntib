/* test_settings.c —— 统一多 TAB 系统设置对话框测试
 *
 * 覆盖：
 *   1. 主窗口菜单入口能懒创建设置对话框
 *   2. 对话框是 GtkNotebook，含两页（显示与历法 / 主题与背景）
 *   3. 两个分页的关键控件存在、可切换
 *   4. 公历/农历/藏历字体颜色与 7 类节日显隐写入 feststyle.json，关闭重开后仍保持
 *   5. 显示开关/主题改动写回 view.json
 *   6. 背景纹样组/组内翻张/自定义纹样写回 view.json 并可回读
 *   7. 反复开关对话框不崩溃（隐藏复用）
 *
 * 用法：./test_settings   （无头环境需 Xvfb）
 */
#include "engine.h"
#include "mainwin.h"
#include "feststyle.h"
#include "detailstyle.h"
#include "widgetstyle.h"
#include "theme.h"
#include "widget.h"
#include "iconstyle.h"
#include "panelview.h"
#include "json.h"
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
        g_usleep(6000);
    }
}

/* 顶栏按钮按 tooltip 定位（返回在 topbarrow 中的视觉位置） */
static int top_icon_at(GtkWidget *top, const char *tip, gboolean *has_pixbuf) {
    int idx = 0;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(top));
    for (GList *l = ch; l; l = l->next, idx++) {
        GtkWidget *w = GTK_WIDGET(l->data);
        char *t = gtk_widget_get_tooltip_text(w);
        if (t && strcmp(t, tip) == 0) {
            if (has_pixbuf) {
                GtkWidget *img = GTK_IS_BUTTON(w) ? gtk_button_get_image(GTK_BUTTON(w)) : NULL;
                *has_pixbuf = img && GTK_IS_IMAGE(img) &&
                              gtk_image_get_pixbuf(GTK_IMAGE(img)) != NULL;
            }
            g_free(t);
            g_list_free(ch);
            return idx;
        }
        g_free(t);
    }
    g_list_free(ch);
    return -1;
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

/* 按 name 递归收集控件 */
static void collect(GtkWidget *root, const char *name, GList **out) {
    if (!root) return;
    const char *n = gtk_widget_get_name(root);
    if (n && strcmp(n, name) == 0) *out = g_list_append(*out, root);
    if (!GTK_IS_CONTAINER(root)) return;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    for (GList *i = ch; i; i = i->next)
        collect(GTK_WIDGET(i->data), name, out);
    g_list_free(ch);
}

/* 找 notebook（任意层级第一个） */
static GtkWidget *find_notebook(GtkWidget *root) {
    if (!root) return NULL;
    if (GTK_IS_NOTEBOOK(root)) return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_notebook(GTK_WIDGET(i->data));
    g_list_free(ch);
    return hit;
}

static GtkWidget *find_button_by_label(GtkWidget *root, const char *label) {
    if (!root) return NULL;
    if (GTK_IS_BUTTON(root) && !GTK_IS_CHECK_BUTTON(root)) {
        const char *lb = gtk_button_get_label(GTK_BUTTON(root));
        if (lb && strcmp(lb, label) == 0) return root;
    }
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_button_by_label(GTK_WIDGET(i->data), label);
    g_list_free(ch);
    return hit;
}

static GtkWidget *first_cat_button(GtkWidget *root, const char *label) {
    GList *cards = NULL;
    collect(root, "catcard", &cards);
    GtkWidget *hit = cards ? find_button_by_label(GTK_WIDGET(cards->data), label) : NULL;
    g_list_free(cards);
    return hit;
}

static GtkWidget *find_first_entry(GtkWidget *root) {
    if (!root) return NULL;
    if (GTK_IS_ENTRY(root) && !GTK_IS_SPIN_BUTTON(root)) return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_first_entry(GTK_WIDGET(i->data));
    g_list_free(ch);
    return hit;
}

/* 模态弹窗由 gtk_dialog_run 阻塞，测试里用 idle 自动填字体并回复 */
typedef struct { const char *title_kw; int response; gboolean set_font; } AutoResp;
static int g_auto_hit = 0;

static gboolean auto_response_cb(gpointer data) {
    AutoResp *ar = (AutoResp *)data;
    GList *wins = gtk_window_list_toplevels();
    for (GList *i = wins; i; i = i->next) {
        GtkWidget *w = GTK_WIDGET(i->data);
        const char *t = gtk_window_get_title(GTK_WINDOW(w));
        if (t && strstr(t, ar->title_kw) && GTK_IS_DIALOG(w)) {
            if (ar->set_font) {
                GtkWidget *e = find_first_entry(w);
                if (e) gtk_entry_set_text(GTK_ENTRY(e), "KaiTi");
            }
            g_auto_hit++;
            gtk_dialog_response(GTK_DIALOG(w), ar->response);
            g_list_free(wins);
            return FALSE;
        }
    }
    g_list_free(wins);
    return TRUE;
}

static GtkWidget *find_by_name(GtkWidget *root, const char *name) {
    if (!root || !name) return NULL;
    const char *n = gtk_widget_get_name(root);
    if (n && strcmp(n, name) == 0) return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_by_name(GTK_WIDGET(i->data), name);
    g_list_free(ch);
    return hit;
}

/* 按 name + 行标记递归查找（GtkGrid 子节点顺序与显示顺序相反，不能取第一个） */
static GtkWidget *find_by_data(GtkWidget *root, const char *name,
                               const char *key, int row) {
    if (!root) return NULL;
    const char *n = gtk_widget_get_name(root);
    if ((!name || (n && strcmp(n, name) == 0)) &&
        GPOINTER_TO_INT(g_object_get_data(G_OBJECT(root), key)) == row)
        return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_by_data(GTK_WIDGET(i->data), name, key, row);
    g_list_free(ch);
    return hit;
}

static GtkWidget *find_entry(GtkWidget *root) {
    return find_by_data(root, "calfont", "calrow", 0);
}

static GtkWidget *find_spin_by_row(GtkWidget *root, const char *key, int row) {
    if (!root) return NULL;
    if (GTK_IS_SPIN_BUTTON(root) &&
        GPOINTER_TO_INT(g_object_get_data(G_OBJECT(root), key)) == row)
        return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_spin_by_row(GTK_WIDGET(i->data), key, row);
    g_list_free(ch);
    return hit;
}

static GtkWidget *find_spin(GtkWidget *root) {
    /* 按控件名精确定位「公历字号」，避免命中其它 calrow=0 的 SpinButton */
    if (!root) return NULL;
    const char *nm = gtk_widget_get_name(root);
    if (GTK_IS_SPIN_BUTTON(root) && nm && strcmp(nm, "calsize") == 0 &&
        GPOINTER_TO_INT(g_object_get_data(G_OBJECT(root), "calrow")) == 0)
        return root;
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_spin(GTK_WIDGET(i->data));
    g_list_free(ch);
    return hit;
}

int main(int argc, char **argv) {
    /* 隔离配置：必须在 gtk_init 之前设置，GLib 会缓存 config dir */
    const char *cfg = "/tmp/luntib-settings-test";
    g_setenv("XDG_CONFIG_HOME", cfg, TRUE);
    g_mkdir_with_parents(cfg, 0700);

    gtk_init(&argc, &argv);

    Engine *e = engine_new(cfg);
    if (!e) { fprintf(stderr, "引擎初始化失败\n"); return 1; }

    MainWin *mw = mainwin_create(e);
    mainwin_show(mw);
    pump(30);

    printf("\n[0] 顶栏图标顺序与新图标\n");
    {
        GtkWidget *top = find_by_name(mainwin_widget(mw), "topbarrow");
        CHECK(top != NULL, "主界面顶栏容器存在");
        if (top) {
            gboolean has_memo = FALSE, has_todo = FALSE, has_jump = FALSE;
            int i_day  = top_icon_at(top, "日历（日）视图", NULL);
            int i_jump = top_icon_at(top, "跳转到指定日期", &has_jump);
            int i_memo = top_icon_at(top, "备忘录（Markdown 随手记）", &has_memo);
            int i_todo = top_icon_at(top, "待办事项管理", &has_todo);
            int i_panel = top_icon_at(top, "桌面浮窗 / 面板挂靠 显示与切换（含属性）", NULL);
            CHECK(i_day >= 0 && i_jump == i_day + 1, "日期跳转图标紧邻日视图图标右边");
            CHECK(i_memo >= 0 && i_panel >= 0 && i_memo < i_panel, "备忘录图标在桌面浮窗图标左边");
            CHECK(i_todo == i_memo + 1, "待办事项管理图标紧邻备忘录右边");
            CHECK(has_memo && has_jump && has_todo, "备忘录/待办/跳转均加载 PNG 图标而非文字回退");
        }
    }

    printf("\n[1] 打开系统设置对话框\n");
    mainwin_open_settings(mw);
    pump(6);
    GtkWidget *win = find_window("系统设置");
    CHECK(win != NULL, "系统设置窗口已创建");
    if (!win) { mainwin_destroy(mw); engine_free(e); return 1; }

    printf("\n[2] 多 TAB 结构\n");
    GtkWidget *nb = find_notebook(win);
    CHECK(nb != NULL && GTK_IS_NOTEBOOK(nb), "对话框内含 GtkNotebook");
    if (nb) {
        int np = gtk_notebook_get_n_pages(GTK_NOTEBOOK(nb));
        printf("     页数: %d\n", np);
        CHECK(np == 3, "共 3 个分页（新增 Panel 插件配置页）");
        if (np >= 3) {
            GtkWidget *l0 = gtk_notebook_get_tab_label(GTK_NOTEBOOK(nb),
                               gtk_notebook_get_nth_page(GTK_NOTEBOOK(nb), 0));
            GtkWidget *l1 = gtk_notebook_get_tab_label(GTK_NOTEBOOK(nb),
                               gtk_notebook_get_nth_page(GTK_NOTEBOOK(nb), 1));
            GtkWidget *l2 = gtk_notebook_get_tab_label(GTK_NOTEBOOK(nb),
                               gtk_notebook_get_nth_page(GTK_NOTEBOOK(nb), 2));
            const char *t0 = gtk_label_get_text(GTK_LABEL(l0));
            const char *t1 = gtk_label_get_text(GTK_LABEL(l1));
            const char *t2 = gtk_label_get_text(GTK_LABEL(l2));
            CHECK(strcmp(t0, "显示与历法") == 0, "第 1 页标题为『显示与历法』");
            CHECK(strcmp(t1, "主题与背景") == 0, "第 2 页标题为『主题与背景』");
            CHECK(strcmp(t2, "Panel 插件") == 0, "第 3 页标题为『Panel 插件』");

            /* 逐页切换不崩溃 */
            for (int i = 0; i < np; i++) {
                gtk_notebook_set_current_page(GTK_NOTEBOOK(nb), i);
                pump(2);
            }
            CHECK(TRUE, "三个分页依次切换正常");
            const char *vis_ids[] = {"festlunar", "festtibetan", "jieqi",
                                     "festhan", "festhanfast", "festtibspecial",
                                     "festsolar"};
            int nv = 0;
            for (int i = 0; i < 7; i++) {
                char vn[40];
                snprintf(vn, sizeof(vn), "vis_%s", vis_ids[i]);
                if (find_by_name(win, vn)) nv++;
            }
            CHECK(nv == 7, "7 类节日显示开关齐全（含公历节日与假期）");
        }
    }

    printf("\n[3] 公历/农历/藏历 字体字号颜色按类别写盘\n");
    if (nb) gtk_notebook_set_current_page(GTK_NOTEBOOK(nb), 0);
    pump(3);
    GtkWidget *entry = find_entry(win);
    GtkWidget *spin = find_spin(win);
    CHECK(entry != NULL, "公历字体输入框存在");
    CHECK(spin != NULL, "公历字号输入框存在");
    GList *calfonts = NULL;
    collect(win, "calfont", &calfonts);
    CHECK(g_list_length(calfonts) == 3, "公历/农历/藏历共 3 行字体设置");
    g_list_free(calfonts);

    if (entry && spin) {
        gtk_entry_set_text(GTK_ENTRY(entry), "KaiTi");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), 20);
        pump(4);

        char *fp = g_build_filename(cfg, "luntib", "feststyle.json", NULL);
        char *txt = NULL;
        gboolean ok = g_file_get_contents(fp, &txt, NULL, NULL);
        CHECK(ok, "feststyle.json 已写入");
        if (ok && txt) {
            Json *j = json_parse(txt, NULL, 0);
            CHECK(j != NULL, "feststyle.json 是合法 JSON");
            if (j) {
                CHECK(strcmp(json_get_str(j, "styles.solar.font"), "KaiTi") == 0,
                      "公历字体写入 styles.solar.font");
                CHECK(json_get_int(j, "styles.solar.size") == 20,
                      "公历字号写入 styles.solar.size");
                json_free(j);
            }
            g_free(txt);
        }
        g_free(fp);
    }

    printf("\n[4] 关闭后重开保持设置\n");
    gtk_widget_hide(win);
    pump(3);
    mainwin_open_settings(mw);
    pump(4);
    win = find_window("系统设置");
    CHECK(win != NULL, "设置对话框复用（未销毁）");
    if (win) {
        GtkWidget *e2 = find_entry(win);
        if (e2)
            CHECK(strcmp(gtk_entry_get_text(GTK_ENTRY(e2)), "KaiTi") == 0,
                  "重开后字体仍为 KaiTi");
    }

    printf("\n[5] 显示开关写回 view.json\n");
    {
        MainWinView v;
        mainwin_get_view(mw, &v);
        CHECK(v.show_lunar == 1 && v.show_fest == 1, "默认农历/节日开启");
        /* 直接通过公开接口切换，验证写盘 */
        v.show_lunar = 0;
        mainwin_set_view(mw, &v);
        char *vp = g_build_filename(cfg, "luntib", "view.json", NULL);
        char *txt = NULL;
        if (g_file_get_contents(vp, &txt, NULL, NULL) && txt) {
            Json *j = json_parse(txt, NULL, 0);
            if (j) {
                CHECK(!json_get_bool(j, "lunar"), "view.json 中农历开关关闭");
                json_free(j);
            }
            g_free(txt);
        }
        g_free(vp);
        v.show_lunar = 1;
        mainwin_set_view(mw, &v);
    }

    printf("\n[5b] 每周第一天（周日/周一/周六）写盘、回读与月/周视图生效\n");
    {
        MainWinView v;
        mainwin_get_view(mw, &v);
        CHECK(v.week_start == 0, "默认每周第一天为周日");
        char *vp = g_build_filename(cfg, "luntib", "view.json", NULL);
        static const int choices[3] = { 1, 6, 0 };
        static const char *names[3] = { "周一", "周六", "周日" };
        for (int k = 0; k < 3; k++) {
            v.week_start = choices[k];
            mainwin_set_view(mw, &v);
            MainWinView got;
            mainwin_get_view(mw, &got);
            char *txt = NULL;
            int ws = -1;
            if (g_file_get_contents(vp, &txt, NULL, NULL) && txt) {
                Json *j = json_parse(txt, NULL, 0);
                if (j) { ws = json_get_int(j, "weekStart"); json_free(j); }
                g_free(txt);
            }
            char msg[160];
            snprintf(msg, sizeof(msg),
                     "每周第一天设为%s：内存与 view.json 一致", names[k]);
            CHECK(got.week_start == choices[k] && ws == choices[k], msg);
        }
        /* 月视图表头第一个标签与所选第一天一致 */
        GtkWidget *wh = NULL;
        {
            /* 通过窗口标题下的 #weekhead 查找 */
            GList *wins = gtk_window_list_toplevels();
            for (GList *i = wins; i && !wh; i = i->next) {
                GtkWidget *w = GTK_WIDGET(i->data);
                /* 递归找名为 weekhead 的容器 */
                GList *q = g_list_append(NULL, w);
                while (q && !wh) {
                    GtkWidget *x = q->data;
                    q = g_list_remove(q, x);
                    if (x && g_strcmp0(gtk_widget_get_name(x), "weekhead") == 0)
                        wh = x;
                    if (x && GTK_IS_CONTAINER(x)) {
                        GList *ch = gtk_container_get_children(GTK_CONTAINER(x));
                        for (GList *c = ch; c; c = c->next)
                            q = g_list_append(q, c->data);
                        g_list_free(ch);
                    }
                }
                g_list_free(q);
            }
            g_list_free(wins);
        }
        CHECK(wh != NULL, "找到月视图星期表头 #weekhead");
        if (wh && GTK_IS_GRID(wh)) {
            /* 按列位置取第 0 列（gtk_container_get_children 对 GtkGrid 是内部逆序，
             * 不能用来判断「首列」） */
            static const char *WN[] = { "日", "一", "二", "三", "四", "五", "六" };
            for (int k = 0; k < 3; k++) {
                v.week_start = choices[k];
                mainwin_set_view(mw, &v);
                GtkWidget *first = gtk_grid_get_child_at(GTK_GRID(wh), 0, 0);
                const char *got_head = (first && GTK_IS_LABEL(first))
                    ? gtk_label_get_text(GTK_LABEL(first)) : "<none>";
                char head_msg[160];
                snprintf(head_msg, sizeof(head_msg),
                         "每周第一天为%s时表头首列为「%s」（实际「%s」）",
                         names[k], WN[choices[k]], got_head);
                CHECK(strcmp(got_head, WN[choices[k]]) == 0, head_msg);
            }
            v.week_start = 0;
            mainwin_set_view(mw, &v);
        }
        g_free(vp);
    }

    printf("\n[5c] 开机启动不显示主界面配置\n");
    {
        gchar *adir = g_build_filename(cfg, "autostart", NULL);
        g_mkdir_with_parents(adir, 0700);
        gchar *ap = g_build_filename(adir, "luntib.desktop", NULL);
        g_unlink(ap);
        CHECK(!widget_autostart_enabled(), "默认无自启动项");
        widget_autostart_set_enabled(TRUE);
        CHECK(widget_autostart_enabled(), "开启开机自启后条目存在");
        CHECK(!widget_autostart_show_main(), "默认开机不显示主界面（仅托盘/浮窗）");
        gchar *txt = NULL;
        if (g_file_get_contents(ap, &txt, NULL, NULL)) {
            CHECK(strstr(txt, "Exec=") != NULL && strstr(txt, "--show") == NULL,
                  "自启动 Exec 不带 --show（不显示主界面）");
            g_free(txt);
        }
        widget_autostart_set_show_main(TRUE);
        CHECK(widget_autostart_show_main(), "勾选「开机显示主界面」后状态为 TRUE");
        if (g_file_get_contents(ap, &txt, NULL, NULL)) {
            CHECK(strstr(txt, "Exec=") != NULL && strstr(txt, "--show") != NULL,
                  "自启动 Exec 带 --show（显示主界面）");
            g_free(txt);
        }
        widget_autostart_set_show_main(FALSE);
        CHECK(!widget_autostart_show_main(), "取消「开机显示主界面」后回到不显示");
        /* 旧版本写入的旧路径：启动时应自愈为当前可执行文件并保留 --show */
        {
            const char *old_desktop =
                "[Desktop Entry]\nType=Application\nName=藏汉双历\n"
                "Exec=/usr/bin/luntib --show\n"
                "X-GNOME-Autostart-enabled=true\n";
            g_file_set_contents(ap, old_desktop, -1, NULL);
            widget_autostart_sync_self();
            gchar *self = g_file_read_link("/proc/self/exe", NULL);
            gchar *ntxt = NULL;
            CHECK(g_file_get_contents(ap, &ntxt, NULL, NULL), "自愈后文件可读");
            CHECK(self && ntxt && strstr(ntxt, self) != NULL,
                  "旧版自启路径自愈为当前可执行文件");
            CHECK(ntxt && strstr(ntxt, "--show") != NULL,
                  "自愈时保留「开机显示主界面」参数");
            g_free(ntxt);
            g_free(self);
        }
        widget_autostart_set_enabled(FALSE);
        CHECK(!widget_autostart_enabled(), "关闭开机自启后条目删除");
        g_free(ap);
        g_free(adir);
    }

    printf("\n[6] 背景纹样组写入配置与回读\n");
    {
        char *vp = g_build_filename(cfg, "luntib", "view.json", NULL);

        /* 默认：自动轮换（组 0、组内 -1、无自定义） */
        MainWinView v;
        mainwin_get_view(mw, &v);
        CHECK(v.bg_group == 0 && v.bg_pick == -1 && v.bg_custom[0] == 0,
              "默认背景为自动轮换、无自定义");

        /* 指定图形组：写盘并回读 */
        mainwin_set_bg_group(mw, 2);
        mainwin_get_view(mw, &v);
        CHECK(v.bg_group == 2 && v.bg_pick == -1 && v.bg_custom[0] == 0,
              "set_bg_group(2) 后组=2、组内轮换、清空自定义");
        char *txt = NULL;
        if (g_file_get_contents(vp, &txt, NULL, NULL) && txt) {
            Json *j = json_parse(txt, NULL, 0);
            if (j) {
                CHECK(json_get_int(j, "bggroup") == 2, "view.json 写入 bggroup=2");
                CHECK(json_get_int(j, "bgpick") == -1, "view.json 写入 bgpick=-1");
                CHECK(strcmp(json_get_str(j, "bgcustom"), "") == 0,
                      "view.json 写入 bgcustom 为空");
                json_free(j);
            }
            g_free(txt);
        }

        /* 组内翻张：固定到具体一张 */
        mainwin_bg_step(mw, 1);
        mainwin_get_view(mw, &v);
        CHECK(v.bg_pick >= 0 && v.bg_pick < 8 && v.bg_group >= 1,
              "bg_step(+1) 后固定到组内某一张");
        int picked = v.bg_pick;
        mainwin_bg_step(mw, -1);
        mainwin_get_view(mw, &v);
        CHECK(v.bg_pick == (picked - 1 + 8) % 8, "bg_step(-1) 回到上一张");

        /* 换组：回到自动轮换、退出自定义 */
        mainwin_set_bg_group(mw, 3);
        mainwin_get_view(mw, &v);
        CHECK(v.bg_group == 3 && v.bg_pick == -1, "换组后组内恢复轮换");

        /* 非法组号夹回 0（自动轮换） */
        mainwin_set_bg_group(mw, 99);
        mainwin_get_view(mw, &v);
        CHECK(v.bg_group == 0, "非法组号夹回 0（自动轮换）");

        /* 自定义纹样：不存在的路径/非图片被拒；有效图片写入并可清除 */
        CHECK(!mainwin_set_bg_custom(mw, "/nonexistent/x.png"),
              "不存在的路径被拒");
        CHECK(!mainwin_set_bg_custom(mw, vp), "非图片文件被拒");
        const char *src = "docs/bg-custom.png";
        CHECK(g_file_test(src, G_FILE_TEST_IS_REGULAR),
              "测试素材 docs/bg-custom.png 存在（从仓库根目录运行）");
        gboolean ok = mainwin_set_bg_custom(mw, src);
        CHECK(ok == TRUE, "合法图片被接受");
        CHECK(strcmp(mainwin_bg_custom(mw), src) == 0,
              "mainwin_bg_custom 返回所选路径");
        mainwin_get_view(mw, &v);
        CHECK(strcmp(v.bg_custom, src) == 0, "MainWinView.bg_custom 同步");
        char *txt2 = NULL;
        if (g_file_get_contents(vp, &txt2, NULL, NULL) && txt2) {
            Json *j = json_parse(txt2, NULL, 0);
            if (j) {
                CHECK(strcmp(json_get_str(j, "bgcustom"), src) == 0,
                      "view.json 写入 bgcustom 路径");
                json_free(j);
            }
            g_free(txt2);
        }
        /* 选内置组即退出自定义 */
        mainwin_set_bg_group(mw, 1);
        mainwin_get_view(mw, &v);
        CHECK(v.bg_custom[0] == 0 && strcmp(mainwin_bg_custom(mw), "") == 0,
              "选内置组后退出自定义纹样");
        /* 传入空路径清除自定义 */
        CHECK(mainwin_set_bg_custom(mw, src) == TRUE, "再次设置自定义成功");
        CHECK(mainwin_set_bg_custom(mw, "") == TRUE &&
              strcmp(mainwin_bg_custom(mw), "") == 0,
              "空路径清除自定义纹样");

        /* 恢复自动轮换（对话框「恢复自动轮换」按钮走同一个写盘路径） */
        MainWinView r;
        mainwin_get_view(mw, &r);
        r.bg_group = 0; r.bg_pick = -1; r.bg_custom[0] = 0; r.show_bg = 1;
        mainwin_set_view(mw, &r);
        mainwin_get_view(mw, &v);
        CHECK(v.bg_group == 0 && v.bg_pick == -1 && v.bg_custom[0] == 0 &&
              v.show_bg == 1, "恢复默认背景显示设置");

        g_free(vp);
    }

    printf("\n[7] 反复开关不崩溃\n");
    for (int i = 0; i < 5; i++) {
        mainwin_open_settings(mw);
        pump(2);
        win = find_window("系统设置");
        if (win) gtk_widget_hide(win);
        pump(2);
    }
    CHECK(TRUE, "设置对话框反复开关 5 次正常");

    printf("\n[8] 视图切换窗口尺寸与节气配置\n");
    {
        GtkWidget *mw_win = mainwin_widget(mw);
        gint w0 = 0, h0 = 0;
        gtk_window_get_size(GTK_WINDOW(mw_win), &w0, &h0);
        mainwin_set_mode(mw, MAINVIEW_WEEK); pump(6);
        gint w1 = 0, h1 = 0;
        gtk_window_get_size(GTK_WINDOW(mw_win), &w1, &h1);
        mainwin_set_mode(mw, MAINVIEW_DAY); pump(6);
        gint w2 = 0, h2 = 0;
        gtk_window_get_size(GTK_WINDOW(mw_win), &w2, &h2);
        mainwin_set_mode(mw, MAINVIEW_MONTH); pump(6);
        gint w3 = 0, h3 = 0;
        gtk_window_get_size(GTK_WINDOW(mw_win), &w3, &h3);
        printf("     月/周/日/月宽度: %d / %d / %d / %d\n", w0, w1, w2, w3);
        CHECK(w1 <= 1000 && w2 <= 1000 && w3 <= 1000,
              "切到周历/日历不会把主窗撑宽（回归 1377px 问题）");
        /* 周/日视图内容变高时可能出现约 17px 的垂直滚动条，宽度会随之小幅变化；
         * 允许一个滚动条宽度的差异，核心仍是不得撑宽（上方 <=1000 断言）。 */
        CHECK(ABS(w1 - w0) <= 20 && ABS(w2 - w0) <= 20 && ABS(w3 - w0) <= 20,
              "各视图切换窗口宽度保持一致（允许滚动条宽度差异）");

        /* 显示与历法页的节气类别开关与 feststyle.json / jieqi.json 联动 */
        mainwin_open_settings(mw);
        pump(3);
        GtkWidget *sd = find_window("系统设置");
        GtkWidget *jshow = sd ? find_by_name(sd, "vis_jieqi") : NULL;
        CHECK(jshow != NULL, "显示与历法含节气类别显示开关");
        if (jshow) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(jshow), FALSE);
            pump(3);
            char *jp = g_build_filename(g_get_user_config_dir(), "luntib", "feststyle.json", NULL);
            char *jt = NULL;
            if (g_file_get_contents(jp, &jt, NULL, NULL)) {
                Json *jj = json_parse(jt, NULL, 0);
                CHECK(jj && json_get(jj, "styles.jieqi") &&
                      !json_get_bool(jj, "styles.jieqi.visible"),
                      "关闭节气显示写入 styles.jieqi.visible=false");
                if (jj) json_free(jj);
                g_free(jt);
            } else CHECK(0, "feststyle.json 未写入");
            g_free(jp);
            jp = g_build_filename(g_get_user_config_dir(), "luntib", "jieqi.json", NULL);
            jt = NULL;
            if (g_file_get_contents(jp, &jt, NULL, NULL)) {
                Json *jj = json_parse(jt, NULL, 0);
                CHECK(jj && !json_get_bool(jj, "show"), "节气显示同步写入 jieqi.json");
                if (jj) json_free(jj);
                g_free(jt);
            }
            g_free(jp);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(jshow), TRUE);
            pump(3);
        }
        /* 当日详情独立字体与字号 */
        GtkWidget *dfont = sd ? find_by_name(sd, "detailfont") : NULL;
        CHECK(dfont != NULL, "显示与历法含「当日详情」独立字体输入框");
        if (dfont) {
            gtk_entry_set_text(GTK_ENTRY(dfont), "Noto Sans CJK SC");
            pump(3);
            char *dp = g_build_filename(g_get_user_config_dir(), "luntib",
                                        "detailstyle.json", NULL);
            char *dt = NULL;
            if (g_file_get_contents(dp, &dt, NULL, NULL) && dt) {
                Json *dj = json_parse(dt, NULL, 0);
                CHECK(dj && strcmp(json_get_str(dj, "font"), "Noto Sans CJK SC") == 0,
                      "当日详情独立字体写入 detailstyle.json");
                if (dj) json_free(dj);
                g_free(dt);
            } else CHECK(0, "detailstyle.json 未写入");
            g_free(dp);

            GtkWidget *dsz = find_by_name(sd, "detailsize");
            CHECK(dsz != NULL, "显示与历法含「当日详情」基准字号控件");
            if (dsz) {
                gtk_spin_button_set_value(GTK_SPIN_BUTTON(dsz), 18);
                pump(3);
                char *dp2 = g_build_filename(g_get_user_config_dir(), "luntib",
                                             "detailstyle.json", NULL);
                char *dt2 = NULL;
                if (g_file_get_contents(dp2, &dt2, NULL, NULL) && dt2) {
                    Json *dj = json_parse(dt2, NULL, 0);
                    CHECK(dj && json_get_int(dj, "size") == 18,
                          "当日详情基准字号写入 detailstyle.json");
                    if (dj) json_free(dj);
                    g_free(dt2);
                } else CHECK(0, "detailstyle.json 未写入字号");
                g_free(dp2);
            }
            GtkWidget *drst = find_button_by_label(sd, "恢复默认");
            if (drst) {
                /* 只触发「当日详情」区块里的恢复默认按钮（首个即它） */
                gtk_button_clicked(GTK_BUTTON(drst));
                pump(3);
                CHECK(strcmp(gtk_entry_get_text(GTK_ENTRY(dfont)), "") == 0,
                      "当日详情「恢复默认」清空字体");
            }
        }
        if (sd) gtk_widget_hide(sd);
        pump(2);
    }

    printf("\n[9] 类别管理页与独立浮窗配置页\n");
    {
        /* 节日管理：4 页，第 3 页「类别管理」以图标+文字直观列出 7 类 */
        mainwin_open_festivals(mw);
        pump(4);
        GtkWidget *fd = find_window("节日管理");
        CHECK(fd != NULL, "节日管理窗口已创建");
        if (fd) {
            GtkWidget *nb2 = find_notebook(fd);
            CHECK(nb2 && gtk_notebook_get_n_pages(GTK_NOTEBOOK(nb2)) == 4,
                  "节日管理共 4 页（新增类别管理）");
            if (nb2 && gtk_notebook_get_n_pages(GTK_NOTEBOOK(nb2)) >= 3) {
                GtkWidget *l2 = gtk_notebook_get_tab_label(GTK_NOTEBOOK(nb2),
                                   gtk_notebook_get_nth_page(GTK_NOTEBOOK(nb2), 2));
                CHECK(l2 && strcmp(gtk_label_get_text(GTK_LABEL(l2)), "类别管理") == 0,
                      "第 3 页标题为『类别管理』");
                gtk_notebook_set_current_page(GTK_NOTEBOOK(nb2), 2);
                pump(3);
                GList *cards = NULL, *previews = NULL;
                collect(fd, "catcard", &cards);
                collect(fd, "catpreview", &previews);
                CHECK(g_list_length(cards) == 7, "类别管理列出 7 个类别卡片（含公历节日）");
                CHECK(g_list_length(previews) == 7, "每个类别都有实时样式预览");
                /* 类别卡片三个按钮实测（回归：回调曾把 NULL user_data 当控件导致全无响应）
                 * 注意：每次操作后 render_category_page 会重建卡片，必须重新查找按钮，
                 * 不能缓存旧指针。 */
                CHECK(first_cat_button(fd, "字体与颜色…") &&
                      first_cat_button(fd, "恢复默认") &&
                      first_cat_button(fd, "批量提醒…"),
                      "类别卡片含字体颜色/批量提醒/恢复默认按钮");
                {
                    GtkWidget *gh = find_by_name(GTK_WIDGET(cards->data), "grouphead");
                    char cat_title[64] = "";
                    if (gh && GTK_IS_LABEL(gh))
                        snprintf(cat_title, sizeof(cat_title), "%s",
                                 gtk_label_get_text(GTK_LABEL(gh)));
                    char *fp = g_build_filename(cfg, "luntib", "feststyle.json", NULL);
                    /* 第一张卡片是「农历传统节日」→ styles.festlunar，精确校验避免被
                     * 「显示与历法」页写入的 styles.solar.font 干扰 */
                    GtkWidget *bs = first_cat_button(fd, "字体与颜色…");
                    if (bs && cat_title[0]) {
                        g_auto_hit = 0;
                        AutoResp ar = {cat_title, GTK_RESPONSE_OK, TRUE};
                        g_timeout_add(50, auto_response_cb, &ar);
                        gtk_button_clicked(GTK_BUTTON(bs));
                        pump(6);
                        char *txt = NULL;
                        Json *j = g_file_get_contents(fp, &txt, NULL, NULL) && txt
                                  ? json_parse(txt, NULL, 0) : NULL;
                        const char *cf = j ? json_get_str(j, "styles.festlunar.font") : "";
                        CHECK(g_auto_hit == 1 && cf && strcmp(cf, "KaiTi") == 0,
                              "「字体与颜色…」按钮生效并写入类别字体");
                        if (j) json_free(j);
                        g_free(txt);
                    }
                    GtkWidget *br = first_cat_button(fd, "恢复默认");
                    if (br) {
                        gtk_button_clicked(GTK_BUTTON(br));
                        pump(4);
                        char *txt = NULL;
                        Json *j = g_file_get_contents(fp, &txt, NULL, NULL) && txt
                                  ? json_parse(txt, NULL, 0) : NULL;
                        const char *cf = j ? json_get_str(j, "styles.festlunar.font") : "";
                        CHECK(!cf || !cf[0], "「恢复默认」按钮生效并清除类别样式");
                        if (j) json_free(j);
                        g_free(txt);
                    }
                    GtkWidget *bm = first_cat_button(fd, "批量提醒…");
                    if (bm) {
                        g_auto_hit = 0;
                        AutoResp ar = {"批量配置提醒", GTK_RESPONSE_CANCEL, FALSE};
                        g_timeout_add(50, auto_response_cb, &ar);
                        gtk_button_clicked(GTK_BUTTON(bm));
                        pump(6);
                        CHECK(g_auto_hit == 1, "「批量提醒…」按钮生效并弹出配置窗");
                    }
                    g_free(fp);
                }
                g_list_free(cards);
                g_list_free(previews);
            }
            gtk_widget_hide(fd);
        }

        /* 独立浮窗配置页：11 个组件独立字体/字号/颜色 + 9 个显示开关 */
        mainwin_open_widget_cfg(mw);
        pump(4);
        GtkWidget *wd = find_window("桌面浮窗配置");
        CHECK(wd != NULL, "独立桌面浮窗配置窗口已创建");
        if (wd) {
            GList *wfonts = NULL;
            collect(wd, "wstylefont", &wfonts);
            CHECK(g_list_length(wfonts) >= 11,
                  "浮窗配置含 11 个组件独立字体输入框");
            g_list_free(wfonts);
            /* 精确定位浮窗公历组件（wk=0），避免命中主界面扩展样式行 */
            GtkWidget *ws = find_by_data(wd, "wstylefont", "wk", WIDGETK_SOLAR);
            CHECK(ws != NULL, "浮窗公历组件字体输入框存在");
            if (ws) {
                gtk_entry_set_text(GTK_ENTRY(ws), "KaiTi");
                pump(3);
                char *wp = g_build_filename(g_get_user_config_dir(), "luntib",
                                            "widgetstyle.json", NULL);
                char *txt = NULL;
                if (g_file_get_contents(wp, &txt, NULL, NULL) && txt) {
                    Json *j = json_parse(txt, NULL, 0);
                    CHECK(j && strcmp(json_get_str(j, "styles.solar.font"), "KaiTi") == 0,
                          "浮窗公历组件独立字体写入 widgetstyle.json");
                    if (j) json_free(j);
                    g_free(txt);
                } else CHECK(0, "widgetstyle.json 未写入");
                g_free(wp);
            }
            /* 「小图标」显示开关写入 todoview.json */
            GtkWidget *ick = find_by_name(wd, "show_icon");
            CHECK(ick != NULL, "浮窗配置含「小图标」显示开关");
            if (ick) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ick), FALSE);
                pump(3);
                char *tp = g_build_filename(cfg, "luntib", "todoview.json", NULL);
                char *txt = NULL;
                if (g_file_get_contents(tp, &txt, NULL, NULL) && txt) {
                    Json *j = json_parse(txt, NULL, 0);
                    CHECK(j && json_get(j, "show.icon") &&
                          !json_get_bool(j, "show.icon"),
                          "关闭小图标写入 todoview.json show.icon=false");
                    if (j) json_free(j);
                    g_free(txt);
                } else CHECK(0, "todoview.json 未写入");
                g_free(tp);
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ick), TRUE);
                pump(2);
            }
            /* 「浮窗显示备忘录条数」微调控件写入 todoview.json */
            GtkWidget *msp = find_by_name(wd, "memocountspin");
            CHECK(msp != NULL, "浮窗配置含备忘录显示条数微调控件");
            if (msp) {
                gtk_spin_button_set_value(GTK_SPIN_BUTTON(msp), 7);
                pump(3);
                char *tp = g_build_filename(cfg, "luntib", "todoview.json", NULL);
                char *txt = NULL;
                if (g_file_get_contents(tp, &txt, NULL, NULL) && txt) {
                    Json *j = json_parse(txt, NULL, 0);
                    CHECK(j && json_get(j, "memo_show_count") &&
                          json_get_int(j, "memo_show_count") == 7,
                          "设置浮窗备忘录条数为 7 写入 todoview.json");
                    if (j) json_free(j);
                    g_free(txt);
                } else CHECK(0, "todoview.json 未写入");
                g_free(tp);
                gtk_spin_button_set_value(GTK_SPIN_BUTTON(msp), 5);
                pump(2);
            }
            gtk_widget_hide(wd);
        }

        /* 清理测试写入的浮窗样式 */
        char *wp2 = g_build_filename(g_get_user_config_dir(), "luntib",
                                     "widgetstyle.json", NULL);
        g_file_set_contents(wp2, "{\"styles\":{}}\n", -1, NULL);
        g_free(wp2);
    }

    /* 详情独立样式 CSS：只覆盖 #detail / #daydetail，不触及月视图格子 */
    {
        char *dp = g_build_filename(cfg, "luntib", "detailstyle-test.json", NULL);
        DetailStyleModel *ds = detailstyle_new(dp);
        char *empty = detailstyle_make_css(ds);
        CHECK(empty && empty[0] == 0, "当日详情未配置时不输出覆盖 CSS");
        g_free(empty);
        detailstyle_set(ds, "KaiTi", 18);
        char *css = detailstyle_make_css(ds);
        CHECK(css && strstr(css, "#detail label") && strstr(css, "#daydetail label"),
              "当日详情 CSS 覆盖右侧详情栏与日视图正文");
        CHECK(css && !strstr(css, "#cell") && !strstr(css, "#w"),
              "当日详情 CSS 不触及月视图格子与浮窗");
        CHECK(css && strstr(css, "KaiTi") && strstr(css, "font-size:"),
              "当日详情 CSS 含自定义字体与缩放字号");
        CHECK(detailstyle_scale(ds) > 1.0, "基准字号 18px 产生大于 1 的缩放系数");
        g_free(css);
        detailstyle_reset(ds);
        CHECK(!detailstyle_configured(ds), "当日详情恢复默认后回到未配置状态");
        detailstyle_free(ds);
        g_free(dp);
    }

    printf("\n[10] 所有配置对话框统一字号阶梯\n");
    {
        char *css = theme_make_dialog_css(theme_default());
        CHECK(css && strstr(css, "#fdroot, #qdroot, #sdroot, #tdroot { background:") &&
              strstr(css, "font-size: 12px; }"),
              "配置对话框根级统一正文 12px");
        CHECK(css && strstr(css, "#fdroot label, #qdroot label, #sdroot label, #tdroot label {") &&
              strstr(css, "font-size: 12px; }"),
              "所有对话框普通 label 统一 12px（不再继承 GTK 默认字号）");
        CHECK(css && strstr(css, "entry { min-height: 24px; font-size: 12px; }") &&
              strstr(css, "spinbutton { font-size: 12px; }") &&
              strstr(css, "combobox button { font-size: 12px; min-height: 24px; }"),
              "entry / spinbutton / combobox 正文控件统一 12px");
        CHECK(css && strstr(css, "#tdformtitle { font-size: 13px;") &&
              strstr(css, "#formtitle { font-size: 13px;") &&
              strstr(css, "#qhead { font-size: 13px;"),
              "各对话框表单标题统一 13px 粗体");
        g_free(css);
    }

    printf("\n[11] 面板待办三项的圆形徽记与属性页同源\n");
    {
        GdkPixbuf *p1 = iconstyle_pixbuf(
            (FestKind)panelview_item_iconkind(PANELVIEW_TODO), NULL, 14);
        GdkPixbuf *p2 = iconstyle_pixbuf(
            (FestKind)panelview_item_iconkind(PANELVIEW_TODO_COUNT), NULL, 14);
        GdkPixbuf *p3 = iconstyle_pixbuf(
            (FestKind)panelview_item_iconkind(PANELVIEW_TODO_DUE), NULL, 14);
        CHECK(p1 && p2 && p3 && p1 != p2 && p1 != p3 && p2 != p3,
              "三项待办各自生成不同的圆形徽记（不是复用同一图标）");
        CHECK(p1 && gdk_pixbuf_get_width(p1) == 14 && gdk_pixbuf_get_height(p1) == 14,
              "徽记按属性页尺寸 14px 生成");
    }

    mainwin_destroy(mw);
    engine_free(e);

    printf("\n%s (失败 %d 项)\n\n", g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
