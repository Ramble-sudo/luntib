/* export.h —— 各管理界面的通用导出辅助
 *
 * 提示语管理、待办事项、备忘录共用的「选择保存路径 / 写文件 / 文本转义」，
 * 避免在三个对话框里重复一套 GtkFileChooserDialog 与错误处理。
 */
#ifndef LUNTIB_EXPORT_H
#define LUNTIB_EXPORT_H

#include <gtk/gtk.h>

/* 当天日期戳 "YYYY-MM-DD"，用于默认文件名（malloc，调用方 g_free） */
char *export_date_stamp(void);

/* 弹出「保存文件」对话框，返回用户选中的绝对路径（malloc，调用方 g_free）；
 * 用户取消返回 NULL。parent 可为 NULL，default_name 如 "luntib-quotes-2026-12-26.md"。 */
char *export_choose_path(GtkWindow *parent, const char *title,
                         const char *default_name);

/* 把 content 以 UTF-8 写入 path；失败时弹错误提示（parent 可为 NULL）。 */
gboolean export_write_file(const char *path, const char *content,
                           GtkWidget *parent);

/* CSV 单元格转义：含逗号/引号/换行时用双引号包裹并 doubling 引号。
 * 返回 malloc 字符串，调用方 g_free。 */
char *export_csv_cell(const char *s);

/* Markdown 表格单元格转义：换行压成空格、'|' 转成全角或反斜杠转义。
 * 返回 malloc 字符串，调用方 g_free。 */
char *export_md_cell(const char *s);

#endif /* LUNTIB_EXPORT_H */
