# v1.11.9 更新日志

发布日期：2026-12-26

## 本版主题：面板插件版本号可见、可核查，与主程序单一真源同步升级

此前 XFCE Panel 插件一直随主程序同版本编译并打进同一个包，但 `luntib-panel.desktop`
没有版本字段、`libluntib-panel.so` 也没嵌入版本字符串，界面上无从确认面板插件究竟
是哪个版本；真机用户级插件覆盖系统新版时尤其难以察觉。本版把「面板版本」补齐为
明确、可核对的一等公民。

### 改动

1. **版本单一真源 `src/version.h`**：定义 `LUNTIB_VERSION`，主程序「关于」、
   XFCE Panel 插件（内嵌版本串、右键菜单、属性页标题）与 `build.sh install-panel`
   全部引用同一宏，杜绝版本分散、忘记同步。
2. **面板插件内嵌版本串**：`libluntib-panel.so` 导出 `luntib_panel_version`，
   可用 `strings libluntib-panel.so | grep '^1\.11'` 直接核查二进制版本。
3. **面板右键菜单新增「关于面板插件 <版本>」**：弹出版本、当前实际加载的 `.so`
   完整路径（经 `dladdr`）与配置文件路径；若与主程序「关于」的版本不一致，
   直接提示更新用户级插件并重启面板的命令。
4. **面板属性对话框标题带版本号**：「藏汉双历 · 面板插件属性（1.11.9）」。
5. **`.desktop` 增加 `X-Luntib-Version`**：`pack/luntib-panel.desktop` 带版本字段，
   `build.sh install-panel` 安装时从 `src/version.h` 读取版本同步写入，避免主程序
   新版配面板旧描述；界面/文本两处都可核查。
6. **测试与文档**：新增插件内嵌版本串、右键「关于」菜单项可见性、属性页标题版本
   断言，全量测试 0 失败；README 补充说明版本核查与用户级插件升级命令。

### 核查真机面板版本

- 面板右键「关于面板插件 1.11.9」：看内嵌版本与「已加载模块」路径；
- 或 `strings ~/.local/lib/xfce4/panel/plugins/libluntib-panel.so | grep '^1\.11'`；
- 面板属性对话框标题与 `~/.local/share/xfce4/panel/plugins/luntib-panel.desktop`
  中的 `X-Luntib-Version` 同样可见。

若版本低于主程序「关于」里的版本，更新用户级插件并重启面板：

```bash
PREFIX="$HOME/.local" ./build.sh install-panel && xfce4-panel --restart
```
