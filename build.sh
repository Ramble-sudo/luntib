#!/usr/bin/env bash
# build.sh —— 藏汉双历（农历 + 藏历 + 节日提醒）构建脚本
#
# 依赖（Arch / Manjaro）：
#   sudo pacman -S base-devel gtk3 libayatana-appindicator duktape libnotify
# 依赖（Debian / Ubuntu）：
#   sudo apt install build-essential libgtk-3-dev libayatana-appindicator3-dev duktape-dev libnotify-dev
#
# 用法：
#   ./build.sh           编译主程序 luntib
#   ./build.sh run       编译并直接打开主界面
#   ./build.sh render    离屏渲染四个界面成 PNG（无头环境可用）
#   ./build.sh test      跑全部测试
#   ./build.sh install   安装到 ~/.local（图标 + 桌面项 + 可执行文件）
#   ./build.sh install-panel  安装 XFCE Panel 插件 .so 与 .desktop（需写系统目录）
#   ./build.sh clean     清理产物
set -euo pipefail
cd "$(dirname "$0")"

CC=${CC:-gcc}
OPT=${OPT:--O2}
CFLAGS="-std=gnu11 $OPT -Wall -Wextra -Wno-unused-parameter -Isrc"
# 某些发行版的 cloudproviders pkg-config 会把 /usr/include/cloudproviders 放在
# atk-1.0 之前，导致 <atk/atkobject.h> 先在该目录探测；显式前置 atk 头文件目录。
[ -d /usr/include/atk-1.0 ] && CFLAGS="$CFLAGS -I/usr/include/atk-1.0"
PKGS="gtk+-3.0 ayatana-appindicator3-0.1 libnotify"

# libayatana-appindicator 的 tooltip API 在发行版间不齐：
#   Arch (0.6.1+) 与 Fedora 部分版本有 app_indicator_set_tooltip_full；
#   Debian bookworm (0.5.94) 只有 app_indicator_set_label。
# 头文件探测后定义宏，tray.c 据此选择新 API 或回退到 set_label。
if pkg-config --exists ayatana-appindicator3-0.1 2>/dev/null; then
    # 逐个 -I 目录查找 app-indicator.h（各发行版头文件子目录名不同），
    # 找到且其声明了 set_tooltip_full 才启用新 API。
    for ai_dir in $(pkg-config --cflags-only-I ayatana-appindicator3-0.1 | sed 's/^-I//g'); do
        for cand in "$ai_dir/libayatana-appindicator/app-indicator.h" \
                    "$ai_dir/app-indicator.h"; do
            if [ -f "$cand" ] && grep -q 'app_indicator_set_tooltip_full' "$cand"; then
                CFLAGS="$CFLAGS -DHAVE_TOOLTIP_FULL"
                break 2
            fi
        done
    done
fi
PKGS_UI="gtk+-3.0"
LIBS="-lduktape -lm"

# 全部源码（不含测试）
SRCS_CORE="src/engine.c src/cache.c src/json.c"
SRCS_UI="src/mainwin.c src/festdlg.c src/widget.c src/bg.c src/theme.c src/quotes.c src/quotedlg.c src/feststyle.c src/detailstyle.c src/widgetstyle.c src/iconstyle.c src/jieqi.c src/settingsdlg.c src/widgetdlg.c src/todo.c src/tododlg.c src/todoview.c src/panelview.c src/panelviewdlg.c src/export.c src/memo.c src/memodlg.c src/mditoolbar.c"
SRCS_MAIN="$SRCS_CORE $SRCS_UI src/tray.c"
# XFCE Panel 插件：与常驻程序共享历法引擎、提示语、待办、备忘录与样式模型
SRCS_PANEL="src/panel-plugin.c src/engine.c src/cache.c src/json.c src/quotes.c src/todo.c \
src/memo.c src/feststyle.c src/theme.c src/jieqi.c src/todoview.c src/panelview.c src/panelviewdlg.c \
src/iconstyle.c src/tibfont.c"
PANEL_PKG="libxfce4panel-2.0"

