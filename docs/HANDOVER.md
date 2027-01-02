# luntib 项目交接与维护文档

> 面向接手本项目的开发/维护团队，目标是「读完即可构建、测试、发布、定位问题、安全改动」。
> 需求真源见 [FEATURE_SPEC.md](FEATURE_SPEC.md)，功能变更见 [CHANGELOG_SUMMARY.md](CHANGELOG_SUMMARY.md)，
> 面板显示框专项规范见 [PANEL_DISPLAY_SPEC.md](PANEL_DISPLAY_SPEC.md)，项目约定见根目录 [CODEBUDDY.md](../CODEBUDDY.md)。
> 当前版本：`1.12.18`。

---

## 1. 项目概览

| 项 | 内容 |
|---|---|
| 名称 | `luntib`（lunar + tibetan），界面名「藏汉双历」，原名 `lunar-tray` |
| 定位 | Linux 桌面常驻历法程序：公历/农历/藏历/节日/待办/备忘/提示语 + XFCE Panel 插件 |
| 技术栈 | C（gnu11）+ GTK3 + Duktape（嵌入式 JS）+ Pango/PangoCairo/HarfBuzz + librsvg + libnotify + Ayatana AppIndicator；XFCE Panel API 2.0 |
| 仓库 | `https://github.com/Ramble-sudo/luntib`，默认分支 `main`，MIT 许可 |
| 版本单一真源 | `src/version.h` 的 `LUNTIB_VERSION` |
| 配套项目 | `luntib-web/`（网页版，与本仓库同 tree 发布；PWA 评估见 `../luntib-web/PWA-评估与迁移方案.md`） |
| 数据 | 全部本地 JSON 存于 `~/.config/luntib/`，无网络请求、无账号、无云同步 |

### 核心架构

```
luntib-web 的 JS 历法内核
        │  tools/embed_js.py（非 ASCII 转定长三位八进制转义）
        ▼
src/embedded_js.h（自动生成，勿手改）
        │  Duktape 嵌入式 JS 引擎
        ▼
src/engine.c（C ↔ JS 桥）+ src/cache.c（Cal.info 900 条 FIFO 缓存）
        │
        ├── 主程序：tray.c（GtkApplication 装配 + D-Bus 单实例 + 托盘）
        │       ├── mainwin.c 主界面（月/周/日三视图 + 详情栏）
        │       ├── widget.c 桌面浮窗（置顶守护/贴边/提示语/待办/备忘）
        │       ├── festdlg.c / quotedlg.c / tododlg.c / memodlg.c / settingsdlg.c / widgetdlg.c
        │       └── theme.c / bg.c / feststyle.c / iconstyle.c / jieqi.c / tibfont.c / widgetstyle.c / detailstyle.c
        │
        └── 面板插件：panel-plugin.c（libluntib-panel.so，XFCE Panel API 2.0）
                ├── 复用 engine.c / quotes.c / todo.c / memo.c / feststyle.c / iconstyle.c / panelview.c
                └── panelviewdlg.c 属性页；经 D-Bus org.luntib.Luntib 唤醒主程序
```

---

## 2. 模块地图（`src/`）

按功能域分组，每个 `.c` 对应同名 `.h`（`cache.c`/`panelviewdlg.c`/`tray.c` 等除外）：

| 域 | 文件 | 职责 |
|---|---|---|
| **历法内核** | `engine.c/.h`, `embedded_js.h`, `cache.c`, `json.c/.h`, `jieqi.c/.h`, `filemtime.h` | Duktape 桥接（按序加载 5 份 JS：`vendor/lunar.js → vendor/tibetan-data.js → js/tibetan.js → js/calendar-core.js → js/festivals.js`，`window.localStorage` 映射到 `store.json`）、JS 内嵌、900 条 `Cal.info` 结果缓存、零依赖递归下降 JSON 解析器、节气配置、微秒 mtime 检测 |
| **主程序 / 装配** | `tray.c`, `mainwin.c/.h`, `widget.c/.h`, `widgetdlg.c/.h` | GtkApplication 与单实例、托盘、主界面三视图、桌面浮窗与浮窗配置页 |
| **对话框** | `festdlg.c/.h`, `quotedlg.c/.h`, `tododlg.c/.h`, `memodlg.c/.h`, `settingsdlg.c/.h`, `panelviewdlg.c/.h` | 节日管理、提示语管理、待办管理、备忘录管理、系统设置、Panel 属性页 |
| **数据模型** | `quotes.c/.h`, `todo.c/.h`, `memo.c`, `todoview.c/.h`, `export.c/.h`, `panelview.c/.h` | 提示语、待办、备忘录、待办显示、导出、Panel 显示配置 |
| **样式 / 外观** | `theme.c/.h`, `bg.c/.h`, `feststyle.c/.h`, `iconstyle.c/.h`, `widgetstyle.c/.h`, `detailstyle.c/.h`, `tibfont.c/.h`, `mditoolbar.c/.h` | 四套配色、背景纹样、14 类字体色、圆形徽记、浮窗 11 组件样式、详情字体、藏文元音字体与 ink 度量、Markdown 工具栏 |
| **面板插件** | `panel-plugin.c` | XFCE Panel 滚动框绘制、走马灯/轮换状态机、点击唤醒、版本串 |
| **测试 / 渲染** | `test_*.c`（15 套）, `render_test.c` | 单元测试、GUI 测试、离屏渲染自检（见第 4 节） |

