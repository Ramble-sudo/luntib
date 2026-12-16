# 2026-12-16 v1.1.1 改动说明

针对 v1.1.0 使用中反馈的 5 个问题逐条修复，并对提示语系统补上图形化管理界面。
编译零警告零错误（二进制 637 KB），4 套 **214 项**断言全过，离屏渲染新增
提示语管理界面并复验三视图与详情栏折叠。

---

## 1. 托盘图标是空白的 —— 重新设计图标 + 补 IconThemePath

两个原因叠加：

**a) 图标素材本身几乎是全透明的。**
旧 PNG 是 16-bit RGBA，22×22 里 167/484 像素 alpha=0（48×48 里 1645/2304 为 0），
等于画了个空框 —— 面板就算拿到了也画不出东西。
现在新增矢量源文件 `assets/luntib.svg`：**藏红渐变圆角方底 + 金色月牙 + 日轮**
（取「日月同辉」，对应农历日月的历法主题）。用 `rsvg-convert` 导出 22/32/48/64
四个尺寸的 **8-bit RGBA** PNG，替换 `assets/icons/hicolor/*/apps/luntib.png`
与 `assets/icon*.png`。22px 下月牙与日轮仍清晰可辨（已放大核对）。

**b) 托盘宿主是另一个进程，拿不到本进程的图标搜索路径。**
旧 `indicator_create()` 只做了 `gtk_icon_theme_append_search_path()` + 按名字
`"luntib"` 设图标。但 StatusNotifierItem 面板进程读不到本进程内存里的
`GtkIconTheme` 搜索路径，按名字查不到图标 → 空白。
修复：

- 调 `app_indicator_set_icon_theme_path(ind, icon_path)`，把图标目录写进 SNI 的
  `IconThemePath` 属性，宿主据此到 `hicolor/<size>/apps/luntib.png` 找；
- 若本进程主题里确实查不到该名字（素材没装全），退回**绝对路径式图标名**
  （`app_indicator_set_icon_full(ind, "/abs/path/luntib.png", title)`），
  KDE 等支持 "IconName 以 / 开头" 的宿主仍能正常显示；
- 新增 `find_icon_file()` 按 48 → 32 → 22 优先级找 PNG。

## 2. 月 / 周 / 日三视图同时摊在一屏上（截图1）

**根因**：`mainwin_show()` 里的 `gtk_widget_show_all(mw->win)`。
GTK3 的 `show_all` 会**递归**把所有子控件置为可见，把 `mainwin_create()` 末尾
`apply_mode()` 对 `month_view` / `week_view` / `day_view` / `detail_sw` 的
`set_visible(FALSE)` 全部覆盖掉。于是三个视图同时渲染、右侧详情栏也收不起来。

**修复**：`mainwin_show()` 在 `show_all()` 之后**再调一次 `apply_mode(mw)`**，
把「当前模式对应的视图 + 详情栏可见性」重新确立为唯一真相：
`mainwin_show` → `show_all` → `apply_mode` → `present`。

## 3. 红框里那条被压窄的一字一行窄条（截图2）

同上的连带现象：被 `show_all` 强制显示的 `detail_sw` 因三视图瓜分宽度被挤成
约 60px 宽，详情文字（"2026年 / 12月16 / 日 / 周三 / 农历 / 冬月 / 初八…"）
被压成一字一行，两侧留黑。`show_all` 问题修掉后自然消失（已用离屏渲染复验）。

## 4. 红框部分要能收起 / 隐藏

- **右侧详情栏头部新增「›」收起按钮**与服务端同步：点一下栏收起，右缘出现
  一条「‹」展开窄条（`button#detailexpand`），再点展开
- 收起/展开都会同步 ☰ 菜单里「显示详情栏」的勾选状态（用 `g_signal_handlers_block_by_func`
  防止回调重入），不会出现菜单还打着勾、却看不到栏的矛盾
