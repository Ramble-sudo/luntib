/* export.c —— 通用导出辅助实现 */
#include "export.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

char *export_date_stamp(void) {
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d", &tm);
    return g_strdup(buf);
}

char *export_choose_path(GtkWindow *parent, const char *title,
                         const char *default_name) {
    GtkWidget *fc = gtk_file_chooser_dialog_new(
        title ? title : "导出到文件", parent, GTK_FILE_CHOOSER_ACTION_SAVE,
        "取消", GTK_RESPONSE_CANCEL, "保存", GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    if (default_name) {
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), default_name);
        /* 默认落到用户主目录，避免初次弹出停在程序工作目录 */
        const char *home = g_get_home_dir();
        if (home) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), home);
    }
    static const struct { const char *name; const char *pat; } filters[] = {
        {"Markdown (*.md)", "*.md"},
        {"JSON (*.json)",   "*.json"},
        {"CSV (*.csv)",     "*.csv"},
        {"纯文本 (*.txt)",  "*.txt"},
    };
    for (guint i = 0; i < G_N_ELEMENTS(filters); i++) {
        GtkFileFilter *ff = gtk_file_filter_new();
        gtk_file_filter_set_name(ff, filters[i].name);
        gtk_file_filter_add_pattern(ff, filters[i].pat);
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    }
    GtkFileFilter *all = gtk_file_filter_new();
    gtk_file_filter_set_name(all, "所有文件");
    gtk_file_filter_add_pattern(all, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), all);

    char *path = NULL;
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT)
        path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    return path;
}

gboolean export_write_file(const char *path, const char *content,
                           GtkWidget *parent) {
    if (!path || !content) return FALSE;
    GError *err = NULL;
    if (!g_file_set_contents(path, content, -1, &err)) {
        GtkWidget *msg = gtk_message_dialog_new(
            parent && gtk_widget_get_toplevel(parent)
                ? GTK_WINDOW(gtk_widget_get_toplevel(parent)) : NULL,
            GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
            "导出失败：%s", err ? err->message : "无法写入文件");
        gtk_dialog_run(GTK_DIALOG(msg));
        gtk_widget_destroy(msg);
        g_clear_error(&err);
        return FALSE;
    }
    return TRUE;
}

char *export_csv_cell(const char *s) {
    if (!s) return g_strdup("");
    gboolean need = FALSE;
    for (const char *p = s; *p; p++) {
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') {
            need = TRUE;
            break;
        }
    }
    GString *out = g_string_new("");
    if (need) g_string_append_c(out, '"');
    for (const char *p = s; *p; p++) {
        if (*p == '"') g_string_append_c(out, '"');
        if (*p == '\r') continue;
        g_string_append_c(out, *p == '\n' ? ' ' : *p);
    }
    if (need) g_string_append_c(out, '"');
    return g_string_free(out, FALSE);
}

char *export_md_cell(const char *s) {
    if (!s) return g_strdup("");
    GString *out = g_string_new("");
    for (const char *p = s; *p; p++) {
        if (*p == '\r') continue;
        if (*p == '\n') { g_string_append_c(out, ' '); continue; }
        if (*p == '|') { g_string_append(out, "\\|"); continue; }
        g_string_append_c(out, *p);
    }
    return g_string_free(out, FALSE);
}
