/* test_tibfont.c —— 面板藏文上方元音字体与 ink 对齐回归测试 */
#include <gtk/gtk.h>
#include "tibfont.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("  ✗ %s\n", (msg)); fails++; } \
    else printf("  ✓ %s\n", (msg)); \
} while (0)

/* 遍历 layout 的 run，找第一个含藏文字形的 run 并输出其字体/语言/ink */
static gboolean find_tibetan_run(PangoLayout *lay, char *out_family, size_t fsz,
                                 PangoLanguage **out_lang, PangoRectangle *out_ink,
                                 PangoWeight *out_weight) {
    PangoLayoutIter *it = pango_layout_get_iter(lay);
    gboolean found = FALSE;
    do {
        PangoLayoutRun *run = pango_layout_iter_get_run_readonly(it);
        if (!run) continue;
        const char *txt = pango_layout_get_text(lay) + run->item->offset;
        gboolean has_bo = FALSE;
        for (const char *p = txt; p < txt + run->item->length; ) {
            if (g_utf8_get_char(p) >= 0x0F00 && g_utf8_get_char(p) <= 0x0FFF) {
                has_bo = TRUE; break;
            }
            p = g_utf8_next_char(p);
        }
        if (!has_bo) continue;
        PangoFontDescription *d = pango_font_describe(run->item->analysis.font);
        const char *fam = pango_font_description_get_family(d);
        if (out_family) g_snprintf(out_family, fsz, "%s", fam ? fam : "");
        if (out_lang) *out_lang = run->item->analysis.language;
        if (out_weight) *out_weight = pango_font_description_get_weight(d);
        if (out_ink) pango_layout_iter_get_run_extents(it, out_ink, NULL);
        pango_font_description_free(d);
        found = TRUE;
        break;
    } while (pango_layout_iter_next_run(it));
    pango_layout_iter_free(it);
    return found;
}

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    PangoContext *pc = gtk_widget_get_pango_context(win);
    const char *tib = tibfont_preferred(pc);
    printf("藏文字体探测：%s\n", tib ? tib : "(未找到候选字体)");

    const char *plain = "藏历 བཀྲ་ཤིས་བདེ་ལེགས། ཀི ཀུ ཀེ ཀོ";
    PangoFontDescription *desc = pango_font_description_from_string("Sans 17px");

    /* 未应用修复时，默认 Sans 对藏文的回退字体 */
    PangoLayout *before = pango_layout_new(pc);
    pango_layout_set_font_description(before, desc);
    pango_layout_set_text(before, plain, -1);
    char fam_before[128] = { 0 };
    CHECK(find_tibetan_run(before, fam_before, sizeof(fam_before), NULL, NULL, NULL),
          "含藏文文本能定位到藏文 run");
    printf("    修复前藏文 run 字体：%s\n", fam_before);

    PangoLayout *after = pango_layout_new(pc);
    pango_layout_set_font_description(after, desc);
    pango_layout_set_text(after, plain, -1);
    gboolean has = tibfont_apply(after, plain, tib ? tib : "Jomolhari");
    CHECK(has, "tibfont_apply 识别到藏文字符");
    char fam_after[128] = { 0 };
    PangoLanguage *lang_after = NULL;
    PangoWeight weight_after = PANGO_WEIGHT_NORMAL;
    CHECK(find_tibetan_run(after, fam_after, sizeof(fam_after), &lang_after, NULL, &weight_after),
          "修复后藏文 run 仍可定位");
    printf("    修复后藏文 run 字体：%s 字重=%d\n", fam_after, (int)weight_after);

    if (tib) {
        CHECK(g_ascii_strcasecmp(fam_after, tib) == 0,
              "藏文 run 使用排版正确的专用字体");
        CHECK(g_strcmp0(fam_before, fam_after) != 0,
              "修复确实改变了有问题的藏文回退字体");
        CHECK(lang_after && pango_language_matches(lang_after, "bo"),
              "藏文 run 语言标记为 bo（Tibetan shaping）");
        CHECK(weight_after >= PANGO_WEIGHT_BOLD,
              "藏文 run 加粗以提升面板小字号下的清晰度");
    } else {
        printf("  (系统无 Jomolhari/Noto Tibetan 等候选字体，跳过字体比对断言)\n");
    }

    /* 中文 run 不应被藏文字体或粗体覆盖 */
    PangoLayoutIter *it = pango_layout_get_iter(after);
    gboolean cn_ok = TRUE;
    do {
        PangoLayoutRun *run = pango_layout_iter_get_run_readonly(it);
        if (!run) continue;
        const char *txt = pango_layout_get_text(after) + run->item->offset;
        gunichar c = g_utf8_get_char(txt);
        if (c >= 0x4E00 && c <= 0x9FFF) {
            PangoFontDescription *d = pango_font_describe(run->item->analysis.font);
            const char *fam = pango_font_description_get_family(d);
            if (tib && fam && g_ascii_strcasecmp(fam, tib) == 0) cn_ok = FALSE;
            if (pango_font_description_get_weight(d) >= PANGO_WEIGHT_BOLD) cn_ok = FALSE;
            pango_font_description_free(d);
        }
    } while (pango_layout_iter_next_run(it));
    pango_layout_iter_free(it);
    CHECK(cn_ok, "中文 run 保持原字体与字重，不被藏文样式覆盖");

    /* ink 度量：藏文上方元音会伸出 logical 顶边，ink_span 覆盖该范围 */
    gint top = 0, ih = 0;
    gint span = tibfont_ink_span(after, &top, &ih);
    gint pw = 0, ph = 0;
    pango_layout_get_pixel_size(after, &pw, &ph);
    printf("    ink_top=%d ink_h=%d ink_span=%d logical_h=%d\n", top, ih, span, ph);
    CHECK(span >= ih, "ink_span 覆盖完整 ink 高度（不会漏算上方元音）");
    CHECK(span <= ph, "ink_span 不含 logical 行距空白（避免过度缩字号）");
    if (tib) {
        CHECK(top < 0, "藏文上方元音伸出 logical 顶边（ink_top < 0）");
        /* 下方元音/下加字（测试文本含 ཀུ、བཀྲ）由真实 ink 上下对称居中保护 */
        gint row_h = span + 2;
        gint center = tibfont_ink_center(0, row_h, top, span);
        gint iy = center + top;
        CHECK(iy >= 0 && iy + ih <= row_h,
              "按真实 ink 居中后上下元音完整落在面板行内（含下方元音）");
        gint small_h = span - 8;
        gint c2 = tibfont_ink_center(0, small_h, top, span);
        gint iy2 = c2 + top;
        CHECK(ABS(iy2 - (small_h - span) / 2) <= 1 &&
              ABS((iy2 + ih) - (small_h + span) / 2) <= 1,
              "ink 超出行高时上下溢出对称，不再把下方元音全裁在行底");
    }

    /* 纯中文不触发藏文属性 */
    PangoLayout *cn = pango_layout_new(pc);
    pango_layout_set_font_description(cn, desc);
    pango_layout_set_text(cn, "农历冬月十九", -1);
    CHECK(!tibfont_apply(cn, "农历冬月十九", "Jomolhari"),
          "纯中文文本不添加藏文字体属性");

    pango_font_description_free(desc);
    g_object_unref(before);
    g_object_unref(after);
    g_object_unref(cn);
    gtk_widget_destroy(win);
    printf("%s\n", fails ? "测试失败" : "全部通过");
    return fails ? 1 : 0;
}
