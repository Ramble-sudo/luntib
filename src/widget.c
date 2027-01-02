/* widget.c —— 无边框常驻桌面浮窗
 * 贴在桌面一角的小横条，显示今日公历/农历/藏历与节日。
 * 纯 GTK3 实现，不依赖任何托盘协议，任何 Linux 桌面都能用。
 *
 * 交互：
 *   拖动      左键按住拖动（松手后位置记忆到配置文件）
 *   双击      打开详情面板
 *   右键      菜单（详情 / 重置位置 / 开机自启 / 退出）
 */
#include "widget.h"
#include "quotes.h"
#include "quotedlg.h"
#include "feststyle.h"
#include "iconstyle.h"
#include "widgetstyle.h"
#include "iconstyle.h"
#include "theme.h"
#include "jieqi.h"
#include "todoview.h"
#include "tododlg.h"
#include "memodlg.h"
#include "panelview.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <glib/gstdio.h>

struct WidgetCtx {
    Engine *engine;
    GtkWidget *window;
    GtkWidget *lab_solar;
    GtkWidget *lab_lunar;
    GtkWidget *lab_tibetan;
    GtkWidget *lab_fest;
    GtkWidget *fest_row;      /* 统一风格小图标 + 节日文字（第一行） */
    GtkWidget *fest_extra;    /* 其余今日节日：每行独立图标 + 文字 */
    GtkWidget *fest_icon;
    GtkWidget *sep;
    GtkWidget *lab_quote;     /* 每日/每小时提示语正文 */
    GtkWidget *lab_quote_meta;/* 作品/标题/典籍与作者（居中） */
    GtkWidget *quote_sep;
    GtkWidget *quote_box;     /* 提示语正文 + 出处块 */
    GtkWidget *block[WIDGET_ORDER_COUNT]; /* 可排序的 6 个顶层模块 */
    char order_sig[64];       /* 上次应用的模块次序签名 */
    GtkWidget *inner_box;     /* 内容容器，用于计算贴合内容的自然高度 */
    gboolean auto_height;     /* 内容变化时自动贴合高度，避免下方空白累积 */
    guint fit_idle;           /* 布局后按实际 allocation 二次校准高度的 idle */
    int fit_pass;             /* 连续校准轮次上限，防止抖动 */
    gboolean fit_save;        /* 校准收敛后是否把尺寸写入 widget.pos */
    int quote_width;          /* 提示语标签当前最小宽度（随浮窗宽度同步） */
    Quotes *quotes;           /* 提示语系统 */
    void *quote_dlg;          /* 提示语管理对话框 QuoteDlg*（懒创建） */
    GtkCssProvider *quote_css;/* 动态提示语样式（字体/字号/斜体） */
    char *quote_css_text;     /* 上次生成的 CSS，变化时才换 provider */
    QuotesStyle quote_style;  /* 上次应用过的提示语样式，未变则跳过重建 */
    gboolean quote_style_set;
    FestStyleModel *fest;     /* 节日字体/颜色配置（与设置对话框共享文件） */
    JieqiModel *jieqi;        /* 二十四节气显示/提醒/颜色配置 */
    GtkWidget *jieqi_row;     /* 节气行（图标 + 名称） */
    GtkWidget *lab_jieqi;     /* 节气名称标签 */
    GtkWidget *jieqi_img;     /* 统一风格节气图标（颜色随类别设置） */
    GtkCssProvider *fest_css; /* 动态类别样式（字体/字号/颜色） */
    char *fest_css_text;      /* 上次生成的类别 CSS，变化时才换 provider */
    GtkCssProvider *fest_lab_css; /* 浮窗节日文字的类别颜色（+5，跟内置节日设置一致） */
    char *fest_lab_css_text;
    WidgetStyleModel *wstyle; /* 浮窗组件独立样式（默认继承主界面） */
    GtkCssProvider *wstyle_css;
    char *wstyle_css_text;
    GtkCssProvider *theme_css;/* 浮窗主题样式（随主窗换肤） */
    char *theme_css_text;
    char theme_id[24];
    guint quote_timer;        /* 按提示语周期安排刷新的定时器 */
    long quote_period;        /* 上次安排定时器时的周期（秒） */
    gint64 quote_slot;        /* 上次刷新时所在的时段槽位号 */
    WidgetOpenPanelFn open_panel;
    gpointer open_panel_data;
    gint press_root_x;
    gint press_root_y;
    gint press_win_x;
    gint press_win_y;
    gboolean dragging;
    gboolean moved;
    gboolean resizing;        /* 正在拖边缘改尺寸 */
    gint resize_edge;         /* 拖的是哪条边：1=左 2=右 4=上 8=下（可组合） */
    gint resize_win_x, resize_win_y, resize_w, resize_h;
    gint resize_new_x, resize_new_y, resize_new_w, resize_new_h;
    gint resize_root_x, resize_root_y;
    gboolean keep_above;      /* 始终置顶状态（GTK3 无 getter，自己记） */
    gboolean sticky;          /* 所有工作区显示状态 */
    gint home_desktop;        /* 启动时所在桌面；-1 = 不支持多桌面 */
    gboolean user_hidden;     /* 用户主动隐藏（右键菜单 / 托盘取消勾选） */
    gboolean desktop_hidden;  /* 因切离 home_desktop 而自动隐藏 */
    guint above_timer;        /* 置顶守护定时器（见 above_guard_tick） */
    gint64 above_raise_us;    /* 上一次守护 raise 的单调时间，防抖用 */
    char *preview_text;       /* 非 NULL 时用它在浮窗临时预览提示语 */
    char *preview_meta;       /* 预览提示语的《作品》/—— 作者行 */
    gint drag_new_x, drag_new_y; /* 拖动过程中（含吸附）的目标位置 */

    /* ---- 每日待办 ---- */
    TodoStore *todos;         /* 待办数据（与主窗口对话框共享文件） */
    TodoViewModel *tv;        /* 显示配置（类型颜色/期限样式/信息开关） */
    GtkWidget *todo_section;  /* 待办整块（标题行 + 列表） */
    GtkWidget *todo_sep;      /* 待办前的分隔线 */
    GtkWidget *todo_count;    /* "完成 1/2" 计数 */
    GtkWidget *todo_box;      /* 待办行容器 */
    void *todo_dlg;           /* 待办管理对话框 TodoDlg*（懒创建） */
    guint todo_idle;          /* 延迟刷新（避免在按钮回调里销毁自己） */
    char todo_sig[128];       /* 上次渲染的今日待办签名，未变则不重建 */
    char overdue_notified[16];/* 已发过「昨日未完成」桌面提醒的日期 */

    /* ---- 浮窗「待办事项 / 备忘录」互斥切换卡片 ---- */
    MemoStore *memos;         /* 备忘录数据（共用 memos.json） */
    GtkWidget *card_swap;     /* 行首圆形「⇄」交换图标按钮：点击在待办/备忘录间切换 */
    GtkWidget *card_title;    /* 卡片标题按钮：点击同样切换 */
    GtkWidget *card_add;      /* ＋添加 / ＋记一条 */
    GtkWidget *memo_section;  /* 备忘录组件容器 */
    GtkWidget *memo_box;      /* 备忘录条目列表 */
    char memo_sig[128];       /* 上次渲染的备忘录签名 */
    char todo_cnt[32];        /* 待办卡片计数文案 */
    char memo_cnt[32];        /* 备忘录卡片计数文案 */
    int card_mode;            /* 0=待办事项 1=备忘录 */
    WidgetNotifyFn notify_cb; /* NULL = 未注册（测试/离屏渲染不弹通知） */
    void *notify_data;
};

/* 浮窗尺寸约束：下限保证内容可读，上限防止拖出屏幕 */
#define WIDGET_MIN_W 140
#define WIDGET_MIN_H 60
#define WIDGET_MAX_W 720          /* 兼容旧默认上限；自动宽度实际用配置上下限 */
#define WIDGET_MAX_SAVED_W 8000   /* 人工拖拽可超过 720，仅防异常值 */
#define WIDGET_MAX_H 480

/* 拖动靠近工作区边缘多少像素内自动吸附 */
#define WIDGET_SNAP 24

/* ---------- 配置读写（位置 + 尺寸记忆） ----------
 * widget.pos 文件格式兼容旧版：
 *   旧版   "x,y"
 *   新版   "x,y,w,h"（第三、四个字段为窗口尺寸）
 * 读的时候按字段个数识别，旧文件仍可正常读取。 */

static gchar *state_path(void) {
    gchar *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    gchar *path = g_build_filename(dir, "widget.pos", NULL);
    g_free(dir);
    return path;
}

/* 「面板挂靠（自动隐藏）」模式与桌面浮窗常驻位置：
 * 面板挂靠期间的贴靠弹出/收起是临时状态，绝不能覆盖用户原先在桌面上的
 * 常驻位置；切回桌面浮窗时用它把常驻位置写回 state_path()，再 widget_show()
 * 就能恢复到切换前的位置，而不是初始默认位置或贴着面板的位置。 */
static gboolean g_managed_mode = FALSE;
static gboolean g_desktop_pos_valid = FALSE;
static gint g_desktop_pos_x = 0, g_desktop_pos_y = 0;
static gint g_desktop_pos_w = 0, g_desktop_pos_h = 0;

static gboolean point_on_any_monitor(gint x, gint y) {
    GdkDisplay *disp = gdk_display_get_default();
    int n = disp ? gdk_display_get_n_monitors(disp) : 0;
    for (int i = 0; i < n; i++) {
        GdkRectangle geo;
        gdk_monitor_get_geometry(gdk_display_get_monitor(disp, i), &geo);
        /* 窗口左上角必须落在某块屏内，且留一小块可见区域 */
        if (x + 60 > geo.x && x < geo.x + geo.width &&
            y + 40 > geo.y && y < geo.y + geo.height)
            return TRUE;
    }
    return FALSE;
}

/* 读位置记忆；坐标必须落在某块显示器内，否则视为无效。
 * w/h 可为 NULL；不带尺寸字段的旧文件不会改它们。 */
static gboolean load_position(gint *x, gint *y, gint *w, gint *h) {
    gchar *path = state_path();
    gchar *data = NULL;
    gboolean ok = FALSE;
    if (g_file_get_contents(path, &data, NULL, NULL)) {
        gint tx = 0, ty = 0, tw = 0, th = 0;
        int n = sscanf(data, "%d,%d,%d,%d", &tx, &ty, &tw, &th);
        if (n >= 2 && point_on_any_monitor(tx, ty)) {
            *x = tx;
            *y = ty;
            if (w && h) {
                if (n >= 4 && tw >= WIDGET_MIN_W && th >= WIDGET_MIN_H) {
                    if (tw > WIDGET_MAX_SAVED_W) tw = WIDGET_MAX_SAVED_W;
                    if (th > WIDGET_MAX_H) th = WIDGET_MAX_H;
                    *w = tw;
                    *h = th;
                }
            }
            ok = TRUE;
        }
        g_free(data);
    }
    g_free(path);
    return ok;
}

/* 第 5 字段为可选「自动贴合高度」，第 6 字段为可选「所有工作区显示」；
 * 两个标志都关时仍写旧版 4 字段，老配置文件与位置/尺寸解析完全兼容。 */
static void save_state(gint x, gint y, gint w, gint h,
                       gboolean auto_height, gboolean sticky) {
    gchar *path = state_path();
    gchar *dir = g_path_get_dirname(path);
    g_mkdir_with_parents(dir, 0700);
    gchar *data;
    if (w > 0 && h > 0) {
        if (auto_height || sticky)
            data = g_strdup_printf("%d,%d,%d,%d,%d,%d\n",
                                   x, y, w, h, auto_height ? 1 : 0, sticky ? 1 : 0);
        else
            data = g_strdup_printf("%d,%d,%d,%d\n", x, y, w, h);
    } else {
        data = g_strdup_printf("%d,%d\n", x, y);
    }
    g_file_set_contents(path, data, -1, NULL);
    g_free(data);
    g_free(dir);
    g_free(path);
}

static void load_flags(gboolean *auto_height, gboolean *sticky) {
    if (auto_height) *auto_height = FALSE;
    if (sticky) *sticky = FALSE;
    gchar *path = state_path();
    gchar *data = NULL;
    if (g_file_get_contents(path, &data, NULL, NULL)) {
        gint x = 0, y = 0, w = 0, h = 0, a = 0, s = 0;
        int n = sscanf(data, "%d,%d,%d,%d,%d,%d", &x, &y, &w, &h, &a, &s);
        if (n >= 5 && auto_height) *auto_height = (a == 1);
        if (n >= 6 && sticky) *sticky = (s == 1);
        g_free(data);
    }
    g_free(path);
}

/* 读取已记住的尺寸；没有或非法返回 FALSE */
static gboolean load_size(gint *w, gint *h) {
    gint x = 0, y = 0, tw = 0, th = 0;
    gchar *path = state_path();
    gchar *data = NULL;
    gboolean ok = FALSE;
    if (g_file_get_contents(path, &data, NULL, NULL)) {
        int n = sscanf(data, "%d,%d,%d,%d", &x, &y, &tw, &th);
        if (n >= 4 && tw >= WIDGET_MIN_W && th >= WIDGET_MIN_H) {
            if (tw > WIDGET_MAX_SAVED_W) tw = WIDGET_MAX_SAVED_W;
            if (th > WIDGET_MAX_H) th = WIDGET_MAX_H;
            *w = tw;
            *h = th;
            ok = TRUE;
        }
        g_free(data);
    }
    g_free(path);
    return ok;
}

void widget_reset_position(void) {
    gchar *path = state_path();
    g_unlink(path);
    g_free(path);
    g_desktop_pos_valid = FALSE;
}

/* 按当前尺寸把窗口夹进显示器可见区域，避免改大/改小后跑出屏幕 */
static void clamp_to_monitors(gint *x, gint *y, gint w, gint h) {
    GdkDisplay *disp = gdk_display_get_default();
    int n = disp ? gdk_display_get_n_monitors(disp) : 0;
    for (int i = 0; i < n; i++) {
        GdkRectangle geo;
        gdk_monitor_get_geometry(gdk_display_get_monitor(disp, i), &geo);
        if (*x + w > geo.x && *x < geo.x + geo.width &&
            *y + h > geo.y && *y < geo.y + geo.height) {
            if (*x + w > geo.x + geo.width) *x = geo.x + geo.width - w;
            if (*y + h > geo.y + geo.height) *y = geo.y + geo.height - h;
            if (*x < geo.x) *x = geo.x;
            if (*y < geo.y) *y = geo.y;
            return;
        }
    }
}

/* 拖动靠近显示器工作区（去掉面板后的区域）的某条边时吸附过去。
 * 用工作区而不是物理屏幕边界，挂件才不会吸到任务栏下面去。 */
static void snap_to_monitor(GtkWidget *win, gint *x, gint *y) {
    gint w = 0, h = 0;
    gtk_window_get_size(GTK_WINDOW(win), &w, &h);
    GdkDisplay *disp = gdk_display_get_default();
    if (!disp || w <= 1 || h <= 1) return;
    GdkMonitor *mon = gdk_display_get_monitor_at_point(disp, *x + w / 2, *y + h / 2);
    if (!mon) return;
    GdkRectangle wa;
    gdk_monitor_get_workarea(mon, &wa);
    if (wa.width <= 0 || wa.height <= 0) gdk_monitor_get_geometry(mon, &wa);
    if (wa.width <= 0 || wa.height <= 0) return;
    if (ABS(*x - wa.x) <= WIDGET_SNAP) *x = wa.x;
    else if (ABS((*x + w) - (wa.x + wa.width)) <= WIDGET_SNAP) *x = wa.x + wa.width - w;
    if (ABS(*y - wa.y) <= WIDGET_SNAP) *y = wa.y;
    else if (ABS((*y + h) - (wa.y + wa.height)) <= WIDGET_SNAP) *y = wa.y + wa.height - h;
    /* 吸附后仍夹在工作区内，避免窗口比工作区还大时越界 */
    if (*x < wa.x) *x = wa.x;
    if (*y < wa.y) *y = wa.y;
    if (*x + w > wa.x + wa.width) *x = wa.x + wa.width - w;
    if (*y + h > wa.y + wa.height) *y = wa.y + wa.height - h;
}

/* 取窗口中心所在显示器的工作区；失败返回 FALSE */
static gboolean window_workarea(GtkWidget *win, gint x, gint y, gint w, gint h,
                                GdkRectangle *wa) {
    (void)win;
    GdkDisplay *disp = gdk_display_get_default();
    if (!disp || w <= 1 || h <= 1) return FALSE;
    GdkMonitor *mon = gdk_display_get_monitor_at_point(disp, x + w / 2, y + h / 2);
    if (!mon) mon = gdk_display_get_primary_monitor(disp);
    if (!mon) mon = gdk_display_get_monitor(disp, 0);
    if (!mon) return FALSE;
    gdk_monitor_get_workarea(mon, wa);
    if (wa->width <= 0 || wa->height <= 0) gdk_monitor_get_geometry(mon, wa);
    return wa->width > 0 && wa->height > 0;
}

/* 自动贴合宽/高改变时保持工作区边缘吸附关系：
 *   · 窗口右边吸住工作区右边缘 → 固定右边，宽度增减都向左伸展/收缩
 *   · 窗口左边吸住工作区左边缘 → 固定左边，宽度增减都向右伸展/收缩
 *   · 窗口下边吸住工作区下边缘（挂靠底部面板）→ 固定下边，高度增减都向上
 *   · 窗口上边吸住工作区上边缘（顶部面板）→ 固定上边，高度增减都向下
 *   · 上下都未吸附 → 顶边不变向下伸展/收缩，但不超出可见工作区（超出时上移贴住底边）
 * new_w / new_h 超过工作区宽高时夹到工作区尺寸，避免把窗口推到屏幕外。
 * 返回新位置到 out_x/out_y（可为 NULL）。 */
static void resize_window_anchored(GtkWidget *win, gint new_w, gint new_h,
                                   gint *out_x, gint *out_y) {
    gint x = 0, y = 0, w = 0, h = 0;
    gtk_window_get_position(GTK_WINDOW(win), &x, &y);
    gtk_window_get_size(GTK_WINDOW(win), &w, &h);
    if (w <= 1) w = gtk_widget_get_allocated_width(win);
    if (h <= 1) h = gtk_widget_get_allocated_height(win);
    gint nx = x, ny = y;
    if (new_w <= 0) new_w = w;
    if (new_h <= 0) new_h = h;
    GdkRectangle wa;
    gboolean has_wa = window_workarea(win, x, y, w, h, &wa);
    if (has_wa) {
        gint right = wa.x + wa.width;
        gint bottom = wa.y + wa.height;
        if (new_w > wa.width) new_w = wa.width;
        if (new_h > wa.height) new_h = wa.height;
        gboolean snap_left = ABS(x - wa.x) <= WIDGET_SNAP;
        gboolean snap_right = ABS((x + w) - right) <= WIDGET_SNAP;
        gboolean snap_top = ABS(y - wa.y) <= WIDGET_SNAP;
        gboolean snap_bottom = ABS((y + h) - bottom) <= WIDGET_SNAP;
        if (new_w != w) {
            if (snap_right && !snap_left) {
                nx = right - new_w;
                if (nx < wa.x) nx = wa.x;
            } else if (snap_left && !snap_right) {
                nx = wa.x;
            } else if (!snap_left && !snap_right) {
                if (nx + new_w > right) nx = right - new_w;
                if (nx < wa.x) nx = wa.x;
            }
        }
        if (new_h != h) {
            if (snap_bottom && !snap_top) {
                /* 下边挂靠底部面板：固定下边，向上扩展/收缩 */
                ny = bottom - new_h;
                if (ny < wa.y) ny = wa.y;
            } else if (snap_top && !snap_bottom) {
                /* 上边吸附顶部面板：固定上边，向下扩展/收缩 */
                ny = wa.y;
            } else {
                /* 上下都未吸附（或都吸附）：顶边不变向下伸缩，但不超出可见范围 */
                if (ny + new_h > bottom) ny = bottom - new_h;
                if (ny < wa.y) ny = wa.y;
            }
        }
    }
    if (nx != x || ny != y) gtk_window_move(GTK_WINDOW(win), nx, ny);
    gtk_window_resize(GTK_WINDOW(win), new_w, new_h);
    if (out_x) *out_x = nx;
    if (out_y) *out_y = ny;
}