pkg_flags() { pkg-config --cflags --libs "$@" 2>/dev/null || return 1; }

check_deps() {
    for p in $PKGS; do
        pkg-config --exists "$p" || {
            echo "缺少 pkg-config 依赖: $p" >&2
            echo "Debian/Ubuntu: sudo apt install libgtk-3-dev libayatana-appindicator3-dev duktape-dev libnotify-dev" >&2
            echo "Arch/Manjaro : sudo pacman -S gtk3 libayatana-appindicator duktape libnotify" >&2
            exit 1
        }
    done
    # 缺少内嵌头，或仓库内 luntib-web/js、vendor 有文件比它更新时重新生成，
    # 避免改了节日/历法 JS 后忘记重新内嵌、二进制仍跑旧规则。
    if [ ! -f src/embedded_js.h ] || \
       [ -n "$(find luntib-web/js luntib-web/vendor -type f -newer src/embedded_js.h -print -quit 2>/dev/null)" ]; then
        echo "生成 src/embedded_js.h（来自仓库内 luntib-web/）……" >&2
        python3 tools/embed_js.py src/embedded_js.h luntib-web || {
            echo "生成失败：请确认 luntib-web 目录存在" >&2
            exit 1
        }
    fi
}

# 编译主程序（若系统有 libxfce4panel-2.0，顺带编译 XFCE Panel 插件）
do_build() {
    check_deps
    echo "编译 luntib ……"
    $CC $CFLAGS $SRCS_MAIN $(pkg_flags $PKGS) $LIBS -o luntib
    echo "完成：$(ls -lh luntib | awk '{print $5}')  $PWD/luntib"
    do_build_plugin
}

# 编译 XFCE Panel 插件（可选依赖：没有 xfce4-panel 开发库时跳过，不影响主程序）
do_build_plugin() {
    if ! pkg-config --exists "$PANEL_PKG" 2>/dev/null; then
        echo "跳过 XFCE Panel 插件（缺少 $PANEL_PKG；Debian: libxfce4panel-2.4-dev，Arch: xfce4-panel，Fedora: libxfce4panel-devel）"
        return 0
    fi
    mkdir -p build
    echo "编译 luntib-panel.so ……"
    $CC $CFLAGS -fPIC -shared $SRCS_PANEL $(pkg_flags "$PANEL_PKG") $LIBS \
        -o build/libluntib-panel.so
    echo "完成：$(ls -lh build/libluntib-panel.so | awk '{print $5}')  $PWD/build/libluntib-panel.so"
}

# 编译单个测试
# $1 = 输出名  $2 = 测试源码  $3... = 额外依赖源码
build_test() {
    local out="$1"; shift
    local src="$1"; shift
    # X11 头/库供测试校验浮窗 override-redirect；缺 x11 时测试里对应段落会跳过。
    local ui_pkgs="$PKGS_UI"
    if pkg-config --exists x11 2>/dev/null; then ui_pkgs="$PKGS_UI x11"; fi
    $CC $CFLAGS "$src" "$@" $(pkg_flags $ui_pkgs) $LIBS -o "build/$out"
}

case "${1:-build}" in
clean)
    rm -f luntib render_test
    rm -rf build
    echo "已清理"
    ;;
build)
    do_build
    ;;
run)
    do_build
    echo "启动……"
    exec ./luntib --show
    ;;
render)
    # 离屏渲染（无需可见桌面，用于检查 UI 布局）
    check_deps
    mkdir -p build /tmp/lunar-render
    echo "编译渲染工具 ……"
    $CC $CFLAGS $SRCS_CORE $SRCS_UI src/render_test.c \
        $(pkg_flags $PKGS_UI) $LIBS -o render_test
    rm -rf /tmp/lunar-render/cfg
    ./render_test /tmp/lunar-render/cfg /tmp/lunar-render/out
    echo "输出目录：/tmp/lunar-render"
    ;;
