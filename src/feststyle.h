/* feststyle.h —— 按类别自定义字体与颜色
 *
 * 配置：~/.config/luntib/feststyle.json
 *   旧格式 { "font":"", "size":0, "color":"" } 仍然有效，作为「全局兜底」；
 *   新格式额外带 "styles": { "<kind>": {"font":"","size":0,"color":""}, ... }。
 *
 * 一共 FESTK_COUNT 类（公历/农历/藏历/七类节日/三类待办/浮窗提示语），
 * 每类可单独设置字体族、字号、颜色。留空 / 0 表示用该类的默认语义色。
 *
 * 各消费方各持有一个 FestStyleModel 指向同一文件；每次刷新前调用
 * feststyle_reload_if_changed() 感知设置对话框在别处的修改，再用
 * feststyle_make_css() 生成统一的覆盖样式表（主窗与浮窗共用一份）。
 */
#ifndef LUNTIB_FESTSTYLE_H
#define LUNTIB_FESTSTYLE_H

#include <glib.h>
#include "theme.h"

typedef struct {
    char font[64];   /* 字体族，空串 = 沿用默认 */
    int  size;       /* 字号（px），0 = 沿用各位置默认 */
    char color[32];  /* 颜色 #RRGGBB，空串 = 沿用该类默认语义色 */
} FestStyle;

/* 类别：字体/颜色/小图标都按这个枚举统一索引 */
typedef enum {
    FESTK_SOLAR = 0,        /* 公历 */
    FESTK_LUNAR,            /* 农历 */
    FESTK_TIBETAN,          /* 藏历 */
    FESTK_FEST_LUNAR,       /* 农历传统节日 */
    FESTK_FEST_TIBETAN,     /* 藏历传统节日 */
    FESTK_JIEQI,            /* 二十四节气 */
    FESTK_FEST_HAN,         /* 汉传佛教节日 */
    FESTK_FEST_HANFAST,     /* 汉传佛教每月斋日 */
    FESTK_FEST_TIBSPECIAL,  /* 藏传佛教殊胜日 */
    FESTK_FEST_SOLAR,       /* 公历节日与假期（元旦/劳动节/国庆/圣诞等） */
    FESTK_TODO_DAILY,       /* 单日待办事项 */
    FESTK_TODO_LONGTERM,    /* 长期待办事项 */
    FESTK_TODO_RECURRING,   /* 循环待办事项 */
    FESTK_QUOTE,            /* 浮窗提示语 */
    FESTK_COUNT
} FestKind;

typedef struct FestStyleModel FestStyleModel;

/* ---- 原有全局样式 API（保留兼容，作用于所有类别的兜底） ---- */
FestStyleModel *feststyle_new(const char *path);
void feststyle_free(FestStyleModel *fs);
const FestStyle *feststyle_get(FestStyleModel *fs);
gboolean feststyle_reload_if_changed(FestStyleModel *fs);
void feststyle_set(FestStyleModel *fs, const FestStyle *style);
void feststyle_reset(FestStyleModel *fs);
char *feststyle_default_path(void);
const char *feststyle_path(FestStyleModel *fs);
void feststyle_sanitize_font(const char *font, char *out, size_t n);
gboolean feststyle_valid_color(const char *color);

/* ---- 类别元数据 ---- */
const char *feststyle_kind_id(FestKind k);
const char *feststyle_kind_name(FestKind k);
/* 该类别的默认语义色（固定值；主题相关类见 feststyle_kind_color） */
const char *feststyle_kind_default_color(FestKind k);
/* CSS 选择器列表（多个 widget name / class，逗号分隔） */
const char *feststyle_kind_selector(FestKind k);
FestKind feststyle_kind_by_id(const char *id);

/* 实际生效颜色：自定义色优先，否则默认语义色（主题相关类取主题 ink）。 */
const char *feststyle_kind_color(FestStyleModel *fs, FestKind k, const Theme *t);

/* 类别样式：未单独配置时回退到全局三字段（旧格式兼容）。
 * 返回的指针在下次 reload/set 前有效。 */
const FestStyle *feststyle_rule(FestStyleModel *fs, FestKind k);
void feststyle_set_rule(FestStyleModel *fs, FestKind k, const FestStyle *style);
/* 只清掉指定类别的自定义配置（回到全局兜底）。 */
void feststyle_reset_rule(FestStyleModel *fs, FestKind k);
void feststyle_reset_all(FestStyleModel *fs);

/* ---- 按类别显示开关（保存在同一份 feststyle.json 的 styles.<kind>.visible） ----
 * 缺省 TRUE；FALSE 表示在月/周/日视图、当日详情与浮窗里隐藏该类别。
 * 「显示与历法」页用这两个接口控制各类别的显示/隐藏。 */
gboolean feststyle_kind_visible(FestStyleModel *fs, FestKind k);
void feststyle_set_kind_visible(FestStyleModel *fs, FestKind k, gboolean visible);
/* 当前类别是否同时设置了样式或隐藏（用于判断「已自定义」） */
gboolean feststyle_kind_configured(FestStyleModel *fs, FestKind k);

/* 生成统一覆盖 CSS：每个类别一条规则，颜色默认也输出以消除各视图色差。
 * 调用方以 APPLICATION+3 优先级加到 screen 上即可覆盖主题样式。 */
char *feststyle_make_css(FestStyleModel *fs, const Theme *t);

#endif /* LUNTIB_FESTSTYLE_H */