/* 应用已记住的尺寸（没有就不动），并重新夹取位置 */
static void apply_saved_size(GtkWidget *win) {
    gint w = 0, h = 0;
    if (!load_size(&w, &h)) return;
    gtk_window_resize(GTK_WINDOW(win), w, h);
}

/* 按给定期望宽度递归测量一棵控件树所需的真实高度。
 *
 * GTK3 的竖向 GtkBox 属于 WIDTH_FOR_HEIGHT 请求模式：直接对 inner_box 调
 * gtk_widget_get_preferred_height_for_width 时，GTK 会忽略传入宽度，改按
 * 子控件的最小宽度（提示语 GtkLabel 的 width_chars≈22，仅约 132px）折行，
 * 把多行藏文/长诗词虚撑出几十像素。于是 fit_window_height 算出的目标虚高，
 * 浮窗底部留下大块空白，且内容变短时也缩不回去。
 *
 * 这里显式把宽度沿容器一路下传到真正会折行的叶子（GtkLabel），竖向累加、
 * 横向取最大，并按 CSS padding / margin / box spacing 补齐，得到与真实宽度
 * 一致的内容高度。叶子 preferred height 已含自身 CSS padding，不重复累加。 */
static gint measure_height_for_width(GtkWidget *w, gint width) {
    if (!w || !gtk_widget_get_visible(w)) return 0;
    if (width < 1) width = 1;
    gint mt = gtk_widget_get_margin_top(w);
    gint mb = gtk_widget_get_margin_bottom(w);

    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    GtkBorder pad = {0, 0, 0, 0};
    if (sc)
        gtk_style_context_get_padding(sc, gtk_style_context_get_state(sc), &pad);

    if (GTK_IS_BOX(w)) {
        gint avail = MAX(1, width - pad.left - pad.right);
        gint sp = gtk_box_get_spacing(GTK_BOX(w));
        gboolean vert = gtk_orientable_get_orientation(GTK_ORIENTABLE(w)) ==
                        GTK_ORIENTATION_VERTICAL;
        gint sum = 0, maxc = 0, n = 0;
        GList *ch = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList *l = ch; l; l = l->next) {
            GtkWidget *c = GTK_WIDGET(l->data);
            if (!gtk_widget_get_visible(c)) continue;
            /* gtk_box_pack_start/end 的 padding 会加在子控件上下两侧各一次，
             * 漏算它会导致自动贴合高度每次少 4px/处，提示语下方留白或末行被裁。 */
            guint cp = 0;
            gtk_box_query_child_packing(GTK_BOX(w), c, NULL, NULL, &cp, NULL);
            gint cw = MAX(1, avail - (gint)cp * 2);
            gint h = measure_height_for_width(c, cw);
            if (vert) {
                if (n++) sum += sp;
                sum += (gint)cp * 2 + h;
            } else {
                if (h > maxc) maxc = h;
                n++;
            }
        }
        g_list_free(ch);
        return (vert ? sum : maxc) + pad.top + pad.bottom + mt + mb;
    }

    gint mn = 0, na = 0;
    gint cw = width;
    if (GTK_IS_LABEL(w)) {
        /* GtkLabel 设了 width_chars，容器比它更窄时 GTK 仍按自身最小宽度
         * 折行/分配；测量宽度低于该下界会虚算行数，提示语下方留白。 */
        gint mw = 0, nw = 0;
        gtk_widget_get_preferred_width(w, &mw, &nw);
        if (mw > cw) cw = mw;
    }
    gtk_widget_get_preferred_height_for_width(w, cw, &mn, &na);
    return MAX(mn, na) + mt + mb;
}

/* 把提示语标签的最小宽度同步到浮窗当前可用宽度（边框+藏红条 6px，
 * #inner 左右内边距 10+13=23px）。GtkLabel 的 height-for-width 折行宽度
 * 由此与真实分配宽度一致，不再按最窄宽度虚撑最小高度（留白）或漏算行数（裁切）。 */
static void sync_quote_width(struct WidgetCtx *ctx, gint win_w) {
    if (!ctx || !ctx->lab_quote || win_w < 1) return;
    gint avail = win_w - 29;
    if (avail < 40) avail = 40;
    if (ctx->quote_width == avail) return;
    ctx->quote_width = avail;
    gtk_widget_set_size_request(ctx->lab_quote, avail, -1);
    if (ctx->lab_quote_meta)
        gtk_widget_set_size_request(ctx->lab_quote_meta, avail, -1);
}

/* 按当前内容求浮窗自然高度：宽度沿用当前窗口宽度，外加边框与阴影余量。
 * 内容（提示语行数、待办条数、节日提醒）变少时用它收缩窗口，避免下方空白累积。 */
static gint natural_height(GtkWidget *win) {
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    gint w = 0, h = 0;
    gtk_window_get_size(GTK_WINDOW(win), &w, &h);
    if (w <= 1) w = 208;
    /* 优先按已同步的提示语标签宽度反推浮窗目标宽度：gtk_window_resize 是
     * 异步的，直接读窗口尺寸可能还是旧宽度，导致自动宽度模式下折行高度算错。 */
    if (ctx && ctx->quote_width > 0) w = ctx->quote_width + 29;
    gint content_w = w - 6;   /* 左右边框 2px + 左侧藏红条 3px + 1px 余量 */
    if (content_w < 100) content_w = 100;
    gint target = 2;          /* 上下边框共 2px（多留余量会在提示语下方撑出空白） */
    if (ctx && ctx->inner_box)
        target += measure_height_for_width(ctx->inner_box, content_w);
    if (target < WIDGET_MIN_H) target = WIDGET_MIN_H;
    if (target > WIDGET_MAX_H) target = WIDGET_MAX_H;
    return target;
}

/* 布局完成后按「最后可见子块的实际 allocation 底部」校准窗口高度。
 * GTK3 的 GtkLabel 在 height-for-width 下按最小/自然宽度折行，与真实分配
 * 宽度常不一致（藏文、多行诗词尤其明显），纯靠尺寸估算仍可能在提示语下方
 * 留十几像素空白或裁掉末行。这里以实际布局结果为准收敛，最多 4 轮防抖。 */
static gboolean fit_idle_cb(gpointer data);

static void schedule_fit_idle(struct WidgetCtx *ctx, gboolean save) {
    if (!ctx || !ctx->window) return;
    if (save) ctx->fit_save = TRUE;
    if (!ctx->fit_idle)
        ctx->fit_idle = g_idle_add(fit_idle_cb, ctx->window);
}

static gboolean fit_idle_cb(gpointer data) {
    GtkWidget *win = GTK_WIDGET(data);
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (!ctx) return G_SOURCE_REMOVE;
    ctx->fit_idle = 0;
    if (!ctx->auto_height || !ctx->inner_box ||
        !gtk_widget_get_visible(win) || !gtk_widget_get_realized(win)) {
        ctx->fit_pass = 0; ctx->fit_save = FALSE;
        return G_SOURCE_REMOVE;
    }
    GtkAllocation ia, wa;
    gtk_widget_get_allocation(ctx->inner_box, &ia);
    gtk_widget_get_allocation(win, &wa);
    if (wa.height <= 1) return G_SOURCE_REMOVE;
    GtkStyleContext *sc = gtk_widget_get_style_context(ctx->inner_box);
    GtkBorder pad = {0};
    if (sc) gtk_style_context_get_padding(sc, gtk_style_context_get_state(sc), &pad);
    gint bottom = ia.y;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(ctx->inner_box));
    for (GList *l = ch; l; l = l->next) {
        GtkWidget *c = GTK_WIDGET(l->data);
        if (!gtk_widget_get_visible(c)) continue;
        GtkAllocation a;
        gtk_widget_get_allocation(c, &a);
        if (a.y + a.height > bottom) bottom = a.y + a.height;
    }
    g_list_free(ch);
    gint extra = wa.height - (ia.y + ia.height);
    if (extra < 0) extra = 2;
    gint target = (bottom - ia.y) + pad.bottom + extra;
    if (target < WIDGET_MIN_H) target = WIDGET_MIN_H;
    if (target > WIDGET_MAX_H) target = WIDGET_MAX_H;
    if (ABS(target - wa.height) > 1 && ctx->fit_pass < 4) {
        int pass = ++ctx->fit_pass;
        /* 布局收敛阶段同样按吸附关系调整高度（底部挂靠向上伸缩等） */
        resize_window_anchored(win, wa.width, target, NULL, NULL);
        schedule_fit_idle(ctx, FALSE);
        ctx->fit_pass = pass;
        return G_SOURCE_REMOVE;
    }
    ctx->fit_pass = 0;
    if (ctx->fit_save) {
        gint x = 0, y = 0;
        gtk_window_get_position(GTK_WINDOW(win), &x, &y);
        save_state(x, y, wa.width, wa.height, ctx->auto_height, ctx->sticky);
    }
    ctx->fit_save = FALSE;
    return G_SOURCE_REMOVE;
}

static gint natural_width(GtkWidget *win);

static void fit_window_height(GtkWidget *win, gboolean save) {
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (!ctx) return;
    gint w = 0, h = 0, x = 0, y = 0;
    gtk_window_get_size(GTK_WINDOW(win), &w, &h);
    gtk_window_get_position(GTK_WINDOW(win), &x, &y);
    gint cur_w = w;
    /* 自动宽度模式：高度贴合必须按当前提示语的目标宽度算折行，否则仍用
     * 上一轮的旧宽度，藏文/长诗词会算出虚高或裁掉末行。 */
    if (ctx->wstyle && widgetstyle_width_mode(ctx->wstyle) == WIDGET_WIDTH_AUTO) {
        gint aw = natural_width(win);
        if (aw > 0) w = aw;
    }
    sync_quote_width(ctx, w);
    gint target = natural_height(win);
    if (w != cur_w || target != h) {
        /* 高度贴合同样遵循吸附侧：底部挂靠向上伸缩、顶部吸附向下伸缩、
         * 都未吸附默认向下伸缩且不超出工作区可见范围。 */
        resize_window_anchored(win, w, target, &x, &y);
    }
    if (ctx->auto_height && gtk_widget_get_realized(win)) {
        if (!ctx->fit_idle) ctx->fit_pass = 0;
        schedule_fit_idle(ctx, save);
    } else if (save) {
        save_state(x, y, w, target, ctx->auto_height, ctx->sticky);
    }
}

/* 自动宽度模式下，按当前提示语正文与出处行的最长自然行宽求浮窗目标宽度：
 * 正文/出处行取不折行的自然宽度，加左右内边距与边框（29+6=35px），并保证
 * 不小于其它信息（公历/农历/藏历/节日/待办）所需的最小宽度。
 * 固定宽度模式（widgetstyle.json width_mode=fixed）不参与，宽度完全由用户
 * 拖拽决定并写入 widget.pos，重启后仍保持该宽度。 */
static gint natural_width(GtkWidget *win) {
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (!ctx || !ctx->inner_box) return 0;
    gint qw = 0;
    if (ctx->lab_quote && gtk_widget_get_visible(ctx->lab_quote)) {
        /* 临时解除最小宽度锁，取得当前提示语不折行的自然行宽 */
        gtk_widget_set_size_request(ctx->lab_quote, -1, -1);
        gint mn = 0, na = 0;
        gtk_widget_get_preferred_width(ctx->lab_quote, &mn, &na);
        qw = MAX(mn, na);
        if (ctx->lab_quote_meta && gtk_widget_get_visible(ctx->lab_quote_meta)) {
            gtk_widget_set_size_request(ctx->lab_quote_meta, -1, -1);
            gtk_widget_get_preferred_width(ctx->lab_quote_meta, &mn, &na);
            qw = MAX(qw, MAX(mn, na));
        }
    }
    gint base_mn = 0, base_na = 0;
    gtk_widget_get_preferred_width(ctx->inner_box, &base_mn, &base_na);
    gint target = MAX(qw + 35, base_mn + 6);
    /* 自动贴合宽度受 widgetstyle.json 的 width_min / width_max 约束 */
    gint wmin = widgetstyle_width_min(ctx->wstyle);
    gint wmax = widgetstyle_width_max(ctx->wstyle);
    if (wmin < 80) wmin = 80;
    if (wmax < wmin) wmax = wmin;
    if (wmax > WIDGET_MAX_SAVED_W) wmax = WIDGET_MAX_SAVED_W;
    if (target < wmin) target = wmin;
    if (target > wmax) target = wmax;
    /* 让后续 sync_quote_width 必定按新宽度重设标签最小宽度 */
    ctx->quote_width = -1;
    return target;
}

/* 自动贴合提示语宽度：宽度随当前提示语变化，高度随后按新宽度贴合。
 * 固定宽度模式下直接返回，绝不改动用户拖拽出的宽度。 */
static void fit_window_width(GtkWidget *win, gboolean save) {
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (!ctx || !ctx->wstyle ||
        widgetstyle_width_mode(ctx->wstyle) != WIDGET_WIDTH_AUTO) return;
    gint tw = natural_width(win);
    gint w = 0, h = 0, x = 0, y = 0;
    gtk_window_get_size(GTK_WINDOW(win), &w, &h);
    gtk_window_get_position(GTK_WINDOW(win), &x, &y);
    gint new_w = tw > 0 ? tw : w;
    gint new_h = h > 1 ? h : WIDGET_MIN_H;
    if (tw > 0 && tw != w)
        resize_window_anchored(win, new_w, new_h, &x, &y);
    if (ctx->auto_height) {
        fit_window_height(win, save);
    } else if (save) {
        sync_quote_width(ctx, new_w);
        save_state(x, y, new_w, new_h, FALSE, ctx->sticky);
    }
}

void widget_place(GtkWidget *win) {
    gint x = 0, y = 0;
    if (load_position(&x, &y, NULL, NULL)) {
        gint w = 0, h = 0;
        gtk_window_get_size(GTK_WINDOW(win), &w, &h);
        if (w <= 1 || h <= 1) { w = 210; h = 100; }
        clamp_to_monitors(&x, &y, w, h);
        gtk_window_move(GTK_WINDOW(win), x, y);
        return;
    }
    GdkDisplay *disp = gdk_display_get_default();
    if (!disp) return;
    GdkMonitor *mon = gdk_display_get_primary_monitor(disp);
    if (!mon) mon = gdk_display_get_monitor(disp, 0);
    if (!mon) return;
    GdkRectangle geo;
    gdk_monitor_get_geometry(mon, &geo);
    /* 定位置时取实际尺寸，宽度过大时收进屏幕内 */
    gint ww = 210, wh = 100;
    gtk_window_get_size(GTK_WINDOW(win), &ww, &wh);
    if (ww <= 1 || wh <= 1) { ww = 210; wh = 100; }
    if (ww > geo.width - 40) ww = geo.width - 40;
    gtk_window_move(GTK_WINDOW(win), geo.x + geo.width - ww - 28, geo.y + 52);
}

/* ---------- 多工作区（sticky）实际生效控制 ----------
 * 浮窗用 override-redirect 防止被其他窗口盖住闪烁，但 override-redirect
 * 窗口游离于 WM 管理之外，天然出现在所有工作区，gtk_window_stick/unstick
 * 对它不起实际作用。这里按 EWMH 的 _NET_CURRENT_DESKTOP 跟踪当前桌面：
 * 未勾选「所有工作区显示」时，切离 home_desktop 就自动隐藏，切回来再恢复；
 * 勾选后则始终显示。 */
/* 用 GDK 读 root 窗口上的 EWMH CARDINAL 属性；无 WM / Wayland 下返回 -1 */
static gint x11_root_cardinal(const char *name) {
    GdkDisplay *disp = gdk_display_get_default();
    if (!disp) return -1;
    GdkScreen *scr = gdk_display_get_default_screen(disp);
    if (!scr) return -1;
    GdkWindow *root = gdk_screen_get_root_window(scr);
    GdkAtom atom = gdk_atom_intern(name, FALSE);
    GdkAtom type = GDK_NONE;
    gint fmt = 0;
    gint n = 0;
    guchar *data = NULL;
    if (!gdk_property_get(root, atom, gdk_atom_intern("CARDINAL", FALSE),
                          0, 1, FALSE, &type, &fmt, &n, &data) || !data)
        return -1;
    gint val = (fmt == 32 && n >= 1) ? (gint)((guint32 *)data)[0] : -1;
    g_free(data);
    return val;
}

static void apply_desktop_visibility(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->window || ctx->user_hidden) return;
    gint cur = x11_root_cardinal("_NET_CURRENT_DESKTOP");
    gint ndesk = x11_root_cardinal("_NET_NUMBER_OF_DESKTOPS");
    gboolean should_show = TRUE;
    if (!ctx->sticky && cur >= 0 && ctx->home_desktop >= 0 &&
        ndesk > 1 && cur != ctx->home_desktop)
        should_show = FALSE;
    if (should_show && ctx->desktop_hidden) {
        ctx->desktop_hidden = FALSE;
        gtk_widget_show(ctx->window);
        gtk_window_set_keep_above(GTK_WINDOW(ctx->window), ctx->keep_above);
    } else if (!should_show && !ctx->desktop_hidden) {
        ctx->desktop_hidden = TRUE;
        gtk_widget_hide(ctx->window);
    }
}

/* ---------- 置顶守护 ----------
 * 只设 gtk_window_set_keep_above(TRUE)（即 _NET_WM_STATE_ABOVE）在部分窗口
 * 管理器（实测 Xfwm4 4.20）并不够：当另一个窗口被激活/切到前台时，WM 会把
 * 该窗口抬到 ABOVE 窗口之上，虽然我们窗口的 _NET_WM_STATE 里 ABOVE 仍在。
 * 这里每隔一小段时间查一次堆叠顺序：只要本窗口上面还有普通窗口遮挡，
 * 就重新 raise 一次，把挂件压回最上层。
 * 挂件自己的菜单/对话框允许盖在它上面，避免挡住交互。 */

/* 读取窗口的 _NET_WM_PID（无该属性时返回 0） */
static gulong window_pid(GdkWindow *w) {
    GdkAtom prop = gdk_atom_intern("_NET_WM_PID", FALSE);
    GdkAtom type = GDK_NONE;
    gint fmt = 0, len = 0;
    guchar *data = NULL;
    gulong pid = 0;
    if (gdk_property_get(w, prop, GDK_NONE, 0, 64, FALSE,
                         &type, &fmt, &len, &data) && data) {
        if (fmt == 32 && len >= 4) pid = (gulong)((guint32 *)data)[0];
        g_free(data);
    }
    return pid;
}

/* 统计堆叠中位于本窗口之上、且确实会挡住挂件的其他可见窗口数。
 * 面板（DOCK）、桌面（DESKTOP）、拖拽层以及本程序自己的窗口
 * （主界面、提示语管理、节日管理、菜单）都不算。 */
static gint count_windows_above(GdkWindow *top, GdkWindow *self_gw) {
    GdkScreen *scr = gdk_window_get_screen(self_gw);
    if (!scr) return 0;
    GdkWindow *self_tl = gdk_window_get_toplevel(self_gw);
    GdkRectangle self_rect;
    gdk_window_get_frame_extents(self_tl, &self_rect);
    if (self_rect.width <= 0 || self_rect.height <= 0) return 0;
    GList *stack = gdk_screen_get_window_stack(scr);
    gulong my_pid = (gulong)getpid();
    gint above = 0;
    gboolean seen = FALSE;
    for (GList *l = stack; l; l = l->next) {
        GdkWindow *w = (GdkWindow *)l->data;
        if (w == top || w == self_tl) { seen = TRUE; continue; }
        if (!seen) continue;                 /* 只数排在本窗口之后的（更靠上） */
        if (!gdk_window_is_viewable(w)) continue;
        GdkWindowTypeHint hint = gdk_window_get_type_hint(w);
        if (hint == GDK_WINDOW_TYPE_HINT_DOCK ||
            hint == GDK_WINDOW_TYPE_HINT_DESKTOP ||
            hint == GDK_WINDOW_TYPE_HINT_DND ||
            hint == GDK_WINDOW_TYPE_HINT_NOTIFICATION)
            continue;                        /* 面板/桌面/拖拽层/通知不算遮挡 */
        if (hint == GDK_WINDOW_TYPE_HINT_MENU ||
            hint == GDK_WINDOW_TYPE_HINT_DROPDOWN_MENU ||
            hint == GDK_WINDOW_TYPE_HINT_POPUP_MENU ||
            hint == GDK_WINDOW_TYPE_HINT_TOOLTIP)
            continue;                        /* 菜单/提示这类临时浮层不算遮挡 */
        /* 只统计真正与挂件矩形相交的窗口。以前只看堆叠顺序，
         * 屏幕另一角弹一条通知也会被当成遮挡，导致每 500ms 反复
         * raise 挂件 —— 表现为点击其他窗口时挂件闪烁。 */
        GdkRectangle r;
        gdk_window_get_frame_extents(w, &r);
        if (r.width <= 0 || r.height <= 0) continue;
        if (!gdk_rectangle_intersect(&self_rect, &r, NULL)) continue;
        gulong pid = window_pid(w);
        if (pid && pid == my_pid) continue;  /* 本程序自己的窗口 */
        above++;
    }
    g_list_free(stack);
    return above;
}

