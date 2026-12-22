/* jieqi.h —— 二十四节气独立配置（显示 / 提醒 / 字体颜色）
 *
 * 节气与农历节日并列为一类：可单独开关显示与桌面提醒、自定义提醒时刻和
 * 文字颜色，并在月历格子、详情栏与浮窗使用专属小图标 assets/jieqi.png。
 *
 * 配置：~/.config/luntib/jieqi.json
 *   { "show": true, "remind": false, "remindTime": "08:00", "color": "" }
 * color 留空表示沿用主题默认节气绿（#3f7a4e）。
 *
 * 各消费方各自持有 JieqiModel 指向同一文件；jieqi_get() 内部做 mtime
 * 检测，设置对话框保存后无需显式 reload 即可在下一次刷新生效。
 */
#ifndef LUNTIB_JIEQI_H
#define LUNTIB_JIEQI_H

#include <glib.h>

#define JIEQI_DEFAULT_COLOR "#3f7a4e"
#define JIEQI_DEFAULT_TIME  "08:00"

typedef struct {
    gboolean show;
    gboolean remind;
    char remind_time[8];   /* "HH:MM" */
    char color[32];        /* #RRGGBB，空串 = 默认绿 */
} JieqiCfg;

typedef struct JieqiModel JieqiModel;

JieqiModel *jieqi_new(const char *path);
void jieqi_free(JieqiModel *m);

/* 取当前配置（内部自动检测文件变动并重载） */
const JieqiCfg *jieqi_get(JieqiModel *m);

/* 设置并立即落盘；非法颜色/时刻按默认值处理 */
void jieqi_set(JieqiModel *m, const JieqiCfg *cfg);

/* 恢复默认并落盘 */
void jieqi_reset(JieqiModel *m);

char *jieqi_default_path(void);
const char *jieqi_path(JieqiModel *m);

gboolean jieqi_valid_color(const char *color);
gboolean jieqi_valid_time(const char *time_str);

#endif /* LUNTIB_JIEQI_H */
