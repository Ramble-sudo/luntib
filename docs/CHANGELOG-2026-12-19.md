# 2026-12-19 v1.3.1 待办事项升级：三类任务 + 自定义显示

## 需求
用户要求待办至少分三类，浮窗显示期限，类型颜色可自定义，浮窗信息可逐项隐藏。

## 三类任务（todo.c/.h）
- **当日任务**（`type=daily`）：`date` 当天、`due`（默认 17:30）前完成。
- **长期任务**（`type=longterm`）：`date` 起到 `due_date` 止、`due`（默认 00:00）前完成。
- **循环任务**（`type=recurring`）：每年 `cal` 历法（公历/农历/藏历）的 `from`～`to`
  月日区间（"MM-DD"）内显示；支持跨年区间（起 > 止），无倒计时。
- JSON 兼容旧数据：缺 `type` 的条目按当日任务、默认 17:30 读取；
  新增 `todo_add_full` / `todo_update_full` 与旧接口并存。
- `engine_cal_json(e, ymd)` 取指定日三历月日数字（供循环任务匹配农历/藏历）。
- `todo_deadline_text()` 生成期限文字：倒计时/终止日期 × 精确到天/天+小时；
  循环任务固定显示「每年 X月X日～X月X日（历法）」。
- `todo_list_for_date_full()` 统一筛选三类任务。

## 显示配置（todoview.c/.h，新增 `~/.config/luntib/todoview.json`）
- 三类任务颜色（`#RRGGBB`，留空 = 沿用类型语义色）
- `deadline_mode`：0=倒计时 1=终止日期；`precision`：0=天 1=天+小时
- 9 个浮窗信息块开关：公历/农历/藏历/节日/提示语/待办/计数/期限/分隔线
- 与 feststyle 同款 mtime 重载，任一处修改即时生效；「恢复默认显示」。

## 界面
- 待办管理对话框：新增「任务类型」下拉，按类型显示截止时刻 / 终止日 /
  历法+区间字段；清单行显示「类型 · 期限」小字并按类型着色；
  详情弹窗元信息显示类型与起止/区间。
- 浮窗：每类任务列出标题 + 期限行，按配置着色/隐藏；未自定义颜色时
  当日=墨色、长期=蓝色、循环=紫色；悬停 tooltip 含概要与期限。
- 系统设置新增第 4 页「待办事项显示」：三类颜色、期限样式、9 个显示开关。

## 验证
- `./build.sh build` 零警告。
- 全量 `./build.sh test` 8 套全过（**464 条断言**；`test_todo` 新增三类任务/历法区间/
  跨年/期限文字 17 条；`test_tododlg` 新增表单切换/三类筛选/配置读写/设置 TAB；
  `test_settings` 新增 `[6]` 背景纹样组段 20 条断言：默认自动轮换、`set_bg_group`
  组号夹取与换组恢复轮换、`bg_step` 组内翻张、`bg_custom` 校验（不存在/非图片被拒、
  合法图片写盘并回读 `view.json` 的 `bggroup`/`bgpick`/`bgcustom`）、选内置组退出自定义、
  空路径清除自定义、恢复默认背景设置）。
- 真机验证（`DISPLAY=:0.0`，独立 D-Bus 会话 + 隔离 `XDG_CONFIG_HOME`，避免与
  已安装的 v1.3.0 实例冲突）：
  - 浮窗三类任务按自定义颜色（红/蓝/紫）渲染，期限行分别显示
    「今天 17:30 截止」「剩 10 天」「每年 12月1日～12月31…」；
  - 管理对话框三种类型切换联动：当日=截止时刻、长期=截止时刻+终止日、
    循环=历法下拉+起止月日，循环时日期框置灰；
  - 系统设置第 4 页 4 个 TAB、9 个显示开关与「恢复默认显示」齐备；
  - 取消「农历」勾选后浮窗农历行立即消失；切「天+小时」后期限变为
    「剩 11 小时」「剩 10 天 17 小时」；切「终止日期」后变为
    「截止 2026-12-20 17:30」「截止 2026-12-31 00:00」。
- 修复：
  - `todoview_new` 首次写文件漏填默认值（导致所有 show=0）；
  - `test_widget` 尺寸基线随浮窗新增期限行上调（267px 自然高度）；
  - `tododlg_present()` 里 `gtk_widget_show_all()` 覆盖了类型字段显隐，
    导致初始打开时三类专属字段全部可见 —— 改为 show_all 之后再
    `sync_form_type()`，并在 create 末尾同步一次；
  - `test_todo.c` 三类任务测试用 `todo_add_full` 默认日期（=今天）却硬编码
    断言 2026-12-19，跨天后失败 —— 改为显式传入 2026-12-19。
- 启动时的 `GLib-CRITICAL ... g_markup_parse_context_end_parse` 为既有现象
  （已安装的 v1.3.0 同样报，且多一条 Gdk-CRITICAL），非本次改动引入。

## 发布
- 版本号统一升至 1.3.1（三套桌面与网页版配方 / README / 关于对话框 / 各 changelog / pack.sh）。
- 以 `Ramble-sudo <Ramble-sudo@users.noreply.github.com>` 署名提交并打 annotated tag `v1.3.1`，
  推送 tag 触发 GitHub Actions 自动构建原生包并发布 Release。
- 补回 AppImage 与 `.run` 两种免安装格式：
  - 工作流新增 `build-desktop-appimage` job（Arch 容器中 `build.sh build` + `pack.sh`），
    `release` job 的 `needs` 加入它，确认后上传到同一 Release；
  - `pack/ci/build-package.sh` 新增 `appimage` 平台分支；
  - `pack.sh` 收集 GIO/gdk-pixbuf 模块时同时探测 `/usr/lib/x86_64-linux-gnu`（兼容 Debian 系）；
  - README 安装章节的 AppImage / `.run` 文件名与直链从 1.1.3 更新到 1.3.1。
- 本地验证：`VER=1.3.1 ./pack.sh` 产出 `dist/luntib-1.3.1-x86_64.AppImage`（28M）与
  `dist/luntib-1.3.1-x86_64.run`（31M，76 个共享库），`.run --install` 解包正常。
- 提交前已做安全审计：无凭据/密钥/本机路径/内网地址混入，新增文件仅源码与变更文档。
