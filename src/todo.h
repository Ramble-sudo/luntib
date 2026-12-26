/* todo.h —— 每日待办事项
 *
 * 配置：~/.config/luntib/todos.json
 *   { "next": 3, "items": [
 *       { "id":"1", "type":"daily", "date":"2026-12-18", "due":"17:30",
 *         "done":false, "created":"2026-12-18T08:30:00", "done_at":"",
 *         "title":"...", "summary":"...", "detail":"...（Markdown）" } ] }
 *
 * 每条待办有三层文本：
 *   title   标题（单行，浮窗列表里显示它）
 *   summary 概要（单行，浮窗悬停 tooltip 显示它）
 *   detail  详述（多行，支持 Markdown，打开详情后才看得到）
 *
 * 三种任务类型（type）：
 *   daily     当日任务：date 当天、due_hhmm 前完成（默认 17:30）
 *   longterm  长期任务：date（起始日）到 due_ymd（终止日）due_hhmm 前完成
 *   recurring 循环任务：每年 cal 历法的 from_md～to_md 区间内显示
 *             （cal: solar/lunar/tibetan；md: "MM-DD" 月-日；无倒计时）
 *
 * 桌面浮窗、主窗口的「待办事项」管理对话框、托盘每日提醒各自持有
 * 一个 TodoStore 指向同一文件，靠 mtime 检测外部修改（与 quotes /
 * feststyle 同一套做法）。任何写操作都会立即落盘。
 */
#ifndef LUNTIB_TODO_H
#define LUNTIB_TODO_H

#include <glib.h>
#include <stddef.h>

/* 任务类型 */
typedef enum {
    TODO_DAILY = 0,     /* 当日：date 当天 due_hhmm 前 */
    TODO_LONGTERM = 1,  /* 长期：date 起、end_date 止、due_hhmm 前 */
    TODO_RECURRING = 2  /* 循环：每年 cal 历 from_md～to_md 区间 */
} TodoType;

/* 循环任务使用的历法 */
typedef enum {
    TODO_CAL_SOLAR = 0,   /* 公历 */
    TODO_CAL_LUNAR = 1,   /* 农历 */
    TODO_CAL_TIBETAN = 2  /* 藏历 */
} TodoCalendar;

typedef struct {
    char id[24];
    char title[256];
    char summary[512];
    /* 多行 Markdown。为省内存/时间，载入时 detail 可能是 NULL —— 原始内容
     * 留在 detail_raw（指向 TodoStore 的原始文件文本），通过 todo_get /
     * todo_find_ptr 取得条目时会自动解码填回 detail（之后始终非 NULL）。 */
    char *detail;
    const char *detail_raw;   /* 载入时原始 JSON 字符串内容（内部用，勿依赖） */
    size_t detail_rawlen;
    TodoType type;      /* 任务类型 */
    char date[16];      /* 当日/长期：起始归属日 YYYY-MM-DD */
    char due_date[16];  /* 长期任务终止日（当日任务与 date 相同，可空） */
    char due_hhmm[8];   /* 截止时刻 HH:MM（默认 daily=17:30 / long=00:00） */
    TodoCalendar cal;   /* 循环任务历法 */
    char from_md[8];    /* 循环区间起 "MM-DD" */
    char to_md[8];      /* 循环区间止 "MM-DD" */
    gboolean done;
    char created[32];   /* 创建时间 "YYYY-MM-DDTHH:MM:SS" */
    char done_at[32];   /* 完成时间，未完成为空串 */
} TodoItem;

typedef struct TodoStore TodoStore;

/* 载入配置。path 为 NULL 时用默认路径；首次运行写入空文件。
 * 文件损坏时不崩溃，当作空列表处理。 */
TodoStore *todo_new(const char *path);
void todo_free(TodoStore *ts);

const char *todo_path(TodoStore *ts);
char *todo_default_path(void);

/* 文件 mtime 变了才重新载入；返回 TRUE 表示确实重载了。 */
gboolean todo_reload_if_changed(TodoStore *ts);
void todo_reload(TodoStore *ts);

int todo_count(TodoStore *ts);
const TodoItem *todo_get(TodoStore *ts, int i);          /* 越界返回 NULL */
int todo_find(TodoStore *ts, const char *id);            /* 找不到返回 -1 */
const TodoItem *todo_find_ptr(TodoStore *ts, const char *id);

/* 完整字段（新增/修改用）。date 为空或非法时用今天；type 默认是当日。
 * 任务类型相关的设置项：
 *   type=DAILY    : due_hhmm 截止时刻（空=17:30）
 *   type=LONGTERM : due_date 终止日（空=date）、due_hhmm（空=00:00）
 *   type=RECURRING: cal 历法、from_md/to_md 起止月日（"MM-DD"） */
typedef struct {
    TodoType type;
    char date[16];
    char due_date[16];
    char due_hhmm[8];
    TodoCalendar cal;
    char from_md[8];
    char to_md[8];
} TodoExtra;

void todo_extra_default(TodoExtra *x);  /* 填默认值（当日 17:30） */

/* 新增一条（带任务类型字段）。title 为空失败返回 NULL，成功返回新 id。 */
char *todo_add_full(TodoStore *ts, const char *title, const char *summary,
                    const char *detail, const TodoExtra *x);

/* 修改内容（带任务类型，不动完成状态）。title 为空返回 FALSE。 */
gboolean todo_update_full(TodoStore *ts, const char *id, const char *title,
                          const char *summary, const char *detail,
                          const TodoExtra *x);

/* 旧接口：等价于 type=DAILY、默认截止时刻的 full 版本（兼容既有调用）。 */
char *todo_add(TodoStore *ts, const char *title, const char *summary,
               const char *detail, const char *date);
