# luntib 原生包打包指南

除 AppImage / .run 之外，`luntib` 与 `luntib-web`（网页版）同时提供三大发行版家族的
**原生安装包**。原生包的好处是：依赖写进包元数据，由包管理器在安装时自动拉取，
并进入应用菜单、支持系统卸载与升级。

## 目录结构

```
luntib/
├── pack/
│   ├── arch/PKGBUILD        Arch / Manjaro
│   ├── debian/              Debian / Ubuntu / Linux Mint
│   ├── rpm/luntib.spec      Fedora / RHEL / openSUSE
│   └── README.md            本文件
luntib-web/
├── pack/
│   ├── luntib-web           启动器（xdg-open 打开 index.html）
│   ├── luntib-web.desktop
│   ├── luntib-web.svg
│   ├── arch/PKGBUILD
│   ├── debian/
│   └── rpm/luntib-web.spec
```

## 依赖如何自动安装

| 平台 | 声明位置 | 用户安装命令 | 依赖来源 |
| --- | --- | --- | --- |
| Arch | PKGBUILD `depends=()` / `optdepends=()` | `yay -S luntib` / `makepkg -si` | pacman 自动装 gtk3 / appindicator / libnotify / duktape / librsvg；xfce4-panel 提供 Panel 插件运行库 |
| Debian | `debian/control` `Depends:` | `sudo apt install ./luntib_1.12.10-1_amd64.deb` | apt 自动装 libgtk-3-0 / libayatana-appindicator3-1 / libnotify4 / libduktape207 / libxfce4panel-2.0-4 / librsvg2-2 |
| Fedora | spec `Requires:` | `sudo dnf install ./luntib-1.12.10-1.fcXX.x86_64.rpm` | dnf 自动装 gtk3 / libayatana-appindicator-gtk3 / libnotify / duktape / xfce4-panel / librsvg2 |
| openSUSE | 同 spec | `sudo zypper install ./luntib-1.12.10-1.x86_64.rpm` | zypper 自动解析 Requires |

网页版依赖更轻：三个平台都只需 `xdg-utils`（提供 `xdg-open`），浏览器由用户自选，
列为 `optdepends` / `Recommends`。

### XFCE Panel 插件随桌面包一起分发

`./build.sh` 检测到 `libxfce4panel-2.0` 时会顺带编译 `build/libluntib-panel.so`；
`./build.sh install-panel PREFIX=...` 负责把它与 `pack/luntib-panel.desktop`
安装到 `$PREFIX/$(pkg-config --variable=libdir libxfce4panel-2.0)/xfce4/panel/plugins/`
和 `$PREFIX/share/xfce4/panel/plugins/`。原生桌面包（Arch/Debian/RPM）已在
打包阶段调用该目标，因此用户安装主程序包后即可在 XFCE 面板「添加新项」里
找到「藏汉双历」滚动插件；AppImage / `.run` 不含系统插件。

## 一、Arch Linux（AUR）

源码包从 GitHub tag 拉取，`embedded_js.h` 已随源码提交，编译期不需要网页版目录。

```bash
# 作为 AUR 包安装（依赖自动装）
yay -S luntib luntib-web

# 或从本地 PKGBUILD 构建（-s 自动装依赖，-i 装到系统）
cd pack/arch && makepkg -si
```

提交 AUR 时需生成 `.SRCINFO`：

```bash
cd pack/arch && makepkg --printsrcinfo > .SRCINFO
```

## 二、Debian / Ubuntu

在 Debian/Ubuntu 上（需 `dpkg-dev debhelper`）：

```bash
cd luntib
dpkg-buildpackage -us -uc -b
# 产物：../luntib_1.12.10-1_amd64.deb
sudo apt install ../luntib_1.12.10-1_amd64.deb   # 依赖自动装
```

网页版同理，在 `luntib-web/` 下执行 `dpkg-buildpackage -us -uc -b`。

## 三、Fedora / RHEL / openSUSE

```bash
# 准备源码包
wget https://github.com/Ramble-sudo/luntib/archive/refs/tags/v1.12.10.tar.gz -O luntib-1.12.10.tar.gz
rpmbuild -ba pack/rpm/luntib.spec --define "_sourcedir $PWD"
# 产物在 ~/rpmbuild/RPMS/
sudo dnf install ~/rpmbuild/RPMS/x86_64/luntib-1.12.10-1.fc*.x86_64.rpm   # 依赖自动装
```

## 四、发布流程（两个包同时发布）

