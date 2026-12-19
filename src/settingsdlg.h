/* settingsdlg.h —— 统一「系统设置」对话框（多 TAB）
 *
 * 三个分页，把原先分散在「系统配置」菜单/各管理窗里的设置收拢到一处：
 *   ① 显示与历法：农历/藏历/节日/背景开关，月周日视图，详情栏，
 *                 背景纹样组/翻张/自定义
 *   ② 主题与背景：四套配色主题、背景纹样开关与图形组
 *   ③ 节日字体与颜色：节日文字的字体/字号/颜色 + 实时预览
 *
 * 所有显示类设置通过 mainwin 的公开接口写回（view.json），节日样式通过
 * feststyle 模块写回（feststyle.json）。changed_cb 在每次改动后触发，
 * 供主窗口刷新浮窗/月历/详情。
 */
#ifndef LUNTIB_SETTINGSDLG_H
#define LUNTIB_SETTINGSDLG_H

#include <gtk/gtk.h>
#include "mainwin.h"
#include "feststyle.h"

typedef struct SettingsDlg SettingsDlg;

/* 创建对话框（不显示）。mw / fest 由调用方持有，生命周期须长于 dlg。 */
SettingsDlg *settingsdlg_create(MainWin *mw, FestStyleModel *fest,
                                void (*changed_cb)(void *), void *cb_data);

/* 显示并置前（会先从主窗口同步一遍控件状态） */
void settingsdlg_present(SettingsDlg *d);

GtkWidget *settingsdlg_window(SettingsDlg *d);

void settingsdlg_destroy(SettingsDlg *d);

/* 切换配色主题后调用：重新生成对话框样式并替换旧 provider。
 * id 为 NULL 时按 view.json 里保存的主题。 */
void settingsdlg_refresh_theme(SettingsDlg *d, const char *id);

#endif /* LUNTIB_SETTINGSDLG_H */
