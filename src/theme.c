/* theme.c —— 配色主题实现
 *
 * 四套基调与旧 Web 版一一对应（淡黄 warm / 淡绿 green / 淡青 cyan / 淡紫 lavender）。
 * CSS 里所有颜色都从主题结构体取，切换主题只需重新 load 一次样式表。
 */
#include "theme.h"
#include <glib.h>
#include <stdio.h>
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
#define C_PURPLE     "#7a4a8a"   /* 汉传佛教节日 */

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
        /* 日跳转按钮：裸箭头，比翻月的 ‹ › 小一号，构成 年«» / 月‹› / 日◂▸ 三级 */
        "button#navday { background: transparent; border: none; box-shadow: none;"
        "  color: %s; font-size: 15px; padding: 0 6px; min-height: 24px;"
        "  min-width: 20px; font-family: sans-serif; }\n"
        "button#navday:hover { color: %s; }\n"
        /* 顶栏图标按钮统一为圆角方形（形状一致）：回到今天 / 视图切换 /
         * 跳转 / 显隐共用 #topicon，回到今天另保留 #todaybtn 名字供识别。 */
        "button#todaybtn, button#topicon { background: %s; border: 1px solid %s;"
        "  border-radius: 7px; box-shadow: none; color: %s;"
        "  padding: 4px; min-height: 26px; min-width: 26px; }\n"
        "button#todaybtn:hover, button#topicon:hover { background: %s; border-color: %s; }\n"
        "button#pill { background: %s; border: 1px solid %s;"
        "  border-radius: 13px; box-shadow: none; color: %s;"
        "  padding: 4px 14px; font-size: 12px; min-height: 20px; }\n"
        "button#pill:hover { background: %s; border-color: %s; color: %s; }\n"
        "menubutton#pill > button { background: %s; border: 1px solid %s;"
        "  border-radius: 13px; box-shadow: none; color: %s;"
        "  padding: 4px 12px; font-size: 12px; min-height: 20px; }\n"
        "menubutton#pill > button:hover { border-color: %s; color: %s; }\n"
        /* 右上角汉堡菜单：与其余顶栏图标同为圆角方形，形状统一 */
        "menubutton#hamburger > button { background: %s; border: 1px solid %s;"
        "  border-radius: 7px; box-shadow: none; color: %s;"
        "  padding: 4px; min-height: 26px; min-width: 26px; }\n"
        "menubutton#hamburger > button:hover { background: %s; border-color: %s; }\n"
        /* 星期表头：周日在旧版里是红色，这里靠 class 区分 */
        "#weekhead { background: transparent; padding: 5px 0 2px 0; }\n"
        "#weekhead label { font-family: 'Noto Serif CJK SC', serif;"
        "  font-size: 12.5px; color: %s; letter-spacing: 2px; }\n"
        "#weekhead label.we { color: %s; }\n"
        /* 网格自身透明，背景纹样从叠层下面透出来 */
        "#calgrid, #calwrap { background: transparent; }\n"
        "button#cell { background: %s; border: 1px solid %s;"
        "  border-radius: 8px; box-shadow: none; padding: 3px 6px; min-width: 0; }\n"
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
        "#celllunar { font-size: 12px; color: %s; }\n"
        "#jierow { margin-top: 1px; min-width: 0; }\n"
        "#celljieqi { font-size: 11px; }\n"
        "#celltib { font-size: 11.5px; color: %s; }\n"
        "#cellfesticonrow { margin-top: 1px; min-width: 0; }\n"
        "#cellfesticon { min-width: 0; }\n"
        "#cellfest, #weekfestname { font-size: 11px; color: %s; }\n"
        "#cellfest.tib, #weekfestname.tib { color: %s; }\n"
        "#cellfest.cus, #weekfestname.cus { color: %s; }\n"
        "#cellfest.han, #weekfestname.han { color: %s; }\n"
        "#cellfest.quiet, #weekfestname.quiet { font-style: italic; opacity: 0.62; }\n"
        /* 三视图待办：月历仅图标、周历图标+标题、日视图图标+标题+概要 */
        "#celltodos { margin-top: 1px; min-width: 0; }\n"
        "#celltodo, #celltodo-full { background: transparent; border: none;"
        "  box-shadow: none; padding: 0; margin: 0; font-size: 11px;"
        "  font-weight: bold; min-height: 0; min-width: 0;"
        "  font-family: sans-serif; }\n"
        "#celltodo-full { font-size: 9.5px; font-weight: normal; }\n"
        "#celltodo.done, #celltodo-full.done { opacity: 0.45; }\n"
        "#dtodorow { background: transparent; border: none; box-shadow: none;"
        "  padding: 3px 0; }\n"
        "#dtodorow:hover { background: rgba(0,0,0,0.04); }\n"
        "#dtodosummary { font-size: 10px; color: #8b8275; }\n"
        "#dtodotitle.done { text-decoration: line-through; opacity: 0.55; }\n"
        "button#cell.today #cellday { color: %s; }\n"
        "button#cell.selected #cellday { color: %s; }\n"
        /* 今日角标：与旧版「今」字徽标一致 */
        "#todaybadge { background: %s; color: #fff; font-size: 9px;"
        "  border-radius: 3px; padding: 0 3px; font-family: sans-serif; }\n"
        /* 右侧详情：外层 dwrap 撑卡片底与左边框，头部一行放标题和收起按钮 */
        "#detailwrap { background: %s; border-left: 1px solid %s; }\n"
        "#detailhead { padding: 10px 6px 9px 6px; border-bottom: 1px solid %s; }\n"
        "#detailtitle { font-family: 'Noto Serif CJK SC', serif; font-size: 16px;"
        "  font-weight: bold; color: %s; letter-spacing: 2px; }\n"
        "button#detailcollapse, button#detailexpand { background: transparent;"
        "  border: none; box-shadow: none; color: %s; font-size: 15px;"
        "  padding: 0 5px; min-height: 20px; min-width: 20px; }\n"
        "button#detailcollapse:hover, button#detailexpand:hover { color: %s; }\n"
        "button#detailexpand { background: %s; border-left: 1px solid %s;"
        "  border-radius: 0; padding: 0 4px; }\n"
        /* 正文容器（右侧栏正文与日视图正文同名处理） */
        "#detail, #daydetail { background: transparent; padding: 14px 17px; }\n"
        "#detail label, #daydetail label { font-family: 'Noto Serif CJK SC', serif;"
        "  font-size: 14.5px; color: %s; }\n"
        "#dkey { color: %s; font-size: 13px; }\n"
        "#dsection { color: %s; font-size: 12.5px; font-weight: bold;"
        "  letter-spacing: 1.5px; }\n"
        "#dbig { font-family: 'Noto Serif CJK SC', serif; font-size: 19px;"
        "  font-weight: bold; color: %s; }\n"
        "#dwday { font-size: 13px; color: %s; }\n"
        "#dup { color: %s; font-size: 13px; }\n"
        "#dloading { color: %s; font-size: 12.5px; }\n"
        "#dtoday { color: %s; font-size: 13px; font-weight: bold; }\n"
        "#dwarn { color: %s; font-size: 13.5px; }\n"
        "#dfest { color: %s; font-size: 13.5px; }\n"
        "#dfest.tib { color: %s; }\n"
        "#dfest.cus { color: %s; }\n"
        "#dfestintro { color: %s; font-size: 12px; }\n"
        "#dquiet.quiet { opacity: 0.6; }\n"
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
        t->ink3,               /* #navday 文字 */
        C_RED,                 /* #navday hover 文字 */
        t->card,               /* #todaybtn 底 */
        t->line,               /* #todaybtn 边框 */
        t->ink2,               /* #todaybtn 图标（图标自带色，此项兜底） */
        t->card2,              /* #todaybtn hover 底 */
        C_RED,                 /* #todaybtn hover 边框 */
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
        C_PURPLE,              /* #cellfest.han */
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
        C_GREEN,
        t->ink3);              /* #dfestintro */

    /* ---- 三视图共通：周/日视图与月历用同一套底色、格子与类别配色 ----
     * 单独追加，避免打乱上面主样式表的实参数组顺序。 */
    g_string_append_printf(s,
        "#weekview, #dayview, #weekgrid { background: transparent; }\n"
        "#weekfestname { font-size: 10px; }\n"
        "#weekheadlabel { font-family: 'Noto Serif CJK SC', serif;"
        "  font-size: 11.5px; color: %s; letter-spacing: 2px; padding: 2px 0; }\n"
        "#weekheadlabel.we { color: %s; }\n"
        "#celljieqi { color: %s; }\n"
        "#cellfest.flunar, #weekfestname.flunar { color: %s; }\n"
        "#cellfest.ftibetan, #cellfest.ftibspecial, #weekfestname.ftibetan, #weekfestname.ftibspecial { color: %s; }\n"
        "#cellfest.fhan, #cellfest.fhanfast, #weekfestname.fhan, #weekfestname.fhanfast { color: %s; }\n"
        "#cellfest.jieqi, #weekfestname.jieqi { color: %s; }\n"
        "#dfest.flunar { color: %s; }\n"
        "#dfest.ftibetan, #dfest.ftibspecial { color: %s; }\n"
        "#dfest.fhan, #dfest.fhanfast { color: %s; }\n"
        "#dfest.jieqi { color: %s; }\n"
        "#dlunar { color: %s; }\n"
        "#dtib { color: %s; }\n"
        "#djieqi { color: %s; }\n"
        "#wfest.flunar { color: %s; }\n"
        "#wfest.ftibetan, #wfest.ftibspecial { color: %s; }\n"
        "#wfest.fhan, #wfest.fhanfast { color: %s; }\n"
        "#wfest.jieqi { color: %s; }\n",
        t->ink2, C_RED,
        C_GREEN,
        C_GOLD, C_BLUE, C_PURPLE, C_GREEN,
        C_GOLD, C_BLUE, C_PURPLE, C_GREEN,
        t->ink2, C_BLUE, C_GREEN,
        C_GOLD, C_BLUE, C_PURPLE, C_GREEN);

    return g_string_free(s, FALSE);
}


