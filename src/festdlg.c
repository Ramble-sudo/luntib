/* festdlg.c —— 节日管理对话框
 *
 * 三个分页：
 *   1. 自定义节日：左列表 + 右编辑表单（名称、历法、月、日、闰月、提醒天数）
 *   2. 内置节日：分农历/藏历两组，勾选启用或停用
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
#include <gtk/gtk.h>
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

    char editing_id[64];       /* 正在编辑的 id，空串表示新增 */

    FestDlg **owner_ptr;       /* 宿主保存本对象的字段地址，销毁时置 NULL */
    gboolean destroying;       /* 防止 destroy 重入 */
};

/* ---------- 小工具 ---------- */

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

static void form_reset(FestDlg *d) {
    d->editing_id[0] = 0;
    gtk_entry_set_text(GTK_ENTRY(d->f_name), "");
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
}

/* 从规则对象填表单 */
static void form_load(FestDlg *d, const Json *rule) {
    snprintf(d->editing_id, sizeof(d->editing_id), "%s", json_get_str(rule, "id"));
    gtk_entry_set_text(GTK_ENTRY(d->f_name), json_get_str(rule, "name"));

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
}

/* 历法切换时换掉月份下拉的文案 */
static void on_cal_changed(GtkComboBox *c, gpointer data) {
    FestDlg *d = (FestDlg *)data;
    int keep = gtk_combo_box_get_active(GTK_COMBO_BOX(d->f_month));
    int tib = gtk_combo_box_get_active(c) == 1;
    combo_set_items(d->f_month, tib ? TIB_MONTHS : LUNAR_MONTHS, 12);
    if (keep >= 0) gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_month), keep);
}

/* ---------- 列表渲染 ---------- */

static void notify_host(FestDlg *d) {
    if (d->host) mainwin_refresh(d->host);
}

static void on_edit(GtkButton *b, gpointer data);
static void on_delete(GtkButton *b, gpointer data);
static void on_builtin_toggle(GtkToggleButton *tb, gpointer data);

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

static void render_builtin_list(FestDlg *d) {
    mainwin_clear_box(d->builtin_list);

    char *js = engine_builtin_json(mainwin_engine(d->host));
    Json *arr = json_parse(js, NULL, 0);
    free(js);

    int n = json_len(arr);
    static const char *groups[] = {"lunar", "tibetan"};
    static const char *gnames[] = {"农历节日", "藏历节日"};

    for (int g = 0; g < 2; g++) {
        GtkWidget *gh = gtk_label_new(gnames[g]);
        gtk_widget_set_name(gh, "grouphead");
        gtk_label_set_xalign(GTK_LABEL(gh), 0.0);
        gtk_box_pack_start(GTK_BOX(d->builtin_list), gh, FALSE, FALSE, 8);

        int shown = 0;
        for (int i = 0; i < n; i++) {
            const Json *r = json_at(arr, i);
            if (strcmp(json_get_str(r, "calendar"), groups[g]) != 0) continue;
            shown++;

            GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_widget_set_name(row, "festrow");

            GtkWidget *cb = gtk_check_button_new();
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cb),
                                         !json_get_bool(r, "disabled"));
            g_object_set_data(G_OBJECT(cb), "dlg", d);
            g_object_set_data_full(G_OBJECT(cb), "bid",
                                   g_strdup(json_get_str(r, "id")), g_free);
            g_signal_connect(cb, "toggled", G_CALLBACK(on_builtin_toggle), NULL);
            gtk_box_pack_start(GTK_BOX(row), cb, FALSE, FALSE, 0);

            GtkWidget *nm = gtk_label_new(json_get_str(r, "name"));
            gtk_widget_set_name(nm, "festname");
            gtk_label_set_xalign(GTK_LABEL(nm), 0.0);
            gtk_box_pack_start(GTK_BOX(row), nm, TRUE, TRUE, 0);

            char when[96];
            if (json_get_bool(r, "everyMonth"))
                snprintf(when, sizeof(when), "每月%d日", json_get_int(r, "day"));
            else
                snprintf(when, sizeof(when), "%d月%d日",
                         json_get_int(r, "month"), json_get_int(r, "day"));
            GtkWidget *wl = gtk_label_new(when);
            gtk_widget_set_name(wl, "festdesc");
            gtk_box_pack_start(GTK_BOX(row), wl, FALSE, FALSE, 0);

            gtk_box_pack_start(GTK_BOX(d->builtin_list), row, FALSE, FALSE, 1);
        }
        if (!shown) {
            GtkWidget *l = gtk_label_new("（无）");
            gtk_widget_set_name(l, "empty");
            gtk_label_set_xalign(GTK_LABEL(l), 0.0);
            gtk_box_pack_start(GTK_BOX(d->builtin_list), l, FALSE, FALSE, 0);
        }
    }
    json_free(arr);
    gtk_widget_show_all(d->builtin_list);
}

