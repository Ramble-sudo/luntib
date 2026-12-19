# 2026-12-18 修复：点击下方重叠窗口时浮窗闪烁

## 现象
浮窗下方有另一个窗口时，每次点击下面那个窗口，浮窗都会闪烁一下。

## 根因（X11 真实堆叠取证）
用 XQueryTree 高频采样两个窗口的堆叠顺序，复现出完整跳变：

```
0ms    浮窗 ABOVE（在上）
点击下方同为 _NET_WM_STATE_ABOVE 的窗口 → 浮窗 BELOW（被盖住）
约 500ms 后 → 浮窗 ABOVE（被守护抬回）
```

原来的置顶守护是**反应式**的：`above_guard_tick` 每 500ms 检查堆叠，发现浮窗被压住就
`gdk_window_raise()` 抬回（带 1.2s 防抖）。xfwm4 下两个同为 ABOVE 的窗口重叠时，
点击会把下面的提到浮窗之上，于是必然经历"被盖住 → 最多 500ms 后抬回"的可见跳变，
就是用户看到的闪烁。上一轮把不相交的通知窗排除掉，只解决了误触发，没解决这个真实重叠场景。

## 修复
把浮窗改为 **override-redirect** 窗口，彻底脱离窗口管理器的堆叠管理：
- `widget_create` 连接 `realize` 信号，窗口 realize 时按 `keep_above` 设
  `gdk_window_set_override_redirect()`（必须在 map 前设置）。
- 右键菜单「始终置顶」开关同步切换 OR 状态：开启时 OR=TRUE（防闪烁），
  关闭时 OR=FALSE（切回普通 managed 窗，恢复可被其它窗口正常遮挡的行为）。
- 原有 500ms 守护保留作兜底，对 OR 窗基本不触发。

Xlib 实验验证：同为 ABOVE 的窗口被 raise 两次，OR 浮窗全程保持在上、
从未出现 BELOW；对比修复前"盖住→500ms→抬回"，闪烁从根上消除。

## 验证
- `./build.sh build` 零警告。
- 5 套测试全过（断言 315 → **316**）：新增 `[6a]` 用 XGetWindowAttributes
  断言浮窗 `override_redirect == True`，防止回归。
- 测试构建在缺少 x11 dev 时会自动跳过该断言（`#ifdef GDK_WINDOWING_X11`）。

## 未发布
本修复尚未提交、未打 tag、未发布。等待用户确认后再发版。

---

# 2026-12-18 新功能：自定义节日字体/颜色 + 多 TAB 系统设置

## 需求
1. 添加自定义节日字体和颜色的设置。
2. 设置项越来越多，把系统设置做成多 TAB 方式。

## 实现

### 1. 新的配置模块 `feststyle.c/.h`
- 新增 `~/.config/luntib/feststyle.json`：`{"font":"","size":0,"color":""}`
  （字体族 / 字号 px / `#RRGGBB`，留空或 0 = 沿用主题默认）。
- 与各消费方共用配置：mtime 检测外部修改（与 `quotes.json` 同做法），
  颜色只认 `#RRGGBB`、字体名过滤 CSS 危险字符、字号夹到 0..96。

### 2. 统一「系统设置」对话框 `settingsdlg.c/.h`（GtkNotebook 三页）
- **显示与历法**：农历/藏历/节日开关、月周日视图、详情栏开关
  （复用 `mainwin_get_view/set_view`、`set_mode`、`set_detail_visible`）。
- **主题与背景**：四套配色主题、背景纹样开关，图形组（自动/一/二/三）、
  组内翻张、自定义图片、恢复自动轮换。
- **节日字体与颜色**：字体/字号/颜色选择 + 实时预览 + 恢复默认。
- 主窗口 `☰` 菜单原「系统配置」子菜单替换为「系统设置…」入口；
  换肤时设置对话框同步换肤（`settingsdlg_refresh_theme`）。

### 3. 节日字体/颜色应用到三处显示位置
- **桌面浮窗** `widget.c`：新增高优先级 CSS provider（APPLICATION+3）覆盖
  `#wfest/#wfestnear` 的 font-family / font-size / color。
- **月历格子** `mainwin.c`：同上覆盖 `#cellfest` 及 `.tib/.cus` 变体。
- **详情栏**：节日文字是 Pango markup 画的，CSS 管不到 inline foreground，
  直接在 markup 里按 feststyle 设置 foreground / font_family / size。

