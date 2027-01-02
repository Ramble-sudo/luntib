/* widget.h —— 桌面常驻挂件的对外接口 */
#ifndef LUNAR_WIDGET_H
#define LUNAR_WIDGET_H

#include "engine.h"
#include <gtk/gtk.h>

/* 双击/菜单“查看详情”时的回调 */
typedef void (*WidgetOpenPanelFn)(gpointer user_data);

/* 右键菜单「关闭（退出程序）」的回调。程序基于 GtkApplication，
 * 需由此退出整个应用；未注册时回退 gtk_main_quit()。 */
typedef void (*WidgetQuitFn)(gpointer user_data);
void widget_set_quit_cb(WidgetQuitFn fn, gpointer data);

/* 浮窗显隐变化回调（用户主动隐藏 / 托盘恢复显示时触发），供托盘菜单同步勾选。 */
typedef void (*WidgetVisibilityFn)(gboolean visible, gpointer user_data);
void widget_set_visibility_cb(WidgetVisibilityFn fn, gpointer data);

/* 浮窗右键「浮窗配置…」的回调（由 tray 注册主窗的打开方法） */
void widget_set_open_cfg_cb(WidgetOpenPanelFn fn, gpointer data);

/* 用户主动隐藏浮窗（浮窗右键「隐藏浮窗」或托盘「显示桌面浮窗」取消勾选）。
 * 会区分于「切工作区导致的自动隐藏」，并通知显隐回调。 */
void widget_hide(GtkWidget *win);

/* 创建挂件窗口（未显示）。open_panel 可为 NULL。 */
GtkWidget *widget_create(Engine *engine, WidgetOpenPanelFn open_panel, gpointer userdata);

/* 重新取数刷新文字 */
void widget_refresh(GtkWidget *win);

/* 按记忆位置摆放；无记忆或坐标已失效时放到主显示器右上角。
 * 调用前窗口应已 show 并完成一次布局，才能拿到真实尺寸。 */
void widget_place(GtkWidget *win);

/* 显示挂件并恢复它应有的窗口状态（置顶 / 所有工作区 / 位置）。
 * 托盘菜单和启动流程都用它，避免 show_all 之后丢失 _NET_WM_STATE_ABOVE。 */
void widget_show(GtkWidget *win);

/* 让下一次 widget_show() 把浮窗紧贴指定 Panel 摆放，而不是回到记忆位置。
 * px/py/pw/ph 为 Panel 插件在屏幕上的矩形；side 指示 Panel 所在屏幕边缘：
 *   0=底部（浮窗贴其上方）、1=顶部（贴其下方）、2=左侧（贴其右侧）、3=右侧（贴其左侧）。
 * 供 XFCE Panel 插件通过 D-Bus 触发「在 Panel 旁打开浮窗」。 */
void widget_set_show_near(int px, int py, int pw, int ph, int side);

/* 切换「面板挂靠（自动隐藏）」/「桌面浮窗（常驻桌面）」模式。
 * 进入面板挂靠时冻结当前桌面浮窗的常驻位置；挂靠期间的贴靠弹出、收起都
 * 不再覆盖它；切回桌面浮窗时把常驻位置写回状态文件，保证 widget_show()
 * 恢复到切换前的位置而非面板贴靠位置或初始默认位置。 */
void widget_set_managed_mode(gboolean managed);

/* 单一真源模式切换：FALSE=桌面浮窗（常驻显示），TRUE=面板挂靠（隐藏，由 Panel 按需弹出）。
 * 统一写 panelview.json 的 click_action、冻结/恢复常驻位置、显隐浮窗并同步托盘勾选；
 * 顶栏、托盘、浮窗右键与 D-Bus PanelAttached 都走此入口，避免状态不同步。 */
void widget_set_panel_mode(gboolean panel_mode);

/* 清除位置记忆，下次启动回到默认位置 */
void widget_reset_position(void);

/* 在浮窗里临时预览一条提示语（提示语管理对话框「预览」用）。
 * 传 NULL 或空串则清掉预览、恢复按周期轮换。 */
void widget_preview_quote(GtkWidget *win, const char *text);
/* 预览时同时指定作品/出处与作者（由 widget_format_quote_meta 格式化到独立行） */
void widget_preview_quote_with_meta(GtkWidget *win, const char *text,
                                    const char *source, const char *author);
void widget_preview_quote_text_with_meta(const char *text, const char *source,
                                         const char *author);

/* 同上，作用于当前进程中最后一个创建的浮窗实例（主窗口那边调用方便）。 */
void widget_preview_quote_text(const char *text);

/* 刷新最后一个浮窗实例（清掉预览态、按周期重新取提示语）。 */
void widget_refresh_last(void);

/* 格式化提示语的出处/作者行：作品与作者各占一行，作者前加「——」。 */
gchar *widget_format_quote_meta(const char *source, const char *author);

/* 主窗切换主题时调用：所有浮窗同步换肤并重算类别色/图标色。
 * id 传 NULL 时读 view.json 里已保存的主题。 */
void widget_refresh_theme(const char *id);

/* 桌面通知回调的返回值：FALSE 表示通知没发出去（例如 libnotify 尚未
 * 初始化），调用方据此决定是否保留当天的提醒标记、稍后重试。
 * TRUE 表示已交给通知服务（即便守护进程不在，也算尽力送达）。 */
typedef gboolean (*WidgetNotifyFn)(const char *title, const char *body, void *data);

/* 注册桌面通知回调（tray 启动时调用；「昨日未完成待办」提醒用）。
 * 未注册时不弹通知，只更新浮窗界面。 */
void widget_set_notify_cb(GtkWidget *win, WidgetNotifyFn fn, void *data);

/* 打开最后一个浮窗实例的「待办事项」管理对话框（托盘菜单用）。
 * 无存活浮窗时返回 FALSE。 */
gboolean widget_open_todos_last(void);

/* 取当前存活的最后一个浮窗窗口（主窗「浮窗/Panel」控制按钮用），
 * 供判断显隐并调用 widget_show / widget_hide；无存活实例返回 NULL。 */
GtkWidget *widget_last_window(void);

/* 开机自启状态（~/.config/autostart/luntib.desktop）：
 * widget_autostart_enabled 对应条目是否存在；
 * widget_autostart_show_main 对应 Exec 是否带 --show（开机时是否显示主界面，
 * 默认 FALSE：仅驻留托盘/浮窗，不弹出主界面）。 */
gboolean widget_autostart_enabled(void);
gboolean widget_autostart_show_main(void);
void widget_autostart_set_enabled(gboolean on);
void widget_autostart_set_show_main(gboolean show);
/* 自启项存在时把 Exec 路径校正为当前运行的可执行文件（保留 --show 选择） */
void widget_autostart_sync_self(void);

#endif /* LUNAR_WIDGET_H */
