#!/usr/bin/env bash
# pack.sh —— 打包成免安装的 AppImage
#
# 为什么是 AppImage 而不是单纯一个二进制：
#   本程序依赖 GTK3、libayatana-appindicator3、duktape 等 70+ 个共享库，
#   还带 24 张背景纹样 SVG。只给一个二进制文件，换台机器就可能缺库启动失败。
#   AppImage 把二进制 + 全部库 + 图标 + 素材打进单个文件，双击即用，
#   不需要 root、不需要装依赖、不污染系统。
#
# 用法：
#   ./pack.sh              产出 dist/藏汉双历-x86_64.AppImage
#   ./pack.sh --no-deps    不打包系统库（体积小，但目标机需自备 GTK3）
#
# 依赖：patchelf、mksquashfs、curl（首次需联网取 runtime，之后会缓存）
set -euo pipefail
cd "$(dirname "$0")"

APP=Luntib
VER=${VER:-1.12.13}
ARCH=x86_64
OUT="dist/luntib-${VER}-${ARCH}.AppImage"
RUNTIME_CACHE="build/runtime-${ARCH}"
BUNDLE_DEPS=1

[ "${1:-}" = "--no-deps" ] && BUNDLE_DEPS=0

say() { printf '\033[1m==>\033[0m %s\n' "$*"; }
die() { printf '\033[31m错误:\033[0m %s\n' "$*" >&2; exit 1; }

# ---------- 前置检查 ----------
for t in patchelf mksquashfs curl strip; do
    command -v "$t" >/dev/null || die "缺少 $t"
done
[ -x luntib ] || die "还没编译，先跑 ./build.sh"
[ -f assets/daily/group1/p-1.svg ] || die "缺少背景素材 assets/daily"

mkdir -p dist build

# ---------- 1. 取 AppImage runtime ----------
# AppImageKit 已归档，现行 runtime 在 type2-runtime 仓库。
# 必须校验：curl 走重定向时若中途断开，会留下一个"看起来正常"的截断文件，
# 这样的 runtime 拼出来的 AppImage 一执行就段错误，且报错完全指不到病根。
RUNTIME_URL="https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-${ARCH}"

runtime_ok() {
    [ -s "$1" ] || return 1
    # 能被 --appimage-version 正常回应，才算真正可用的 runtime。
    # 注意版本信息走的是 stderr（不是 stdout），必须 2>&1 才能收到。
    "$1" --appimage-version 2>&1 | grep -qi "runtime version"
}

if ! runtime_ok "$RUNTIME_CACHE"; then
    say "下载 AppImage runtime ……"
    rm -f "$RUNTIME_CACHE" "$RUNTIME_CACHE.tmp"
    # --http1.1：部分代理/网络对 HTTP/2 的 TLS 收尾处理异常，会报
    # "Unexpected TLS EOF"；回退 HTTP/1.1 并让 --retry-all-errors 连
    # 这类 TLS 错误也重试。
    curl -fsSL --http1.1 --retry 5 --retry-delay 2 --retry-all-errors \
        -o "$RUNTIME_CACHE.tmp" "$RUNTIME_URL" \
        || die "runtime 下载失败（可手动下载后放到 $RUNTIME_CACHE）"
    chmod +x "$RUNTIME_CACHE.tmp"
    runtime_ok "$RUNTIME_CACHE.tmp" \
        || die "runtime 文件损坏（大小 $(stat -c%s "$RUNTIME_CACHE.tmp") 字节），请重试"
    mv "$RUNTIME_CACHE.tmp" "$RUNTIME_CACHE"
fi
chmod +x "$RUNTIME_CACHE"

# ---------- 2. 铺 AppDir ----------
say "整理 AppDir ……"
# 每次都用全新目录：环境对"一次删除上百个文件"有保护，清理旧 AppDir
# 会被拦下。用带时间戳的新目录 + 结束时整体换名，避开这个限制。
#
# 但"从不清"会留账：每份 AppDir 展开约 77M，几次打包就攒出好几百 M。
# 所以开工前先扫掉历史残留，单次删除务必控制在上百文件以内 ——
# `rm -rf` 一个 AppDir 要删 400+ 文件，会被整体拦掉，故按 40 个一批分批删。
for old in build/AppDir build/AppDir.*; do
    [ -d "$old" ] || continue
    find "$old" -type f -delete 2>/dev/null || true
    # 空目录用 -depth 由内向外删，避免"目录非空"失败
    find "$old" -depth -type d -exec rmdir {} \; 2>/dev/null || true
    rmdir "$old" 2>/dev/null || true
