/* festdlg.c —— 节日管理对话框
 *
 * 三个分页：
 *   1. 自定义节日：左列表 + 右编辑表单（类型 生日/纪念日、图标、名称、历法、月、日、
 *      闰月、提醒天数）
 *   2. 内置节日：按类别分组（农历传统 / 藏历传统 / 二十四节气 / 汉传佛教 /
 *      汉传每月斋日 / 藏传佛教殊胜日），顶部可搜索；每行显示名称、日期、
 *      提醒摘要与简介，可勾选停用，也可单独「配置提醒…」
 *   3. 配置：导入 / 导出 JSON
 *
 * 所有修改即时写入引擎并落盘（engine_save_store 在 engine_* 内完成），
 * 然后通知主窗口重新取数。
 *
 * 生命周期：由 MainWin 持有唯一实例，关闭窗口只是隐藏（下次复用），
 * destroy 由 mainwin_destroy 负责。
 */
#include "festdlg.h"
#include "mainwin.h"
#include "json.h"
#include "theme.h"
#include "feststyle.h"
#include "iconstyle.h"
#include <gtk/gtk.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 提醒天数可选项 */
static const int REMIND_CHOICES[] = {0, 1, 3, 7, 15, 30};
#define REMIND_N (int)(sizeof(REMIND_CHOICES) / sizeof(REMIND_CHOICES[0]))

/* 与 calendar-core.js 的 LUNAR_MONTH 保持一致 */
static const char *LUNAR_MONTHS[] = {
    "正月", "二月", "三月", "四月", "五月", "六月",
    "七月", "八月", "九月", "十月", "冬月", "腊月"
};

/* 藏历月份名，与 tibetan.js 的 MONTH_NAME 一致 */
static const char *TIB_MONTHS[] = {
    "神变月", "苦行月", "具香月", "萨嘎月", "作净月", "明净月",
    "具醉月", "具贤月", "天降月", "持众月", "庄严月", "满意月"
};

struct FestDlg {
    MainWin *host;
    GtkWidget *win;

    GtkWidget *custom_list;    /* 自定义节日列表容器 */
    GtkWidget *builtin_list;   /* 内置节日列表容器 */

    /* 编辑表单 */
    GtkWidget *f_kind;         /* 自定义类型下拉：生日 / 纪念日 */
    GtkWidget *f_icon;         /* 类型图标预览（GtkImage） */
    GtkWidget *f_name;
    GtkWidget *f_cal;          /* 历法下拉：农历/藏历 */
    GtkWidget *f_month;        /* 月份下拉：0=每月重复 */
    GtkWidget *f_day;          /* 日期下拉：1-30 */
    GtkWidget *f_leap;         /* 仅闰月 */
    GtkWidget *f_remind[REMIND_N];
    GtkWidget *f_remind_time;  /* 提醒时刻 GtkEntry（HH:MM） */
    GtkWidget *f_remind_msg;   /* 自定义提醒语句 GtkEntry */
    GtkWidget *f_repeat;       /* 重复提醒开关 GtkCheckButton */
    GtkWidget *f_repeat_min;   /* 重复间隔（GtkSpinButton，分钟） */
    GtkWidget *form_title;
    GtkWidget *save_btn;
    GtkWidget *cancel_btn;
    GtkWidget *count_label;    /* "共 N 条" */
    GtkWidget *f_preview;      /* 规则预览（下次日期 / 下次提醒） */
    GtkWidget *f_preview_status; /* 提醒预览按钮的反馈文字 */
    gboolean form_loading;     /* 表单批量填充中，暂不刷新预览 */

    char editing_id[64];       /* 正在编辑的 id，空串表示新增 */

    /* 内置节日页：搜索框 + 当前过滤词（按名称/说明/类别过滤） */
    GtkWidget *b_search;
    char b_query[64];

    /* 类别管理页：按类别集中配置字体/颜色/小图标/提醒/介绍 */
    FestStyleModel *fest;
    GtkWidget *cat_list;
    GtkWidget *nb;                 /* 便于从内置节日分组头跳到类别管理页 */

    FestDlg **owner_ptr;       /* 宿主保存本对象的字段地址，销毁时置 NULL */
    gboolean destroying;       /* 防止 destroy 重入 */

    GtkCssProvider *css;       /* 当前主题的对话框样式，切主题时替换 */
    char theme[24];            /* 上次应用的主题 id */
};

/* ---------- 小工具 ---------- */

/* 自定义类型图标：与其它类别一样用统一圆底徽记，颜色随类型语义色。 */
static GdkPixbuf *type_icon_pixbuf(FestDlg *d, const char *type) {
    (void)d;
    int k = iconstyle_icon_kind(NULL, type);
    if (k == FESTK_COUNT) k = ICONK_BIRTHDAY;
    return iconstyle_pixbuf(k, iconstyle_custom_color(NULL, type), 18);
}

/* 设置表单里的类型图标预览 */
static void form_update_type_icon(FestDlg *d) {
    if (!d || !d->f_icon) return;
    const char *type = (gtk_combo_box_get_active(GTK_COMBO_BOX(d->f_kind)) == 1)
                       ? "memorial" : "birthday";
    GdkPixbuf *pb = type_icon_pixbuf(d, type);
    if (pb) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(d->f_icon), pb);
        gtk_widget_show(d->f_icon);
    } else {
        gtk_widget_hide(d->f_icon);
    }
}

static void combo_set_items(GtkWidget *combo, const char **items, int n) {
    /* 换历法时月份名的说法不同：农历"正月"，藏历"神变月"。
     * 第 0 项固定是"每月重复"，其后是 12 个月名。 */
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(combo));
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), "每月重复");
    for (int i = 0; i < n; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), items[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
}

/* ---------- 编辑状态 ---------- */

static void form_update_preview(FestDlg *d);
static char *build_rule_json(FestDlg *d);
static void notify_host(FestDlg *d);
static void refresh_all_lists(FestDlg *d);
static void info_dialog(FestDlg *d, GtkMessageType type, const char *text);

static void form_reset(FestDlg *d) {
    d->form_loading = TRUE;
    d->editing_id[0] = 0;
    gtk_entry_set_text(GTK_ENTRY(d->f_name), "");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_kind), 0);
    form_update_type_icon(d);
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_cal), 0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_month), 0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_day), 0);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->f_leap), FALSE);
    for (int i = 0; i < REMIND_N; i++)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->f_remind[i]),
                                     REMIND_CHOICES[i] == 0);
    gtk_entry_set_text(GTK_ENTRY(d->f_remind_time), "08:00");
    gtk_entry_set_text(GTK_ENTRY(d->f_remind_msg), "");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->f_repeat), FALSE);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->f_repeat_min), 30);
    gtk_label_set_text(GTK_LABEL(d->form_title), "新增节日");
    gtk_widget_set_sensitive(d->cancel_btn, FALSE);
    if (d->f_preview_status) gtk_label_set_text(GTK_LABEL(d->f_preview_status), "");
    d->form_loading = FALSE;
    form_update_preview(d);
}

/* 从规则对象填表单 */
static void form_load(FestDlg *d, const Json *rule) {
    d->form_loading = TRUE;
    snprintf(d->editing_id, sizeof(d->editing_id), "%s", json_get_str(rule, "id"));
    gtk_entry_set_text(GTK_ENTRY(d->f_name), json_get_str(rule, "name"));

    int mem = strcmp(json_get_str(rule, "type"), "memorial") == 0;
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_kind), mem ? 1 : 0);
    form_update_type_icon(d);

    int tib = strcmp(json_get_str(rule, "calendar"), "tibetan") == 0;
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_cal), tib ? 1 : 0);
    combo_set_items(d->f_month, tib ? TIB_MONTHS : LUNAR_MONTHS, 12);

    int mo = json_get_int(rule, "month");
    /* 0 表示每月重复，占第 0 项；1-12 月占第 1-12 项 */
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_month),
                             (mo >= 1 && mo <= 12) ? mo : 0);

    int day = json_get_int(rule, "day");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_day),
                             (day >= 1 && day <= 30) ? day - 1 : 0);

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->f_leap),
                                 json_get_bool(rule, "leap"));

    const Json *rd = json_get(rule, "remindDays");
    for (int i = 0; i < REMIND_N; i++) {
        int on = 0;
        for (int k = 0; k < json_len(rd); k++)
            if ((int)json_num_value(json_at(rd, k)) == REMIND_CHOICES[i]) on = 1;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->f_remind[i]), on);
    }

    const char *rt = json_get_str(rule, "remindTime");
    gtk_entry_set_text(GTK_ENTRY(d->f_remind_time), rt[0] ? rt : "08:00");
    const char *rm = json_get_str(rule, "remindMsg");
    gtk_entry_set_text(GTK_ENTRY(d->f_remind_msg), rm ? rm : "");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d->f_repeat),
                                 json_get_bool(rule, "repeat"));
    int rmin = json_get_int(rule, "repeatMin");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->f_repeat_min), rmin > 0 ? rmin : 30);

    gtk_label_set_text(GTK_LABEL(d->form_title), "编辑节日");
    gtk_widget_set_sensitive(d->cancel_btn, TRUE);
    d->form_loading = FALSE;
    form_update_preview(d);
}

/* 历法切换时换掉月份下拉的文案 */
static void on_cal_changed(GtkComboBox *c, gpointer data) {
    FestDlg *d = (FestDlg *)data;
    int keep = gtk_combo_box_get_active(GTK_COMBO_BOX(d->f_month));
    int tib = gtk_combo_box_get_active(c) == 1;
    combo_set_items(d->f_month, tib ? TIB_MONTHS : LUNAR_MONTHS, 12);
    if (keep >= 0) gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_month), keep);
    form_update_preview(d);
}

/* ---------- 规则预览 ---------- */

/* 解析 "YYYY-MM-DD" 为当天 0 点的本地 GDateTime；失败返回 NULL */
static GDateTime *ymd_to_dt(const char *ymd) {
    int y = 0, m = 0, d = 0;
    if (!ymd || sscanf(ymd, "%d-%d-%d", &y, &m, &d) != 3) return NULL;
    if (y < 1900 || y > 2200 || m < 1 || m > 12 || d < 1 || d > 31) return NULL;
    return g_date_time_new_local(y, m, d, 0, 0, 0);
}

/* 把提前天数数组整理成便于阅读的文字："当天提醒" 或 "7/3/1/0 天提醒" */
static void fmt_remind_days(const Json *rd, char *buf, size_t n) {
    if (!buf || n == 0) return;
    buf[0] = 0;
    int cnt = json_len(rd);
    if (cnt <= 0) {
        snprintf(buf, n, "当天提醒");
        return;
    }
    if (cnt == 1 && (int)json_num_value(json_at(rd, 0)) == 0) {
        snprintf(buf, n, "当天提醒");
        return;
    }
    size_t k = 0;
    for (int i = 0; i < cnt && k + 12 < n; i++) {
        int v = (int)json_num_value(json_at(rd, i));
        if (v < 0) v = 0;
        if (i) buf[k++] = '/';
        k += (size_t)snprintf(buf + k, n - k, "%d", v);
    }
    if (k + 12 < n) snprintf(buf + k, n - k, " 天提醒");
}

/* 生成规则预览文本：下次（及后续）节日日期 + 按提醒配置推算的下次提醒。
 * 返回 malloc 字符串，调用方 free；失败返回 NULL。 */
