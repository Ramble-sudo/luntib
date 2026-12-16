/* quotes.h —— 浮窗提示语系统
 *
 * 从多组语料里按「每日」或「每小时」随机挑一条显示。支持内置默认组
 * （格言 / 诗词 / 偈颂 / 藏文 / English）与用户自定义组，配置存 JSON。
 *
 * 内存里维护一份可编辑的组/条目模型（而不是每次改都去改 JSON 文本），
 * 供图形化的「提示语管理」对话框增删改，改完调用 quotes_save() 落盘。
 * 需要保存时由本模块自己把模型序列化回 quotes.json（json.h 是只读解析器，
 * 这里手写序列化，字符串一律过 json_escape 保证转义正确）。
 */
#ifndef LUNTIB_QUOTES_H
#define LUNTIB_QUOTES_H

#include <glib.h>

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

/* 「换一条」：把游标往后拨一格，使下一次 quotes_pick 落到同一时段里的
 * 另一条上。不落盘 —— 这只是本次会话的临时偏移。 */
void quotes_rotate(Quotes *q);

/* 取/设频率（改内存模型，需 quotes_save 才落盘） */
QuotesFreq quotes_get_freq(Quotes *q);
void quotes_set_freq(Quotes *q, QuotesFreq freq);

/* 重新载入配置（外部编辑 quotes.json 后调用） */
void quotes_reload(Quotes *q);

/* 文件 mtime 变了才重新载入。供浮窗/主窗口在刷新时调用，
 * 这样在别处（提示语管理对话框）改完语料，这边下一次刷新就能看到。
 * 返回 TRUE 表示确实重新载入了。 */
gboolean quotes_reload_if_changed(Quotes *q);

/* 当前启用的组名，逗号分隔（malloc，调用方 free） */
char *quotes_active_names(Quotes *q);

/* ---------- 编辑接口（供提示语管理界面使用） ---------- */

int         quotes_group_count(Quotes *q);
const char *quotes_group_name(Quotes *q, int gi);      /* 内部指针，勿 free */
gboolean    quotes_group_enabled(Quotes *q, int gi);
void        quotes_group_set_enabled(Quotes *q, int gi, gboolean en);

/* 新增一个空组，返回新组下标；重名或非法名返回 -1 */
int         quotes_group_add(Quotes *q, const char *name);
/* 改名（重名返回 FALSE） */
gboolean    quotes_group_rename(Quotes *q, int gi, const char *name);
/* 删除整组（不允许删到一组不剩，否则返回 FALSE） */
gboolean    quotes_group_remove(Quotes *q, int gi);

int         quotes_item_count(Quotes *q, int gi);
const char *quotes_item_get(Quotes *q, int gi, int ii); /* 内部指针，勿 free */
/* 追加一条，返回新条目下标；空串返回 -1 */
int         quotes_item_add(Quotes *q, int gi, const char *text);
gboolean    quotes_item_set(Quotes *q, int gi, int ii, const char *text);
gboolean    quotes_item_remove(Quotes *q, int gi, int ii);

/* 把当前模型写回 quotes.json。成功返回 TRUE。 */
gboolean    quotes_save(Quotes *q);

/* 默认配置路径（调用方 free） */
char *quotes_default_path(void);

#endif /* LUNTIB_QUOTES_H */
