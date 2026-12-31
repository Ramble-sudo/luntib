/* tibfont.h —— 藏文上方元音（ི ུ ེ ོ ཱ 等）的正确字体与排版辅助
 *
 * 面板插件用 PangoCairo 直接绘制，字体默认走 Pango 的 fontconfig 回退；
 * 当默认 Sans 字体不含藏文时，本机回退到 Monlam Sans Serif Bold，
 * 该字体的藏文上方元音在 HarfBuzz Tibetan shaper 下会明显错位/分离。
 * 浮窗因 CSS 指定 'Noto Serif CJK SC', serif 而回退到 Jomolhari，
 * 元音位置正确。这里把浮窗验证过的藏文字体与 ink 垂直对齐逻辑
 * 提供给面板插件，保证两处藏文显示一致、元音完整不被裁切。
 */
#ifndef LTC_TIBFONT_H
#define LTC_TIBFONT_H

#include <pango/pango.h>

/* 探测系统里排版藏文最可靠的字体（按优先级）；均不可用时返回 NULL。
 * 返回的是静态字符串，调用方无需释放。 */
const char *tibfont_preferred(PangoContext *pc);

/* 给 layout 内含藏文（U+0F00..U+0FFF）的连续区间设置 family 与 language=bo，
 * 确保基字与上方元音符处于同一个正确整形的 PangoRun。
 * plain 须为 layout 的纯文本（字节偏移与 attributes 索引一致）。
 * 返回 TRUE 表示文本中含藏文。 */
gboolean tibfont_apply(PangoLayout *lay, const char *plain, const char *family);

/* 求 layout 的真实 ink 竖直跨度（含负的 ink_top，即藏文上方元音超出
 * logical 顶边的部分），供面板按 ink 居中、避免上方元音被裁切。 */
gint tibfont_ink_span(PangoLayout *lay, gint *ink_top_out, gint *ink_h_out);
/* 按真实 ink 上下对称居中，返回 layout logical 顶边在行内的纵坐标；
 * 使 ink 顶/底分别落在 row_top+(row_h-ink_span)/2 与 row_top+(row_h+ink_span)/2，
 * 上方元音与下方元音/下加字都不会因溢出全堆到行底被裁。 */
gint tibfont_ink_center(gint row_top, gint row_h, gint ink_top, gint ink_span);

#endif
