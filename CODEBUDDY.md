# luntib 项目约定

## 面板显示框（XFCE Panel 插件）必读

修改 `src/panel-plugin.c` 的走马灯 / 轮换 / 计时逻辑前，**必须先读 `docs/PANEL_DISPLAY_SPEC.md`**，尤其是规则 A/B/C：

- **A**：只绘制一份文字，绝不画第二份副本做循环（否则节日/待办/提示语显示两次）。提示语的出处/作品与作者必须合并进正文同一条 `PanelItem`，不另起第二条。
- **B**：长提示语必须等从右到左跑马灯**全部显示完**才开始计时停留、切换；计时起点是 `marquee_full_since`，未滚完时必须为 0，绝不按设置的切换时间提前切走。
- **C**：「显示全」位移 `travel = nat_w − 实际可见宽度`，滚到内容全部露过一遍即停，不走到头、不循环。
- **藏文**：按 `tibfont_ink_center()` 真实 ink 上下对称居中，单行也做字号收敛，保证上方元音与下方元音/下加字都完整；`todo_oneline()` 只跳过完整 `E3 80 80`（U+3000），别把 `《》` 截断成非法 UTF-8。

历史上 v1.12.9 / v1.12.10 / v1.12.11 多次在此反复出错，务必按规格文档回归验证后再提交发布。

## 文档真源（改动功能时同步维护）

- `docs/FEATURE_SPEC.md`：功能需求真源（FR 编号 + 优先级）。
- `docs/PANEL_DISPLAY_SPEC.md`：面板显示框硬规则，改 `src/panel-plugin.c` 前必读。
- `docs/CHANGELOG_SUMMARY.md`：功能增/删/改总表；每版发布后追加该版「＋新增 / －删除 / ～修改」要点。
- `docs/HANDOVER.md`：项目交接与维护（架构、模块、配置、构建测试发布、排障）。
- `docs/CHANGELOG-vX.Y.Z.md`：当版详细变更；README.md 末尾有完整文档索引。

## 版本与发布

- 版本单一真源 `src/version.h`；同步 README.md、pack.sh、pack/arch/PKGBUILD、pack/luntib-panel.desktop、pack/README.md、pack/debian/changelog、pack/rpm/luntib.spec、luntib-web/pack/*、docs/CHANGELOG-v1.12.*.md。
- RPM spec 的 `Version:` 行务必核对（曾漏改导致 CI 失败）；debian changelog 保留历史段，只追加新段。
- GitHub 发布注意信息安全，禁止敏感信息泄露。
