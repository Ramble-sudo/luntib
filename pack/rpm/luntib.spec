Name:           luntib
Version:        1.12.18
Release:        1%{?dist}
Summary:        Lunar & Tibetan calendar with festivals, tray and desktop widget

# 程序以 -O2 编译且不带 -g；Fedora 的 debuginfo/debugsource 后处理会因
# 缺少调试符号生成空的 debugsourcefiles.list 而失败。禁用即可。
%global debug_package %{nil}

License:        MIT
URL:            https://github.com/Ramble-sudo/luntib
Source0:        %{url}/archive/refs/tags/v%{version}.tar.gz

# Requires：dnf/zypper 安装时自动解析并安装这些依赖
BuildRequires:  gcc
BuildRequires:  pkgconf-pkg-config
BuildRequires:  gtk3-devel
BuildRequires:  libayatana-appindicator-gtk3-devel
BuildRequires:  libnotify-devel
BuildRequires:  xfce4-panel-devel
BuildRequires:  duktape-devel
Requires:       gtk3
Requires:       libayatana-appindicator-gtk3
Requires:       libnotify
Requires:       duktape
Requires:       librsvg2
Requires:       hicolor-icon-theme
Recommends:     notification-daemon, xfce4-panel

%description
luntib (藏汉双历) overlays Gregorian, Chinese lunar and Tibetan calendars in
one month grid, with festivals, per-festival reminders, a system-tray icon
and a frameless desktop widget. Written in C with GTK3; the calendar engine
is a JS core embedded via Duktape. Zero network access at runtime.

%prep
%autosetup -n %{name}-%{version}

%build
./build.sh

%install
# build.sh install 支持 PREFIX，装进 buildroot。
PREFIX=%{buildroot}/usr ./build.sh install
PREFIX=%{buildroot}/usr ./build.sh install-panel
# install-panel 按 pkg-config libdir 选目录，归一到 RPM 的 %{_libdir} 便于 %files 精确匹配。
PANEL_SO="$(find %{buildroot}/usr -name libluntib-panel.so -print -quit)"
if [ -n "$PANEL_SO" ] && [ "$PANEL_SO" != "%{buildroot}%{_libdir}/xfce4/panel/plugins/libluntib-panel.so" ]; then
  mkdir -p %{buildroot}%{_libdir}/xfce4/panel/plugins
  mv "$PANEL_SO" %{buildroot}%{_libdir}/xfce4/panel/plugins/libluntib-panel.so
fi
# desktop 文件里的绝对路径改回系统规范路径。
sed -i 's|%{buildroot}/usr/bin/luntib|/usr/bin/luntib|g' \
    %{buildroot}/usr/share/applications/luntib.desktop
# 移除 install 阶段生成的本机缓存（由目标机首次运行时重建）。
rm -f %{buildroot}/usr/share/applications/intent.cache \
      %{buildroot}/usr/share/applications/mimeinfo.cache \
      %{buildroot}/usr/share/icons/hicolor/icon-theme.cache

%check
./build.sh test

