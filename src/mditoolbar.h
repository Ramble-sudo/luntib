/* mditoolbar.h —— 待办详述 / 备忘录共用的 Markdown 编辑工具栏
 *
 * 只操作 GtkTextView 的纯文本 buffer：加粗、斜体、删除线、行内代码、
 * 标题、列表、引用、链接、分隔线，以及对应的键盘快捷键。
 * 存储格式（Markdown 纯字符串）与预览渲染都不变。
 */
#ifndef LUNTIB_MDITOOLBAR_H
#define LUNTIB_MDITOOLBAR_H

#include <gtk/gtk.h>

/* 创建可 pack 到编辑器上方的工具栏；view 须为已创建的 GtkTextView。
 * 快捷键绑定在 view 上，因此无论工具栏是否可见（例如仅预览模式）都不会误触。 */
GtkWidget *mdi_toolbar_new(GtkTextView *view);

/* 对 view 施加一种格式动作，供按钮与快捷键共用。
 * action: bold / italic / strike / code / h1 / list / quote / link / hr
 * 返回 TRUE 表示识别并执行了该动作。 */
gboolean mdi_toolbar_apply(GtkTextView *view, const char *action);

#endif /* LUNTIB_MDITOOLBAR_H */
