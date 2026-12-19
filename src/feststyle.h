/* feststyle.h —— 节日文字的自定义字体与颜色
 *
 * 配置：~/.config/luntib/feststyle.json
 *   { "font": "", "size": 0, "color": "" }
 *
 * 三个显示位置共用这一份样式：
 *   1) 桌面浮窗的节日行（#wfest / #wfestnear）
 *   2) 主界面月历格子的节日文字（#cellfest）
 *   3) 右侧详情栏的节日文字（详情 markup）
 * 字段留空 / 0 表示沿用主题默认（各位置原本的语义色与字号）。
 *
 * 各消费方各自持有一个 FestStyleModel，指向同一文件；每次刷新前调用
 * feststyle_reload_if_changed() 即可感知设置对话框在别处的修改（与 quotes
 * 的做法一致），再重新生成自己的 CSS provider。
 */
#ifndef LUNTIB_FESTSTYLE_H
#define LUNTIB_FESTSTYLE_H

#include <glib.h>

typedef struct {
    char font[64];   /* 字体族，空串 = 沿用默认（Noto Serif CJK SC, serif） */
    int  size;       /* 字号（px），0 = 沿用各位置默认 */
    char color[32];  /* 节日颜色 #RRGGBB，空串 = 沿用主题语义色 */
} FestStyle;

typedef struct FestStyleModel FestStyleModel;

/* 载入配置。path 为 NULL 时用默认路径；首次运行写入空默认值。 */
FestStyleModel *feststyle_new(const char *path);
void feststyle_free(FestStyleModel *fs);

/* 返回当前样式（只读）。内部会先做 mtime 检测，所以调用方无需先 reload。 */
const FestStyle *feststyle_get(FestStyleModel *fs);

/* 文件自上次载入后是否被改动；是则重载并返回 TRUE。 */
gboolean feststyle_reload_if_changed(FestStyleModel *fs);

/* 设置并立即落盘。传入的 color 会校验，非法色按空串处理。 */
void feststyle_set(FestStyleModel *fs, const FestStyle *style);

/* 恢复默认（三字段清零）并落盘。 */
void feststyle_reset(FestStyleModel *fs);

char *feststyle_default_path(void);
const char *feststyle_path(FestStyleModel *fs);

/* 过滤字体名里会破坏 CSS 的字符（引号 / 分号 / 花括号 / 逗号）。 */
void feststyle_sanitize_font(const char *font, char *out, size_t n);

/* 颜色是否为合法的 #RRGGBB（大小写均可）。 */
gboolean feststyle_valid_color(const char *color);

#endif /* LUNTIB_FESTSTYLE_H */
