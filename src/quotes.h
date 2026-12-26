/* quotes.h —— 浮窗提示语系统
 *
 * 从多组语料里按「天 / 小时 / 分钟 / 秒」随机挑一条显示。支持内置默认组
 * （格言 / 诗词 / 偈颂 / 藏文 / English）与用户自定义组，配置存 JSON。
 *
 * 内存里维护一份可编辑的组/条目模型（而不是每次改都去改 JSON 文本），
 * 供图形化的「提示语管理」对话框增删改，改完调用 quotes_save() 落盘。
 * 需要保存时由本模块自己把模型序列化回 quotes.json（json.h 是只读解析器，
 * 这里手写序列化，字符串一律过 json_escape 保证转义正确）。
 *
 * 条目支持多行（例如一首完整的诗词），换行用真实换行符存进 JSON（"\\n"）。
 * 显示样式（字体族、字号、是否斜体）存在顶层 "display" 对象里。
 */
#ifndef LUNTIB_QUOTES_H
#define LUNTIB_QUOTES_H

#include <glib.h>

/* 更新频率（旧接口保留，对应「天 / 小时」两档） */
typedef enum {
    QUOTES_HOURLY = 0,   /* 每小时换一条（默认） */
    QUOTES_DAILY  = 1    /* 每天换一条 */
} QuotesFreq;

/* 更新单位 + 数值（新接口，支持秒/分钟/小时/天） */
typedef enum {
    QUOTES_UNIT_SEC  = 0,
    QUOTES_UNIT_MIN  = 1,
    QUOTES_UNIT_HOUR = 2,
    QUOTES_UNIT_DAY  = 3
} QuotesUnit;

/* 显示样式（浮窗里提示语的字体与字号） */
typedef struct {
    char font[64];      /* 提示语正文的字体族，如 "Noto Serif CJK SC"；空串 = 沿用默认 */
    int  size;          /* 正文字号（px），0 = 沿用默认 */
    int  italic;        /* 正文是否斜体 */
    char meta_font[64]; /* 出处 / 作者行的独立字体族；空串 = 默认黑体（Noto Sans CJK SC） */
} QuotesStyle;

/* 提示语分类 */
typedef enum {
    QUOTES_CAT_QUOTE = 0,   /* 名言类：作品 + 作者 */
    QUOTES_CAT_PROVERB,     /* 格言 / 谚语类：一般无作品与作者 */
    QUOTES_CAT_POEM,        /* 诗词类：标题 + 作者 */
    QUOTES_CAT_GATHA,       /* 佛语偈颂类：典籍 + 作者 */
    QUOTES_CAT_OTHER,       /* 其他 / 自定义 */
    QUOTES_CAT_COUNT
} QuotesCategory;

/* 显示模式：随机 / 按顺序（顺序模式跨重启续播） */
typedef enum {
    QUOTES_MODE_RANDOM = 0,
    QUOTES_MODE_ORDER = 1
} QuotesMode;

const char *quotes_category_id(QuotesCategory c);
const char *quotes_category_name(QuotesCategory c);
QuotesCategory quotes_category_from_id(const char *id);
/* 按组名推断类别，用于兼容没有 category 字段的旧配置 */
QuotesCategory quotes_category_guess(const char *group_name);

/* 不透明上下文 */
typedef struct Quotes Quotes;

/* 载入配置。首次运行会写入内置默认组到 path。返回非 NULL。 */
Quotes *quotes_new(const char *path);
void quotes_free(Quotes *q);

/* 取当前应显示的一条（按频率与当前时间确定，同一时段内稳定）。
 * 返回 malloc 字符串，调用方 free；无可用语料时返回空串。 */
char *quotes_pick(Quotes *q);
/* 同上，并输出当前条目的出处（作品/标题/典籍）与作者（均为 malloc，调用方 free） */
char *quotes_pick_ex(Quotes *q, char **source, char **author);
/* 只读查看当前时段会被选中的一条（不推进顺序游标、不写盘），供「预览」使用 */
char *quotes_peek(Quotes *q, char **source, char **author);

/* 「换一条」：把游标往后拨一格，使下一次 quotes_pick 落到同一时段里的
 * 另一条上。不落盘 —— 这只是本次会话的临时偏移。 */
void quotes_rotate(Quotes *q);

/* 取/设频率（旧接口，天/小时两档；与 set_unit 同步） */
QuotesFreq quotes_get_freq(Quotes *q);
void quotes_set_freq(Quotes *q, QuotesFreq freq);