/* 定时器：keep_above 时确保挂件回到最上层 */
static gboolean above_guard_tick(gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->window) return G_SOURCE_REMOVE;
    apply_desktop_visibility(ctx);
    if (!ctx->keep_above || !gtk_widget_get_visible(ctx->window)) return G_SOURCE_CONTINUE;
    GdkWindow *gw = gtk_widget_get_window(ctx->window);
    if (!gw) return G_SOURCE_CONTINUE;
    GdkWindow *top = gdk_window_get_toplevel(gw);
    if (!top) return G_SOURCE_CONTINUE;
    if (count_windows_above(top, gw) > 0) {
        /* 防抖：如果窗口管理器不配合，也不每秒反复抬升刷屏 */
        gint64 now = g_get_monotonic_time();
        if (now - ctx->above_raise_us > 1200 * 1000) {
            ctx->above_raise_us = now;
            gdk_window_raise(gw);
        }
    }
    return G_SOURCE_CONTINUE;
}

/* 窗口状态变化时兜底：某些 WM 会悄悄清掉 ABOVE 状态，丢了就补回来 */
static gboolean on_window_state(GtkWidget *w, GdkEventWindowState *e, gpointer data) {
    (void)w;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->window || !e) return FALSE;
    if (!(e->changed_mask & GDK_WINDOW_STATE_ABOVE)) return FALSE;
    if (ctx->keep_above && !(e->new_window_state & GDK_WINDOW_STATE_ABOVE))
        gtk_window_set_keep_above(GTK_WINDOW(ctx->window), TRUE);
    return FALSE;
}

/* realize 时把浮窗设为 override-redirect：完全脱离窗口管理器的堆叠管理。
 * 这样其它窗口（即使同样带 _NET_WM_STATE_ABOVE）被点击/raise 时也盖不到它，
 * 从根本上消除“下方窗口被点击→浮窗被盖→守护再抬回”造成的闪烁。
 * 必须在窗口 map 之前设置，故挂在 realize 信号上。 */
static void on_widget_realize(GtkWidget *w, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    GdkWindow *gw = gtk_widget_get_window(w);
    if (gw && ctx)
        gdk_window_set_override_redirect(gw, ctx->keep_above ? TRUE : FALSE);
}

/* 窗口真正 map 时再补发一次置顶/粘滞请求。
 * 某些窗口管理器会忽略窗口 realize 之前设置的 _NET_WM_STATE_ABOVE，
 * 等窗口出现（map-event）后再发才能稳定生效。 */
static void update_resize_cursor(GtkWidget *win, gint edge);
static gboolean on_widget_map(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)e;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->window) return FALSE;
    if (ctx->keep_above)
        gtk_window_set_keep_above(GTK_WINDOW(ctx->window), TRUE);
    if (ctx->sticky)
        gtk_window_stick(GTK_WINDOW(ctx->window));
    /* 贴边提示：窗口 map 后光标默认箭头即可 */
    update_resize_cursor(ctx->window, 0);
    return FALSE;
}

/* 窗口被外部改尺寸（WM 或 gtk_window_resize）时刷新边缘光标提示 */
static gboolean on_configure(GtkWidget *w, GdkEventConfigure *e, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !w) return FALSE;
    sync_quote_width(ctx, e ? e->width : 210);
    if (!ctx->resizing) update_resize_cursor(w, 0);
    return FALSE;
}

/* 显隐变化回调（tray.c 用它同步「显示桌面浮窗」勾选状态） */
static WidgetVisibilityFn g_vis_cb = NULL;
static gpointer g_vis_data = NULL;

void widget_set_visibility_cb(WidgetVisibilityFn fn, gpointer data) {
    g_vis_cb = fn;
    g_vis_data = data;
}

/* 浮窗右键「浮窗配置…」回调 */
static WidgetOpenPanelFn g_open_cfg_cb = NULL;
static gpointer g_open_cfg_data = NULL;

void widget_set_open_cfg_cb(WidgetOpenPanelFn fn, gpointer data) {
    g_open_cfg_cb = fn;
    g_open_cfg_data = data;
}

void widget_hide(GtkWidget *win) {
    struct WidgetCtx *ctx = win ? g_object_get_data(G_OBJECT(win), "ctx") : NULL;
    if (!ctx) return;
    /* 记住隐藏前的即时位置与尺寸，供下次 widget_show() 恢复；
     * 但「面板挂靠」模式下的隐藏是按需收起，须保留桌面浮窗的常驻位置。 */
    if (!g_managed_mode &&
        gtk_widget_get_realized(ctx->window) &&
        gtk_widget_get_visible(ctx->window)) {
        gint x = 0, y = 0, w = 0, h = 0;
        gtk_window_get_position(GTK_WINDOW(ctx->window), &x, &y);
        gtk_window_get_size(GTK_WINDOW(ctx->window), &w, &h);
        if (w > 1 && h > 1)
            save_state(x, y, w, h, ctx->auto_height, ctx->sticky);
    }
    ctx->user_hidden = TRUE;
    ctx->desktop_hidden = FALSE;
    gtk_widget_hide(ctx->window);
    if (g_vis_cb) g_vis_cb(FALSE, g_vis_data);
}

/* 紧贴 Panel 摆放（由 widget_set_show_near 设置，下一次 widget_show 消费一次） */
typedef struct {
    gboolean active;
    gint px, py, pw, ph, side;
} NearPanelReq;
static NearPanelReq g_near_req = { FALSE, 0, 0, 0, 0, 0 };

void widget_set_show_near(int px, int py, int pw, int ph, int side) {
    g_near_req.active = TRUE;
    g_near_req.px = px;
    g_near_req.py = py;
    g_near_req.pw = pw;
    g_near_req.ph = ph;
    g_near_req.side = side;
}

static void place_near_panel(GtkWidget *win, const NearPanelReq *r) {
    gint ww = 0, wh = 0;
    gtk_window_get_size(GTK_WINDOW(win), &ww, &wh);
    if (ww <= 1 || wh <= 1) { ww = 210; wh = 100; }
    gint x = 0, y = 0;
    /* 水平方向右对齐 Panel 插件，视觉上像从插件下方/上方展开 */
    gint hx = r->px + r->pw - ww;
    switch (r->side) {
    case 1:  x = hx; y = r->py + r->ph + 4; break;   /* Panel 在顶部 */
    case 2:  x = r->px + r->pw + 4; y = r->py + r->ph - wh; break; /* 左侧竖排 */
    case 3:  x = r->px - ww - 4; y = r->py + r->ph - wh; break;    /* 右侧竖排 */
    default: x = hx; y = r->py - wh - 4; break;      /* Panel 在底部（默认） */
    }
    clamp_to_monitors(&x, &y, ww, wh);
    gtk_window_move(GTK_WINDOW(win), x, y);
    /* 贴靠位置只用于本次按需弹出，不写入常驻位置状态文件：
     * 否则切回「桌面浮窗」时会错误地恢复到面板旁或最初默认位置。 */
}

static void sync_todo_visibility(struct WidgetCtx *ctx, const TodoViewCfg *tvc);

void widget_show(GtkWidget *win) {
    if (!win) return;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (ctx) {
        ctx->user_hidden = FALSE;
        ctx->desktop_hidden = FALSE;
    }
    gtk_widget_show_all(win);
    /* show_all 会把互斥隐藏的备忘录/待办组件一并显示出来，立即按当前模式纠正 */
    if (ctx) {
        const TodoViewCfg *tvc = todoview_get(ctx->tv);
        sync_todo_visibility(ctx, tvc);
        if (ctx->todo_count)
            gtk_widget_set_visible(ctx->todo_count,
                tvc ? tvc->show[TODOVIEW_SHOW_TODO_COUNT] : 1);
    }
    apply_saved_size(win);
    if (ctx && ctx->wstyle &&
        widgetstyle_width_mode(ctx->wstyle) == WIDGET_WIDTH_AUTO)
        fit_window_width(win, FALSE);
    else if (ctx && ctx->auto_height) fit_window_height(win, FALSE);
    if (g_near_req.active) {
        NearPanelReq req = g_near_req;
        memset(&g_near_req, 0, sizeof(g_near_req));
        place_near_panel(win, &req);
    } else {
        widget_place(win);
    }
    if (ctx) {
        gtk_window_set_keep_above(GTK_WINDOW(win), ctx->keep_above);
        if (ctx->sticky) gtk_window_stick(GTK_WINDOW(win));
        else gtk_window_unstick(GTK_WINDOW(win));
        apply_desktop_visibility(ctx);
    }
    /* show_all 会把 refresh 隐藏掉的分隔线/提示语重新显示出来，刷一次纠正 */
    widget_refresh(win);
    if (g_vis_cb) g_vis_cb(TRUE, g_vis_data);
}

/* 记录所有存活浮窗（通常只有一个，测试/多实例场景可能多个），
 * 预览接口作用于最后一个创建且尚未销毁的那个。 */
static GSList *g_live_widgets = NULL;
static GtkWidget *last_live_widget(void) {
    return g_live_widgets ? (GtkWidget *)g_slist_last(g_live_widgets)->data : NULL;
}

GtkWidget *widget_last_window(void) {
    return last_live_widget();
}

void widget_set_managed_mode(gboolean managed) {
    managed = managed ? TRUE : FALSE;
    if (managed == g_managed_mode) return;
    g_managed_mode = managed;
    if (managed) {
        /* 进入「面板挂靠」：冻结桌面浮窗当前的常驻位置与尺寸 */
        gint x = 0, y = 0, w = 0, h = 0;
        gboolean got = FALSE;
        GtkWidget *win = last_live_widget();
        struct WidgetCtx *ctx = win ? g_object_get_data(G_OBJECT(win), "ctx") : NULL;
        if (ctx && gtk_widget_get_realized(ctx->window) &&
            gtk_widget_get_visible(ctx->window)) {
            gtk_window_get_position(GTK_WINDOW(ctx->window), &x, &y);
            gtk_window_get_size(GTK_WINDOW(ctx->window), &w, &h);
            got = (w > 1 && h > 1);
        }
        if (!got) {
            gint lw = 0, lh = 0;
            got = load_position(&x, &y, &lw, &lh);
            w = (lw > 1) ? lw : 210;
            h = (lh > 1) ? lh : 100;
        }
        if (got) {
            g_desktop_pos_valid = TRUE;
            g_desktop_pos_x = x; g_desktop_pos_y = y;
            g_desktop_pos_w = w; g_desktop_pos_h = h;
        } else {
            g_desktop_pos_valid = FALSE;
        }
    } else {
        /* 切回「桌面浮窗」：把常驻位置写回状态文件，并清掉一次性贴靠请求 */
        if (g_desktop_pos_valid) {
            gchar *path = state_path();
            gchar *data = g_strdup_printf("%d,%d,%d,%d\n",
                g_desktop_pos_x, g_desktop_pos_y,
                g_desktop_pos_w, g_desktop_pos_h);
            g_file_set_contents(path, data, -1, NULL);
            g_free(data);
            g_free(path);
        }
        memset(&g_near_req, 0, sizeof(g_near_req));
    }
}

/* 单一真源的模式切换：panel_mode=FALSE=桌面浮窗（常驻显示），
 * TRUE=面板挂靠（隐藏浮窗，由 Panel 左键按需弹出/收起）。
 * 统一写 panelview.json 的 click_action、冻结/恢复常驻位置、显隐浮窗，
 * 并借 widget_show/hide 的 g_vis_cb 同步托盘勾选。所有入口（顶栏、托盘、
 * 浮窗右键、D-Bus PanelAttached）都应调用本函数，避免多份状态不同步。 */
void widget_set_panel_mode(gboolean panel_mode) {
    panel_mode = panel_mode ? TRUE : FALSE;
    PanelViewModel *pv = panelview_new(NULL);
    if (pv) {
        PanelViewCfg cfg = *panelview_get(pv);
        int want = panel_mode ? 1 : 0;
        if (cfg.click_action != want) {
            cfg.click_action = want;
            panelview_set(pv, &cfg);
        }
        panelview_free(pv);
    }
    widget_set_managed_mode(panel_mode);
    GtkWidget *win = last_live_widget();
    if (!win) return;
    if (panel_mode) {
        if (gtk_widget_get_visible(win)) widget_hide(win);
    } else {
        if (!gtk_widget_get_visible(win)) widget_show(win);
    }
}

/* 退出回调：程序基于 GtkApplication 且持有 hold，单靠 gtk_main_quit()
 * 无法退出（主循环会继续跑）。由 tray.c 注册 g_application_quit(app)；
 * 测试/离屏渲染未注册时回退到 gtk_main_quit()。 */
static WidgetQuitFn g_quit_cb = NULL;
static gpointer g_quit_data = NULL;
static void apply_quote_style(struct WidgetCtx *ctx);
static void show_quote_text(struct WidgetCtx *ctx, const char *q, const char *meta);
gchar *widget_format_quote_meta(const char *source, const char *author);

/* 在浮窗里临时预览一条提示语（提示语管理对话框点「预览」时调用）。
 * 样式仍取当前 quotes 的字体/字号/斜体；下一次时段切换或再次编辑后恢复。 */
static void preview_quote_impl(GtkWidget *win, const char *text,
                               const char *source, const char *author) {
    if (!win) return;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (!ctx) return;
    if (ctx->quotes) quotes_reload_if_changed(ctx->quotes);
    g_free(ctx->preview_text);
    ctx->preview_text = (text && text[0]) ? g_strdup(text) : NULL;
    g_free(ctx->preview_meta);
    ctx->preview_meta = widget_format_quote_meta(source, author);
    if (!gtk_widget_get_visible(win)) {
        widget_show(win);            /* 隐藏时先显示出来；刷新会沿用 preview_text/meta */
        return;
    }
    apply_quote_style(ctx);
    show_quote_text(ctx, ctx->preview_text ? ctx->preview_text : "", ctx->preview_meta);
    /* 预览不同长度的提示语时即时贴合宽度/高度，避免多行藏文留下空白或裁切 */
    if (gtk_widget_get_realized(win)) {
        if (ctx->wstyle &&
            widgetstyle_width_mode(ctx->wstyle) == WIDGET_WIDTH_AUTO)
            fit_window_width(win, FALSE);
        else if (ctx->auto_height)
            fit_window_height(win, FALSE);
    }
}

void widget_preview_quote(GtkWidget *win, const char *text) {
    preview_quote_impl(win, text, NULL, NULL);
}

void widget_preview_quote_with_meta(GtkWidget *win, const char *text,
                                    const char *source, const char *author) {
    preview_quote_impl(win, text, source, author);
}

void widget_preview_quote_text_with_meta(const char *text, const char *source,
                                         const char *author) {
    preview_quote_impl(last_live_widget(), text, source, author);
}

/* ---------- JSON 取值（够用即可，非完整解析） ---------- */

static char *json_get_str(const char *json, const char *key) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return strdup("");
    p += strlen(pat);
    while (*p && (*p == ':' || *p == ' ')) p++;
    if (*p != '"') return strdup("");
    p++;
    char *out = malloc(strlen(p) + 1);
    size_t k = 0;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) { p++; }
        out[k++] = *p++;
    }
    out[k] = 0;
    return out;
}

/* 在一个 JSON 对象片段里读字符串字段（简单扫描，避免为浮窗再解析整份 JSON） */
static void scan_json_str(const char *s, const char *e, const char *key,
                          char *out, size_t n) {
    out[0] = 0;
    if (n < 2) return;
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *c = strstr(s, pat);
    if (!c || c >= e) return;
    c += strlen(pat);
    while (c < e && (*c == ':' || *c == ' ')) c++;
    if (c >= e || *c != '"') return;
    c++;
    size_t k = 0;
    while (c < e && *c && *c != '"' && k + 1 < n) {
        if (*c == '\\' && c[1] && c + 1 < e) c++;
        out[k++] = *c++;
    }
    out[k] = 0;
}

/* 读 JSON 对象片段里的数值字段（如 "days": 1），找不到返回 def */
static int scan_json_int(const char *s, const char *e, const char *key, int def) {
    if (!s || !e || e <= s) return def;
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *c = strstr(s, pat);
    if (!c || c + strlen(pat) >= e) return def;
    c += strlen(pat);
    while (c < e && (*c == ':' || *c == ' ')) c++;
    if (c >= e) return def;
    char num[32];
    size_t k = 0;
    gboolean has_digit = FALSE;
    if (*c == '-' && k + 1 < sizeof(num)) num[k++] = *c++;
    while (c < e && *c >= '0' && *c <= '9' && k + 1 < sizeof(num)) {
        num[k++] = *c++;
        has_digit = TRUE;
    }
    num[k] = 0;
    return has_digit ? atoi(num) : def;
}

/* 从节日对象里取图标类别（自定义生日/纪念日返回 ICONK_*） */
static int fest_obj_kind(const char *o, const char *e) {
    char cal[32] = "", cat[32] = "", ic[32] = "", tp[32] = "";
    scan_json_str(o, e, "calendar", cal, sizeof(cal));
    scan_json_str(o, e, "category", cat, sizeof(cat));
    scan_json_str(o, e, "icon", ic, sizeof(ic));
    scan_json_str(o, e, "type", tp, sizeof(tp));
    int ck = iconstyle_icon_kind(ic[0] ? ic : NULL, tp[0] ? tp : NULL);
    if (ck != FESTK_COUNT) return ck;
    return (int)iconstyle_kind_for_fest(cal, cat, 0);
}

/* 该节日对象是否允许在浮窗显示（按 feststyle.json 的类别显示开关过滤） */
static gboolean widget_fest_visible(const char *o, const char *e,
                                    FestStyleModel *fest) {
    int k = fest_obj_kind(o, e);
    return k >= FESTK_COUNT || feststyle_kind_visible(fest, (FestKind)k);
}

#define MAX_TODAY_FESTS 16
typedef struct {
    char name[128];
    int kind;
} TodayFestItem;

/* 取今日节日列表（跳过被类别开关隐藏的节日），保留各自图标类别，
 * 供浮窗逐行显示「图标 + 节日名」。返回条数。 */
static int collect_today_festivals(const char *json, FestStyleModel *fest,
                                   TodayFestItem *out, int max) {
    int count = 0;
    if (!out || max <= 0) return 0;
    const char *p = strstr(json, "\"todayFestivals\"");
    if (!p) return 0;
    const char *arr = strchr(p, '[');
    if (!arr) return 0;
    const char *end = strchr(arr, ']');
    if (!end) return 0;
    const char *q = arr;
    while ((q = strchr(q, '{')) && q < end && count < max) {
        const char *e = strchr(q, '}');
        if (!e || e > end) break;
        if (!widget_fest_visible(q, e, fest)) { q = e + 1; continue; }
        char name[128];
        scan_json_str(q, e, "name", name, sizeof(name));
        if (name[0]) {
            g_strlcpy(out[count].name, name, sizeof(out[count].name));
            out[count].kind = fest_obj_kind(q, e);
            count++;
        }
        q = e + 1;
    }
    return count;
}

/* 类别当前生效色（节气兼容 jieqi.json 的旧版自定义色） */
static const char *widget_kind_color(struct WidgetCtx *ctx, int k) {
    const Theme *t = theme_by_id(ctx->theme_id[0] ? ctx->theme_id : theme_saved_id());
    const char *c = feststyle_kind_color(ctx->fest, k, t);
    if (k == FESTK_JIEQI) {
        const FestStyle *r = feststyle_rule(ctx->fest, k);
        const JieqiCfg *jc = jieqi_get(ctx->jieqi);
        if (jc && jc->color[0] && (!r || !r->color[0])) c = jc->color;
    }
    return c;
}

