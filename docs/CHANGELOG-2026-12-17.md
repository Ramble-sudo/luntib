# 2026-12-17 桌面版 UI/UX 改进（7 项）

全部改动通过编译（零警告）、5 套共 **315 项**断言与离屏渲染验证；不改动网页版。

---

## 1. 节日管理窗口：默认尺寸更紧凑、可自由缩放

- 默认尺寸 `760×540`（实际被表单最小高度顶成约 760×743）改为 `720×520`，
  显式 `gtk_window_set_resizable(TRUE)`，并通过 geometry hints 允许缩到 `480×340`。
- 右侧表单套入竖向 `GtkScrolledWindow`（横向不滚动），窗口缩小时表单可上下滚动，
  不再把整窗最小高度撑大；`formpanel` 最小宽度 300。
- 历法 / 月份 / 日期三个下拉由纵向堆叠改为三列并排的 `GtkGrid`，显著降低表单高度。
- 内置节日页顶部说明 label 增加自动换行（`line_wrap` + `max_width_chars 46`），
  不再把窗口最小宽度撑到 606。
- 测试：`test_festdlg` 新增「窗口可调整大小」「默认不偏高」「能缩到约 520×360 再放大」
  「说明文字已换行」等断言；渲染 `out-fest.png` / `out-fest-builtin.png` 确认完整可见。

## 2. 点击其他窗口后浮窗闪烁：修复置顶守护误判

根因（用 X11 `xtrace` 与诊断日志实证）：`above_guard_tick` 每 500ms 调
`count_windows_above`，该函数只看 GDK 窗口堆叠顺序，**不检查矩形是否相交**，
且未排除 `GDK_WINDOW_TYPE_HINT_NOTIFICATION`。xfce4-notifyd 的节日提醒通知窗
（238×92 @ 1666,16）位于浮窗（220×140 @ 4300,300）之外，却被当作遮挡，
于是每 500ms 发一次 `gdk_window_raise`（xtrace 观测浮窗 `ConfigureNotify`
以严格 500ms 周期出现），与窗口管理器竞争表现为「点别的窗口浮窗闪一下」。

- `count_windows_above`：跳过 `NOTIFICATION` 类型；用
  `gdk_window_get_frame_extents` 取浮窗外框与每个上方窗口外框，
  仅统计**真正与浮窗相交**的、其他进程的可见窗口。
- `above_guard_tick`：raise 增加 1200ms 防抖（`above_raise_us`），
  即使需要抬升也不会高频刷屏。
- 新增 `window-state-event` 兜底：若窗口管理器清掉 `_NET_WM_STATE_ABOVE`
  而用户仍开着「始终置顶」，立即补回。
- 验证：修复后在真实桌面（XFCE/xfwm4，3 屏）`xtrace` 9 秒内对浮窗
  `ConfigureNotify` 计数为 **0**（修复前每 0.5 秒一次）；通知窗出现时同样为 0。

## 3. 浮窗靠近边缘自动吸附

- 新增 `snap_to_monitor()`：以**指针所在显示器的工作区**（`gdk_monitor_get_workarea`，
  已扣面板/任务栏）为准，窗口左/右/上/下任一边距工作区边缘 ≤24px 即吸附贴边，
  并夹取在工作区内，不会吸到任务栏下面。
- 拖动过程（`on_motion`）实时吸附；松手（`on_release`）以拖动目标位置再吸附一次
  并落盘 `widget.pos` 的 4 字段（`x,y,w,h`）；没有拖动时点击不会误触发吸附。
- 测试：`test_widget` 新增 [6b]，模拟拖到右缘内侧 10px 与上缘内侧 8px，
  断言松手后 `x == workarea 右缘`、`y == workarea 顶边` 且位置已写入 `widget.pos`。

## 4. 节日提醒「预览提醒」按钮

- `mainwin.h/c` 新增通知注入接口：
  `mainwin_set_notify_cb()` / `mainwin_preview_notification(title, body)`；
  未注册回调时返回 `FALSE`、不阻塞（离线/测试环境安全）。
- `tray.c` 创建主窗时注册回调，转发到 `fire_notification()`（与真实提醒走同一套
  libnotify，10 秒、NORMAL 级别）。
- `festdlg.c` 两处都新增**「预览提醒」**按钮（`mini` 样式，不关闭对话框、不写配置）：
  1. 自定义节日表单（预览标签下方），按当前名称/提醒语句发通知；
  2. 内置节日「配置提醒…」弹窗（预览摘要下方），按 `ui.name` 与当前提醒语句发通知。
  标题固定「藏汉双历 · 节日提醒」；提醒语句为空时正文「今天是 XX」，否则用自定义语句。
- 测试：`test_festdlg` 用 fake callback 捕获（不依赖 libnotify）：
  [11] 表单留空语句 → 「今天是 预览节日」；填「记得看月亮」→ 正文为自定义语句；
  预览不保存节日；[12] 模态弹窗中由定时器自动点「预览提醒」再点「取消」，
  断言回调触发、标题正确、正文非空、弹窗关闭。

