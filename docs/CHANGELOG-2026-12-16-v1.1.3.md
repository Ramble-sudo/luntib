# 2026-12-16 v1.1.3 改动说明

针对 v1.1.2 使用中反馈的 7 条问题逐项修复。编译零警告（二进制约 689 KB），
五套测试全过（JSON 67 项、界面 87 项、挂件 75 项、节日 27 项，引擎全部通过），
离屏渲染新增内置节日、四主题对话框与四主题节日管理截图。

---

## 1. 浮窗始终置顶 + 允许调整大小

**置顶失效的根因**：`gtk_window_set_keep_above(TRUE)` 只是设置
`_NET_WM_STATE_ABOVE`，在 Xfwm4 4.20 下，`xdotool windowactivate` 激活其他
窗口、鼠标点击其他窗口标题栏等场景，WM 会把另一个窗口抬到 ABOVE 窗口之上
（此时 `_NET_WM_STATE` 里 ABOVE 仍在，`xprop` 看着正常，但堆叠顺序已被压住）。

**修复**（`widget.c`）：

- 新增 500ms 定时器 `above_guard_tick()`：用 `gdk_screen_get_window_stack()`
  取堆叠列表（底→顶），从本窗口位置往后数；若上方还有可见的普通窗口
  （排除 DOCK / DESKTOP / DND 与 MENU / DROPDOWN_MENU / POPUP_MENU / TOOLTIP，
  以及 `_NET_WM_PID == getpid()` 的本程序主界面/对话框），就调用
  `gdk_window_raise()` 把挂件重新抬到顶。
- `window_pid(GdkWindow *)`：用 `gdk_property_get()` 读 `_NET_WM_PID`
  （返回的 `len` 是字节数，format=32 时取首个 `guint32`）。
- 右键「始终置顶」复选框从 `activate` 改为 `toggled`（`activate` 在菜单
  重建或勾选态设置时可能不触发），切换时同步设置 `keep_above` 并重新置顶。
- 托盘「显示桌面挂件」与启动路径统一走 `widget_show()`：`show_all` +
  `widget_place` + 重新 `keep_above`，避免恢复后仍被压住。

**可调整大小**：

- `gtk_window_set_resizable(TRUE)`；靠近窗口四边 8px 内按左键进入 resize
  模式，按拖的是哪条边/角组合计算新几何，支持左/右/上/下与四个角；
  光标随之变为 `ew-resize` / `ns-resize` / `nwse-resize` / `nesw-resize`。
- 下限 `WIDGET_MIN_W=140`、`WIDGET_MIN_H=60`；拖到下限时对侧边按需平移。
- 松手保存到 `~/.config/luntib/widget.pos`，格式 `x,y,w,h`；读取兼容旧的
  `x,y` 两字段（缺少宽高时用当前窗口尺寸）。启动时 `apply_saved_size()`
  恢复宽高，`widget_place()` 恢复坐标并夹回显示器范围内。
- 右键菜单新增「重置位置与大小」。

**验证**：X11 + Xfwm4 实机拖右下角 `(1889,200)→(1929,230)`，窗口
159×151 → 189×181，`widget.pos` 落盘 `1733,52,189,181`；重启恢复
189×181 @ (1731,52)。激活 leafpad 后 0.5s 内挂件回到
`_NET_CLIENT_LIST_STACKING` 末尾；打开本程序主界面时守护不会把主界面压下去。

---

## 2. 打开过月历/周历/日历后，主界面尺寸变得很大

**根因**：`mainwin_show()` 里的 `gtk_widget_show_all()` 会无视
`gtk_widget_set_visible(FALSE)`，把之前隐藏的月/周/日视图重新显示出来；
三个视图并排参与自然宽度计算，窗口被撑到 1600 多像素，切回月视图后
`gtk_widget_set_visible` 只改可见性、不再设置 `no_show_all`，窗口不缩回。