- 详情栏外层拆成 `detailwrap`（卡片底 + 左边框）与 `detailhead`（标题 + 收起按钮），
  正文 `detail` 保持原样 —— 收起按钮放在正文外，否则每次 `render_detail`
  的 `mainwin_clear_box()` 会把它一起销毁
- 原有 ☰ → 「显示详情栏」开关、日视图自动收起、状态持久化到 `view.json` 都保留

## 5. 没有添加提示语的界面

此前只有「编辑语料（quotes.json）」—— 调 `xdg-open` 打开 JSON 文件，没有图形界面。
现在新增 **`src/quotedlg.c/.h`**「提示语管理」对话框，入口两个：
**主窗口 ☰ → 提示语管理**、**浮窗右键 → 提示语 → 管理提示语…**：

- 顶部选更新频率（每小时 / 每天）
- 左栏：所有语料组，**复选框勾选是否参与抽取**；点组名选中该组（高亮）
- 左栏底部：**新建组 / 改名 / 删除组**（至少保留一组；重名被拒）
- 右栏：选中组的全部条目，每条带 **改 / 删**；底部输入框回车或点「添加」新增
- 底部实时预览（按当前频率显示一条）+ 状态提示
- **所有修改即时落盘并即时生效**，没有「保存」按钮也不会丢
- 顺手修掉浮窗「换一条」原本不生效的问题：`quotes_pick` 用时间做种子、同一时段
  必返回同一条。新增 `quotes_rotate()` 游标偏移，`quotes_pick` 取
  `(base + rotate) % n`，菜单点「换一条」就能真的换到下一条
- `quotes.c` 由「只读解析 + 文本替换改 freq」重构成**可编辑内存模型**
  （组 → 条目 + 启用），`quotes_save()` 手写序列化并过 `json_escape()`；
  新增 `quotes_reload_if_changed()` 按文件 mtime 检测外部修改，
  浮窗与对话框之间改完自动同步
- 首次运行仍写入内置默认五组（格言 / 诗词 / 偈颂 / 藏文 / English）

### 关于「当前提示语是从哪里获取的」

三层来源：

1. 配置文件 `~/.config/luntib/quotes.json`（首次运行由内置 `DEFAULT_JSON` 生成）
2. 内存模型：`quotes_new()` 解析该文件 → 组与条目
3. `quotes_pick()` 把**启用组**的条目摊平，用当前时间做种子取模选一条
   （`freq=daily` 用当天日期作种子，`hourly` 用年月日时）→ 同一时段内稳定，
   跨时段自动轮换；浮窗每 30 秒检查整点变化刷新

---

## 顺带

- `theme.c` 新增详情栏头部、收起/展开按钮、详情正文容器（`#detail`, `#daydetail`）
  的样式；提示语对话框有独立的一套 `#qd*` 样式
- `build.sh` 的 `SRCS_UI` 与 `test_widget` 编译行加入 `quotedlg.c`
- `render_test.c` 新增「提示语管理对话框」离屏渲染（`out-quotedlg.png`）
- `test_widget.c` 提示语段新增 20 项断言：增删改组 / 条目、重名拒绝、
  停用组不出现在启用列表、落盘后重读一致、rotate 可用
- 版本号 1.1.0 → **1.1.1**（`pack.sh` 默认 `VER`、关于对话框）

## 验证结果

```
编译：零警告零错误，637 KB
测试：4 套 214 项断言全过
      （67 引擎 JSON / 54 界面接口 / 40 挂件与提示语 / 20 节日管理；另 JSON 与历法各一套）
渲染：out-main.png 只显示月视图；out-week.png 只显示周视图；out-day.png 只显示日视图；
      out-no-detail.png 详情栏收起、右缘展开窄条；out-quotedlg.png 提示语管理界面
      （左组右条目、改删按钮、频率单选、预览、状态）均无错位无溢出
安装包：luntib-1.1.1-x86_64.AppImage (28M) / .run (31M)，内置图标为新的月牙日轮
```