static char *preview_text(Engine *e, const char *rule_json) {
    if (!e || !rule_json) return NULL;
    char *js = engine_rule_preview_json(e, rule_json, NULL);
    Json *pv = json_parse(js, NULL, 0);
    free(js);
    Json *rule = json_parse(rule_json, NULL, 0);
    if (!pv || !rule) {
        if (pv) json_free(pv);
        if (rule) json_free(rule);
        return NULL;
    }

    GString *out = g_string_new(NULL);
    const Json *dates = json_get(pv, "dates");
    int nd = json_len(dates);
    if (nd <= 0) {
        g_string_append(out, "预览：未来 5 年内没有匹配的日期，请检查月份/日期。");
    } else {
        g_string_append_printf(out, "下次：%s（%d 天后）",
            json_get_str(dates, "0.date"), json_get_int(dates, "0.daysLeft"));
        if (nd > 1) {
            g_string_append(out, "\n再后：");
            for (int i = 1; i < nd && i < 4; i++) {
                char p[32];
                snprintf(p, sizeof(p), "%d.date", i);
                if (i > 1) g_string_append(out, "、");
                g_string_append(out, json_get_str(dates, p));
            }
        }
    }

    /* 提醒配置（缺省按引擎默认：当天 08:00、不重复） */
    const Json *rd = json_get(rule, "remindDays");
    const char *rt = json_get_str(rule, "remindTime");
    int rh = 8, rmi = 0;
    if (rt[0]) {
        int h = 0, m = 0;
        if (sscanf(rt, "%d:%d", &h, &m) == 2 && h >= 0 && h <= 23 && m >= 0 && m <= 59) {
            rh = h; rmi = m;
        }
    }
    const char *rm = json_get_str(rule, "remindMsg");
    int repeat = json_get_bool(rule, "repeat");
    int rmin = json_get_int(rule, "repeatMin");
    if (rmin < 1) rmin = 30;

    char daysbuf[128];
    fmt_remind_days(rd, daysbuf, sizeof(daysbuf));

    /* 在所有未来节日日期里找「不早于今天」的最近一次提醒日 */
    GDateTime *today = g_date_time_new_now_local();
    GDateTime *today0 = g_date_time_new_local(g_date_time_get_year(today),
        g_date_time_get_month(today), g_date_time_get_day_of_month(today), 0, 0, 0);
    gint best = G_MAXINT;
    GDateTime *best_dt = NULL;
    int rcnt = json_len(rd);
    for (int i = 0; i < nd; i++) {
        char p[32];
        snprintf(p, sizeof(p), "%d.date", i);
        GDateTime *base = ymd_to_dt(json_get_str(dates, p));
        if (!base) continue;
        for (int k = 0; k < rcnt; k++) {
            int ahead = (int)json_num_value(json_at(rd, k));
            if (ahead < 0) ahead = 0;
            GDateTime *cand = g_date_time_add_days(base, -ahead);
            gint64 diff = g_date_time_difference(cand, today0) / G_TIME_SPAN_DAY;
            if (diff >= 0 && diff < best) {
                best = (gint)diff;
                if (best_dt) g_date_time_unref(best_dt);
                best_dt = cand;
                cand = NULL;
            }
            if (cand) g_date_time_unref(cand);
        }
        g_date_time_unref(base);
    }
    if (best_dt) {
        char dstr[32];
        snprintf(dstr, sizeof(dstr), "%04d-%02d-%02d",
                 g_date_time_get_year(best_dt),
                 g_date_time_get_month(best_dt),
                 g_date_time_get_day_of_month(best_dt));
        if (best == 0)
            g_string_append_printf(out, "\n下次提醒：今天（%s）%02d:%02d", dstr, rh, rmi);
        else
            g_string_append_printf(out, "\n下次提醒：%s（%d 天后）%02d:%02d",
                                   dstr, best, rh, rmi);
        g_date_time_unref(best_dt);
    }
    if (nd > 0) {
        g_string_append_printf(out, "\n提醒设置：%s", daysbuf);
        if (repeat) g_string_append_printf(out, " · 每 %d 分钟重复", rmin);
        g_string_append_printf(out, "\n提醒语句：%s", rm[0] ? rm : "默认（今天是 XX）");
    }
    g_date_time_unref(today0);
    g_date_time_unref(today);
    json_free(pv);
    json_free(rule);
    return g_string_free(out, FALSE);
}

static void form_update_preview(FestDlg *d) {
    if (!d || !d->f_preview || d->form_loading) return;
    char *rule = build_rule_json(d);
    char *txt = rule ? preview_text(mainwin_engine(d->host), rule) : NULL;
    gtk_label_set_text(GTK_LABEL(d->f_preview), txt ? txt : "预览不可用");
    free(txt);
    g_free(rule);
}

/* 表单任一字段变化都刷新预览 */
static void on_form_changed(GtkWidget *w, gpointer data) {
    (void)w;
    form_update_preview((FestDlg *)data);
}

/* 类型（生日 / 纪念日）变化：换小图标并刷新预览 */
static void on_kind_changed(GtkComboBox *c, gpointer data) {
    (void)c;
    FestDlg *d = (FestDlg *)data;
    form_update_type_icon(d);
    form_update_preview(d);
}

/* 按当前表单内容构造一条提醒正文：有自定义语句用语句，否则「今天是 名称」 */
static char *notify_body_for(const char *name, const char *msg) {
    if (msg && msg[0]) return g_strdup(msg);
    if (name && name[0]) return g_strdup_printf("今天是 %s", name);
    return g_strdup("今天是 XX");
}

/* 点「预览提醒」：把这条提醒按真实提醒的形式发一条桌面通知，不写配置 */
static void on_form_preview_notify(GtkButton *b, gpointer data) {
    (void)b;
    FestDlg *d = (FestDlg *)data;
    if (!d) return;
    const char *name = gtk_entry_get_text(GTK_ENTRY(d->f_name));
    const char *msg = gtk_entry_get_text(GTK_ENTRY(d->f_remind_msg));
    char *body = notify_body_for(name, msg);
    gboolean ok = mainwin_preview_notification(d->host, "藏汉双历 · 节日提醒", body);
    g_free(body);
    if (d->f_preview_status)
        gtk_label_set_text(GTK_LABEL(d->f_preview_status),
            ok ? "已在桌面通知中预览（不会保存）"
               : "预览不可用：当前没有可用的桌面通知");
}

/* ---------- 列表渲染 ---------- */

static void notify_host(FestDlg *d) {
    if (d->host) mainwin_refresh(d->host);
}

static void on_edit(GtkButton *b, gpointer data);
static void on_delete(GtkButton *b, gpointer data);
static void on_builtin_toggle(GtkToggleButton *tb, gpointer data);
static void on_builtin_remind(GtkButton *b, gpointer data);
static void render_builtin_list(FestDlg *d);

static void render_custom_list(FestDlg *d) {
    mainwin_clear_box(d->custom_list);

    char *js = engine_custom_list(mainwin_engine(d->host));
    Json *arr = json_parse(js, NULL, 0);
    free(js);

    int n = json_len(arr);
    char cnt[48];
    snprintf(cnt, sizeof(cnt), "共 %d 条", n);
    gtk_label_set_text(GTK_LABEL(d->count_label), cnt);

    if (n == 0) {
        GtkWidget *l = gtk_label_new("还没有自定义节日。\n在右侧表单填写后点「保存」。");
        gtk_widget_set_name(l, "empty");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
        gtk_box_pack_start(GTK_BOX(d->custom_list), l, FALSE, FALSE, 8);
    }

    for (int i = 0; i < n; i++) {
        const Json *r = json_at(arr, i);

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_name(row, "festrow");

        GtkWidget *txt = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
        GtkWidget *nm = gtk_label_new(json_get_str(r, "name"));
        gtk_widget_set_name(nm, "festname");
        gtk_label_set_xalign(GTK_LABEL(nm), 0.0);
        gtk_label_set_ellipsize(GTK_LABEL(nm), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(nm), 16);
        gtk_box_pack_start(GTK_BOX(txt), nm, FALSE, FALSE, 0);

        /* 规则描述：历法 + 月/日 */
        int tib = strcmp(json_get_str(r, "calendar"), "tibetan") == 0;
        int mo = json_get_int(r, "month"), dy = json_get_int(r, "day");
        const char *leap = json_get_bool(r, "leap") ? " · 仅闰月" : "";
        char desc[160];
        if (mo == 0) {
            snprintf(desc, sizeof(desc), "%s · 每月%d日%s",
                     tib ? "藏历" : "农历", dy, leap);
        } else if (mo >= 1 && mo <= 12) {
            snprintf(desc, sizeof(desc), "%s · %s%d日%s",
                     tib ? "藏历" : "农历",
                     tib ? TIB_MONTHS[mo - 1] : LUNAR_MONTHS[mo - 1], dy, leap);
        } else {
            snprintf(desc, sizeof(desc), "%s · %d月%d日%s",
                     tib ? "藏历" : "农历", mo, dy, leap);
        }
        GtkWidget *dl = gtk_label_new(desc);
        gtk_widget_set_name(dl, "festdesc");
        gtk_label_set_xalign(GTK_LABEL(dl), 0.0);
        gtk_box_pack_start(GTK_BOX(txt), dl, FALSE, FALSE, 0);

        gtk_box_pack_start(GTK_BOX(row), txt, TRUE, TRUE, 0);

        /* 编辑 */
        GtkWidget *eb = gtk_button_new_with_label("编辑");
        gtk_widget_set_name(eb, "mini");
        g_object_set_data(G_OBJECT(eb), "dlg", d);
        g_object_set_data_full(G_OBJECT(eb), "rid",
                               g_strdup(json_get_str(r, "id")), g_free);
        g_signal_connect(eb, "clicked", G_CALLBACK(on_edit), NULL);
        gtk_box_pack_start(GTK_BOX(row), eb, FALSE, FALSE, 0);

        /* 删除 */
        GtkWidget *db = gtk_button_new_with_label("删除");
        gtk_widget_set_name(db, "mini_danger");
        g_object_set_data(G_OBJECT(db), "dlg", d);
        g_object_set_data_full(G_OBJECT(db), "rid",
                               g_strdup(json_get_str(r, "id")), g_free);
        g_signal_connect(db, "clicked", G_CALLBACK(on_delete), NULL);
        gtk_box_pack_start(GTK_BOX(row), db, FALSE, FALSE, 0);

        gtk_box_pack_start(GTK_BOX(d->custom_list), row, FALSE, FALSE, 2);
    }
    json_free(arr);
    gtk_widget_show_all(d->custom_list);
}

/* 内置节日分组的定义：按类别（category）归组，日历按历法兜底。
 * 组的先后即界面展示顺序；同节日出现在多个类别（如中元节与盂兰盆节、
 * 腊八节与释迦牟尼佛成道日）时引擎侧按 dup 去重，只提醒一次。 */
typedef struct {
    const char *key;       /* 分组键：匹配 category，或 "cal:lunar"/"cal:tibetan" */
    const char *title;     /* 分组标题 */
    const char *hint;      /* 分组说明（可作为小字提示） */
} BGroup;

static const BGroup B_GROUPS[] = {
    { "lunar",     "农历传统节日",     "春节、端午、中秋等农历大节" },
    { "tibetan",   "藏历传统节日",     "藏历新年、萨嘎达瓦等藏历大节" },
    { "jieqi",     "二十四节气",       "与节日并列一类；可逐项停用或单独配置提醒" },
    { "han",       "汉传佛教节日",     "汉传佛教诸佛菩萨圣诞、成道、祖师纪念日" },
    { "hanfast",   "汉传佛教每月斋日", "十斋日、六斋日、地藏斋、朔望斋、月斋、观音斋" },
    { "tibspecial", "藏传佛教殊胜日",  "八吉同聚日、九凶同聚日、功德倍增日" },
    { "solar",     "公历节日与假期",   "元旦、劳动节、国庆节等法定假日与圣诞、情人节等常见节日" },
};
#define B_GROUP_N (int)(sizeof(B_GROUPS) / sizeof(B_GROUPS[0]))

/* 7 个内置节日分组 ↔ feststyle 的 7 个节日类别一一对应 */
static const FestKind B_GROUP_KIND[B_GROUP_N] = {
    FESTK_FEST_LUNAR, FESTK_FEST_TIBETAN, FESTK_JIEQI,
    FESTK_FEST_HAN,   FESTK_FEST_HANFAST, FESTK_FEST_TIBSPECIAL,
    FESTK_FEST_SOLAR
};

static const char *cat_effective_color(FestDlg *d, int g) {
    const Theme *t = theme_by_id(d->theme[0] ? d->theme : theme_saved_id());
    return feststyle_kind_color(d->fest, B_GROUP_KIND[g], t);
}

static GdkPixbuf *cat_icon_pixbuf(FestDlg *d, int g, int size) {
    return iconstyle_pixbuf(B_GROUP_KIND[g], cat_effective_color(d, g), size);
}

/* 某条内置规则属于哪个分组 */
static const char *builtin_group_key(const Json *r) {
    const char *cat = json_get_str(r, "category");
    if (cat && cat[0]) {
        for (int g = 0; g < B_GROUP_N; g++)
            if (strcmp(B_GROUPS[g].key, cat) == 0) return B_GROUPS[g].key;
    }
    const char *cal = json_get_str(r, "calendar");
    if (cal && strcmp(cal, "tibetan") == 0) return "tibetan";
    if (cal && strcmp(cal, "jieqi") == 0) return "jieqi";
    if (cal && strcmp(cal, "solar") == 0) return "solar";
    return "lunar";
}

/* 构造"何时"的显示文字：优先用引擎 describe 给出的 when，
 * 没有时按旧规则（everyMonth / month 月 day 日）兜底。 */
static void builtin_when_text(const Json *r, char *buf, size_t n) {
    const char *w = json_get_str(r, "when");
    if (w && w[0]) snprintf(buf, n, "%s", w);
    else if (json_get_bool(r, "everyMonth"))
        snprintf(buf, n, "每月%d日", json_get_int(r, "day"));
    else
        snprintf(buf, n, "%d月%d日", json_get_int(r, "month"), json_get_int(r, "day"));
}

/* 提醒摘要：已自定义标 ★；空数组表示不提醒；否则列天数与时刻 */
static char *builtin_remind_summary(const Json *r) {
    char dbuf[128];
    const Json *rd = json_get(r, "remindDays");
    const char *rt = json_get_str(r, "remindTime");
    if (!rt[0]) rt = "08:00";
    int rmin = json_get_int(r, "repeatMin");
    if (rmin < 1) rmin = 30;
    const char *star = json_get_bool(r, "customRemind") ? "★ " : "";
    if (json_len(rd) == 0) return g_strdup_printf("%s不提醒", star);
    fmt_remind_days(rd, dbuf, sizeof(dbuf));
    if (json_get_bool(r, "repeat"))
        return g_strdup_printf("%s%s %s 每%d分", star, dbuf, rt, rmin);
    if (strcmp(dbuf, "当天提醒") == 0)
        return g_strdup_printf("%s当天 %s", star, rt);
    return g_strdup_printf("%s%s %s", star, dbuf, rt);
}