test)
    check_deps
    mkdir -p build

    # 历法数据以中国时区（GMT+8）的本地午夜为基准：注入的 JS 用
    # new Date(y,m,d) 按本地午夜重建藏历基准日，UTC 环境下会整体偏移一天。
    # 本程序面向中国用户，测试固定用 Asia/Shanghai 保证结果可复现；
    # 无 zoneinfo 时退回 UTC 并在下方跳过依赖该基准的断言场景。
    if [ -e /usr/share/zoneinfo/Asia/Shanghai ]; then
        export TZ=Asia/Shanghai
    fi

    echo ""
    echo "===== 1. JSON 解析与转义 ====="
    build_test test_json src/test_json.c src/json.c
    ./build/test_json

    echo ""
    echo "===== 2. 历法引擎 ====="
    build_test test_engine src/test_engine.c $SRCS_CORE
    ./build/test_engine

    echo ""
    echo "===== 3. 完整界面接口 ====="
    build_test test_engine_ui src/test_engine_ui.c $SRCS_CORE
    ./build/test_engine_ui

    # GUI 测试需要 X display（gtk_init）。无头环境（CI / 容器）下优先用
    # xvfb-run；若也没有，则跳过并明确提示，避免整个 test 流程误判失败。
    run_gui_test() {
        local bin="$1"; shift
        local wrap=""
        # 插件测试会冒充 org.luntib.Luntib，需在私有 D-Bus 会话中运行，
        # 避免与用户桌面上正在运行的 luntib 争用总线名。
        if [ "$bin" = "test_panel_plugin" ] && command -v dbus-run-session >/dev/null 2>&1; then
            wrap="dbus-run-session --"
        fi
        if [ -n "${DISPLAY:-}" ]; then
            $wrap "./build/$bin" "$@"
        elif command -v xvfb-run >/dev/null 2>&1; then
            $wrap xvfb-run -a "./build/$bin" "$@"
        else
            echo "  (跳过 GUI 测试 $bin：无 DISPLAY 且未安装 xvfb-run)"
            return 0
        fi
    }

    echo ""
    echo "===== 4a. 待办事项数据模型 ====="
    build_test test_todo src/test_todo.c src/todo.c src/json.c
    ./build/test_todo

    echo ""
    echo "===== 4b. 二十四节气独立配置 ====="
    build_test test_jieqi src/test_jieqi.c src/jieqi.c src/json.c
    ./build/test_jieqi

    echo ""
    echo "===== 4c. XFCE Panel 插件显示配置 ====="
    build_test test_panelview src/test_panelview.c src/panelview.c src/json.c
    ./build/test_panelview

    echo ""
    echo "===== 4d. 提示语/待办/备忘录导出与完成时间 ====="
    build_test test_export src/test_export.c src/quotes.c src/todo.c src/memo.c src/json.c
    ./build/test_export

    echo ""
    echo "===== 4e. Markdown 编辑工具栏 ====="
    build_test test_mditoolbar src/test_mditoolbar.c src/mditoolbar.c
    run_gui_test test_mditoolbar

    echo ""
    echo "===== 4. 挂件行为 ====="
    build_test test_widget src/test_widget.c $SRCS_CORE src/widget.c src/quotes.c src/quotedlg.c src/theme.c src/feststyle.c src/widgetstyle.c src/iconstyle.c src/jieqi.c src/todo.c src/tododlg.c src/todoview.c src/panelview.c src/export.c src/memo.c src/memodlg.c src/mditoolbar.c
    run_gui_test test_widget

    echo ""
    echo "===== 5. 节日管理流程 ====="
    build_test test_festdlg src/test_festdlg.c $SRCS_CORE $SRCS_UI
    run_gui_test test_festdlg

    echo ""
    echo "===== 6. 多 TAB 系统设置 ====="
    build_test test_settings src/test_settings.c $SRCS_CORE $SRCS_UI
    run_gui_test test_settings

    echo ""
    echo "===== 7. 每日待办事项 ====="
    build_test test_tododlg src/test_tododlg.c $SRCS_CORE $SRCS_UI
    run_gui_test test_tododlg

    echo ""
    echo "===== 8. 备忘录对话框 ====="
    build_test test_memodlg src/test_memodlg.c $SRCS_CORE $SRCS_UI
    run_gui_test test_memodlg

    echo ""
    echo "===== 4f. 面板藏文上方元音字体与 ink 对齐 ====="
    build_test test_tibfont src/test_tibfont.c src/tibfont.c
    run_gui_test test_tibfont

    if pkg-config --exists "$PANEL_PKG" 2>/dev/null; then
        echo ""
        echo "===== 7. XFCE Panel 插件加载与内容 ====="
        do_build_plugin   # 总是重编插件，避免源码变化后测试复用旧 .so 导致 ABI 不一致
        $CC $CFLAGS -rdynamic src/test_panel_plugin.c src/panelview.c src/json.c \
            $(pkg_flags "$PANEL_PKG") $LIBS -ldl -o build/test_panel_plugin
        run_gui_test test_panel_plugin build/libluntib-panel.so
    fi

    echo ""
    echo "全部测试完成。"
    ;;
