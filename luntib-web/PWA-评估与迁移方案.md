# luntib Web 版与安装版差异分析 · PWA 拆分评估与功能迁移方案

> 评估日期：2026-12-28
> 对照对象：`luntib`（C + GTK3 + Duktape，v1.12.7）与 `luntib-web`（纯静态 HTML/JS，离线 `file://` 运行，打包跟随 1.12.7）
> 结论先行：**建议把 Web 版拆成独立 PWA，但历法内核继续作为两版唯一真源共享；不要把桌面版整体 Web 化。**

---

## 一、两版现状对照（基于源码核查）

| 维度 | 安装版 `luntib` | Web 版 `luntib-web` |
|---|---|---|
| 技术栈 | C + GTK3 + Duktape 内嵌 JS；Pango/HarfBuzz 排版；cairo 绘背景 | 单页 `index.html` + 原生 JS；CSS 背景；`localStorage` |
| 历法内核 | `src/embedded_js.h` 由 `../luntib-web` 的 `vendor/lunar.js`、`vendor/tibetan-data.js`、`js/tibetan.js`、`js/calendar-core.js`、`js/festivals.js` 自动生成 | 同一套 JS 直接运行；两版历法与 94 条内置节日规则**完全一致** |
| 视图 | 月 / 周 / 日三视图 + 当日详情栏（可折叠） | 仅公历月视图 + 侧栏详情（干支/绕迥/宜忌/冲煞/纳音/近期节日） |
| 节日 | 94 条内置（6 组，可逐个启停/搜索/配置提醒），自定义节日生日/纪念日两类，支持农历/藏历/每月重复/闰月限定 | 同样 94 条内置与生日/纪念日两类；分组、搜索、启停、行末标记点击隐藏 |
| 类别外观 | 13 类集中配置（字体/字号/颜色），6 类节日 + 3 类待办圆形小图标，月/周/日/详情/浮窗一致 | 四套纸张主题 + 语义色；无 13 类字体/颜色/图标细粒度配置 |
| 提醒 | 逐节日提醒时刻、自定义语句、重复提醒与间隔分钟；系统桌面通知 + 「预览提醒」；昨日未完成待办汇总提醒 | 页面打开时按 0/1/3/7/15/30 天计算未来 180 天提醒列表；**无后台/关闭页面后的推送** |
| 常驻形态 | 桌面浮窗（贴边吸附、置顶守护、拖动缩放、右键菜单）、系统托盘、XFCE Panel 2.0 插件、D-Bus 单实例、自动刷新 | 无；仅由 `pack/luntib-web` 调用 `xdg-open` 打开本地 `index.html` |
| 待办 | 三类任务（当日/长期/循环含农历藏历）、完成时间、Markdown 详述与工具栏、搜索/过滤/批量/导出、浮窗内一键勾选 | **无** |
| 备忘录 | Markdown 随手记、工具栏、关键词与时间筛选导出、浮窗仅列名称（可配条数） | **无** |
| 提示语 | 五组语料、按秒/分/时/天轮换、多行诗词、字体字号斜体、管理/导入/导出/预览到浮窗 | **无** |
| 背景 | 24 张线描纹样（3 组 × 8），每日轮换/手动翻页/自选图片/一键开关 | 同样 3 组每日轮换/手动翻页/开关，每组可放任意多张 |
| 存储 | `~/.config/luntib/*.json`（store/view/quotes/todos/todoview/memos/feststyle/jieqi） | `localStorage` 键：`ltc.festivals.v1`、`ltc.disabledBuiltin.v1`、`ltc.builtinRemind.v1`、`ltc.bgmode.v1`、`ltc.bgpick.v1`、`ltc.bgon.v1`、`ltc.palette.v1` + JSON 导入导出 |
| 安装分发 | 原生包 / AppImage / `.run` / 源码构建 | 原生包（arch/deb/rpm） + `.desktop` 启动器；**无 `manifest.webmanifest`、无 Service Worker、非 PWA** |

> 另注：Web 版 `更新说明.md` 正文仍停留在 1.6.1 的更新记录，而打包配方已随主项目升到 1.12.7，文档版本口径需同步。

---

## 二、是否应该拆分为独立 PWA？

### 结论：拆，但定位为「轻量跨端 companion」，不是桌面版替代品

**支持拆分的理由**