/* 是否命中搜索词（名称/别称/说明/类别/日期，大小写不敏感） */
static gboolean builtin_matches(const Json *r, const char *query) {
    if (!query || !query[0]) return TRUE;
    char *hay[6];
    int nh = 0;
    hay[nh++] = g_utf8_strdown(json_get_str(r, "name"), -1);
    hay[nh++] = g_utf8_strdown(json_get_str(r, "short"), -1);
    hay[nh++] = g_utf8_strdown(json_get_str(r, "when"), -1);
    hay[nh++] = g_utf8_strdown(json_get_str(r, "intro"), -1);
    hay[nh++] = g_utf8_strdown(json_get_str(r, "category"), -1);
    char *q = g_utf8_strdown(query, -1);
    gboolean hit = FALSE;
    for (int i = 0; i < nh && !hit; i++)
        if (hay[i] && strstr(hay[i], q)) hit = TRUE;
    for (int i = 0; i < nh; i++) g_free(hay[i]);
    g_free(q);
    return hit;
}

static void render_category_page(FestDlg *d);
static void on_cat_style(GtkButton *b, gpointer data);

static void on_b_search_changed(GtkEditable *e, gpointer data) {
    FestDlg *d = (FestDlg *)data;
    if (!d) return;
    const char *t = gtk_entry_get_text(GTK_ENTRY(e));
    snprintf(d->b_query, sizeof(d->b_query), "%s", t ? t : "");
    render_builtin_list(d);
}

static void render_builtin_list(FestDlg *d) {
    mainwin_clear_box(d->builtin_list);

    char *js = engine_builtin_json(mainwin_engine(d->host));
    Json *arr = json_parse(js, NULL, 0);
    free(js);

    int n = json_len(arr);
    int total_shown = 0;

    for (int g = 0; g < B_GROUP_N; g++) {
        /* 先筛出本组命中项 */
        int *idx = g_new0(int, n > 0 ? n : 1);
        int cnt = 0;
        for (int i = 0; i < n; i++) {
            const Json *r = json_at(arr, i);
            if (!r) continue;
            if (strcmp(builtin_group_key(r), B_GROUPS[g].key) != 0) continue;
            if (!builtin_matches(r, d->b_query)) continue;
            idx[cnt++] = i;
        }
        if (cnt == 0) { g_free(idx); continue; }

        /* 分组头：类别圆形徽记 + 标题 + 条数（+ 说明）+ 类别样式快捷入口 */
        GtkWidget *grow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GdkPixbuf *gpb = cat_icon_pixbuf(d, g, 16);
        if (gpb) gtk_box_pack_start(GTK_BOX(grow),
                                    gtk_image_new_from_pixbuf(gpb), FALSE, FALSE, 0);
        GdkPixbuf *row_pb = cat_icon_pixbuf(d, g, 12);
        GtkWidget *gh = gtk_label_new(B_GROUPS[g].title);
        gtk_widget_set_name(gh, "grouphead");
        gtk_label_set_xalign(GTK_LABEL(gh), 0.0);
        gtk_box_pack_start(GTK_BOX(grow), gh, FALSE, FALSE, 0);
        char gcnt[32];
        snprintf(gcnt, sizeof(gcnt), "（%d）", cnt);
        GtkWidget *gcl = gtk_label_new(gcnt);
        gtk_widget_set_name(gcl, "count");
        gtk_box_pack_start(GTK_BOX(grow), gcl, FALSE, FALSE, 0);
        if (B_GROUPS[g].hint) {
            GtkWidget *ghint = gtk_label_new(B_GROUPS[g].hint);
            gtk_widget_set_name(ghint, "festdesc");
            gtk_label_set_ellipsize(GTK_LABEL(ghint), PANGO_ELLIPSIZE_END);
            gtk_box_pack_start(GTK_BOX(grow), ghint, TRUE, TRUE, 0);
        }
        GtkWidget *csb = gtk_button_new_with_label("类别样式…");
        gtk_widget_set_name(csb, "mini");
        gtk_widget_set_tooltip_text(csb, "设置该类别的字体、颜色与小图标（与文字同色）");
        g_object_set_data(G_OBJECT(csb), "dlg", d);
        g_object_set_data(G_OBJECT(csb), "cgroup", GINT_TO_POINTER(g));
        g_signal_connect(csb, "clicked", G_CALLBACK(on_cat_style), NULL);
        gtk_box_pack_end(GTK_BOX(grow), csb, FALSE, FALSE, 0);
        gtk_widget_set_margin_top(grow, 8);
        gtk_box_pack_start(GTK_BOX(d->builtin_list), grow, FALSE, FALSE, 0);

        for (int k = 0; k < cnt; k++) {
            const Json *r = json_at(arr, idx[k]);
            int quiet = 0;
            {
                const char *lv = json_get_str(r, "level");
                quiet = (lv && strcmp(lv, "quiet") == 0);
            }
            int disabled = json_get_bool(r, "disabled");

            GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_widget_set_name(row, "festrow");
            gtk_widget_set_tooltip_text(row, json_get_str(r, "schedule"));

            GtkWidget *cb = gtk_check_button_new();
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cb), !disabled);
            g_object_set_data(G_OBJECT(cb), "dlg", d);
            g_object_set_data_full(G_OBJECT(cb), "bid",
                                   g_strdup(json_get_str(r, "id")), g_free);
            g_signal_connect(cb, "toggled", G_CALLBACK(on_builtin_toggle), NULL);
            gtk_box_pack_start(GTK_BOX(row), cb, FALSE, FALSE, 0);
            if (row_pb) gtk_box_pack_start(GTK_BOX(row),
                                           gtk_image_new_from_pixbuf(row_pb),
                                           FALSE, FALSE, 0);

            /* 名称 + 日期：放在一个水平盒里，名称可收缩省略，避免撑宽窗口 */
            GtkWidget *nm = gtk_label_new(json_get_str(r, "name"));
            gtk_widget_set_name(nm, "festname");
            gtk_label_set_xalign(GTK_LABEL(nm), 0.0);
            gtk_label_set_ellipsize(GTK_LABEL(nm), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(nm), 22);
            if (quiet) gtk_style_context_add_class(gtk_widget_get_style_context(nm), "quiet");
            gtk_box_pack_start(GTK_BOX(row), nm, TRUE, TRUE, 0);

            char when[128];
            builtin_when_text(r, when, sizeof(when));
            GtkWidget *wl = gtk_label_new(when);
            gtk_widget_set_name(wl, "festdesc");
            gtk_label_set_ellipsize(GTK_LABEL(wl), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(wl), 14);
            gtk_box_pack_start(GTK_BOX(row), wl, FALSE, FALSE, 0);

            /* 提醒摘要 */
            char *rsum = builtin_remind_summary(r);
            GtkWidget *rs = gtk_label_new(rsum);
            g_free(rsum);
            gtk_widget_set_name(rs, "festdesc");
            gtk_box_pack_start(GTK_BOX(row), rs, FALSE, FALSE, 0);

            /* 配置提醒按钮（标题固定以「配置提醒」开头，测试按前缀查找） */
            GtkWidget *rb = gtk_button_new_with_label("配置提醒…");
            gtk_widget_set_name(rb, "mini");
            gtk_widget_set_tooltip_text(rb,
                "配置该内置节日的提前天数、时刻、语句与重复提醒；留空天数即不提醒");
            g_object_set_data(G_OBJECT(rb), "dlg", d);
            g_object_set_data_full(G_OBJECT(rb), "bid",
                                   g_strdup(json_get_str(r, "id")), g_free);
            g_signal_connect(rb, "clicked", G_CALLBACK(on_builtin_remind), NULL);
            gtk_box_pack_start(GTK_BOX(row), rb, FALSE, FALSE, 0);

            gtk_box_pack_start(GTK_BOX(d->builtin_list), row, FALSE, FALSE, 1);
            total_shown++;

            /* 简介：两行以内，小字弱化；没有简介则不占位 */
            const char *intro = json_get_str(r, "introByMonth");
            if (!intro || !intro[0]) intro = json_get_str(r, "intro");
            if (intro && intro[0]) {
                GtkWidget *il = gtk_label_new(intro);
                gtk_widget_set_name(il, "festintro");
                gtk_label_set_xalign(GTK_LABEL(il), 0.0);
                gtk_label_set_line_wrap(GTK_LABEL(il), TRUE);
                gtk_label_set_lines(GTK_LABEL(il), 2);
                gtk_label_set_ellipsize(GTK_LABEL(il), PANGO_ELLIPSIZE_END);
                gtk_label_set_max_width_chars(GTK_LABEL(il), 60);
                gtk_widget_set_margin_start(il, 30);
                gtk_widget_set_margin_end(il, 6);
                gtk_widget_set_margin_bottom(il, 3);
                gtk_box_pack_start(GTK_BOX(d->builtin_list), il, FALSE, FALSE, 0);
            }
        }
        g_free(idx);
    }

    if (total_shown == 0) {
        GtkWidget *l = gtk_label_new(d->b_query[0]
            ? "没有匹配的内置节日，换个关键词试试。"
            : "（无）");
        gtk_widget_set_name(l, "empty");
        gtk_label_set_xalign(GTK_LABEL(l), 0.0);
        gtk_box_pack_start(GTK_BOX(d->builtin_list), l, FALSE, FALSE, 8);
    }

    json_free(arr);
    gtk_widget_show_all(d->builtin_list);
}

static void refresh_all_lists(FestDlg *d) {
    render_custom_list(d);
    render_builtin_list(d);
    render_category_page(d);
}

/* ---------- 内置节日开关 ---------- */

static void on_builtin_toggle(GtkToggleButton *tb, gpointer data) {
    (void)data;
    FestDlg *d = (FestDlg *)g_object_get_data(G_OBJECT(tb), "dlg");
    const char *id = (const char *)g_object_get_data(G_OBJECT(tb), "bid");
    if (!d || !id) return;

    /* 勾选 = 启用，故 off 取反 */
    int off = !gtk_toggle_button_get_active(tb);
    char *err = engine_builtin_toggle(mainwin_engine(d->host), id, off);
    if (err) {
        g_printerr("[festdlg] 切换内置节日失败: %s\n", err);
        free(err);
    }
    notify_host(d);
}

/* ---------- 内置节日提醒配置 ---------- */

/* 内置节日提醒配置弹窗的控件集合 */
typedef struct {
    GtkWidget *remind[REMIND_N];
    GtkWidget *rtime;
    GtkWidget *rmsg;
    GtkWidget *repeat;
    GtkWidget *rmin;
    GtkWidget *preview;
    GtkWidget *preview_btn;
    GtkWidget *preview_status;
    MainWin *host;
    char id[64];
    char name[128];
} BuiltinRemindUI;

/* 从一组提醒控件组装 patch（remindDays/remindTime/remindMsg/repeat/repeatMin）。
 * 一个提前天数都没勾时输出空数组 []，表示「不提醒」；单个节日与整类批量提醒共用。 */
static char *remind_patch_from_widgets(GtkWidget *const remind[REMIND_N],
                                       GtkWidget *rtime, GtkWidget *rmsg,
                                       GtkWidget *repeat, GtkWidget *rmin) {
    GString *rd = g_string_new("[");
    int first = 1;
    for (int i = 0; i < REMIND_N; i++) {
        if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(remind[i])))
            continue;
        if (!first) g_string_append_c(rd, ',');
        g_string_append_printf(rd, "%d", REMIND_CHOICES[i]);
        first = 0;
    }
    g_string_append_c(rd, ']');

    const char *rt_raw = gtk_entry_get_text(GTK_ENTRY(rtime));
    char rt[8] = "08:00";
    int rh = 0, rmi = 0;
    if (sscanf(rt_raw ? rt_raw : "", "%d:%d", &rh, &rmi) == 2 &&
        rh >= 0 && rh <= 23 && rmi >= 0 && rmi <= 59)
        snprintf(rt, sizeof(rt), "%02d:%02d", rh, rmi);

    const char *msg_raw = gtk_entry_get_text(GTK_ENTRY(rmsg));
    char *msg_esc = json_escape(msg_raw ? msg_raw : "");
    if (!msg_esc) { g_string_free(rd, TRUE); return NULL; }

    int rep = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(repeat)) ? 1 : 0;
    int rmin_val = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(rmin));
    if (rmin_val < 1) rmin_val = 30;

    char *out = g_strdup_printf(
        "{\"remindDays\":%s,\"remindTime\":\"%s\",\"remindMsg\":\"%s\","
        "\"repeat\":%s,\"repeatMin\":%d}",
        rd->str, rt, msg_esc, rep ? "true" : "false", rmin_val);
    free(msg_esc);
    g_string_free(rd, TRUE);
    return out;
}

static char *builtin_patch_json(const BuiltinRemindUI *ui) {
    return remind_patch_from_widgets(ui->remind, ui->rtime, ui->rmsg,
                                     ui->repeat, ui->rmin);
}

