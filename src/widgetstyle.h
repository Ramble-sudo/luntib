/* widgetstyle.h —— 桌面浮窗各组件独立的字体 / 字号 / 颜色
 *
 * 配置：~/.config/luntib/widgetstyle.json
 *   { "styles": { "<kind>": {"font":"","size":0,"color":""}, ... } }
 *
 * 每个组件留空 / 0 表示「与主界面相同」——即直接沿用 feststyle.json
 * 对应类别的生效样式（主题色、字号、字体），所以默认无需任何额外配置。
 * 只有显式填了字体、字号或颜色的组件才会生成覆盖 CSS（优先级
 * APPLICATION+4，高于主窗与浮窗共享的 feststyle APPLICATION+3），
 * 且选择器全部是浮窗专属控件名，不影响主界面。
 */
#ifndef LUNTIB_WIDGETSTYLE_H
#define LUNTIB_WIDGETSTYLE_H

#include "feststyle.h"
#include <glib.h>

typedef enum {
    WIDGETK_SOLAR = 0,      /* 公历日期 */
    WIDGETK_LUNAR,          /* 农历 */
    WIDGETK_TIBETAN,        /* 藏历 */
    WIDGETK_FEST,           /* 节日行 */
    WIDGETK_JIEQI,          /* 节气行 */
    WIDGETK_QUOTE,          /* 提示语 */
    WIDGETK_TODO_HDR,       /* 待办标题（今日待办） */
    WIDGETK_TODO_ITEM,      /* 待办条目 */
    WIDGETK_TODO_COUNT,     /* 待办计数 */
    WIDGETK_TODO_DUE,       /* 限期文字 */
    WIDGETK_SEP,            /* 分隔线 */
    WIDGETK_COUNT
} WidgetKind;

typedef struct WidgetStyleModel WidgetStyleModel;

WidgetStyleModel *widgetstyle_new(const char *path);
void widgetstyle_free(WidgetStyleModel *ws);
gboolean widgetstyle_reload_if_changed(WidgetStyleModel *ws);
char *widgetstyle_default_path(void);
const char *widgetstyle_path(WidgetStyleModel *ws);

const char *widgetstyle_kind_id(WidgetKind k);
const char *widgetstyle_kind_name(WidgetKind k);
const char *widgetstyle_kind_selector(WidgetKind k);
/* 该组件在主界面对应的 FestKind（用于「默认与主界面相同」的预览与提示） */
FestKind widgetstyle_inherit_kind(WidgetKind k);

/* 返回该组件的自定义规则（全部空 = 继承主界面）；指针在下次 reload/set 前有效 */
const FestStyle *widgetstyle_rule(WidgetStyleModel *ws, WidgetKind k);
gboolean widgetstyle_kind_configured(WidgetStyleModel *ws, WidgetKind k);
void widgetstyle_set_rule(WidgetStyleModel *ws, WidgetKind k, const FestStyle *st);
void widgetstyle_reset_rule(WidgetStyleModel *ws, WidgetKind k);
void widgetstyle_reset_all(WidgetStyleModel *ws);

/* 生成只覆盖已配置组件的 CSS；全默认时返回空串 */
char *widgetstyle_make_css(WidgetStyleModel *ws);

/* ===== 浮窗整体布局（背景透明度 + 模块排列次序 + 宽度模式） =====
 * 存在同一份 widgetstyle.json 顶层：
 *   "opacity": 0.94,                     // 0.30~1.00，默认 0.94
 *   "order": ["solar","lunar","tibetan","fest","todo","quote"]
 *   "width_mode": "auto",                // "auto"=自动贴合提示语宽度（默认）
 *                                        // "fixed"=固定宽度（拖拽后保持，重启仍生效）
 *   "width_min": 140,                    // 自动贴合宽度下限（80~4000）
 *   "width_max": 720                     // 自动贴合宽度上限（80~4000，且 >= width_min）
 *                                        // 人工拖拽不受 width_min/width_max 限制
 */
typedef enum {
    WIDGET_WIDTH_AUTO = 0,
    WIDGET_WIDTH_FIXED = 1
} WidgetWidthMode;
#define WIDGET_ORDER_COUNT 6

/* 模块下标（order 数组里的值） */
enum {
    WIDGET_BLOCK_SOLAR = 0,
    WIDGET_BLOCK_LUNAR,
    WIDGET_BLOCK_TIBETAN,
    WIDGET_BLOCK_FEST,     /* 节日行 + 节气行 + 分隔线 */
    WIDGET_BLOCK_TODO,     /* 待办事项（含分隔线/标题/清单） */
    WIDGET_BLOCK_QUOTE     /* 提示语（含分隔线） */
};

const char *widgetstyle_block_id(int b);
const char *widgetstyle_block_name(int b);
/* 取当前从上到下的模块次序，写入 out[WIDGET_ORDER_COUNT] */
void widgetstyle_order(WidgetStyleModel *ws, int out[WIDGET_ORDER_COUNT]);
/* 设置模块次序（自动去重并补齐缺省模块） */
void widgetstyle_set_order(WidgetStyleModel *ws, const int *order);
void widgetstyle_reset_order(WidgetStyleModel *ws);

/* 背景不透明度，0.30~1.00，默认 0.94 */
double widgetstyle_opacity(WidgetStyleModel *ws);
void widgetstyle_set_opacity(WidgetStyleModel *ws, double opacity);

/* 宽度模式：自动贴合提示语宽度 / 固定宽度（默认自动） */
WidgetWidthMode widgetstyle_width_mode(WidgetStyleModel *ws);
void widgetstyle_set_width_mode(WidgetStyleModel *ws, WidgetWidthMode mode);

/* 自动贴合宽度时的最小/最大宽度（px）；仅约束自动模式，人工拖拽不受限 */
int widgetstyle_width_min(WidgetStyleModel *ws);
int widgetstyle_width_max(WidgetStyleModel *ws);
void widgetstyle_set_width_limits(WidgetStyleModel *ws, int min_w, int max_w);

#endif /* LUNTIB_WIDGETSTYLE_H */