static void refresh_all_lists(FestDlg *d) {
    render_custom_list(d);
    render_builtin_list(d);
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

/* ---------- 保存 / 编辑 / 删除 ---------- */

/* 弹出简单提示。模态会嵌套事件循环，故销毁放在返回后 */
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

    char rule[2400];
    snprintf(rule, sizeof(rule),
        "{\"calendar\":\"%s\",\"month\":%d,\"day\":%d,\"leap\":%s,"
        "\"name\":\"%s\",\"remindDays\":%s,"
        "\"remindTime\":\"%s\",\"remindMsg\":\"%s\","
        "\"repeat\":%s,\"repeatMin\":%d}",
        cal_tib ? "tibetan" : "lunar",
        m_idx,                       /* 0 = 每月重复 */
        d_idx + 1,
        leap ? "true" : "false",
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

static void apply_css(void) {
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,
        "#fdroot { background: #fbf8f2; }\n"
        "#fdroot label { font-family: 'Noto Serif CJK SC', serif; }\n"
        "#festname { font-size: 13px; color: #3a342c; font-weight: bold; }\n"
        "#festdesc { font-size: 11px; color: #9a8b76; }\n"
        "#grouphead { font-size: 11.5px; color: #a08d66; font-weight: bold;"
        "  letter-spacing: 1px; }\n"
        "#empty { color: #a89e8e; font-size: 12px; }\n"
        "#count { color: #9a8b76; font-size: 11px; }\n"
        "#festrow { padding: 1px 0; }\n"
        "button#mini { background: #fff; border: 1px solid #ddd0b8;"
        "  border-radius: 6px; box-shadow: none; padding: 2px 10px;"
        "  font-size: 11.5px; color: #6b5a44; min-height: 18px; }\n"
        "button#mini:hover { background: #fff8ee; border-color: #c9a86a; }\n"
        "button#mini_danger { background: #fff; border: 1px solid #e8cfc9;"
        "  border-radius: 6px; box-shadow: none; padding: 2px 10px;"
        "  font-size: 11.5px; color: #a63a2b; min-height: 18px; }\n"
        "button#mini_danger:hover { background: #fdf1ef; }\n"
        "#formpanel { background: #fffdf9; border: 1px solid #e8dfcf;"
        "  border-radius: 8px; padding: 14px; }\n"
        "#formpanel label { font-size: 11.5px; color: #8b8275; }\n"
        "#formtitle { font-size: 13px; color: #6b4a2a; font-weight: bold; }\n"
        "notebook tab { padding: 6px 18px; }\n"
        "scrollbar { background: transparent; }\n"
        "scrollbar slider { background: rgba(150,135,110,0.35);"
        "  border-radius: 3px; min-width: 5px; }\n", -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
}

static GtkWidget *labeled_combo(GtkWidget *box, const char *label,
                                const char **items, int n) {
    GtkWidget *l = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);

    GtkWidget *c = gtk_combo_box_text_new();
    for (int i = 0; i < n; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(c), items[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(c), 0);
    gtk_box_pack_start(GTK_BOX(box), c, FALSE, FALSE, 0);
    return c;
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

    apply_css();

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    d->win = win;
    gtk_window_set_title(GTK_WINDOW(win), "节日管理");
    gtk_window_set_default_size(GTK_WINDOW(win), 760, 540);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER_ON_PARENT);
    g_signal_connect(win, "delete-event", G_CALLBACK(on_win_delete), d);

    GtkWidget *parent = mainwin_widget(host);
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(parent));

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(root, "fdroot");
    gtk_container_add(GTK_CONTAINER(win), root);

    GtkWidget *nb = gtk_notebook_new();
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

    /* 右：编辑表单 */
    GtkWidget *fp = gtk_box_new(GTK_ORIENTATION_VERTICAL, 7);
    gtk_widget_set_name(fp, "formpanel");
    gtk_box_pack_start(GTK_BOX(p1), fp, FALSE, FALSE, 0);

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

    static const char *cals[] = {"农历", "藏历"};
    d->f_cal = labeled_combo(fp, "历法", cals, 2);
    g_signal_connect(d->f_cal, "changed", G_CALLBACK(on_cal_changed), d);

    /* 月份：第 0 项是"每月重复"，其后的 12 项文案随历法变化 */
    GtkWidget *ml = gtk_label_new("月份");
    gtk_label_set_xalign(GTK_LABEL(ml), 0.0);
    gtk_box_pack_start(GTK_BOX(fp), ml, FALSE, FALSE, 0);
    d->f_month = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->f_month), "每月重复");
    for (int i = 0; i < 12; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(d->f_month),
                                       LUNAR_MONTHS[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(d->f_month), 0);
    gtk_box_pack_start(GTK_BOX(fp), d->f_month, FALSE, FALSE, 0);

    /* 日期 1-30 */
    static char daybuf[30][8];
    static const char *dayitems[30];
    for (int i = 0; i < 30; i++) {
        snprintf(daybuf[i], sizeof(daybuf[i]), "%d", i + 1);
        dayitems[i] = daybuf[i];
    }
    d->f_day = labeled_combo(fp, "日期", dayitems, 30);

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

    GtkWidget *bb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d->save_btn = gtk_button_new_with_label("保存");
    g_signal_connect(d->save_btn, "clicked", G_CALLBACK(on_save), d);
    gtk_box_pack_start(GTK_BOX(bb), d->save_btn, TRUE, TRUE, 0);
    d->cancel_btn = gtk_button_new_with_label("取消编辑");
    g_signal_connect(d->cancel_btn, "clicked", G_CALLBACK(on_cancel_edit), d);
    gtk_box_pack_start(GTK_BOX(bb), d->cancel_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(fp), bb, FALSE, FALSE, 4);

    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p1,
                             gtk_label_new("自定义节日"));

    /* ===== 页2：内置节日 ===== */
    GtkWidget *p2 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *hint2 = gtk_label_new("勾选表示启用；取消勾选后该节日不再出现在月历和提醒里。");
    gtk_widget_set_name(hint2, "festdesc");
    gtk_label_set_xalign(GTK_LABEL(hint2), 0.0);
    gtk_widget_set_margin_start(hint2, 12);
    gtk_widget_set_margin_top(hint2, 10);
    gtk_box_pack_start(GTK_BOX(p2), hint2, FALSE, FALSE, 0);

    GtkWidget *sw2 = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *bl = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_container_set_border_width(GTK_CONTAINER(bl), 12);
    d->builtin_list = bl;
    gtk_container_add(GTK_CONTAINER(sw2), bl);
    gtk_box_pack_start(GTK_BOX(p2), sw2, TRUE, TRUE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), p2,
                             gtk_label_new("内置节日"));

    /* ===== 页3：配置 ===== */
    GtkWidget *p3 = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(p3), 20);
    GtkWidget *hint = gtk_label_new(
        "导出的文件包含自定义节日与内置节日的启停状态，\n"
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
    if (d->win) gtk_widget_destroy(d->win);
    if (d->owner_ptr) *d->owner_ptr = NULL;
    g_free(d);
}
