# XFCE Panel 显示框需求规格（Panel 插件）

> 本文件是面板显示框（`src/panel-plugin.c`）显示与轮换行为的**需求真源**。
> 修改走马灯、轮换、计时逻辑前必读，改完后按文末方法回归验证，避免反复改错。

## 1. 显示内容

- 显示框按 `panelview.json` 的 `show` 勾选与 `order` 顺序，逐条生成独立标签（`PanelItem`），共 17 项：
  公历、农历、藏历、农历节日、藏历节日、节气、汉地节日、汉地斋戒、藏地特节、公历节日与假期、自定义、将临节日、提示语、今日待办、待办条数、待办期限、最近备忘录。
- 提示语显示正文 `text` 以及 `source`（出处/作品）、`author`（作者），按「正文  《作品》  —— 作者」拼成**同一条** `PanelItem`（`quotes_pick_ex()`，出处/作者为空则相应省略）；绝不另起第二条单独显示出处/作者（规则 A）。出处/作者缺失时只显示正文。
- 每条可配类别小图标；超宽条目按实际绘制宽度裁剪，图标固定在左侧不随文字滚动。

## 2. 核心规则（用户明确要求，不得违背）

### 规则 A：只绘制一份文字，绝不重复
- 任何时刻显示框内最多出现一份内容，**禁止**绘制第二份副本做无缝循环。
- 只要画两份，滚动中就必然出现「首尾两截并排」，表现就是节日/待办/提示语显示两次。v1.12.9、v1.12.10 反复栽在这里，v1.12.11 起改为单份绘制。

### 规则 B：长条目必须「显示全」后才计时切换（最容易改错的一条）
- 用户原话：「提示语比较长，不能按照设置的切换时间切换，要等从右到左跑马灯把提示语全部显示完，才计时切换。」
- 计时起点是**内容滚到显示全的时刻**（`c->marquee_full_since`），**不是**滚动开始的时刻，也**不是** `phase_since`。
- 未滚完时 `c->marquee_full_since` 必须为 `0`，`ready` 恒为假，绝不因到达设置的「显示时长 / 切换时间」而提前切走。
- 滚到显示全后，才开始按「显示时长」`hold`（由 `interval_ms` 推导，默认 3s）计时；到点才切换到下一条。
- 典型踩坑（v1.12.11）：在 `if (wait_marquee)` 分支里写了 `if (!c->marquee_full_since) c->marquee_full_since = now;`，导致滚动第一帧就把「显示全时刻」设成起点，hold 从滚动开始计时，长藏文提示语（`marquee_speed=0.3`、滚完需数十秒）不到 1.5s 就被切走。**修复：只有 `marquee >= vis_travel` 时才设置 `marquee_full_since`，其余时候清零。**
- 同一组可见行里若有走马灯条目，整组都等它显示全 + 停留后才切换，短条目不提前跳走。

### 规则 C：「显示全」的位移定义（不需要走到头）
- 用户原话：「走马灯的显示内容，不需要走到头，只要内容在显示框显示全了。」
- `marquee_travel_of()`：`travel = 文字自然宽度 nat_w − 一屏可见宽度 clip_w`，按**实际绘制宽度** `along` 动态计算（与 `on_draw()` 裁剪区同步，不能沿用构造期固定的 `box_len`，否则面板分配变窄时裁剪区与位移不一致）。
- 把一份文字从开头滚到 `travel`：整条内容从头到尾都在框里露过一遍即停，不滚到文字完全离开框、不循环。

### 规则 D：其它
- 悬停暂停（`pause_hover`）：冻结滚动与计时，恢复后从头停留，避免突然跳行。
- 定时刷新 / 配置热重载（`rebuild_content`）：内容未变时保留 `active`/`phase`/`marquee`/`marquee_full_since`，不把正在滚动的长提示语拨回起点；挂起的刷新等显示全后再执行。

## 3. 关键参数（`panelview.json`）

| 参数 | 含义 |
|---|---|
| `box_width` | 固定显示框长度（px）；>0 时超宽条目走马灯，并限制可见长度 |
| `marquee_speed` | 走马灯速度 px/帧（每帧 25ms，支持 0.1px/帧亚像素慢速） |
| `interval_ms` | 显示时长基数，经 `CLAMP(30,500)*50ms` 得到停留时长 `hold`（默认 60 → 3s） |
| `scroll` | 是否轮换多条 |
| `always_scroll` | 内容全部同屏时也强制轮换 |
| `lines` | 同屏行数 |
| `animate` | 替换过渡动画开关（关闭时停留翻倍、瞬时换条） |
| `pause_hover` | 悬停暂停 |
| `refresh_sec` | 内容刷新周期（秒） |

## 4. 回归验证方法

1. `./build.sh build` 编译通过；`gcc ... src/test_panel_plugin.c src/panelview.c src/json.c ... -o build/test_panel_plugin && DISPLAY=:0 dbus-run-session -- ./build/test_panel_plugin build/libluntib-panel.so` 全绿。
2. 用真实 `~/.config/luntib/panelview.json` + `quotes.json` 离屏抓帧（探针加载 `build/libluntib-panel.so`），构造「滚完耗时 > hold」的场景，确认：
   - 全程无任意一帧出现两份文字并排（规则 A）；
   - 提示语从开头滚到结尾（规则 B、C），滚完前不发生切换；
   - 滚到显示全后停留 `hold` 再切到下一条（规则 B）；
   - 面板分配宽度小于 `box_width` 时依旧不重复（规则 C）。
3. 用户级插件安装与生效见 `docs/CHANGELOG-v1.12.*.md`；系统级需 `sudo cp` 后 `xfce4-panel --restart`。