/* 浮窗节日文字的颜色/字体严格跟随「内置节日设置」里对应类别的配置。
 * lab_fest 在「今日节日 / 临近节日」间切换 widget name（wfest / wfestnear），
 * 而 feststyle 的类别选择器只匹配 #wfest.<cls>；这里同时给标签加类别 class
 * 并以 +5 provider 补上类别生效色与字体，确保临近节日、自定义生日/纪念日
 * 与主界面/月历里同类节日的显示完全一致。 */
static void apply_fest_label_style(struct WidgetCtx *ctx, int fkind) {
    if (!ctx || !ctx->lab_fest || !ctx->window) return;
    GtkStyleContext *sc = gtk_widget_get_style_context(ctx->lab_fest);
    for (int i = 0; i < FESTK_COUNT; i++) {
        const char *cls = iconstyle_kind_class((FestKind)i);
        if (cls[0]) gtk_style_context_remove_class(sc, cls);
    }
    gtk_style_context_remove_class(sc, "cus");

    const char *color = NULL;
    const FestStyle *rule = NULL;
    if (fkind == ICONK_BIRTHDAY || fkind == ICONK_MEMORIAL) {
        color = iconstyle_custom_color(NULL,
            fkind == ICONK_MEMORIAL ? "memorial" : "birthday");
        gtk_style_context_add_class(sc, "cus");
    } else if (fkind >= 0 && fkind < FESTK_COUNT) {
        const char *cls = iconstyle_kind_class((FestKind)fkind);
        if (cls[0]) gtk_style_context_add_class(sc, cls);
        rule = feststyle_rule(ctx->fest, (FestKind)fkind);
        color = widget_kind_color(ctx, fkind);
    }
    if (!color) return;

    GString *css = g_string_new(NULL);
    g_string_append_printf(css, "#wfest, #wfestnear { color: %s; ", color);
    if (rule && rule->font[0]) {
        char fam[96] = "";
        feststyle_sanitize_font(rule->font, fam, sizeof(fam));
        if (fam[0])
            g_string_append_printf(css,
                "font-family: '%s','Noto Serif CJK SC',serif; ", fam);
    }
    if (rule && rule->size > 0)
        g_string_append_printf(css, "font-size: %dpx; ", rule->size);
    g_string_append(css, "}\n");
    char *txt = g_string_free(css, FALSE);
    if (ctx->fest_lab_css_text && strcmp(ctx->fest_lab_css_text, txt) == 0) {
        g_free(txt);
        return;
    }
    g_free(ctx->fest_lab_css_text);
    ctx->fest_lab_css_text = txt;

    GdkScreen *scr = gtk_widget_get_screen(ctx->window);
    if (ctx->fest_lab_css) {
        if (scr) gtk_style_context_remove_provider_for_screen(scr,
            GTK_STYLE_PROVIDER(ctx->fest_lab_css));
        g_object_unref(ctx->fest_lab_css);
        ctx->fest_lab_css = NULL;
    }
    if (!scr) return;
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, ctx->fest_lab_css_text, -1, NULL);
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 5);
    ctx->fest_lab_css = p;
}

/* 取某类节日的小图标（受「显示小图标」开关控制）；不显示图标时返回 NULL */
static GdkPixbuf *fest_icon_pixbuf(struct WidgetCtx *ctx, int k) {
    if (!ctx) return NULL;
    const TodoViewCfg *tvc = todoview_get(ctx->tv);
    if (tvc && !tvc->show[TODOVIEW_SHOW_ICON]) return NULL;
    const char *col = (k == ICONK_BIRTHDAY || k == ICONK_MEMORIAL)
        ? iconstyle_custom_color(NULL, k == ICONK_MEMORIAL ? "memorial" : "birthday")
        : widget_kind_color(ctx, k);
    return iconstyle_pixbuf(k, col, 12);
}

static void set_fest_icon(struct WidgetCtx *ctx, int k) {
    if (!ctx || !ctx->fest_icon) return;
    GdkPixbuf *pb = fest_icon_pixbuf(ctx, k);
    if (pb) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(ctx->fest_icon), pb);
        gtk_widget_show(ctx->fest_icon);
    } else gtk_widget_hide(ctx->fest_icon);
}

/* 清空其余今日节日行 */
static void clear_extra_fest_rows(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->fest_extra) return;
    GList *kids = gtk_container_get_children(GTK_CONTAINER(ctx->fest_extra));
    for (GList *l = kids; l; l = l->next) gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(kids);
    gtk_widget_hide(ctx->fest_extra);
}

/* 给第 2..N 个今日节日标签单独套用其所属类别的生效色与字体/字号。
 * 首个节日标签使用 screen 级 +5 provider（选择器 #wfest/#wfestnear 会波及同名标签），
 * 这里用挂在标签自身 StyleContext 上的更高优先级 provider 覆盖，保证每行颜色互相独立。 */
static void apply_extra_fest_style(struct WidgetCtx *ctx, GtkWidget *lab, int kind) {
    if (!ctx || !lab) return;
    const char *color = NULL;
    const FestStyle *rule = NULL;
    if (kind == ICONK_BIRTHDAY || kind == ICONK_MEMORIAL) {
        color = iconstyle_custom_color(NULL,
            kind == ICONK_MEMORIAL ? "memorial" : "birthday");
    } else if (kind >= 0 && kind < FESTK_COUNT) {
        rule = feststyle_rule(ctx->fest, (FestKind)kind);
        color = widget_kind_color(ctx, kind);
    }
    if (!color) return;
    GtkStyleContext *sc = gtk_widget_get_style_context(lab);
    const char *cls = (kind >= 0 && kind < FESTK_COUNT)
        ? iconstyle_kind_class((FestKind)kind) : "";
    if (cls[0]) gtk_style_context_add_class(sc, cls);
    if (kind == ICONK_BIRTHDAY || kind == ICONK_MEMORIAL)
        gtk_style_context_add_class(sc, "cus");

    GString *css = g_string_new(NULL);
    g_string_append_printf(css, "* { color: %s; ", color);
    if (rule && rule->font[0]) {
        char fam[96] = "";
        feststyle_sanitize_font(rule->font, fam, sizeof(fam));
        if (fam[0])
            g_string_append_printf(css,
                "font-family: '%s','Noto Serif CJK SC',serif; ", fam);
    }
    if (rule && rule->size > 0)
        g_string_append_printf(css, "font-size: %dpx; ", rule->size);
    g_string_append(css, "}\n");
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css->str, -1, NULL);
    g_string_free(css, TRUE);
    gtk_style_context_add_provider(sc, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_USER + 1);
    g_object_set_data_full(G_OBJECT(lab), "fest-style-provider", p,
                           (GDestroyNotify)g_object_unref);
}

/* 为第 2..N 个今日节日创建独立一行：小图标 + 节日名称 */
static GtkWidget *add_extra_fest_row(struct WidgetCtx *ctx, const TodayFestItem *it) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    gtk_widget_set_name(row, "wfestrow");
    GtkWidget *img = gtk_image_new();
    gtk_widget_set_name(img, "wfestic");
    GdkPixbuf *pb = fest_icon_pixbuf(ctx, it->kind);
    if (pb) gtk_image_set_from_pixbuf(GTK_IMAGE(img), pb);
    else gtk_widget_hide(img);
    gtk_box_pack_start(GTK_BOX(row), img, FALSE, FALSE, 0);
    GtkWidget *lab = gtk_label_new(it->name);
    gtk_widget_set_name(lab, "wfest");
    gtk_label_set_xalign(GTK_LABEL(lab), 0.0);
    gtk_label_set_ellipsize(GTK_LABEL(lab), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(lab), 22);
    apply_extra_fest_style(ctx, lab, it->kind);
    gtk_box_pack_start(GTK_BOX(row), lab, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(ctx->fest_extra), row, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
    if (!pb) gtk_widget_hide(img);
    return row;
}

/* 最近的一个可见节日，用于没有今日节日时提示 */
static void first_upcoming(const char *json, FestStyleModel *fest,
                           char *buf, size_t buflen, int *first_kind) {
    buf[0] = 0;
    if (first_kind) *first_kind = FESTK_COUNT;
    const char *p = strstr(json, "\"upcoming\"");
    if (!p) return;
    const char *arr = strchr(p, '[');
    if (!arr) return;
    const char *end = strchr(arr, ']');
    if (!end) return;
    const char *q = arr;
    while ((q = strchr(q, '{')) && q < end) {
        const char *e = strchr(q, '}');
        if (!e || e > end) break;
        if (!widget_fest_visible(q, e, fest)) { q = e + 1; continue; }
        char name[128];
        scan_json_str(q, e, "name", name, sizeof(name));
        if (!name[0]) { q = e + 1; continue; }
        int days = scan_json_int(q, e, "days", -1);
        if (days == 0)       snprintf(buf, buflen, "%s（今天）", name);
        else if (days == 1)  snprintf(buf, buflen, "%s（明天）", name);
        else if (days > 1)   snprintf(buf, buflen, "%s（%d天后）", name, days);
        else                 snprintf(buf, buflen, "%s", name);
        if (first_kind) *first_kind = fest_obj_kind(q, e);
        return;
    }
}

/* ---------- 提示语样式与周期 ---------- */

/* 周期秒数：与 quotes.c 的 period_seconds 保持一致 */
static long quote_period_secs(Quotes *q) {
    if (!q) return 3600;
    int v = quotes_get_value(q);
    if (v < 1) v = 1;
    switch (quotes_get_unit(q)) {
    case QUOTES_UNIT_SEC:  return v;
    case QUOTES_UNIT_MIN:  return (long)v * 60;
    case QUOTES_UNIT_DAY:  return (long)v * 86400;
    case QUOTES_UNIT_HOUR:
    default:               return (long)v * 3600;
    }
}

/* 把 quotes.json 里的 display 样式应用到 #wquote。
 * 字体名先过滤掉可能破坏 CSS 的字符（引号、分号、花括号、逗号）。 */
/* 两个样式是否完全一致（字段逐个比，避免结构体 padding 干扰） */
static gboolean quote_style_same(const QuotesStyle *a, const QuotesStyle *b) {
    return a->size == b->size && a->italic == b->italic &&
           strcmp(a->font, b->font) == 0 &&
           strcmp(a->meta_font, b->meta_font) == 0;
}

static void apply_quote_style(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->lab_quote) return;
    const QuotesStyle *st = ctx->quotes ? quotes_get_style(ctx->quotes) : NULL;

    /* 样式没变就什么都不做：浮窗 30 秒一刷新，避免反复拼 CSS 字符串 */
    static const QuotesStyle empty_style = { "", 0, 0, "" };
    const QuotesStyle *cur = st ? st : &empty_style;
    if (ctx->quote_style_set && ctx->quote_css &&
        quote_style_same(&ctx->quote_style, cur)) return;
    ctx->quote_style = *cur;
    ctx->quote_style_set = TRUE;

    char fam[96] = "";
    if (st && st->font[0]) {
        size_t k = 0;
        for (const char *p = st->font; *p && k + 1 < sizeof(fam); p++) {
            if (*p == '\'' || *p == '"' || *p == ';' || *p == '{' ||
                *p == '}' || *p == ',') continue;
            fam[k++] = *p;
        }
        fam[k] = 0;
        char *s = fam;
        while (*s == ' ') s++;
        memmove(fam, s, strlen(s) + 1);
        size_t l = strlen(fam);
        while (l && fam[l - 1] == ' ') fam[--l] = 0;
    }

    int size = st ? st->size : 0;
    int italic = st ? st->italic : 1;

    double base = size > 0 ? (double)size : 11.0;
    double ms = size > 0 ? base * 0.82 : 9.5;
    GString *s = g_string_new(NULL);
    g_string_append(s, "#wquote { color: #8a7f6f; padding-top: 2px; ");
    if (fam[0])
        g_string_append_printf(s, "font-family: '%s', 'Noto Serif CJK SC', serif; ", fam);
    else
        g_string_append(s, "font-family: 'Noto Serif CJK SC', serif; ");
    g_string_append_printf(s, "font-size: %.1fpx; font-style: %s; }\n",
                           base, italic ? "italic" : "normal");
    /* 出处 / 作者行：与正文分开的独立字体，默认黑体，不做斜体 */
    char mfam[96] = "";
    if (st && st->meta_font[0]) {
        size_t k = 0;
        for (const char *p = st->meta_font; *p && k + 1 < sizeof(mfam); p++) {
            if (*p == '\'' || *p == '"' || *p == ';' || *p == '{' ||
                *p == '}' || *p == ',') continue;
            mfam[k++] = *p;
        }
        mfam[k] = 0;
        char *s2 = mfam;
        while (*s2 == ' ') s2++;
        memmove(mfam, s2, strlen(s2) + 1);
        size_t l2 = strlen(mfam);
        while (l2 && mfam[l2 - 1] == ' ') mfam[--l2] = 0;
    }
    g_string_append_printf(s, "#wquotemeta { color: #9a8e7c; padding-top: 1px; "
                              "font-size: %.1fpx; font-style: normal; ", ms);
    if (mfam[0])
        g_string_append_printf(s, "font-family: '%s', 'Noto Sans CJK SC', sans-serif; ", mfam);
    else
        g_string_append(s, "font-family: 'Noto Sans CJK SC', 'WenQuanYi Zen Hei', sans-serif; ");
    g_string_append(s, "}\n");

    if (ctx->quote_css_text && strcmp(ctx->quote_css_text, s->str) == 0) {
        g_string_free(s, TRUE);
        return;
    }
    g_free(ctx->quote_css_text);
    ctx->quote_css_text = g_string_free(s, FALSE);

    GdkScreen *scr = gtk_widget_get_screen(ctx->window);
    if (ctx->quote_css) {
        if (scr)
            gtk_style_context_remove_provider_for_screen(scr,
                GTK_STYLE_PROVIDER(ctx->quote_css));
        g_object_unref(ctx->quote_css);
        ctx->quote_css = NULL;
    }
    if (!scr) return;
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, ctx->quote_css_text, -1, NULL);
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 2);
    ctx->quote_css = p;
}

/* 把 feststyle.json 的「按类别」字体/字号/颜色生成统一覆盖 CSS。
 * 主窗与浮窗共用同一份生成逻辑，避免同一个类别在两个窗口里颜色不同。
 * 主题 ink 变化（换肤）时也会重新生成，因此所有窗口始终一致。 */
static void apply_fest_style(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->window) return;
    const Theme *t = theme_by_id(ctx->theme_id[0] ? ctx->theme_id : theme_saved_id());
    char *css = feststyle_make_css(ctx->fest, t);
    if (ctx->fest_css_text && strcmp(ctx->fest_css_text, css) == 0) {
        g_free(css);
        return;
    }
    g_free(ctx->fest_css_text);
    ctx->fest_css_text = css;
    iconstyle_clear_cache();

    GdkScreen *scr = gtk_widget_get_screen(ctx->window);
    if (ctx->fest_css) {
        if (scr) gtk_style_context_remove_provider_for_screen(scr,
            GTK_STYLE_PROVIDER(ctx->fest_css));
        g_object_unref(ctx->fest_css);
        ctx->fest_css = NULL;
    }
    if (!scr) return;
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, ctx->fest_css_text, -1, NULL);
    /* 比基础浮窗样式（APPLICATION+1）和提示语样式（+2）都高，确保覆盖 */
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 3);
    ctx->fest_css = p;
}

/* 浮窗组件独立样式：只覆盖已配置组件（widgetstyle.json），
 * 未配置组件自动继承 feststyle 的主界面样式。优先级 +4 高于 feststyle +3。 */
static void apply_widget_style(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->window || !ctx->wstyle) return;
    char *css = widgetstyle_make_css(ctx->wstyle);
    if (ctx->wstyle_css_text && strcmp(ctx->wstyle_css_text, css) == 0) {
        g_free(css);
        return;
    }
    g_free(ctx->wstyle_css_text);
    ctx->wstyle_css_text = css;

    GdkScreen *scr = gtk_widget_get_screen(ctx->window);
    if (ctx->wstyle_css) {
        if (scr) gtk_style_context_remove_provider_for_screen(scr,
            GTK_STYLE_PROVIDER(ctx->wstyle_css));
        g_object_unref(ctx->wstyle_css);
        ctx->wstyle_css = NULL;
    }
    if (!scr || !css[0]) return;
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1, NULL);
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 4);
    ctx->wstyle_css = p;
}

/* 浮窗主题：与主窗 / 对话框一样可换肤，替换 provider 即时生效。 */
static void apply_widget_theme(struct WidgetCtx *ctx, const char *id,
                               gboolean composited) {
    if (!ctx || !ctx->window) return;
    const Theme *t = theme_by_id(id);
    snprintf(ctx->theme_id, sizeof(ctx->theme_id), "%s", t->id);
    char *css = theme_make_widget_css_alpha(t, composited,
                                            widgetstyle_opacity(ctx->wstyle));
    if (ctx->theme_css_text && strcmp(ctx->theme_css_text, css) == 0) {
        g_free(css);
        return;
    }
    g_free(ctx->theme_css_text);
    ctx->theme_css_text = css;

    GdkScreen *scr = gtk_widget_get_screen(ctx->window);
    if (ctx->theme_css) {
        if (scr) gtk_style_context_remove_provider_for_screen(scr,
            GTK_STYLE_PROVIDER(ctx->theme_css));
        g_object_unref(ctx->theme_css);
        ctx->theme_css = NULL;
    }
    if (!scr) return;
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, ctx->theme_css_text, -1, NULL);
    gtk_style_context_add_provider_for_screen(scr, GTK_STYLE_PROVIDER(p),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    ctx->theme_css = p;
    /* 主题 ink 变了，类别默认色也要跟着重算 */
    apply_fest_style(ctx);
    apply_widget_style(ctx);
}

/* 主窗换主题时调用：所有存活的浮窗一起换肤并重算类别色/图标色。 */
void widget_refresh_theme(const char *id) {
    iconstyle_clear_cache();
    for (GSList *l = g_live_widgets; l; l = l->next) {
        GtkWidget *w = GTK_WIDGET(l->data);
        struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(w), "ctx");
        if (!ctx) continue;
        GdkScreen *scr = gtk_widget_get_screen(w);
        gboolean comp = scr && gdk_screen_is_composited(scr) &&
                        gtk_widget_get_app_paintable(w);
        apply_widget_theme(ctx, id ? id : theme_saved_id(), comp);
    }
}

static gboolean quote_tick(gpointer data);

/* 当前时段槽位号，与 quotes.c 的算法一致 */
static gint64 quote_slot(Quotes *q) {
    long p = quote_period_secs(q);
    if (p < 1) p = 1;
    return (gint64)time(NULL) / p;
}

/* 按当前周期安排下一次刷新。周期大于 60 秒时封顶 60 秒醒一次 ——
 * 每次醒来只是算一下槽位，槽位没变就不刷新；封顶是为了在外部改了
 * quotes.json（提示语管理对话框 / 手改文件）时能在一分钟内感知到。 */
static void schedule_quote_timer(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->quotes || !ctx->window) return;
    if (ctx->quote_timer) {
        g_source_remove(ctx->quote_timer);
        ctx->quote_timer = 0;
    }
    int secs = quotes_seconds_to_next(ctx->quotes);
    if (secs > 60) secs = 60;
    if (secs < 1) secs = 1;
    ctx->quote_timer = g_timeout_add_seconds((guint)secs, quote_tick, ctx->window);
    ctx->quote_period = quote_period_secs(ctx->quotes);
}

static gboolean quote_tick(gpointer data) {
    GtkWidget *win = (GtkWidget *)data;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (!ctx) return G_SOURCE_REMOVE;
    ctx->quote_timer = 0;
    if (!ctx->quotes) return G_SOURCE_REMOVE;
    gboolean reloaded = quotes_reload_if_changed(ctx->quotes);
    if (reloaded || quote_slot(ctx->quotes) != ctx->quote_slot) {
        g_free(ctx->preview_text);       /* 时段切换，预览结束 */
        ctx->preview_text = NULL;
        g_free(ctx->preview_meta);
        ctx->preview_meta = NULL;
        widget_refresh(win);
    } else {
        schedule_quote_timer(ctx);
    }
    return G_SOURCE_REMOVE;
}

static void render_todos(struct WidgetCtx *ctx, const TodoViewCfg *tvc);
static void render_memos(struct WidgetCtx *ctx);
static void update_card_header(struct WidgetCtx *ctx);
static void maybe_notify_overdue(struct WidgetCtx *ctx);

/* ---------- 刷新 ---------- */

/* 单行提示语且无出处时保留中文弯引号；多行或带出处/作者时不加整体引号，
 * 让正文与出处上下居中对齐。 */
