/* widgetstyle.h —— 浮窗（挂件）各组件独立的字体 / 字号 / 颜色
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

#endif /* LUNTIB_WIDGETSTYLE_H */
