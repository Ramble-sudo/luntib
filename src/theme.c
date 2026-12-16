/* theme.c —— 配色主题实现
 *
 * 四套基调与旧 Web 版一一对应（淡黄 warm / 淡绿 green / 淡青 cyan / 淡紫 lavender）。
 * CSS 里所有颜色都从主题结构体取，切换主题只需重新 load 一次样式表。
 */
#include "theme.h"
#include <string.h>

static const Theme g_themes[] = {
    { "warm", "淡黄",
      "#faf7f1", "#f3ede2", "#fffdf9", "#fdf8ee",
      "#e2d8c6", "#2f2b26", "#6b6255", "#9a9083" },
    { "green", "淡绿",
      "#f2f7f1", "#e7efe4", "#fcfefb", "#eef5ea",
      "#d5e3d1", "#263026", "#5c6a5b", "#90a08e" },
    { "cyan", "淡青",
      "#f0f7f7", "#e3efee", "#fbfefe", "#eaf4f3",
      "#d0e2e0", "#23302f", "#566a68", "#8b9d9b" },
    { "lavender", "淡紫",
      "#f6f4fa", "#ece8f3", "#fdfcff", "#f3f0f9",
      "#ddd6e8", "#2e2935", "#665d70", "#9b91a5" },
    { NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }
};

const Theme *theme_all(void) { return g_themes; }
int theme_count(void) { return (int)(sizeof(g_themes) / sizeof(g_themes[0])) - 1; }
const Theme *theme_default(void) { return &g_themes[0]; }

const Theme *theme_by_id(const char *id) {
    if (!id) return theme_default();
    for (int i = 0; i < theme_count(); i++)
        if (strcmp(g_themes[i].id, id) == 0) return &g_themes[i];
    return theme_default();
}

/* 语义色：不随主题变，保证历法一眼可辨 */
#define C_RED        "#ad3b2c"   /* 农历 / 今日 / 选中 */
#define C_RED_SOFT   "rgba(244,227,222,0.88)"
#define C_BLUE       "#2f5d84"   /* 藏历 */
#define C_GOLD       "#a97a1f"   /* 节日 */
#define C_GREEN      "#4c7256"   /* 节气 */