static gchar *format_quote_text(const char *q, gboolean plain) {
    if (!q) return g_strdup("");
    if (plain || strchr(q, '\n')) return g_strdup(q);
    return g_strdup_printf("“%s”", q);
}

/* 作品/出处与作者各占一行，作者行前加「——」，居中显示在正文下方 */
gchar *widget_format_quote_meta(const char *source, const char *author) {
    gboolean hs = source && source[0];
    gboolean ha = author && author[0];
    if (!hs && !ha) return g_strdup("");
    if (hs && ha) return g_strdup_printf("《%s》\n—— %s", source, author);
    if (hs) return g_strdup_printf("《%s》", source);
    return g_strdup_printf("—— %s", author);
}

/* 把一条提示语及其出处/作者写到挂件上；空串则隐藏整块提示语区域 */
static void show_quote_text(struct WidgetCtx *ctx, const char *q, const char *meta) {
    if (!ctx || !ctx->lab_quote) return;
    if (q && q[0]) {
        gboolean has_meta = meta && meta[0];
        gchar *line = format_quote_text(q, has_meta);
        gtk_label_set_text(GTK_LABEL(ctx->lab_quote), line);
        g_free(line);
        if (ctx->lab_quote_meta) {
            gtk_label_set_text(GTK_LABEL(ctx->lab_quote_meta), has_meta ? meta : "");
            gtk_widget_set_visible(ctx->lab_quote_meta, has_meta);
        }
        gtk_widget_show(ctx->quote_sep);
        gtk_widget_show(ctx->lab_quote);
    } else {
        gtk_widget_hide(ctx->quote_sep);
        gtk_widget_hide(ctx->lab_quote);
        if (ctx->lab_quote_meta) gtk_widget_hide(ctx->lab_quote_meta);
    }
}

/* 按 widgetstyle.json 里的 order 重新排列浮窗六个模块（变化时才动） */
static void apply_widget_order(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->inner_box) return;
    int ord[WIDGET_ORDER_COUNT];
    widgetstyle_order(ctx->wstyle, ord);
    char sig[64] = "";
    for (int i = 0; i < WIDGET_ORDER_COUNT; i++) {
        char tmp[8];
        snprintf(tmp, sizeof(tmp), "%d,", ord[i]);
        strncat(sig, tmp, sizeof(sig) - strlen(sig) - 1);
    }
    if (strcmp(sig, ctx->order_sig) == 0) return;
    gboolean first = (ctx->order_sig[0] == 0);
    snprintf(ctx->order_sig, sizeof(ctx->order_sig), "%s", sig);
    /* 首次 pack 六个模块；之后仅重排，避免对已有 parent 的子控件再 pack */
    if (first) {
        for (int i = 0; i < WIDGET_ORDER_COUNT; i++) {
            if (ctx->block[ord[i]])
                gtk_box_pack_start(GTK_BOX(ctx->inner_box), ctx->block[ord[i]],
                                   FALSE, FALSE, 0);
        }
    }
    for (int i = 0; i < WIDGET_ORDER_COUNT; i++) {
        if (ctx->block[ord[i]])
            gtk_box_reorder_child(GTK_BOX(ctx->inner_box), ctx->block[ord[i]], i);
    }
}

void widget_refresh(GtkWidget *win) {
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (!ctx || !ctx->engine) return;

    /* 显示配置：设置对话框在别处修改了 todoview.json 就即时生效
     * （todoview_get 内部已做 mtime 检测，不必再单独调 reload_if_changed） */
    const TodoViewCfg *tvc = todoview_get(ctx->tv);
#define SHOW(i) (tvc ? tvc->show[(i)] : 1)

    char *json = engine_panel_json(ctx->engine);
    char *v;
    char buf[256];

    v = json_get_str(json, "solar");
    char solar[128];
    snprintf(solar, sizeof(solar), "%s", v);
    free(v);
    v = json_get_str(json, "weekday");
    snprintf(buf, sizeof(buf), "%s  %s", solar, v);
    free(v);
    gtk_label_set_text(GTK_LABEL(ctx->lab_solar), buf);
    if (ctx->lab_solar) gtk_widget_set_visible(ctx->lab_solar, SHOW(TODOVIEW_SHOW_SOLAR));

    v = json_get_str(json, "lunarDay");
    snprintf(buf, sizeof(buf), "农历 %s", v);
    free(v);
    gtk_label_set_text(GTK_LABEL(ctx->lab_lunar), buf);
    if (ctx->lab_lunar) gtk_widget_set_visible(ctx->lab_lunar, SHOW(TODOVIEW_SHOW_LUNAR));

    v = json_get_str(json, "tibetanDay");
    snprintf(buf, sizeof(buf), "藏历 %s", v);
    free(v);
    gtk_label_set_text(GTK_LABEL(ctx->lab_tibetan), buf);
    if (ctx->lab_tibetan) gtk_widget_set_visible(ctx->lab_tibetan, SHOW(TODOVIEW_SHOW_TIBETAN));

    TodayFestItem tfs[MAX_TODAY_FESTS];
    int nfest = collect_today_festivals(json, ctx->fest, tfs, MAX_TODAY_FESTS);
    int fkind = FESTK_COUNT;
    gboolean has_fest = FALSE;
    clear_extra_fest_rows(ctx);
    if (nfest > 0) {
        /* 今日节日每行一个，每行各自带对应类别的小图标 */
        fkind = tfs[0].kind;
        gtk_label_set_line_wrap(GTK_LABEL(ctx->lab_fest), FALSE);
        gtk_label_set_ellipsize(GTK_LABEL(ctx->lab_fest), PANGO_ELLIPSIZE_END);
        gtk_label_set_text(GTK_LABEL(ctx->lab_fest), tfs[0].name);
        gtk_widget_set_name(ctx->lab_fest, "wfest");
        set_fest_icon(ctx, fkind);
        has_fest = TRUE;
        for (int i = 1; i < nfest; i++)
            add_extra_fest_row(ctx, &tfs[i]);
    } else {
        char nx[256];
        first_upcoming(json, ctx->fest, nx, sizeof(nx), &fkind);
        if (nx[0]) {
            gtk_label_set_line_wrap(GTK_LABEL(ctx->lab_fest), FALSE);
            gtk_label_set_ellipsize(GTK_LABEL(ctx->lab_fest), PANGO_ELLIPSIZE_END);
            gtk_label_set_text(GTK_LABEL(ctx->lab_fest), nx);
            gtk_widget_set_name(ctx->lab_fest, "wfestnear");
            set_fest_icon(ctx, fkind);
            has_fest = TRUE;
        }
    }
    /* 节日文字颜色/字体跟随「内置节日设置」对应类别（v1.11.2 修复） */
    if (has_fest) apply_fest_label_style(ctx, fkind);
    /* 二十四节气：独立一类，受「显示与历法」类别开关与 jieqi.json 兼容性控制 */
    const JieqiCfg *jcfg = jieqi_get(ctx->jieqi);
    const char *jq = json_get_str(json, "jieQi");
    gboolean has_jieqi = FALSE;
    if (ctx->jieqi_row && jq[0] && (!jcfg || jcfg->show) &&
        feststyle_kind_visible(ctx->fest, FESTK_JIEQI)) {
        const char *jcol = widget_kind_color(ctx, FESTK_JIEQI);
        if (SHOW(TODOVIEW_SHOW_ICON)) {
            GdkPixbuf *jpb = iconstyle_pixbuf(FESTK_JIEQI, jcol, 12);
            if (jpb) {
                gtk_image_set_from_pixbuf(GTK_IMAGE(ctx->jieqi_img), jpb);
                gtk_widget_show(ctx->jieqi_img);
            } else gtk_widget_hide(ctx->jieqi_img);
        } else gtk_widget_hide(ctx->jieqi_img);
        gchar *jm = g_markup_printf_escaped("<span foreground='%s'>%s</span>", jcol, jq);
        gtk_label_set_markup(GTK_LABEL(ctx->lab_jieqi), jm);
        g_free(jm);
        gtk_widget_show(ctx->jieqi_row);
        has_jieqi = TRUE;
    } else if (ctx->jieqi_row) {
        gtk_widget_hide(ctx->jieqi_row);
    }
    /* 节日块：既要配置里开启，也要当天有内容（有节气时也显示分隔线） */
    if ((has_fest && SHOW(TODOVIEW_SHOW_FEST)) || has_jieqi) {
        if (has_fest && SHOW(TODOVIEW_SHOW_FEST)) {
            gtk_widget_show(ctx->fest_row);
            if (ctx->fest_extra)
                gtk_widget_set_visible(ctx->fest_extra,
                    nfest > 1);
        } else {
            gtk_widget_hide(ctx->fest_row);
            if (ctx->fest_extra) gtk_widget_hide(ctx->fest_extra);
        }
        if (ctx->sep && SHOW(TODOVIEW_SHOW_SEP)) gtk_widget_show(ctx->sep);
        else if (ctx->sep) gtk_widget_hide(ctx->sep);
    } else {
        gtk_widget_hide(ctx->fest_row);
        if (ctx->fest_extra) gtk_widget_hide(ctx->fest_extra);
        gtk_widget_hide(ctx->sep);
    }
    free(json);

    /* 每日待办 / 备忘录：检测外部改动并渲染当前卡片内容 */
    if (ctx->todos) {
        todo_reload_if_changed(ctx->todos);
        render_todos(ctx, tvc);
    }
    if (ctx->memos) render_memos(ctx);
    update_card_header(ctx);
    sync_todo_visibility(ctx, tvc);

    /* 浮窗主题与背景透明度：浮窗配置页改了 widgetstyle.json 的 opacity 后即时生效。
     * apply_widget_theme 内部已按 mtime 读取最新 opacity 并重建 #widget 的 rgba 背景，
     * 随后会连带调用 apply_fest_style / apply_widget_style（二者各有缓存比对）。 */
    {
        GdkScreen *scr = gtk_widget_get_screen(win);
        gboolean comp = scr && gdk_screen_is_composited(scr) &&
                        gtk_widget_get_app_paintable(win);
        apply_widget_theme(ctx, ctx->theme_id[0] ? ctx->theme_id : theme_saved_id(),
                           comp);
    }
    /* 节日样式：设置对话框在别处改了 feststyle.json 就重载并换 CSS
     * （apply_fest_style 内的 feststyle_get 已做 mtime 检测与样式缓存比对） */
    apply_fest_style(ctx);
    apply_widget_style(ctx);

    /* 提示语：同一时段内 quotes_pick 稳定，刷新不会乱跳；顺序模式跨重启续播。 */
    if (ctx->quotes) quotes_reload_if_changed(ctx->quotes);
    if (ctx->quotes && ctx->lab_quote) {
        apply_quote_style(ctx);
        if (SHOW(TODOVIEW_SHOW_QUOTE)) {
            if (ctx->preview_text)
                show_quote_text(ctx, ctx->preview_text, ctx->preview_meta);
            else {
                char *q = NULL, *src = NULL, *aut = NULL;
                q = quotes_pick_ex(ctx->quotes, &src, &aut);
                gchar *meta = widget_format_quote_meta(src, aut);
                show_quote_text(ctx, q ? q : "", meta);
                g_free(meta);
                free(q); free(src); free(aut);
            }
        } else {
            gtk_widget_hide(ctx->quote_sep);
            gtk_widget_hide(ctx->lab_quote);
            if (ctx->lab_quote_meta) gtk_widget_hide(ctx->lab_quote_meta);
        }
        ctx->quote_slot = quote_slot(ctx->quotes);
        schedule_quote_timer(ctx);
    }
    apply_widget_order(ctx);

    /* 跨天/启动时提醒昨日未完成待办（有通知回调时才会真正弹） */
    maybe_notify_overdue(ctx);

    /* 自动宽度贴合当前提示语；自动贴合高度：内容变短时随之收缩 */
    if (gtk_widget_get_realized(win)) {
        if (ctx->wstyle &&
            widgetstyle_width_mode(ctx->wstyle) == WIDGET_WIDTH_AUTO)
            fit_window_width(win, TRUE);
        else if (ctx->auto_height)
            fit_window_height(win, TRUE);
    }
#undef SHOW
}

/* ---------- 开机自启 ---------- */

static gchar *autostart_path(void) {
    return g_build_filename(g_get_user_config_dir(), "autostart", "luntib.desktop", NULL);
}

/* 清掉改名前留下的自启动项。
 *
 * 旧版会写 ~/.config/autostart/lunar-tray.desktop，里面 Exec= 指向旧的
 * 可执行路径。改名后那个路径已不存在，留着它只会让登录时静默失败一次，
 * 而且用户看不出任何原因。这里顺手删除 —— 只在旧文件确实存在时才动，
 * 不改动用户当前的启停选择（新条目由 autostart_toggle 自己维护）。 */
static void drop_legacy_autostart(void) {
    gchar *old = g_build_filename(g_get_user_config_dir(), "autostart",
                                  "lunar-tray.desktop", NULL);
    if (g_file_test(old, G_FILE_TEST_EXISTS)) {
        g_unlink(old);
        g_debug("已移除改名前遗留的自启动项：%s", old);
    }
    g_free(old);
}

/* 从自启动 desktop 的 Exec= 行判断是否带 --show（开机时是否显示主界面） */
static gboolean autostart_text_shows_main(const char *text) {
    if (!text) return FALSE;
    gchar **lines = g_strsplit(text, "\n", -1);
    gboolean show = FALSE;
    for (int i = 0; lines[i]; i++) {
        if (g_str_has_prefix(lines[i], "Exec=")) {
            show = strstr(lines[i], "--show") != NULL;
            break;
        }
    }
    g_strfreev(lines);
    return show;
}

/* 当前进程的真实可执行文件路径；启动自启项必须写绝对路径，避免登录时
 * PATH 解析到 /usr/bin 等旧版本。 */
static gchar *autostart_self_exe(void) {
    gchar *exe = g_file_read_link("/proc/self/exe", NULL);
    return exe ? exe : g_strdup("luntib");
}

/* Desktop Entry 的 Exec 字段：路径含空白时用双引号包裹 */
static gchar *autostart_exec_quote(const char *path) {
    if (!path || !strpbrk(path, " \t\"'\\"))
        return g_strdup(path ? path : "luntib");
    GString *s = g_string_new("\"");
    for (const char *p = path; *p; p++) {
        if (*p == '"' || *p == '\\' || *p == '$' || *p == '`')
            g_string_append_c(s, '\\');
        g_string_append_c(s, *p);
    }
    g_string_append_c(s, '"');
    return g_string_free(s, FALSE);
}

static gchar *autostart_exec_value(gboolean show_main) {
    gchar *exe = autostart_self_exe();
    gchar *q = autostart_exec_quote(exe);
    gchar *v = g_strdup_printf("%s%s", q, show_main ? " --show" : "");
    g_free(q);
    g_free(exe);
    return v;
}

/* 生成自启动 desktop 内容；show_main=TRUE 时 Exec 带 --show，
 * FALSE 时开机只驻留托盘 / 桌面浮窗，不弹出主界面。 */
static gchar *autostart_build_content(gboolean show_main) {
    gchar *exec = autostart_exec_value(show_main);
    gchar *content = g_strdup_printf(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=藏汉双历\n"
        "Name[zh_CN]=藏汉双历\n"
        "Comment=桌面农历藏历与节日提醒\n"
        "Exec=%s\n"
        "Icon=luntib\n"
        "Terminal=false\n"
        "Categories=Utility;Calendar;\n"
        "X-GNOME-Autostart-enabled=true\n",
        exec);
    g_free(exec);
    return content;
}

/* 自启项存在时，把 Exec 里的可执行路径校正为当前正在运行的版本。
 * 解决：旧版本开启自启时写入了旧路径（如 /usr/bin/luntib），之后安装
 * 新版本到 ~/.local 或升级包，登录仍启动旧程序；每次启动新版本都自愈，
 * 安装脚本也会同步修正。保留用户原有的「开机显示主界面」选择。 */
void widget_autostart_sync_self(void) {
    gchar *p = autostart_path();
    gchar *txt = NULL;
    if (!g_file_get_contents(p, &txt, NULL, NULL) || !txt) {
        g_free(p);
        return;
    }
    gboolean show = autostart_text_shows_main(txt);
    gchar *exec = autostart_exec_value(show);
    gchar *want = g_strdup_printf("Exec=%s", exec);
    gchar **lines = g_strsplit(txt, "\n", -1);
    gboolean changed = FALSE;
    for (int i = 0; lines[i]; i++) {
        if (!g_str_has_prefix(lines[i], "Exec=")) continue;
        if (strcmp(lines[i], want) != 0) {
            g_free(lines[i]);
            lines[i] = g_strdup(want);
            changed = TRUE;
        }
        break;
    }
    if (changed) {
        gchar *out = g_strjoinv("\n", lines);
        g_file_set_contents(p, out, -1, NULL);
        g_free(out);
    }
    g_strfreev(lines);
    g_free(want);
    g_free(exec);
    g_free(txt);
    g_free(p);
}

gboolean widget_autostart_enabled(void) {
    drop_legacy_autostart();
    gchar *p = autostart_path();
    gboolean on = g_file_test(p, G_FILE_TEST_EXISTS);
    g_free(p);
    return on;
}

gboolean widget_autostart_show_main(void) {
    drop_legacy_autostart();
    gchar *p = autostart_path();
    gchar *txt = NULL;
    gboolean show = FALSE;
    if (g_file_get_contents(p, &txt, NULL, NULL))
        show = autostart_text_shows_main(txt);
    g_free(txt);
    g_free(p);
    return show;
}

static void autostart_write(gboolean show_main) {
    gchar *p = autostart_path();
    gchar *dir = g_path_get_dirname(p);
    g_mkdir_with_parents(dir, 0700);
    gchar *content = autostart_build_content(show_main);
    g_file_set_contents(p, content, -1, NULL);
    g_free(content);
    g_free(dir);
    g_free(p);
}

void widget_autostart_set_enabled(gboolean on) {
    if (!on) {
        gchar *p = autostart_path();
        g_unlink(p);
        g_free(p);
        return;
    }
    /* 重新打开自启时保留原先的「开机显示主界面」选择 */
    autostart_write(widget_autostart_show_main());
}

void widget_autostart_set_show_main(gboolean show) {
    /* 直接写 desktop：即使此前未开启自启，勾选「开机显示主界面」也等于启用自启 */
    autostart_write(show);
}

/* ---------- 每日待办 ---------- */

/* 桌面通知回调（tray 启动时注册；未注册时只更新界面不弹通知） */
void widget_set_notify_cb(GtkWidget *win, WidgetNotifyFn fn, void *data) {
    if (!win) return;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(win), "ctx");
    if (!ctx) return;
    ctx->notify_cb = fn;
    ctx->notify_data = data;
}

/* 「昨日未完成」提醒去重标记：每天最多弹一次，写文件跨重启记住 */
static gchar *todo_remind_path(void) {
    gchar *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    gchar *p = g_build_filename(dir, "todo-remind.txt", NULL);
    g_free(dir);
    return p;
}

static void todo_remind_load(struct WidgetCtx *ctx) {
    gchar *p = todo_remind_path();
    gchar *txt = NULL;
    if (g_file_get_contents(p, &txt, NULL, NULL) && txt) {
        char buf[16] = "";
        if (sscanf(txt, "%15s", buf) == 1 && todo_valid_date(buf))
            snprintf(ctx->overdue_notified, sizeof(ctx->overdue_notified), "%s", buf);
        g_free(txt);
    }
    g_free(p);
}

/* 今天若还没提醒过，且存在早于今天未完成的待办 → 弹一条桌面通知汇总。
 * 只在有通知回调时记录标记，避免无托盘环境（测试/离屏渲染）写状态文件。 */
static void maybe_notify_overdue(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->todos || !ctx->notify_cb) return;
    /* 悬窗外层 widget_refresh 已做过 todo_reload_if_changed，这里不再重复查 mtime */
    char today[16];
    todo_date_today(today, sizeof(today));
    if (strcmp(ctx->overdue_notified, today) == 0) return;
    char *body = todo_overdue_notification(ctx->todos, today);
    if (!body) return;
    /* 先发通知，回调确认发出去了再落去重标记。
     * 若回调返回 FALSE（如 libnotify 尚未初始化），这次不记，下次刷新
     * （30 秒后）还能补发，不会把当天的提醒白白吞掉。 */
    gboolean sent = ctx->notify_cb("藏汉双历 · 昨日待办未完成", body, ctx->notify_data);
    g_free(body);
    if (!sent) return;
    snprintf(ctx->overdue_notified, sizeof(ctx->overdue_notified), "%s", today);
    gchar *rp = todo_remind_path();
    gchar *rd = g_path_get_dirname(rp);
    g_mkdir_with_parents(rd, 0700);
    g_file_set_contents(rp, today, -1, NULL);
    g_free(rd);
    g_free(rp);
}

