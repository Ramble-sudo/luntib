# v1.12.12 更新说明

## 修复：长提示语提前切换（面板显示框）

- **问题**：v1.12.11 虽已改为「单份文字滚动、显示全后停留切换」，但停留计时的起点写错了——走马灯刚开始滚动时 `marquee_full_since` 仍为 0，随后被立即设成当前时刻，导致 `hold`（默认 3s，你的配置 `interval_ms=30` 为 1.5s）从**滚动开始**就计时。长藏文提示语（`marquee_speed=0.3`，滚完全文需数十秒）因此不到 1.5s 就被切走，根本没显示全。
- **修复**（`src/panel-plugin.c` `on_tick`）：只有真正滚到「内容显示全」（`marquee >= vis_travel`）时才记录 `marquee_full_since`；未滚完时该值保持 `0`，`ready` 恒为假，绝不按设置的切换时间提前切走。滚到显示全后才开始计停留时长，到点切换下一条。
- **对照验证**：构造「滚完耗时 > 停留时长」场景离屏抓帧——修复前提示语约 3.5s 即切走（仅滚到一半），修复后约 8.3s、滚到结尾停留后才切走，随后正常逐项轮换，全程无两份重复。

## 文档固化（防止再次改错）

- 新增 `docs/PANEL_DISPLAY_SPEC.md`：面板显示框需求真源，明确规则 A（只画一份、不重复）、规则 B（长条目显示全后才计时切换）、规则 C（显示全位移定义，不走到头）、参数表与回归验证方法。
- 新增 `CODEBUDDY.md`：项目约定，要求改动 `src/panel-plugin.c` 走马灯/轮换/计时逻辑前必读需求规格并回归验证。

## 生效

用户级插件已更新到 1.12.12。请在自己的桌面会话执行：

```bash
sudo cp ~/.local/lib/xfce4/panel/plugins/libluntib-panel.so /usr/lib/xfce4/panel/plugins/
sudo cp ~/.local/share/xfce4/panel/plugins/luntib-panel.desktop /usr/share/xfce4/panel/plugins/
xfce4-panel --restart
```
