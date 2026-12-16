# 2026-12-16 v1.1.2 改动说明

针对 v1.1.1 使用中反馈的 6 条问题逐项修复。编译零警告（二进制约 655 KB），
五套测试全过（挂件测试 51 项断言，JSON 67、界面 54、节日 20，引擎全部通过），离屏渲染新增回归图与多行提示语验证图。

---

## 1. 看过配置后再选月历，月历变成空白

**根因**：`apply_mode()` 的月视图分支只调 `update_title()` 改标题，从不加载
`month_data`；而 `rebuild_grid()` 先 `mainwin_clear_box(mw->grid)` 清空网格，
再发现 `month_data == NULL` 就直接 return。于是从周/日视图切回月视图、
或某些配置操作触发 `rebuild_grid()` 时，标题对、格子全空。

**修复**：

- 新增 `ensure_month_loaded()`：若没有正在进行的预热（`warm_id`），且
  `month_data` 为空或其中 `year/month` 与 `view_year/view_month` 不符，
  就调用 `switch_month(view_year, view_month)` 重新加载。
- `apply_mode()` 月视图分支在 `update_title()` 后调用它。
- `rebuild_grid()` 在 `month_data == NULL` 且不在预热、处于月视图时也调用它，
  避免其它路径（改历法开关 `on_toggle_*`、`mainwin_set_view`）留下空网格；
  预热进行中则保持空白等 `warm_tick` 收尾，不重复发起。
- 冒烟路径（`render_test` 步骤 11）：月 → 周 → 日 → 月、再触发一次
  `mainwin_set_view()`，输出 `out-month-back.png` / `out-month-toggle.png`
  均为完整的 2026 年 2 月月历（步骤 4 已切到 2 月）。

---

## 2. 提示语更新频率支持秒 / 分钟 / 小时 / 天

**模型**（`quotes.h/.c`）：

- 新增 `QuotesUnit { SEC, MIN, HOUR, DAY }` 与 `value`（>=1），含义「每 N 个单位换一条」。
- 旧接口 `QuotesFreq { HOURLY, DAILY }` 的 get/set 保留，并与新字段**双向同步**：
  `set_freq(HOURLY)` → hour×1，`set_freq(DAILY)` → day×1；`get_freq` 仅在
  day×1 时返回 daily，否则 hourly。
- `quotes_pick()` 的时段种子从「按年月日/年月日时拼数」改为槽位号
  `time(NULL) / (value × 单位秒数)`，再 `srand(slot)` 取基址，`rotate` 偏移
  照旧叠加 —— 同一槽内稳定，换档立即生效。
- 新增 `quotes_seconds_to_next()` 返回距下一槽位的秒数，供浮窗定时器排程。
- JSON 新增顶层 `"unit": "sec|min|hour|day"` 与 `"value": N`；旧文件只有
  `"freq": "hourly|daily"` 时映射为 hour×1 / day×1（向后兼容）。
  越界保护：value 夹在 1..1000000，周期换算防溢出。

**界面**：

- 提示语管理对话框顶部改为「每 [spinner 1..999] [单位下拉 秒/分钟/小时/天]」，
  改动即保存；底栏预览的频次说明同步显示（如「预览（每 5 分钟）」）。
- 浮窗右键「提示语」子菜单：原来的单个「每日更新」勾选换成四档单选
  （每秒/每分钟/每小时/每天更新），数值非 1 时不高亮任何档；
  勾选在 `connect` 之前设置，避免构建菜单时误触发保存。
- 浮窗新增按周期排程的定时器：`quote_tick` 每次醒来比较「当前槽位」是否变化，
  变了才刷新；周期大于 60 秒封顶 60 秒醒一次（只算槽位不刷新），既能保证
  秒/分钟档准时换条，又能在一分钟内感知外部改了 `quotes.json`。

---

## 3. 提示语可一行或多行；字体、字号可调

**多行**：

- 对话框的「编辑条目」弹窗与右栏底部的新增输入，从 `GtkEntry` 换成
  `GtkTextView`（可滚动、自动折行、回车即换行）；列表里的条目标签已有
  `line_wrap`，多行照原样分行显示。
- 挂件 `#wquote` 标签原本就开了 `line_wrap`，多行文本（如四句诗）逐行排开；
  `widget_place()` 取实际宽度定位时加 360px 上限，避免贴边跑出屏幕。
