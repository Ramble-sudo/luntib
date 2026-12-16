/* quotes.h —— 浮窗提示语系统
 *
 * 从多组语料里按「每日」或「每小时」随机挑一条显示。支持内置默认组
 * （格言 / 诗词 / 偈颂，含中英藏）与用户自定义组，配置存 JSON。
 */
#ifndef LUNTIB_QUOTES_H
#define LUNTIB_QUOTES_H

/* 更新频率 */
typedef enum {
    QUOTES_HOURLY = 0,   /* 每小时换一条（默认） */
    QUOTES_DAILY  = 1    /* 每天换一条 */
} QuotesFreq;

/* 不透明上下文 */
typedef struct Quotes Quotes;

/* 载入配置。首次运行会写入内置默认组到 path。返回非 NULL。 */
Quotes *quotes_new(const char *path);
void quotes_free(Quotes *q);

/* 取当前应显示的一条（按频率与当前时间确定，同一时段内稳定）。
 * 返回 malloc 字符串，调用方 free；无可用语料时返回空串。 */
char *quotes_pick(Quotes *q);

/* 取/设频率 */
QuotesFreq quotes_get_freq(Quotes *q);
void quotes_set_freq(Quotes *q, QuotesFreq freq);

/* 重新载入配置（外部编辑 quotes.json 后调用） */
void quotes_reload(Quotes *q);

/* 当前启用的组名，逗号分隔（malloc，调用方 free） */
char *quotes_active_names(Quotes *q);

/* 默认配置路径（调用方 free） */
char *quotes_default_path(void);

#endif /* LUNTIB_QUOTES_H */
