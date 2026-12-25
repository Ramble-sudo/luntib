/* quotedlg.h —— 提示语管理对话框
 *
 * 图形化增删改「提示语」语料：左侧列出所有组（可勾选启用/停用，
 * 可新增、改名、删除整组），右侧列出该组的条目（可新增、编辑、删除），
 * 顶部可选更新频率（每日 / 每小时），底部有实时预览。
 */
#ifndef LUNTIB_QUOTEDLG_H
#define LUNTIB_QUOTEDLG_H

#include <gtk/gtk.h>
#include "quotes.h"

typedef struct QuoteDlg QuoteDlg;

/* 创建对话框（不显示）。q 由调用方持有，生命周期须长于 dlg。
 * changed_cb 在每次保存后触发（可为 NULL），供浮窗刷新提示语。 */
QuoteDlg *quotedlg_create(Quotes *q, void (*changed_cb)(void *), void *cb_data);

/* 点击「预览」时调用：把文字与当前样式送到浮窗展示。
 * cb 可为 NULL（此时点预览只更新状态文字）。 */
void quotedlg_set_preview_cb(QuoteDlg *d,
                             void (*cb)(const char *text, const QuotesStyle *style, void *data),
                             void *data);

/* 带作品/出处的预览回调（推荐）：让浮窗同时显示《作品》/—— 作者两行。
 * 设置后优先于 quotedlg_set_preview_cb 生效。 */
typedef void (*QuoteDlgPreviewCb2)(const char *text, const char *source,
                                   const char *author, const QuotesStyle *style,
                                   void *data);
void quotedlg_set_preview_cb2(QuoteDlg *d, QuoteDlgPreviewCb2 cb, void *data);

/* 显示并置前 */
void quotedlg_present(QuoteDlg *d);

/* 取内部 GTK 窗口（设为 transient-for 等用途） */
GtkWidget *quotedlg_window(QuoteDlg *d);

/* 销毁 */
void quotedlg_destroy(QuoteDlg *d);

/* 通知对话框「外部改了 quotes.json，重新载入模型」 */
void quotedlg_reload(QuoteDlg *d);

/* 切换配色主题后调用：重新生成对话框样式并替换旧 provider。
 * id 为 NULL 时按 view.json 里保存的主题（决定当前界面配色）。 */
void quotedlg_refresh_theme(QuoteDlg *d, const char *id);

#endif /* LUNTIB_QUOTEDLG_H */
