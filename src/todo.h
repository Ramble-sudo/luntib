/* todo.h —— 每日待办事项
 *
 * 配置：~/.config/luntib/todos.json
 *   { "next": 3, "items": [
 *       { "id":"1", "date":"2026-12-18", "done":false,
 *         "created":"2026-12-18T08:30:00", "done_at":"",
 *         "title":"...", "summary":"...", "detail":"...（Markdown）" } ] }
 *
 * 每条待办有三层文本：
 *   title   标题（单行，浮窗列表里显示它）
 *   summary 概要（单行，浮窗悬停 tooltip 显示它）
 *   detail  详述（多行，支持 Markdown，打开详情后才看得到）
 *
 * 桌面浮窗、主窗口的「待办事项」管理对话框、托盘每日提醒各自持有
 * 一个 TodoStore 指向同一文件，靠 mtime 检测外部修改（与 quotes /
 * feststyle 同一套做法）。任何写操作都会立即落盘。
 */
#ifndef LUNTIB_TODO_H
#define LUNTIB_TODO_H

#include <glib.h>

typedef struct {
    char id[24];
    char title[256];
    char summary[512];
    char *detail;       /* 多行 Markdown，始终非 NULL（空串也分配） */
    char date[16];      /* 归属日 YYYY-MM-DD（不含时间，按天安排） */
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

/* 新增一条并落盘。title 去掉换行与首尾空白后为空则失败返回 NULL；
 * 成功返回新 id（malloc，调用方 free）。date 为空或非法时用今天。 */
char *todo_add(TodoStore *ts, const char *title, const char *summary,
               const char *detail, const char *date);

/* 修改内容（不动完成状态）。title 为空返回 FALSE。 */
gboolean todo_update(TodoStore *ts, const char *id, const char *title,
                     const char *summary, const char *detail, const char *date);

/* 标记完成 / 未完成（会记录 / 清空 done_at）。 */
gboolean todo_set_done(TodoStore *ts, const char *id, gboolean done);

gboolean todo_remove(TodoStore *ts, const char *id);

/* 某一天的待办：未完成在前、已完成在后，组内保持原有顺序。
 * include_done=FALSE 时只返回未完成项。
 * 返回 GPtrArray（元素为 TodoItem*，借自 store，勿 free 元素），
 * 用 g_ptr_array_free(arr, TRUE) 释放数组本身。store 为空时返回空数组。 */
GPtrArray *todo_list_for_date(TodoStore *ts, const char *ymd, gboolean include_done);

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

#endif /* LUNTIB_TODO_H */