static gboolean todo_idle_cb(gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx) return G_SOURCE_REMOVE;
    ctx->todo_idle = 0;
    if (ctx->window) widget_refresh(ctx->window);
    return G_SOURCE_REMOVE;
}

static void queue_todo_refresh(struct WidgetCtx *ctx) {
    if (!ctx) return;
    if (!ctx->todo_idle) ctx->todo_idle = g_timeout_add(20, todo_idle_cb, ctx);
}

static void on_w_todo_check(GtkButton *b, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "tid");
    if (!ctx || !ctx->todos || !id) return;
    const TodoItem *it = todo_find_ptr(ctx->todos, id);
    if (!it) return;
    todo_set_done(ctx->todos, id, !it->done);
    queue_todo_refresh(ctx);
}

static void on_w_todo_click(GtkButton *b, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    const char *id = (const char *)g_object_get_data(G_OBJECT(b), "tid");
    if (!ctx || !ctx->todos || !id) return;
    /* 浮窗是 override-redirect 窗，不宜做模态窗的 transient parent */
    todo_detail_dialog(ctx->todos, id, NULL,
        (void (*)(void *))queue_todo_refresh, ctx);
}

static void on_w_todo_dlg_changed(void *data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    queue_todo_refresh(ctx);
}

static void on_w_todo_add(GtkButton *b, gpointer data) {
    (void)b;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->todos) return;
    if (!ctx->todo_dlg) {
        ctx->todo_dlg = tododlg_create(ctx->todos, on_w_todo_dlg_changed, ctx);
        tododlg_set_engine((TodoDlg *)ctx->todo_dlg, ctx->engine);
    }
    tododlg_present((TodoDlg *)ctx->todo_dlg, NULL, TRUE);
}

/* 把当日待办渲染进浮窗：每行左边是完成勾，右边是标题（悬停看概要）。
 * 三类任务统一列出，按类型着色，第三行显示期限。 */
static void render_todos(struct WidgetCtx *ctx, const TodoViewCfg *tvc) {
    if (!ctx || !ctx->todo_box) return;

    char today[16];
    todo_date_today(today, sizeof(today));
    char *cj = ctx->engine ? engine_cal_json(ctx->engine, today) : NULL;
    GPtrArray *arr = todo_list_for_date_full(ctx->todos, today, TRUE, cj);
    g_free(cj);

    /* 内容签名：列表/显示配置没变就不重建控件（30 秒定时刷新时不闪）。
     * 倒计时文字随小时变化，签名里带上当前小时。 */
    char hourkey[48];
    {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        snprintf(hourkey, sizeof(hourkey), "%04d%02d%02d%02d",
                 tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour);
    }
    char sig[128];
    guint32 h = g_str_hash(today);
    h = h * 31u + g_str_hash(hourkey);
    h = h * 31u + (guint32)(tvc ? (tvc->deadline_mode * 2 + tvc->precision) : 0);
    h = h * 31u + (guint32)(tvc ? tvc->title_wrap : 12);
    for (guint i = 0; i < arr->len; i++) {
        const TodoItem *it = g_ptr_array_index(arr, i);
        h = h * 31u + (guint32)it->done + (guint32)it->type;
        h = h * 31u + g_str_hash(it->title);
        h = h * 31u + g_str_hash(it->summary);
        h = h * 31u + g_str_hash(todoview_color_for(tvc, (int)it->type));
    }
    snprintf(sig, sizeof(sig), "%04x:%u", h, arr->len);
    if (strcmp(sig, ctx->todo_sig) == 0) {
        g_ptr_array_free(arr, TRUE);
        return;
    }
    snprintf(ctx->todo_sig, sizeof(ctx->todo_sig), "%s", sig);

    GList *ch = gtk_container_get_children(GTK_CONTAINER(ctx->todo_box));
    for (GList *i = ch; i; i = i->next) gtk_widget_destroy(GTK_WIDGET(i->data));
    g_list_free(ch);

    int done = 0;
    for (guint i = 0; i < arr->len; i++) {
        const TodoItem *it = g_ptr_array_index(arr, i);
        if (it->done) done++;
    }
    if (arr->len == 0) {
        GtkWidget *none = gtk_label_new("暂无待办");
        gtk_widget_set_name(none, "wtodoempty");
        gtk_label_set_xalign(GTK_LABEL(none), 0.0);
        gtk_box_pack_start(GTK_BOX(ctx->todo_box), none, FALSE, FALSE, 0);
        gtk_widget_show(none);
    }

    snprintf(ctx->todo_cnt, sizeof(ctx->todo_cnt), "完成 %d/%d", done, (int)arr->len);
    if (ctx->card_mode == 0)
        gtk_label_set_text(GTK_LABEL(ctx->todo_count), ctx->todo_cnt);
    if (arr->len > 0 && done == (int)arr->len)
        gtk_style_context_add_class(gtk_widget_get_style_context(ctx->todo_count), "all");
    else
        gtk_style_context_remove_class(gtk_widget_get_style_context(ctx->todo_count), "all");
    if (ctx->todo_count)
        gtk_widget_set_visible(ctx->todo_count, tvc ? tvc->show[TODOVIEW_SHOW_TODO_COUNT] : 1);

    for (guint i = 0; i < arr->len; i++) {
        const TodoItem *it = g_ptr_array_index(arr, i);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_widget_set_name(row, "wtodorow");

        GtkWidget *chk = gtk_button_new_with_label(it->done ? "✓" : "");
        gtk_widget_set_name(chk, "wtodocheck");
        if (it->done)
            gtk_style_context_add_class(gtk_widget_get_style_context(chk), "done");
        gtk_widget_set_valign(chk, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(chk, it->done ? "点击标记为未完成" : "点击标记为已完成");
        g_object_set_data_full(G_OBJECT(chk), "tid", g_strdup(it->id), g_free);
        g_signal_connect(chk, "clicked", G_CALLBACK(on_w_todo_check), ctx);
        gtk_box_pack_start(GTK_BOX(row), chk, FALSE, FALSE, 0);

        /* 标题 + 期限：默认同一行；仅当标题字数超过设定阈值时才把期限放到第二行 */
        int twrap = tvc ? tvc->title_wrap : 12;
        int tchars = (int)g_utf8_strlen(it->title, -1);
        gboolean stacked = (twrap > 0 && tchars > twrap);
        GtkWidget *mid = gtk_box_new(stacked ? GTK_ORIENTATION_VERTICAL
                                             : GTK_ORIENTATION_HORIZONTAL,
                                     stacked ? 0 : 5);
        GtkWidget *open = gtk_button_new_with_label(it->title);
        gtk_widget_set_name(open, "wtodotitle");
        GtkWidget *lab = gtk_bin_get_child(GTK_BIN(open));
        if (lab && GTK_IS_LABEL(lab)) {
            gtk_label_set_xalign(GTK_LABEL(lab), 0.0);
            gtk_label_set_ellipsize(GTK_LABEL(lab), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(lab),
                                          stacked ? 24 : (twrap > 0 ? twrap : 24));
        }
        /* 类型颜色：用户自定义，按类型给按钮加静态 class + provider */
        const char *color = todoview_color_for(tvc, (int)it->type);
        if (color && color[0]) {
            gchar *css = g_strdup_printf("* { color: %s; }", color);
            GtkCssProvider *p = gtk_css_provider_new();
            gtk_css_provider_load_from_data(p, css, -1, NULL);
            gtk_style_context_add_provider(gtk_widget_get_style_context(open),
                GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 4);
            g_object_unref(p);
            g_free(css);
        } else {
            /* 未自定义时用类型语义色，通过 name 区分 */
            gtk_widget_set_name(open,
                it->type == TODO_LONGTERM ? "wtodotitle-long" :
                it->type == TODO_RECURRING ? "wtodotitle-recur" : "wtodotitle");
        }
        if (it->done)
            gtk_style_context_add_class(gtk_widget_get_style_context(open), "done");
        gtk_widget_set_halign(open, GTK_ALIGN_START);
        {
            GString *tip = g_string_new(it->summary[0] ? it->summary : "点击查看详情");
            char *dl = todo_deadline_text(it, tvc ? tvc->deadline_mode : 0,
                                          tvc ? tvc->precision : 0);
            if (dl && dl[0]) g_string_append_printf(tip, "\n%s", dl);
            gtk_widget_set_tooltip_text(open, tip->str);
            g_string_free(tip, TRUE);
            g_free(dl);
        }
        g_object_set_data_full(G_OBJECT(open), "tid", g_strdup(it->id), g_free);
        g_signal_connect(open, "clicked", G_CALLBACK(on_w_todo_click), ctx);
        gtk_box_pack_start(GTK_BOX(mid), open, stacked ? FALSE : TRUE, TRUE, 0);

        if (tvc ? tvc->show[TODOVIEW_SHOW_DEADLINE] : 1) {
            char *dl = todo_deadline_text(it, tvc ? tvc->deadline_mode : 0,
                                          tvc ? tvc->precision : 0);
            GtkWidget *dlab = gtk_label_new(dl ? dl : "");
            gtk_widget_set_name(dlab, "wtododue");
            if (!stacked)
                gtk_style_context_add_class(gtk_widget_get_style_context(dlab), "inline");
            if (it->done)
                gtk_style_context_add_class(gtk_widget_get_style_context(dlab), "done");
            gtk_label_set_xalign(GTK_LABEL(dlab), 0.0);
            gtk_label_set_ellipsize(GTK_LABEL(dlab), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(dlab), 22);
            gtk_box_pack_start(GTK_BOX(mid), dlab, FALSE, FALSE, 0);
            g_free(dl);
        }
        gtk_box_pack_start(GTK_BOX(row), mid, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(ctx->todo_box), row, FALSE, FALSE, 0);
        gtk_widget_show_all(row);
    }
    g_ptr_array_free(arr, TRUE);
}

/* ---------- 浮窗「待办事项 / 备忘录」互斥切换卡片 ----------
 * 两个组件共用同一块位置（标题行 + 分隔线），点标题按钮即在二者间切换：
 * 点一下显示待办事项组件，再点一下显示备忘录组件。 */

static void on_w_memo_open(GtkButton *b, gpointer data);

/* 浮窗只列出最近改动的备忘录名称（不展示正文，避免长内容撑坏浮窗布局）；
 * 条数由 todoview.json 的 memo_show_count 控制（默认 5，0=不显示条目）。
 * 与待办标题一样单行省略，点击条目直达对应备忘录编辑。 */
static void render_memos(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->memo_box || !ctx->memos) return;
    memo_reload_if_changed(ctx->memos);
    const TodoViewCfg *tvc = todoview_get(ctx->tv);
    int limit = tvc ? tvc->memo_show_count : 5;
    limit = CLAMP(limit, 0, 20);
    int n = memo_count(ctx->memos);
    int *idx = g_new0(int, n > 0 ? n : 1);
    for (int i = 0; i < n; i++) idx[i] = i;
    /* 按最近改动降序（updated 为空时退回 created）；ISO 时间戳可直接字典序比较 */
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++) {
            const MemoItem *a = memo_get(ctx->memos, idx[i]);
            const MemoItem *b = memo_get(ctx->memos, idx[j]);
            const char *ta = a->updated[0] ? a->updated : a->created;
            const char *tb = b->updated[0] ? b->updated : b->created;
            if (strcmp(tb, ta) > 0) {
                int t = idx[i]; idx[i] = idx[j]; idx[j] = t;
            }
        }
    int take = n < limit ? n : limit;
    guint32 h = (guint32)take * 131u + (guint32)limit;
    char sig[128];
    for (int k = 0; k < take; k++) {
        const MemoItem *it = memo_get(ctx->memos, idx[k]);
        h = h * 31u + g_str_hash(it->id);
        h = h * 31u + g_str_hash(it->updated);
        h = h * 31u + g_str_hash(it->title);
    }
    snprintf(sig, sizeof(sig), "%04x:%d", h, take);
    snprintf(ctx->memo_cnt, sizeof(ctx->memo_cnt), "%d 条", n);
    if (strcmp(sig, ctx->memo_sig) == 0) { g_free(idx); return; }
    snprintf(ctx->memo_sig, sizeof(ctx->memo_sig), "%s", sig);

    GList *ch = gtk_container_get_children(GTK_CONTAINER(ctx->memo_box));
    for (GList *i = ch; i; i = i->next) gtk_widget_destroy(GTK_WIDGET(i->data));
    g_list_free(ch);

    if (take == 0 && n == 0) {
        GtkWidget *none = gtk_label_new("还没有备忘录，点「＋记一条」记录灵感");
        gtk_widget_set_name(none, "wtodoempty");
        gtk_label_set_xalign(GTK_LABEL(none), 0.0);
        gtk_box_pack_start(GTK_BOX(ctx->memo_box), none, FALSE, FALSE, 0);
        gtk_widget_show(none);
    }
    for (int k = 0; k < take; k++) {
        const MemoItem *it = memo_get(ctx->memos, idx[k]);
        GtkWidget *b = gtk_button_new_with_label(it->title[0] ? it->title : "（无标题）");
        gtk_widget_set_name(b, "wtodotitle");
        gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
        GtkWidget *lab = gtk_bin_get_child(GTK_BIN(b));
        if (lab && GTK_IS_LABEL(lab)) {
            gtk_label_set_xalign(GTK_LABEL(lab), 0.0);
            gtk_label_set_ellipsize(GTK_LABEL(lab), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(lab), 16);
        }
        char *tip = g_strdup_printf("%s\n修改：%s", it->title,
            it->updated[0] ? it->updated : (it->created[0] ? it->created : "—"));
        gtk_widget_set_tooltip_text(b, tip);
        g_free(tip);
        g_object_set_data_full(G_OBJECT(b), "mid", g_strdup(it->id), g_free);
        g_signal_connect(b, "clicked", G_CALLBACK(on_w_memo_open), ctx);
        gtk_box_pack_start(GTK_BOX(ctx->memo_box), b, FALSE, FALSE, 0);
        gtk_widget_show(b);
    }
    g_free(idx);
}

static void on_w_memo_open(GtkButton *b, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    (void)ctx;
    const char *id = g_object_get_data(G_OBJECT(b), "mid");
    memodlg_open_global_id(id);
}

static void update_card_header(struct WidgetCtx *ctx) {
    if (!ctx || !ctx->card_title) return;
    if (ctx->card_mode == 1) {
        gtk_button_set_label(GTK_BUTTON(ctx->card_title), "备忘录");
        gtk_widget_set_tooltip_text(ctx->card_title, "点击切换回待办事项组件");
        if (ctx->card_swap)
            gtk_widget_set_tooltip_text(ctx->card_swap, "切换到待办事项组件");
        if (ctx->card_add) {
            gtk_button_set_label(GTK_BUTTON(ctx->card_add), "＋记一条");
            gtk_widget_set_tooltip_text(ctx->card_add, "打开备忘录，新建一条随手记");
        }
        if (ctx->todo_count)
            gtk_label_set_text(GTK_LABEL(ctx->todo_count), ctx->memo_cnt[0] ? ctx->memo_cnt : "0 条");
    } else {
        gtk_button_set_label(GTK_BUTTON(ctx->card_title), "今日待办");
        gtk_widget_set_tooltip_text(ctx->card_title, "点击切换到备忘录组件");
        if (ctx->card_swap)
            gtk_widget_set_tooltip_text(ctx->card_swap, "切换到备忘录组件");
        if (ctx->card_add) {
            gtk_button_set_label(GTK_BUTTON(ctx->card_add), "＋添加");
            gtk_widget_set_tooltip_text(ctx->card_add, "打开待办事项管理，新建一条待办");
        }
        if (ctx->todo_count)
            gtk_label_set_text(GTK_LABEL(ctx->todo_count), ctx->todo_cnt[0] ? ctx->todo_cnt : "完成 0/0");
    }
}

static void on_card_switch(GtkButton *b, gpointer data) {
    (void)b;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx) return;
    ctx->card_mode = ctx->card_mode == 0 ? 1 : 0;
    update_card_header(ctx);
    const TodoViewCfg *tvc = todoview_get(ctx->tv);
    sync_todo_visibility(ctx, tvc);
    if (ctx->todo_count)
        gtk_widget_set_visible(ctx->todo_count,
            tvc ? tvc->show[TODOVIEW_SHOW_TODO_COUNT] : 1);
    if (ctx->auto_height && ctx->window && gtk_widget_get_realized(ctx->window))
        fit_window_height(ctx->window, TRUE);
}

static void on_card_add(GtkButton *b, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx) return;
    if (ctx->card_mode == 1) memodlg_open_global(TRUE);
    else on_w_todo_add(b, data);
}

/* 待办区域是否需要显示：今天有待办，或用户在设置里常显。
 * 标题行始终显示（点击可在待办 / 备忘录间切换，并随时新建），
 * 两个内容组件按当前 card_mode 互斥显示。 */
static void sync_todo_visibility(struct WidgetCtx *ctx, const TodoViewCfg *tvc) {
    if (!ctx) return;
    gboolean show = tvc ? tvc->show[TODOVIEW_SHOW_TODO] : TRUE;
    if (ctx->todo_section)
        gtk_widget_set_visible(ctx->todo_section, show && ctx->card_mode == 0);
    if (ctx->memo_section)
        gtk_widget_set_visible(ctx->memo_section, show && ctx->card_mode == 1);
    if (ctx->todo_sep)
        gtk_widget_set_visible(ctx->todo_sep,
            show && (!tvc || tvc->show[TODOVIEW_SHOW_SEP]));
}

/* ---------- 交互 ---------- */

static void on_menu_panel(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (ctx->open_panel) ctx->open_panel(ctx->open_panel_data);
}

static void on_menu_autostart(GtkMenuItem *i, gpointer data) {
    (void)i; (void)data;
    widget_autostart_set_enabled(!widget_autostart_enabled());
}

static void on_menu_reset(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    ctx->auto_height = FALSE;
    widget_reset_position();
    /* 位置和尺寸一起回到默认：先缩回自然尺寸再摆到右上角 */
    if (ctx->window) gtk_window_resize(GTK_WINDOW(ctx->window), 1, 1);
    widget_refresh(ctx->window);
    widget_place(ctx->window);
}

static void on_menu_quit(GtkMenuItem *i, gpointer data) {
    (void)i; (void)data;
    if (g_quit_cb) g_quit_cb(g_quit_data);
    else gtk_main_quit();
}

/* ---------- 浮窗高度：贴合内容 / 自动贴合 / 手动调整 ---------- */

static void on_menu_fit_height(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (ctx && ctx->window) fit_window_height(ctx->window, TRUE);
}

static void on_menu_auto_height(GtkCheckMenuItem *i, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->window) return;
    ctx->auto_height = gtk_check_menu_item_get_active(i);
    if (ctx->auto_height) {
        fit_window_height(ctx->window, TRUE);
    } else {
        gint x = 0, y = 0, w = 0, h = 0;
        gtk_window_get_position(GTK_WINDOW(ctx->window), &x, &y);
        gtk_window_get_size(GTK_WINDOW(ctx->window), &w, &h);
        save_state(x, y, w, h, FALSE, ctx->sticky);
    }
}

static void on_menu_auto_width(GtkCheckMenuItem *i, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->window || !ctx->wstyle) return;
    gboolean auto_w = gtk_check_menu_item_get_active(i);
    widgetstyle_set_width_mode(ctx->wstyle,
        auto_w ? WIDGET_WIDTH_AUTO : WIDGET_WIDTH_FIXED);
    if (auto_w) {
        fit_window_width(ctx->window, TRUE);
    } else {
        gint x = 0, y = 0, w = 0, h = 0;
        gtk_window_get_position(GTK_WINDOW(ctx->window), &x, &y);
        gtk_window_get_size(GTK_WINDOW(ctx->window), &w, &h);
        save_state(x, y, w, h, ctx->auto_height, ctx->sticky);
    }
}

