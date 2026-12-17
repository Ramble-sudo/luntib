#!/usr/bin/env bash
# build-package.sh —— CI 中构建单个原生包的统一入口
#
# 用法: ./pack/ci/build-package.sh <arch|deb|rpm> <desktop|web> <版本号>
# 例:   ./pack/ci/build-package.sh arch desktop 1.2.0
#       ./pack/ci/build-package.sh deb  web     1.2.0
#
# 产物统一放到 dist/ci/，文件名带版本，供上传步骤收集。
# 在各发行版官方容器里运行（见 .github/workflows/build-packages.yml）。
# 注意：Arch 的 makepkg 不允许 root，工作流会以非 root 用户调用本脚本。
set -euo pipefail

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
    git archive HEAD | tar -x -C "$dst"
}

case "$PLATFORM" in
  arch)
    command -v makepkg >/dev/null || die "缺少 makepkg"
    if [ "$COMPONENT" = desktop ]; then
      WDIR="build/arch-desktop-$VER"
      rm -rf "$WDIR" && mkdir -p "$WDIR"
      cp pack/arch/PKGBUILD "$WDIR/PKGBUILD"
      ( cd "$WDIR" && makepkg --skipinteg --noconfirm )
      find "$WDIR" -maxdepth 1 -name 'luntib-*.pkg.tar.*' -exec cp {} "$OUT/" \;
    else
      WDIR="build/arch-web-$VER"
      rm -rf "$WDIR" && mkdir -p "$WDIR"
      cp luntib-web/pack/arch/PKGBUILD "$WDIR/PKGBUILD"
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
    TARBALL="$RPMTOP/SOURCES/luntib-$VER.tar.gz"
    say "下载源码 tarball 到 SOURCES ……"
    curl -fsSL --retry 3 --retry-delay 2 -o "$TARBALL" \
      "https://github.com/Ramble-sudo/luntib/archive/refs/tags/v$VER.tar.gz" \
      || die "源码下载失败"
    if [ "$COMPONENT" = desktop ]; then
      cp pack/rpm/luntib.spec "$RPMTOP/SPECS/"
      rpmbuild --define "_topdir $RPMTOP" -ba "$RPMTOP/SPECS/luntib.spec"
    else
      cp luntib-web/pack/rpm/luntib-web.spec "$RPMTOP/SPECS/"
      rpmbuild --define "_topdir $RPMTOP" -ba "$RPMTOP/SPECS/luntib-web.spec"
    fi
    find "$RPMTOP/RPMS" -name '*.rpm' -exec cp {} "$OUT/" \;
    ;;

  *) die "未知平台: $PLATFORM" ;;
esac

say "完成，$OUT/ 内容:"
ls -lh "$OUT"