/* 从 view.json 里取当前主题 id。对话框自己创建时（例如浮窗里直接打开
 * 提示语管理）拿不到 MainWin，就靠这个函数跟上主界面当前的主题。 */
const char *theme_saved_id(void) {
    static char buf[24];
    snprintf(buf, sizeof(buf), "%s", theme_default()->id);
    char *dir = g_build_filename(g_get_user_config_dir(), "luntib", NULL);
    char *path = g_build_filename(dir, "view.json", NULL);
    g_free(dir);
    char *txt = NULL;
    if (g_file_get_contents(path, &txt, NULL, NULL) && txt) {
        const char *p = strstr(txt, "\"theme\"");
        if (p) {
            p = strchr(p, ':');
            if (p) {
                p++;
                while (*p == ' ' || *p == '\t') p++;
                if (*p == '"') {
                    p++;
                    const char *e = strchr(p, '"');
                    if (e) {
                        size_t n = (size_t)(e - p);
                        if (n >= sizeof(buf)) n = sizeof(buf) - 1;
                        memcpy(buf, p, n);
                        buf[n] = 0;
                        /* 校验 id 有效，避免坏配置让界面用不上主题 */
                        if (strcmp(theme_by_id(buf)->id, buf) != 0)
                            snprintf(buf, sizeof(buf), "%s", theme_default()->id);
                    }
                }
            }
        }
        g_free(txt);
    }
    g_free(path);
    return buf;
}