static void on_height_scale(GtkRange *r, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->window) return;
    ctx->auto_height = FALSE;   /* 手动调整优先，关闭自动贴合 */
    gint nh = (gint)gtk_range_get_value(r);
    gint w = 0, h = 0, x = 0, y = 0;
    gtk_window_get_size(GTK_WINDOW(ctx->window), &w, &h);
    gtk_window_get_position(GTK_WINDOW(ctx->window), &x, &y);
    if (w <= 1) w = 208;
    gtk_window_resize(GTK_WINDOW(ctx->window), w, nh);
    save_state(x, y, w, nh, FALSE, ctx->sticky);
}

static void on_height_fit_btn(GtkButton *b, gpointer data) {
    (void)b;
    GtkRange *r = GTK_RANGE(data);
    struct WidgetCtx *ctx = (struct WidgetCtx *)g_object_get_data(G_OBJECT(r), "ctx");
    if (!ctx || !ctx->window) return;
    g_signal_handlers_block_by_func(r, on_height_scale, ctx);
    gtk_range_set_value(r, natural_height(ctx->window));
    g_signal_handlers_unblock_by_func(r, on_height_scale, ctx);
    on_height_scale(r, ctx);
}

static void on_menu_resize_height(GtkMenuItem *mi, gpointer data) {
    (void)mi;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->window) return;

    GtkWidget *dlg = gtk_dialog_new_with_buttons("调整浮窗高度", NULL, GTK_DIALOG_MODAL,
                                                 "完成", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_keep_above(GTK_WINDOW(dlg), TRUE);
    GtkWidget *ca = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(ca), 14);

    GtkWidget *hint = gtk_label_new(
        "拖动滑块调整浮窗高度，或点「贴合内容」去掉提示语下方的空白；改动即时保存。");
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(hint), 42);
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0);
    gtk_box_pack_start(GTK_BOX(ca), hint, FALSE, FALSE, 6);

    GtkWidget *scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL,
                                                WIDGET_MIN_H, WIDGET_MAX_H, 1);
    gtk_scale_set_draw_value(GTK_SCALE(scale), TRUE);
    gtk_scale_set_value_pos(GTK_SCALE(scale), GTK_POS_RIGHT);
    gtk_widget_set_size_request(scale, 260, -1);
    gint cur_h = 0, cur_w = 0;
    gtk_window_get_size(GTK_WINDOW(ctx->window), &cur_w, &cur_h);
    if (cur_h <= 1 || cur_h < WIDGET_MIN_H) cur_h = natural_height(ctx->window);
    gtk_range_set_value(GTK_RANGE(scale), CLAMP(cur_h, WIDGET_MIN_H, WIDGET_MAX_H));
    g_object_set_data(G_OBJECT(scale), "ctx", ctx);
    g_signal_connect(scale, "value-changed", G_CALLBACK(on_height_scale), ctx);
    gtk_box_pack_start(GTK_BOX(ca), scale, FALSE, FALSE, 8);

    GtkWidget *fitb = gtk_button_new_with_label("贴合内容");
    g_signal_connect(fitb, "clicked", G_CALLBACK(on_height_fit_btn), scale);
    gtk_box_pack_start(GTK_BOX(ca), fitb, FALSE, FALSE, 0);

    gtk_widget_show_all(dlg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

void widget_set_quit_cb(WidgetQuitFn fn, gpointer data) {
    g_quit_cb = fn;
    g_quit_data = data;
}

/* 隐藏浮窗：按「隐藏即面板挂靠」统一切到面板挂靠模式（写 click_action、
 * 冻结常驻位置、隐藏浮窗并同步托盘勾选），与顶栏/托盘/Panel 右键一致。 */
static void on_menu_hide(GtkMenuItem *i, gpointer data) {
    (void)i;
    (void)data;
    widget_set_panel_mode(TRUE);
}

/* 置顶开关（永远显示在其它窗口之上）。
 * 开启时用 override-redirect 让浮窗脱离 WM 堆叠管理，其它窗口（即使同样
 * 置顶）被点击/raise 也盖不到它，避免“被盖住再抬回”的闪烁；关闭时切回
 * 普通 managed 窗，恢复可被其它窗口正常遮挡的行为。 */
static void on_menu_keep_above(GtkCheckMenuItem *i, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    ctx->keep_above = gtk_check_menu_item_get_active(i);
    if (!ctx->window) return;
    GdkWindow *gw = gtk_widget_get_window(ctx->window);
    if (gw) gdk_window_set_override_redirect(gw, ctx->keep_above ? TRUE : FALSE);
    gtk_window_set_keep_above(GTK_WINDOW(ctx->window), ctx->keep_above);
    if (ctx->keep_above && gw) gdk_window_raise(gw);
}

/* 所有工作区显示（sticky）：除向 WM 发 stick/unstick 外，还按当前桌面
 * 立即应用可见性并落盘，使未勾选时切工作区真的会跟着隐藏。 */
static void on_menu_sticky(GtkCheckMenuItem *i, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    ctx->sticky = gtk_check_menu_item_get_active(i);
    if (!ctx->window) return;
    if (ctx->sticky) gtk_window_stick(GTK_WINDOW(ctx->window));
    else gtk_window_unstick(GTK_WINDOW(ctx->window));
    apply_desktop_visibility(ctx);
    gint x = 0, y = 0, w = 0, h = 0;
    gtk_window_get_position(GTK_WINDOW(ctx->window), &x, &y);
    gtk_window_get_size(GTK_WINDOW(ctx->window), &w, &h);
    save_state(x, y, w, h, ctx->auto_height, ctx->sticky);
}

/* 提示语频率快捷切换（右键菜单：每秒 / 每分钟 / 每小时 / 每天） */
static void on_menu_quote_unit(GtkCheckMenuItem *i, gpointer data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->quotes) return;
    if (!gtk_check_menu_item_get_active(i)) return;
    QuotesUnit u = (QuotesUnit)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(i), "unit"));
    quotes_set_unit(ctx->quotes, u);
    quotes_set_value(ctx->quotes, 1);
    quotes_save(ctx->quotes);
    widget_refresh(ctx->window);
}

/* 换一条提示语：把游标往后拨一格，立即可见 */
static void on_menu_quote_next(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx->quotes || !ctx->lab_quote) return;
    g_free(ctx->preview_text);
    ctx->preview_text = NULL;
    g_free(ctx->preview_meta);
    ctx->preview_meta = NULL;
    quotes_rotate(ctx->quotes);
    char *q = NULL, *src = NULL, *aut = NULL;
    q = quotes_pick_ex(ctx->quotes, &src, &aut);
    gchar *meta = widget_format_quote_meta(src, aut);
    show_quote_text(ctx, q ? q : "", meta);
    g_free(meta);
    free(q); free(src); free(aut);
}

/* 打开「提示语管理」图形界面 */
static void on_quote_dlg_changed(void *data) {
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->window) return;
    /* 编辑/保存后恢复正常轮换，清掉上一次的临时预览 */
    g_free(ctx->preview_text);
    ctx->preview_text = NULL;
    g_free(ctx->preview_meta);
    ctx->preview_meta = NULL;
    widget_refresh(ctx->window);
}

/* 提示语管理对话框点「预览」：把选中/当前条目连同作品/出处与作者送到浮窗展示 */
static void on_quote_preview(const char *text, const char *source,
                             const char *author, const QuotesStyle *style,
                             void *data) {
    (void)style;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (ctx && ctx->window)
        widget_preview_quote_with_meta(ctx->window, text, source, author);
}

static void on_menu_quote_manage(GtkMenuItem *i, gpointer data) {
    (void)i;
    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx || !ctx->quotes) return;
    if (!ctx->quote_dlg) {
        ctx->quote_dlg = quotedlg_create(ctx->quotes, on_quote_dlg_changed, ctx);
        quotedlg_set_preview_cb2((QuoteDlg *)ctx->quote_dlg, on_quote_preview, ctx);
    }
    /* 每次打开前重新载入，避免外部改过文件后界面还是旧的 */
    quotedlg_reload(ctx->quote_dlg);
    quotedlg_present(ctx->quote_dlg);
}

static void on_menu_todo_manage(GtkMenuItem *i, gpointer data) {
    (void)i;
    on_w_todo_add(NULL, data);
}

static void on_menu_memo_manage(GtkMenuItem *i, gpointer data) {
    (void)i; (void)data;
    memodlg_open_global(FALSE);
}

static void popup_menu(struct WidgetCtx *ctx, GdkEventButton *e) {
    GtkWidget *menu = gtk_menu_new();

    GtkWidget *it = gtk_menu_item_new_with_label("查看详情");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_panel), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    GtkWidget *ck = gtk_check_menu_item_new_with_label("开机自动启动");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ck), widget_autostart_enabled());
    g_signal_connect(ck, "activate", G_CALLBACK(on_menu_autostart), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), ck);

    it = gtk_menu_item_new_with_label("重置位置与大小");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_reset), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    /* -- 浮窗高度 -- */
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    it = gtk_menu_item_new_with_label("贴合内容高度");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_fit_height), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    GtkWidget *ckh = gtk_check_menu_item_new_with_label("自动贴合内容高度");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ckh), ctx->auto_height);
    g_signal_connect(ckh, "toggled", G_CALLBACK(on_menu_auto_height), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), ckh);

    it = gtk_menu_item_new_with_label("调整浮窗高度…");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_resize_height), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    /* -- 浮窗宽度 -- */
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    GtkWidget *ckw = gtk_check_menu_item_new_with_label("自动贴合提示语宽度");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ckw),
        ctx->wstyle && widgetstyle_width_mode(ctx->wstyle) == WIDGET_WIDTH_AUTO);
    g_signal_connect(ckw, "toggled", G_CALLBACK(on_menu_auto_width), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), ckw);

    /* -- 窗口行为 -- */
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    GtkWidget *ck2 = gtk_check_menu_item_new_with_label("始终置顶");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ck2), ctx->keep_above);
    /* 用 toggled 而不是 activate：点菜单时 GTK 先切换勾选状态再发 activate，
     * 但键盘/程序化切换不一定发 activate，toggled 能确保状态永不脱节。 */
    g_signal_connect(ck2, "toggled", G_CALLBACK(on_menu_keep_above), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), ck2);

    GtkWidget *ck3 = gtk_check_menu_item_new_with_label("所有工作区显示");
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ck3), ctx->sticky);
    g_signal_connect(ck3, "toggled", G_CALLBACK(on_menu_sticky), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), ck3);

    it = gtk_menu_item_new_with_label("隐藏浮窗（托盘可恢复）");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_hide), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    /* -- 提示语 -- */
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    GtkWidget *qsub = gtk_menu_item_new_with_label("提示语");
    GtkWidget *qmenu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(qsub), qmenu);

    /* 更新频率快捷档：每秒 / 每分钟 / 每小时 / 每天（更细的数值在管理界面里调） */
    static const struct { const char *lab; QuotesUnit u; } units[] = {
        {"每秒更新",   QUOTES_UNIT_SEC},
        {"每分钟更新", QUOTES_UNIT_MIN},
        {"每小时更新", QUOTES_UNIT_HOUR},
        {"每天更新",   QUOTES_UNIT_DAY},
    };
    GSList *ug = NULL;
    for (int i = 0; i < 4; i++) {
        GtkWidget *ur = gtk_radio_menu_item_new_with_label(ug, units[i].lab);
        ug = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(ur));
        g_object_set_data(G_OBJECT(ur), "unit", GINT_TO_POINTER((int)units[i].u));
        /* 选中的档取「当前单位且数值为 1」；数值不为 1 时不高亮任何一档。
         * 必须先 set_active 再 connect，否则构建菜单就会触发 toggled 回调。 */
        gboolean sel = ctx->quotes && quotes_get_unit(ctx->quotes) == units[i].u &&
                       quotes_get_value(ctx->quotes) == 1;
        if (sel) gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ur), TRUE);
        g_signal_connect(ur, "toggled", G_CALLBACK(on_menu_quote_unit), ctx);
        gtk_menu_shell_append(GTK_MENU_SHELL(qmenu), ur);
    }

    gtk_menu_shell_append(GTK_MENU_SHELL(qmenu), gtk_separator_menu_item_new());

    GtkWidget *qn = gtk_menu_item_new_with_label("换一条");
    g_signal_connect(qn, "activate", G_CALLBACK(on_menu_quote_next), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(qmenu), qn);

    GtkWidget *qm = gtk_menu_item_new_with_label("管理提示语…");
    g_signal_connect(qm, "activate", G_CALLBACK(on_menu_quote_manage), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(qmenu), qm);

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), qsub);

    /* -- 待办 / 备忘录 -- */
    it = gtk_menu_item_new_with_label("待办事项…");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_todo_manage), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    it = gtk_menu_item_new_with_label("备忘录…");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_memo_manage), ctx);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    if (g_open_cfg_cb) {
        it = gtk_menu_item_new_with_label("桌面浮窗配置…");
        g_signal_connect_swapped(it, "activate", G_CALLBACK(g_open_cfg_cb),
                                 g_open_cfg_data);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    }

    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());

    it = gtk_menu_item_new_with_label("关闭（退出程序）");
    g_signal_connect(it, "activate", G_CALLBACK(on_menu_quit), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);

    gtk_widget_show_all(menu);
    gtk_menu_popup_at_pointer(GTK_MENU(menu), (GdkEvent *)e);
}

/* 边缘拖拽调整大小：靠近窗口边缘 8px 内按下左键进入 resize 模式 */
#define RESIZE_MARGIN 8

static gint hit_resize_edge(GtkWidget *win, gdouble x, gdouble y) {
    gint w = gtk_widget_get_allocated_width(win);
    gint h = gtk_widget_get_allocated_height(win);
    if (w <= 0 || h <= 0) return 0;
    gint edge = 0;
    if (x <= RESIZE_MARGIN) edge |= 1;               /* 左 */
    if (x >= w - RESIZE_MARGIN) edge |= 2;           /* 右 */
    if (y <= RESIZE_MARGIN) edge |= 4;               /* 上 */
    if (y >= h - RESIZE_MARGIN) edge |= 8;           /* 下 */
    /* 四角不算：避免与双击打开详情冲突过大，角落仍按拖边处理即可 */
    return edge;
}

static const gchar *cursor_for_edge(gint edge) {
    switch (edge) {
    case 1: case 2: return "ew-resize";
    case 4: case 8: return "ns-resize";
    case 1 | 4: case 2 | 8: return "nwse-resize";
    case 2 | 4: case 1 | 8: return "nesw-resize";
    default: return NULL;
    }
}

/* 按鼠标相对窗口边缘的位置设置调整大小光标 */
static void update_resize_cursor(GtkWidget *win, gint edge) {
    if (!win) return;
    GdkWindow *gw = gtk_widget_get_window(win);
    if (!gw) return;
    GdkDisplay *disp = gdk_window_get_display(gw);
    const gchar *name = edge ? cursor_for_edge(edge) : NULL;
    GdkCursor *cur = name ? gdk_cursor_new_from_name(disp, name) : NULL;
    gdk_window_set_cursor(gw, cur);
    if (cur) g_object_unref(cur);
}

static gboolean on_button_press(GtkWidget *w, GdkEventButton *e, gpointer data) {
    (void)data;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(w), "ctx");
    if (!ctx) return FALSE;

    if (e->button == 1) {
        /* 边缘优先：按住窗口边缘拖拽大小；双击仍只用于打开详情 */
        gint edge = hit_resize_edge(w, e->x, e->y);
        if (edge != 0 && e->type != GDK_2BUTTON_PRESS) {
            ctx->dragging = FALSE;
            ctx->resizing = TRUE;
            ctx->resize_edge = edge;
            ctx->resize_root_x = (gint)e->x_root;
            ctx->resize_root_y = (gint)e->y_root;
            gtk_window_get_position(GTK_WINDOW(w), &ctx->resize_win_x, &ctx->resize_win_y);
            gtk_window_get_size(GTK_WINDOW(w), &ctx->resize_w, &ctx->resize_h);
            if (ctx->resize_w <= 1) ctx->resize_w = gtk_widget_get_allocated_width(w);
            if (ctx->resize_h <= 1) ctx->resize_h = gtk_widget_get_allocated_height(w);
            ctx->resize_new_x = ctx->resize_win_x;
            ctx->resize_new_y = ctx->resize_win_y;
            ctx->resize_new_w = ctx->resize_w;
            ctx->resize_new_h = ctx->resize_h;
            return TRUE;
        }
        if (e->type == GDK_2BUTTON_PRESS) {
            ctx->dragging = FALSE;
            ctx->resizing = FALSE;
            if (ctx->open_panel) ctx->open_panel(ctx->open_panel_data);
            return TRUE;
        }
        ctx->dragging = TRUE;
        ctx->resizing = FALSE;
        ctx->moved = FALSE;
        ctx->press_root_x = (gint)e->x_root;
        ctx->press_root_y = (gint)e->y_root;
        gtk_window_get_position(GTK_WINDOW(w), &ctx->press_win_x, &ctx->press_win_y);
        ctx->drag_new_x = ctx->press_win_x;
        ctx->drag_new_y = ctx->press_win_y;
        return TRUE;
    }
    if (e->button == 3) {
        ctx->dragging = FALSE;
        ctx->resizing = FALSE;
        popup_menu(ctx, e);
        return TRUE;
    }
    return FALSE;
}

static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer data) {
    (void)data;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(w), "ctx");
    if (!ctx) return FALSE;

    if (ctx->resizing) {
        if (!(e->state & GDK_BUTTON1_MASK)) { ctx->resizing = FALSE; return FALSE; }
        gint dx = (gint)e->x_root - ctx->resize_root_x;
        gint dy = (gint)e->y_root - ctx->resize_root_y;
        gint nx = ctx->resize_win_x, ny = ctx->resize_win_y;
        gint nw = ctx->resize_w, nh = ctx->resize_h;
        if (ctx->resize_edge & 1) { nw = ctx->resize_w - dx; nx = ctx->resize_win_x + dx; }
        if (ctx->resize_edge & 2) { nw = ctx->resize_w + dx; }
        if (ctx->resize_edge & 4) { nh = ctx->resize_h - dy; ny = ctx->resize_win_y + dy; }
        if (ctx->resize_edge & 8) { nh = ctx->resize_h + dy; }

        /* 限制范围：左边/上边被拉小到下限时，位置不能继续往右/下跑 */
        if (nw < WIDGET_MIN_W) {
            if (ctx->resize_edge & 1) nx = ctx->resize_win_x + (ctx->resize_w - WIDGET_MIN_W);
            nw = WIDGET_MIN_W;
        }
        if (nh < WIDGET_MIN_H) {
            if (ctx->resize_edge & 4) ny = ctx->resize_win_y + (ctx->resize_h - WIDGET_MIN_H);
            nh = WIDGET_MIN_H;
        }
        /* 人工拖拽宽度不受自动宽度的 width_min/width_max 限制，仅以所在
         * 显示器工作区宽度为物理上限，防止把窗口拖出屏幕。 */
        gint max_w = WIDGET_MAX_W;
        GdkRectangle wa;
        if (window_workarea(w, ctx->resize_win_x, ctx->resize_win_y,
                            ctx->resize_w, ctx->resize_h, &wa) && wa.width > 0)
            max_w = MAX(WIDGET_MIN_W, wa.width);
        if (max_w < WIDGET_MAX_W) max_w = WIDGET_MAX_W;
        if (nw > max_w) {
            if (ctx->resize_edge & 1) nx = ctx->resize_win_x + (ctx->resize_w - max_w);
            nw = max_w;
        }
        if (nh > WIDGET_MAX_H) {
            if (ctx->resize_edge & 4) ny = ctx->resize_win_y + (ctx->resize_h - WIDGET_MAX_H);
            nh = WIDGET_MAX_H;
        }
        ctx->resize_new_x = nx;
        ctx->resize_new_y = ny;
        ctx->resize_new_w = nw;
        ctx->resize_new_h = nh;
        if (nx != ctx->resize_win_x || ny != ctx->resize_win_y)
            gtk_window_move(GTK_WINDOW(w), nx, ny);
        sync_quote_width(ctx, nw);
        gtk_window_resize(GTK_WINDOW(w), nw, nh);
        return TRUE;
    }

    if (!ctx->dragging) {
        /* 没按键：靠近边缘时换成调整大小光标，给出可拖拽的提示 */
        gint edge = hit_resize_edge(w, e->x, e->y);
        update_resize_cursor(w, edge);
        return FALSE;
    }
    if (!(e->state & GDK_BUTTON1_MASK)) { ctx->dragging = FALSE; return FALSE; }

    gint dx = (gint)e->x_root - ctx->press_root_x;
    gint dy = (gint)e->y_root - ctx->press_root_y;
    if (!ctx->moved && (abs(dx) > 3 || abs(dy) > 3)) ctx->moved = TRUE;
    if (ctx->moved) {
        gint nx = ctx->press_win_x + dx, ny = ctx->press_win_y + dy;
        snap_to_monitor(w, &nx, &ny);
        ctx->drag_new_x = nx;
        ctx->drag_new_y = ny;
        gtk_window_move(GTK_WINDOW(w), nx, ny);
    }
    return TRUE;
}

