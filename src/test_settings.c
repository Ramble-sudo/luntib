/* test_settings.c —— 统一多 TAB 系统设置对话框测试
 *
 * 覆盖：
 *   1. 主窗口菜单入口能懒创建设置对话框
 *   2. 对话框是 GtkNotebook，含四页（显示与历法 / 主题与背景 / 节日字体与颜色 / 待办事项显示）
 *   3. 四个分页的关键控件存在、可切换
 *   4. 节日字体/颜色改动写入 feststyle.json，关闭重开后仍保持
 *   5. 显示开关/主题改动写回 view.json
 *   6. 背景纹样组/组内翻张/自定义纹样写回 view.json 并可回读
 *   7. 反复开关对话框不崩溃（隐藏复用）
 *
 * 用法：./test_settings   （无头环境需 Xvfb）
 */
#include "engine.h"
#include "mainwin.h"
#include "feststyle.h"
#include "iconstyle.h"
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

static GtkWidget *find_entry(GtkWidget *root) {
    if (!root) return NULL;
    if (GTK_IS_ENTRY(root)) {
        const char *n = gtk_widget_get_name(root);
        return (n && strcmp(n, "festfont") == 0) ? root : NULL;
    }
    if (!GTK_IS_CONTAINER(root)) return NULL;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget *hit = NULL;
    for (GList *i = ch; i && !hit; i = i->next)
        hit = find_entry(GTK_WIDGET(i->data));
    g_list_free(ch);
    return hit;
}

