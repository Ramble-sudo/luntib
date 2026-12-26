# v1.12.1 更新说明

## 新增：Markdown 编辑工具栏
- 待办事项「详述」与「备忘录」正文两处编辑器，上方新增共用的 Markdown 格式工具栏（`#mditoolbar` / `button#mditool`，随主题换肤）。
- 9 个格式按钮与快捷键：
  - 粗体 `Ctrl+B`、斜体 `Ctrl+I`、删除线 `Alt+4`、行内代码 `Ctrl+Shift+C`
  - 一级标题 `Alt+1`、无序列表 `Alt+2`、引用 `Alt+3`、链接 `Ctrl+K`、分隔线 `Alt+5`
- 有选区时自动包裹标记（再次点击可取消包裹，并正确处理 `**` 内再套 `*` 等嵌套），无选区时插入占位文字并选中便于直接键入；链接会把光标定位到 URL 上。
- 每次格式动作包在 `gtk_text_buffer_begin_user_action/end_user_action` 中，`Ctrl+Z` 一次即可撤销。
- 只改 `GtkTextBuffer` 纯文本，存储格式（`todos.json` 的 `detail`、`memos.json` 的 `content`）与预览渲染均不变，不引入任何新依赖。

## 修复
- 修复背景「自动轮换」日点击组内翻张无效：当当天槽位落在自动轮换组（`dg=0`）时，`mainwin_bg_step()` 固定到有效组一，使 `bg_pick` 生效（同时修复 `test_settings` 在该日期下的稳定失败）。

## 测试与同步
- 新增 `src/test_mditoolbar.c`，覆盖按钮、快捷键、包裹切换、多行前缀、链接/分隔线、叠加与撤销归组；`./build.sh test` 全量 0 失败。
- 主程序、XFCE Panel 插件与各打包配方统一同步至 `1.12.1`。