1. **差异本质是运行形态，不是功能目标**：两版共用历法内核，Web 版已从「完整网页日历」演进为「安装版的一部分」；继续塞进同一个仓库的启动脚本里，会让 Web 版既不像网站也不像应用。
2. **PWA 能补上 Web 版最缺的三件事**：可安装（独立窗口/图标/桌面入口）、离线缓存（Service Worker 缓存静态资源，彻底不依赖本地安装目录）、文件级导入导出（File System Access API，改善「清理浏览器数据即丢数据」的风险）。
3. **部署成本极低**：纯静态文件，任何静态托管或本机 `localhost` 服务即可；无需后端即可完成全部离线能力。
4. **不影响桌面版内核单一真源**：只要 `js/calendar-core.js`、`js/tibetan.js`、`js/festivals.js` 与 `vendor/*` 保持「纯计算、不直接依赖 DOM/浏览器 API」，桌面 `build.sh` 的 `tools/embed_js.py` 仍可从 `../luntib-web` 自动内嵌，两版历法不会分叉。

**不能/不应做成 PWA 的部分（浏览器能力边界）**

- 真正始终置顶、贴边吸附、override-redirect 无边框浮窗、XFCE Panel 插件、系统托盘、D-Bus 单实例 → 浏览器**无法实现**，这是安装版的核心价值。
- 后台定时桌面通知：`file://` 与关闭页面后 Service Worker 无法可靠触发提醒；Web Push 必须有 HTTPS + 服务端 + 用户授权，与本项目「完全离线、不联网」定位冲突。
- 按类别覆盖系统字体/Pango 藏文整形（`U+0F00–U+0FFF` + `bo` 语言 + HarfBuzz 上方元音 ink 对齐）→ Web 端字形质量受浏览器字体栈限制，需单独验收。

**关键前置约束（决定 PWA 能否真正落地）**

- Service Worker 与 Web App Manifest **不能在 `file://` 下注册**，需要 `http(s)` 或 `localhost` 源。因此建议双入口：
  - 保留 `file://` 直接双击 `index.html` 的零依赖离线模式（现有能力不退化）；
  - 新增 PWA 模式：打包附带一个极简本地静态服务器（或系统 `python3 -m http.server` / 静态托管），通过 `http://127.0.0.1:<port>/` 打开以获得安装、离线缓存、通知等 PWA 能力。不联网、不起云端服务。

---

## 三、可从安装版迁移到 Web/PWA 的功能清单

按「价值/成本」分三档；每一项都标注浏览器侧实现要点与限制。

### P0 · 强烈建议迁移（纯前端即可，风险低）

| # | 功能 | 安装版对应实现 | Web/PWA 实现要点 |
|---|---|---|---|
| 1 | **月 / 周 / 日三视图 + 详情栏折叠** | `mainwin.c` 三视图、`view.json` | 复用 `Cal.info(date)` 与现有 94 条节日规则；周视图 7 张卡片、日视图铺满；本地存储记住视图模式 |
| 2 | **待办事项（完整）** | `todo.c`、`tododlg.c`（三类任务、完成时间、搜索/过滤/批量、导出） | 新增 `js/todo.js` + `localStorage`；三类任务与循环历法区间直接调用既有 JS 引擎；提供今日清单、快速添加（标题 + 回车）、完成勾选、编辑弹窗、按时间/类型/状态筛选与 JSON/CSV/MD 导出。与安装版 `todos.json` 结构兼容以便互导 |
| 3 | **备忘录（Markdown 随手记）** | `memo.c`、`memodlg.c`、`mditoolbar.c` | 新增 `js/memo.js`；复用精简版 Markdown 工具栏（9 按钮）、关键词/时间筛选排序、导出 MD/JSON/TXT/CSV；无提醒、无结束时间 |
| 4 | **提示语卡片** | `quotes.c`、`quotedlg.c`（五组、按秒/分/时/天轮换、多行、管理导入导出） | 新增 `js/quotes.js`；页脚/侧栏显示一条随机提示语，`setInterval` 按周期轮换；管理面板支持分组启停、多行条目、出处/作者、文本 `---` 分隔导入、导出；兼容 `quotes.json` 结构 |
| 5 | **类别圆形图标与统一风格** | `assets/*.png`、`feststyle.c`、`iconstyle.c` | 用内联 SVG 复刻「圆形徽记 + 几何符号」；6 类节日、3 类待办、生日/纪念日与现有行末标记统一，色弱也可辨 |
| 6 | **显示项细化开关** | `view.json`、`todoview.json`、`widgetdlg.c` | 在现有农历/藏历/节日三开关外，增加提示语、待办、行末标记、今日徽标、节气等开关，并记住选择 |

### P1 · 建议迁移（需浏览器 API 配合，或接受明确限制）

