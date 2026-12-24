# v1.10.0 更新说明

发布日期：2026-12-24
上一版：v1.9.1（浮窗透明度即时生效与自动贴合内容高度）

本次新增原生 XFCE Panel 滚动插件，并梳理清楚浮窗与 Panel 插件两种展示形式的关系，
既有配置文件完全兼容，无需迁移。

## 一、新增原生 XFCE Panel 滚动插件

- 以 `libluntib-panel.so` + `luntib-panel.desktop` 分发，像 `xfce4-weather-plugin`
  一样在面板上滚动显示勾选组合的内容，共 15 项组件覆盖浮窗全部信息：
  公历/农历/藏历月日、农历与藏历传统节日、二十四节气、汉传佛教节日与每月斋日、
  藏传佛教殊胜日、生日/纪念日、临近节日、提示语、今日待办/数量/限期。
- 滚动间隔、步长、内容刷新秒数、字号（0=随面板高度自适应）、字体族、统一颜色、
  分隔符均可配；各项默认继承「显示与历法」中的类别语义色，与浮窗同源。
- 左键点击可二选一：**打开主界面** 或 **在紧贴 Panel 的位置弹出桌面浮窗**；
  右键「属性…」可配置上述选项，也可在主程序「系统设置 → Panel 插件」页配置，
  两处共享 `~/.config/luntib/panelview.json`，mtime 检测即时同步。
- 主程序在 `org.luntib.Luntib` 上导出 `ShowMain` / `OpenWidgetConfig` /
  `ShowWidgetNear` / `PanelAttached` 方法；插件在主程序未运行时回退到命令行启动。

## 二、浮窗与 Panel 插件互斥，杜绝「两个浮窗」

- 桌面浮窗始终只有 `g_widget` 这一个窗口实例，Panel 左键只是把它贴靠到 Panel
  旁边显示或收起，不会新建第二个浮窗。
- 当左键行为设为「在 Panel 旁打开浮窗」（`click_action=1`）时，插件构造或配置
  变更会通过 D-Bus `PanelAttached(true)` 通知主程序隐藏常驻浮窗：平时不显示，
  第一次左键贴靠 Panel 弹出、再次左键收起，避免与 Panel 滚动条同时展示两份
  几乎相同的内容。
- 托盘菜单「显示桌面挂件」仍可随时手动恢复常驻浮窗；右键「打开藏汉双历主界面」
  始终走 `ShowMain`，不受左键行为影响。

## 三、配置与代码冲突核查

- **颜色/字体来源一致**：Panel 与浮窗的类别色均取自 `feststyle.json` +
  `jieqi.json` 兼容色 + `view.json` 的全局主题，无写冲突；Panel 的独立颜色、
  字号与字体族存在 `panelview.json`，浮窗组件样式存在 `widgetstyle.json` /
  `todoview.json`，各自独立、互不覆盖。
- **无 CSS 干扰**：插件在 `xfce4-panel` 进程内用 Pango/Cairo 自绘，不向屏幕注入
  全局 CSS provider；主程序进程内的主题样式不会影响插件。
- **打包**：Arch / Debian / RPM 原生包与 CI 依赖同步纳入 `libxfce4panel-2.0`，
  安装后即可在 XFCE 面板「添加新项」看到「藏汉双历」；AppImage / `.run` 不含
  系统插件，仍可单独使用桌面浮窗。

## 四、测试与验证

- 全量测试 0 失败，新增：
  - `test_panelview`：面板配置默认值、组件元数据、落盘与外部修改、颜色校验；
  - `test_panel_plugin`：GModule 直接加载 `.so` → 构造 → 滚动内容组装 → 热重载，
    并断言修改 `panelview.json` 不会写 `widgetstyle.json` / `feststyle.json` /
    `view.json`。
- 隔离 D-Bus 会话端到端验证互斥与 toggle：`--panel-managed` 启动浮窗不映射 →
  第 1 次 `ShowWidgetNear` 贴靠弹出 → 第 2 次收起 → 第 3 次再弹出 →
  `PanelAttached(true)` 隐藏；`gdbus introspect` 确认 4 个方法齐全。