static void builtin_preview_update(BuiltinRemindUI *ui, Engine *e) {
    if (!ui || !ui->preview) return;
    char *patch = builtin_patch_json(ui);
    /* 规则差异（按月多日/整月/小月回退/节气日期）由引擎按内置规则+patch 统一计算 */
    char *js = engine_builtin_preview_json(e, ui->id, patch, NULL);
    Json *pv = json_parse(js, NULL, 0);
    free(js);
    /* patch 里本身就带提醒配置字段，直接拿来推算下次提醒 */
    Json *rule = patch ? json_parse(patch, NULL, 0) : NULL;
    free(patch);

    GString *out = g_string_new(NULL);
    const Json *dates = pv ? json_get(pv, "dates") : NULL;
    int nd = json_len(dates);
    if (nd <= 0) {
        g_string_append(out, "预览：未来 5 年内没有匹配的日期。");
    } else {
        g_string_append_printf(out, "下次：%s（%d 天后）",
            json_get_str(dates, "0.date"), json_get_int(dates, "0.daysLeft"));
        if (nd > 1) {
            g_string_append(out, "\n再后：");
            for (int i = 1; i < nd && i < 4; i++) {
                char p[32];
                snprintf(p, sizeof(p), "%d.date", i);
                if (i > 1) g_string_append(out, "、");
                g_string_append(out, json_get_str(dates, p));
            }
        }
    }

    /* 提醒配置推算（与自定义表单保持同一套文案） */
    const Json *rd = rule ? json_get(rule, "remindDays") : NULL;
    const char *rt = rule ? json_get_str(rule, "remindTime") : "08:00";
    int rh = 8, rmi = 0;
    if (rt && rt[0]) {
        int h = 0, m = 0;
        if (sscanf(rt, "%d:%d", &h, &m) == 2 && h >= 0 && h <= 23 && m >= 0 && m <= 59) {
            rh = h; rmi = m;
        }
    }
    const char *rm = rule ? json_get_str(rule, "remindMsg") : "";
    int repeat = rule ? json_get_bool(rule, "repeat") : 0;
    int rmin = rule ? json_get_int(rule, "repeatMin") : 30;
    if (rmin < 1) rmin = 30;
    int rcnt = json_len(rd);

    if (nd > 0) {
        if (rcnt == 0) {
            g_string_append(out, "\n提醒设置：不提醒（未勾选任何提前天数）");
        } else {
            char daysbuf[128];
            fmt_remind_days(rd, daysbuf, sizeof(daysbuf));
            GDateTime *today = g_date_time_new_now_local();
            GDateTime *today0 = g_date_time_new_local(g_date_time_get_year(today),
                g_date_time_get_month(today), g_date_time_get_day_of_month(today),
                0, 0, 0);
            gint best = G_MAXINT;
            GDateTime *best_dt = NULL;
            for (int i = 0; i < nd; i++) {
                char p[32];
                snprintf(p, sizeof(p), "%d.date", i);
                GDateTime *base = ymd_to_dt(json_get_str(dates, p));
                if (!base) continue;
                for (int k = 0; k < rcnt; k++) {
                    int ahead = (int)json_num_value(json_at(rd, k));
                    if (ahead < 0) ahead = 0;
                    GDateTime *cand = g_date_time_add_days(base, -ahead);
                    gint64 diff = g_date_time_difference(cand, today0) / G_TIME_SPAN_DAY;
                    if (diff >= 0 && diff < best) {
                        best = (gint)diff;
                        if (best_dt) g_date_time_unref(best_dt);
                        best_dt = cand;
                        cand = NULL;
                    }
                    if (cand) g_date_time_unref(cand);
                }
                g_date_time_unref(base);
            }
            if (best_dt) {
                char dstr[32];
                snprintf(dstr, sizeof(dstr), "%04d-%02d-%02d",
                         g_date_time_get_year(best_dt),
                         g_date_time_get_month(best_dt),
                         g_date_time_get_day_of_month(best_dt));
                if (best == 0)
                    g_string_append_printf(out, "\n下次提醒：今天（%s）%02d:%02d",
                                           dstr, rh, rmi);
                else
                    g_string_append_printf(out, "\n下次提醒：%s（%d 天后）%02d:%02d",
                                           dstr, best, rh, rmi);
                g_date_time_unref(best_dt);
            }
            g_date_time_unref(today0);
            g_date_time_unref(today);
            g_string_append_printf(out, "\n提醒设置：%s", daysbuf);
            if (repeat) g_string_append_printf(out, " · 每 %d 分钟重复", rmin);
            g_string_append_printf(out, "\n提醒语句：%s",
                                   (rm && rm[0]) ? rm : "默认（今天是 XX）");
        }
    }
    gtk_label_set_text(GTK_LABEL(ui->preview), out->str);
    g_string_free(out, TRUE);
    if (pv) json_free(pv);
    if (rule) json_free(rule);
}

static void on_builtin_field_changed(GtkWidget *w, gpointer data) {
    (void)w;
    BuiltinRemindUI *ui = (BuiltinRemindUI *)data;
    Engine *e = (Engine *)g_object_get_data(G_OBJECT(ui->preview), "engine");
    builtin_preview_update(ui, e);
}

/* 内置节日提醒弹窗里点「预览提醒」：按当前控件值发一条桌面通知 */
static void on_builtin_preview_notify(GtkButton *b, gpointer data) {
    (void)b;
    BuiltinRemindUI *ui = (BuiltinRemindUI *)data;
    if (!ui) return;
    const char *msg = gtk_entry_get_text(GTK_ENTRY(ui->rmsg));
    char *body = notify_body_for(ui->name, msg);
    gboolean ok = mainwin_preview_notification(ui->host, "藏汉双历 · 节日提醒", body);
    g_free(body);
    if (ui->preview_status)
        gtk_label_set_text(GTK_LABEL(ui->preview_status),
            ok ? "已在桌面通知中预览（不会保存）"
               : "预览不可用：当前没有可用的桌面通知");
}

/* 打开内置节日的「配置提醒」弹窗。
 * 可改提前天数 / 时刻 / 语句 / 重复；「保存」写入覆盖，「恢复默认」清掉覆盖。 */
static void on_builtin_remind(GtkButton *b, gpointer data) {
    (void)data;
    FestDlg *d = (FestDlg *)g_object_get_data(G_OBJECT(b), "dlg");
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "bid");
    if (!d || !id || !*id) return;
    Engine *e = mainwin_engine(d->host);

    /* 从内置列表里找到这条规则 */
    char *js = engine_builtin_json(e);
    Json *arr = json_parse(js, NULL, 0);
    free(js);
    const Json *r = NULL;
    for (int i = 0; i < json_len(arr); i++) {
        if (strcmp(json_get_str(json_at(arr, i), "id"), id) == 0) {
            r = json_at(arr, i);
            break;
        }
    }
    if (!r) { if (arr) json_free(arr); return; }
    char name[128];
    snprintf(name, sizeof(name), "%s", json_get_str(r, "name"));

    BuiltinRemindUI ui;
    memset(&ui, 0, sizeof(ui));
    ui.host = d->host;
    snprintf(ui.id, sizeof(ui.id), "%s", id);
    snprintf(ui.name, sizeof(ui.name), "%s", name);

    char title[200];
    snprintf(title, sizeof(title), "配置提醒 — %s", name);
    GtkWidget *dlg = gtk_dialog_new_with_buttons(title,
        GTK_WINDOW(d->win),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "恢复默认", GTK_RESPONSE_REJECT,
        "取消", GTK_RESPONSE_CANCEL,
        "保存", GTK_RESPONSE_OK, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 460, -1);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_name(box, "fdroot");
    gtk_container_set_border_width(GTK_CONTAINER(box), 14);
    gtk_box_pack_start(GTK_BOX(area), box, TRUE, TRUE, 0);

    /* 标题与规则说明（如「农历 每月 1/8/14… 日」「二十四节气 · 立春」） */
    GtkWidget *title_l = gtk_label_new(name);
    gtk_widget_set_name(title_l, "formtitle");
    gtk_label_set_xalign(GTK_LABEL(title_l), 0.0);
    gtk_box_pack_start(GTK_BOX(box), title_l, FALSE, FALSE, 0);

    const char *sched = json_get_str(r, "schedule");
    if (!sched[0]) sched = json_get_str(r, "when");
    if (sched[0]) {
        GtkWidget *sl = gtk_label_new(sched);
        gtk_widget_set_name(sl, "festdesc");
        gtk_label_set_xalign(GTK_LABEL(sl), 0.0);
        gtk_label_set_line_wrap(GTK_LABEL(sl), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(sl), 44);
        gtk_box_pack_start(GTK_BOX(box), sl, FALSE, FALSE, 0);
    }
    const char *intro = json_get_str(r, "introByMonth");
    if (!intro[0]) intro = json_get_str(r, "intro");
    if (intro[0]) {
        GtkWidget *il = gtk_label_new(intro);
        gtk_widget_set_name(il, "festdesc");
        gtk_label_set_xalign(GTK_LABEL(il), 0.0);
        gtk_label_set_line_wrap(GTK_LABEL(il), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(il), 46);
        gtk_label_set_lines(GTK_LABEL(il), 4);
        gtk_label_set_ellipsize(GTK_LABEL(il), PANGO_ELLIPSIZE_END);
        gtk_box_pack_start(GTK_BOX(box), il, FALSE, FALSE, 2);
    }

    /* 提前提醒天数 */
    GtkWidget *rl = gtk_label_new("提前提醒（都不勾选 = 不提醒）");
    gtk_widget_set_name(rl, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(rl), 0.0);
    gtk_box_pack_start(GTK_BOX(box), rl, FALSE, FALSE, 0);
    GtkWidget *rbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    const Json *rd = json_get(r, "remindDays");
    for (int i = 0; i < REMIND_N; i++) {
        char lb[16];
        if (REMIND_CHOICES[i] == 0) snprintf(lb, sizeof(lb), "当天");
        else snprintf(lb, sizeof(lb), "%d天", REMIND_CHOICES[i]);
        ui.remind[i] = gtk_check_button_new_with_label(lb);
        int on = 0;
        for (int k = 0; k < json_len(rd); k++)
            if ((int)json_num_value(json_at(rd, k)) == REMIND_CHOICES[i]) on = 1;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui.remind[i]), on);
        gtk_box_pack_start(GTK_BOX(rbox), ui.remind[i], FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(box), rbox, FALSE, FALSE, 0);

    /* 提醒时刻 / 语句 / 重复 */
    GtkWidget *rg = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(rg), 8);
    gtk_grid_set_row_spacing(GTK_GRID(rg), 6);

    GtkWidget *l1 = gtk_label_new("提醒时刻");
    gtk_widget_set_name(l1, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(l1), 0.0);
    gtk_grid_attach(GTK_GRID(rg), l1, 0, 0, 1, 1);
    ui.rtime = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(ui.rtime), 8);
    const char *rt = json_get_str(r, "remindTime");
    gtk_entry_set_text(GTK_ENTRY(ui.rtime), rt[0] ? rt : "08:00");
    gtk_widget_set_tooltip_text(ui.rtime, "24 小时制，如 08:00、20:30");
    gtk_grid_attach(GTK_GRID(rg), ui.rtime, 1, 0, 1, 1);

    GtkWidget *l2 = gtk_label_new("提醒语句");
    gtk_widget_set_name(l2, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(l2), 0.0);
    gtk_grid_attach(GTK_GRID(rg), l2, 0, 1, 1, 1);
    ui.rmsg = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(ui.rmsg), 20);
    gtk_entry_set_text(GTK_ENTRY(ui.rmsg), json_get_str(r, "remindMsg"));
    gtk_widget_set_tooltip_text(ui.rmsg, "留空则用「今天是 XX 节」");
    gtk_grid_attach(GTK_GRID(rg), ui.rmsg, 1, 1, 1, 1);

    ui.repeat = gtk_check_button_new_with_label("重复提醒");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui.repeat),
                                 json_get_bool(r, "repeat"));
    gtk_grid_attach(GTK_GRID(rg), ui.repeat, 0, 2, 1, 1);
    GtkWidget *l3 = gtk_label_new("间隔(分)");
    gtk_widget_set_name(l3, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(l3), 0.0);
    gtk_grid_attach(GTK_GRID(rg), l3, 1, 2, 1, 1);
    ui.rmin = gtk_spin_button_new_with_range(5, 240, 5);
    int rmin0 = json_get_int(r, "repeatMin");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui.rmin), rmin0 > 0 ? rmin0 : 30);
    gtk_grid_attach(GTK_GRID(rg), ui.rmin, 2, 2, 1, 1);
    gtk_box_pack_start(GTK_BOX(box), rg, FALSE, FALSE, 0);

    /* 预览 */
    ui.preview = gtk_label_new("");
    gtk_widget_set_name(ui.preview, "qpreview");
    gtk_label_set_xalign(GTK_LABEL(ui.preview), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(ui.preview), TRUE);
    g_object_set_data(G_OBJECT(ui.preview), "engine", e);
    gtk_box_pack_start(GTK_BOX(box), ui.preview, FALSE, FALSE, 4);

    /* 预览提醒：发一条与真实提醒一致的桌面通知（不保存配置） */
    GtkWidget *prow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    ui.preview_btn = gtk_button_new_with_label("预览提醒");
    gtk_widget_set_name(ui.preview_btn, "mini");
    gtk_widget_set_tooltip_text(ui.preview_btn,
        "按当前设置发一条桌面通知，看看实际提醒是什么样（不会保存）");
    g_signal_connect(ui.preview_btn, "clicked",
                     G_CALLBACK(on_builtin_preview_notify), &ui);
    gtk_box_pack_start(GTK_BOX(prow), ui.preview_btn, FALSE, FALSE, 0);
    ui.preview_status = gtk_label_new("");
    gtk_widget_set_name(ui.preview_status, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(ui.preview_status), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(ui.preview_status), TRUE);
    gtk_box_pack_start(GTK_BOX(prow), ui.preview_status, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), prow, FALSE, FALSE, 0);

    for (int i = 0; i < REMIND_N; i++)
        g_signal_connect(ui.remind[i], "toggled", G_CALLBACK(on_builtin_field_changed), &ui);
    g_signal_connect(ui.rtime, "changed", G_CALLBACK(on_builtin_field_changed), &ui);
    g_signal_connect(ui.rmsg, "changed", G_CALLBACK(on_builtin_field_changed), &ui);
    g_signal_connect(ui.repeat, "toggled", G_CALLBACK(on_builtin_field_changed), &ui);
    g_signal_connect(ui.rmin, "value-changed", G_CALLBACK(on_builtin_field_changed), &ui);

    gtk_widget_show_all(dlg);
    builtin_preview_update(&ui, e);

    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    if (resp == GTK_RESPONSE_OK) {
        char *patch = builtin_patch_json(&ui);
        char *err = patch ? engine_builtin_set_remind(e, id, patch) : strdup("内存不足");
        free(patch);
        if (err) {
            char msg[512];
            snprintf(msg, sizeof(msg), "保存失败：%s", err);
            free(err);
            gtk_widget_destroy(dlg);
            json_free(arr);
            info_dialog(d, GTK_MESSAGE_ERROR, msg);
            return;
        }
    } else if (resp == GTK_RESPONSE_REJECT) {
        /* 清掉该节日的覆盖配置，回到内置默认 */
        char *err = engine_builtin_set_remind(e, id, NULL);
        if (err) free(err);
    }
    gtk_widget_destroy(dlg);
    json_free(arr);
    if (resp == GTK_RESPONSE_OK || resp == GTK_RESPONSE_REJECT) {
        refresh_all_lists(d);
        notify_host(d);
    }
}