## 验证
- `./build.sh build` 零警告。
- 6 套测试全过：新增 `test_settings.c`（三页结构、字体/颜色写盘与回读、
  显示开关写回 view.json、反复开关不崩）；`test_widget.c` 新增 `[13]` 段
  覆盖 feststyle 读写/校验/外部修改重载 + 浮窗 CSS 命中自定义绿的断言。
- `./build.sh render` 生成三张设置对话框截图（`docs/settings-*.png`），
  三页布局均无重叠/裁切。

## 未提交 / 未发布
本功能与上面的闪烁修复都未提交、未打 tag、未发布，等待用户逐个确认。


---

# 2026-12-18 新功能：每日待办事项（Markdown + 浮窗 + 昨日未完成提醒）

## 需求
1. 桌面浮窗显示每日待办事项。
2. 提醒昨日未完成的待办事项。
3. 添加新待办（标题 / 概要 / 详述，详述支持 Markdown）。
4. 确认完成待办（方便简洁）——浮窗里一键勾完成。
5. 浮窗显示标题，悬停（hint）显示概要，打开详情后才看到完整详述。
6. 编译一版，本地查看效果。

## 实现

### 数据模块 `todo.c/.h`
- 配置 `~/.config/luntib/todos.json`：`{ "next": N, "items": [ {id,date,done,created,done_at,title,summary,detail} ] }`。
- 读用 `json.h` 解析、写手工序列化（字符串过 `json_escape`），每次改动立即落盘；
  外部修改靠 mtime 检测重载；坏文件当空列表、不崩溃。
- 标题/概要强制单行（换行、制表、全角空格合并为半角空格）；
  新增 id 从 `next` 自增，手改文件后也不撞号。
- 查询：`todo_list_for_date`（未完成在前、已完成在后）、
  `todo_list_unfinished_before`（早于今天的未完成项，按日期升序）、
  `todo_overdue_notification`（汇总成通知正文）。
- 日期工具用 `GDateTime` 实现，闰年/跨年正确。

### 桌面浮窗 `widget.c`
- 新增「今日待办」区块：标题行（`今日待办` + `完成 x/y` + `＋添加` 按钮）
  与当日清单（每行：完成勾 + 标题按钮）。点击完成勾即 `todo_set_done` 并落盘；
  标题按钮的 tooltip 为概要，点击弹出详情弹窗。
- 清单按内容签名缓存，30 秒定时刷新不重建控件（不闪烁）。
- 无待办时显示「暂无待办」占位行，仍保留「＋添加」入口。
- **昨日未完成提醒**：`widget_refresh` 末尾检查，早于今天且未完成的待办
  每天首次弹一次桌面通知 `藏汉双历 · 昨日待办未完成`，写 `todo-remind.txt`
  跨重启去重；没有通知回调（测试/无托盘）时静默跳过。
- 新增对外接口：`widget_set_notify_cb`、`widget_open_todos_last`；
  右键菜单加「待办事项…」。
- 浮窗打开的待办对话框不设 transient parent（浮窗是 override-redirect 窗）。

### 待办管理对话框 + 详情弹窗 `tododlg.c/.h`
- 管理对话框：顶栏日期切换（前一天/后一天/今天）+ 统计；左侧清单（完成勾、
  标题、概要、编辑、删除）；右侧表单（标题、概要、日期+快捷填充、详述多行文本框、
  保存/取消编辑）；底栏状态与配置文件路径。点「保存」后自动跳到所选日期。
- 详情弹窗：标题（完成加删除线）、概要、日期与创建时间、Markdown 渲染的详述、
  「标记为已完成」勾选。
- **Markdown → Pango markup**：标题（#~######）、粗体、斜体、删除线、行内代码、
  代码块（```）、无序/任务列表、有序列表、引用、分隔线、链接、转义；HTML 特殊字符
  全部转义，不会注入标签。

### 主界面 / 托盘 / 主题
- `mainwin.c`：`☰` 菜单加「待办事项」；`mainwin_open_todos(mw, ymd, focus_new)`；
  换肤时同步待办对话框主题；销毁时释放。
- `tray.c`：托盘菜单加「待办事项」；启动时为浮窗注册通知回调
  （`widget_set_notify_cb`），让待办提醒走与节日提醒相同的 libnotify 通道。
- `theme.c`：`theme_make_dialog_css` 增加 `#tdroot` 的完整样式
  （清单行、完成勾、标题按钮、表单、文本框、详情弹窗），四套主题通用。