static GtkWidget *find_spin(GtkWidget *root) {
    if (!root) return NULL;
    if (GTK_IS_SPIN_BUTTON(root)) return root;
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
        CHECK(np == 4, "共 4 个分页");
        if (np >= 4) {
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
            CHECK(strcmp(t2, "节日字体与颜色") == 0, "第 3 页标题为『节日字体与颜色』");
            GtkWidget *l3 = gtk_notebook_get_tab_label(GTK_NOTEBOOK(nb),
                               gtk_notebook_get_nth_page(GTK_NOTEBOOK(nb), 3));
            const char *t3 = gtk_label_get_text(GTK_LABEL(l3));
            CHECK(strcmp(t3, "待办事项显示") == 0, "第 4 页标题为『待办事项显示』");

            /* 逐页切换不崩溃 */
            for (int i = 0; i < np; i++) {
                gtk_notebook_set_current_page(GTK_NOTEBOOK(nb), i);
                pump(2);
            }
            CHECK(TRUE, "四个分页依次切换正常");
        }
    }

    printf("\n[3] 节日字体/颜色设置写盘\n");
    /* 切到第 3 页 */
    if (nb) gtk_notebook_set_current_page(GTK_NOTEBOOK(nb), 2);
    pump(3);
    GtkWidget *entry = find_entry(win);
    GtkWidget *spin = find_spin(win);
    CHECK(entry != NULL, "字体输入框存在");
    CHECK(spin != NULL, "字号输入框存在");
    GList *previews = NULL;
    collect(win, "sfpreview", &previews);
    CHECK(previews != NULL, "节日样式预览标签存在");
    g_list_free(previews);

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
                CHECK(strcmp(json_get_str(j, "font"), "KaiTi") == 0,
                      "字体写入为 KaiTi");
                CHECK(json_get_int(j, "size") == 20, "字号写入为 20");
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
        CHECK(w1 == w0 && w2 == w0 && w3 == w0, "各视图切换窗口宽度保持一致");

        /* 设置对话框页1 的节气开关与 jieqi.json 联动 */
        mainwin_open_settings(mw);
        pump(3);
        GtkWidget *sd = find_window("系统设置");
        GtkWidget *jshow = sd ? find_by_name(sd, "jieqishow") : NULL;
        CHECK(jshow != NULL, "系统设置含节气显示开关");
        if (jshow) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(jshow), FALSE);
            pump(3);
            char *jp = g_build_filename(g_get_user_config_dir(), "luntib", "jieqi.json", NULL);
            char *jt = NULL;
            if (g_file_get_contents(jp, &jt, NULL, NULL)) {
                Json *jj = json_parse(jt, NULL, 0);
                CHECK(jj && !json_get_bool(jj, "show"), "关闭节气显示写入 jieqi.json");
                if (jj) json_free(jj);
                g_free(jt);
            } else CHECK(0, "jieqi.json 未写入");
            g_free(jp);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(jshow), TRUE);
            pump(3);
        }
        if (sd) gtk_widget_hide(sd);
        pump(2);
    }

    printf("\n[9] 按类别设置字体与颜色\n");
    {
        mainwin_open_settings(mw);
        pump(3);
        GtkWidget *sd = find_window("系统设置");
        GtkWidget *combo = sd ? find_by_name(sd, "festkindcombo") : NULL;
        CHECK(combo != NULL && GTK_IS_COMBO_BOX(combo), "页3 有类别下拉");
        if (combo) {
            CHECK(gtk_combo_box_get_active(GTK_COMBO_BOX(combo)) == 0,
                  "默认选中「全部类别」（兼容旧版全局样式）");
            int n = gtk_tree_model_iter_n_children(
                gtk_combo_box_get_model(GTK_COMBO_BOX(combo)), NULL);
            CHECK(n == FESTK_COUNT + 1, "下拉共 13 类 + 全部类别");

            /* 先记下当前全局字体，稍后验证类别设置没有污染它 */
            char gfont[64] = "";
            {
                char *gp = g_build_filename(g_get_user_config_dir(), "luntib",
                                            "feststyle.json", NULL);
                char *gt = NULL;
                if (g_file_get_contents(gp, &gt, NULL, NULL) && gt) {
                    Json *gj = json_parse(gt, NULL, 0);
                    if (gj) { snprintf(gfont, sizeof(gfont), "%s",
                                       json_get_str(gj, "font")); json_free(gj); }
                    g_free(gt);
                }
                g_free(gp);
            }
            /* 选「二十四节气」并填入字体/字号/颜色，应写入 styles.jieqi */
            gtk_combo_box_set_active(GTK_COMBO_BOX(combo), FESTK_JIEQI + 1);
            pump(3);
            GtkWidget *ent = find_entry(sd);
            GtkWidget *sp = find_spin(sd);
            if (ent && sp) {
                gtk_entry_set_text(GTK_ENTRY(ent), "KaiTi");
                gtk_spin_button_set_value(GTK_SPIN_BUTTON(sp), 18);
                pump(3);
                char *fp = g_build_filename(g_get_user_config_dir(), "luntib",
                                            "feststyle.json", NULL);
                char *txt = NULL;
                if (g_file_get_contents(fp, &txt, NULL, NULL) && txt) {
                    Json *j = json_parse(txt, NULL, 0);
                    CHECK(j != NULL, "类别样式配置是合法 JSON");
                    if (j) {
                        const Json *sty = json_get(j, "styles");
                        CHECK(sty != NULL, "写入 styles 对象");
                        const char *p2 = json_get_str(j, "styles.jieqi.font");
                        CHECK(strcmp(p2, "KaiTi") == 0,
                              "节气类别字体写入 styles.jieqi.font");
                        CHECK(json_get_int(j, "styles.jieqi.size") == 18,
                              "节气类别字号写入 styles.jieqi.size");
                        CHECK(strcmp(json_get_str(j, "font"), gfont) == 0,
                              "类别设置不影响旧版全局字段");
                        json_free(j);
                    }
                    g_free(txt);
                } else CHECK(0, "feststyle.json 未写入类别样式");
                g_free(fp);
            }
            /* 切回全部类别不应把类别样式带过来 */
            gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
            pump(3);
            GtkWidget *e0 = find_entry(sd);
            CHECK(e0 && strcmp(gtk_entry_get_text(GTK_ENTRY(e0)), gfont) == 0,
                  "切回全部类别后表单回到全局样式");
        }
        if (sd) gtk_widget_hide(sd);
        /* 清理类别配置，避免影响后续测试 */
        char *fp2 = g_build_filename(g_get_user_config_dir(), "luntib",
                                     "feststyle.json", NULL);
        g_file_set_contents(fp2, "{\"font\":\"\",\"size\":0,\"color\":\"\"}\n", -1, NULL);
        g_free(fp2);
    }

    mainwin_destroy(mw);
    engine_free(e);

    printf("\n%s (失败 %d 项)\n\n", g_fail ? "有测试未通过" : "全部通过", g_fail);
    return g_fail ? 1 : 0;
}
