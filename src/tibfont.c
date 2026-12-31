/* tibfont.c —— 藏文上方元音正确显示所需的字体与 ink 度量 */
#include "tibfont.h"
#include <string.h>

static gboolean is_tibetan_char(gunichar c) {
    return c >= 0x0F00 && c <= 0x0FFF;
}

const char *tibfont_preferred(PangoContext *pc) {
    /* Jomolhari 为传统 Uchen 字形，HarfBuzz Tibetan shaper 对上方元音定位
     * 准确，且与主界面/浮窗 CSS 回退的字体一致；其余为常见发行版备选。 */
    static const char *cands[] = {
        "Jomolhari",
        "Noto Serif Tibetan",
        "Noto Sans Tibetan",
        "Tibetan Machine Uni",
        NULL
    };
    if (!pc) return NULL;
    PangoFontMap *fm = pango_context_get_font_map(pc);
    if (!fm) return NULL;
    PangoFontDescription *d = pango_font_description_new();
    const char *chosen = NULL;
    for (int i = 0; cands[i]; i++) {
        pango_font_description_set_family(d, cands[i]);
        PangoFont *f = pango_font_map_load_font(fm, pc, d);
        if (!f) continue;
        PangoFontDescription *got = pango_font_describe(f);
        const char *gf = pango_font_description_get_family(got);
        /* pango_font_map_load_font 找不到时会回退到别的字体；必须核对实际
         * 加载到的 family，避免误判为可用。 */
        gboolean match = gf && g_ascii_strcasecmp(gf, cands[i]) == 0;
        pango_font_description_free(got);
        g_object_unref(f);
        if (match) { chosen = cands[i]; break; }
    }
    pango_font_description_free(d);
    return chosen;
}

gboolean tibfont_apply(PangoLayout *lay, const char *plain, const char *family) {
    if (!lay || !plain || !family || !family[0]) return FALSE;
    PangoAttrList *attrs = pango_layout_get_attributes(lay);
    if (!attrs) {
        attrs = pango_attr_list_new();
        pango_layout_set_attributes(lay, attrs);
        pango_attr_list_unref(attrs);
        attrs = pango_layout_get_attributes(lay);
    }
    if (!attrs) return FALSE;

    gboolean has = FALSE;
    const char *p = plain;
    PangoLanguage *bo = pango_language_from_string("bo");
    while (*p) {
        if (!is_tibetan_char(g_utf8_get_char(p))) {
            p = g_utf8_next_char(p);
            continue;
        }
        const char *start = p, *end = p;
        while (*end && is_tibetan_char(g_utf8_get_char(end)))
            end = g_utf8_next_char(end);
        guint s = (guint)(start - plain), e = (guint)(end - plain);

        PangoAttribute *af = pango_attr_family_new(family);
        af->start_index = s;
        af->end_index = e;
        pango_attr_list_insert(attrs, af);

        PangoAttribute *al = pango_attr_language_new(bo);
        al->start_index = s;
        al->end_index = e;
        pango_attr_list_insert(attrs, al);

        /* Jomolhari 等传统乌金体笔画偏细，在面板小字号下发虚；
         * 仅对藏文区间加粗，保持与原来 Monlam Bold 相当的清晰度和分量，
         * 中文与用户自定义字体不受影响。 */
        PangoAttribute *aw = pango_attr_weight_new(PANGO_WEIGHT_BOLD);
        aw->start_index = s;
        aw->end_index = e;
        pango_attr_list_insert(attrs, aw);

        has = TRUE;
        p = end;
    }
    return has;
}

gint tibfont_ink_span(PangoLayout *lay, gint *ink_top_out, gint *ink_h_out) {
    PangoRectangle ink = { 0 };
    pango_layout_get_pixel_extents(lay, &ink, NULL);
    /* 只用真实 ink 像素范围，不把 logical 行距空白算进来，避免面板为藏文
     * 过度缩小字号；ink.y 可为负（上方元音伸出 logical 顶边），ink.y+height
     * 可超出 logical 底边（下方元音/下加字下伸）。返回真实 ink 高度，
     * ink_top_out 返回真实 ink 顶边偏移，供调用方上下对称居中。 */
    if (ink_top_out) *ink_top_out = ink.y;
    if (ink_h_out) *ink_h_out = ink.height;
    return MAX(1, ink.height);
}

gint tibfont_ink_center(gint row_top, gint row_h, gint ink_top, gint ink_span) {
    /* 允许 (row_h - ink_span)/2 为负：ink 超出行高时上下溢出对称，
     * 而不是把全部溢出堆到行底裁掉下方元音/下加字。 */
    return row_top + (row_h - ink_span) / 2 - ink_top;
}
