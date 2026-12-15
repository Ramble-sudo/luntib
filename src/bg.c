/* bg.c —— 每日轮换背景纹样
 *
 * 沿用旧 Web 版的做法：assets/daily/groupN/p-M.svg 三组图案，按日期取模轮换，
 * 整个月历网格居中铺一张淡淡的线描纹样。
 *
 * 为什么不用 GTK CSS 的 background-image：
 *   实测 GTK3 的 CSS 背景图不支持 SVG（css 里写得进、画不出来，页面全空），
 *   只认位图。而这里 24 张素材都是 potrace 生成的 SVG 线描图（每张 130-290KB），
 *   转成位图会又大又糊。所以改为自己取 GdkPixbuf 再用 cairo 缩放绘制 ——
 *   gdk-pixbuf 通过 librsvg 能直接读 SVG，按目标尺寸缩放，线条始终锐利。
 *
 * 绘制方式是"铺满宽度、居中放置、保持长宽比"，与旧版 background-size:contain
 * 一致；图层压在格子下面，配合格子半透明就能看到纹样从后面透出。
 */
#include "bg.h"
#include <gtk/gtk.h>
#include <string.h>

/* 每组 8 张，与旧版 assets/daily/groupN/ 内的 p-1..p-8.svg 对应 */
#define GROUP_COUNT 3
#define PER_GROUP   8

struct BgSet {
    char *dir;                    /* 图案根目录 assets/daily */
    GdkPixbuf *cache[GROUP_COUNT][PER_GROUP];  /* 懒加载，NULL 表示未取 */
    int loaded;                   /* 已成功载入张数，用于判断目录是否可用 */
};

BgSet *bg_new(const char *base_dir) {
    BgSet *b = g_new0(BgSet, 1);
    b->dir = g_build_filename(base_dir, "daily", NULL);
    return b;
}

void bg_free(BgSet *b) {
    if (!b) return;
    for (int g = 0; g < GROUP_COUNT; g++)
        for (int i = 0; i < PER_GROUP; i++)
            if (b->cache[g][i]) g_object_unref(b->cache[g][i]);
    g_free(b->dir);
    g_free(b);
}

/* 取第 group 组的第 idx 张（都从 0 开始）。同一张只读一次盘。 */
static GdkPixbuf *pick(BgSet *b, int group, int idx) {
    if (!b) return NULL;
    if (group < 0 || group >= GROUP_COUNT) return NULL;
    if (idx < 0 || idx >= PER_GROUP) return NULL;
    if (b->cache[group][idx]) return b->cache[group][idx];

    char name[32];
    snprintf(name, sizeof(name), "p-%d.svg", idx + 1);
    char gname[16];
    snprintf(gname, sizeof(gname), "group%d", group + 1);

    char *path = g_build_filename(b->dir, gname, name, NULL);
    GError *err = NULL;
    GdkPixbuf *pb = gdk_pixbuf_new_from_file(path, &err);
    if (!pb) {
        /* 缺图不是致命错误：旧版在没有图时也照常显示纯色日历。
         * 只在首次遇到时提示一句，避免每翻一月刷一次屏。 */
        if (b->loaded == 0 && group == 0 && idx == 0)
            g_debug("背景图不可用（%s），月历将显示纯色背景", err->message);
        g_clear_error(&err);
        g_free(path);
        return NULL;
    }
    g_free(path);
    b->loaded++;
    b->cache[group][idx] = pb;
    return pb;
}

GdkPixbuf *bg_pixbuf_for(BgSet *b, int y, int m, int d) {
    /* 与旧版一致：用"年内第几天"轮换，保证同一天总能拿到同一张图 */
    static const int cum[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int doy = cum[(m - 1) % 12] + d;
    int leap = ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) && m > 2;
    if (leap) doy++;

    int total = GROUP_COUNT * PER_GROUP;
    int n = (doy - 1) % total;
    if (n < 0) n += total;

    int group = n / PER_GROUP;
    int idx = n % PER_GROUP;

    /* 该组这张缺失时，组内向前找，再退到其他组，尽量总能给出图 */
    for (int gi = 0; gi < GROUP_COUNT; gi++) {
        int g = (group + gi) % GROUP_COUNT;
        for (int k = 0; k < PER_GROUP; k++) {
            int i = (idx + k) % PER_GROUP;
            GdkPixbuf *pb = pick(b, g, i);
            if (pb) return pb;
        }
    }
    return NULL;
}

void bg_draw_centered(cairo_t *cr, GdkPixbuf *pb, int x, int y, int w, int h,
                      const char *paper, double alpha) {
    if (!cr || !pb || w <= 0 || h <= 0) return;
    int pw = gdk_pixbuf_get_width(pb);
    int ph = gdk_pixbuf_get_height(pb);
    if (pw <= 0 || ph <= 0) return;

    /* contain：等比缩放到完全放入区域 */
    double sc = MIN((double)w / pw, (double)h / ph);
    double dw = pw * sc, dh = ph * sc;
    double ox = x + (w - dw) / 2.0;
    double oy = y + (h - dh) / 2.0;

    cairo_save(cr);
    /* 先裁到目标区域，避免纹样溢出到表头或详情栏 */
    cairo_rectangle(cr, x, y, w, h);
    cairo_clip(cr);
    cairo_translate(cr, ox, oy);
    cairo_scale(cr, sc, sc);
    cairo_set_source_rgba(cr, 1, 1, 1, 0);
    gdk_cairo_set_source_pixbuf(cr, pb, 0, 0);
    /* 线描图整块铺在文字下面会干扰阅读，这里压到 alpha 指定浓度。
     * 真正的可读性靠调用方随后覆的那层纸色薄纱保证。 */
    cairo_paint_with_alpha(cr, alpha);
    cairo_restore(cr);
}

void bg_paint_veil(cairo_t *cr, const char *paper, double alpha,
                   int x, int y, int w, int h) {
    if (!cr || w <= 0 || h <= 0) return;
    GdkRGBA c = { 0.98, 0.97, 0.95, 1.0 };
    if (paper) gdk_rgba_parse(&c, paper);
    cairo_save(cr);
    cairo_rectangle(cr, x, y, w, h);
    cairo_clip(cr);
    cairo_set_source_rgba(cr, c.red, c.green, c.blue, alpha);
    cairo_paint(cr);
    cairo_restore(cr);
}
