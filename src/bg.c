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
#include <glib/gstdio.h>

/* 每组 8 张，与旧版 assets/daily/groupN/ 内的 p-1..p-8.svg 对应 */
#define GROUP_COUNT 3
#define PER_GROUP   8

struct BgSet {
    char *dir;                    /* 图案根目录 assets/daily */
    GdkPixbuf *cache[GROUP_COUNT][PER_GROUP];  /* 懒加载，NULL 表示未取 */
    int loaded;                   /* 已成功载入张数，用于判断目录是否可用 */
    /* 自定义纹样：只缓存最近使用的一张，路径/mtime 变了就重载 */
    char *custom_path;
    gint64 custom_mtime;
    GdkPixbuf *custom_pb;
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
    if (b->custom_pb) g_object_unref(b->custom_pb);
    g_free(b->custom_path);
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

/* 自动模式：用"年内第几天"轮换，保证同一天总能拿到同一张图。
 * group 输出 0..2（组下标），idx 输出 0..7。 */
void bg_day_slot(int y, int m, int d, int *group, int *idx) {
    static const int cum[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    if (m < 1) m = 1;
    if (m > 12) m = 12;
    int doy = cum[(m - 1) % 12] + d;
    int leap = ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) && m > 2;
    if (leap) doy++;

    int total = GROUP_COUNT * PER_GROUP;
    int n = (doy - 1) % total;
    if (n < 0) n += total;
    if (group) *group = n / PER_GROUP;
    if (idx) *idx = n % PER_GROUP;
}

/* 从指定组取第 idx 张；缺失时组内向前绕、再退到其他组，尽量总能给出图 */
static GdkPixbuf *pick_fallback(BgSet *b, int group, int idx) {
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

GdkPixbuf *bg_pixbuf_for(BgSet *b, int y, int m, int d) {
    int group = 0, idx = 0;
    bg_day_slot(y, m, d, &group, &idx);
    return pick_fallback(b, group, idx);
}

const char *bg_group_label(int group) {
    switch (group) {
    case 1: return "图案组一";
    case 2: return "图案组二";
    case 3: return "图案组三";
    default: return "自动轮换";
    }
}

gboolean bg_custom_valid(const char *path) {
    if (!path || !path[0]) return FALSE;
    if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) return FALSE;
    const char *dot = strrchr(path, '.');
    if (!dot) return FALSE;
    static const char *exts[] = {".svg", ".png", ".jpg", ".jpeg", ".webp", NULL};
    gboolean ok = FALSE;
    for (int i = 0; exts[i]; i++) {
        if (g_ascii_strcasecmp(dot, exts[i]) == 0) { ok = TRUE; break; }
    }
    if (!ok) return FALSE;
    GError *err = NULL;
    GdkPixbuf *pb = gdk_pixbuf_new_from_file(path, &err);
    if (!pb) { if (err) g_error_free(err); return FALSE; }
    g_object_unref(pb);
    return TRUE;
}

/* 取自定义纹样（带路径 + mtime 缓存）；不可用时返回 NULL */
static GdkPixbuf *custom_pixbuf(BgSet *b, const char *path) {
    if (!b || !path || !path[0]) return NULL;
    const char *dot = strrchr(path, '.');
    if (!dot) return NULL;
    gboolean ext_ok = FALSE;
    static const char *exts[] = {".svg", ".png", ".jpg", ".jpeg", ".webp", NULL};
    for (int i = 0; exts[i]; i++)
        if (g_ascii_strcasecmp(dot, exts[i]) == 0) { ext_ok = TRUE; break; }
    if (!ext_ok) return NULL;
    if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) return NULL;
    GStatBuf st;
    if (g_stat(path, &st) != 0) return NULL;
    if (b->custom_pb && b->custom_path && strcmp(b->custom_path, path) == 0 &&
        b->custom_mtime == st.st_mtime)
        return b->custom_pb;
    GError *err = NULL;
    GdkPixbuf *pb = gdk_pixbuf_new_from_file(path, &err);
    if (!pb) {
        if (err) g_error_free(err);
        return NULL;
    }
    if (b->custom_pb) g_object_unref(b->custom_pb);
    g_free(b->custom_path);
    b->custom_path = g_strdup(path);
    b->custom_mtime = st.st_mtime;
    b->custom_pb = pb;
    return pb;
}

GdkPixbuf *bg_pixbuf_select(BgSet *b, int y, int m, int d,
                            int group, int pick_idx, const char *custom) {
    if (!b) return NULL;
    /* 自定义优先；文件被删/损坏/扩展名非法时静默回退内置纹样 */
    if (custom && custom[0]) {
        GdkPixbuf *cp = custom_pixbuf(b, custom);
        if (cp) return cp;
    }
    if (group < 1 || group > GROUP_COUNT)
        return bg_pixbuf_for(b, y, m, d);

    int idx = pick_idx;
    if (idx < 0 || idx >= PER_GROUP) {
        int g = 0, i = 0;
        bg_day_slot(y, m, d, &g, &i);
        idx = i;
    }
    return pick_fallback(b, group - 1, idx);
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
