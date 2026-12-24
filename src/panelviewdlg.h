/* panelviewdlg.h —— XFCE Panel 插件的图形化属性页
 *
 * 同一套控件供两处复用：
 *   · XFCE Panel 插件右键「属性…」（独立对话框）
 *   · 主程序「系统设置 → Panel 插件」页（内嵌）
 *
 * 所有改动即时写回 panelview.json，并触发 changed_cb，让调用方刷新显示。
 */
#ifndef LUNTIB_PANELVIEWDLG_H
#define LUNTIB_PANELVIEWDLG_H

#include <gtk/gtk.h>
#include "panelview.h"

/* 构造可嵌入任意窗口的属性控件（含「显示内容」「滚动与外观」两页）。
 * 调用方负责把返回的 widget 加入容器。 */
GtkWidget *panelviewdlg_build(PanelViewModel *pv,
                              void (*changed_cb)(void *), void *cb_data);

/* 弹出独立属性对话框；返回对话框 widget，销毁时由调用方清指针。 */
GtkWidget *panelviewdlg_show(GtkWindow *parent, PanelViewModel *pv,
                             void (*changed_cb)(void *), void *cb_data);

#endif /* LUNTIB_PANELVIEWDLG_H */