/* 对话框共用主题样式。fdroot = 节日管理，qdroot = 提示语管理，
 * sdroot = 系统设置，tdroot = 待办事项（管理窗与详情弹窗共用）。
 * 所有颜色都取主题字段，切换主题时重新生成并替换 provider 即可生效。 */
char *theme_make_dialog_css(const Theme *t) {
    return theme_make_dialog_css_scale(t, 1.0);
}

char *theme_make_dialog_css_scale(const Theme *t, double check_scale) {
    if (!t) t = theme_default();
    if (check_scale < 0.6 || check_scale > 1.6) check_scale = 1.0;
    GString *s = g_string_new(NULL);
    g_string_append_printf(s,
        /* ---- 窗口与通用文字 ----
         * 所有配置对话框共用一套字号阶梯：正文/控件 12px、辅助说明 11px、
         * 分组/表单标题 13px 粗体、详情大标题 15px 粗体。此前各控件混杂
         * 11 / 11.5 / 12 / 12.5 / 13.5px，甚至普通 label 继承 GTK 主题
         * 默认字号，导致同一页看起来大小不一。 */
        "#fdroot, #qdroot, #sdroot, #tdroot { background: %s; font-size: 12px; }\n"
        "#fdroot label, #qdroot label, #sdroot label, #tdroot label {"
        "  font-family: 'Noto Serif CJK SC', serif; font-size: 12px; }\n"
        "#sdroot checkbutton label, #sdroot radio button label {"
        "  font-size: 12px; color: %s; }\n"
        /* ---- 待办事项 ---- */
        "#tddatelabel { font-size: 15px; font-weight: bold; color: %s; }\n"
        "#tdcount { font-size: 11px; color: %s; }\n"
        "#tdpanel { background: %s; border: 1px solid %s;"
        "  border-radius: 8px; padding: 10px; }\n"
        "#tdlist { background: transparent; }\n"
        "#tdempty { font-size: 12px; color: %s; }\n"
        "#tdrow { padding: 2px 0; }\n"
        "#tddatehead { font-size: 11px; font-weight: bold; color: #8b6f4e; }\n"
        "#tdfilterrow entry, #tdfilterrow combobox button { min-height: 22px; font-size: 12px; }\n"
        "#tdbatchbar { background: rgba(173,59,44,0.08); border-radius: 6px;"
        "  padding: 3px 6px; }\n"
        "button#tdcheck.sel { background: #ad3b2c; border-color: #ad3b2c;"
        "  color: #ffffff; }\n"
        "#tdformtitle { font-size: 13px; font-weight: bold; color: %s; }\n"
        "#tdhint { font-size: 11px; color: %s; }\n"
        "#tdstatus { font-size: 11px; color: %s; }\n"
        "button#tdcheck { background: %s; border: 1px solid %s;"
        "  border-radius: 4px; box-shadow: none; padding: 0;"
        "  min-height: 1.15em; min-width: 1.15em;"
        "  font-size: %.1fpx; color: %s; }\n"
        "button#tdcheck:hover { border-color: %s; }\n"
        "button#tdcheck.done { background: %s; border-color: %s; color: #ffffff; }\n"
        "button#tdopen { background: transparent; border: none; box-shadow: none;"
        "  padding: 1px 2px; min-height: 0; font-size: 12px; color: %s; }\n"
        "button#tdopen:hover { color: %s; }\n"
        "button#tdopen.done { color: %s; }\n"
        "#tdsummary { font-size: 12px; color: %s; }\n"
        "#tdtext, #tdtext text { background: %s; color: %s;"
        "  font-family: 'Noto Serif CJK SC', serif; font-size: 12px; }\n"
        "scrolledwindow#tdtextsw { background: %s; border: 1px solid %s;"
        "  border-radius: 6px; }\n"
        "#tddetailtitle { font-size: 15px; color: %s; }\n"
        "#tddetailsum { font-size: 12px; color: %s; }\n"
        "#tddetailmeta { font-size: 11px; color: %s; }\n"
        "#tddetailbody { font-size: 12.5px; color: %s; }\n"
        /* ---- 节日管理 ---- */
        "#festname { font-size: 13px; color: %s; font-weight: bold; }\n"
        "#festname.quiet { opacity: 0.62; font-weight: normal; font-style: italic; }\n"
        "#festdesc { font-size: 11px; color: %s; }\n"
        "#festintro { color: %s; font-size: 11px; }\n"
        "#grouphead { font-size: 11.5px; color: %s; font-weight: bold;"
        "  letter-spacing: 1px; }\n"
        "#empty { color: %s; font-size: 12px; }\n"
        "#count { color: %s; font-size: 11px; }\n"
        "#festrow { padding: 1px 0; }\n"
        "#formpanel { background: %s; border: 1px solid %s;"
        "  border-radius: 8px; padding: 14px; }\n"
        "#formpanel label { font-size: 12px; color: %s; }\n"
        "#formtitle { font-size: 13px; color: %s; font-weight: bold; }\n"
        /* ---- 提示语管理 ---- */
        "#qdcol { background: %s; border: 1px solid %s;"
        "  border-radius: 8px; padding: 8px; }\n"
        "#qlabel { font-size: 12px; color: %s; }\n"
        "#qhead { font-size: 13px; color: %s; font-weight: bold; }\n"
        "#qnum { font-size: 11px; color: %s; min-width: 18px;"
        "  font-family: 'DejaVu Sans Mono', monospace; }\n"
        "#qitem { font-size: 12px; color: %s; }\n"
        "#qempty { color: %s; font-size: 12px; }\n"
        "#qstatus { color: %s; font-size: 11px; }\n"
        "#qpreview { color: %s; font-size: 12px; }\n"
        "#qrow { padding: 1px 0; }\n"
        "#qtext, #qtext text { background: %s; color: %s;"
        "  font-family: 'Noto Serif CJK SC', serif; font-size: 12px; }\n"
        "scrolledwindow#qtvsw { background: %s; border: 1px solid %s;"
        "  border-radius: 6px; }\n"
        /* ---- 两窗共用的控件 ---- */
        "button#mini, button#tdbatchtoggle { background: %s; border: 1px solid %s;"
        "  border-radius: 6px; box-shadow: none; padding: 2px 9px;"
        "  font-size: 11.5px; color: %s; min-height: 18px; }\n"
        "button#mini:hover, button#tdbatchtoggle:hover { background: %s; border-color: %s; }\n"
        "button#mini_danger { background: %s; border: 1px solid %s;"
        "  border-radius: 6px; box-shadow: none; padding: 2px 9px;"
        "  font-size: 11.5px; color: %s; min-height: 18px; }\n"
        "button#mini_danger:hover { background: %s; }\n"
        "button#qselect { background: transparent; border: none;"
        "  box-shadow: none; padding: 2px 4px; min-height: 0; color: %s; }\n"
        "button#qselect.on { background: %s; border-radius: 4px; }\n"
        "button#qselect:hover { background: %s; border-radius: 4px; }\n"
        "checkbutton#qcheck label, checkbutton#qitalic label {"
        "  font-size: 12px; color: %s; }\n"
        "#fdroot entry, #qdroot entry, #sdroot entry, #tdroot entry { background: %s;"
        "  color: %s; border: 1px solid %s; border-radius: 6px; box-shadow: none;"
        "  padding: 2px 6px; }\n"
        "#fdroot entry:focus, #qdroot entry:focus, #sdroot entry:focus,"
        "  #tdroot entry:focus { border-color: %s; }\n"
        "entry { min-height: 24px; font-size: 12px; }\n"
        "spinbutton { font-size: 12px; }\n"
        "combobox button { font-size: 12px; min-height: 24px; }\n"
        "notebook tab { padding: 6px 18px; }\n"
        "scrollbar { background: transparent; }\n"
        "scrollbar slider { background: rgba(150,135,110,0.35);"
        "  border-radius: 3px; min-width: 5px; }\n"
        /* ---- Markdown 编辑工具栏（待办详述 / 备忘录共用） ---- */
        "#mditoolbar { background: transparent; padding: 2px 0 0 0; }\n"
        "button#mditool { background: %s; border: 1px solid %s;"
        "  border-radius: 4px; box-shadow: none; padding: 1px 7px;"
        "  font-size: 11.5px; color: %s; min-height: 18px; }\n"
        "button#mditool:hover { background: %s; border-color: %s; }\n",
        t->paper,
        t->ink,                 /* #sdroot checkbutton/radio label */
        t->ink,                 /* #tddatelabel */
        t->ink3,                /* #tdcount */
        t->card, t->line,       /* #tdpanel */
        t->ink3,                /* #tdempty */
        t->ink,                 /* #tdformtitle */
        t->ink3,                /* #tdhint */
        t->ink3,                /* #tdstatus */
        t->card, t->line, 13.0 * check_scale, t->ink3, t->ink3, /* #tdcheck 常态（尺寸随字号） */
        C_GREEN, C_GREEN,       /* #tdcheck.done */
        t->ink, C_RED, t->ink3, /* #tdopen / hover / done */
        t->ink2,                /* #tdsummary */
        t->card, t->ink,        /* #tdtext */
        t->card, t->line,       /* #tdtextsw */
        t->ink, t->ink2, t->ink3, t->ink,   /* detail */
        t->ink, t->ink3, t->ink3, C_GOLD, t->ink3, t->ink2,
        t->card, t->line, t->ink2, t->ink,
        t->card, t->line, t->ink2, t->ink, t->ink3, t->ink, t->ink3, t->ink2, t->ink2,
        t->card, t->ink, t->card, t->line,
        t->card, t->line, t->ink2, t->card2, C_GOLD,
        t->card, t->line, C_RED, C_RED_SOFT,
        t->ink, t->card2, t->paper2, t->ink,
        t->paper2, t->ink, t->line, C_GOLD,
        t->card, t->line, t->ink, t->paper2, t->ink3); /* #mditoolbar / #mditool */
    /* 类别管理卡片与预览：沿用主题纸色/描边，随主题换肤 */
    g_string_append_printf(s,
        "#catcard { background: %s; border: 1px solid %s;"
        "  border-radius: 8px; padding: 10px; }\n"
        "#catpreview { font-size: 12px; color: %s; }\n"
        "#catdlgpreview { font-size: 14px; font-weight: bold; }\n",
        t->card, t->line, t->ink2);
    /* 待办便捷新增栏与主「保存」按钮：保存键固定可见且视觉突出 */
    g_string_append_printf(s,
        "#tdquickbar { background: %s; border: 1px solid %s;"
        "  border-radius: 6px; padding: 3px 5px; }\n"
        "entry#tdquick { min-height: 24px; font-size: 12px; }\n"
        "scrolledwindow#tdformsw { background: transparent; border: none; }\n"
        "box#tdformactions { border-top: 1px solid %s; padding-top: 4px; }\n"
        "button#tdsave { background: %s; border: 1px solid %s;"
        "  border-radius: 6px; box-shadow: none; padding: 4px 16px;"
        "  font-size: 12.5px; font-weight: bold; color: #ffffff; min-height: 28px; }\n"
        "button#tdsave:hover { background: %s; border-color: %s; }\n"
        "button#tdquickadd { background: %s; border: 1px solid %s;"
        "  border-radius: 6px; box-shadow: none; padding: 2px 9px;"
        "  font-size: 11.5px; color: %s; min-height: 18px; }\n"
        "button#tdquickadd:hover { background: %s; border-color: %s; }\n",
        t->card, t->line, t->line, C_RED, C_RED, "#8f2b1f", "#8f2b1f",
        t->card2, t->line, t->ink, t->paper2, C_GOLD);
    return g_string_free(s, FALSE);
}

