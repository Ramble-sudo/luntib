# 本次改动说明（2026-12-15）

本次把 `lunar-tibetan-tray` 正式命名为 **luntib**，并发布到 GitHub。以下是改动内容、
遇到的问题、以及后续如何自查。

---

## 一、命名

用户原本想用 `lunar-tibetan-calendar`，但嫌长。最终结论是**分三层命名**，各司其职：

| 层 | 名字 | 用在哪 |
| --- | --- | --- |
| 全名 | `lunar-tibetan-calendar` | README 开头解释词源 |
| 仓库 / 命令 | `luntib` | GitHub 仓库、`~/.local/bin/luntib`、配置目录 |
| 显示名 | 藏汉双历 | 应用菜单、窗口标题 |

`luntib` = **lun**ar + **tib**etan，6 个字符。查过撞名情况：`lunacal` 已被一个日程
预约 SaaS 占用，`Lunaco` 是另一个农历日历 App，`luntib` 未发现同名软件。

---

## 二、代码改动

### 2.1 改名涉及的位置

共 51 处字符串 + 3 个非代码文件：

| 类别 | 改动 |
| --- | --- |
| 目录 | `lunar-tibetan-tray/` → `luntib/` |
| 构建产物 | `tray` → `luntib`（build.sh 6 处） |
| 单实例 ID | `org.local.LunarTray` → `org.luntib.Luntib` |
| 桌面项 | `pack/lunar-tray.desktop` → `pack/luntib.desktop` |
| 图标文件 | `assets/icons/*/apps/lunar-tray.png` → `luntib.png` |
| 打包脚本 | `APP=LunarTray` → `APP=Luntib`，产物名统一 |

### 2.2 配置迁移（关键）

`~/.config/lunar-tray/store.json` 里存着用户自建的节日，是**唯一无法重建的数据**。
直接改名等于让用户升级一次就丢失全部节日，而且没有任何提示。

`src/tray.c` 新增 `migrate_legacy_config()`：

- 首次启动把 `store.json`、`widget.pos`、`view.json` 复制到新目录
- **只搬不删** —— 旧目录原样保留，出问题可以退回旧版
- 目标已存在则不覆盖，反复启动是幂等的

### 2.3 旧自启动项清理

`~/.config/autostart/lunar-tray.desktop` 里的 `Exec=` 指向改名后已不存在的路径，
留着会让登录时静默失败一次。`src/widget.c` 新增 `drop_legacy_autostart()`。

**踩过的坑**：最初放在 `autostart_enabled()` 里，而这个函数只在右键菜单展开时才调用，
用户不点菜单就永远清不到。实测时旧文件还在，才发现问题。改挂到 `widget_create()`。

### 2.4 导出 JSON 的 app 标识

`src/engine.c` 导出时写的 `app: 'lunar-tibetan-tray'` 改成 `'luntib'`。

但**导入必须新旧都认**，否则用户升级前导出的备份就废了：

```js
var okApp = ['luntib', 'lunar-tibetan-tray'];
if (data.app && okApp.indexOf(data.app) < 0)
    throw new Error('不是本程序的配置文件');
```

新增 2 条测试守这个行为（旧版配置可导入 + 节日能恢复）。

### 2.5 分发包名统一

`pack.sh` 原本产出中文名 `藏汉双历-1.0.0-x86_64.AppImage`，但 GitHub Release 上的
附件实际叫 `luntib-1.0.0-x86_64.AppImage`。README 里的直链因此指向不存在的文件。

统一改成 `luntib-${VER}-${ARCH}`。理由：中文文件名在各处会被 URL 编码成
`%E8%97%8F%E6%B1%89...`，比对困难，容易出错。

---

## 三、README 重写

从 238 行扩到 304 行。主要变化：

1. **新增「为什么做这个」** —— 原来直接罗列功能，陌生读者不知道程序解决什么问题。
   现在用 `15 / 初七 / 藏·初六` 三层日期的实际样例说明。
2. **安装提到最前面**，区分「下载预编译包」和「源码构建」两条路。
3. **重排章节**：为什么做 → 四入口 → 特点 → 安装 → 使用 → 实现 → 开发 → 限制 → 许可。
4. **新增「一个踩过的坑」** —— GTK3 的 CSS 不支持 SVG 背景，说明为何改用 cairo。
5. **补 LICENSE**（MIT）。

### 修正的原有错误

| 项目 | 原文 | 实际 |
| --- | --- | --- |
| 测试断言 | 「5 套 180+ 项」 | 5 套 **170 项**（67+25+49+9+20） |
| 内置节日 | 「22 个」（含糊） | 农历 11 + 藏历 11 = 22 |
| Releases 链接 | `../../releases` | 会解析到用户主页，非仓库页 |

`../../releases` 是相对路径 bug，在仓库首页会指向 `github.com/Ramble-sudo/releases`，
点进去是 404。已改成绝对链接 `/releases/latest`，并补上两个文件的直链。

---

## 四、核对脚本 check-release.sh

### 为什么需要它

发版最容易出错的地方不是代码，而是**「README 里写的」和「GitHub 上实际的」对不上**。
文件名差一个中英文、标签打错、附件忘了传，都会让下载链接变成 404，
而页面上看起来一切正常 —— 不点进去根本发现不了。

本次就踩到了：README 写中文名，Release 是英文名。

### 检查项

| 段 | 检查内容 |
| --- | --- |
| 1 | 仓库可访问、默认分支、可见性、描述 |
| 2 | 本地与远程 main 是否一致、工作区是否干净、标签是否存在 |
| 3 | Release 是否存在、关联哪个标签、附件数量 |
| 4 | README 里的下载直链是否指向真实附件（URL 解码后比对） |
| 5 | 附件体积与 README 标注是否相符（四舍五入到 MB） |
| 6 | README 里的本地相对链接（图片、LICENSE）文件是否存在 |