install)
    [ -x luntib ] || { echo "请先运行 ./build.sh" >&2; exit 1; }
    PREFIX="${PREFIX:-$HOME/.local}"
    # 清掉改名前装的那套（lunar-tray）。不删的话，应用菜单里会出现两个
    # 「藏汉双历」，其中旧的那个指向已不存在的二进制，点了没反应。
    # 只清理确认属于旧版的路径，其余一概不碰。
    rm -f "$PREFIX/bin/tray" \
          "$PREFIX/share/applications/lunar-tray.desktop" \
          "$PREFIX/share/icons/hicolor/22x22/apps/lunar-tray.png" \
          "$PREFIX/share/icons/hicolor/32x32/apps/lunar-tray.png" \
          "$PREFIX/share/icons/hicolor/48x48/apps/lunar-tray.png" 2>/dev/null || true
    rm -rf "$PREFIX/share/lunar-tray" 2>/dev/null || true
    install -d "$PREFIX/bin" "$PREFIX/share/luntib/icons" \
               "$PREFIX/share/applications" \
               "$PREFIX/share/icons/hicolor/22x22/apps" \
               "$PREFIX/share/icons/hicolor/32x32/apps" \
               "$PREFIX/share/icons/hicolor/48x48/apps"
    install -m755 luntib "$PREFIX/bin/luntib"
    cp -r assets/icons/. "$PREFIX/share/luntib/icons/"
    # 每日轮换背景纹样（24 张 SVG，约 9MB）：安装后主界面才有花纹底
    if [ -d assets/daily ]; then
        install -d "$PREFIX/share/luntib/daily"
        cp -r assets/daily/group* "$PREFIX/share/luntib/daily/" 2>/dev/null || true
    fi
    install -m644 assets/icon22.png "$PREFIX/share/icons/hicolor/22x22/apps/luntib.png"
    install -m644 assets/icon32.png "$PREFIX/share/icons/hicolor/32x32/apps/luntib.png"
    install -m644 assets/icon.png   "$PREFIX/share/icons/hicolor/48x48/apps/luntib.png"
    install -m644 assets/logo.svg   "$PREFIX/share/luntib/logo.svg"
    install -m644 assets/today.png  "$PREFIX/share/luntib/today.png"
    install -m644 assets/view-month.png assets/view-week.png assets/view-day.png \
                 assets/jump.png assets/display.png assets/menu.png assets/jieqi.png \
                 assets/birthday.png assets/memorial.png assets/panel.png \
                 assets/memo.png assets/todo.png \
                 assets/nav-prev-year.png assets/nav-next-year.png \
                 assets/nav-prev-month.png assets/nav-next-month.png \
                 assets/nav-prev-day.png assets/nav-next-day.png \
                 "$PREFIX/share/luntib/"
    install -m644 pack/luntib.desktop "$PREFIX/share/applications/luntib.desktop"
    sed -i "s|@BIN@|$PREFIX/bin/luntib|g" "$PREFIX/share/applications/luntib.desktop"
    # 已开启开机自启时，把自启项 Exec 指向刚安装的新版本（保留 --show），
    # 否则旧版本写入的旧路径会在重启后继续拉起旧程序。
    if [ -f "$HOME/.config/autostart/luntib.desktop" ]; then
        auto="$HOME/.config/autostart/luntib.desktop"
        suf=""
        if grep -q '^Exec=.*--show' "$auto" 2>/dev/null; then suf=" --show"; fi
        sed -i "s|^Exec=.*|Exec=$PREFIX/bin/luntib${suf}|" "$auto"
        echo "  已更新开机自启路径：$auto"
    fi
    command -v update-desktop-database >/dev/null && \
        update-desktop-database "$PREFIX/share/applications" 2>/dev/null || true
    command -v gtk-update-icon-cache >/dev/null && \
        gtk-update-icon-cache -f -t "$PREFIX/share/icons/hicolor" 2>/dev/null || true
    echo "已安装到 $PREFIX"
    echo "  可执行：$PREFIX/bin/luntib"
    echo "  桌面项：$PREFIX/share/applications/luntib.desktop"
    echo "  开机自启可从挂件右键菜单勾选。"
    # XFCE 的应用菜单插件会缓存菜单与图标数据；覆盖安装新版后若菜单图标
    # 未刷新，重启面板即可（仅提示，不替用户重启桌面，避免打断当前会话）。
    if [ "$PREFIX" = "$HOME/.local" ] && \
       [ -n "${XDG_CURRENT_DESKTOP:-}" ] && \
       [[ "$XDG_CURRENT_DESKTOP" == *XFCE* ]] && \
       command -v xfce4-panel >/dev/null 2>&1; then
        echo "  提示：若应用菜单图标未更新，可执行 xfce4-panel --restart 刷新菜单缓存。"
    fi
    ;;