/* ---------- 保存 / 编辑 / 删除 ---------- */

/* 弹出简单提示。模态会嵌套事件循环，故销毁放在返回后 */
/* ---------- 类别管理页：按类别集中配置字体/颜色/小图标/提醒/介绍 ---------- */

typedef struct {
    GtkWidget *remind[REMIND_N];
    GtkWidget *rtime;
    GtkWidget *rmsg;
    GtkWidget *repeat;
    GtkWidget *rmin;
} RemindFields;

/* 收集指定分组下所有内置节日的 id（调用方 g_strfreev） */
static char **cat_ids_for_group(Engine *e, int g) {
    char *js = engine_builtin_json(e);
    Json *arr = json_parse(js, NULL, 0);
    free(js);
    GPtrArray *ids = g_ptr_array_new();
    for (int i = 0; i < json_len(arr); i++) {
        const Json *r = json_at(arr, i);
        if (r && strcmp(builtin_group_key(r), B_GROUPS[g].key) == 0) {
            const char *id = json_get_str(r, "id");
            if (id[0]) g_ptr_array_add(ids, g_strdup(id));
        }
    }
    g_ptr_array_add(ids, NULL);
    if (arr) json_free(arr);
    return (char **)g_ptr_array_free(ids, FALSE);
}

/* 类别字体/颜色编辑弹窗的实时预览 */
typedef struct {
    FestDlg *d;
    int group;
    GtkWidget *icon;
    GtkWidget *preview;
    GtkCssProvider *css;
    GtkWidget *font;
    GtkWidget *size;
    GtkWidget *color_ck;
    GtkWidget *color;
} CatStyleUI;

static void cat_style_preview(CatStyleUI *ui) {
    if (!ui || !ui->preview) return;
    const char *col = NULL;
    char hex[16] = "";
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->color_ck))) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(ui->color), &rgba);
        snprintf(hex, sizeof(hex), "#%02x%02x%02x",
                 (int)(rgba.red * 255.0 + 0.5),
                 (int)(rgba.green * 255.0 + 0.5),
                 (int)(rgba.blue * 255.0 + 0.5));
        col = hex;
    } else {
        col = cat_effective_color(ui->d, ui->group);
    }
    GdkPixbuf *pb = iconstyle_pixbuf(B_GROUP_KIND[ui->group], col, 24);
    if (pb) gtk_image_set_from_pixbuf(GTK_IMAGE(ui->icon), pb);

    char fam[96] = "";
    feststyle_sanitize_font(gtk_entry_get_text(GTK_ENTRY(ui->font)), fam, sizeof(fam));
    int sz = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui->size));

    GString *css = g_string_new(NULL);
    g_string_append_printf(css, "#catdlgpreview { color: %s; font-weight: bold; ", col);
    if (fam[0])
        g_string_append_printf(css, "font-family: '%s','Noto Serif CJK SC',serif; ", fam);
    if (sz > 0) g_string_append_printf(css, "font-size: %dpx; ", sz);
    g_string_append(css, "}\n");
    GtkStyleContext *sc = gtk_widget_get_style_context(ui->preview);
    if (ui->css) {
        gtk_style_context_remove_provider(sc, GTK_STYLE_PROVIDER(ui->css));
        g_object_unref(ui->css);
    }
    ui->css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(ui->css, css->str, -1, NULL);
    gtk_style_context_add_provider(sc, GTK_STYLE_PROVIDER(ui->css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 5);
    g_string_free(css, TRUE);

    const char *sample = B_GROUPS[ui->group].title;
    gchar *pm = g_markup_printf_escaped("%s　<span size='small'>（该类别文字与图标预览）</span>", sample);
    gtk_label_set_markup(GTK_LABEL(ui->preview), pm);
    g_free(pm);
}

static void on_cat_style_field(GtkWidget *w, gpointer data) {
    (void)w;
    cat_style_preview((CatStyleUI *)data);
}

static void on_cat_style_color_ck(GtkWidget *w, gpointer data) {
    CatStyleUI *ui = (CatStyleUI *)data;
    gtk_widget_set_sensitive(ui->color,
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)));
    cat_style_preview(ui);
}

/* 打开某类别的字体/字号/颜色编辑弹窗 */
static void on_cat_style(GtkButton *b, gpointer data) {
    (void)data;
    /* g_signal_connect 的 user_data 为 NULL，dlg/cgroup 挂在按钮自身上 */
    FestDlg *d = b ? (FestDlg *)g_object_get_data(G_OBJECT(b), "dlg") : NULL;
    int g = b ? GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "cgroup")) : 0;
    if (!d || g < 0 || g >= B_GROUP_N) return;
    FestKind k = B_GROUP_KIND[g];

    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        B_GROUPS[g].title,
        d->win ? GTK_WINDOW(d->win) : NULL,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "恢复默认", GTK_RESPONSE_REJECT,
        "取消", GTK_RESPONSE_CANCEL,
        "保存", GTK_RESPONSE_OK, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 420, -1);
    GtkWidget *vb = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(vb), 14);

    CatStyleUI ui;
    memset(&ui, 0, sizeof(ui));
    ui.d = d;
    ui.group = g;

    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    ui.icon = gtk_image_new();
    gtk_box_pack_start(GTK_BOX(top), ui.icon, FALSE, FALSE, 0);
    GtkWidget *ttl = gtk_label_new(B_GROUPS[g].title);
    gtk_widget_set_name(ttl, "formtitle");
    gtk_label_set_xalign(GTK_LABEL(ttl), 0.0);
    gtk_box_pack_start(GTK_BOX(top), ttl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), top, FALSE, FALSE, 6);

    ui.preview = gtk_label_new("");
    gtk_widget_set_name(ui.preview, "catdlgpreview");
    gtk_label_set_xalign(GTK_LABEL(ui.preview), 0.0);
    gtk_box_pack_start(GTK_BOX(vb), ui.preview, FALSE, FALSE, 8);

    GtkWidget *fr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *fl = gtk_label_new("字体");
    gtk_widget_set_name(fl, "qlabel");
    gtk_box_pack_start(GTK_BOX(fr), fl, FALSE, FALSE, 0);
    ui.font = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(ui.font), "留空 = 默认字体");
    gtk_entry_set_width_chars(GTK_ENTRY(ui.font), 20);
    g_signal_connect(ui.font, "changed", G_CALLBACK(on_cat_style_field), &ui);
    gtk_box_pack_start(GTK_BOX(fr), ui.font, FALSE, FALSE, 0);
    GtkWidget *sl = gtk_label_new("字号");
    gtk_widget_set_name(sl, "qlabel");
    gtk_box_pack_start(GTK_BOX(fr), sl, FALSE, FALSE, 6);
    ui.size = gtk_spin_button_new_with_range(0, 48, 1);
    gtk_entry_set_width_chars(GTK_ENTRY(ui.size), 3);
    g_signal_connect(ui.size, "value-changed", G_CALLBACK(on_cat_style_field), &ui);
    gtk_box_pack_start(GTK_BOX(fr), ui.size, FALSE, FALSE, 0);
    GtkWidget *px = gtk_label_new("px（0 = 默认）");
    gtk_widget_set_name(px, "qlabel");
    gtk_box_pack_start(GTK_BOX(fr), px, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), fr, FALSE, FALSE, 4);

    GtkWidget *cr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    ui.color_ck = gtk_check_button_new_with_label("自定义颜色（留空 = 类别默认语义色）");
    g_signal_connect(ui.color_ck, "toggled", G_CALLBACK(on_cat_style_color_ck), &ui);
    gtk_box_pack_start(GTK_BOX(cr), ui.color_ck, FALSE, FALSE, 0);
    GdkRGBA def = {0.35, 0.30, 0.25, 1.0};
    ui.color = gtk_color_button_new_with_rgba(&def);
    g_signal_connect(ui.color, "color-set", G_CALLBACK(on_cat_style_field), &ui);
    gtk_box_pack_start(GTK_BOX(cr), ui.color, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), cr, FALSE, FALSE, 4);

    const FestStyle *st = feststyle_rule(d->fest, k);
    gtk_entry_set_text(GTK_ENTRY(ui.font), st->font[0] ? st->font : "");
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(ui.size), st->size);
    gboolean custom = st->color[0] ? TRUE : FALSE;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui.color_ck), custom);
    if (custom) {
        GdkRGBA rgba;
        if (gdk_rgba_parse(&rgba, st->color))
            gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(ui.color), &rgba);
    }
    gtk_widget_set_sensitive(ui.color, custom);
    cat_style_preview(&ui);
    gtk_widget_show_all(dlg);

    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    if (resp == GTK_RESPONSE_OK) {
        FestStyle ns;
        memset(&ns, 0, sizeof(ns));
        snprintf(ns.font, sizeof(ns.font), "%s",
                 gtk_entry_get_text(GTK_ENTRY(ui.font)));
        ns.size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ui.size));
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui.color_ck))) {
            GdkRGBA rgba;
            gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(ui.color), &rgba);
            snprintf(ns.color, sizeof(ns.color), "#%02x%02x%02x",
                     (int)(rgba.red * 255.0 + 0.5),
                     (int)(rgba.green * 255.0 + 0.5),
                     (int)(rgba.blue * 255.0 + 0.5));
        }
        feststyle_set_rule(d->fest, k, &ns);
    } else if (resp == GTK_RESPONSE_REJECT) {
        feststyle_reset_rule(d->fest, k);
    }
    if (ui.css) {
        gtk_style_context_remove_provider(gtk_widget_get_style_context(ui.preview),
                                          GTK_STYLE_PROVIDER(ui.css));
        g_object_unref(ui.css);
    }
    gtk_widget_destroy(dlg);
    if (resp == GTK_RESPONSE_OK || resp == GTK_RESPONSE_REJECT) {
        render_category_page(d);
        refresh_all_lists(d);
        mainwin_style_changed(d->host);
    }
}

