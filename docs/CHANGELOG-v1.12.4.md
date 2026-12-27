# v1.12.4 更新说明

## 修复：面板显示框中藏文上方元音显示异常
- **根因**：面板插件用 PangoCairo 直接绘制，未指定藏文字体；系统默认 Sans
  不含藏文时回退到 `Monlam Sans Serif Bold`，该字体的藏文上方元音
  （ི ུ ེ ོ ཱ 等）在 HarfBuzz Tibetan shaper 下位置错乱、与基字分离。
  主界面与桌面浮窗因 CSS 指定 `'Noto Serif CJK SC', serif` 回退到
  `Jomolhari`，元音显示正常，因此两处表现不一致。
- **专用藏文字体**：新增 `src/tibfont.h/.c`，探测并优先选用 `Jomolhari`
  （依次为 Noto Serif/Sans Tibetan、Tibetan Machine Uni），仅对文本中
  `U+0F00–U+0FFF` 的藏文连续区间设置该字体与 `language=bo`，让基字与
  上方元音处于同一正确整形的 PangoRun；中文及其他文字维持原字体与主题，
  用户自定义字体也不受影响。
- **按真实 ink 垂直对齐**：藏文上方元音会伸出 PangoLayout 逻辑顶边
  （`ink_top < 0`），原按 logical 高度居中会把元音切掉。现按真实 ink
  范围计算竖直跨度并居中；当含藏文条目的 ink 超出单行预算时，仅对该条目
  逐级微降字号，保证元音完整可见且不明显小于中文条目。
- 面板提示语、藏历节日名、待办标题等所有含藏文的内容均同步受益。

## 测试与同步
- 新增 `src/test_tibfont.c`（`./build.sh test` 4f 段）：断言藏文 run 从有问题的
  `Monlam Sans Serif` 切换为 `Jomolhari`、语言标记为 `bo`、中文 run 不被覆盖、
  `ink_top < 0` 与 `ink_span` 覆盖完整 ink 高度且不含行距空白。全量测试 0 失败。
- 主程序、XFCE Panel 插件与各打包配方统一同步至 `1.12.4`。
