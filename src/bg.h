/* bg.h —— 每日轮换背景纹样
 *
 * 一族 24 张藏式线描图，按"年内第几天"轮换，居中铺在月历网格后面。
 * 全部懒加载 + 进程内缓存，缺图时静默降级为纯色。
 */
#ifndef BG_H
#define BG_H

#include <gtk/gtk.h>

typedef struct BgSet BgSet;

/* base_dir：资源根目录，其下应有 daily/group1..3/p-1..8.svg */
BgSet *bg_new(const char *base_dir);
void bg_free(BgSet *b);

/* 取某天的图案；无可用素材时返回 NULL（调用方按无背景处理） */
GdkPixbuf *bg_pixbuf_for(BgSet *b, int y, int m, int d);

/* 把 pixbuf 按 contain 方式等比缩放并居中画到 (x,y,w,h) 区域内。
 * alpha 控制纹样浓度（0~1）。 */
void bg_draw_centered(cairo_t *cr, GdkPixbuf *pb, int x, int y, int w, int h,
                      const char *paper, double alpha);

/* 在整个区域上覆一层纸色薄纱，用于压低纹样浓度、统一格子间隙的底色。
 * paper 是 "#rrggbb" 形式的纸色，NULL 时用内置默认。 */
void bg_paint_veil(cairo_t *cr, const char *paper, double alpha,
                   int x, int y, int w, int h);

#endif
