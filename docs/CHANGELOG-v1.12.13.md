# v1.12.13 更新说明

## 1. 面板显示框显示提示语出处/作品与作者（＋新增）

- **问题**：面板提示语此前只取正文 `text`（`quotes_pick()`），出处/作品 `source` 与作者 `author` 被丢弃，面板上看不到这几项。
- **修复**（`src/panel-plugin.c` `rebuild_content`）：改用 `quotes_pick_ex()` 取回正文、出处与作者，按「正文  《作品》  —— 作者」拼成**同一条**文本（出处/作者为空时相应省略），仍只生成一个 `PanelItem`，严格遵守 `PANEL_DISPLAY_SPEC.md` 规则 A（只绘制一份，绝不出现两次）。长条目照旧等跑马灯显示全后才计时切换（规则 B/C）。
- **连带修复**（`src/todo.c` `todo_oneline`）：原实现把所有 `0xE3` 开头字节当全角空格跳过，把「《」(E3 80 8A)、「》」(E3 80 8B) 截断成非法 UTF-8，导致 Pango 报 `Invalid UTF-8` 且面板提示语空白。现仅当三字节完整匹配 `E3 80 80`（U+3000）时才跳过。
- **回归**：`test_panel_plugin` 新增 [3h]，验证正文/出处/作者同屏显示且正文只出现一次。

## 2. 修复藏文下方元音/下加字显示不全（～修复）

- **根因**：面板绘制 `draw_row_uv()` 此前只用 `-ink_top` 把 layout 下移保住上方元音，`MAX(0, (row_h - ink_span)/2)` 禁止向上偏移；当真实 ink 高度大于面板行高时，全部溢出堆在行底，被 `on_draw()` 裁剪矩形切掉，下方元音/下加字（如 `ཀུ`、`བཀྲ`）显示不全。单行模式（`lines=1`，默认）又跳过字号收敛循环，使该情况几乎必然发生。
- **修复**：
  - `src/tibfont.c`：`tibfont_ink_span()` 返回真实 ink 高度与真实 `ink.y` 顶边偏移；新增 `tibfont_ink_center()` 按真实 ink 上下**对称**居中（允许余量为负），上下溢出均等，不再全堆到行底。
  - `src/panel-plugin.c`：`draw_row_uv()` 调用 `tibfont_ink_center()`；字号收敛循环对单行同样生效，保证整条文本真实 ink 高度不超过行高预算（藏文与中文统一缩放，不单独缩藏文）；构造 `PangoLayout` 时关闭 wrap，避免自动宽度模式折行叠加多行 ink 高度。
- **回归**：`test_tibfont` 新增下方元音/下加字居中与溢出对称断言，全绿。

## 3. 桌面浮窗支持「自动贴合提示语宽度 / 固定宽度」切换（＋新增）

- **需求**：可选择固定宽度——人工拖拽到满意宽度后一直保持，重启后仍是；若选择自动宽度贴合，则宽度随当前提示语宽度变化。
- **配置**：`widgetstyle.json` 顶层新增 `"width_mode"`：`"auto"`（默认，自动贴合提示语宽度）/ `"fixed"`（固定宽度，拖拽后保持，重启生效）；旧配置缺省按 `"auto"`。
- **实现**（`src/widget.c`）：
  - 新增 `natural_width()` 按当前提示语正文与出处行的最长自然行宽（加左右内边距/边框，并保证不小于其它模块最小宽度）求目标宽度；`fit_window_width()` 在提示语变化/预览/显示时贴合宽度并联动高度。
  - 拖拽左右边缘改宽时，若处于自动宽度模式则自动切到「固定宽度」并写入 `widget.pos`，此后不再被提示语刷新覆盖，重启仍保持该宽度。
  - 浮窗右键菜单新增「自动贴合提示语宽度」勾选项；桌面浮窗配置页新增「浮窗宽度模式」下拉框（`src/widgetdlg.c`）。
- **回归**：`test_widget` 新增 [O] 宽度模式读写与共存断言。

## 文档同步

- `docs/PANEL_DISPLAY_SPEC.md`：提示语含出处/作者，仍为单份绘制。
- `docs/FEATURE_SPEC.md`：FR-QUOTE-08、FR-PANEL-07、FR-WIDGET 增补宽度模式。
- `docs/CHANGELOG_SUMMARY.md`、`docs/HANDOVER.md`：记录本版增删改与 `widgetstyle.json` 新字段。

## 生效

- 主程序：`./build.sh install`（或自行替换 `~/.local/bin/luntib`）。
- XFCE Panel 插件：用户级装好后，在桌面会话执行：

```bash
sudo cp ~/.local/lib/xfce4/panel/plugins/libluntib-panel.so /usr/lib/xfce4/panel/plugins/
sudo cp ~/.local/share/xfce4/panel/plugins/luntib-panel.desktop /usr/share/xfce4/panel/plugins/
xfce4-panel --restart
```
