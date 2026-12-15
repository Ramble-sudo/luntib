/* festdlg.h —— 节日管理对话框
 *
 * 三个分页：
 *   1. 自定义节日：列表 + 新增/编辑/删除
 *   2. 内置节日：勾选启用或停用
 *   3. 配置：导入 / 导出 JSON
 *
 * 所有修改即时写入引擎并落盘，随后通知主窗口刷新。
 */
#ifndef LTC_FESTDLG_H
#define LTC_FESTDLG_H

#include <gtk/gtk.h>

typedef struct FestDlg FestDlg;
typedef struct MainWin MainWin;

/* 创建对话框（不显示）。宿主只用于取 engine 与父窗口，可为 NULL。 */
FestDlg *festdlg_create(MainWin *host);

/* 显示并置前 */
void festdlg_present(FestDlg *d);

/* 销毁。宿主在析构时必须调用，避免悬空。 */
void festdlg_destroy(FestDlg *d);

/* 登记"关闭时通知宿主"的钩子：对话框销毁后把宿主的指针字段清空。
 * owner 指向宿主里保存 FestDlg* 的那个字段。 */
void festdlg_set_owner_ptr(FestDlg *d, FestDlg **owner);

#endif /* LTC_FESTDLG_H */
