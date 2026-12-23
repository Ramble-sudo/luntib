# v1.6.1 更新说明

发布日期：2026-12-23
上一版：v1.6.0（节日体系扩充与当日详情改版）

本次针对用户反馈的三处不一致做系统性统一，不涉及历法算法与节日数据改动。

## 一、主题色调统一到所有界面/窗口

- **根因**：`theme_make_css` / `theme_make_dialog_css` 里用了 GTK3 不支持的
  `line-height` 属性，`gtk_css_provider_load_from_data` 报解析错误，样式表未能完整生效；
  浮窗（挂件）的 CSS 更是把暖黄色纸底写死在 `widget.c` 里，完全不随主题变化。
- 去掉无效属性；新增 `theme_make_widget_css(t, composited)`，浮窗底色、边框、
  分隔线、文字与按钮颜色全部取自 `Theme` 字段。
- 新增 `widget_refresh_theme(id)`，主窗 `apply_theme` 换肤时同步刷新所有存活浮窗，
  并重算类别默认色与图标缓存。
- 周历、日视图容器接入 `on_bg_draw`，与月历共用 `bg_pixbuf_select` 与纸色薄纱
  （日视图薄纱加厚到 0.78 保证正文清晰）；三视图的纸色与纹样一致。
- 主窗、四套主题、周/日视图、浮窗、节日管理/提示语管理/系统设置/待办窗口换肤一致。

## 二、13 类字体与颜色可分别设置

`feststyle` 由「单一全局三字段」扩展为 13 类样式表，配置存
`~/.config/luntib/feststyle.json`：

```
{ "font":"", "size":0, "color":"",           // 旧版全局兜底，兼容旧配置
  "styles": { "jieqi": {"font":"KaiTi","size":18,"color":"#123456"}, ... } }
```

| 类别 id | 中文名 |
| --- | --- |
| solar / lunar / tibetan | 公历 / 农历 / 藏历 |
| festlunar / festtibetan | 农历传统节日 / 藏历传统节日 |
| jieqi | 二十四节气 |
| festhan / festhanfast | 汉传佛教节日 / 汉传佛教每月斋日 |
| festtibspecial | 藏传佛教殊胜日 |
| tododaily / todolong / todorecur | 单日待办 / 长期待办 / 循环待办 |
| quote | 挂件提示语 |

- 新增 `feststyle_rule / set_rule / reset_rule / reset_all / kind_color / make_css`。
- `feststyle_make_css` 为每个类别生成一条统一覆盖规则，主窗与浮窗以同一优先级
  （APPLICATION+3）加载，因此同一类别在月历、周历、日视图、详情栏与浮窗中
  颜色/字体完全一致；旧格式全局色仍作用于未单独配置的节日类别。
- 详情栏里农历、藏历、节气等行的颜色改由类别生效色决定（不再把农历写死为红色），
  并给相应控件挂上类别选择器名，让字体/字号设置也能生效。
- 系统设置「节日字体与颜色」页新增类别下拉（13 类 + 「全部类别」）、
  单类恢复默认、全部类别恢复默认；预览按所选类别取默认色与示例文字。
- 节气仍兼容 `jieqi.json` 里旧版自定义颜色（类别未单独配色时生效）。

## 三、统一风格小图标

- 新增 `iconstyle.c/.h`：用 cairo 现画**同一套圆形徽记**（淡色圆底 + 同色描边 +
  统一线宽的内部几何符号），只有内部符号随类别变化，颜色取该类别当前生效色，
  带 `(类别, 颜色, 尺寸)` 缓存，换主题/换色后清缓存重画。
- 覆盖 6 类内置节日（农历/藏历传统节日、节气、汉传佛教节日、每月斋日、
  藏传殊胜日）、3 类待办（单日/长期/循环）以及自定义生日/纪念日。
- 替换原有不一致的图形：藏历小菱形 Unicode 符号、节气「放光太阳」PNG
  (`jieqi.png`)、待办 `● / ▬ / ↻` 字符、生日/纪念日 PNG；所有位置改为统一徽记。
- 图标出现在月历/周历格子、详情栏节日行与待办行、浮窗节日/节气行、
  节日管理表单的类型预览，颜色始终与对应文字一致。

## 四、测试与验证

- `test_widget` 新增 `[Q]` 段：13 类元数据、类别样式读写与回退、统一 CSS 选择器、
  图标缓存/换色/清缓存、浮窗主题 CSS 取值与 `widget_refresh_theme` 实测换肤。
- `test_settings` 新增 `[9]` 段：类别下拉、14 个选项、`styles.jieqi` 写入且不污染
  旧版全局字段、切回全部类别后表单恢复全局样式。
- `test_festdlg` 的详情栏标签查找改为按类型递归（不再依赖默认 widget name）。
- 全部测试 0 失败；离屏渲染核对主窗、周/日视图、浮窗、设置页与节日管理页。
- 版本号统一升至 1.6.1（配方 / CI / README / 关于框 / changelog）。

## 五、涉及文件

`src/theme.c/.h`、`src/feststyle.c/.h`、`src/iconstyle.c/.h`（新增）、
`src/mainwin.c`、`src/widget.c/.h`、`src/festdlg.c`、`src/settingsdlg.c`、
`src/test_widget.c`、`src/test_settings.c`、`src/test_festdlg.c`、`build.sh`，
以及版本/文档/打包配方文件。
