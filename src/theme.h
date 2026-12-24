/* theme.h —— 配色主题
 *
 * 沿用旧 Web 版的四套纸张基调（淡黄 / 淡绿 / 淡青 / 淡紫）。
 * 强调色（红=农历、蓝=藏历、金=节日、绿=节气）是语义色，
 * 各主题保持一致，只换纸张与线条，避免换了配色就认不出历法。
 */
#ifndef THEME_H
#define THEME_H

#include <gtk/gtk.h>

typedef struct {
    const char *id;      /* 持久化用的键 */
    const char *name;    /* 下拉框显示名 */
    const char *paper;   /* 窗口底色 */
    const char *paper2;  /* 顶栏 */
    const char *card;    /* 格子 / 卡片 */
    const char *card2;   /* 格子悬停 */
    const char *line;    /* 边框 */
    const char *ink;     /* 主文字 */
    const char *ink2;    /* 次要文字 */
    const char *ink3;    /* 弱化文字 */
} Theme;

/* 主题表（最后一项 name 为 NULL，用作哨兵） */
const Theme *theme_all(void);
const Theme *theme_by_id(const char *id);
const Theme *theme_default(void);
int theme_count(void);

/* 生成该主题的 CSS（含半透明格子，便于背景纹样透出） */
char *theme_make_css(const Theme *t);

/* 生成节日管理 / 提示语管理等对话框共用的主题 CSS。
 * 之前这些界面的样式表写死了暖色，切主题后只有主窗口变色。 */
char *theme_make_dialog_css(const Theme *t);
/* 同上，可指定待办复选框相对标题字号的缩放（0.6~1.6；<=0 时用 1.0） */
char *theme_make_dialog_css_scale(const Theme *t, double check_scale);

/* 生成桌面挂件（浮窗）专用主题 CSS。之前浮窗样式表把暖黄色写死，
 * 换主题后只有主窗口变色，浮窗仍是旧纸色，这里让所有窗口统一换肤。
 * composited 为真时用半透明纸色（带阴影），否则用实底纸色。 */
char *theme_make_widget_css(const Theme *t, gboolean composited);
/* 同上，但可指定浮窗背景不透明度（0.30~1.00；<=0 时用默认 0.94） */
char *theme_make_widget_css_alpha(const Theme *t, gboolean composited, double opacity);

/* 读取已保存的界面主题 id（view.json），读不到或非法时回退默认主题。
 * 返回指向静态缓冲区的指针，调用方不要 free。 */
const char *theme_saved_id(void);

#endif