/* 取/设更新单位与数值（>=1）。例：每 5 分钟。 */
QuotesUnit quotes_get_unit(Quotes *q);
void quotes_set_unit(Quotes *q, QuotesUnit unit);
int  quotes_get_value(Quotes *q);
void quotes_set_value(Quotes *q, int value);

/* 距离下一次换条还有多少秒（>=1）。供浮窗定时器按当前周期安排唤醒。 */
int quotes_seconds_to_next(Quotes *q);

/* 取/设显示样式（字体、字号、斜体） */
const QuotesStyle *quotes_get_style(Quotes *q);
void quotes_set_style(Quotes *q, const QuotesStyle *st);

/* 取/设显示模式（随机 / 顺序）与顺序游标（持久化） */
QuotesMode quotes_get_mode(Quotes *q);
void quotes_set_mode(Quotes *q, QuotesMode mode);
int quotes_get_cursor(Quotes *q);
void quotes_set_cursor(Quotes *q, int cursor);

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

/* 组的类别（名言 / 格言谚语 / 诗词 / 佛语偈颂 / 其他） */
QuotesCategory quotes_group_category(Quotes *q, int gi);
void           quotes_group_set_category(Quotes *q, int gi, QuotesCategory c);

int         quotes_item_count(Quotes *q, int gi);
const char *quotes_item_get(Quotes *q, int gi, int ii); /* 内部指针，勿 free */
/* 出处：作品 / 标题 / 典籍；作者。内部指针，勿 free */
const char *quotes_item_source(Quotes *q, int gi, int ii);
const char *quotes_item_author(Quotes *q, int gi, int ii);
/* 追加一条，返回新条目下标；空串返回 -1。text 可含换行 */
int         quotes_item_add(Quotes *q, int gi, const char *text);
int         quotes_item_add_full(Quotes *q, int gi, const char *text,
                                 const char *source, const char *author);
gboolean    quotes_item_set(Quotes *q, int gi, int ii, const char *text);
gboolean    quotes_item_set_full(Quotes *q, int gi, int ii, const char *text,
                                 const char *source, const char *author);
gboolean    quotes_item_remove(Quotes *q, int gi, int ii);

/* 批量导入一段纯文本到组 gi，返回新增条目数；参数非法返回 -1。
 * 条目之间以「独立一行 ---」分隔（去掉行首尾空白后整行等于三个减号）；
 * 行内出现的 -- / --- 或 —— 都不算分隔。条目内部换行原样保留（适合整首诗词），
 * 空条目与条目首尾空白会被清理。支持 \n 与 \r\n 换行。
 * 条目内支持独立一行的「作品/标题/典籍/出处/来源：…」与「作者：…」，
 * 或末行落款「—— 作者《作品》」自动拆出 source 与 author 并从正文剥离。 */
int         quotes_import_text(Quotes *q, int gi, const char *text);

/* 把当前模型写回 quotes.json。成功返回 TRUE。 */
gboolean    quotes_save(Quotes *q);

/* 默认配置路径（调用方 free） */
char *quotes_default_path(void);

/* 当前 Quotes 实际使用的配置文件路径（内部指针，勿 free） */
const char *quotes_path(Quotes *q);

/* ---------- 导出接口（提示语管理「导出…」） ---------- */

typedef enum {
    QUOTES_EXPORT_ALL = 0,      /* 整体：全部组 */
    QUOTES_EXPORT_GROUP = 1,    /* 只导出指定组 */
    QUOTES_EXPORT_CATEGORY = 2  /* 按类别导出（跨组） */
} QuotesExportScope;

typedef enum {
    QUOTES_EXPORT_MD = 0,       /* Markdown（可读、便于分享） */
    QUOTES_EXPORT_JSON = 1,     /* JSON（保真备份，结构与 quotes.json 一致） */
    QUOTES_EXPORT_TEXT = 2      /* 纯文本（与批量导入的 --- 分隔格式兼容） */
} QuotesExportFormat;

/* 按范围/类别/格式导出语料。scope=GROUP 时用 group_idx 指定组；
 * scope=CATEGORY 时用 cat 指定类别。返回 malloc 字符串，调用方 g_free；
 * 无匹配内容返回空串。 */
char *quotes_export(Quotes *q, QuotesExportScope scope, int group_idx,
                    QuotesCategory cat, QuotesExportFormat fmt);

#endif /* LUNTIB_QUOTES_H */