## 验证
- `./build.sh build` 零警告零错误。
- `./build.sh test` 8 套全过（含真机修复后新增回归）：新增 `test_todo.c`（数据模型 38 条断言）
  与 `test_tododlg.c`（GUI 25 条断言：对话框新建→JSON 正确、清单完成勾计数、
  Markdown 渲染与转义、详情弹窗概要/标题不二次转义、浮窗标题 + 悬停概要、
  浮窗勾完成落盘、昨日提醒失败可重试及去重）；`test_festdlg.c` 新增主窗口节日
  条目 markup 回归（48 条）。
- `./build.sh render` 生成 `docs/widget-todo.png`、`docs/tododlg.png`、
  `docs/todo-detail.png`，经人工查看：浮窗待办区、管理窗、详情弹窗无重叠/裁切/乱码。

## 真机运行测试（`DISPLAY=:0.0`，Xfce）发现并修复的问题

离屏渲染与自动化测试没覆盖到的三处，都是在真实桌面里点出来的：

1. **主窗口详情栏「今日节日」整行消失（Gtk-WARNING）**
   `mainwin.c` 的 `render_detail_into()` 把未转义的 `<span …>` 开标签
   `open->str` 当 `%s` 传进 `g_markup_printf_escaped()`，被转义成 `&lt;span…`，
   解析失败后整行不显示，日志刷 `Failed to set text … Element "span" was closed`。
   修复：只对节日名 `g_markup_escape_text()`，开标签用 `g_strdup_printf` 直接拼。
   回归：`test_festdlg.c` 新增 `[13]`（名称含 `& < >` 的节日 → 命中 1 条、无
   `&lt;span`、Gtk 警告计数 0）。

2. **待办详情弹窗概要二次转义**
   `tododlg.c` 的 `detail_render()` 先 `g_markup_escape_text` 再
   `g_markup_printf_escaped("<i>%s</i>", es)`，含 `& < >` 的概要显示成字面
   `&amp;`/`&lt;`。修复：只传原文给 `g_markup_printf_escaped`。
   回归：`test_tododlg.c` 新增 `[4b]`（概要 `任务 <A&B> 说明`、标题原文显示、
   关闭后弹窗销毁）。

3. **启动时「昨日未完成待办」提醒让进程 SIGABRT**
   `on_startup()` 里 `widget_show()` / `refresh_everything()` 都会触发
   `widget_refresh → maybe_notify_overdue → fire_notification`，而
   `notify_init("luntib")` 排在它们后面；libnotify 未初始化就
   `notify_notification_show()` 会直接 `Bail out!`（core dump）。
   修复三处：
   - `tray.c`：`notify_init` + `check_reminders` 定时器移到 `notify` 块放到
     `widget_show()` 之前；`fire_notification()` 开头加
     `if (!notify_is_initted()) return FALSE;` 守卫；返回值改为 `gboolean`
     （`TRUE`=已交给通知服务，`FALSE`=没送出去、可重试）。
   - `widget.h/.c`：`widget_set_notify_cb` 回调签名改 `WidgetNotifyFn`
     （返回 `gboolean`）；`maybe_notify_overdue()` 改为**先回调、拿到 `TRUE`
     才写** `todo-remind.txt` 和内存标记 —— 否则守卫吞掉通知后去重文件已写，
     当天提醒就永久丢了。
   - `test_tododlg.c`：`[7]` 扩成 5 条断言（失败不写标记 → 下次重试成功 →
     成功后写标记 → 同日不重复）。
   真机复测：注入昨日未完成待办后启动，右上角弹出 `藏汉双历 · 昨日待办未完成`
   / `· 昨天没做完的报表`，`todo-remind.txt` 写入 `2026-12-19`，进程存活、
   日志无 `libnotify-WARNING` / `Bail out!`。

另外顺手修正一处测试基线：`test_widget.c [6]` 原来用 `320x190` 验证"记住的尺寸
已恢复"，浮窗加了「今日待办」区块后内容最小高度约 200，GTK 会把 190 夹到最小
高度（测得 320x201）。基线改为 `320x250`，测的才是恢复而非夹取。

## 未提交 / 未发布
本功能与前两项（浮窗闪烁修复、节日字体/颜色 + 多 TAB 系统设置）都未提交、
未打 tag、未发布，等待用户确认。
