# luntib · 藏汉双历

> **公历 · 农历 · 藏历 · 节日**，一张月历全看清。
> 常驻桌面的 Linux 历法程序，纯 C 写成，单个二进制约 **580 KB**。

![主界面](docs/mainwin.png)

`luntib` = **lun**ar（农历）+ **tib**etan（藏历）。项目全名 `lunar-tibetan-calendar`，
日常用这个短名；界面上显示的中文名是「藏汉双历」。

不装 Electron、不带浏览器内核、不依赖 Node。编译出来就是一个可执行文件，
内存占用与一个终端窗口相当。

---

## 为什么做这个

查藏历的日子，通常要在两个地方翻：手机上一个藏历 App，电脑上又一个农历网页。
想「农历和藏历对照着看某一天」，就得来回切。而藏历的闰月、缺日规则与农历不同，
两套日期在同一天可能差出半个月，光看数字对不上。

这个程序把三套历法叠在同一个格子里：

```
 15          ← 公历
初七         ← 农历
藏·初六      ← 藏历（带前缀，颜色也不同）
```

再往下是这一天的干支、节气、宜忌、冲煞、纳音，以及往前 45 天内的节日倒计时。
它该常驻在那儿，随时瞥一眼就行，所以做成托盘 + 桌面挂件 + 完整主界面三个入口。

---

## 四个入口，一套数据

| 入口 | 形态 | 什么时候用 |
| --- | --- | --- |
| **主界面** | 完整月历网格 + 当日详情 | 查日子、看某天详情、翻月 |
| **节日管理** | 三页对话框：自定义 / 内置 / 导入导出 | 增删改节日与提醒 |
| **桌面挂件** | 无边框小卡片，贴屏幕角，不占任务栏 | 一眼看到今天 |
| **系统托盘** | 托盘图标 + 菜单 | 快速唤起（桌面支持时） |

> 注：主界面、节日管理、挂件三者共享同一个历法引擎，任何一处的改动即时反映到别处。
> 托盘是附加项，不是必需品 —— 桌面没有 StatusNotifier 支持时，另两个入口照常工作。

---

## 特点

**月历**

- 7 列网格，每格四层信息：公历日 / 农历 / 藏历 / 节日
- 藏历行带「藏·」前缀且用蓝色 —— 不只是颜色区分，色弱用户也能分辨
- 节气优先显示（如「大雪」「冬至」），闰月标「闰」，初一显示月名
- 今天有红框 + 右上角「今」字徽标，选中日是另一种描边
- 节日最多显示两条，超出显示「+N」

**外观**

- **四套纸张配色**：淡黄 / 淡绿 / 淡青 / 淡紫，顶栏「配色 ▾」即时切换
- **语义色恒定**：农历红、藏历蓝、节日金、节气绿 —— 换配色不会认不出历法
- **每日轮换背景**：24 张藏式线描纹样按日期轮换，可一键关闭
- **历法显示开关**：农历 / 藏历 / 节日三行可分别开关，格子高度随之收紧

**功能**

- **节日管理**：自定义节日支持农历/藏历、指定月日或每月重复、闰月限定、
  提前 0/1/3/7/15/30 天提醒；内置 22 个节日可逐个启停；配置可 JSON 导入导出
- **当日详情**：公历/农历/藏历、干支四柱、节气交节日期、宜忌、冲煞、纳音、近期节日
- **挂件常驻**：拖动记位置，双击开主界面，右键菜单（自启 / 重置位置 / 退出）
- **跨天自动刷新**：每 30 秒检查日期，过零点自动更新
- **单实例**：重复启动不起第二份，而是把已有窗口唤到前台

---

## 安装

### 方式一：下载预编译包（推荐）

