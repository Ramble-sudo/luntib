# v1.11.1 更新说明

发布日期：2026-12-25
上一版：v1.11.0（weather 风格 Panel 插件、提示语分行）

本版为 v1.11.0 安装后真机验收发现的 Panel 插件回归修复，配置格式与 v1.11.0
完全兼容，无需迁移 `panelview.json` / `quotes.json`。

## 一、修复 Panel 右键自定义菜单项不可见

- 根因：XFCE 4.20 `libxfce4panel-2.0` 的 `xfce_panel_plugin_menu_insert_item()`
  只把自定义项追加到内部 `menu_items`，`xfce_panel_plugin_menu_get()` 构建菜单时
  只显式 `gtk_widget_show()` 内建项；`show_all(ebox)` 也不覆盖这些单独创建的
  menu item，导致 v1.11.0 真机右键只见「Properties / Move / Remove / Panel」。
- 修复：插入后对分隔线、「桌面浮窗（常驻桌面）」「Panel 挂靠（自动隐藏）」
  「打开藏汉双历主界面」逐项显式 `gtk_widget_show()`。
- 同时修正「Panel 挂靠」切换不生效：菜单项可见后可点击，`set_widget_mode()`
  写入 `click_action` 并通过 D-Bus `PanelAttached(bool)` 同步主程序；
  `apply_cfg()` 热重载时同步右键单选状态。

## 二、按天气插件真实机制改为「上下替换」，彻底去掉跑马灯

- 用户反馈：本机 `xfce4-weather-plugin` 在 Panel 上不是水平跑马灯，而是整条
  上下替换；水平滚动看不清。核对天气插件 `weather-scrollbox.c` 源码确认：
  它用 `FADE_SLEEP → FADE_OUT → swap → FADE_IN` 状态机，一次显示 `lines`
  行完整标签，文字水平静止，整组沿面板厚度方向上移一行（旧行移出、新行自
  下方移入），并调用 `gtk_scrollbox_get_preferred_width` 按最长标签请求宽度，
  `expand=FALSE`，因此完整可读。
- 修复（严格按天气插件重写）：
  - 去掉沿 Panel 方向的水平滚动与超宽条内水平跑马灯，改为「静止 3s →
    整组上移一行替换 → 新行自下方移入」的上下替换状态机；
  - `animate=false` 时按天气插件 `FADE_NONE` 瞬间整行替换、停留翻倍；
  - `pause_hover` 悬停暂停，「滚动间隔」控制每条停留（默认 60→3s），
    「替换速度」控制过渡档位；
  - 文字按 panel 长度省略号截断、水平静止，按最长标签向 panel 请求宽度
    （上限 360px）、`expand=FALSE`，保证标签完整显示不被挤窄；
  - 竖直面板旋转 -90°，替换方向沿面板宽度，与天气插件一致；
  - 属性页更名「上下替换与外观」，文案改为上下替换语义；
  - `rebuild_content()` 增加 `g_ptr_array_free(NULL)` 空指针防护。

## 三、测试与真机验收

- 全量测试 0 失败，新增回归：
  - `test_panel_plugin` 通过符号拦截捕获自定义右键菜单项，断言其
    `gtk_widget_get_visible()`、点击「Panel 挂靠 / 桌面浮窗」写
    `click_action` 并发送 `PanelAttached(bool)`、单选状态同步；
    `lines=3` 多行与竖直旋转绘制无 GTK/cairo critical；
  - 测试改用私有 D-Bus 会话（`dbus-run-session`），避免与用户桌面总线的
    `org.luntib.Luntib` 争名。
- 真机（XFCE 4.20.9）验收：右键菜单出现浮窗方式单选与主界面入口；
  点击「Panel 挂靠」写入 `click_action=1` 并收起常驻浮窗，切回
  「桌面浮窗」恢复常驻浮窗；面板滚动内容正常显示。
- 升级安装后执行 `xfce4-panel --restart` 以加载新 `.so`。