### 关键实现约束（改动前必读）

1. **面板显示框**：只画一份文字、长条目显示全后才计时切换、显示全位移按实际绘制宽度动态算；提示语正文与出处/作者合并为同一条（绝不另起第二条）。详见 `PANEL_DISPLAY_SPEC.md` 与 `CODEBUDDY.md`；v1.12.9~v1.12.12 为该问题连续返工，务必按规范回归验证。
2. **藏文渲染**：面板用 `tibfont.c` 选专用藏文字体并按真实 ink 上下对称居中（`tibfont_ink_center()`，`ink_top` 可为负，下方元音/下加字可伸出底边）；单行也做字号收敛保证 `ink_span <= row_budget`，否则上方元音或下方元音被裁（v1.12.4/v1.12.5/v1.12.13）。
3. **JS 内嵌转义**：`tools/embed_js.py` 必须将非 ASCII 转为**定长三位八进制**，`\xNN` 会吞掉后续十六进制字符，中文 JS 源易踩坑。
4. **GTK3 CSS 不支持 SVG 背景**：背景纹样由 `bg.c` 用 librsvg 读 SVG + cairo 手动绘制，不要改回 CSS。
5. **单实例与 D-Bus**：`tray.c` 用 `GtkApplication` 占用 `org.luntib.Luntib` 并注册 `/org/luntib/Luntib`，提供 `ShowMain`、`OpenWidgetConfig`、`ShowWidgetNear`、`PanelAttached(bool)` 四个方法；面板插件点击唤醒主程序、`test_panel_plugin` 在 `dbus-run-session` 中冒充该总线名捕获 `PanelAttached` 避免冲突。
6. **配置时区**：历法基准为 GMT+8 本地午夜；`build.sh test` 固定 `TZ=Asia/Shanghai`。
7. **CSS 层叠优先级**：`theme.c` 生成三段 CSS，优先级 `APPLICATION`（主题色） < `APPLICATION+3`（14 类字体色） < `APPLICATION+4`（浮窗 11 组件样式）；改样式时勿破坏该顺序。
8. **版本与发布**：见第 5 节与 `CODEBUDDY.md`；GitHub 发布禁止泄露敏感信息。

---

## 3. 配置与数据文件（`~/.config/luntib/`）

全部 JSON 化，可由 `XDG_CONFIG_HOME` 覆盖；旧版 `~/.config/lunar-tray/` 在首次启动时自动迁移。

