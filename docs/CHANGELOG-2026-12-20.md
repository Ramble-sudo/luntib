# 2026-12-20 v1.4.0 性能与顶栏改版

## 需求
1. 配置读取优化：用户问「配置信息、提示语、待办事项、提醒太多是否需要 SQLite」，
   评估后维持 JSON 文本方案，按「按需加载 + 懒解析」优化读取速度。
2. 顶栏三项 UI 改动：
   - 「回到今天」移到最左，用图标代替文字；
   - 去掉正中莲花徽标，年月标题严格居中，左右加「上一日 / 下一日」按钮，
     风格与上一月/下一月、上一年/下一年一致；
   - 月历双击日期打开周历，周历双击日期打开日历。

## 性能：按需加载 + 懒解析
### JSON 解析器（json.c/.h）
- 新增 `json_parse_ref()`：字符串节点只记源文本切片、不复制；`json_str_raw()` /
  `json_unescape()` 提供按需解码；`json_str_value` 惰性解码并缓存。
- 数组/对象改容量倍增扩容，无转义字符串一次 memcpy；`json_escape` 单遍统计按需分配。

### 提示语（quotes.c）
- 条目改为 `QItem { raw, rawlen, text }`，首次读取/被选中才解码并缓存。
- `quotes_new` 延迟到首次访问才读文件；`quotes_pick` 不再摊平数组，按全局下标定位。

### 待办（todo.c/.h）
- `TodoItem` 加 `detail_raw/detail_rawlen`，载入只记切片，`todo_get` / `todo_find_ptr`
  返回前才解码（对外 detail 恒非 NULL，现有调用方无需改动）。
- 保存时未改动的 detail 直接复用原文切片，省去「解码 → 再转义」往返。
- `todo_new` 同样延迟载入。

### mtime 与刷新链路
- 新增 `src/filemtime.h`，用 `g_stat` 统一替代各模块各自的 GFile 查询。
- widget/mainwin/tododlg 去掉重复 mtime 查询，样式加缓存比对跳过未变的 CSS 重建。

### 基准（合成数据：quotes 2.5 MB、todos 432 KB）
| 场景 | 优化前 | 优化后 |
|---|---|---|
| quotes_new（整份载入） | 18.38 ms | 0.002 ms（不读文件） |
| quotes_pick | 0.152 ms | 0.006 ms |
| todo_new（整份载入） | 3.26 ms | 0.22 ms |
| 待办变更+落盘 | 2.27 ms | 1.65 ms |

## 顶栏与双击下钻
- 新增 `assets/today.png`（用 Cairo 生成的 48×48 填充式日历图标，中间红色今日圆点）。
  用 PNG 而非 SVG：本机 gdk-pixbuf 无 SVG loader，SVG 会回退成文字；PNG 在任何环境都能渲染。
- 顶栏最左按钮改用该图标（18px），去掉「回到今天」文字；tooltip 仍为「回到今天（T）」。
- 移除正中莲花徽标；用 GtkOverlay 把导航组 `« ‹ ◂ [年月] ▸ › »` 绝对居中。
  `◂ ▸` 为新增「上一日 / 下一日」（`navigate_day` 始终按天移动，
  区别于 ‹› 按视图单位、«» 按年）。theme.c 加 `button#navday` / `button#todaybtn` 样式。
- 月历格子/周卡片加 `button-press-event` 处理 `GDK_2BUTTON_PRESS`（`on_day_double_press`），
  先同步选中日再 `mainwin_set_mode`；单击选中逻辑不变。
- 打包：`build.sh install` 与 `pack.sh` 均加入 today.png（rpm/arch 走整目录收录自动带上）。

## 验证
- `./build.sh build` 零警告；`./build.sh test` 8 套 464 条断言全过（EXIT=0）。
- 离屏渲染截图确认顶栏布局、图标显示、莲花移除；专项 GUI 测试确认双击 月→周→日 三级切换。

## 发布
- 版本号统一升至 1.4.0（三套桌面与网页版配方 / README / 关于对话框 / 各 changelog / pack.sh /
  CI 示例注释）。
- 提交前做安全审计：无凭据/密钥/本机路径/内网地址混入。
