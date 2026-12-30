#!/usr/bin/env bash
# build-package.sh —— CI 中构建单个原生包的统一入口
#
# 用法: ./pack/ci/build-package.sh <arch|deb|rpm|appimage> <desktop|web> <版本号>
# 例:   ./pack/ci/build-package.sh arch desktop 1.12.9
#       ./pack/ci/build-package.sh deb  web     1.12.9
#       ./pack/ci/build-package.sh appimage desktop 1.12.9
#
# 产物统一放到 dist/ci/，文件名带版本，供上传步骤收集。
# 在各发行版官方容器里运行（见 .github/workflows/build-packages.yml）。
# 注意：Arch 的 makepkg 不允许 root，工作流会以非 root 用户调用本脚本。
set -euo pipefail

# 失败时把日志尾部写进 GitHub check-run annotation，便于无登录地诊断 CI 故障。
BUILD_LOG="${TMPDIR:-/tmp}/luntib-ci-build.log"
: > "$BUILD_LOG"
exec > >(tee -a "$BUILD_LOG") 2>&1
on_exit() {
  local rc=$?
  if [ "$rc" -ne 0 ]; then
    # 优先挑出错误行（rpm/deb/build 的错误往往淹没在长日志里），
    # 再附上日志尾部，便于无登录地诊断。分多条 annotation，避免被截断。
    grep -iE 'error:|error |failed|unpackaged|no such file|not found|command not found|Permission denied|check-files' \
      "$BUILD_LOG" 2>/dev/null | tail -n 8 \
      | while IFS= read -r line; do
          printf '::error::%s\n' "$(printf '%s' "$line" | tr '\n' ' ' | cut -c1-300)"
        done
    printf '::error::构建失败 rc=%s，日志尾部 :: ' "$rc"
    tail -n 25 "$BUILD_LOG" | tr '\n' ' ' | cut -c1-700
    printf '\n'
  fi
}
trap on_exit EXIT

PLATFORM="${1:-}"
COMPONENT="${2:-}"
VER="${3:-}"

die() { printf '错误: %s\n' "$*" >&2; exit 1; }
say() { printf '\033[1m==>\033[0m %s\n' "$*"; }

