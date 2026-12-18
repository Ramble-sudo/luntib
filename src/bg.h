/* bg.h —— 每日轮换背景纹样
 *
 * 一族 24 张藏式线描图（3 组 × 8 张），按"年内第几天"轮换，居中铺在
 * 月历网格后面。支持：
 *   - 自动轮换（默认，行为与旧版一致）
 *   - 指定图形组（图案组一/二/三）
 *   - 组内手动指定某一张
 *   - 自定义图片（svg/png/jpg/jpeg/webp，按路径与 mtime 缓存）
 * 全部懒加载 + 进程内缓存，缺图或自定义图非法时静默降级为纯色或内置图。
 */
#ifndef BG_H
#define BG_H

#include <gtk/gtk.h>

typedef struct BgSet BgSet;

#define BG_GROUP_COUNT 3
#define BG_PER_GROUP   8

/* base_dir：资源根目录，其下应有 daily/group1..3/p-1..8.svg */
BgSet *bg_new(const char *base_dir);
void bg_free(BgSet *b);

/* 取某天的图案（自动轮换模式）；无可用素材时返回 NULL（调用方按无背景处理） */
GdkPixbuf *bg_pixbuf_for(BgSet *b, int y, int m, int d);

/* 按显示设置取图：
 *   group 0 = 按日期自动轮换；1..3 = 指定图形组
 *   pick  -1 = 组内按日期轮换；0..7 = 固定第 pick 张
 *   custom 非空且合法时优先使用自定义图片 */
GdkPixbuf *bg_pixbuf_select(BgSet *b, int y, int m, int d,
                            int group, int pick, const char *custom);

/* 自动模式下某天对应的组（1..3）与组内下标（0..7） */
void bg_day_slot(int y, int m, int d, int *group, int *idx);

/* 校验自定义纹样文件：必须是普通文件、扩展名在白名单内、能被 gdk-pixbuf 解码。
 * 通过返回 TRUE。 */
gboolean bg_custom_valid(const char *path);

/* 图形组名字（供菜单显示）；group 1..3 */
const char *bg_group_label(int group);

/* 把 pixbuf 按 contain 方式等比缩放并居中画到 (x,y,w,h) 区域内。
 * alpha 控制纹样浓度（0~1）。 */
void bg_draw_centered(cairo_t *cr, GdkPixbuf *pb, int x, int y, int w, int h,
                      const char *paper, double alpha);

/* 在整个区域上覆一层纸色薄纱，用于压低纹样浓度、统一格子间隙的底色。
 * paper 是 "#rrggbb" 形式的纸色，NULL 时用内置默认。 */
void bg_paint_veil(cairo_t *cr, const char *paper, double alpha,
                   int x, int y, int w, int h);

#endif
