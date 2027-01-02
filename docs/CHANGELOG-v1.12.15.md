# v1.12.15 更新说明

## 修复：开机自启重启后仍是旧版本

- **根因**：开机自启项 `~/.config/autostart/luntib.desktop` 的 `Exec=` 写的是
  勾选「开机自动启动」那一刻正在运行的可执行文件路径。系统里同时存在
  `/usr/bin/luntib`（旧安装包）与 `~/.local/bin/luntib`（新版）时，若自启项是
  旧版本写入的，之后安装新版到 `~/.local` 并不会改它，重启登录仍按旧路径启动
  旧版本；`/usr/share/applications/luntib.desktop` 也可能指向旧路径。
- **修复**（`src/widget.c`、`src/tray.c`）：
  - 新增 `widget_autostart_sync_self()`：程序每次启动若检测到已开启自启，
    把 `Exec=` 路径自愈为当前进程的真实可执行文件（`/proc/self/exe`），并保留
    用户原有的 `--show`（开机显示主界面）选择；无变化时不重写文件。
  - 路径含空白时按 Desktop Entry 规范加双引号。
  - `build.sh install` 安装新版时也会同步修正已有的自启项 `Exec=`，并保留
    `--show`；用户级应用菜单 `.desktop` 与自启项均指向新安装路径。
- **测试**（`src/test_settings.c` [5c]）：构造指向 `/usr/bin/luntib --show` 的旧自启项，
  启动自愈后断言 `Exec` 变为当前可执行文件且保留 `--show`。
- **提示**：若系统仍保留旧版 `/usr/bin/luntib` 或旧系统级桌面项，建议卸载旧包
  或升级系统包，避免终端直接执行 `luntib` 时命中旧版本；桌面菜单与开机自启
  已优先使用 `~/.local/bin/luntib`。
