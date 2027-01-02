# v1.12.16 更新说明

## 1. 桌面浮窗多个今日节日各自带小图标（～修改）

- 此前浮窗把当天多个节日合并在一个标签里，只有整块左侧一个图标。
- 现在改为逐行显示：第一行沿用 `fest_row`，其余节日由 `fest_extra` 容器动态生成
  独立行（`wfestrow` = 小图标 `wfestic` + 节日名 `wfest`），每个节日按自身类别
  （农历/藏历/佛诞/自定义等）取对应颜色的小图标；仍受「显示小图标」开关控制，
  关闭时隐藏图标。
- `collect_today_festivals()` 改为输出 `TodayFestItem[]`（名称 + 类别），并限制
  最多 16 条；每个节日单独成行，不再用换行符拼接在一个标签中。
- 测试：`test_widget` [13] 增加断言——节日行数等于小图标数，每行都有对应图标。

## 2. 节日/节气提醒通知需确认后才消失（～修改）

- `src/tray.c` `fire_notification()`：
  - `notify_notification_set_timeout(n, NOTIFY_EXPIRES_NEVER)`：永不自动超时；
  - `notify_notification_set_urgency(n, NOTIFY_URGENCY_CRITICAL)`：让 xfce4-notifyd
    等通知服务保持显示，不自动收起；
  - 新增「确认」动作按钮，点击后关闭通知；通知的 `closed` 信号触发后才释放
    对象引用，避免动作回调失效。
- 用户不点击确认或关闭按钮时，通知会一直留在桌面。