/* 批量配置某类别所有内置节日的提醒 */
static void on_cat_remind(GtkButton *b, gpointer data) {
    (void)data;
    FestDlg *d = b ? (FestDlg *)g_object_get_data(G_OBJECT(b), "dlg") : NULL;
    int g = b ? GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "cgroup")) : 0;
    if (!d || g < 0 || g >= B_GROUP_N) return;
    Engine *e = mainwin_engine(d->host);
    char **ids = cat_ids_for_group(e, g);
    int n = 0;
    while (ids && ids[n]) n++;
    if (!n) { g_strfreev(ids); return; }

    char title[160];
    snprintf(title, sizeof(title), "批量配置提醒 — %s（共 %d 项）",
             B_GROUPS[g].title, n);
    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        title, d->win ? GTK_WINDOW(d->win) : NULL,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "恢复该类默认提醒", GTK_RESPONSE_REJECT,
        "取消", GTK_RESPONSE_CANCEL,
        "应用到全部", GTK_RESPONSE_OK, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 460, -1);
    GtkWidget *vb = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(vb), 14);

    GtkWidget *tip = gtk_label_new(
        "将统一设置本类别所有内置节日的提前天数、提醒时刻、语句与重复；\n"
        "之后仍可在「内置节日」里对单个节日单独调整。");
    gtk_widget_set_name(tip, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(tip), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(tip), TRUE);
    gtk_box_pack_start(GTK_BOX(vb), tip, FALSE, FALSE, 6);

    RemindFields f;
    memset(&f, 0, sizeof(f));
    GtkWidget *rrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    static const char *rlabels[] = {"当天", "1天", "3天", "7天", "15天", "30天"};
    for (int i = 0; i < REMIND_N; i++) {
        f.remind[i] = gtk_check_button_new_with_label(rlabels[i]);
        gtk_box_pack_start(GTK_BOX(rrow), f.remind[i], FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(vb), rrow, FALSE, FALSE, 4);

    GtkWidget *trow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *tl = gtk_label_new("提醒时刻");
    gtk_widget_set_name(tl, "qlabel");
    gtk_box_pack_start(GTK_BOX(trow), tl, FALSE, FALSE, 0);
    f.rtime = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(f.rtime), 6);
    gtk_box_pack_start(GTK_BOX(trow), f.rtime, FALSE, FALSE, 0);
    GtkWidget *ml = gtk_label_new("语句");
    gtk_widget_set_name(ml, "qlabel");
    gtk_box_pack_start(GTK_BOX(trow), ml, FALSE, FALSE, 4);
    f.rmsg = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(f.rmsg), 20);
    gtk_entry_set_placeholder_text(GTK_ENTRY(f.rmsg), "留空用默认");
    gtk_box_pack_start(GTK_BOX(trow), f.rmsg, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), trow, FALSE, FALSE, 4);

    GtkWidget *rprow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    f.repeat = gtk_check_button_new_with_label("重复提醒");
    gtk_box_pack_start(GTK_BOX(rprow), f.repeat, FALSE, FALSE, 0);
    GtkWidget *rl2 = gtk_label_new("间隔(分)");
    gtk_widget_set_name(rl2, "qlabel");
    gtk_box_pack_start(GTK_BOX(rprow), rl2, FALSE, FALSE, 0);
    f.rmin = gtk_spin_button_new_with_range(5, 240, 5);
    gtk_box_pack_start(GTK_BOX(rprow), f.rmin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), rprow, FALSE, FALSE, 4);

    /* 用本类别第一条规则做初始值 */
    char *js = engine_builtin_json(e);
    Json *arr = json_parse(js, NULL, 0);
    free(js);
    const Json *sample = NULL;
    for (int i = 0; i < json_len(arr); i++) {
        const Json *r = json_at(arr, i);
        if (r && strcmp(builtin_group_key(r), B_GROUPS[g].key) == 0) {
            sample = r;
            break;
        }
    }
    if (sample) {
        const Json *rd = json_get(sample, "remindDays");
        for (int i = 0; i < REMIND_N; i++) {
            gboolean on = FALSE;
            for (int j = 0; j < json_len(rd); j++)
                if ((int)json_num_value(json_at(rd, j)) == REMIND_CHOICES[i])
                    on = TRUE;
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(f.remind[i]), on);
        }
        const char *rt = json_get_str(sample, "remindTime");
        gtk_entry_set_text(GTK_ENTRY(f.rtime), rt[0] ? rt : "08:00");
        gtk_entry_set_text(GTK_ENTRY(f.rmsg), json_get_str(sample, "remindMsg"));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(f.repeat),
                                     json_get_bool(sample, "repeat"));
        int rmin = json_get_int(sample, "repeatMin");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(f.rmin), rmin >= 5 ? rmin : 30);
    } else {
        gtk_entry_set_text(GTK_ENTRY(f.rtime), "08:00");
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(f.rmin), 30);
    }
    if (arr) json_free(arr);
    gtk_widget_show_all(dlg);

    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    char *patch = NULL;
    if (resp == GTK_RESPONSE_OK)
        patch = remind_patch_from_widgets(f.remind, f.rtime, f.rmsg, f.repeat, f.rmin);
    gtk_widget_destroy(dlg);

    if (resp == GTK_RESPONSE_OK || resp == GTK_RESPONSE_REJECT) {
        for (int i = 0; ids && ids[i]; i++)
            engine_builtin_set_remind(e, ids[i], patch);
        free(patch);
        refresh_all_lists(d);
        render_category_page(d);
        notify_host(d);
    }
    g_strfreev(ids);
}

/* 恢复某类别的字体/颜色/显隐设置 */
static void on_cat_reset(GtkButton *b, gpointer data) {
    (void)data;
    FestDlg *d = b ? (FestDlg *)g_object_get_data(G_OBJECT(b), "dlg") : NULL;
    int g = b ? GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "cgroup")) : 0;
    if (!d || g < 0 || g >= B_GROUP_N) return;
    feststyle_reset_rule(d->fest, B_GROUP_KIND[g]);
    render_category_page(d);
    refresh_all_lists(d);
    mainwin_style_changed(d->host);
}

/* 渲染「类别管理」页：图标 + 类别名 + 实时字体/颜色预览 + 提醒摘要 + 介绍 */
static void render_category_page(FestDlg *d) {
    if (!d || !d->cat_list) return;
    mainwin_clear_box(d->cat_list);

    char *js = engine_builtin_json(mainwin_engine(d->host));
    Json *arr = json_parse(js, NULL, 0);
    free(js);

    const Theme *t = theme_by_id(d->theme[0] ? d->theme : theme_saved_id());
    for (int g = 0; g < B_GROUP_N; g++) {
        int cnt = 0, customized = 0;
        const Json *sample = NULL;
        const char *intro = NULL;
        for (int i = 0; i < json_len(arr); i++) {
            const Json *r = json_at(arr, i);
            if (!r || strcmp(builtin_group_key(r), B_GROUPS[g].key) != 0) continue;
            cnt++;
            if (json_get_bool(r, "customRemind")) customized++;
            if (!sample) {
                sample = r;
                const char *iv = json_get_str(r, "introByMonth");
                intro = (iv && iv[0]) ? iv : json_get_str(r, "intro");
            }
        }
        if (!cnt) continue;

        FestKind k = B_GROUP_KIND[g];
        const char *col = feststyle_kind_color(d->fest, k, t);
        const FestStyle *st = feststyle_rule(d->fest, k);
        char label[160];
        snprintf(label, sizeof(label), "（%d 项 · 已自定义提醒 %d 项）", cnt, customized);

        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_set_name(card, "catcard");
        gtk_widget_set_margin_top(card, 6);
        gtk_widget_set_margin_bottom(card, 6);
        gtk_widget_set_margin_start(card, 4);
        gtk_widget_set_margin_end(card, 4);

        /* 头行：类别徽记 + 名称 + 按钮组 */
        GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GdkPixbuf *pb = cat_icon_pixbuf(d, g, 24);
        if (pb) gtk_box_pack_start(GTK_BOX(head),
                                   gtk_image_new_from_pixbuf(pb), FALSE, FALSE, 0);
        gchar *cm = g_markup_printf_escaped(
            "<span foreground='%s' weight='bold'>%s</span>", col, B_GROUPS[g].title);
        GtkWidget *nm = gtk_label_new(NULL);
        gtk_widget_set_name(nm, "grouphead");
        gtk_label_set_markup(GTK_LABEL(nm), cm);
        g_free(cm);
        gtk_box_pack_start(GTK_BOX(head), nm, FALSE, FALSE, 0);
        GtkWidget *cl = gtk_label_new(label);
        gtk_widget_set_name(cl, "count");
        gtk_box_pack_start(GTK_BOX(head), cl, FALSE, FALSE, 0);

        GtkWidget *sb = gtk_button_new_with_label("字体与颜色…");
        gtk_widget_set_name(sb, "mini");
        g_object_set_data(G_OBJECT(sb), "dlg", d);
        g_object_set_data(G_OBJECT(sb), "cgroup", GINT_TO_POINTER(g));
        g_signal_connect(sb, "clicked", G_CALLBACK(on_cat_style), NULL);
        gtk_box_pack_end(GTK_BOX(head), sb, FALSE, FALSE, 0);

        GtkWidget *rb = gtk_button_new_with_label("批量提醒…");
        gtk_widget_set_name(rb, "mini");
        g_object_set_data(G_OBJECT(rb), "dlg", d);
        g_object_set_data(G_OBJECT(rb), "cgroup", GINT_TO_POINTER(g));
        g_signal_connect(rb, "clicked", G_CALLBACK(on_cat_remind), NULL);
        gtk_box_pack_end(GTK_BOX(head), rb, FALSE, FALSE, 0);

        GtkWidget *rs = gtk_button_new_with_label("恢复默认");
        gtk_widget_set_name(rs, "mini");
        g_object_set_data(G_OBJECT(rs), "dlg", d);
        g_object_set_data(G_OBJECT(rs), "cgroup", GINT_TO_POINTER(g));
        g_signal_connect(rs, "clicked", G_CALLBACK(on_cat_reset), NULL);
        gtk_box_pack_end(GTK_BOX(head), rs, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(card), head, FALSE, FALSE, 0);

        /* 实时样式预览（用该类当前生效字体、字号、颜色） */
        char fam[96] = "";
        if (st && st->font[0]) feststyle_sanitize_font(st->font, fam, sizeof(fam));
        int sz = (st && st->size > 0) ? st->size : 13;
        GtkWidget *pv = gtk_label_new(NULL);
        gtk_widget_set_name(pv, "catpreview");
        gtk_label_set_xalign(GTK_LABEL(pv), 0.0);
        gchar *pm = g_markup_printf_escaped(
            "<span foreground='%s' font_family='%s' size='%d'>%s　%s</span>",
            col, fam[0] ? fam : "Noto Serif CJK SC", sz * 1024,
            B_GROUPS[g].title, B_GROUPS[g].hint);
        gtk_label_set_markup(GTK_LABEL(pv), pm);
        g_free(pm);
        gtk_box_pack_start(GTK_BOX(card), pv, FALSE, FALSE, 0);

        /* 默认提醒摘要 + 代表节日介绍 */
        char rinfo[256] = "";
        if (sample) {
            char *rsum = builtin_remind_summary(sample);
            snprintf(rinfo, sizeof(rinfo), "默认提醒：%s", rsum);
            g_free(rsum);
        }
        if (intro && intro[0]) {
            char buf[512];
            snprintf(buf, sizeof(buf), "%s　·　%s：%s",
                     rinfo, json_get_str(sample, "name"), intro);
            GtkWidget *il = gtk_label_new(buf);
            gtk_widget_set_name(il, "festintro");
            gtk_label_set_xalign(GTK_LABEL(il), 0.0);
            gtk_label_set_line_wrap(GTK_LABEL(il), TRUE);
            gtk_label_set_lines(GTK_LABEL(il), 2);
            gtk_label_set_ellipsize(GTK_LABEL(il), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(il), 68);
            gtk_box_pack_start(GTK_BOX(card), il, FALSE, FALSE, 0);
        } else if (rinfo[0]) {
            GtkWidget *il = gtk_label_new(rinfo);
            gtk_widget_set_name(il, "festdesc");
            gtk_label_set_xalign(GTK_LABEL(il), 0.0);
            gtk_box_pack_start(GTK_BOX(card), il, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(d->cat_list), card, FALSE, FALSE, 0);
    }
    if (arr) json_free(arr);
    gtk_widget_show_all(d->cat_list);
}

static void info_dialog(FestDlg *d, GtkMessageType type, const char *text) {
    GtkWidget *dlg = gtk_message_dialog_new(GTK_WINDOW(d->win),
        GTK_DIALOG_MODAL, type, GTK_BUTTONS_OK, "%s", text);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

/* 把表单内容组装成规则 JSON */
static char *build_rule_json(FestDlg *d) {
    int cal_tib = gtk_combo_box_get_active(GTK_COMBO_BOX(d->f_cal)) == 1;
    int m_idx = gtk_combo_box_get_active(GTK_COMBO_BOX(d->f_month));
    int d_idx = gtk_combo_box_get_active(GTK_COMBO_BOX(d->f_day));
    int leap = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->f_leap));

    GString *rd = g_string_new("[");
    int first = 1;
    for (int i = 0; i < REMIND_N; i++) {
        if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->f_remind[i])))
            continue;
        if (!first) g_string_append_c(rd, ',');
        g_string_append_printf(rd, "%d", REMIND_CHOICES[i]);
        first = 0;
    }
    if (first) g_string_append_c(rd, '0');   /* 至少当天提醒 */
    g_string_append_c(rd, ']');

    /* 名称可能含引号/反斜杠/控制字符，必须按 JSON 规则转义后再拼接。
     * 注意不能用 g_strescape：它会把中文转成八进制 \346\265\213，
     * 那不是合法 JSON，会导致整条规则被 JSON.parse 拒绝。 */
    const char *raw = gtk_entry_get_text(GTK_ENTRY(d->f_name));
    char *esc = json_escape(raw ? raw : "");
    if (!esc) { g_string_free(rd, TRUE); return NULL; }

    /* 提醒时刻：校验 HH:MM，非法就退回 08:00 */
    const char *rt_raw = gtk_entry_get_text(GTK_ENTRY(d->f_remind_time));
    char rt[8] = "08:00";
    int rh = 0, rmi = 0;
    if (sscanf(rt_raw ? rt_raw : "", "%d:%d", &rh, &rmi) == 2 &&
        rh >= 0 && rh <= 23 && rmi >= 0 && rmi <= 59)
        snprintf(rt, sizeof(rt), "%02d:%02d", rh, rmi);

    const char *msg_raw = gtk_entry_get_text(GTK_ENTRY(d->f_remind_msg));
    char *msg_esc = json_escape(msg_raw ? msg_raw : "");
    if (!msg_esc) { free(esc); g_string_free(rd, TRUE); return NULL; }

    int repeat = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(d->f_repeat)) ? 1 : 0;
    int rmin_val = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(d->f_repeat_min));
    if (rmin_val < 1) rmin_val = 30;

    int mem = gtk_combo_box_get_active(GTK_COMBO_BOX(d->f_kind)) == 1;
    const char *type = mem ? "memorial" : "birthday";
    const char *icon = mem ? "memorial" : "birthday";

    char rule[2400];
    snprintf(rule, sizeof(rule),
        "{\"calendar\":\"%s\",\"month\":%d,\"day\":%d,\"leap\":%s,"
        "\"type\":\"%s\",\"icon\":\"%s\","
        "\"name\":\"%s\",\"remindDays\":%s,"
        "\"remindTime\":\"%s\",\"remindMsg\":\"%s\","
        "\"repeat\":%s,\"repeatMin\":%d}",
        cal_tib ? "tibetan" : "lunar",
        m_idx,                       /* 0 = 每月重复 */
        d_idx + 1,
        leap ? "true" : "false",
        type, icon,
        esc, rd->str,
        rt, msg_esc,
        repeat ? "true" : "false", rmin_val);
    free(msg_esc);
    free(esc);
    g_string_free(rd, TRUE);
    return g_strdup(rule);
}