| # | 功能 | 实现要点 | 限制说明 |
|---|---|---|---|
| 7 | **逐节日提醒 + 提醒预览** | Notification API；复用 `ltc.builtinRemind.v1` 的每节日提醒时刻/语句/重复/间隔配置；保留「预览提醒」按钮 | 仅在页面打开时生效；关闭页面无法定时。建议同时提供 **导出 `.ics` 日历文件** 供系统日历接管后台提醒，这是离线条件下最实用的补齐方式 |
| 8 | **与安装版配置互通（双向桥）** | 浏览器通过 `<input type="file">` 读取桌面 `store.json`、`todos.json`、`memos.json`、`quotes.json`、`view.json`，按同一 schema 导入；导出同格式文件 | 不做实时共享（两版可能同时修改同一文件）；定位为「手动同步/迁移」，避免覆盖冲突 |
| 9 | **精简「今日卡」/ 独立小窗** | PWA standalone 模式 + URL 参数 `?view=today` 打开轻量今日视图；可用 `document Picture-in-Picture`（支持有限的浏览器） | 不能置顶贴边，也不能嵌入 XFCE Panel；真正的桌面浮窗仍由安装版提供 |
| 10 | **完整备份包与恢复** | 一键把所有 `localStorage` 键打包成单份 JSON 备份，导入即恢复 | 直接解决 README「清理浏览器数据会丢失」的已知限制 |

### P2 · 暂不建议迁移（与离线定位或浏览器能力冲突）

| # | 功能 | 原因 |
|---|---|---|
| 11 | Web Push / 云端多端同步 | 需 HTTPS + 服务端 VAPID + 账号体系，破坏「完全离线、不联网」定位 |
| 12 | 桌面浮窗 / 托盘 / XFCE Panel 插件 / 单实例 / 置顶守护 | 原生 X11/Wayland 与桌面协议能力，PWA 无法等价实现 |
| 13 | 逐类别系统字体、藏文 HarfBuzz 整形与 ink 对齐、cairo 纹样 | 浏览器文字栈不可控，强行对齐易出现上方元音错位，收益低风险高 |

---

## 四、建议的实施路径

1. **第 1 步 · PWA 骨架（低风险，先落地）**
   - 新增 `manifest.webmanifest`、`sw.js`（预缓存 `index.html`、JS、CSS、背景图）、PWA 图标与 `display: standalone`。
   - 保留 `file://` 直接打开路径，SW 注册仅在 `http(s)` 下执行。
   - 打包增加本地静态入口脚本（`luntib-web` 在 PWA 模式下拉起 localhost 并打开），同步修正 `更新说明.md` 的版本号（1.6.1 → 与发行版一致）。
2. **第 2 步 · 三视图 + 显示项 + 图标统一**
   - 复用 `Cal.info()` 扩展周/日视图与折叠详情栏，补齐类别 SVG 图标与显示开关。
3. **第 3 步 · 待办 + 备忘录 + 提示语（数据层与桌面同 schema）**
   - 新建 `js/storage.js`（统一读写与备份/恢复）、`js/todo.js`、`js/memo.js`、`js/quotes.js`；UI 以轻量面板/抽屉呈现，避免挤爆现有月历。
   - 关键约束：**不要改动 `vendor/lunar.js`、`vendor/tibetan-data.js`、`js/tibetan.js`、`js/calendar-core.js`、`js/festivals.js` 的纯计算接口**，确保桌面 `./build.sh` 生成的 `embedded_js.h` 继续零改动可用。
4. **第 4 步 · 提醒补齐与配置互通**
   - 逐节日提醒 + `.ics` 导出 + 双向 JSON 导入导出；对 `file://`/关闭页面的通知限制在界面上明确提示。

---

## 五、风险与验收要点

- **内核分叉风险**：Web 端新增 UI 逻辑时若污染了被桌面内嵌的 JS，会影响 C 版编译与历法结果。验收：改动后运行桌面 `./build.sh test` 与历法往返校验。
- **离线源限制**：`file://` 下 PWA 特性不可用，必须在 UI 上区分「双击打开」与「已安装 PWA」，避免用户误以为提醒会后台弹出。
- **数据不一致**：浏览器 `localStorage` 与桌面 `~/.config/luntib/*.json` 是两套独立存储，须明确「手动导入导出」，不宣称自动同步。
- **存储配额与清理**：`localStorage` 通常 5MB 上限，大量 Markdown 备忘录需配合导出备份；PWA 的 Cache Storage 可另存静态资源，不挤占业务数据配额。
- **文档与版本同步**：`luntib-web/更新说明.md` 的更新正文仍为 1.6.1，与 1.12.7 打包版本脱节，拆分时应一并理顺版本口径。
