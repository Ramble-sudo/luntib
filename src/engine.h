/* engine.h —— 农历/藏历/节日引擎的 C 桥接层
 * 内部用 Duktape 加载网页项目原有的 JS 历法代码，对外暴露简单 C 接口。
 */
#ifndef LTC_ENGINE_H
#define LTC_ENGINE_H

#include <stddef.h>

typedef struct Engine Engine;

/* 创建引擎。config_dir 用于存放 localStorage 持久化文件（会自行创建）。
 * 返回 NULL 表示初始化失败，错误信息写到 stderr。 */
Engine *engine_new(const char *config_dir);
void engine_free(Engine *e);

/* 把内存中的 localStorage 数据写回配置文件。修改节日后调用。 */
int engine_save_store(Engine *e);

/* 取今日悬浮提示文本（多行：公历/农历/藏历/今日节日/临近节日）。
 * 返回 malloc 分配的字符串，调用方负责 free()。 */
char *engine_tooltip_text(Engine *e);

/* 取面板所需的完整数据，JSON 字符串。字段见 engine.c 里的 PANEL_JS。
 * 返回 malloc 分配的字符串，调用方负责 free()。 */
char *engine_panel_json(Engine *e);

/* 自定义节日管理：入参/返回均为 JSON。
 * engine_custom_list 返回数组 JSON；add/update/remove 返回 NULL 表示成功，
 * 否则返回 malloc 的错误信息字符串。 */
char *engine_custom_list(Engine *e);
char *engine_custom_add(Engine *e, const char *rule_json);
char *engine_custom_update(Engine *e, const char *id, const char *patch_json);
char *engine_custom_remove(Engine *e, const char *id);

/* 内置节日启用/停用：off=1 停用，off=0 启用。返回 NULL 表示成功。 */
char *engine_builtin_toggle(Engine *e, const char *id, int off);

/* 给内置节日配置提醒：patch_json 形如
 *   {"remindDays":[7,3,1,0],"remindTime":"20:00","remindMsg":"…","repeat":true,"repeatMin":30}
 * 传 NULL 或空串表示清除覆盖、恢复内置默认。返回 NULL 表示成功。 */
char *engine_builtin_set_remind(Engine *e, const char *id, const char *patch_json);

/* 预览某个内置节日在临时提醒 patch（可为 NULL）下的接下来几次日期。
 * 规则差异（按月多日/整月/小月回退/节气）由引擎统一处理（供提醒弹窗用）。
 * 返回 JSON：{ "dates": [ { "date":"YYYY-MM-DD", "daysLeft":n }, ... ] } */
char *engine_builtin_preview_json(Engine *e, const char *id,
                                  const char *patch_json, const char *from_ymd);

/* 预览某条节日规则（JSON：{calendar,month,day,leap?,everyMonth?,lastDayFallback?}）
 * 从 from_ymd（"YYYY-MM-DD"，空则今天）起的接下来几次日期，毫秒级。
 * 返回 JSON：{ "dates": [ { "date":"YYYY-MM-DD", "daysLeft":n }, ... ] } */
char *engine_rule_preview_json(Engine *e, const char *rule_json, const char *from_ymd);

/* ---------- 完整界面所需接口 ---------- */

/* 取某月整月数据（含每月首日星期、本月天数、每日摘要），JSON。
 * 结构：
 *   { year, month, daysInMonth, firstWeekday,
 *     days: [ { d, weekday, lunarShort, tibetanShort, isToday,
 *               festivals: [ { name, level, calendar, custom } ],
 *               isJieQi, jieQiName } ] }
 * 返回 malloc 字符串，调用方 free。 */
char *engine_month_json(Engine *e, int year, int month);

/* 取指定公历日的完整详情，JSON。date 格式 "YYYY-MM-DD"。
 * 结构含 solar/lunar/tibetan/yijing/festivals 等，供详情区渲染。
 * 本函数不含"近期节日"——那需要向前扫几十天，单次可达 1 秒，
 * 放进来会拖慢每次点日期。近期节日走 engine_upcoming_json。 */
char *engine_day_json(Engine *e, const char *date_ymd);

/* 取从 date_ymd 起 ahead 天内的节日列表，JSON 数组。
 * 元素：{ name, calendar, days, date }，按 days 升序。
 * 开销随 ahead 线性增长（冷态约 10ms/天），不要在点击回调里直接调大跨度。 */
char *engine_upcoming_json(Engine *e, const char *date_ymd, int ahead);

/* 取内置节日列表（含启用状态），JSON 数组。
 * 元素：{ id, name, short, calendar, month, day, level, everyMonth, disabled } */
char *engine_builtin_json(Engine *e);

/* 导出全部配置（自定义节日 + 内置开关）为 JSON 字符串。 */
char *engine_export_json(Engine *e);

/* 从 JSON 字符串导入配置，覆盖现有。返回 NULL 表示成功。 */
char *engine_import_json(Engine *e, const char *json_text);

/* 预热某月历法缓存：把该月及前后各一周一次算好（约 380ms）。
 * 调用方应放在 g_idle_add 分片或程序启动阶段，不要在交互回调里直接调。 */
void engine_warm_month(Engine *e, int year, int month);

/* 分片预热：从 y/m/d 起算 span 天（只填充缓存，不返回数据）。 */
int engine_warm_slice(Engine *e, int year, int month, int day, int span);

/* 取从公历 y-m-d 起连续 span 天的摘要，JSON：{ days: [ 同 month 接口的每日结构 ] }。
 * 每日额外带 year/month 字段，方便跨月视图判断"是否本月"。供周/日视图使用。 */
char *engine_range_json(Engine *e, int year, int month, int day, int span);

/* 取指定公历日（YYYY-MM-DD，NULL/空=今天）在三种历法下的月日数字，
 * JSON：{ solarMonth, solarDay, lunarMonth, lunarDay, tibetanMonth, tibetanDay }。
 * 供循环待办判断"今天是否落在某历法区间内"。返回 malloc 字符串。 */
char *engine_cal_json(Engine *e, const char *date_ymd);

/* 取"今天到期需要提醒"的节日列表（提醒提前天数命中今天的那批），JSON 数组。
 * 元素：{ id, name, calendar, remindTime:"HH:MM", remindMsg, repeat:0|1,
 *         repeatMin:int, level }。托盘定时器据此决定何时弹通知。 */
char *engine_due_reminders_json(Engine *e);

#endif