**修复**（`mainwin.c`）：

- `apply_mode()` 里三个视图与详情栏、右缘展开条都同步调用
  `gtk_widget_set_no_show_all(..., 非当前状态)`，再设 `visible`。
- `mainwin_set_detail_visible()` 同样同步 `no_show_all`。
- 周视图卡片最小宽度 90 → 62（与月格子一致），7 张卡片总宽不超过 880 的
  默认窗口。
- **验证**：`./build.sh render` 中「月 → 周 → 日 → 月」再 `set_view` 触发
  `rebuild_grid()` 的输出 `out-week.png` / `out-day.png` / `out-month-back.png`
  / `out-month-toggle.png` 全部为 **880×620**（修复前周/日视图会把窗口撑到
  1600 多像素且切回月视图不缩回）。

---

## 3. 配色主题只作用于主界面，对话框始终默认淡黄

**修复**：

- `theme.c` 新增 `theme_make_dialog_css(const Theme *)`：为节日管理
  （`#fdroot`）与提示语管理（`#qdroot`）生成与主界面同色系的 CSS，
  并挂到 `GdkScreen`（优先级 `GTK_STYLE_PROVIDER_PRIORITY_APPLICATION`）。
- `FestDlg`、`QuoteDlg` 各保存 `css` provider 与当前 `theme`；新增
  `festdlg_refresh_theme(FestDlg *, const char *)` 与
  `quotedlg_refresh_theme(QuoteDlg *, const char *)`，主题变化时移除旧
  provider 换新的，界面即时刷新。
- `mainwin.c::apply_theme()` 在给主窗口换肤后，调用上面两个函数通知
  已打开的对话框；对话框新建时也用当前主题。
- 对话框输入框原先与面板卡片同为 `card` 色、边框太淡几乎不可见，现改为
  `background: paper2`、`border: 1px solid line`、`border-radius: 6px`、
  `padding: 2px 6px`，聚焦时描 `C_GOLD`。

**验证**：`render_test` 步骤遍历四主题，分别渲染 `out-theme-{warm,green,
cyan,lavender}-fest.png` 与 `-quote.png`，目视确认底色随主题变化且文字、
输入框清晰可读。

---

## 4. 提示语支持文本导入（`--` 分隔）

**模型**（`quotes.c`）：新增 `quotes_import_text(Quotes *, int gi, const char *text)`：

- 逐行扫描，**整行去掉首尾空白后恰好是 `--`** 才是分隔符（`\r` 不计）；
- 条目内部的真实换行原样保留（`import_flush()` 仅在追加非空行时补 `\n`），
  空段跳过；
- 每条去掉首尾空白后入库，返回新增条数；有新增时 `rotate` 归零。

**界面**（`quotedlg.c`）：组列表下方新增「导入文本…」按钮与说明
「条目间用单独一行 -- 分隔，条目内可多行（诗词）」。点击弹出
「导入提示语文本」对话框：

- 顶部说明：导入到组「XX」、分隔规则；
- 多行 `GtkTextView` 可直接粘贴；旁边「从文件读取…」选 `.txt` 文件填入；
- 确定后调用 `quotes_import_text()`，状态栏显示「已导入 N 条到「XX」」，
  空内容提示「没有可导入的内容」。

**验证**：`test_widget.c` [7] 覆盖全角/半角、多行条目、`--` 前后空白、
空段跳过、导入后条目逐字比对与落盘。

---

## 5. 内置节日也能配置提醒

- **存储**：新增 `ltc.builtinRemind.v1`（map：节日 id →
  `{remindDays?, remindTime?, remindMsg?, repeat?, repeatMin?}`），只保存
  覆盖值，未配置的沿用内置规则默认值（`remindDays`、08:00）。