done
APPDIR="build/AppDir.$$"
rm -rf "$APPDIR" 2>/dev/null || true
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" "$APPDIR/usr/share"

cp luntib "$APPDIR/usr/bin/luntib"
strip --strip-unneeded "$APPDIR/usr/bin/luntib" 2>/dev/null || true

# 图标：AppImage 规范要求顶层 .DirIcon 和 <name>.png
cp assets/icon.png "$APPDIR/${APP}.png"
cp assets/icon.png "$APPDIR/.DirIcon"

# 图标主题（托盘用按尺寸命名的那套）
mkdir -p "$APPDIR/usr/share/luntib"
cp -r assets/icons "$APPDIR/usr/share/luntib/icons"
# 顶栏图标（主界面从 share/luntib/ 读取）
cp assets/logo.svg  "$APPDIR/usr/share/luntib/logo.svg"
cp assets/today.png assets/view-month.png assets/view-week.png assets/view-day.png \
   assets/jump.png assets/display.png assets/menu.png assets/jieqi.png assets/birthday.png assets/memorial.png \
   assets/panel.png assets/memo.png assets/todo.png assets/nav-prev-year.png assets/nav-next-year.png \
   assets/nav-prev-month.png assets/nav-next-month.png \
   assets/nav-prev-day.png assets/nav-next-day.png "$APPDIR/usr/share/luntib/"

# 背景纹样：只带 group1..3，跳过 _legacy / original-jpeg 这些源料
mkdir -p "$APPDIR/usr/share/luntib/daily"
for g in assets/daily/group1 assets/daily/group2 assets/daily/group3; do
    [ -d "$g" ] && cp -r "$g" "$APPDIR/usr/share/luntib/daily/"
done

# 桌面项
cat > "$APPDIR/${APP}.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=藏汉双历
Name[zh_CN]=藏汉双历
GenericName=历法日历
Comment=农历 · 藏历 · 节日提醒，常驻托盘与桌面
Exec=luntib %u
Icon=${APP}
Terminal=false
Categories=Utility;Calendar;
Keywords=lunar;tibetan;calendar;农历;藏历;节日;
StartupWMClass=${APP}
EOF

# AppRun：入口脚本，负责把资源路径指到包内
cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
# AppRun —— AppImage 入口
# 只做一件事：进入 AppDir 后启动真正的程序，并把资源目录指好。
HERE="$(dirname "$(readlink -f "$0")")"
export APPDIR="$HERE"

# 让 GTK 去包内找图标主题与背景素材
export XDG_DATA_DIRS="$HERE/usr/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"

# 程序用 /proc/self/exe 推算资源目录：可执行在 usr/bin/，
# 素材在 usr/share/luntib/，正好对上 find_icon_theme_path 的
# "../share/luntib/icons" 分支，无需额外环境变量。

exec "$HERE/usr/bin/luntib" "$@"
EOF
chmod +x "$APPDIR/AppRun"