[ -n "$PLATFORM" ] || die "缺少平台参数 arch|deb|rpm"
[ -n "$COMPONENT" ] || die "缺少组件参数 desktop|web"
[ -n "$VER" ] || die "缺少版本号参数"
[[ "$VER" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "版本号格式应为 x.y.z: $VER"

cd "$(dirname "$0")/../.."   # 仓库根（luntib/）
OUT="$PWD/dist/ci"
mkdir -p "$OUT"

# 干净源码：git archive 只导出已跟踪文件，天然不含 .git 及任何本地敏感文件。
export_src() {
    local dst="$1"
    mkdir -p "$dst"
    # 优先用 git archive 只导出已跟踪文件（排除 .git 与本地敏感文件）。
    # 容器内 checkout 的属主可能与运行用户不同，故加 safe.directory。
    # 若容器缺少 git 元数据导致 archive 不可用，回退到复制工作区并显式
    # 排除 .git 与常见敏感文件——CI 的 checkout 源自受控仓库，同样干净。
    if git -c safe.directory='*' archive HEAD 2>/dev/null | tar -x -C "$dst" 2>/dev/null; then
        return 0
    fi
    say "git archive 不可用，回退到复制工作区源码"
    rm -rf "$dst" && mkdir -p "$dst"
    tar -cf - --exclude=.git --exclude=dist --exclude=build \
        --exclude='*.jsonl' --exclude='*.key' --exclude='.env' . \
        | tar -x -C "$dst"
}

# 优先从当前 checkout 用 git archive 生成源码 tarball：CI 检出的就是该 tag，
# 内容与 GitHub tag tarball 一致，且绕开 codeload 偶发 502 / 限流；
# 仅当 HEAD 版本与目标版本不一致（例如网页版回退旧版）才联网下载。
prepare_tarball() {
    local ver="$1" out="$2" head_ver
    head_ver="$(grep -m1 '^pkgver=' pack/arch/PKGBUILD 2>/dev/null | cut -d= -f2)"
    # 桌面版：HEAD pkgver 与构建版本一致；网页版：CI 检出的 tag 已含最新
    # luntib-web/，可直接按网页版期望的 luntib-$ver/ 前缀归档。
    local local_ok=0
    { [ "$head_ver" = "$ver" ] || [ "$COMPONENT" = web -a -f luntib-web/index.html ]; } \
        && local_ok=1
    if [ "$local_ok" = 1 ] &&
       git -c safe.directory='*' archive --format=tar.gz \
           --prefix="luntib-$ver/" HEAD -o "$out" 2>/dev/null && [ -s "$out" ]; then
        say "已从当前源码生成 $out（免下载）"
        return 0
    fi
    say "下载 tag tarball ……"
    if curl --http1.1 -fsSL --retry 6 --retry-delay 3 --retry-all-errors \
      -o "$out" "https://github.com/Ramble-sudo/luntib/archive/refs/tags/v$ver.tar.gz" \
      && [ -s "$out" ]; then
        return 0
    fi
    # codeload 偶发 502/超时时回退到当前 checkout 的干净源码打包，
    # 保证 rpmbuild/makepkg 的 Source0 始终存在且不含 .git 与本地敏感文件。
    say "tag tarball 下载失败，回退到当前 checkout 生成 $out"
    local wdir
    wdir="$(mktemp -d)"
    export_src "$wdir"
    rm -f "$out"
    tar -czf "$out" -C "$wdir" --transform "s,^\.,luntib-$ver," .
    rm -rf "$wdir"
    [ -s "$out" ] || die "源码 tarball 生成失败"
}

case "$PLATFORM" in
  arch)
    command -v makepkg >/dev/null || die "缺少 makepkg"
    # 文件名两个 PKGBUILD 都统一用 v$VER.tar.gz（与 RPM 一致）。
    ARCH_TARBALL="$PWD/v$VER.tar.gz"
    if [ ! -f "$ARCH_TARBALL" ]; then
      prepare_tarball "$VER" "$ARCH_TARBALL"
    fi
    if [ "$COMPONENT" = desktop ]; then
      WDIR="build/arch-desktop-$VER"
      rm -rf "$WDIR" && mkdir -p "$WDIR"
      cp pack/arch/PKGBUILD "$WDIR/PKGBUILD"
      cp "$ARCH_TARBALL" "$WDIR/v$VER.tar.gz"
      # 把 source 改成本地文件，去掉 URL 下载语义。
      sed -i "s#^source=.*#source=(\"v\$pkgver.tar.gz\")#" "$WDIR/PKGBUILD"
      ( cd "$WDIR" && makepkg --skipinteg --noconfirm )
      find "$WDIR" -maxdepth 1 -name 'luntib-*.pkg.tar.*' -exec cp {} "$OUT/" \;
    else
      WDIR="build/arch-web-$VER"
      rm -rf "$WDIR" && mkdir -p "$WDIR"
      cp luntib-web/pack/arch/PKGBUILD "$WDIR/PKGBUILD"
      cp "$ARCH_TARBALL" "$WDIR/v$VER.tar.gz"
      sed -i "s#^source=.*#source=(\"v\$pkgver.tar.gz\")#" "$WDIR/PKGBUILD"
      ( cd "$WDIR" && makepkg --skipinteg --noconfirm )
      find "$WDIR" -maxdepth 1 -name 'luntib-web-*.pkg.tar.*' -exec cp {} "$OUT/" \;
    fi
    ;;

  deb)
    command -v dpkg-buildpackage >/dev/null || die "缺少 dpkg-buildpackage"
    WDIR="build/deb-$COMPONENT-$VER"
    rm -rf "$WDIR" && mkdir -p "$WDIR"
    if [ "$COMPONENT" = desktop ]; then
      export_src "$WDIR"
      cp -r pack/debian "$WDIR/debian"
      ( cd "$WDIR" && dpkg-buildpackage -us -uc -b )
      find "$(dirname "$WDIR")" -maxdepth 1 -name 'luntib_*[0-9]*.deb' \
        ! -name '*web*' -exec cp {} "$OUT/" \;
    else
      # 网页版：仓库根下的 luntib-web/ 作为源码根
      export_src "$WDIR"
      mkdir -p "$WDIR/web-src"
      cp -r "$WDIR/luntib-web/." "$WDIR/web-src/"
      cp -r "$WDIR/web-src/pack/debian" "$WDIR/web-src/debian"
      ( cd "$WDIR/web-src" && dpkg-buildpackage -us -uc -b )
      find "$WDIR" -maxdepth 1 -name 'luntib-web_*.deb' -exec cp {} "$OUT/" \;
    fi
    ;;

  rpm)
    command -v rpmbuild >/dev/null || die "缺少 rpmbuild"
    RPMTOP="$PWD/build/rpmtop-$COMPONENT"
    rm -rf "$RPMTOP" && mkdir -p "$RPMTOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}
    # 文件名必须与 spec 的 Source0 URL basename 一致（v$VER.tar.gz），
    # 否则 rpmbuild 找不到 Source0 会自行联网重下，CI 容器内易失败。
    TARBALL="$RPMTOP/SOURCES/v$VER.tar.gz"
    say "准备源码 tarball 到 SOURCES ……"
    prepare_tarball "$VER" "$TARBALL"
    if [ "$COMPONENT" = desktop ]; then
      cp pack/rpm/luntib.spec "$RPMTOP/SPECS/"
      rpmbuild --define "_topdir $RPMTOP" -ba "$RPMTOP/SPECS/luntib.spec"
    else
      cp luntib-web/pack/rpm/luntib-web.spec "$RPMTOP/SPECS/"
      rpmbuild --define "_topdir $RPMTOP" -ba "$RPMTOP/SPECS/luntib-web.spec"
    fi
    find "$RPMTOP/RPMS" -name '*.rpm' -exec cp {} "$OUT/" \;
    ;;

  appimage)
    [ "$COMPONENT" = desktop ] || die "AppImage 仅支持 desktop 组件"
    for t in patchelf mksquashfs curl strip; do
      command -v "$t" >/dev/null || die "缺少 $t"
    done
    say "编译桌面版 ……"
    ./build.sh build
    say "打包 AppImage 与 .run ……"
    # pack.sh 读 VER 环境变量决定产物名，输出到 dist/ 根目录
    VER="$VER" ./pack.sh
    cp "dist/luntib-$VER-x86_64.AppImage" "dist/luntib-$VER-x86_64.run" "$OUT/"
    ;;

  *) die "未知平台: $PLATFORM" ;;
esac

say "完成，$OUT/ 内容:"
ls -lh "$OUT"