## 5. 提示语「预览」直接显示到桌面浮窗

- 旧行为：对话框底部只静态拼一行 `预览（每 1 小时）： “……”` 文本。
- 现改为：底部一个**「预览」按钮** + 说明标签「点『预览』把提示语显示到桌面浮窗（…更新）」；
  每个条目行也新增行内**「预览」按钮**（视觉顺序：预览 · 改 · 删）。
- `quotedlg_set_preview_cb()` 注入宿主回调；`widget.c` 新增
  `widget_preview_quote()` / `widget_preview_quote_text()` / `widget_refresh_last()`，
  在浮窗用临时 `preview_text` 覆盖当前提示语，并套用最新 `quotes.json` 的
  字体/字号/斜体样式；浮窗隐藏时会先显示出来。
- 预览在以下时机结束并恢复周期轮换：时段切换、再次编辑/保存提示语、
  「换一条」、点击「重新载入」；浮窗销毁时释放 `preview_text`。
- 浮窗实例用存活列表 `g_live_widgets` 跟踪（多实例/测试场景取最后一个存活的）。
- 测试：`test_widget` [6c] 验证 `widget_preview_quote` 写入文本、单行带弯引号、
  `widget_preview_quote_text` 作用于当前浮窗、清除后恢复；[6d] 验证对话框
  条目行/底部「预览」按钮均触发宿主回调并传出正确文本。

## 6. 多行提示语逐行左对齐，不按引号对齐

- `widget.c` 新增 `format_quote_text()`：**含换行**的提示语原样输出，不再整体包
  `“……”`（旧实现导致首行被开引号顶进一格、末行被闭引号挤到右边，各行错位）；
  **单行**仍保留中文弯引号「“…”」。
- `lab_quote` 显式 `gtk_label_set_justify(..., GTK_JUSTIFY_LEFT)` 并保持
  `xalign = 0`、`line_wrap = TRUE`，多行每行起点一致。
- 验证：`test_widget` [6c] 断言 4 行诗原样显示、首字符不是开引号；
  `render_test` 重新渲染 `out-widget-multiline.png` / `-default.png` 目视确认
  四行左对齐。

## 7. 背景纹样可选图形组，并支持自定义纹样

- `bg.h/c`：
  - 新增 `bg_pixbuf_select(b, y, m, d, group, pick, custom)`：
    `custom` 非空且合法时优先自定义图；`group 0` 自动轮换（与旧行为一致）；
    `group 1..3` 指定组，`pick -1` 组内按日期轮换、`0..7` 固定第几张；
    缺图时组内环绕→跨组回退。
  - `bg_day_slot()` 暴露日期→组/下标算法；`bg_group_label()` 提供
    「自动轮换 / 图案组一/二/三」；`bg_custom_valid()` 校验普通文件、
    扩展名白名单（`.svg/.png/.jpg/.jpeg/.webp`）且可被 gdk-pixbuf 解码。
  - 自定义图按「路径 + mtime」缓存，文件改动后自动重载；非法/缺失/损坏时
    静默回退内置纹样，不崩不弹错。
- `MainWinView` 新增 `bg_group` / `bg_pick` / `bg_custom[512]` 字段；
  `load_view` 给默认值（0 / -1 / ""）并对读入值校验范围，旧版 `view.json`
  缺字段仍按自动轮换；`save_view` 用 `GString` 扩容并按 JSON 转义路径，
  新写 `bggroup` / `bgpick` / `bgcustom`（主题字段位置保持兼容 `theme_saved_id`）。
- `on_bg_draw` 改用 `bg_pixbuf_select(...)`。
- `☰ → 系统配置 → 历法与背景 → 背景纹样…` 子菜单：显示背景纹样开关、
  图形组单选（自动轮换/一/二/三）、上一张/下一张纹样、自定义背景纹样…
  （`GtkFileChooserDialog` + 图片过滤器，非法文件给出提示且不保存）、
  当前自定义文件名（只读）、恢复自动轮换。
- 新增 API：`mainwin_set_bg_group()` / `mainwin_bg_step()` /
  `mainwin_set_bg_custom()` / `mainwin_bg_custom()`。
  选内置组或翻张自动退出自定义模式；恢复自动轮换清空三项并确保背景开启。
- 测试/渲染：`render_test` 新增 `out-bg-group1.png`（组一+手动翻到第 2 张）、
  `out-bg-group3.png`（组三，图案明显不同）、`out-bg-custom.png`
  （程序生成的红斜线 PNG 成功替代内置图）、`out-bg-auto.png`（恢复自动），
  并验证 `.txt` 与不存在文件被拒绝。

---

## 其他

- 「关于」对话框版本文字从 `1.1.3` 更正为 `1.2.0`；`pack.sh` 默认 `VER` 同步为 `1.2.0`。
- README 特点/使用/配置/开发章节同步上述行为与断言数（315 项）、渲染图清单。