%files
%license LICENSE
/usr/bin/luntib
/usr/share/applications/luntib.desktop
%{_libdir}/xfce4/panel/plugins/libluntib-panel.so
/usr/share/xfce4/panel/plugins/luntib-panel.desktop
/usr/share/luntib/
/usr/share/icons/hicolor/*/apps/luntib.png

%changelog
* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.18-1
- 浮窗自动贴合高度按上下吸附侧伸缩（底部挂靠向上、顶部吸附向下、未吸附默认向下不越界）。
- 新增公历节日与假期独立类别（18 条），独立字体颜色与小图标，Panel 新增显示项。

* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.17-1
- 浮窗人工拖拽宽度不再受固定 720 上限，仅受屏幕工作区限制。
- 浮窗自动贴合宽度支持配置最小/最大宽度；贴边时固定吸附侧向另一侧
  扩展/收缩（右边吸附则向左扩展，左边吸附则向右扩展）。
- 面板显示框字体尽量放大（按真实 ink 高度收敛，保证藏文上下元音完整）。

* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.16-1
- 桌面浮窗多个今日节日各带对应类别小图标并逐行显示（与当日详情一致）。
- 节日/节气提醒通知永不自动消失，需点击「确认」或关闭才关闭。

* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.15-1
- 修复开机自启重启后仍启动旧版本：启动时把已启用的自启项 Exec 校正为
  当前可执行文件路径，安装脚本同步更新已有自启项（保留 --show）。

* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.14-1
- 桌面浮窗今日多个节日改为每行一个（与当日详情一致），不再用「·」拼在同一行。

* Thu Dec 31 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.13-1
- 面板提示语显示出处/作品与作者（与正文合并为同一条，不重复）；修复
  todo_oneline 误把《》截断为非法 UTF-8。
- 修复藏文下方元音/下加字显示不全：按真实 ink 上下对称居中，单行也做
  字号收敛。
- 桌面浮窗新增「自动贴合提示语宽度 / 固定宽度」模式，拖拽后保持并重启生效。

* Wed Dec 30 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.12-1
- 修复长提示语提前切换：停留计时起点由「滚动开始」改为「跑马灯全部显示完」
  的时刻（marquee_full_since），未滚完时保持 0，绝不按设置的切换时间提前切走。
- 新增面板显示框需求规格 docs/PANEL_DISPLAY_SPEC.md 与 CODEBUDDY.md 项目约定。

* Wed Dec 30 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.11-1
- 走马灯改为只绘制一份文字：滚到「内容显示全」即停，停留设定的显示时长后
  切换到下一条，彻底消除节日/待办/提示语重复显示两次。

* Wed Dec 30 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.10-1
- 彻底修复 XFCE Panel 显示框走马灯重复显示：周期按实际绘制宽度动态计算并留
  4px 安全余量，面板分配空间小于 box_width 时不再出现首尾两截并排。

* Wed Dec 30 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.9-1
- 修复 XFCE Panel 显示框节日/待办/提示语重复显示两次的问题：改用稳定
  box_len 判定超宽，走马灯周期改为「文字宽度 + 一屏可见宽度」。
- 面板显示框新增「备忘录」显示项（默认不勾选）：显示最近改动的一条备忘录
  名称，配专属便签圆形徽记，文字色沿用提示语类别色。

* Mon Dec 28 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.8-1
- 备忘录对话框新增与待办一致的底部固定「保存」按钮；保留自动防抖保存，
  点「保存」或标题栏回车、正文 Ctrl+Enter 即刻落盘并回显结果。

* Mon Dec 28 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.7-1
- 待办事项新增/便捷界面改进：表单可滚动、保存按钮固定可见并突出显示，
  左侧新增「快速添加」栏（回车即建当日待办），支持 Ctrl+Enter 保存。

* Mon Dec 28 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.6-1
- 浮窗备忘录改为只显示最近改动的备忘录名称，不再拼接正文摘要，避免长内容撑坏布局；
  浮窗配置界面新增显示条数设置（0~20 条，默认 5，0 = 不显示），即时生效。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.5-1
- 面板藏文默认字号与清晰度回调：撤销 v1.12.4 对藏文条目额外缩字号的逻辑，
  藏文与中文保持同一默认字号；藏文 run 加粗以改善小字号发虚；显示框厚度
  少减留白，配合 ink 顶部对齐，元音完整不裁且字形更大更清晰。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.4-1
- 修复面板显示框中藏文字母上方元音（ི ུ ེ ོ 等）错位、分离与顶部裁切：
  藏文字符区间改用 Jomolhari 等标准藏文字体并标记 bo 语言，
  按真实 ink 范围垂直对齐且超行高时单独收敛藏文字号，与主界面/浮窗一致。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.3-1
- 备忘录新增按关键字、创建/修改日期与排序方式搜索，导出支持
  Markdown / JSON / 纯文本 / CSV 并继承当前筛选；修复重启后备忘录
  正文因 JSON 零拷贝解析缺失而变空的问题。
- 桌面浮窗「⇄」交换图标独立置于标题行行首，点击切换待办与备忘录。
- 修复浮窗提示语下方空白与末行裁切：自动贴合高度计入容器子项 padding，
  按真实布局校准并同步提示语折行宽度，预览提示语时即时贴合。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.2-1
- 新增备忘录与待办事项风格一致的顶栏图标；调整顶栏顺序：备忘录在桌面浮窗
  左边、待办管理在备忘录右边、日期跳转在日视图右边。
- 桌面浮窗标题可点击，在待办事项与备忘录两个组件间互斥切换。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.1-1
- 待办详述与备忘录新增共用的 Markdown 编辑工具栏（含快捷键与撤销归组），
  存储与预览格式不变。
- 修复自动轮换日点击背景翻张无效（bg_group 固定到有效组）。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.0-1
- 修复隐藏浮窗/面板挂靠「闪一下」又弹回：面板插件 sync_mode_menu 同步
  radio 菜单项时同时屏蔽两个回调，杜绝 GTK3 radio 联动反向触发模式切换。
- 提示语管理新增按组/整体/类型导出（Markdown/JSON/纯文本）；
  待办新增完成时间手动补录/更正与按创建/完成/期限/类型/状态导出；
  新增支持 Markdown 的灵感备忘录（无提醒、无结束时间，入口见托盘/顶栏/浮窗右键）。
- 主程序与 XFCE Panel 插件统一升级至 1.12.0。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.9-1
- 面板插件版本号可见、可核查，与主程序走 src/version.h 单一真源同步升级：
  libluntib-panel.so 内嵌版本串、右键「关于面板插件 <版本>」显示已加载模块
  路径、属性页标题带版本、desktop 增加 X-Luntib-Version 且安装时同步写入。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.8-1
- 修复自动贴合内容高度仍留空白：natural_height 改用递归测量的
  measure_height_for_width，把宽度下传到会折行的叶子控件，绕开竖向 GtkBox
  WIDTH_FOR_HEIGHT 忽略宽度导致的约 70px 虚高。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.7-1
- 配置窗口与菜单统一命名为「桌面浮窗配置」，清理用户可见的「挂件」旧称。
- 修复定时内容刷新打断超长走马灯：内容未变时保留轮换/滚动进度，刷新挂起到
  跑完一轮；绘制改浮点 fmod 实现真正的亚像素慢速。
- 厘清今日待办事项/待办数量/待办期限三项语义，期限按「标题：期限」成对显示；
  三项各有专属圆形徽记（对勾/清单计数/时钟）。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.6-1
- 统一所有配置对话框字号阶梯（正文/控件 12px、辅助 11px、标题 13px 粗体、
  详情大标题 15px 粗体），修复同一页内字号参差。
- 超长走马灯条目不受固定「显示时长」限制，须完整滚动一轮再切换下一项。
- 走马灯速度下限放宽至 0.1 px/帧（0.1~20，步进 0.1），支持更慢的平滑滚动。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.5-1
- 系统设置新增「每周第一天」（周日/周一/周六），月视图表头与格子、周视图起始日同步重排。
- 面板挂靠属性新增「走马灯速度 (px/帧)」，控制超长信息从右向左滚动速度（1~20，默认 4）。
- 「桌面浮窗 / 面板挂靠」简化为单一真源（显示即桌面浮窗、隐藏即面板挂靠），
  移除顶栏重叠复选框，统一经 widget_set_panel_mode 同步显隐、位置与托盘状态。
- 浮窗右键「隐藏挂件」改名「隐藏浮窗」；系统设置新增开机启动是否显示主界面
  （自启动 Exec 以 --show 区分，默认仅驻留托盘/浮窗）。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.4-1
- 修复真机旧用户级插件遮挡系统新版的问题：逐项小图标、显示框长度、主题、
  右键单选等新功能全部生效；README 补充清理用户级插件残留的升级说明。
- 统一界面命名为「桌面浮窗」与「面板挂靠」，覆盖面板插件、主界面顶栏、
  属性对话框、托盘菜单与文档。
- 修复从面板挂靠切回桌面浮窗回到初始位置：挂靠期间贴靠/收起不覆盖常驻位置。
- 修复 Panel 属性主题与主界面不一致：对话框设置 sdroot 根名匹配同源 CSS；
  逐项小图标开关增加选中高亮与灰显反馈。
- 主界面浮窗方式单选同步托盘与浮窗模式状态，任一入口切回均恢复常驻浮窗。

* Fri Dec 25 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.3-1
- Panel 属性「显示内容与顺序」新增逐项小图标开关（item_icon）；显示框长度
  box_width 下限放宽至 20px 且请求尺寸同步到外层容器，修复设置不起作用。
- 修复提示语「预览」浮窗不显示《作品》/—— 作者（预览回调补传出处与作者）。
- 完善顶栏浮窗/Panel 按钮；隐藏再显示浮窗恢复隐藏前位置；Panel 属性主题
  与主界面一致。

* Fri Dec 25 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.0-1
- Panel 插件改用 xfce4-weather-plugin 独立标签轮换范式：支持 1~3 行、平滑动画/
  整行步进、悬停暂停、tooltip 全量条目与自定义标签顺序；属性对话框重写为
  「显示内容与顺序」「滚动与外观」两页。
- 修复 Panel 右键菜单：补齐 XFCE 标准「属性…」入口，新增「桌面浮窗（常驻桌面）
  / 面板挂靠（自动隐藏）」单选切换与「打开藏汉双历主界面」。
- 提示语作品/出处与作者分两行（作者前「——」），出处/作者行字体可独立设置，
  留空默认黑体。

* Thu Dec 24 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.10.0-1
- 新增原生 XFCE Panel 滚动插件（libluntib-panel.so）：勾选组合显示农历/藏历/
  节日/节气/汉藏佛教节日/提示语/待办等浮窗全部内容，滚动间隔、字号、颜色可配；
  左键可打开主界面或在 Panel 旁弹出浮窗。
- Panel 插件与桌面浮窗互斥：左键设为「在 Panel 旁打开浮窗」时桌面浮窗平时隐藏、
  点开再点收起，始终只有一个浮窗实例；系统设置新增「Panel 插件」配置页，
  与插件右键属性共享 panelview.json。

* Thu Dec 24 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.9.0-1
- 待办复选框随字号自动缩放并可配置；周视图按类别逐行、一行一个节日/待办且
  可点待办标题打开详情；待办管理新增范围/搜索/过滤/批量管理与详情内容复制；
  提示语「语料组」居中、组名左对齐，导入自动识别作品/出处与作者。

* Thu Dec 24 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.8.0-1
- 浮窗临近节日标注「（明天）」，图标类别与主界面一致；浮窗透明度可调，
  待办标题与限期默认同行；提示语四类分组与出处居中、支持顺序重启续播；
  浮窗文字模块可自定义上下次序；顶栏翻页图标改为「深褐尖角 + 1/2/3 个朱红圆点」。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.4-1
- 月视图农历/藏历/节气文字默认字号适度放大，缩小与当日详情正文的默认字号差距；
  顶栏年/月/日翻页改为统一风格 PNG 小图标；提示语导入分隔符改为独立一行 ---；
  显示项图标左边新增「浮窗 / Panel」显示控制图标。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.3-1
- 月视图三行小图标（农历节日/藏历节日/待办）统一左对齐与间距，消除行间错位。
- 新增「当日详情」独立字体与字号设置，仅作用于右侧详情栏与日视图正文。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.2-1
- 修复已完成待办仍显示「已逾期」的问题，统一显示「已完成」并弱化限期文字。
- 月视图节日/节气/待办改为日期下方三行小图标（农历节日行、藏历节日行、待办行），
  不再跟在历法日期后右对齐，避免挤占日期文字。
- 安装后 XFCE 应用菜单图标不刷新时提示重启面板刷新菜单缓存。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.1-1
- 修复「类别管理」页恢复默认/批量提醒/字体与颜色三个按钮无响应。
- 消除当日详情与类别预览重复的菱形小图标；当日详情只列节日名称不显示说明。
- 月视图节日仅显示类别圆形小图标、跟在对应历法日期后右对齐、悬浮显示名称；
  周视图显示小图标+名称；待办在月视图只显示图标。
- 「浮窗（挂件）配置」新增「小图标」显示开关。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.0-1
- 配置体系重构：6 类节日字体/颜色/小图标/提醒/介绍统一到「节日管理 → 类别管理」。
- 「显示与历法」页集中控制历法与 6 类节日显隐、视图/详情栏、公历/农历/藏历字体颜色。
- 新增独立「浮窗（挂件）配置」页，11 个组件样式可独立设置，默认与主界面相同。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.6.1-1
- 统一所有界面/窗口主题色调，周/日视图与浮窗跟随换肤并铺背景纹样。
- 字体与颜色改为 13 类可分别设置，跨视图一致。
- 统一小图标风格（圆形徽记 + 几何符号），颜色随类别文字颜色。
- 设置页新增类别下拉与分类恢复默认。

* Tue Dec 22 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.6.1-1
- 二十四节气并入内置节日管理，可逐项停用并单独配置提醒。
- 自定义节日分为生日/纪念日两类并配小图标；当日详情标题居中放大。
- 内置节日新增汉传佛教每月斋日、汉传佛教节日（含介绍）、藏传佛教殊胜日。
- 节日管理内置页分组与搜索；配置提醒弹窗支持内置规则预览。
- 网页版同步支持以上节日类型与图标。

* Mon Dec 21 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.5.1-1
- 修复长期待办误显示：月历/周历日期 key 未补零导致按字符串比较时落在
  2026-12-21～2026-12-30 区间内，提前（如 12 月 3 日）出现待办。
- 待办按日期查询入口统一归一化日期为 YYYY-MM-DD 再比较。
- 待办增删改后同时刷新主窗口月历 / 周历 / 日视图与右侧详情栏。

* Sun Dec 20 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.5.0-1
- 修复浮窗右键「关闭（退出程序）」在 GtkApplication hold 下无法退出的问题。
- 顶栏图标按钮统一为圆角方形，新增月历 / 日历视图切换、跳转日期、显示项显隐图标。
- 待办在三视图分级显示：月历仅图标，周历图标 + 标题，日历图标 + 标题 + 概要。
- 修复日视图下 ‹ / › 不跳月的问题，统一按月翻动。

* Sun Dec 20 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.4.0-1
- 性能：配置按需加载与懒解析（JSON 切片、提示语/详述惰性解码、统一
  g_stat 的 mtime 检测、刷新链路去重与样式缓存），读取显著加快。
- 顶栏改版：「回到今天」改为最左侧日历图标按钮；移除正中莲花徽标，
  年月标题居中，新增「上一日 / 下一日」按钮（◂ ▸）。
- 月历双击日期打开周历，周历双击日期打开日历。

* Sun Dec 20 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.3.1-1
- 待办事项升级：三类任务（当日 / 长期 / 循环（公历·农历·藏历区间））、
  浮窗期限显示（倒计时或终止日期，精确到天或天+小时）、
  三类任务配色与浮窗信息块逐项显隐（todoview.json）。
- 系统设置新增第 4 页「待办事项显示」。
- 修复待办管理对话框初始打开时类型专属字段显隐错乱、待办测试跨天失效。
- 测试补充背景纹样组断言（test_settings 新增 20 条），共 464 条断言。

* Sat Dec 19 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.3.0-1
- 新增每日待办事项（浮窗显示、昨日未完成提醒、Markdown 详述）。
- 新增自定义节日字体/颜色设置，系统设置改为多 TAB。
- 修复浮窗被同层窗口盖住时闪烁、详情栏节日行 markup 解析失败、
  待办概要二次转义、启动提醒未初始化 libnotify 导致崩溃。

* Fri Dec 18 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.2.1-1
- 7 项 UI/UX 改进：节日窗口可缩放、浮窗防闪烁/边缘吸附、提醒与提示语预览、
  多行提示语逐行左对齐、背景纹样分组与自定义。

* Thu Dec 17 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.2.0-1
- 网页版更名 luntib-web，新增各 Linux 发行版原生包。
- 浮窗置顶守护、可调整大小、提示语文本导入、内置节日提醒与预览。
