/* widget.h —— 桌面常驻挂件的对外接口 */
#ifndef LUNAR_WIDGET_H
#define LUNAR_WIDGET_H

#include "engine.h"
#include <gtk/gtk.h>

/* 双击/菜单“查看详情”时的回调 */
typedef void (*WidgetOpenPanelFn)(gpointer user_data);

/* 创建挂件窗口（未显示）。open_panel 可为 NULL。 */
GtkWidget *widget_create(Engine *engine, WidgetOpenPanelFn open_panel, gpointer userdata);

/* 重新取数刷新文字 */
void widget_refresh(GtkWidget *win);

/* 按记忆位置摆放；无记忆或坐标已失效时放到主显示器右上角。
 * 调用前窗口应已 show 并完成一次布局，才能拿到真实尺寸。 */
void widget_place(GtkWidget *win);

/* 清除位置记忆，下次启动回到默认位置 */
void widget_reset_position(void);

#endif /* LUNAR_WIDGET_H */