| 文件 | 用途 | 主要字段 |
|---|---|---|
| `store.json` | 自定义节日、内置节日启停与提醒覆盖 | `ltc.disabledBuiltin.v1`、`ltc.builtinRemind.v1`、自定义节日数组 |
| `view.json` | 视图模式、详情栏、历法显示开关、配色背景 | `lunar`, `tibetan`, `fest`, `bg`, `todo`, `weekStart`, `theme`, `mode`, `detail`, `bggroup`, `bgpick`, `bgcustom` |
| `widget.pos` | 浮窗坐标尺寸与状态 | `x,y,w,h,visible,always_on_top`（旧版 `x,y` 兼容，点分隔数字） |
| `feststyle.json` | 14 类字体/字号/颜色（含公历节日 `festsolar`） | `styles{<festkind>:{font,size,color}}`、`show{<festkind>:int}`、`version`（单类留空继承主题默认） |
| `detailstyle.json` | 当日详情独立字体字号 | `{font, size}`（仅作用于详情栏与日视图正文） |
| `widgetstyle.json` | 浮窗 11 组件独立样式与整体布局 | `opacity`, `order`, `width_mode`（`auto` 自动贴合提示语宽度 / `fixed` 固定宽度，默认 `auto`）, `width_min`/`width_max`（仅自动贴合宽度的上下限，默认 140/720；人工拖拽不受限）, `styles{<kind>:{font,size,color,bold,italic}}`（留空继承主界面） |
| `jieqi.json` | 节气显示/总提醒/时刻/颜色 | `show`, `remind`, `remindTime`, `color` |
| `quotes.json` | 提示语频率、样式与语料分组 | `freq`(兼容), `unit`, `value`, `mode`, `cursor`, `order_slot`, `display{font,size,italic,meta_font}`, `active`, `groups[{name,category,items}]`（`items[]` 可为字符串或含 `text/source/author` 的对象） |
| `todos.json` | 待办数据 | `next`, `items[{id,type,date,due_date,due,due_hhmm,cal,from,from_md,to,to_md,done,created,done_at,title,summary,detail}]`；`type`: daily/longterm/recurring |
| `todoview.json` | 待办显示配置 | `colors{daily,longterm,recurring}`, `deadline_mode`, `precision`, `title_wrap`, `check_scale`, `show{...}`, `memo_show_count` |
| `memos.json` | 备忘录数据 | `next`, `items[{id,title,created,updated,content}]` |
| `todo-remind.txt` | 昨日未完成提醒去重日期 | 纯文本日期 |
| `panelview.json` | Panel 显示框配置 | `show`, `item_icon`, `sep`, `scroll`, `always_scroll`, `pause_hover`, `interval_ms`, `step_px`, `marquee_speed`, `refresh_sec`, `font_size`, `font`, `color`, `click_action`, `lines`, `animate`, `box_width`, `show_icon`, `order`（17 项 id） |

> 提示语 `groups[].items` 字符串可含 `\n`；导入文本以独立一行 `---` 分隔条目，自动剥离 `作品/出处/作者` 到 `source`/`author` 字段。
> `quotes.json` 真正生效的是 `unit`+`value`，`freq` 仅兼容旧版。

---

## 4. 构建、测试与渲染

### 环境依赖

- 编译：`gcc`、`pkg-config`、`gtk+-3.0`、`libayatana-appindicator3-0.1`、`libnotify`、`libduktape`、`librsvg-2.0`、`libxfce4panel-2.0`（Panel 插件与 GUI 测试）、`xfconf`（视配置）
- 测试：`xvfb-run`（无头环境）、`dbus-run-session`（Panel 插件测试）
- 打包：`patchelf`、`mksquashfs`（squashfs-tools）、`curl`、`strip`

### 常用命令

```bash
./build.sh build        # 编译主程序 luntib 与 build/libluntib-panel.so
./build.sh test         # 跑全部测试（15 套，TZ=Asia/Shanghai；GUI 测试自动用 xvfb-run）
./build.sh render       # 离屏渲染各界面 PNG 到 /tmp/lunar-render/，无头环境可用
./build.sh clean        # 清理构建产物
./build.sh install      # 安装主程序到 PREFIX（默认 ~/.local）
PREFIX="$HOME/.local" ./build.sh install-panel   # 安装 Panel 插件到用户级
./pack.sh               # 打包 dist/ 下 AppImage 与 .run（VER=1.12.18 ./pack.sh）
```

- `./build.sh render` 用 `<dir>/xdg` 隔离 `XDG_CONFIG_HOME`，不会碰真实配置。
- `./build.sh test` 中 `test_panel_plugin` 会在 `dbus-run-session` 内运行，冒充 `org.luntib.Luntib` 捕获插件发出的 `PanelAttached(bool)`。
- 无窗口管理器环境下 `test_widget` 的部分几何/透明度断言可能失败（环境相关，非代码回归）；改代码前建议在干净 HEAD 副本上先跑一次基线。

### 安装路径与生效

- 主程序：`~/.local/bin/luntib`（或系统 `/usr/bin/luntib`）
- Panel 插件：`~/.local/lib/xfce4/panel/plugins/libluntib-panel.so` + `~/.local/share/xfce4/panel/plugins/luntib-panel.desktop`；系统级为 `/usr/lib/xfce4/panel/plugins/` 与 `/usr/share/xfce4/panel/plugins/`
- **用户级插件不会替换面板进程已加载的系统级模块**，真机生效需：