**不需要 token**，公开仓库的只读 API 免认证。

### 用法

```bash
./check-release.sh          # 检查 latest
./check-release.sh v1.0.0   # 检查指定标签
```

退出码 0 表示全部通过，1 表示有失败项，可用于 CI。

### 脚本里处理的两个环境问题

**问题一：体积取整误报。** 29133304 字节 = 27.79 MiB，README 标注 28 MB 是对的，
但 bash 的整数除法 `$((size / 1024 / 1024))` 算成 27，导致假阳性。
改用 `python3 -c "print(round(...))"`，同时显示一位小数方便判断。

**问题二：本机 SSH 配置损坏。** `/etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf`
是个符号链接，属主 `nobody:nobody`，ssh 直接拒绝运行：

```
Bad owner or permissions on /etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf
```

这会让 `git fetch` 失败，进而误报「本地与远程不一致」。脚本检测到这种情况时，
自动用临时最小配置绕开：

```bash
printf 'Host github.com\n  User git\n  IdentityFile ~/.ssh/id_ed25519_luntib\n  ...' > "$_cfg"
GIT_SSH_COMMAND="ssh -F $_cfg" git fetch --quiet origin
```

这是环境问题，与项目无关，但如果换机器跑这个脚本会再次遇到。

### 当前运行结果

```
===== 结果 =====
  通过 11 项，警告 0 项，失败 0 项
  全部通过
```

---

## 五、GitHub 发布

```
仓库   https://github.com/Ramble-sudo/luntib   （公开，MIT）
提交   6e12a40  main
标签   v1.0.0
Release  luntib 1.0.0，两个附件：
         luntib-1.0.0-x86_64.AppImage   27.8 MB
         luntib-1.0.0-x86_64.run        30.6 MB
```

### 认证方式

`gh` 命令行未安装（无 sudo 权限，官网下载被网络截断，12M 只拿到 2.2M）。
改用 **SSH 密钥**推送：

```bash
ssh-keygen -t ed25519 -C "luntib-deploy" -f ~/.ssh/id_ed25519_luntib -N ""
# 公钥贴到 https://github.com/settings/ssh/new
```

Release 附件由用户在网页手动上传 —— 创建 Release 需要 API token，
而 classic token 只在生成时显示一次，之后无法取回，用户手上那个已看不到内容。

---

## 六、仓库内容

```
86 个文件，5.78 MiB，工作区干净
```

`.gitignore` 排除了：

- `/luntib`、`/render_test` —— 编译产物，可重新生成
- `/build/` —— 含 AppImage runtime 缓存（约 1MB，可重新下载）
- `/dist/`、`*.AppImage`、`*.run` —— 安装包走 Releases，不进版本库

入库的 11 MB 主要是 `assets/daily/` 下的 36 张背景 SVG（9MB）和 `docs/` 下的截图。

---

## 七、验证结果

```
编译          零警告，595K
测试          170 项断言全过（67 + 25 + 49 + 9 + 20）
单实例        第二实例 63ms、零输出、进程数恒为 1
D-Bus         :1.1491
主界面        窗口 ID 165675016
升级迁移       节日与挂件位置继承、旧自启动项清理、旧目录保留
check-release 11 项全过
```

---

## 八、遗留问题

### 1. 仓库描述为空

GitHub 上 `description` 还是空的。设置它需要 API token：

```
藏汉双历 · 公历+农历+藏历+节日的 Linux 桌面历法程序 | 纯 C + GTK3，单文件 580KB
```

Topics 同样需要 token：`calendar` `lunar-calendar` `tibetan-calendar` `gtk3`
`linux-desktop` `c` `duktape` `appimage`

### 2. 本机 SSH 配置损坏

`/etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf` 属主是 `nobody:nobody`，
导致所有 `git push/fetch` 都需要 `GIT_SSH_COMMAND` 绕开。

修复需要 root。注意 `/etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf` 只是个
符号链接，属主问题出在它指向的目标文件上：

```bash
# 确认现状
ls -l /etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf
# lrwxrwxrwx 1 nobody nobody ... -> ../../../usr/lib/systemd/ssh_config.d/20-systemd-ssh-proxy.conf

# 改的是目标文件（目前是 nobody:nobody）
sudo chown root:root /usr/lib/systemd/ssh_config.d/20-systemd-ssh-proxy.conf
```


### 3. 一次性的安全事件（已处理）

排查代理时把 `~/.bashrc` 里含明文口令的一行 `grep` 打印到了输出里，
口令因此被记入对话 trace。

处理：

- `~/.bashrc` 里那条别名已由用户删除（口令与代理主机均已无残留）
- `~/.workbuddy/traces/` 下 292 个历史文件（208M）已删除
- 当时活动会话的 trace 仍会重建，需在会话结束后再删一次

**仍建议更换那个代理口令** —— 它曾被明文写入 85 个日志文件，删除文件不等于
数据从磁盘消失。

---

## 附：常用命令

```bash
# 构建与测试
./build.sh                    # 编译，产出 ./luntib
./build.sh test               # 5 套测试
./build.sh render             # 离屏渲染各界面成 PNG

# 打包
./build.sh && ./pack.sh       # 产出 dist/luntib-*.AppImage 与 .run

# 发布后核对
./check-release.sh v1.0.0

# 推送（本机需绕开损坏的 ssh 配置）
GIT_SSH_COMMAND="ssh -F /tmp/ssh_luntib" git push origin main
```