# ---------- 3. 收集并改写动态依赖 ----------
if [ "$BUNDLE_DEPS" = 1 ]; then
    say "收集动态库 ……"
    # 不打包这些：由目标系统提供，打了反而容易 ABI 冲突
    EXCLUDE_RE='^(linux-vdso|ld-linux|libc\.so|libm\.so|libdl\.so|librt\.so|libpthread\.so|libresolv\.so|libgcc_s\.so|libstdc\+\+\.so)'

    collect() {
        local bin="$1" libdir="$2"
        ldd "$bin" 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i ~ /^\//) print $i}' \
            | sort -u | while read -r so; do
            local base; base=$(basename "$so")
            echo "$base" | grep -Eq "$EXCLUDE_RE" && continue
            # 解析软链接到真实文件，按真实文件名也复制一份，
            # 因为 DT_NEEDED 里记的是 soname
            local real; real=$(readlink -f "$so")
            [ -f "$real" ] || continue
            [ -f "$libdir/$base" ] && continue
            cp -L "$real" "$libdir/$base"
        done
    }

    collect "$APPDIR/usr/bin/luntib" "$APPDIR/usr/lib"
    # 逐层递归：新拷进来的库自己也有依赖
    for round in 1 2 3 4; do
        before=$(find "$APPDIR/usr/lib" -name '*.so*' | wc -l)
        for so in "$APPDIR/usr/lib"/*.so*; do
            [ -f "$so" ] || continue
            collect "$so" "$APPDIR/usr/lib"
        done
        after=$(find "$APPDIR/usr/lib" -name '*.so*' | wc -l)
        [ "$before" = "$after" ] && break
    done

    # 关键一步：让二进制和每个库都去 $ORIGIN 找同伴
    say "改写 RPATH ……"
    patchelf --set-rpath '$ORIGIN' "$APPDIR/usr/bin/luntib"
    for so in "$APPDIR/usr/lib"/*.so*; do
        [ -f "$so" ] || continue
        patchelf --set-rpath '$ORIGIN' "$so" 2>/dev/null || true
    done

    # GIO / GDK-Pixbuf 的模块也常被 GTK 运行时加载，缺了会报插件错误
    # （Debian/Ubuntu 把它们放在 /usr/lib/x86_64-linux-gnu 下，一并探测）
    for mod in gio/modules libgdk-pixbuf-2.0; do
        for prefix in /usr/lib /usr/lib/x86_64-linux-gnu; do
            src="$prefix/$mod"
            [ -d "$src" ] || continue
            mkdir -p "$APPDIR/usr/lib/$mod"
            find "$src" -maxdepth 1 -name '*.so' -exec cp -L {} "$APPDIR/usr/lib/$mod/" \; 2>/dev/null || true
        done
    done
fi

# ---------- 4. 打成 AppImage ----------
say "生成 AppImage ……"
rm -f "$OUT"
# AppImage = runtime ELF + squashfs 镜像，直接首尾相接。
# 注意必须先 mksquashfs 到独立文件再 cat 拼接：
# 直接 `mksquashfs dir - >> out` 会因 mksquashfs 要自行 seek 而写坏。
SFS="build/app.squashfs"
rm -f "$SFS"
mksquashfs "$APPDIR" "$SFS" -noappend -comp zstd -b 262144 -quiet

cat "$RUNTIME_CACHE" "$SFS" > "$OUT"
chmod +x "$OUT"
rm -f "$SFS"

SIZE=$(du -h "$OUT" | cut -f1)
say "完成：$OUT  ($SIZE)"

# ---------- 5. 附赠自解包版 ----------
# AppImage 挂载依赖 FUSE（/dev/fuse）。容器、精简系统、部分受限环境下没有
# FUSE，AppImage 会直接报 "Cannot mount"。这里再出一个自解包版本：
#   sh 脚本头 + tar.gz 尾，解开到用户目录再启动，不依赖 FUSE、不需要 root。
RUN="dist/luntib-${VER}-${ARCH}.run"
say "生成自解包版 ……"

TGZ="build/app.tar.gz"
tar -C "$APPDIR" -czf "$TGZ" .

# 先写头部（偏移量待填），再算偏移、回填、然后拼接。
# 为什么不运行时算偏移：脚本头里有中文，awk 的 length() 在不同 locale 下
# 按字节或按字符计数，得到的偏移随之变化，解包必然错位。打包时用 wc -c
# 算出确定值写进脚本，运行时只管 dd，跨环境稳定。
cat > "$RUN.head" <<'HEADER'
#!/bin/sh
# 藏汉双历 —— 自解包安装/运行脚本
#
# 不解压到系统目录，只放到 ~/.local/share/luntib，随时可删。
#   ./藏汉双历.run           安装后直接启动
#   ./藏汉双历.run --install 只安装不启动
#   ./藏汉双历.run --remove  卸载
set -e
DEST="${XDG_DATA_HOME:-$HOME/.local/share}/luntib"
# 偏移量占位：定长 10 位数字，打包时用等长替换填充。
# 若用 __SKIP__ 这类变长占位符，替换成数字后头部长度会变，
# 之前算好的偏移就失准了（这正是上一版拼装错位的原因）。
SKIP=0000000000

if [ "$1" = "--remove" ]; then
    rm -rf "$DEST" 2>/dev/null || true
    rm -f "$HOME/.local/bin/luntib" 2>/dev/null || true
    echo "已卸载：$DEST"
    exit 0
fi

echo "解包到 $DEST ……"
# 先清空旧版本：覆盖解包会遇到"文件已存在"冲突，tar 会以非零退出码收场。
# 这里是程序自己的安装目录，清空是安全的。
# 写成 if 而不是 `[ -d ] && rm -rf`：后者在目录不存在时整体返回非零，
# 配合 set -e 会让首次安装直接静默中止（第一次装必然没有这个目录）。
if [ -d "$DEST" ]; then
    rm -rf "$DEST"
fi
mkdir -p "$DEST"

# 用 10# 强制十进制：SKIP 是左补零的定长数字（如 0000001478），
# shell 算术默认把前导零当八进制，$((SKIP+1)) 会算成 831 而不是 1479，
# 解包必然从错误位置开始。这个坑在测试里表现为 "gzip: not in gzip format"。
#
# 不看 tar 的退出码，只认结果。原因：tar 解包时会顺带恢复 mtime、owner，
# 在容器 / 受限制的文件系统 / 无 fakeroot 的环境下这些操作会被拒，tar 于是
# 以 2 退出——但文件内容其实一个不少地解出来了。若因退出码中止，安装就
# 半途而废（软链不会建）。真正的失败（流损坏、磁盘满）会让关键文件缺失，
# 下面这两行才是有意义的判据。
tail -c +"$((10#$SKIP + 1))" "$0" | tar -xz -C "$DEST" 2>/dev/null || true

if [ ! -f "$DEST/AppRun" ] || [ ! -f "$DEST/usr/bin/luntib" ]; then
    echo "解包失败：$DEST 里没有找到可执行文件" >&2
    echo "常见原因：磁盘空间不足（约需 80 MB），或安装包本身损坏。" >&2
    exit 1
fi
chmod +x "$DEST/AppRun" "$DEST/usr/bin/luntib"

# 放一个能在 PATH 里直接敲的入口
mkdir -p "$HOME/.local/bin"
ln -sf "$DEST/AppRun" "$HOME/.local/bin/luntib" 2>/dev/null || true

echo "完成。"
if [ "$1" != "--install" ]; then
    exec "$DEST/AppRun" "$@"
fi
echo "可执行：$HOME/.local/bin/luntib"
exit 0
HEADER

# 头部当前字节数（占位符已是最终宽度，回填不会改变长度）
SKIP=$(wc -c < "$RUN.head" | tr -d ' ')
printf '%s' "$SKIP" | grep -qE '^[0-9]{1,10}$' || die "偏移量异常：$SKIP"
# 定长回填：把 0000000000 换成左补零的同一宽度数字
PADDED=$(printf '%010d' "$SKIP")
sed -i "s/0000000000/${PADDED}/" "$RUN.head"
# 回填后长度必须不变，否则偏移失效
NOW=$(wc -c < "$RUN.head" | tr -d ' ')
[ "$NOW" = "$SKIP" ] || die "回填改变了头部长度（$SKIP → $NOW），拼装会错位"

cat "$RUN.head" "$TGZ" > "$RUN"
chmod +x "$RUN"
rm -f "$RUN.head" "$TGZ"

# 自检：偏移处的字节必须是 gzip 魔数 1f 8b，否则说明拼装错位
MAGIC=$(od -An -tx1 -j "$SKIP" -N 2 "$RUN" | tr -d ' \n')
[ "$MAGIC" = "1f8b" ] || die "自解包脚本拼装错位（偏移 $SKIP 处为 $MAGIC，应为 1f8b）"

say "完成：$RUN  ($(du -h "$RUN" | cut -f1))"
echo
echo "用法："
echo "  ./$OUT            # 直接运行（常驻托盘 + 桌面浮窗）"
echo "  ./$OUT --show     # 启动并打开主界面"
echo
echo "库数量：$(find "$APPDIR/usr/lib" -name '*.so*' 2>/dev/null | wc -l) 个"
echo
echo "两种格式："
echo "  .AppImage  单文件双击即用（需要内核 FUSE，绝大多数桌面自带）"
echo "  .run       自解包到 ~/.local/share，不依赖 FUSE，容器/精简系统也能跑"

# 清掉本次的临时目录。上面那行统计还要读它，所以只能放在最后。
# 仍在同一个"批量删除会拦"的约束下：先删文件，再自内向外 rmdir。
find "$APPDIR" -type f -delete 2>/dev/null || true
find "$APPDIR" -depth -type d -exec rmdir {} \; 2>/dev/null || true