```bash
sudo cp ~/.local/lib/xfce4/panel/plugins/libluntib-panel.so /usr/lib/xfce4/panel/plugins/
sudo cp ~/.local/share/xfce4/panel/plugins/luntib-panel.desktop /usr/share/xfce4/panel/plugins/
xfce4-panel --restart
```

- 核查当前加载版本：`strings <libluntib-panel.so 路径> | grep '^1\.12\.'`（版本串嵌入在二进制里）。

---

## 5. 发布流程与 CI

### 版本同步清单（版本号单一真源 `src/version.h`）

升级版本时须同步以下文件（曾因 RPM `Version:` 漏改导致 CI 失败）：

- `src/version.h`
- `README.md`、`pack.sh`、`pack/arch/PKGBUILD`、`pack/luntib-panel.desktop`、`pack/README.md`
- `pack/debian/changelog`（**保留历史段，只追加新段**）
- `pack/rpm/luntib.spec`（`Version:` 行 + `%changelog` 段落内追加，勿加到文件头）
- `luntib-web/pack/arch/PKGBUILD`、`luntib-web/pack/debian/changelog`、`luntib-web/pack/rpm/luntib-web.spec`
- `docs/CHANGELOG-vX.Y.Z.md`；功能变化同步更新 `docs/CHANGELOG_SUMMARY.md`、必要时 `docs/FEATURE_SPEC.md`

### 发布步骤

```bash
# 1. 编译测试
./build.sh build && ./build.sh test

# 2. 提交并推送 main
git add -A && git commit -m "..." && git push origin main

# 3. 打 tag 并推送（触发 CI 自动构建 8 个包并发布 Release）
git tag -a v1.12.18 -m "v1.12.18" && git push origin v1.12.18
```

SSH 推送若需指定密钥，用最小配置 `GIT_SSH_COMMAND="ssh -F <临时配置>"`，避免在仓库或日志留下敏感信息。

### CI 设计（`.github/workflows/build-packages.yml`）

- 触发：仅 `push tag(v*)` 与手动 `workflow_dispatch`，**不用 `pull_request`**；tag 推送构建 8 个包（桌面/网页各 Arch、Debian、RPM + AppImage/.run）并自动上传 Release；手动仅构建为 artifacts（7 天）不发布。
- 构建入口：`pack/ci/build-package.sh <arch|deb|rpm|appimage> <desktop|web> <版本>`。
- 安全：全局 `contents: read`，仅 `release` job 提升 `contents: write`；第三方 action 固定完整 commit SHA；checkout 一律 `persist-credentials: false` 且固定 `ref: ${{ github.sha }}`（防强更 tag 检出旧源码）；只用短期 `GITHUB_TOKEN`，不创建长期 PAT、不 echo token。
- 打包源码 tarball 下载失败时回退本地 `git archive` 快照（`build-package.sh`）。

---

## 6. 已知限制与排障

| 现象 | 原因 / 处理 |
|---|---|
| 托盘不显示 | 桌面缺 StatusNotifier 宿主；XFCE 装 `xfce4-statusnotifier-plugin` 或 `snixembed`，GNOME 用 AppIndicator 扩展；主界面与浮窗不依赖托盘 |
| 透明圆角失效 | 无合成器时自动降级不透明直角，功能不受影响 |
| 节日/待办提醒不弹 | 桌面无 notification daemon 时 freedesktop 通知静默失败，配置照常保存 |
| 浮窗被全屏窗口盖住 | 置顶守护仅对普通窗口生效，系统锁屏/全屏 override-redirect 属系统行为 |
| 藏历字段空白 | 超出 1951-01-08 ~ 2051-02-11 历书范围 |
| AppImage 打不开 | 需 FUSE 2，无 `/dev/fuse` 改用 `.run` |
| 改了插件但界面没变 | 面板进程仍加载旧 `.so`，按第 4 节 `sudo cp` + `xfce4-panel --restart` |
| 面板提示语仍显示两次或提前切换 | 回归 `PANEL_DISPLAY_SPEC.md` 规则 A/B/C，检查 `panel-plugin.c` 的 `on_tick` 中 `marquee_full_since` 仅在 `marquee >= vis_travel` 时设置；出处/作品与作者必须合并进正文同一条，不另起 `PanelItem` |
| 面板藏文下方元音/下加字被裁 | 检查 `panel-plugin.c` 的 `apply_cfg` 字号收敛是否覆盖单行、`draw_row_uv` 是否用 `tibfont_ink_center()` 对称居中、`pango_layout_set_wrap(PANGO_WRAP_NONE)` 是否保留；见 `test_tibfont` |
| 面板提示语变空白且 Pango 报 `Invalid UTF-8` | 检查 `todo_oneline()` 是否只跳过完整 `E3 80 80`（U+3000），不要把所有 `0xE3` 开头字节当空白（会截断 `《》`） |
| 浮窗宽度不随提示语变化 / 拖宽后又弹回 | 查 `widgetstyle.json` 的 `width_mode`：`auto` 随提示语贴合，`fixed` 固定；拖拽左右边缘会自动切到 `fixed` 并落盘，改回 `auto` 需在浮窗配置页或右键菜单切换。自动模式宽度被 `width_min`/`width_max` 夹住时到配置页调整；贴边时自动宽度/高度按吸附侧固定、向另一侧伸缩（`resize_window_anchored`：左/右吸附固定对应边，下边挂靠底部面板向上伸缩、上边吸附向下伸缩，未吸附默认向下且不超工作区） |