两个包共用**同一个 GitHub tag `v1.12.10`**。tag 的源码树里需同时包含
`luntib/`（桌面版，已在仓库）和 `luntib-web/`（网页版）。因此发布前：

1. 把 `luntib-web/` 纳入 `luntib` 仓库（当前两者是并列目录）：
   ```bash
   cd luntib
   git subtree add --prefix=luntib-web <web-repo-url> main --squash
   ```
   或直接把网页版文件复制进 `luntib/luntib-web/`。
2. 确认 `luntib-web/pack/` 下的打包文件一并提交。
3. 打 tag 并推送：
   ```bash
   git tag -a v1.12.10 -m "v1.12.10" && git push origin v1.12.10
   ```
4. AUR 分别提交 `luntib` / `luntib-web` 两个 PKGBUILD（都指向 v1.12.10）。
5. 原生包构建产物上传到 GitHub Releases，与 AppImage / .run 同页。

## 五、托盘依赖说明（libayatana-appindicator）

`libayatana-appindicator3` 的 C API 已被上游标记为 deprecated，推荐迁移到
`libayatana-appindicator-glib`；但截至 2026 年主流发行版仍只打包旧版，且它实现的
**StatusNotifierItem (SNI) 协议并不过时**——KDE 原生支持，XFCE 需
`xfce4-statusnotifier-plugin`，GNOME 需 AppIndicator 扩展或 `snixembed`。
因此当前继续使用它，装依赖时由包管理器自动带入；托盘不显示是桌面环境缺少 SNI宿主，
不是库过时。见 README「已知限制」。

## 六、GitHub Actions 自动构建与发布

工作流：`.github/workflows/build-packages.yml`。构建入口：
`pack/ci/build-package.sh <arch|deb|rpm|appimage> <desktop|web> <版本>`。

**触发方式**
- 推送 `v*` tag（如 `v1.12.10`）：构建 8 个包（6 个原生包 + AppImage + `.run`）
  并自动上传到该 tag 的 Release。
- 手动 `workflow_dispatch`：只构建、上传为 Actions artifacts（保留 7 天），**不发布**，
  可填 `version`；留空则从 PKGBUILD 读取。用于发版前验证。

**发布前必做清单**（否则网页版 job 会失败）
1. `luntib-web/` 必须已纳入仓库并随 tag 提交（见第四节），工作流有存在性校验。
2. 三套配方里的版本号要与即将推送的 tag 一致（当前均为 `1.12.10`）。
3. 推送 tag 后自动发布；Release 不存在时会自动创建，已存在则覆盖同名附件（`--clobber`）。

**安全设计**（重点，防敏感信息泄露）
- 触发仅限 tag push / 手动，**不使用 `pull_request`**：fork 的 PR 无法触发发布，
  也拿不到任何 secret。
- 权限最小化：全局 `contents: read`，只有 `release` job 提升到 `contents: write`。
- 15 处第三方 action **全部固定到完整 commit SHA**，不用可变 tag，防供应链投毒。
- `actions/checkout` 一律 `persist-credentials: false`：token 不写入 `.git/config`，
  不会被 `git archive` 带进产物。
- 只用 GitHub 自动签发的**短期 `GITHUB_TOKEN`**，经 `env` 传给 `gh`；脚本里不
  `echo`、不写日志、不进产物。不创建任何长期 PAT。
- 外部/手动输入只经 `env` 传入并做 `^[0-9]+\.[0-9]+\.[0-9]+$` 格式校验，
  不拼进 shell 命令正文，杜绝命令注入。
- 源码经 `git archive HEAD` 导出，只含已跟踪文件，天然排除 `.git` 历史、
  本地未跟踪的凭据文件与 CI 脚本本身。
- 同一 ref 串行构建（`concurrency`），避免并发发布互相覆盖。

**产物清单**（8 个，上传到同一 Release）

| 组件 | Arch | Debian/Ubuntu | Fedora/RHEL |
| --- | --- | --- | --- |
| luntib | `luntib-1.12.10-1-x86_64.pkg.tar.zst` | `luntib_1.12.10-1_amd64.deb` | `luntib-1.12.10-1.fc*.x86_64.rpm` |
| luntib-web | `luntib-web-1.12.10-1-any.pkg.tar.zst` | `luntib-web_1.12.10-1_all.deb` | `luntib-web-1.12.10-1.fc*.noarch.rpm` |

另加免安装的桌面版两种格式（由 `pack.sh` 在 Arch 容器中构建）：
`luntib-1.12.10-x86_64.AppImage`、`luntib-1.12.10-x86_64.run`。