static void on_save(GtkButton *b, gpointer data) {
    (void)b;
    FestDlg *d = (FestDlg *)data;

    const char *name = gtk_entry_get_text(GTK_ENTRY(d->f_name));
    if (!name || !*name) {
        info_dialog(d, GTK_MESSAGE_WARNING, "请填写节日名称。");
        gtk_widget_grab_focus(d->f_name);
        return;
    }

    char *rule = build_rule_json(d);
    if (!rule) {
        info_dialog(d, GTK_MESSAGE_ERROR, "内存不足，无法保存。");
        return;
    }
    char *err = d->editing_id[0]
        ? engine_custom_update(mainwin_engine(d->host), d->editing_id, rule)
        : engine_custom_add(mainwin_engine(d->host), rule);
    free(rule);

    if (err) {
        char msg[512];
        snprintf(msg, sizeof(msg), "保存失败：%s", err);
        free(err);
        info_dialog(d, GTK_MESSAGE_ERROR, msg);
        return;
    }

    form_reset(d);
    refresh_all_lists(d);
    notify_host(d);
}

static void on_delete(GtkButton *b, gpointer data) {
    (void)data;
    FestDlg *d = (FestDlg *)g_object_get_data(G_OBJECT(b), "dlg");
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "rid");
    if (!d || !id) return;

    GtkWidget *dlg = gtk_message_dialog_new(GTK_WINDOW(d->win),
        GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
        "确定删除这个自定义节日吗？");
    int r = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    if (r != GTK_RESPONSE_YES) return;

    char *err = engine_custom_remove(mainwin_engine(d->host), id);
    if (err) {
        g_printerr("[festdlg] 删除失败: %s\n", err);
        free(err);
    }
    if (strcmp(d->editing_id, id) == 0) form_reset(d);
    refresh_all_lists(d);
    notify_host(d);
}

static void on_edit(GtkButton *b, gpointer data) {
    (void)data;
    FestDlg *d = (FestDlg *)g_object_get_data(G_OBJECT(b), "dlg");
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "rid");
    if (!d || !id) return;

    char *js = engine_custom_list(mainwin_engine(d->host));
    Json *arr = json_parse(js, NULL, 0);
    free(js);
    for (int i = 0; i < json_len(arr); i++) {
        if (strcmp(json_get_str(json_at(arr, i), "id"), id) == 0) {
            form_load(d, json_at(arr, i));
            break;
        }
    }
    json_free(arr);
}

static void on_cancel_edit(GtkButton *b, gpointer data) {
    (void)b;
    form_reset((FestDlg *)data);
}

/* ---------- 导入导出 ---------- */

static void on_export(GtkButton *b, gpointer data) {
    (void)b;
    FestDlg *d = (FestDlg *)data;

    GtkWidget *fc = gtk_file_chooser_dialog_new("导出配置",
        GTK_WINDOW(d->win), GTK_FILE_CHOOSER_ACTION_SAVE,
        "取消", GTK_RESPONSE_CANCEL,
        "保存", GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc),
                                      "luntib-config.json");

    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, "JSON 配置 (*.json)");
    gtk_file_filter_add_pattern(ff, "*.json");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);

    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        char *js = engine_export_json(mainwin_engine(d->host));
        if (js && path) {
            GError *e = NULL;
            if (!g_file_set_contents(path, js, -1, &e)) {
                char msg[512];
                snprintf(msg, sizeof(msg), "写入失败：%s",
                         e ? e->message : "未知错误");
                if (e) g_error_free(e);
                gtk_widget_destroy(fc);
                info_dialog(d, GTK_MESSAGE_ERROR, msg);
                free(js);
                g_free(path);
                return;
            }
            char msg[1024];
            snprintf(msg, sizeof(msg), "已导出到：\n%s", path);
            gtk_widget_destroy(fc);
            info_dialog(d, GTK_MESSAGE_INFO, msg);
            free(js);
            g_free(path);
            return;
        }
        free(js);
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

static void on_import(GtkButton *b, gpointer data) {
    (void)b;
    FestDlg *d = (FestDlg *)data;

    GtkWidget *fc = gtk_file_chooser_dialog_new("导入配置",
        GTK_WINDOW(d->win), GTK_FILE_CHOOSER_ACTION_OPEN,
        "取消", GTK_RESPONSE_CANCEL,
        "打开", GTK_RESPONSE_ACCEPT, NULL);
    GtkFileFilter *ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, "JSON 配置 (*.json)");
    gtk_file_filter_add_pattern(ff, "*.json");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);

    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        char *text = NULL;
        if (path && g_file_get_contents(path, &text, NULL, NULL)) {
            char *err = engine_import_json(mainwin_engine(d->host), text);
            gtk_widget_destroy(fc);
            if (err) {
                char msg[512];
                snprintf(msg, sizeof(msg), "导入失败：%s", err);
                free(err);
                info_dialog(d, GTK_MESSAGE_ERROR, msg);
            } else {
                form_reset(d);
                refresh_all_lists(d);
                notify_host(d);
                info_dialog(d, GTK_MESSAGE_INFO, "导入成功。");
            }
            g_free(text);
            g_free(path);
            return;
        }
        g_free(text);
        g_free(path);
    }
    gtk_widget_destroy(fc);
}

/* ---------- 创建 ---------- */

