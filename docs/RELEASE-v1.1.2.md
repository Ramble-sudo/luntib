# v1.1.2

修复 v1.1.1 使用中反馈的 6 个问题：月历回归空白、提示语频率/多行/字体字号、
提示语管理入口调整，以及顶栏年份导航与居中徽标。

## 修复与新增

1. **看过配置后再点月历，月历变空白** —— `apply_mode()` 的月视图分支只改了标题
   没加载数据，`rebuild_grid()` 发现 `month_data == NULL` 就清空网格直接返回。
   现在 `apply_mode()` 与 `rebuild_grid()` 都会走 `ensure_month_loaded()`：
   数据缺失或月份不符时在月视图下自动触发一次加载（周/日视图不会触发）。
2. **提示语更新频率支持秒 / 分钟 / 小时 / 天** —— 新增 `unit`（sec/min/hour/day）
   + `value`（正整数）模型，「每 N 个该单位」换一条；`quotes_pick()` 按
   `now / (value × 单位秒数)` 的槽位做种子，同一时段稳定。浮窗右键菜单提供
   每秒/每分钟/每小时/每天四档快捷项；提示语管理对话框用「每 [数值] [单位]」控件调任意组合。
   旧字段 `freq: hourly/daily` 保留并双向同步，旧版 `quotes.json` 自动兼容。
3. **提示语可多行，字体/字号可调** —— 条目编辑与新增改成多行文本框（回车换行，
   可写整首诗词）；`quotes.json` 新增顶层 `display`：`font` / `size`（px）/ `italic`，
   浮窗按它动态生成 `#wquote` 样式。提示语管理对话框顶部有字体、字号、斜体与
   「恢复默认」。挂件宽度随内容增长（上限 360px）。
4. **去掉浮窗右键「编辑语料（quotes.json）」** —— 该入口移到提示语管理对话框
   底部：**「编辑 JSON 文件…」**（系统默认程序打开）+「重新载入」，改完点一下生效。
5. **顶栏年份按钮** —— 年月标题两侧新增 `«` / `»` 年度跳转：小号圆角胶囊
   （浅底 + 1px 边框、字号更小），与翻月的裸 `‹` `›` 样式明显不同，
   各带「上一年 / 下一年」tooltip；月视图切同月，周/日视图平移一年。
6. **顶栏正中徽标** —— 用户提供的金色莲花 SVG 规范化为 `assets/logo.svg`
   （去掉 Inkscape 私有命名空间、补 viewBox）；顶栏改用 GtkOverlay 三栏布局，
   徽标以 28px 高居中显示（离屏渲染也能画出），随安装包与 `.run` 安装一起分发。

## 下载

| 文件 | 说明 |
| --- | --- |
| `luntib-1.1.2-x86_64.AppImage` | 单文件双击即用（需 FUSE） |
| `luntib-1.1.2-x86_64.run` | 自解包，不依赖 FUSE |

```bash
# AppImage
chmod +x luntib-1.1.2-x86_64.AppImage && ./luntib-1.1.2-x86_64.AppImage --show

# .run
./luntib-1.1.2-x86_64.run --install
```

## 验证

- `./build.sh` 零警告；`./build.sh test` 五套测试全过（JSON 67 项、界面 54 项、
  挂件 51 项断言含新增的频率/样式/多行/旧文件兼容 14 项、节日 20 项，引擎全部通过）
- `./build.sh render` 新增 `out-month-back.png`、`out-month-toggle.png`
  （月历回归不空白）、`out-topbar.png`（年份按钮 + 居中徽标）、
  `out-quotedlg.png`（新频率/样式/多行/JSON 入口）、
  `out-widget-multiline*.png`（四行诗 + 自定义样式）
- 渲染全程用 `<dir>/xdg` 隔离 `XDG_CONFIG_HOME`，不写真实用户配置
