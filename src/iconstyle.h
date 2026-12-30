/* iconstyle.h —— 统一风格的小图标
 *
 * 所有类别的图标都用同一套「圆形徽记 + 内部几何符号」画出来：
 * 外圈同样是圆形描边、淡色填充，内部符号同样线条粗细，只有符号形状
 * 因类别而异。颜色一律取 feststyle 里该类别的生效色（默认语义色或用户
 * 自定义色），所以图标颜色始终跟着对应文字的颜色走。
 *
 * 图标用 cairo 现画并缓存（key = 类别 + 颜色 + 尺寸），不依赖外部 PNG，
 * 换主题/换颜色后清缓存即可全部重画。
 */
#ifndef LUNTIB_ICONSTYLE_H
#define LUNTIB_ICONSTYLE_H

#include <gtk/gtk.h>
#include "feststyle.h"

/* 自定义「生日 / 纪念日」也用同一套圆底徽记，只是内部符号不同；
 * 它们不参与 13 类字体颜色设置，颜色取自定义类型的语义色。 */
#define ICONK_BIRTHDAY    FESTK_COUNT
#define ICONK_MEMORIAL    (FESTK_COUNT + 1)
/* Panel 插件的三个待办显示项各有专属符号，颜色仍取单日待办类别色 */
#define ICONK_TODO_COUNT  (FESTK_COUNT + 2)
#define ICONK_TODO_DUE    (FESTK_COUNT + 3)
/* Panel 插件的「备忘录」显示项专属便签符号，颜色取浮窗提示语类别色 */
#define ICONK_MEMO        (FESTK_COUNT + 4)
#define ICONK_COUNT       (FESTK_COUNT + 5)

/* 取某类别、某颜色、某尺寸（像素）的图标。返回的是缓存对象（借用，勿 unref）。
 * k 可取 FestKind 或 ICONK_BIRTHDAY / ICONK_MEMORIAL / ICONK_TODO_*。 */
GdkPixbuf *iconstyle_pixbuf(FestKind k, const char *color, int size);

/* 颜色/主题变化后清缓存，下次取图自动按新色重画。 */
void iconstyle_clear_cache(void);

/* 引擎 festival 对象字段 → 类别（用于节日图标与配色）。
 * custom=1 的生日/纪念日仍走各自 PNG，返回 FESTK_COUNT 表示「用 PNG」。 */
FestKind iconstyle_kind_for_fest(const char *cal, const char *category, int custom);

/* 待办类型（TODO_DAILY / TODO_LONGTERM / TODO_RECURRING）→ 类别。 */
FestKind iconstyle_kind_for_todo(int todo_type);

/* 自定义规则的 icon/type 字段 → 统一图标类别；无图标信息返回 FESTK_COUNT。 */
int iconstyle_icon_kind(const char *icon, const char *type);
/* 自定义类型的语义色（生日暖红 / 纪念日青蓝）。 */
const char *iconstyle_custom_color(const char *icon, const char *type);

/* 类别 → 月历/详情 CSS class（flunar/ftibetan/...），空串表示无专属 class。 */
const char *iconstyle_kind_class(FestKind k);

#endif /* LUNTIB_ICONSTYLE_H */
