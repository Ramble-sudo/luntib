/* memo.h —— 灵感备忘录（无提醒、无截止时间的 Markdown 随手记）
 *
 * 与待办事项共用同一套持久化风格，但更轻：只有标题、Markdown 正文、
 * 创建/修改时间，没有完成状态、提醒、最终期限或循环规则。
 * 配置：~/.config/luntib/memos.json
 *   { "next": 2, "items": [
 *       { "id":"1", "title":"...", "created":"2026-12-26T21:30:00",
 *         "updated":"2026-12-26T21:30:00", "content":"# 标题\n\nMarkdown 正文…" } ] }
 */
#ifndef LUNTIB_MEMO_H
#define LUNTIB_MEMO_H

#include <glib.h>
#include <stddef.h>

typedef struct {
    char id[24];
    char title[256];
    char created[32];   /* "YYYY-MM-DDTHH:MM:SS" */
    char updated[32];
    char *content;      /* Markdown 正文（拥有所有权） */
} MemoItem;

typedef struct MemoStore MemoStore;

/* 载入配置；path=NULL 用默认路径；首次运行写入空文件。 */
MemoStore *memo_new(const char *path);
void memo_free(MemoStore *ms);

const char *memo_path(MemoStore *ms);
char *memo_default_path(void);

/* 文件 mtime 变化才重载；返回 TRUE 表示确实重载。 */
gboolean memo_reload_if_changed(MemoStore *ms);

int memo_count(MemoStore *ms);
const MemoItem *memo_get(MemoStore *ms, int i);       /* 越界返回 NULL，借自 store */
int memo_find(MemoStore *ms, const char *id);
const MemoItem *memo_find_ptr(MemoStore *ms, const char *id);

/* 新增 / 修改 / 删除。title 空时用正文首行或「无标题」；新增返回新 id。 */
char *memo_add(MemoStore *ms, const char *title, const char *content);
gboolean memo_update(MemoStore *ms, const char *id,
                     const char *title, const char *content);
gboolean memo_remove(MemoStore *ms, const char *id);

/* 当前本地时间戳 "YYYY-MM-DDTHH:MM:SS" */
void memo_now_stamp(char *buf, size_t n);

/* 导出：fmt 0=Markdown 1=JSON 2=纯文本；keyword 非空时按标题/正文过滤。
 * 返回 malloc 字符串，调用方 g_free。 */
typedef enum {
    MEMO_EXPORT_MD = 0,
    MEMO_EXPORT_JSON = 1,
    MEMO_EXPORT_TEXT = 2
} MemoExportFormat;
char *memo_export(MemoStore *ms, const char *keyword, MemoExportFormat fmt);

#endif /* LUNTIB_MEMO_H */