char *theme_make_css(const Theme *t) {
    if (!t) t = theme_default();
    GString *s = g_string_new(NULL);

    /* 有背景纹样时格子走半透明，让线条透出；无背景时也自然（纸张本就浅） */
    g_string_append_printf(s,
        "#mwroot { background: %s; }\n"
        "#topbar { background: %s; border-bottom: 1px solid %s; padding: 9px 16px; }\n"
        "#topbarrow { background: transparent; padding: 0; }\n"
        "#toplogo { background: transparent; padding: 0 0 0 4px; }\n"
        "#ymlabel { font-family: 'Noto Serif CJK SC', serif; font-size: 17px;"
        "  font-weight: bold; color: %s; letter-spacing: 1px; }\n"
        "button#nav { background: transparent; border: none; box-shadow: none;"
        "  color: %s; font-size: 20px; padding: 0 10px; min-height: 24px;"
        "  min-width: 24px; font-family: serif; }\n"
        "button#nav:hover { color: %s; }\n"
        /* 年份跳转按钮：小一号的 « »，浅色圆角胶囊 + 1px 边框，
         * 与翻月的裸 ‹ › 在形状、字号、颜色上都明显不同 */
        "button#navyear { background: %s; border: 1px solid %s;"
        "  border-radius: 10px; box-shadow: none; color: %s;"
        "  font-size: 12px; font-family: sans-serif; padding: 0 7px;"
        "  min-height: 20px; min-width: 20px; margin: 0 2px; }\n"
        "button#navyear:hover { background: %s; border-color: %s; color: %s; }\n"
        "button#pill { background: %s; border: 1px solid %s;"
        "  border-radius: 13px; box-shadow: none; color: %s;"
        "  padding: 4px 14px; font-size: 12px; min-height: 20px; }\n"
        "button#pill:hover { background: %s; border-color: %s; color: %s; }\n"
        "menubutton#pill > button { background: %s; border: 1px solid %s;"
        "  border-radius: 13px; box-shadow: none; color: %s;"
        "  padding: 4px 12px; font-size: 12px; min-height: 20px; }\n"
        "menubutton#pill > button:hover { border-color: %s; color: %s; }\n"
        /* 右上角汉堡菜单：圆形浅底，与整体纸色协调 */
        "menubutton#hamburger > button { background: %s; border: 1px solid %s;"
        "  border-radius: 50%%; box-shadow: none; color: %s;"
        "  padding: 4px; min-height: 26px; min-width: 26px; }\n"
        "menubutton#hamburger > button:hover { background: %s; border-color: %s; }\n"
        /* 星期表头：周日在旧版里是红色，这里靠 class 区分 */
        "#weekhead { background: transparent; padding: 5px 0 2px 0; }\n"
        "#weekhead label { font-family: 'Noto Serif CJK SC', serif;"
        "  font-size: 11.5px; color: %s; letter-spacing: 2px; }\n"
        "#weekhead label.we { color: %s; }\n"
        /* 网格自身透明，背景纹样从叠层下面透出来 */
        "#calgrid, #calwrap { background: transparent; }\n"
        "button#cell { background: %s; border: 1px solid %s;"
        "  border-radius: 8px; box-shadow: none; padding: 3px 6px; }\n"
        "button#cell:hover { background: %s; border-color: %s; }\n"
        "button#cell.nobg { background: %s; }\n"
        "button#cell.nobg:hover { background: %s; }\n"
        "button#cell.dim { background: transparent; }\n"
        "button#cell.dim #cellday { color: %s; }\n"
        "button#cell.dim #celllunar, button#cell.dim #celltib,"
        "  button#cell.dim #cellfest { color: %s; }\n"
        "button#cell.today { border: 1.5px solid %s; }\n"
        "button#cell.selected { background: %s;"
        "  border: 1.5px solid %s; }\n"
        "#cellbox label { font-family: 'Noto Serif CJK SC', serif; }\n"
        "#cellday { font-size: 14.5px; font-weight: bold; color: %s; }\n"
        "#celllunar { font-size: 10px; color: %s; }\n"
        "#celltib { font-size: 9.5px; color: %s; }\n"
        "#cellfest { font-size: 9.5px; color: %s; }\n"
        "#cellfest.tib { color: %s; }\n"
        "#cellfest.cus { color: %s; }\n"
        "button#cell.today #cellday { color: %s; }\n"
        "button#cell.selected #cellday { color: %s; }\n"
        /* 今日角标：与旧版「今」字徽标一致 */
        "#todaybadge { background: %s; color: #fff; font-size: 9px;"
        "  border-radius: 3px; padding: 0 3px; font-family: sans-serif; }\n"
        /* 右侧详情：外层 dwrap 撑卡片底与左边框，头部一行放标题和收起按钮 */
        "#detailwrap { background: %s; border-left: 1px solid %s; }\n"
        "#detailhead { padding: 9px 8px 7px 16px; border-bottom: 1px solid %s; }\n"
        "#detailtitle { font-family: 'Noto Serif CJK SC', serif; font-size: 12px;"
        "  font-weight: bold; color: %s; letter-spacing: 1px; }\n"
        "button#detailcollapse, button#detailexpand { background: transparent;"
        "  border: none; box-shadow: none; color: %s; font-size: 15px;"
        "  padding: 0 5px; min-height: 20px; min-width: 20px; }\n"
        "button#detailcollapse:hover, button#detailexpand:hover { color: %s; }\n"
        "button#detailexpand { background: %s; border-left: 1px solid %s;"
        "  border-radius: 0; padding: 0 4px; }\n"
        /* 正文容器（右侧栏正文与日视图正文同名处理） */
        "#detail, #daydetail { background: transparent; padding: 14px 17px; }\n"
        "#detail label, #daydetail label { font-family: 'Noto Serif CJK SC', serif;"
        "  font-size: 13px; color: %s; }\n"
        "#dkey { color: %s; font-size: 12px; }\n"
        "#dsection { color: %s; font-size: 11.5px; font-weight: bold;"
        "  letter-spacing: 1.5px; }\n"
        "#dbig { font-family: 'Noto Serif CJK SC', serif; font-size: 17px;"
        "  font-weight: bold; color: %s; }\n"
        "#dwday { font-size: 12px; color: %s; }\n"
        "#dup { color: %s; font-size: 12px; }\n"
        "#dloading { color: %s; font-size: 11.5px; }\n"
        "#dtoday { color: %s; font-size: 12px; font-weight: bold; }\n"
        "#dwarn { color: %s; font-size: 12.5px; }\n"
        "#dfest { color: %s; font-size: 12px; }\n"
        "#dfest.tib { color: %s; }\n"
        "#dfest.cus { color: %s; }\n"
        "scrollbar { background: transparent; }\n"
        "scrollbar slider { background: rgba(150,135,110,0.32);"
        "  border-radius: 3px; min-width: 5px; }\n",
        t->paper,              /* #mwroot */
        t->paper2,             /* #topbar */
        t->line,
        t->ink,                /* #ymlabel */
        t->ink3,               /* #nav */
        C_RED,
        t->card2,              /* #navyear 底：比纸色略深一档，像小胶囊 */
        t->line,               /* #navyear 边框 */
        t->ink2,               /* #navyear 文字 */
        t->card,               /* #navyear hover 底 */
        C_RED,                 /* #navyear hover 边框 */
        C_RED,                 /* #navyear hover 文字 */
        t->card,               /* #pill */
        t->line,
        t->ink2,
        t->card2,              /* hover */
        C_RED,
        C_RED,
        t->card,               /* menubutton#pill */
        t->line,
        t->ink2,
        C_RED,
        C_RED,
        t->card,               /* menubutton#hamburger > button */
        t->line,
        t->ink2,
        t->card2,              /* hamburger hover */
        C_RED,
        t->ink2,               /* #weekhead label */
        C_RED,                 /* .we */
        /* 格子透明：纹样与纸色薄纱统一由 on_bg_draw 铺在底层，
         * 格子只负责画边框和文字，这样格间距（gap）与格子内部
         * 底色完全一致，不会出现条纹。悬停与选中另行着色。 */
        "transparent",
        t->line,
        "rgba(255,253,249,0.55)",   /* hover：淡淡浮起，仍能看到纹样 */
        t->card,                    /* .nobg 实底 */
        t->card2,                   /* .nobg:hover */
        C_GOLD,
        t->ink,                /* dim day */
        t->ink3,               /* dim 小字 */
        C_GOLD,                /* today 边框 */
        C_RED_SOFT,            /* selected 底 */
        C_RED,                 /* selected 边框 */
        t->ink,                /* #cellday */
        t->ink2,               /* #celllunar */
        C_BLUE,                /* #celltib */
        C_GOLD,                /* #cellfest */
        C_BLUE,                /* #cellfest.tib */
        C_GREEN,               /* #cellfest.cus */
        C_RED,                 /* today #cellday */
        C_RED,                 /* selected #cellday */
        C_RED,                 /* #todaybadge */
        t->card,               /* #detailwrap */
        t->line,               /* #detailwrap border-left */
        t->line,               /* #detailhead border-bottom */
        t->ink3,               /* #detailtitle */
        t->ink3,               /* #detailcollapse / #detailexpand */
        C_RED,                 /* hover */
        t->card2,              /* #detailexpand 底 */
        t->line,               /* #detailexpand 左边框 */
        t->ink,                /* #detail label */
        t->ink3,               /* #dkey */
        t->ink3,               /* #dsection */
        t->ink,                /* #dbig */
        t->ink2,               /* #dwday */
        t->ink2,               /* #dup */
        t->ink3,               /* #dloading */
        C_RED,                 /* #dtoday */
        C_RED,                 /* #dwarn */
        C_GOLD,                /* #dfest */
        C_BLUE,
        C_GREEN);

    return g_string_free(s, FALSE);
}
