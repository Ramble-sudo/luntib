/* widgetdlg.h —— 独立的「浮窗（挂件）配置」对话框
 *
 * 集中管理浮窗上各信息块的显示/隐藏、各组件独立的字体/字号/颜色，
 * 以及待办类型色与期限样式。组件样式留空即与主界面相同。
 */
#ifndef LUNTIB_WIDGETDLG_H
#define LUNTIB_WIDGETDLG_H

#include "mainwin.h"
#include <gtk/gtk.h>

typedef struct WidgetCfgDlg WidgetCfgDlg;

WidgetCfgDlg *widgetdlg_create(MainWin *mw, void (*changed_cb)(void *), void *cb_data);
void widgetdlg_set_owner_ptr(WidgetCfgDlg *d, WidgetCfgDlg **owner);
void widgetdlg_present(WidgetCfgDlg *d);
void widgetdlg_destroy(WidgetCfgDlg *d);
void widgetdlg_refresh_theme(WidgetCfgDlg *d, const char *id);
GtkWidget *widgetdlg_window(WidgetCfgDlg *d);

#endif /* LUNTIB_WIDGETDLG_H */
