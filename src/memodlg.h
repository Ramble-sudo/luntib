/* memodlg.h —— 「备忘录」管理对话框
 *
 * 类似待办事项的清单 + 编辑表单，但去掉了提醒、完成状态和结束时间：
 * 左侧按修改时间倒序列出所有备忘录（可搜索、新建、删除），
 * 右侧标题 + Markdown 编辑器 + 实时预览（支持编辑/预览/分栏），
 * 改动自动即时保存，并可按关键词/格式导出。
 */
#ifndef LUNTIB_MEMODLG_H
#define LUNTIB_MEMODLG_H

#include <gtk/gtk.h>
#include "memo.h"

typedef struct MemoDlg MemoDlg;

/* 创建对话框（不显示）。ms 生命周期须长于对话框。 */
MemoDlg *memodlg_create(MemoStore *ms);

/* 显示并置前。focus_new=TRUE 时直接新建一条空白备忘录并把焦点放到正文。 */
void memodlg_present(MemoDlg *d, gboolean focus_new);

GtkWidget *memodlg_window(MemoDlg *d);

/* 切换配色主题后调用 */
void memodlg_refresh_theme(MemoDlg *d, const char *id);

void memodlg_destroy(MemoDlg *d);

/* 进程级单例入口：托盘、主界面顶栏、浮窗右键共用同一份数据与窗口 */
void memodlg_open_global(gboolean focus_new);
/* 打开备忘录管理并定位到指定 id（供桌面浮窗条目点击） */
void memodlg_open_global_id(const char *id);
void memodlg_refresh_global_theme(const char *id);
void memodlg_shutdown_global(void);

#endif /* LUNTIB_MEMODLG_H */