gboolean todo_update(TodoStore *ts, const char *id, const char *title,
                     const char *summary, const char *detail, const char *date);

/* 标记完成 / 未完成（会记录 / 清空 done_at）。 */
gboolean todo_set_done(TodoStore *ts, const char *id, gboolean done);

/* 手动设定 / 补录完成时间。done_at 接受 "YYYY-MM-DDTHH:MM:SS"、
 * "YYYY-MM-DD HH:MM:SS" 或 "YYYY-MM-DD HH:MM"（秒缺省补 00），
 * 存回统一格式 "YYYY-MM-DDTHH:MM:SS"；空串表示取消完成并清空 done_at。
 * 非法格式返回 FALSE 且不改动数据。 */
gboolean todo_set_done_at(TodoStore *ts, const char *id, const char *done_at);

/* 当前本地时间戳 "YYYY-MM-DDTHH:MM:SS"（供界面「此刻」按钮填入完成时间）。 */
void todo_now_stamp(char *buf, size_t n);

gboolean todo_remove(TodoStore *ts, const char *id);

/* 某一天的待办：未完成在前、已完成在后，组内保持原有顺序。
 * 包含：当日任务(date=ymd)、长期任务(date<=ymd<=due_date)、
 * 循环任务(ymd 的月日落在 from_md～to_md 区间内，历法由 cal 指定)。
 * lunar/tibetan 历法需要调用方传入该日历法信息（见 todo_cal_today），
 * solar 不需要；cal_json 传 NULL 时循环任务只按公历判断。
 * include_done=FALSE 时只返回未完成项。
 * 返回 GPtrArray（元素为 TodoItem*，借自 store，勿 free 元素），
 * 用 g_ptr_array_free(arr, TRUE) 释放数组本身。store 为空时返回空数组。 */
GPtrArray *todo_list_for_date_full(TodoStore *ts, const char *ymd,
                                   gboolean include_done, const char *cal_json);
GPtrArray *todo_list_for_date(TodoStore *ts, const char *ymd, gboolean include_done);

/* 类型名称（中文短名）："当日"/"长期"/"每年" */
const char *todo_type_name(TodoType type);
const char *todo_type_key(TodoType type);
TodoType todo_type_from_key(const char *key, TodoType fallback);
const char *todo_cal_name(TodoCalendar cal);
const char *todo_cal_key(TodoCalendar cal);
TodoCalendar todo_cal_from_key(const char *key, TodoCalendar fallback);

/* 某日在该历法下的月日数字（1～12 / 1～31）；非法或缺失返回 FALSE。
 * cal_json 形如 {"solarMonth":12,"solarDay":19,"lunarMonth":11,"lunarDay":1,
 *                "tibetanMonth":10,"tibetanDay":10}，由 engine_due 提供。 */
gboolean todo_cal_md(const char *cal_json, TodoCalendar cal, int *month, int *day);

/* 循环任务在 cal_json 所指日期是否处于区间内（含跨年区间）。 */
gboolean todo_recurring_active(const TodoItem *it, const char *cal_json);

/* 生成浮窗期限文字（malloc，调用方 g_free）：
 * mode 0=倒计时 1=终止日期；precision 0=精确到天 1=天+小时。
 * 当日/长期用 due_hhmm；循环固定返回 "每年 X月X日～X月X日"。 */
char *todo_deadline_text(const TodoItem *it, int mode, int precision);

/* 早于 ymd 且尚未完成的待办（「昨日未完成」提醒用），按日期升序。 */
GPtrArray *todo_list_unfinished_before(TodoStore *ts, const char *ymd);

/* 生成「昨日未完成」桌面通知正文；没有未完成项时返回 NULL。
 * 返回 malloc 字符串，调用方 g_free。 */
char *todo_overdue_notification(TodoStore *ts, const char *today);

/* 详情预览用：纯文本摘要（把 Markdown 标记去掉） */
char *todo_notification_line(const TodoItem *it);

/* ---------- 日期工具 ---------- */
void todo_date_today(char *buf, size_t n);
void todo_date_shift(const char *ymd, int days, char *buf, size_t n);
gboolean todo_valid_date(const char *ymd);

/* 把文本压成单行（换行/制表变空格，合并连续空白，去首尾）。 */
void todo_oneline(const char *in, char *out, size_t n);

/* ---------- 导出接口（待办管理「导出…」） ---------- */

typedef enum {
    TODO_EXPORT_MD = 0,    /* Markdown（分条，含完整 Markdown 详述） */
    TODO_EXPORT_CSV = 1,   /* CSV（UTF-8 BOM，Excel 可直接打开） */
    TODO_EXPORT_JSON = 2   /* JSON（结构与 todos.json 一致，可作备份） */
} TodoExportFormat;

typedef struct {
    const char *time_field; /* NULL/""=不限；"created"/"done_at"/"due_date"/"date" */
    const char *from;       /* 起始日期 YYYY-MM-DD（含） */
    const char *to;         /* 截止日期 YYYY-MM-DD（含） */
    int type;               /* -1=全部；0=daily 1=longterm 2=recurring */
    int done;               /* -1=全部；0=未完成 1=已完成 */
    const char *keyword;    /* 可选关键词（标题/概要/详述） */
} TodoExportFilter;

/* 按筛选条件导出待办。返回 malloc 字符串，调用方 g_free；无匹配返回空串。
 * 时间筛选仅在 time_field 与 at least one of from/to 均给出时生效。 */
char *todo_export(TodoStore *ts, const TodoExportFilter *f, TodoExportFormat fmt);

#endif /* LUNTIB_TODO_H */