/* 桌面浮窗主题样式：与 theme_make_css / theme_make_dialog_css 用同一套
 * Theme 字段，切主题时重新生成即可让浮窗和主窗、对话框一起换肤。 */
char *theme_make_widget_css(const Theme *t, gboolean composited) {
    return theme_make_widget_css_alpha(t, composited, 0.94);
}

char *theme_make_widget_css_alpha(const Theme *t, gboolean composited, double opacity) {
    if (!t) t = theme_default();
    if (opacity <= 0.0 || opacity > 1.0) opacity = 0.94;
    int pr = 0xfa, pg = 0xf7, pb = 0xf1;
    if (sscanf(t->paper, "#%02x%02x%02x", &pr, &pg, &pb) != 3) {
        pr = 0xfa; pg = 0xf7; pb = 0xf1;
    }
    char bg[48];
    if (composited) snprintf(bg, sizeof(bg), "rgba(%d,%d,%d,%.2f)", pr, pg, pb, opacity);
    else snprintf(bg, sizeof(bg), "%s", t->paper);

    GString *s = g_string_new(NULL);
    g_string_append_printf(s,
        "#widget { background: %s; border: 1px solid %s;"
        "  border-radius: 10px; box-shadow: 0 3px 14px rgba(60,45,25,0.16); }\n"
        "#inner { padding: 9px 13px 9px 10px; }\n"
        "#accent { background: %s; border-radius: 2px; }\n"
        "#widget label, #widget #wsep { font-family: 'Noto Serif CJK SC', serif; }\n"
        "#wsolar { color: %s; font-size: 13px; font-weight: bold; }\n"
        "#wlunar { color: %s; font-size: 12px; }\n"
        "#wtibetan { color: %s; font-size: 12px; }\n"
        "#wsep { background: %s; min-height: 1px; }\n"
        "#wfest { color: %s; font-size: 11px; padding-top: 1px; }\n"
        "#wfestnear { color: %s; font-size: 11px; padding-top: 1px; }\n"
        "#wjieqiraw { min-width: 0; }\n"
        "#wjieqi { color: %s; font-size: 11px; padding-top: 1px; }\n"
        "#wquote { color: %s; font-size: 10.5px; font-style: italic;"
        "  padding-top: 2px; }\n"
        "#wtodohdr { color: %s; font-size: 11px; font-weight: bold; }\n"
        "button#wtodohdrbtn { background: transparent; border: none; box-shadow: none;"
        "  padding: 0 2px 0 0; min-height: 0; color: %s; font-size: 11px; font-weight: bold; }\n"
        "button#wtodohdrbtn:hover { color: %s; }\n"
        "#wtodocount { color: %s; font-size: 10px; padding-left: 4px; }\n"
        "#wtodocount.all { color: %s; }\n"
        "button#wtodoadd { background: transparent; border: 1px solid %s;"
        "  border-radius: 6px; box-shadow: none; padding: 0 6px; min-height: 16px;"
        "  min-width: 0; font-size: 10px; color: %s; }\n"
        "button#wtodoadd:hover { background: %s; border-color: %s; color: %s; }\n"
        "button#wtodocheck { background: %s; border: 1px solid %s;"
        "  border-radius: 4px; box-shadow: none; padding: 0; min-height: 14px;"
        "  min-width: 14px; font-size: 10px; color: %s; }\n"
        "button#wtodocheck:hover { border-color: %s; }\n"
        "button#wtodocheck.done { background: %s; border-color: %s;"
        "  color: #ffffff; }\n"
        "button#wtodotitle { background: transparent; border: none; box-shadow: none;"
        "  padding: 0 2px; min-height: 0; font-size: 11.5px; color: %s; }\n"
        "button#wtodotitle:hover { color: %s; }\n"
        "button#wtodotitle.done { color: %s; }\n"
        "button#wtodotitle-long { background: transparent; border: none; box-shadow: none;"
        "  padding: 0 2px; min-height: 0; font-size: 11.5px; color: %s; }\n"
        "button#wtodotitle-recur { background: transparent; border: none; box-shadow: none;"
        "  padding: 0 2px; min-height: 0; font-size: 11.5px; color: %s; }\n"
        "#wtododue { color: %s; font-size: 9.5px; padding-left: 16px; }\n"
        "#wtododue.inline { padding-left: 0; }\n"
        "#wtododue.done { opacity: 0.55; }\n"
        "#wtodoempty { color: %s; font-size: 10.5px; padding: 1px 0 0 2px; }\n",
        bg, t->line,
        C_RED,
        t->ink,
        C_RED,                 /* #wlunar（会被 feststyle 类别色覆盖） */
        C_BLUE,
        t->line,
        C_GOLD, t->ink3,
        C_GREEN,
        t->ink3,
        t->ink2, t->ink2, C_RED, t->ink3,
        C_GREEN,
        t->line, t->ink3,
        t->card2, C_RED, C_RED,
        t->card, t->line, t->card,
        C_RED,
        C_GREEN, C_GREEN,
        t->ink, C_RED, t->ink3,
        C_BLUE, C_PURPLE,
        C_RED, t->ink3);
    /* 行首圆形「⇄」交换图标：与圆形小图标风格一致 */
    g_string_append_printf(s,
        "button#wcardswapbtn { background: %s; border: 1px solid %s;"
        "  border-radius: 50%%; box-shadow: none; padding: 0;"
        "  min-width: 16px; min-height: 16px; font-size: 11px; color: %s; }\n"
        "button#wcardswapbtn:hover { background: %s; color: %s; }\n",
        t->card, t->line, C_RED, t->card2, C_RED);
    return g_string_free(s, FALSE);
}
