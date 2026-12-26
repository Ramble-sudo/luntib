/* mainwin.h —— 主窗口（完整界面）
 *
 * 月历网格 + 当日详情 + 顶栏导航，是整个程序的对外主入口。
 * 挂件双击、托盘菜单、"打开主界面"都汇聚到这里。
 */
#ifndef LTC_MAINWIN_H
#define LTC_MAINWIN_H

#include "engine.h"
#include <gtk/gtk.h>

typedef struct MainWin MainWin;

/* 历法显示开关。与旧 Web 版的三个勾选框一一对应：关掉哪一项，
 * 月历格子里对应那行就消失，格子高度随之收紧。 */
typedef struct {
    int show_lunar;     /* 农历行 */
    int show_tibetan;   /* 藏历行 */
    int show_fest;      /* 节日行 */
    int show_bg;        /* 背景纹样 */
    int week_start;     /* 每周第一天：0=周日、1=周一、6=周六，默认 0 */
    char theme[24];     /* 配色主题 id */
    int bg_group;       /* 背景纹样组：0=自动轮换，1..3=指定组 */
    int bg_pick;        /* 组内固定第几张：-1=按日期轮换，0..7=手动指定 */
    char bg_custom[512];/* 自定义纹样图片路径，空=不用自定义 */
} MainWinView;

/* 创建主窗口（未显示）。engine 由调用方持有，生命周期需长于 MainWin。 */
MainWin *mainwin_create(Engine *engine);

void mainwin_destroy(MainWin *mw);

/* 显示主窗口并跳到今天。已显示过则只做 present（可重复调用）。 */
void mainwin_show(MainWin *mw);

/* 重新取数刷新（节日/配置变更后调用）。 */
void mainwin_refresh(MainWin *mw);

/* 样式/类别显示配置变更后调用：重载 feststyle CSS、图标缓存、详情栏与浮窗。 */
void mainwin_style_changed(MainWin *mw);

/* 跳转到某个月份（供外部定位）。 */
void mainwin_goto(MainWin *mw, int year, int month);

/* 取 GTK 窗口，供外部做父窗口或做尺寸测量。 */
GtkWidget *mainwin_widget(MainWin *mw);

/* 取引擎句柄（节日管理对话框需要）。 */
Engine *mainwin_engine(MainWin *mw);

/* 取资源目录（assets/ 所在路径，节日管理对话框读取生日/纪念日图标用）。 */
const char *mainwin_asset_dir(MainWin *mw);

/* 打开节日管理对话框。重复调用只会把已有对话框提到前面。 */
void mainwin_open_festivals(MainWin *mw);

/* 清空容器里的所有子控件（festdlg 复用，避免各写一份）。 */
void mainwin_clear_box(GtkWidget *box);

/* 读取当前显示设置（未设置过时给出默认：农历、藏历、节日、背景全开）。 */
void mainwin_get_view(MainWin *mw, MainWinView *out);

/* 应用显示设置并立即重绘（不重新取数，只重建格子与背景）。 */
void mainwin_set_view(MainWin *mw, const MainWinView *v);

/* 视图模式：月 / 周 / 日。切换只改主体区域，顶栏导航沿用。 */
typedef enum { MAINVIEW_MONTH = 0, MAINVIEW_WEEK = 1, MAINVIEW_DAY = 2 } MainViewMode;

/* 切换主视图模式（月/周/日）。 */
void mainwin_set_mode(MainWin *mw, MainViewMode mode);
MainViewMode mainwin_get_mode(MainWin *mw);

/* 显示/隐藏右侧详情栏。折叠后月历铺满窗口。 */
void mainwin_set_detail_visible(MainWin *mw, gboolean visible);
gboolean mainwin_get_detail_visible(MainWin *mw);

/* 打开统一「系统设置」对话框（多 TAB）。重复调用只置前。 */
void mainwin_open_settings(MainWin *mw);

/* 打开独立的「浮窗（挂件）配置」对话框。重复调用只置前。 */
void mainwin_open_widget_cfg(MainWin *mw);

/* 打开"关于"对话框。 */
void mainwin_open_about(MainWin *mw);

/* 打开「待办事项」管理对话框。ymd 指定日期（NULL/空=今天），
 * focus_new=TRUE 时打开后直接聚焦新建标题输入框。 */
void mainwin_open_todos(MainWin *mw, const char *ymd, gboolean focus_new);

/* 桌面通知回调（节日提醒预览用）。tray.c 在启动时注册；
 * 未注册时 mainwin_preview_notification 返回 FALSE 且不阻塞。 */
typedef void (*MainWinNotifyFn)(const char *title, const char *body, void *data);
void mainwin_set_notify_cb(MainWin *mw, MainWinNotifyFn fn, void *data);
gboolean mainwin_preview_notification(MainWin *mw, const char *title, const char *body);

/* ---- 背景纹样选择 ---- */
/* 选图形组：0=自动轮换，1..3=图案组一/二/三；切换后重置手动索引 */
void mainwin_set_bg_group(MainWin *mw, int group);
/* 在当前组内前后翻一张（delta=±1）；自动模式下会切到对应组并固定住 */
void mainwin_bg_step(MainWin *mw, int delta);
/* 用自定义图片作背景纹样；传 NULL/空串恢复内置纹样 */
gboolean mainwin_set_bg_custom(MainWin *mw, const char *path);
/* 取当前状态下指向的图片（供测试/外部检查） */
const char *mainwin_bg_custom(MainWin *mw);

#endif /* LTC_MAINWIN_H */