install-panel)
    [ -f build/libluntib-panel.so ] || do_build_plugin
    [ -f build/libluntib-panel.so ] || { echo "Panel 插件编译失败或缺少依赖" >&2; exit 1; }
    PREFIX="${PREFIX:-/usr}"
    LIBDIR="$(pkg-config --variable=libdir "$PANEL_PKG" 2>/dev/null || echo /usr/lib)"
    # LIBDIR 通常为 /usr/lib 或 /usr/lib64（Debian 为 /usr/lib/<triplet>）；
    # PREFIX 在打包场景已是 "$pkgdir/usr"，故去掉 LIBDIR 的 /usr 前缀再拼接，
    # 避免出现 .../usr/usr/lib 重复目录。
    RELLIB="${LIBDIR#/usr}"
    PANEL_DIR="$PREFIX/${RELLIB#/}/xfce4/panel/plugins"
    DESK_DIR="$PREFIX/share/xfce4/panel/plugins"
    install -d "$PANEL_DIR" "$DESK_DIR"
    install -m755 build/libluntib-panel.so "$PANEL_DIR/libluntib-panel.so"
    # 版本号以 src/version.h 单一真源为准，安装时同步写进 desktop，
    # 避免出现「主程序新版 + 面板旧描述」的不一致。
    PLUGIN_VER="$(sed -n 's/^#define LUNTIB_VERSION "\([^"]*\)"/\1/p' src/version.h)"
    sed "s/^X-Luntib-Version=.*/X-Luntib-Version=${PLUGIN_VER}/" \
        pack/luntib-panel.desktop > "$DESK_DIR/luntib-panel.desktop"
    echo "已安装 XFCE Panel 插件（版本 ${PLUGIN_VER}）："
    echo "  模块：$PANEL_DIR/libluntib-panel.so"
    echo "  描述：$DESK_DIR/luntib-panel.desktop"
    echo "  面板右键 → 添加新项 → 藏汉双历；或执行 xfce4-panel --add luntib-panel"
    echo "  若列表未刷新，执行 xfce4-panel --restart"
    ;;
*)
    echo "用法: $0 [build|run|render|test|install|install-panel|clean]" >&2
    exit 2
    ;;
esac