---

## 7. 与 Web 版的关系

`luntib-web/` 是历法算法与节日规则的**上游真源**，桌面版复用其 JS 内核：

| 维度 | 桌面版（`luntib/`） | Web 版（`luntib-web/`） |
|---|---|---|
| 形态 | GTK3 桌面程序 + XFCE Panel 插件 | 单页 HTML + 原生 JS（`index.html`、`js/*.js`、`vendor/lunar-es5.js`） |
| 历法 JS | `tools/embed_js.py` 内嵌的 5 份 JS 来自同级 `../luntib-web/` | `vendor/lunar.js`、`vendor/tibetan-data.js`、`js/tibetan.js`、`js/calendar-core.js`、`js/festivals.js` |
| 背景纹样 | 24 张 SVG，`assets/daily/` | 同源 SVG，`assets/daily/` |
| 存储 | `~/.config/luntib/*.json` | 浏览器 `localStorage` |
| 配色实现 | cairo / GTK3 CSS | CSS `background-image` |
| 打包发布 | 与 Web 版共用同一 tag `v1.12.18` | `luntib-web/pack/`，同 tag 发布 |

- **改历法算法/节日规则**：改仓库内 `luntib-web/js/` 后跑 `./build.sh`，`build.sh` 检测到 JS 比 `src/embedded_js.h` 新时会用仓库内 `luntib-web/` 自动重新内嵌；两版需保持一致。公历节日规则在 `luntib-web/js/festivals.js` 的 `solar` 块，C 侧类别为 `FESTK_FEST_SOLAR`（`festsolar`），修改时同步 `feststyle.c`、`iconstyle.c`、`panelview.c`、`settingsdlg.c`、`festdlg.c`、`mainwin.c`。
- Web 版拆分独立 PWA 的评估见 `../luntib-web/PWA-评估与迁移方案.md`；注意 `../luntib-web/更新说明.md` 的落款版本（v1.4.2）与仓库 tag 口径不同，接手时以 tag 与 `luntib-web/pack/` 为准。

---

## 8. 文档索引

| 文档 | 用途 |
|---|---|
| [README.md](../README.md) | 用户向总览：安装、使用、配置、实现、已知限制 |
| [FEATURE_SPEC.md](FEATURE_SPEC.md) | **功能需求真源**（FR 编号、优先级、验收要点） |
| [PANEL_DISPLAY_SPEC.md](PANEL_DISPLAY_SPEC.md) | **面板显示框专项规范**（规则 A/B/C，改动必读） |
| [CHANGELOG_SUMMARY.md](CHANGELOG_SUMMARY.md) | **功能增/删/改总表** + 删除清单 + 演进主线 |
| [HANDOVER.md](HANDOVER.md) | 本文档：架构、模块、配置、构建测试发布、排障 |
| [CODEBUDDY.md](../CODEBUDDY.md) | AI/开发协作约定与发布检查要点 |
| `docs/CHANGELOG-v*.md` / `CHANGELOG-2026-12-*.md` | 各版详细变更（背景、根因、验证） |
| `pack/README.md` | 原生包打包与 CI 发布细则 |
| `../luntib-web/README.md` / `PWA-评估与迁移方案.md` | Web 版说明与拆分 PWA 评估 |