- **引擎**（`engine.c`）：新增 `engine_builtin_set_remind(e, id, cfg_json)`
  写覆盖；`engine_builtin_json()` 输出内置条目的 `customRemind`（是否有
  覆盖）、`remindDays`、`remindTime`、`remindMsg`、`repeat`、`repeatMin`，
  供列表摘要显示。`activeRules()` 用 `withRemind(r)` 合并覆盖；`matches()`
  对农历/藏历的月、闰月、`lastDayFallback`（三十在只有廿九的月份命中）逻辑
  不变，因此提醒走的是与自定义节日相同的通知路径。
- **导出/导入**：`engine_export_json()` 带 `builtinRemind`，
  `engine_import_json()` 校验后合并。
- **界面**（`festdlg.c`）：内置节日页每项显示提醒摘要与「配置提醒…」按钮
  （22 个，各带节日 id）；弹窗可改提前天数（0/1/3/7/15/30 全选）或自定义
  多选、提醒时刻（`HH:MM`）、提醒语句、重复提醒与间隔分钟。

**验证**：`test_engine_ui.c` [9] 写入覆盖 → 列表读到新值 → 导出含
`builtinRemind` → 清空重导 → 恢复；`test_festdlg.c` [7] 断言 22 个内置项
都有配置提醒按钮且带 id，[9] 走引擎路径。

---

## 6. 节日提醒加预览

- 引擎新增 `engine_rule_preview_json(e, rule_json, from_ymd)`：返回
  `{"dates":[{"date":"YYYY-MM-DD","daysLeft":n}, ...]}`，最多 4 个。农历
  逐月扫描；藏历改为调用 `tibetan.js` 新增的
  `matchesInYear(tibYear, monthNum, dayNum, wantLeapMonth)`，按
  `specialDays` 表累加物理月长定位月份起点并还原日序，避免逐日暴力扫描，
  预览由约 2.1s 降到首次 ~46ms、热 ~16–18ms。
- `festdlg.c`：自定义表单底部新增预览标签 `f_preview`，「配置提醒…」弹窗
  内置 `preview`；`preview_text()` 拼接「下次：YYYY-MM-DD（N 天后）/再后：
  …」与提醒摘要（时刻、语句、重复）；日期、历法、提醒改动后即时刷新。
- `lunar-tibetan-cal/js/tibetan.js` 改动后已用 `tools/embed_js.py` 重新
  生成 `src/embedded_js.h`。

---

## 7. 当月月历点别的日期后，「返回今日」焦点不归位

**根因**：`go_today()` 在月视图下只调 `switch_month(y, m)`；而
`switch_month()` 发现选中的日期就在目标月份时不会改写 `selected`，于是
点在当月别的日期后回今天，`selected` 仍是之前那天，毫无反应。

**修复**（`mainwin.c`）：

- `go_today()` 开头无条件 `today_ymd(mw->selected, ...)`；
- 已在当月且网格就绪（`month_loaded && !warm_id`）时不再重新加载，只
  `update_title()` + `sync_selected_cell()` + `render_detail()`，
  避免闪一下白屏；
- 新增 `sync_selected_cell(mw)`：遍历月历网格按 `mw->selected` 同步选中
  样式（不重建网格，避免在按钮回调里销毁自身拿野指针）；`on_day_clicked()`
  点击后也调它，保证点选与高亮一致。

---

## 其他

- 版本号 1.1.3：`pack.sh` 默认 `VER`、关于对话框、README 下载表格与命令示例。
- `render_test.c`：新增 `out-fest-builtin.png` 与四主题 `out-theme-*-fest.png`
  / `out-theme-*-quote.png`。
- `test_widget.c`：新增 [6] 窗口尺寸与可调整大小、[7] 提示语文本导入共 24 项
  断言（总数 75）。
- `README.md`：功能说明更新（对话框主题跟随、文本导入、内置节日提醒与预览、
  挂件可调整大小与置顶守护），已知限制里删除「细粒度提醒只对自定义节日生效」，
  补上锁屏/屏保覆盖属系统行为的说明。
