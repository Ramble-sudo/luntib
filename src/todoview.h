/* todoview.h —— 待办事项的显示配置（浮窗期限样式、类型颜色、信息开关）
 *
 * 配置：~/.config/luntib/todoview.json
 *   { "colors": { "daily":"#RRGGBB", "longterm":"#...", "recurring":"#..." },
 *     "deadline_mode": 0,   // 0=倒计时 1=终止日期
 *     "precision": 0,       // 0=精确到天 1=天+小时
 *     "check_scale": 1.0,   // 待办管理窗复选框相对标题字号的缩放（尺寸随字体自动调整）
 *     "memo_show_count": 5, // 浮窗显示最近改动的备忘录名称条数（0=不显示，范围 0~20）
 *     "show": { "solar":1, "lunar":1, "tibetan":1, "fest":1,
 *               "quote":1, "todo":1, "todo_count":1, "deadline":1,
 *               "sep":1, "icon":1 }
 *   }
 *
 * 颜色留空 = 沿用主题默认；show 各项 0=隐藏、1=显示（默认全开）。
 * icon 控制浮窗中节日行/节气行的小图标显示。
 * 各消费方各自持有一个 TodoViewModel 指向同一文件，mtime 检测改动
 * （与 feststyle 同一做法），任一处设置对话框改动即时生效。
 */
#ifndef LUNTIB_TODOVIEW_H
#define LUNTIB_TODOVIEW_H

#include <glib.h>

#define TODOVIEW_SHOW_COUNT 10

/* show 数组下标 */
enum {
    TODOVIEW_SHOW_SOLAR = 0,
    TODOVIEW_SHOW_LUNAR,
    TODOVIEW_SHOW_TIBETAN,
    TODOVIEW_SHOW_FEST,
    TODOVIEW_SHOW_QUOTE,
    TODOVIEW_SHOW_TODO,
    TODOVIEW_SHOW_TODO_COUNT,
    TODOVIEW_SHOW_DEADLINE,
    TODOVIEW_SHOW_SEP,
    TODOVIEW_SHOW_ICON
};

typedef struct {
    char color_daily[32];
    char color_longterm[32];
    char color_recurring[32];
    int deadline_mode;   /* 0=倒计时 1=终止日期 */
    int precision;       /* 0=天 1=天+小时 */
    int title_wrap;      /* 浮窗待办标题超过此字数时限期另起一行；0=始终同行 */
    double check_scale;  /* 待办管理窗复选框相对标题字号缩放（0.6~1.6，默认 1.0） */
    int memo_show_count; /* 浮窗显示最近改动的备忘录名称条数（0~20，默认 5） */
    int show[TODOVIEW_SHOW_COUNT];
} TodoViewCfg;

typedef struct TodoViewModel TodoViewModel;

TodoViewModel *todoview_new(const char *path);
void todoview_free(TodoViewModel *tv);

/* 取当前配置（只读；内部先做 mtime 检测） */
const TodoViewCfg *todoview_get(TodoViewModel *tv);

/* 文件是否被外部改动；是则重载并返回 TRUE */
gboolean todoview_reload_if_changed(TodoViewModel *tv);

/* 写入并落盘 */
void todoview_set(TodoViewModel *tv, const TodoViewCfg *cfg);
void todoview_reset(TodoViewModel *tv);

char *todoview_default_path(void);
const char *todoview_path(TodoViewModel *tv);

/* 颜色合法性 #RRGGBB（大小写均可） */
gboolean todoview_valid_color(const char *color);

/* 某类型（TodoType 数值）的颜色字段指针（只读） */
const char *todoview_color_for(const TodoViewCfg *cfg, int type);

#endif /* LUNTIB_TODOVIEW_H */
