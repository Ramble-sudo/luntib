/* panelview.h —— XFCE Panel 插件的显示配置
 *
 * 配置：~/.config/luntib/panelview.json
 *   {
 *     "show": { "solar":1, "lunar":1, ..., "todo_due":0 },
 *     "sep": "  ·  ",
 *     "scroll": true, "always_scroll": false, "pause_hover": true,
 *     "interval_ms": 60, "step_px": 2, "marquee_speed": 4.0, "refresh_sec": 60,
 *     "lines": 1, "animate": true, "box_width": 0, "show_icon": true,
 *     "item_icon": { "solar": 1, ... },
 *     "font": "", "font_size": 0, "color": "", "click_action": 0,
 *     "order": ["solar", "lunar", ...]
 *   }
 *
 * 展示方式参照 xfce4-weather-plugin 的 scrollbox：勾选的每一项内容各自
 * 成为一条独立标签，按 order 顺序一次显示 lines 行，整组沿面板厚度方向
 * 「上下替换」（旧行移出、新行自下方移入）。默认按最长标签请求宽度、
 * 文字水平静止、完整可读；若设置 box_width > 0（显示框长度），超出该长度
 * 的单条内容在框内从右往左以走马灯滚动显示。类别小图标由总开关 show_icon
 * 与逐项开关 item_icon[] 共同决定（两者都开才画该项图标）。
 *
 * 勾选组合决定 Panel 上滚动显示哪些内容（与浮窗同源，但不互相覆盖）：
 *   日期：公历、农历、藏历
 *   节日：农历传统节日、藏历传统节日、节气、汉传佛教节日、汉传每月斋日、
 *         藏传佛教殊胜日、生日/纪念日、临近节日
 *   其他：提示语、今日待办事项（标题）、待办数量、待办期限、备忘录
 *
 * 留空 / 0 表示沿用主题默认；各组件文字颜色自动取 feststyle.json 里
 * 对应类别的生效色，与浮窗保持一致。
 *
 * 插件与主程序各自持有一个 PanelViewModel 指向同一文件，靠 mtime 检测
 * 外部修改：无论从插件右键「属性…」还是主程序「设置 → Panel 插件」
 * 改动，另一侧在下一次刷新即可看到。
 */
#ifndef LUNTIB_PANELVIEW_H
#define LUNTIB_PANELVIEW_H

#include <glib.h>

#define PANELVIEW_ITEM_COUNT 17

enum {
    PANELVIEW_SOLAR = 0,          /* 公历（月日 + 星期） */
    PANELVIEW_LUNAR,              /* 农历（月日） */
    PANELVIEW_TIBETAN,            /* 藏历（月日） */
    PANELVIEW_FEST_LUNAR,         /* 农历传统节日 */
    PANELVIEW_FEST_TIBETAN,       /* 藏历传统节日 */
    PANELVIEW_JIEQI,              /* 二十四节气 */
    PANELVIEW_FEST_HAN,           /* 汉传佛教节日 */
    PANELVIEW_FEST_HANFAST,       /* 汉传每月斋日 */
    PANELVIEW_FEST_TIBSPECIAL,    /* 藏传佛教殊胜日 */
    PANELVIEW_FEST_SOLAR,         /* 公历节日与假期 */
    PANELVIEW_CUSTOM,             /* 生日 / 纪念日 */
    PANELVIEW_UPCOMING,           /* 临近节日（无当日节日时） */
    PANELVIEW_QUOTE,              /* 提示语 */
    PANELVIEW_TODO,               /* 今日待办 */
    PANELVIEW_TODO_COUNT,         /* 待办数量 */
    PANELVIEW_TODO_DUE,           /* 待办限期 */
    PANELVIEW_MEMO                /* 备忘录（最近改动的名称） */
};

typedef struct {
    int  show[PANELVIEW_ITEM_COUNT];   /* 0=隐藏 1=显示 */
    int  item_icon[PANELVIEW_ITEM_COUNT]; /* 0=该项不显示类别小图标 1=显示 */
    char sep[32];                      /* 组件间分隔符 */
    gboolean scroll;                   /* 是否滚动 */
    gboolean always_scroll;            /* 文本未超宽时也滚动 */
    gboolean pause_hover;              /* 鼠标悬停暂停 */
    int  interval_ms;                  /* 每条停留约 interval_ms×50ms，30~500，默认 60→3s */
    int  step_px;                      /* 上下替换速度档位 1~6，默认 2 */
    double marquee_speed;              /* 超长内容从右向左走马灯速度 px/帧，0.1~20，默认 4 */
    int  refresh_sec;                  /* 内容重取间隔 10~3600，默认 60 */
    int  font_size;                    /* 0=按 panel 高度自适应；8~24 */
    char font[64];                     /* 字体族，空=默认 */
    char color[32];                    /* #RRGGBB，空=主题默认 */
    int  click_action;                 /* 0=桌面浮窗（常驻桌面，左键开主界面）；1=面板挂靠（自动隐藏，左键弹出/收起浮窗） */
    int  lines;                        /* 一次同时显示几条独立标签（上下堆叠），1~3，默认 1 */
    gboolean animate;                  /* 标签上下替换是否平滑过渡，默认 TRUE */
    int  box_width;                    /* 显示框长度(px)：0=按最长标签自动；>0 固定长度，超长条内从右往左走马灯 */
    gboolean show_icon;                /* 是否在每条标签前显示对应类别小图标，默认 TRUE */
    int  order[PANELVIEW_ITEM_COUNT];  /* 独立标签的显示次序，存 item 下标排列 */
} PanelViewCfg;

typedef struct PanelViewModel PanelViewModel;

PanelViewModel *panelview_new(const char *path);
void panelview_free(PanelViewModel *pv);

/* 取当前配置（内部先做 mtime 检测） */
const PanelViewCfg *panelview_get(PanelViewModel *pv);

/* 文件是否被外部改动；是则重载并返回 TRUE */
gboolean panelview_reload_if_changed(PanelViewModel *pv);

/* 写入并落盘 */
void panelview_set(PanelViewModel *pv, const PanelViewCfg *cfg);
void panelview_reset(PanelViewModel *pv);

char *panelview_default_path(void);
const char *panelview_path(PanelViewModel *pv);

/* 颜色合法性 #RRGGBB（大小写均可） */
gboolean panelview_valid_color(const char *color);

/* 组件元数据 */
const char *panelview_item_id(int i);
const char *panelview_item_name(int i);
/* 分组：0=日期 1=节日 2=其他 */
int  panelview_item_group(int i);
/* 组件在 feststyle 中对应的语义类别（FESTK_*），用于取默认色 */
int  panelview_item_festkind(int i);
/* 组件对应的圆形徽记类别（FESTK_* 或 ICONK_*，见 iconstyle.h） */
int  panelview_item_iconkind(int i);
/* 组件的用途说明（仅部分组件有，配置页 tooltip 用），无则返回 NULL */
const char *panelview_item_tip(int i);
int  panelview_item_from_id(const char *id);
void panelview_cfg_defaults(PanelViewCfg *c);
/* 把某个组件在 order 数组中上移(delta=-1)或下移(delta=+1)，返回是否移动 */
gboolean panelview_cfg_move(PanelViewCfg *c, int item, int delta);

#endif /* LUNTIB_PANELVIEW_H */