static void apply_css(FestDlg *d, const Theme *t) {
    if (!d || !t) return;
    GdkScreen *scr = d->win ? gtk_widget_get_screen(d->win) : gdk_screen_get_default();
    if (d->css) {
        if (scr) gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(d->css));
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

void festdlg_refresh_theme(FestDlg *d, const char *id) {
    if (!d) return;
    const Theme *t = theme_by_id(id ? id : theme_saved_id());
    if (strcmp(d->theme, t->id) == 0 && d->css) return;
    apply_css(d, t);
}

/* 窗口关闭：只隐藏，下次复用 */
static gboolean on_win_delete(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e; (void)data;
    gtk_widget_hide(w);
    return TRUE;   /* 阻止默认销毁 */
}

FestDlg *festdlg_create(MainWin *host) {
    FestDlg *d = g_new0(FestDlg, 1);
    d->host = host;
    d->fest = feststyle_new(NULL);

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    d->win = win;
    /* 样式表挂到窗口所在的 screen 上，窗口存在后才能拿到 */
    apply_css(d, theme_by_id(theme_saved_id()));
    gtk_window_set_title(GTK_WINDOW(win), "节日管理");
    /* 默认别太高（原 760x540 会被表单最小高度顶成 740+ 的长条）；
     * 显式允许拖动缩放，并给出较小的最小尺寸，方便小屏使用。 */
    gtk_window_set_default_size(GTK_WINDOW(win), 720, 520);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    {
        GdkGeometry geo;
        memset(&geo, 0, sizeof(geo));
        geo.min_width = 480;
        geo.min_height = 340;
        gtk_window_set_geometry_hints(GTK_WINDOW(win), NULL, &geo,
                                      GDK_HINT_MIN_SIZE);
    }
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER_ON_PARENT);
    g_signal_connect(win, "delete-event", G_CALLBACK(on_win_delete), d);

    GtkWidget *parent = mainwin_widget(host);
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(parent));

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "fdroot");
    gtk_container_add(GTK_CONTAINER(win), root);

    GtkWidget *nb = gtk_notebook_new();
    d->nb = nb;
    gtk_box_pack_start(GTK_BOX(root), nb, TRUE, TRUE, 0);

    /* ===== 页1：自定义节日 ===== */
    GtkWidget *p1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(p1), 12);

    /* 左：列表 */
    GtkWidget *lcol = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    d->count_label = gtk_label_new("共 0 条");
    gtk_widget_set_name(d->count_label, "count");
    gtk_label_set_xalign(GTK_LABEL(d->count_label), 0.0);
    gtk_box_pack_start(GTK_BOX(lcol), d->count_label, FALSE, FALSE, 0);

    GtkWidget *lsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(lsw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *lbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_set_border_width(GTK_CONTAINER(lbox), 2);
    d->custom_list = lbox;
    gtk_container_add(GTK_CONTAINER(lsw), lbox);
    gtk_box_pack_start(GTK_BOX(lcol), lsw, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(p1), lcol, TRUE, TRUE, 0);

    /* 右：编辑表单（放进滚动窗，窗口缩小时表单可上下滚动，
     * 不再把整扇窗的最小高度顶到 740+） */
    GtkWidget *fp = gtk_box_new(GTK_ORIENTATION_VERTICAL, 7);
    gtk_widget_set_name(fp, "formpanel");
    GtkWidget *fsw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(fsw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(fsw), FALSE);
    gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(fsw), 300);
    gtk_container_add(GTK_CONTAINER(fsw), fp);
    gtk_widget_set_vexpand(fsw, TRUE);
    gtk_box_pack_start(GTK_BOX(p1), fsw, FALSE, TRUE, 0);

    d->form_title = gtk_label_new("新增节日");
    gtk_widget_set_name(d->form_title, "formtitle");
    gtk_label_set_xalign(GTK_LABEL(d->form_title), 0.0);
    gtk_box_pack_start(GTK_BOX(fp), d->form_title, FALSE, FALSE, 2);

    GtkWidget *nl = gtk_label_new("名称");
    gtk_label_set_xalign(GTK_LABEL(nl), 0.0);
    gtk_box_pack_start(GTK_BOX(fp), nl, FALSE, FALSE, 0);
    d->f_name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->f_name), "例如：家中长辈生日");
    gtk_entry_set_width_chars(GTK_ENTRY(d->f_name), 18);
    gtk_box_pack_start(GTK_BOX(fp), d->f_name, FALSE, FALSE, 0);

    /* 类型：生日 / 纪念日 —— 决定列表与月历上的小图标、配色与标记 */
    GtkWidget *kl = gtk_label_new("类型");
    gtk_label_set_xalign(GTK_LABEL(kl), 0.0);
    gtk_box_pack_start(GTK_BOX(fp), kl, FALSE, FALSE, 0);
    GtkWidget *krow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    d->f_kind = gtk_combo_box_text_new();
    gtk_widget_set_name(d->f_kind, "festkind");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->f_kind), "生日");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->f_kind), "纪念日");
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_kind), 0);
    gtk_widget_set_tooltip_text(d->f_kind,
        "生日用生日小图标（暖红），纪念日（忌日/受洗/皈依等）用纪念小图标（青蓝）");
    gtk_box_pack_start(GTK_BOX(krow), d->f_kind, FALSE, FALSE, 0);
    d->f_icon = gtk_image_new();
    gtk_widget_set_name(d->f_icon, "festicon");
    gtk_box_pack_start(GTK_BOX(krow), d->f_icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fp), krow, FALSE, FALSE, 0);

    /* 历法 / 月份 / 日期 三列并排：显著压缩表单高度，
     * 默认窗口 520 高即可基本显示全表单（窗口再小可滚动）。 */
    GtkWidget *dategrid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(dategrid), 8);
    gtk_grid_set_row_spacing(GTK_GRID(dategrid), 3);

    GtkWidget *cl = gtk_label_new("历法");
    gtk_label_set_xalign(GTK_LABEL(cl), 0.0);
    gtk_grid_attach(GTK_GRID(dategrid), cl, 0, 0, 1, 1);
    static const char *cals[] = {"农历", "藏历"};
    d->f_cal = gtk_combo_box_text_new();
    for (int i = 0; i < 2; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->f_cal), cals[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_cal), 0);
    gtk_widget_set_hexpand(d->f_cal, FALSE);
    g_signal_connect(d->f_cal, "changed", G_CALLBACK(on_cal_changed), d);
    gtk_grid_attach(GTK_GRID(dategrid), d->f_cal, 0, 1, 1, 1);

    /* 月份：第 0 项是"每月重复"，其后的 12 项文案随历法变化 */
    GtkWidget *ml = gtk_label_new("月份");
    gtk_label_set_xalign(GTK_LABEL(ml), 0.0);
    gtk_grid_attach(GTK_GRID(dategrid), ml, 1, 0, 1, 1);
    d->f_month = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->f_month), "每月重复");
    for (int i = 0; i < 12; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->f_month),
                                       LUNAR_MONTHS[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_month), 0);
    gtk_widget_set_hexpand(d->f_month, TRUE);
    gtk_grid_attach(GTK_GRID(dategrid), d->f_month, 1, 1, 1, 1);

    /* 日期 1-30 */
    GtkWidget *dl = gtk_label_new("日期");
    gtk_label_set_xalign(GTK_LABEL(dl), 0.0);
    gtk_grid_attach(GTK_GRID(dategrid), dl, 2, 0, 1, 1);
    static char daybuf[30][8];
    d->f_day = gtk_combo_box_text_new();
    for (int i = 0; i < 30; i++) {
        snprintf(daybuf[i], sizeof(daybuf[i]), "%d", i + 1);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->f_day), daybuf[i]);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_day), 0);
    gtk_widget_set_hexpand(d->f_day, FALSE);
    gtk_grid_attach(GTK_GRID(dategrid), d->f_day, 2, 1, 1, 1);

    gtk_box_pack_start(GTK_BOX(fp), dategrid, FALSE, FALSE, 0);

    d->f_leap = gtk_check_button_new_with_label("仅闰月");
    gtk_box_pack_start(GTK_BOX(fp), d->f_leap, FALSE, FALSE, 2);

    GtkWidget *rl = gtk_label_new("提前提醒");
    gtk_label_set_xalign(GTK_LABEL(rl), 0.0);
    gtk_box_pack_start(GTK_BOX(fp), rl, FALSE, FALSE, 0);
    GtkWidget *rbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    for (int i = 0; i < REMIND_N; i++) {
        char lb[16];
        if (REMIND_CHOICES[i] == 0) snprintf(lb, sizeof(lb), "当天");
        else snprintf(lb, sizeof(lb), "%d天", REMIND_CHOICES[i]);
        d->f_remind[i] = gtk_check_button_new_with_label(lb);
        gtk_box_pack_start(GTK_BOX(rbox), d->f_remind[i], FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(fp), rbox, FALSE, FALSE, 0);

    /* 提醒时刻 / 自定义语句 / 重复提醒：用 grid 两列紧凑排布 */
    GtkWidget *rg = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(rg), 8);
    gtk_grid_set_row_spacing(GTK_GRID(rg), 5);

    GtkWidget *lb = gtk_label_new("提醒时刻");
    gtk_label_set_xalign(GTK_LABEL(lb), 0.0);
    gtk_grid_attach(GTK_GRID(rg), lb, 0, 0, 1, 1);
    d->f_remind_time = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(d->f_remind_time), 8);
    gtk_entry_set_text(GTK_ENTRY(d->f_remind_time), "08:00");
    gtk_widget_set_tooltip_text(d->f_remind_time, "24 小时制，如 08:00、20:30");
    gtk_grid_attach(GTK_GRID(rg), d->f_remind_time, 1, 0, 1, 1);

    lb = gtk_label_new("提醒语句");
    gtk_label_set_xalign(GTK_LABEL(lb), 0.0);
    gtk_grid_attach(GTK_GRID(rg), lb, 0, 1, 1, 1);
    d->f_remind_msg = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(d->f_remind_msg), 18);
    gtk_widget_set_tooltip_text(d->f_remind_msg, "留空则用「今天是 XX 节」");
    gtk_grid_attach(GTK_GRID(rg), d->f_remind_msg, 1, 1, 1, 1);

    d->f_repeat = gtk_check_button_new_with_label("重复提醒");
    gtk_grid_attach(GTK_GRID(rg), d->f_repeat, 0, 2, 1, 1);
    /* 间隔标签与数字框放在同一列、同一行：label 占 col1，spin 占 col2 */
    lb = gtk_label_new("间隔(分)");
    gtk_label_set_xalign(GTK_LABEL(lb), 0.0);
    gtk_grid_attach(GTK_GRID(rg), lb, 1, 2, 1, 1);
    d->f_repeat_min = gtk_spin_button_new_with_range(5, 240, 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(d->f_repeat_min), 30);
    gtk_widget_set_tooltip_text(d->f_repeat_min, "每隔多少分钟再提醒一次");
    gtk_grid_attach(GTK_GRID(rg), d->f_repeat_min, 2, 2, 1, 1);

    gtk_box_pack_start(GTK_BOX(fp), rg, FALSE, FALSE, 4);

    /* 规则预览：随时显示接下来几次日期与下次提醒 */
    d->f_preview = gtk_label_new("预览不可用");
    gtk_widget_set_name(d->f_preview, "qpreview");
    gtk_label_set_xalign(GTK_LABEL(d->f_preview), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(d->f_preview), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(d->f_preview), 28);
    gtk_box_pack_start(GTK_BOX(fp), d->f_preview, FALSE, FALSE, 4);

    /* 预览提醒按钮：发一条和真实提醒相同的桌面通知，不保存配置 */
    GtkWidget *fprow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *fpb = gtk_button_new_with_label("预览提醒");
    gtk_widget_set_name(fpb, "mini");
    gtk_widget_set_tooltip_text(fpb,
        "按当前设置发一条桌面通知，看看实际提醒是什么样（不会保存）");
    g_signal_connect(fpb, "clicked", G_CALLBACK(on_form_preview_notify), d);
    gtk_box_pack_start(GTK_BOX(fprow), fpb, FALSE, FALSE, 0);
    d->f_preview_status = gtk_label_new("");
    gtk_widget_set_name(d->f_preview_status, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(d->f_preview_status), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(d->f_preview_status), TRUE);
    gtk_box_pack_start(GTK_BOX(fprow), d->f_preview_status, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(fp), fprow, FALSE, FALSE, 0);

    GtkWidget *bb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d->save_btn = gtk_button_new_with_label("保存");
    g_signal_connect(d->save_btn, "clicked", G_CALLBACK(on_save), d);
    gtk_box_pack_start(GTK_BOX(bb), d->save_btn, TRUE, TRUE, 0);
    d->cancel_btn = gtk_button_new_with_label("取消编辑");
    g_signal_connect(d->cancel_btn, "clicked", G_CALLBACK(on_cancel_edit), d);
    gtk_box_pack_start(GTK_BOX(bb), d->cancel_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fp), bb, FALSE, FALSE, 4);

    /* 任一字段变化都更新预览（批量填充时由 form_loading 抑制） */
    g_signal_connect(d->f_kind, "changed", G_CALLBACK(on_kind_changed), d);
    g_signal_connect(d->f_cal, "changed", G_CALLBACK(on_form_changed), d);
    g_signal_connect(d->f_month, "changed", G_CALLBACK(on_form_changed), d);
    g_signal_connect(d->f_day, "changed", G_CALLBACK(on_form_changed), d);
    g_signal_connect(d->f_leap, "toggled", G_CALLBACK(on_form_changed), d);
    for (int i = 0; i < REMIND_N; i++)
        g_signal_connect(d->f_remind[i], "toggled", G_CALLBACK(on_form_changed), d);
    g_signal_connect(d->f_remind_time, "changed", G_CALLBACK(on_form_changed), d);
    g_signal_connect(d->f_remind_msg, "changed", G_CALLBACK(on_form_changed), d);
    g_signal_connect(d->f_repeat, "toggled", G_CALLBACK(on_form_changed), d);
    g_signal_connect(d->f_repeat_min, "value-changed", G_CALLBACK(on_form_changed), d);

    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p1,
                             gtk_label_new("自定义节日"));

    /* ===== 页2：内置节日 ===== */
    GtkWidget *p2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *hint2 = gtk_label_new(
        "勾选表示启用；取消勾选后该节日不再出现在月历和提醒里。"
        "点「配置提醒…」可单独设置提前天数、时刻、语句与重复。");
    gtk_widget_set_name(hint2, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(hint2), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(hint2), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(hint2), 46);
    gtk_widget_set_margin_end(hint2, 12);
    gtk_widget_set_margin_start(hint2, 12);
    gtk_widget_set_margin_top(hint2, 10);
    gtk_box_pack_start(GTK_BOX(p2), hint2, FALSE, FALSE, 0);

    /* 搜索框：按名称/类别/日期/说明过滤内置节日分组列表 */
    d->b_search = gtk_search_entry_new();
    gtk_widget_set_name(d->b_search, "builtinsearch");
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->b_search),
        "搜索节日名称 / 类别 / 日期 / 说明…");
    gtk_widget_set_margin_start(d->b_search, 12);
    gtk_widget_set_margin_end(d->b_search, 12);
    gtk_widget_set_margin_top(d->b_search, 6);
    g_signal_connect(d->b_search, "changed",
                     G_CALLBACK(on_b_search_changed), d);
    gtk_box_pack_start(GTK_BOX(p2), d->b_search, FALSE, FALSE, 0);

    GtkWidget *sw2 = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *bl = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_container_set_border_width(GTK_CONTAINER(bl), 12);
    d->builtin_list = bl;
    gtk_container_add(GTK_CONTAINER(sw2), bl);
    gtk_box_pack_start(GTK_BOX(p2), sw2, TRUE, TRUE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p2,
                             gtk_label_new("内置节日"));

    /* ===== 页3：类别管理 ===== */
    GtkWidget *pcat = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *chint = gtk_label_new(
        "按类别集中管理字体、颜色、小图标、提醒与节日介绍；图标与对应文字同色，一眼对应。\n"
        "颜色留空 = 类别默认语义色（随主题变化）；提醒可逐项设置，也可按类别批量应用。");
    gtk_widget_set_name(chint, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(chint), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(chint), TRUE);
    gtk_widget_set_margin_start(chint, 12);
    gtk_widget_set_margin_end(chint, 12);
    gtk_widget_set_margin_top(chint, 10);
    gtk_widget_set_margin_bottom(chint, 6);
    gtk_box_pack_start(GTK_BOX(pcat), chint, FALSE, FALSE, 0);
    GtkWidget *csw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(csw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *clist = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_container_set_border_width(GTK_CONTAINER(clist), 12);
    d->cat_list = clist;
    gtk_container_add(GTK_CONTAINER(csw), clist);
    gtk_box_pack_start(GTK_BOX(pcat), csw, TRUE, TRUE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), pcat,
                             gtk_label_new("类别管理"));

    /* ===== 页4：配置 ===== */
    GtkWidget *p3 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(p3), 20);
    GtkWidget *hint = gtk_label_new(
        "导出的文件包含自定义节日、内置节日的启停状态及提醒配置，\n"
        "可在另一台机器导入，或作为备份。导入会覆盖当前的自定义节日。");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0);
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_widget_set_name(hint, "festdesc");
    gtk_box_pack_start(GTK_BOX(p3), hint, FALSE, FALSE, 0);

    GtkWidget *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *eb = gtk_button_new_with_label("导出配置…");
    g_signal_connect(eb, "clicked", G_CALLBACK(on_export), d);
    gtk_box_pack_start(GTK_BOX(hb), eb, FALSE, FALSE, 0);
    GtkWidget *ib = gtk_button_new_with_label("导入配置…");
    g_signal_connect(ib, "clicked", G_CALLBACK(on_import), d);
    gtk_box_pack_start(GTK_BOX(hb), ib, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(p3), hb, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p3, gtk_label_new("配置"));

    /* 底部关闭按钮 */
    GtkWidget *cb2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_top(cb2, 6);
    gtk_widget_set_margin_bottom(cb2, 10);
    gtk_widget_set_margin_end(cb2, 12);
    GtkWidget *closeb = gtk_button_new_with_label("关闭");
    gtk_widget_set_name(closeb, "mini");
    g_signal_connect_swapped(closeb, "clicked",
                             G_CALLBACK(gtk_widget_hide), win);
    gtk_box_pack_end(GTK_BOX(cb2), closeb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), cb2, FALSE, FALSE, 0);

    /* 列表内容留到首次 present 再填：构造时不需要算数据 */
    return d;
}

void festdlg_present(FestDlg *d) {
    if (!d) return;
    /* 每次打开都重新渲染，保证与磁盘/引擎状态一致 */
    festdlg_refresh_theme(d, NULL);
    form_reset(d);
    refresh_all_lists(d);
    gtk_widget_show_all(d->win);
    gtk_window_present(GTK_WINDOW(d->win));
}

void festdlg_set_owner_ptr(FestDlg *d, FestDlg **owner) {
    if (d) d->owner_ptr = owner;
}

void festdlg_destroy(FestDlg *d) {
    if (!d || d->destroying) return;
    d->destroying = TRUE;
    if (d->css) {
        GdkScreen *scr = d->win ? gtk_widget_get_screen(d->win) : gdk_screen_get_default();
        if (scr) gtk_style_context_remove_provider_for_screen(scr, GTK_STYLE_PROVIDER(d->css));
        g_object_unref(d->css);
        d->css = NULL;
    }
    if (d->win) gtk_widget_destroy(d->win);
    if (d->fest) { feststyle_free(d->fest); d->fest = NULL; }
    if (d->owner_ptr) *d->owner_ptr = NULL;
    g_free(d);
}