到 **[Releases](https://github.com/Ramble-sudo/luntib/releases/latest)** 下载，两种格式任选：

| 文件 | 体积 | 说明 |
| --- | --- | --- |
| `luntib-1.0.0-x86_64.AppImage` | 28 MB | 单文件，双击即用，需要 FUSE |
| `luntib-1.0.0-x86_64.run` | 31 MB | 自解包，不依赖 FUSE |

直接下载链接（版本号按需替换）：

```
https://github.com/Ramble-sudo/luntib/releases/download/v1.0.0/luntib-1.0.0-x86_64.AppImage
https://github.com/Ramble-sudo/luntib/releases/download/v1.0.0/luntib-1.0.0-x86_64.run
```

两者都内置二进制、75 个共享库、图标与背景素材。拷到任意 x86_64 Linux 上即可运行，
**不需要装 GTK3，不需要 root，不污染系统目录**。

```bash
chmod +x luntib-1.0.0-x86_64.AppImage
./luntib-1.0.0-x86_64.AppImage
```

`.run` 版本适合容器、CI、精简系统（没有 `/dev/fuse` 时 AppImage 会报
`Cannot mount AppImage`）：

```bash
./luntib-1.0.0-x86_64.run             # 解包到 ~/.local/share/luntib 后启动
./luntib-1.0.0-x86_64.run --install   # 只安装不启动，并在 ~/.local/bin 放 luntib 入口
./luntib-1.0.0-x86_64.run --remove    # 卸载，连同 PATH 入口一起清掉
```

### 方式二：从源码构建

依赖：

| 发行版 | 安装命令 |
| --- | --- |
| Arch / Manjaro | `sudo pacman -S base-devel gtk3 libayatana-appindicator duktape` |
| Debian / Ubuntu | `sudo apt install build-essential libgtk-3-dev libayatana-appindicator3-dev duktape-dev` |
| Fedora | `sudo dnf install gcc gtk3-devel libayatana-appindicator-gtk3-devel duktape-devel` |

```bash
./build.sh            # 编译，产出 ./luntib
./build.sh run        # 编译并直接打开主界面
./build.sh install    # 安装到 ~/.local（含图标与桌面项）
```

安装后可从应用菜单启动「藏汉双历」，或在挂件右键菜单勾选「开机自动启动」。

---

## 使用

### 主界面

| 操作 | 效果 |
| --- | --- |
| 点日期格 | 右侧显示该日详情 |
| `‹` `›` 或 `←` `→` | 上一月 / 下一月 |
| 滚轮 / `Page Up` `Page Down` | 同上 |
| `T` 或 `Home` | 回到今天 |
| 「历法 ▾」 | 开关农历 / 藏历 / 节日行，以及背景纹样 |
| 「配色 ▾」 | 切换纸张配色 |
| 「节日管理」 | 打开节日管理 |
| 关闭窗口 | 只隐藏，程序继续驻留 |

### 节日管理

- **自定义节日**：左列表右表单。填名称、选历法（农历/藏历）、选月份（含「每月重复」）、
  选日期（1-30）、可勾「仅闰月」，再勾提前提醒的天数，点保存。
- **内置节日**：农历 11 个、藏历 11 个，取消勾选即不再出现在月历与提醒中。
- **配置**：导出成 JSON（含自定义节日 + 内置启停状态），可在另一台机器导入。

### 挂件

| 操作 | 效果 |
| --- | --- |
| 左键拖动 | 移动挂件，松手记住位置 |
| 双击 | 打开主界面 |
| 右键 | 菜单：查看详情 / 开机自启 / 重置位置 / 退出 |

### 配置文件

都在 `~/.config/luntib/`：

| 文件 | 内容 |
| --- | --- |
| `store.json` | 自定义节日与内置节日的启停状态 |
| `widget.pos` | 挂件坐标 |
| `view.json` | 历法显示开关与配色 |

> **从旧版本升级**：项目原名 `lunar-tray`，配置在 `~/.config/lunar-tray/`。
> 首次启动新版本时会自动复制过来，已添加的节日不会丢。旧目录原样保留不删，
> 确认无误后可自行删除；旧的自启动项会被自动清理，避免登录时指向失效路径。

---

## 实现

历法计算没有重写，而是**复用网页版的 JS 引擎**，用 Duktape 嵌进 C 里：

```
Calendar Engine (JS)  ──embed_js.py──▶  embedded_js.h (C 字符串)
                                              │
                                    Duktape (嵌入式 JS 引擎)
                                              │
                                    engine.c (C ↔ JS 桥)
                          ┌───────────────────┼───────────────────┐
                    mainwin.c             festdlg.c            widget.c
                    (主界面)             (节日管理)            (桌面挂件)
                          └───────────────────┼───────────────────┘
                                          tray.c (装配 + 托盘)
```

`tools/embed_js.py` 把 JS 源码编译进二进制，所以发布时只有一个可执行文件。
它把所有非 ASCII 字节转成**定长三位八进制转义**，这是关键：`\xNN` 会吞掉后面
跟着的十六进制字符，中文 JS 源里极易踩到。

### 性能：为什么点开不卡

`Cal.info()` 单次约 10 ms（寿星天文历算节气/干支），整月要 380 ms。
直接在点击回调里算，界面会明显顿住。三道措施：

1. **FIFO 缓存**（`cache.c`）：给 `Cal.info` 包一层 900 条缓存，覆盖三年多。
   同月重取从 380 ms 降到 4 ms。
2. **分片预热**：切月时先清空网格，再用 `g_idle_add` 每次算 3 天（约 34 ms/片），
   算完才取数渲染。界面全程可响应，首屏约 1 秒内逐步补齐。
3. **近期节日异步**：向前扫 45 天要 450 ms，从日数据里剥出来单独算，
   详情区先显示「计算中…」，结果回来再替换。

实测（连续翻 12 个月）：首轮 4397 ms → 命中缓存 55 ms。

### 一个踩过的坑：GTK3 的 CSS 不支持 SVG 背景

网页版的纹样靠 CSS `background-image`，桌面版原本也想照搬。结果加载返回 OK、
零报错、一个像素都画不出来 —— GTK3 的 CSS 只认位图。

现改为 cairo 手动绘制：`gdk_pixbuf_new_from_file` 经 librsvg 读 SVG，
再 `cairo_paint_with_alpha` 上屏，线条比转成位图更锐利，素材也小得多（9 MB 对几十 MB）。

---

## 开发

```bash
./build.sh test       # 跑全部测试（5 套，170 项断言）
./build.sh render     # 离屏渲染各界面成 PNG，无头环境可用
./build.sh clean      # 清理产物
```

`./build.sh render` 输出到 `/tmp/lunar-render/`：`out-widget.png`、`out-main.png`、
`out-fest.png`、`out-main-feb.png`，以及四套配色 `out-theme-*.png` 与两个开关验证图
`out-no-tibetan.png`、`out-no-bg.png`。锁屏或远程环境下靠它检查布局。

### 打包

```bash
./build.sh            # 先编译
./pack.sh             # 产出 dist/ 下 AppImage 与 .run
```

- 需要 `patchelf`、`mksquashfs`（squashfs-tools）、`curl`、`strip`
- 首次运行会联网取 AppImage runtime 并缓存到 `build/runtime-x86_64`，之后离线可用
- `./pack.sh --no-deps` 不打包系统库，体积小很多，但目标机须自备 GTK3
- 版本号走环境变量：`VER=1.1.0 ./pack.sh`

### 目录

```
luntib/
├── build.sh              构建 / 测试 / 渲染 / 安装
├── pack.sh               打包 AppImage 与自解包 .run
├── src/
│   ├── tray.c            主程序：装配三个入口 + 托盘 + 单实例
│   ├── mainwin.c/.h      主界面：月历网格 + 当日详情 + 显示设置
│   ├── theme.c/.h        四套纸张配色（生成 CSS）
│   ├── bg.c/.h           每日轮换背景纹样（cairo 绘制 SVG）
│   ├── festdlg.c/.h      节日管理对话框
│   ├── widget.c/.h       桌面挂件（无边框常驻窗）
│   ├── engine.c/.h       历法引擎（Duktape 桥接）
│   ├── cache.c           Cal.info 缓存 + 预热
│   ├── json.c/.h         JSON 解析器 + 字符串转义
│   ├── embedded_js.h     自动生成，勿手改
│   ├── render_test.c     离屏渲染自检
│   └── test_*.c          五套测试
├── tools/
│   └── embed_js.py       JS → C 字符串
├── assets/
│   ├── icons/            应用图标
│   └── daily/            背景纹样 group1..3/p-1..8.svg（24 张）
└── pack/
    └── luntib.desktop
```

---

## 已知限制

- **托盘需要 StatusNotifier 支持**。XFCE 默认没有，需装 `xfce4-statusnotifier-plugin`
  或 `snixembed`；GNOME 需 AppIndicator 扩展。主界面与挂件不依赖任何托盘协议，
  任何 X11/Wayland 桌面都能用。
- **透明圆角需要合成器**。没有合成器时自动降级为不透明直角，功能不受影响。
- **藏历换算范围** 1951-01-08 ~ 2051-02-11（原历书范围），超出范围藏历字段留空。
- **AppImage 依赖 FUSE 2**。没有 `/dev/fuse` 的环境改用 `.run` 分发包。

---

## 与网页版的关系

历法算法与节日规则来自配套项目 `lunar-tibetan-cal`（网页版），本程序只负责
「常驻桌面」这一层。改算法只需改 JS，再跑一次 `./build.sh` 即可 ——
`embedded_js.h` 会自动重新生成。

四套配色、每日轮换纹样同样沿用网页版的设计语言。差别只在实现方式：
网页靠 CSS，本程序靠 cairo（原因见上文「一个踩过的坑」）。

---

## 许可

MIT，详见 [LICENSE](LICENSE)。

历法计算基于 [lunar-javascript](https://github.com/6tail/lunar-javascript)（MIT）。
背景纹样取材于藏传八吉祥等传统图案，已转为线描 SVG。