static gboolean on_release(GtkWidget *w, GdkEventButton *e, gpointer data) {
    (void)data;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(w), "ctx");
    if (!ctx || e->button != 1) return FALSE;
    if (ctx->resizing) {
        ctx->resizing = FALSE;
        /* 手动拖边缘改尺寸优先：关闭自动贴合高度，避免下次刷新又缩回去 */
        ctx->auto_height = FALSE;
        /* 拖过左右边缘改宽时，自动从「自动贴合宽度」切到「固定宽度」，
         * 并把拖拽结果写入 widget.pos，使该宽度一直保持、重启后仍然生效。 */
        if ((ctx->resize_edge & 3) && ctx->wstyle &&
            widgetstyle_width_mode(ctx->wstyle) == WIDGET_WIDTH_AUTO)
            widgetstyle_set_width_mode(ctx->wstyle, WIDGET_WIDTH_FIXED);
        /* 保存拖拽目标尺寸：gtk_window_resize 是异步的，松手瞬间查询可能还是旧值 */
        gint x = ctx->resize_new_x, y = ctx->resize_new_y;
        gint ww = ctx->resize_new_w, hh = ctx->resize_new_h;
        if (ww > 0 && hh > 0) save_state(x, y, ww, hh, FALSE, ctx->sticky);
        update_resize_cursor(w, 0);
        return TRUE;
    }
    if (ctx->dragging && ctx->moved) {
        gint x = ctx->drag_new_x, y = ctx->drag_new_y, ww = 0, hh = 0;
        gtk_window_get_size(GTK_WINDOW(w), &ww, &hh);
        /* 松手时再确认一次吸附：位置以上一次 motion 的吸附结果为准，
         * 最后一次移动和松手之间可能还差一点距离 */
        snap_to_monitor(w, &x, &y);
        gtk_window_move(GTK_WINDOW(w), x, y);
        save_state(x, y, ww, hh, ctx->auto_height, ctx->sticky);
    }
    ctx->dragging = FALSE;
    return TRUE;
}

/* ---------- 创建 ---------- */

/* 窗口销毁时释放提示语上下文（ctx 本身由 g_object_set_data_full 的 g_free 释放） */
static void on_widget_destroy(GtkWidget *w, gpointer data) {

    struct WidgetCtx *ctx = (struct WidgetCtx *)data;
    if (!ctx) return;
    if (ctx->above_timer) { g_source_remove(ctx->above_timer); ctx->above_timer = 0; }
    if (ctx->fit_idle) { g_source_remove(ctx->fit_idle); ctx->fit_idle = 0; }
    if (ctx->quote_timer) { g_source_remove(ctx->quote_timer); ctx->quote_timer = 0; }
    if (ctx->quote_dlg) {
        quotedlg_destroy((QuoteDlg *)ctx->quote_dlg);
        ctx->quote_dlg = NULL;
    }
    if (ctx->todo_idle) { g_source_remove(ctx->todo_idle); ctx->todo_idle = 0; }
    if (ctx->todo_dlg) {
        tododlg_destroy((TodoDlg *)ctx->todo_dlg);
        ctx->todo_dlg = NULL;
    }
    if (ctx->todos) { todo_free(ctx->todos); ctx->todos = NULL; }
    if (ctx->tv) { todoview_free(ctx->tv); ctx->tv = NULL; }
    if (ctx->memos) { memo_free(ctx->memos); ctx->memos = NULL; }
    if (ctx->quote_css) {
        GdkScreen *scr = ctx->window ? gtk_widget_get_screen(ctx->window) : NULL;
        if (scr && gdk_screen_get_default() == scr)
            gtk_style_context_remove_provider_for_screen(scr,
                GTK_STYLE_PROVIDER(ctx->quote_css));
        g_object_unref(ctx->quote_css);
        ctx->quote_css = NULL;
    }
    g_free(ctx->quote_css_text);
    ctx->quote_css_text = NULL;
    if (ctx->fest_css) {
        GdkScreen *scr = ctx->window ? gtk_widget_get_screen(ctx->window) : NULL;
        if (scr && gdk_screen_get_default() == scr)
            gtk_style_context_remove_provider_for_screen(scr,
                GTK_STYLE_PROVIDER(ctx->fest_css));
        g_object_unref(ctx->fest_css);
        ctx->fest_css = NULL;
    }
    g_free(ctx->fest_css_text);
    ctx->fest_css_text = NULL;
    if (ctx->fest_lab_css) {
        GdkScreen *scr = ctx->window ? gtk_widget_get_screen(ctx->window) : NULL;
        if (scr && gdk_screen_get_default() == scr)
            gtk_style_context_remove_provider_for_screen(scr,
                GTK_STYLE_PROVIDER(ctx->fest_lab_css));
        g_object_unref(ctx->fest_lab_css);
        ctx->fest_lab_css = NULL;
    }
    g_free(ctx->fest_lab_css_text);
    ctx->fest_lab_css_text = NULL;
    if (ctx->theme_css) {
        GdkScreen *scr = ctx->window ? gtk_widget_get_screen(ctx->window) : NULL;
        if (scr && gdk_screen_get_default() == scr)
            gtk_style_context_remove_provider_for_screen(scr,
                GTK_STYLE_PROVIDER(ctx->theme_css));
        g_object_unref(ctx->theme_css);
        ctx->theme_css = NULL;
    }
    g_free(ctx->theme_css_text);
    ctx->theme_css_text = NULL;
    if (ctx->wstyle_css) {
        GdkScreen *scr = ctx->window ? gtk_widget_get_screen(ctx->window) : NULL;
        if (scr && gdk_screen_get_default() == scr)
            gtk_style_context_remove_provider_for_screen(scr,
                GTK_STYLE_PROVIDER(ctx->wstyle_css));
        g_object_unref(ctx->wstyle_css);
        ctx->wstyle_css = NULL;
    }
    g_free(ctx->wstyle_css_text);
    ctx->wstyle_css_text = NULL;
    if (ctx->wstyle) { widgetstyle_free(ctx->wstyle); ctx->wstyle = NULL; }
    if (ctx->fest) { feststyle_free(ctx->fest); ctx->fest = NULL; }
    if (ctx->jieqi) { jieqi_free(ctx->jieqi); ctx->jieqi = NULL; }
    g_free(ctx->preview_text);
    ctx->preview_text = NULL;
    g_free(ctx->preview_meta);
    ctx->preview_meta = NULL;
    if (ctx->quotes) { quotes_free(ctx->quotes); ctx->quotes = NULL; }
    g_live_widgets = g_slist_remove(g_live_widgets, w);
}

GtkWidget *widget_create(Engine *engine, WidgetOpenPanelFn open_panel, gpointer userdata) {
    /* 启动即清一次改名前遗留的自启动项。不能只挂在 autostart_enabled() 里 ——
     * 那个函数只在右键菜单展开时才跑，用户不点菜单就永远清不到。 */
    drop_legacy_autostart();

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_type_hint(GTK_WINDOW(win), GDK_WINDOW_TYPE_HINT_UTILITY);
    gtk_window_set_decorated(GTK_WINDOW(win), FALSE);
    /* 必须可调整（resizable=TRUE），否则 gtk_window_resize 与边缘拖拽都会被忽略；
     * 无边框窗口自己处理边缘拖拽，见 on_button_press / on_motion。 */
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(win), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(win), TRUE);
    gtk_window_set_keep_above(GTK_WINDOW(win), TRUE);
    gtk_window_set_accept_focus(GTK_WINDOW(win), FALSE);

    struct WidgetCtx *ctx = g_new0(struct WidgetCtx, 1);
    ctx->engine = engine;
    ctx->window = win;
    ctx->open_panel = open_panel;
    ctx->open_panel_data = userdata;
    ctx->keep_above = TRUE;   /* 创建时已 set_keep_above(TRUE) */
    load_flags(&ctx->auto_height, &ctx->sticky);
    ctx->home_desktop = x11_root_cardinal("_NET_CURRENT_DESKTOP");
    ctx->user_hidden = FALSE;
    ctx->desktop_hidden = FALSE;
    ctx->quotes = quotes_new(quotes_default_path());
    ctx->fest = feststyle_new(NULL);
    ctx->wstyle = widgetstyle_new(NULL);
    ctx->jieqi = jieqi_new(NULL);
    ctx->todos = todo_new(NULL);
    ctx->tv = todoview_new(NULL);
    ctx->memos = memo_new(NULL);
    ctx->card_mode = 0;
    todo_remind_load(ctx);
    g_object_set_data_full(G_OBJECT(win), "ctx", ctx, g_free);

    /* 透明背景 + 圆角（仅在有合成器时启用，否则退回不透明） */
    GdkScreen *screen = gtk_widget_get_screen(win);
    gboolean composited = screen && gdk_screen_is_composited(screen);
    if (composited) {
        GdkVisual *visual = gdk_screen_get_rgba_visual(screen);
        if (visual) {
            gtk_widget_set_visual(win, visual);
            gtk_widget_set_app_paintable(win, TRUE);
        } else {
            composited = FALSE;
        }
    }

    GtkWidget *frame = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(frame, "widget");
    gtk_container_add(GTK_CONTAINER(win), frame);

    /* 左侧藏红竖条（用 GtkBox 才能吃到 CSS 背景） */
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(bar, "accent");
    gtk_widget_set_size_request(bar, 3, -1);
    gtk_box_pack_start(GTK_BOX(frame), bar, FALSE, FALSE, 0);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_name(box, "inner");
    gtk_box_pack_start(GTK_BOX(frame), box, TRUE, TRUE, 0);
    ctx->inner_box = box;

    /* 六个可自定义上下次序的模块：公历 / 农历 / 藏历 / 节日 / 待办 / 提示语 */
    ctx->lab_solar = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_solar, "wsolar");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_solar), 0.0);
    ctx->block[WIDGET_BLOCK_SOLAR] = ctx->lab_solar;

    ctx->lab_lunar = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_lunar, "wlunar");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_lunar), 0.0);
    ctx->block[WIDGET_BLOCK_LUNAR] = ctx->lab_lunar;

    ctx->lab_tibetan = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_tibetan, "wtibetan");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_tibetan), 0.0);
    ctx->block[WIDGET_BLOCK_TIBETAN] = ctx->lab_tibetan;

    /* 节日模块：分隔线 + 节日行 + 节气行 */
    GtkWidget *fest_block = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(fest_block, "wblockfest");
    ctx->sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_name(ctx->sep, "wsep");
    gtk_box_pack_start(GTK_BOX(fest_block), ctx->sep, FALSE, FALSE, 2);

    ctx->fest_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    gtk_widget_set_name(ctx->fest_row, "wfestrow");
    ctx->fest_icon = gtk_image_new();
    gtk_widget_set_name(ctx->fest_icon, "wfestic");
    gtk_box_pack_start(GTK_BOX(ctx->fest_row), ctx->fest_icon, FALSE, FALSE, 0);
    ctx->lab_fest = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_fest, "wfest");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_fest), 0.0);
    gtk_label_set_ellipsize(GTK_LABEL(ctx->lab_fest), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(ctx->lab_fest), 22);
    gtk_box_pack_start(GTK_BOX(ctx->fest_row), ctx->lab_fest, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(fest_block), ctx->fest_row, FALSE, FALSE, 0);
    ctx->fest_extra = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(ctx->fest_extra, "wfestextra");
    gtk_widget_set_no_show_all(ctx->fest_extra, TRUE);
    gtk_box_pack_start(GTK_BOX(fest_block), ctx->fest_extra, FALSE, FALSE, 0);

    /* 二十四节气行：统一风格小图标 + 名称（颜色随类别设置） */
    ctx->jieqi_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    gtk_widget_set_name(ctx->jieqi_row, "wjieqiraw");
    ctx->jieqi_img = gtk_image_new();
    gtk_widget_set_name(ctx->jieqi_img, "wjieqiic");
    gtk_box_pack_start(GTK_BOX(ctx->jieqi_row), ctx->jieqi_img, FALSE, FALSE, 0);
    ctx->lab_jieqi = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_jieqi, "wjieqi");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_jieqi), 0.0);
    gtk_label_set_ellipsize(GTK_LABEL(ctx->lab_jieqi), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(ctx->lab_jieqi), 22);
    gtk_box_pack_start(GTK_BOX(ctx->jieqi_row), ctx->lab_jieqi, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(fest_block), ctx->jieqi_row, FALSE, FALSE, 0);
    ctx->block[WIDGET_BLOCK_FEST] = fest_block;

    /* 待办 / 备忘录切换模块：分隔线 + 可点击标题行 + 两个互斥内容组件 */
    GtkWidget *todo_block = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(todo_block, "wblocktodo");
    ctx->todo_sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_name(ctx->todo_sep, "wsep");
    gtk_box_pack_start(GTK_BOX(todo_block), ctx->todo_sep, FALSE, FALSE, 2);

    GtkWidget *thead = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    /* 行首独立圆形「⇄」交换图标，风格与圆形小图标一致；点击切换组件 */
    ctx->card_swap = gtk_button_new_with_label("⇄");
    gtk_widget_set_name(ctx->card_swap, "wcardswapbtn");
    gtk_widget_set_tooltip_text(ctx->card_swap, "在待办事项与备忘录之间切换");
    gtk_button_set_relief(GTK_BUTTON(ctx->card_swap), GTK_RELIEF_NONE);
    g_signal_connect(ctx->card_swap, "clicked", G_CALLBACK(on_card_switch), ctx);
    gtk_box_pack_start(GTK_BOX(thead), ctx->card_swap, FALSE, FALSE, 0);
    ctx->card_title = gtk_button_new_with_label("今日待办");
    gtk_widget_set_name(ctx->card_title, "wtodohdrbtn");
    gtk_widget_set_tooltip_text(ctx->card_title, "点击切换到备忘录组件");
    gtk_button_set_relief(GTK_BUTTON(ctx->card_title), GTK_RELIEF_NONE);
    gtk_label_set_xalign(GTK_LABEL(gtk_bin_get_child(GTK_BIN(ctx->card_title))), 0.0);
    g_signal_connect(ctx->card_title, "clicked", G_CALLBACK(on_card_switch), ctx);
    gtk_box_pack_start(GTK_BOX(thead), ctx->card_title, FALSE, FALSE, 0);
    ctx->todo_count = gtk_label_new("");
    gtk_widget_set_name(ctx->todo_count, "wtodocount");
    gtk_box_pack_start(GTK_BOX(thead), ctx->todo_count, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(thead), gtk_label_new(""), TRUE, TRUE, 0);
    ctx->card_add = gtk_button_new_with_label("＋添加");
    gtk_widget_set_name(ctx->card_add, "wtodoadd");
    gtk_widget_set_tooltip_text(ctx->card_add, "打开待办事项管理，新建一条待办");
    g_signal_connect(ctx->card_add, "clicked", G_CALLBACK(on_card_add), ctx);
    gtk_box_pack_end(GTK_BOX(thead), ctx->card_add, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(todo_block), thead, FALSE, FALSE, 0);

    ctx->todo_section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_name(ctx->todo_section, "wtodos");
    ctx->todo_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_name(ctx->todo_box, "wtodolist");
    gtk_box_pack_start(GTK_BOX(ctx->todo_section), ctx->todo_box, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(todo_block), ctx->todo_section, FALSE, FALSE, 0);

    ctx->memo_section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_name(ctx->memo_section, "wmemos");
    ctx->memo_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_name(ctx->memo_box, "wmemolist");
    gtk_box_pack_start(GTK_BOX(ctx->memo_section), ctx->memo_box, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(todo_block), ctx->memo_section, FALSE, FALSE, 0);
    ctx->block[WIDGET_BLOCK_TODO] = todo_block;

    /* 提示语模块：分隔线 + 正文 + 出处/作者（均居中） */
    GtkWidget *quote_block = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(quote_block, "wblockquote");
    ctx->quote_sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_name(ctx->quote_sep, "wsep");
    gtk_box_pack_start(GTK_BOX(quote_block), ctx->quote_sep, FALSE, FALSE, 2);

    ctx->quote_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(ctx->quote_box, "wquotebox");
    ctx->lab_quote = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_quote, "wquote");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_quote), 0.5);
    gtk_label_set_justify(GTK_LABEL(ctx->lab_quote), GTK_JUSTIFY_CENTER);
    gtk_label_set_line_wrap(GTK_LABEL(ctx->lab_quote), TRUE);
    /* 提示语标签的最小宽度由 sync_quote_width 按浮窗实际可用宽度同步，
     * 使 GtkLabel 的 height-for-width 折行宽度与真实分配宽度一致，
     * 不再按最窄宽度虚撑窗口最小高度。width_chars 只给一个很小的下限。 */
    gtk_label_set_width_chars(GTK_LABEL(ctx->lab_quote), 1);
    gtk_box_pack_start(GTK_BOX(ctx->quote_box), ctx->lab_quote, FALSE, FALSE, 0);

    ctx->lab_quote_meta = gtk_label_new("");
    gtk_widget_set_name(ctx->lab_quote_meta, "wquotemeta");
    gtk_label_set_xalign(GTK_LABEL(ctx->lab_quote_meta), 0.5);
    gtk_label_set_justify(GTK_LABEL(ctx->lab_quote_meta), GTK_JUSTIFY_CENTER);
    gtk_label_set_line_wrap(GTK_LABEL(ctx->lab_quote_meta), TRUE);
    gtk_label_set_width_chars(GTK_LABEL(ctx->lab_quote_meta), 1);
    gtk_box_pack_start(GTK_BOX(ctx->quote_box), ctx->lab_quote_meta, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(quote_block), ctx->quote_box, FALSE, FALSE, 0);
    ctx->block[WIDGET_BLOCK_QUOTE] = quote_block;

    /* 浮窗主题与主窗/对话框共用 Theme 字段，随配置一起换肤 */
    apply_widget_theme(ctx, theme_saved_id(), composited);

    gtk_widget_add_events(win,
        GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
        GDK_POINTER_MOTION_HINT_MASK | GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(win, "button-press-event", G_CALLBACK(on_button_press), NULL);
    g_signal_connect(win, "button-release-event", G_CALLBACK(on_release), NULL);
    g_signal_connect(win, "motion-notify-event", G_CALLBACK(on_motion), NULL);
    g_signal_connect(win, "destroy", G_CALLBACK(on_widget_destroy), ctx);
    g_signal_connect(win, "realize", G_CALLBACK(on_widget_realize), ctx);
    g_signal_connect(win, "map-event", G_CALLBACK(on_widget_map), ctx);
    g_signal_connect(win, "window-state-event", G_CALLBACK(on_window_state), ctx);

    /* 窗口尺寸变化后若在边缘要更新光标（不改变已记住的尺寸） */
    g_signal_connect(win, "configure-event", G_CALLBACK(on_configure), ctx);

    /* 置顶守护：每 500ms 检查一次是否被其他窗口压住，必要时重新抬升 */
    ctx->above_timer = g_timeout_add(500, above_guard_tick, ctx);

    sync_quote_width(ctx, 210);
    widget_refresh(win);
    g_live_widgets = g_slist_append(g_live_widgets, win);
    return win;
}

void widget_preview_quote_text(const char *text) {
    GtkWidget *w = last_live_widget();
    if (w) widget_preview_quote(w, text);
}

void widget_refresh_last(void) {
    GtkWidget *w = last_live_widget();
    if (!w) return;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(w), "ctx");
    if (!ctx) return;
    g_free(ctx->preview_text);
    ctx->preview_text = NULL;
    g_free(ctx->preview_meta);
    ctx->preview_meta = NULL;
    widget_refresh(w);
}

gboolean widget_open_todos_last(void) {
    GtkWidget *w = last_live_widget();
    if (!w) return FALSE;
    struct WidgetCtx *ctx = g_object_get_data(G_OBJECT(w), "ctx");
    if (!ctx || !ctx->todos) return FALSE;
    on_w_todo_add(NULL, ctx);
    return TRUE;
}
