/* tododlg.h —— 「待办事项」管理对话框
 *
 * 针对某一天的待办做管理：左侧是选中日的待办清单（每行左侧复选框
 * 一键勾完成/取消，中间标题 + 概要，右侧 详情/编辑/删除），右侧是
 * 新建/编辑表单（标题、概要、详述多行 Markdown、日期），支持切换到
 * 任意日期。浮窗里的「＋ 添加」按钮也打开这个对话框并直接把光标放到
 * 标题输入框。
 *
 * 数据模型由调用方（MainWin 或浮窗）持有，对话框只读写它；
 * 每次改动通过 changed_cb 通知宿主刷新浮窗/日历。
 */
#ifndef LUNTIB_TODODLG_H
#define LUNTIB_TODODLG_H

#include <gtk/gtk.h>
#include "todo.h"
#include "engine.h"

typedef struct TodoDlg TodoDlg;

/* 创建对话框（不显示）。store 生命周期须长于对话框。 */
TodoDlg *tododlg_create(TodoStore *store,
                        void (*changed_cb)(void *), void *cb_data);

/* 显示并置前。ymd 为要显示的日期（NULL/空 = 今天）；focus_new=TRUE 时
 * 清空表单并把焦点放到「新建标题」输入框（浮窗「＋ 添加」用）。 */
void tododlg_present(TodoDlg *d, const char *ymd, gboolean focus_new);

GtkWidget *tododlg_window(TodoDlg *d);

/* 注入历法引擎（可选）：循环任务按农历/藏历判断区间时需要。
 * 须在 present 之前调用；engine 生命周期须长于对话框。 */
void tododlg_set_engine(TodoDlg *d, Engine *e);

/* 切换配色主题后调用：重新生成样式并替换旧 provider。 */
void tododlg_refresh_theme(TodoDlg *d, const char *id);

void tododlg_destroy(TodoDlg *d);

/* 独立的只读详情弹窗：把一条待办的标题、概要、详述（Markdown 渲染）
 * 完整展示出来，并可在此一键标记完成/取消完成。模态，parent 可为 NULL。
 * changed_cb 在完成状态变化后调用。 */
void todo_detail_dialog(TodoStore *store, const char *id, GtkWidget *parent,
                        void (*changed_cb)(void *), void *cb_data);

/* 把 Markdown 文本转成 Pango markup（供详情弹窗与测试使用）。
 * 返回 malloc 字符串，调用方 g_free。 */
char *tododlg_markdown_to_markup(const char *md);

#endif /* LUNTIB_TODODLG_H */
