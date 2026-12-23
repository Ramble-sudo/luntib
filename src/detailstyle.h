/* detailstyle.h —— 「当日详情」独立字体与字号（见 detailstyle.c）
 *
 * 配置：~/.config/luntib/detailstyle.json
 *   { "font": "", "size": 0 }
 *   · font：字体族，空串 = 沿用主题默认（Noto Serif CJK SC）
 *   · size：详情正文基准字号（px），0 = 沿用主题默认 14.5px；
 *           非零时详情内各级文字按 size / 14.5 等比缩放，保留层级。
 *
 * 只作用于右侧「当日详情」与日视图正文（#detail / #daydetail），
 * 不影响月/周视图格子与浮窗，从而可以单独把详情字体调到与月历一致或更大。
 * 颜色仍由主题与 feststyle 类别色决定，本模块只管字体与字号。
 */
#ifndef LUNTIB_DETAILSTYLE_H
#define LUNTIB_DETAILSTYLE_H

#include <glib.h>

typedef struct DetailStyleModel DetailStyleModel;

DetailStyleModel *detailstyle_new(const char *path);
void detailstyle_free(DetailStyleModel *ds);
char *detailstyle_default_path(void);
const char *detailstyle_path(DetailStyleModel *ds);
gboolean detailstyle_reload_if_changed(DetailStyleModel *ds);

/* 当前生效的字体（已清理CSS危险字符，空串=默认）与基准字号（0=默认14.5） */
const char *detailstyle_font(DetailStyleModel *ds);
int detailstyle_size(DetailStyleModel *ds);
/* 字号缩放系数：未自定义字号时为 1.0 */
double detailstyle_scale(DetailStyleModel *ds);
gboolean detailstyle_configured(DetailStyleModel *ds);

void detailstyle_set(DetailStyleModel *ds, const char *font, int size);
void detailstyle_reset(DetailStyleModel *ds);

/* 生成仅作用于详情正文的覆盖 CSS；未配置时返回空串。
 * 调用方以 APPLICATION+4 优先级加到 screen 上（高于 feststyle 的 +3）。 */
char *detailstyle_make_css(DetailStyleModel *ds);

#endif /* LUNTIB_DETAILSTYLE_H */