- JSON 序列化沿用 `json_escape`（`\n` → `\\n`），解析侧已支持 `\n` 转义，
  往返不丢换行（测试断言逐字比对整首诗）。

**样式**（`QuotesStyle { font[64], size, italic }`）：

- JSON 顶层 `"display": {"font": "...", "size": 14, "italic": true}`；
  缺省（旧文件）时 font 空串、size 0、italic 0，由浮窗回落到原来的
  10.5px 斜体，旧配置观感不变。
- 对话框顶部第二行：字体输入框（留空 = 默认，「恢复默认」一键清空）、
  字号 spinner（0..48 px，0 = 默认）、斜体勾选；输入即时生效并保存。
- 浮窗 `apply_quote_style()` 根据样式生成一段 `#wquote` CSS，内容没变就
  跳过替换；字体名过滤引号/分号/花括号/逗号后再拼进 CSS，避免注入。
  CSS 用独立 provider（优先级 +2）叠在窗口基础样式之上。

---

## 4. 去掉浮窗右键「编辑语料」；配置管理里加「编辑 JSON 文件」

- 删除 `widget.c` 的 `on_menu_quote_edit()` 与右键菜单项。
- 提示语管理对话框底栏新增两个按钮：**「编辑 JSON 文件…」**（先 `quotes_save`
  把当前模型落盘，再 `xdg-open`，路径经 `g_shell_quote` 转义，失败时状态栏提示）
  与 **「重新载入」**（`quotes_reload` 后重填频率、样式、组列表、条目与预览，
  并通知宿主刷新）。底栏还显示配置文件路径（过长中间省略，tooltip 全文）。
- `quotedlg_reload()` 打开前也会先重读文件，外部改动不会因界面缓存而错位。

---

## 5. 顶栏加「上一年 / 下一年」按钮

- 顶栏左组变为 `« ‹ 2026 年 12 月 › »`。
- 年份按钮 `#navyear`：12px sans、浅底（`card2`）+ 1px 边框 + 10px 圆角胶囊，
  hover 变红边红字，带「上一年 / 下一年」tooltip；与翻月的裸 `‹ ›`
  （20px serif 无框，hover 变红）在形状、字号、底色上明显区分。
- 回调 `navigate_year(±1)`：月视图 `switch_month(view_year ± 1, view_month)`
  （月份保持）；周/日视图用 `g_date_time_add_years` 平移选中日再重建视图并刷新详情。

---

## 6. 顶栏正中的金色莲花徽标

- 用户提供的 Inkscape SVG 规范化为 `assets/logo.svg`：去掉
  `inkscape:*` / `sodipodi:*` 私有属性与 namedview，补 `viewBox="0 0 76.5354 80.094604"`，
  四个 path 的坐标与 `fill:#ffee00; fill-rule:evenodd` 原样保留。
- 顶栏改用 `GtkOverlay`：底层是原来的横向盒子，徽标 `GtkImage` 作 overlay 子控件
  `halign/valign = CENTER`，`set_overlay_pass_through(TRUE)` 不挡点击。
  用 `gdk_pixbuf_new_from_file_at_size(logo.svg, 28, 28)` 载入（与背景纹样读 SVG
  同一套 gdk-pixbuf/librsvg 路径），是普通 GtkImage 无独立 GdkWindow，
  离屏渲染也能画出。
- `build.sh install` 与 `pack.sh`（AppImage 与 `.run` 安装段）都带上 `logo.svg`，
  装到 `share/luntib/logo.svg`；主窗口的 `asset_dir` 解析逻辑不变。

---

## 其他

- 版本号 1.1.2：`pack.sh` 默认 `VER`、关于对话框、README。
- `render_test.c`：开头把 `XDG_CONFIG_HOME` 指到 `<dir>/xdg`，挂件/主窗渲染
  不再读写用户真实配置；新增步骤 11（月历回归）、12（顶栏）、13（多行提示语挂件）。
- `test_widget.c`：提示语段新增 14 项断言（单位/数值及旧 freq 同步、
  `seconds_to_next` 范围、数值下限、样式设置与越界拒绝、多行 + 频率 + 样式
  往返落盘、旧格式 `freq=hourly` 兼容）。
- README：功能、顶栏说明、右键菜单、`quotes.json` 格式、渲染产物列表同步更新。
