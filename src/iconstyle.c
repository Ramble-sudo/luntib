/* iconstyle.c —— 统一风格小图标（见 iconstyle.h） */
#include "iconstyle.h"
#include "todo.h"
#include <cairo.h>
#include <glib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static GHashTable *g_cache = NULL;   /* key -> GdkPixbuf* */

static const char *const g_class[FESTK_COUNT] = {
    "", "", "", "flunar", "ftibetan", "jieqi",
    "fhan", "fhanfast", "ftibspecial", "fsolar", "", "", "", ""
};

const char *iconstyle_kind_class(FestKind k) {
    return (k >= 0 && k < FESTK_COUNT) ? g_class[k] : "";
}

FestKind iconstyle_kind_for_fest(const char *cal, const char *category, int custom) {
    if (custom) return FESTK_COUNT;   /* 生日/纪念日使用各自的 PNG 图标 */
    if (category && category[0]) {
        if (strcmp(category, "jieqi") == 0)      return FESTK_JIEQI;
        if (strcmp(category, "han") == 0)        return FESTK_FEST_HAN;
        if (strcmp(category, "hanfast") == 0)    return FESTK_FEST_HANFAST;
        if (strcmp(category, "tibspecial") == 0) return FESTK_FEST_TIBSPECIAL;
        if (strcmp(category, "solar") == 0)      return FESTK_FEST_SOLAR;
    }
    if (cal && strcmp(cal, "tibetan") == 0) return FESTK_FEST_TIBETAN;
    if (cal && strcmp(cal, "jieqi") == 0)   return FESTK_JIEQI;
    if (cal && strcmp(cal, "solar") == 0)   return FESTK_FEST_SOLAR;
    return FESTK_FEST_LUNAR;
}

FestKind iconstyle_kind_for_todo(int todo_type) {
    if (todo_type == TODO_LONGTERM)  return FESTK_TODO_LONGTERM;
    if (todo_type == TODO_RECURRING) return FESTK_TODO_RECURRING;
    return FESTK_TODO_DAILY;
}

int iconstyle_icon_kind(const char *icon, const char *type) {
    const char *k = (icon && icon[0]) ? icon : type;
    if (k && strcmp(k, "memorial") == 0) return ICONK_MEMORIAL;
    if (k && strcmp(k, "birthday") == 0) return ICONK_BIRTHDAY;
    return FESTK_COUNT;
}

const char *iconstyle_custom_color(const char *icon, const char *type) {
    return iconstyle_icon_kind(icon, type) == ICONK_MEMORIAL ? "#2f5d84" : "#ad3b2c";
}

/* ---------- 绘制 ---------- */

static void set_color(cairo_t *cr, double r, double g, double b, double a) {
    cairo_set_source_rgba(cr, r, g, b, a);
}

/* 统一的圆底：淡色填充 + 同色描边，所有类别完全一致 */
static void draw_roundel(cairo_t *cr, double c, double rad,
                         double r, double g, double b, double lw) {
    cairo_new_path(cr);
    cairo_arc(cr, c, c, rad, 0, 2 * M_PI);
    set_color(cr, r, g, b, 0.16);
    cairo_fill(cr);
    cairo_new_path(cr);
    cairo_arc(cr, c, c, rad, 0, 2 * M_PI);
    set_color(cr, r, g, b, 0.92);
    cairo_set_line_width(cr, lw);
    cairo_stroke(cr);
}

/* 内部符号：全部用同样的线宽 lw 画，风格一致，仅几何形状不同 */
static void draw_glyph(cairo_t *cr, int k, double c, double r,
                       double r_, double g_, double b_, double lw) {
    cairo_set_line_width(cr, lw);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    set_color(cr, r_, g_, b_, 1.0);

    double q = r * 0.62;    /* 符号主体半径 */
    switch (k) {
    case FESTK_FEST_LUNAR:      /* 菱形（农历传统节日） */
        cairo_new_path(cr);
        cairo_move_to(cr, c, c - q);
        cairo_line_to(cr, c + q, c);
        cairo_line_to(cr, c, c + q);
        cairo_line_to(cr, c - q, c);
        cairo_close_path(cr);
        cairo_stroke(cr);
        break;
    case FESTK_FEST_TIBETAN:    /* 菱形 + 中心点（藏历传统节日） */
        cairo_new_path(cr);
        cairo_move_to(cr, c, c - q);
        cairo_line_to(cr, c + q, c);
        cairo_line_to(cr, c, c + q);
        cairo_line_to(cr, c - q, c);
        cairo_close_path(cr);
        cairo_stroke(cr);
        cairo_new_path(cr);
        cairo_arc(cr, c, c, lw * 0.9, 0, 2 * M_PI);
        cairo_fill(cr);
        break;
    case FESTK_JIEQI:           /* 日轮 + 四向短线（节气） */
        cairo_new_path(cr);
        cairo_arc(cr, c, c, q * 0.48, 0, 2 * M_PI);
        cairo_stroke(cr);
        for (int i = 0; i < 4; i++) {
            double a = i * M_PI / 2.0;
            cairo_new_path(cr);
            cairo_move_to(cr, c + cos(a) * q * 0.72, c + sin(a) * q * 0.72);
            cairo_line_to(cr, c + cos(a) * q * 1.06, c + sin(a) * q * 1.06);
            cairo_stroke(cr);
        }
        break;
    case FESTK_FEST_HAN:        /* 三瓣莲（汉传佛教节日） */
        for (int i = -1; i <= 1; i++) {
            double ox = c + i * q * 0.52;
            double h = (i == 0) ? q : q * 0.72;
            cairo_new_path(cr);
            cairo_move_to(cr, ox, c + q * 0.55);
            cairo_curve_to(cr, ox - h * 0.9, c + q * 0.1,
                           ox - h * 0.45, c - h,
                           ox, c - h);
            cairo_curve_to(cr, ox + h * 0.45, c - h,
                           ox + h * 0.9, c + q * 0.1,
                           ox, c + q * 0.55);
            cairo_stroke(cr);
        }
        break;
    case FESTK_FEST_HANFAST:    /* 弯月（汉传每月斋日） */
        cairo_new_path(cr);
        cairo_arc(cr, c, c, q * 0.9, 0.30 * M_PI, 1.70 * M_PI);
        cairo_arc_negative(cr, c + q * 0.34, c, q * 0.78,
                           1.62 * M_PI, 0.38 * M_PI);
        cairo_close_path(cr);
        cairo_fill(cr);
        break;
    case FESTK_FEST_TIBSPECIAL: /* 八向星芒（藏传殊胜日） */
        for (int i = 0; i < 8; i++) {
            double a = i * M_PI / 4.0;
            cairo_new_path(cr);
            cairo_move_to(cr, c + cos(a) * q * 0.30, c + sin(a) * q * 0.30);
            cairo_line_to(cr, c + cos(a) * q * (i % 2 ? 0.78 : 1.06),
                          c + sin(a) * q * (i % 2 ? 0.78 : 1.06));
            cairo_stroke(cr);
        }
        break;
    case FESTK_FEST_SOLAR:      /* 五角星（公历节日与假期） */
        cairo_new_path(cr);
        for (int i = 0; i < 10; i++) {
            double a = -M_PI / 2.0 + i * M_PI / 5.0;
            double rr = (i % 2 == 0) ? q * 1.04 : q * 0.44;
            if (i == 0) cairo_move_to(cr, c + cos(a) * rr, c + sin(a) * rr);
            else cairo_line_to(cr, c + cos(a) * rr, c + sin(a) * rr);
        }
        cairo_close_path(cr);
        cairo_stroke(cr);
        break;
    case FESTK_TODO_DAILY:      /* 对勾（单日待办） */
        cairo_new_path(cr);
        cairo_move_to(cr, c - q * 0.68, c);
        cairo_line_to(cr, c - q * 0.14, c + q * 0.52);
        cairo_line_to(cr, c + q * 0.72, c - q * 0.56);
        cairo_stroke(cr);
        break;
    case FESTK_TODO_LONGTERM:   /* 三条横线（长期待办） */
        for (int i = -1; i <= 1; i++) {
            cairo_new_path(cr);
            cairo_move_to(cr, c - q * 0.72, c + i * q * 0.52);
            cairo_line_to(cr, c + q * 0.72, c + i * q * 0.52);
            cairo_stroke(cr);
        }
        break;
    case ICONK_BIRTHDAY:        /* 四角星芒（生日） */
        for (int i = 0; i < 4; i++) {
            double a = i * M_PI / 2.0 + M_PI / 4.0;
            cairo_new_path(cr);
            cairo_move_to(cr, c - cos(a) * q * 0.9, c - sin(a) * q * 0.9);
            cairo_line_to(cr, c + cos(a) * q * 0.9, c + sin(a) * q * 0.9);
            cairo_stroke(cr);
        }
        break;
    case ICONK_MEMORIAL:        /* 双叶纪念枝（纪念日） */
        cairo_new_path(cr);
        cairo_move_to(cr, c, c + q);
        cairo_line_to(cr, c, c - q * 0.8);
        cairo_stroke(cr);
        for (int i = -1; i <= 1; i += 2) {
            cairo_new_path(cr);
            cairo_move_to(cr, c, c + i * q * 0.1);
            cairo_curve_to(cr, c + i * q * 0.85, c - i * q * 0.25,
                           c + i * q * 0.75, c - i * q * 0.95,
                           c, c - i * q * 0.55);
            cairo_stroke(cr);
        }
        break;
    case ICONK_TODO_COUNT:      /* 清单与计数（待办数量）：三行点 + 短横 */
        for (int i = -1; i <= 1; i++) {
            double yy = c + i * q * 0.56;
            cairo_new_path(cr);
            cairo_arc(cr, c - q * 0.62, yy, lw * 0.85, 0, 2 * M_PI);
            cairo_fill(cr);
            cairo_new_path(cr);
            cairo_move_to(cr, c - q * 0.28, yy);
            cairo_line_to(cr, c + q * 0.72, yy);
            cairo_stroke(cr);
        }
        break;
    case ICONK_TODO_DUE:        /* 时钟（待办限期）：圆面 + 时针分针 */
        cairo_new_path(cr);
        cairo_arc(cr, c, c, q * 0.86, 0, 2 * M_PI);
        cairo_stroke(cr);
        cairo_new_path(cr);
        cairo_move_to(cr, c, c);
        cairo_line_to(cr, c, c - q * 0.58);
        cairo_line_to(cr, c + q * 0.46, c + q * 0.10);
        cairo_stroke(cr);
        break;
    case ICONK_MEMO:            /* 便签纸页（右上折角 + 两条横线，对应 assets/memo.png） */
        cairo_new_path(cr);
        cairo_move_to(cr, c - q * 0.72, c - q * 0.92);
        cairo_line_to(cr, c + q * 0.28, c - q * 0.92);
        cairo_line_to(cr, c + q * 0.72, c - q * 0.48);
        cairo_line_to(cr, c + q * 0.72, c + q * 0.92);
        cairo_line_to(cr, c - q * 0.72, c + q * 0.92);
        cairo_close_path(cr);
        cairo_stroke(cr);
        cairo_new_path(cr);
        cairo_move_to(cr, c + q * 0.28, c - q * 0.92);
        cairo_line_to(cr, c + q * 0.28, c - q * 0.48);
        cairo_line_to(cr, c + q * 0.72, c - q * 0.48);
        cairo_stroke(cr);
        for (int i = 0; i < 2; i++) {
            double yy = c + q * (0.06 + i * 0.42);
            cairo_new_path(cr);
            cairo_move_to(cr, c - q * 0.42, yy);
            cairo_line_to(cr, c + q * 0.42, yy);
            cairo_stroke(cr);
        }
        break;
    case FESTK_TODO_RECURRING:  /* 环形箭头（循环待办） */
        cairo_new_path(cr);
        cairo_arc(cr, c, c, q * 0.72, 0.25 * M_PI, 1.75 * M_PI);
        cairo_stroke(cr);
        {
            double ax = c + cos(1.75 * M_PI) * q * 0.72;
            double ay = c + sin(1.75 * M_PI) * q * 0.72;
            cairo_new_path(cr);
            cairo_move_to(cr, ax - q * 0.34, ay - q * 0.16);
            cairo_line_to(cr, ax, ay);
            cairo_line_to(cr, ax + q * 0.08, ay - q * 0.38);
            cairo_stroke(cr);
        }
        break;
    default:                    /* 无专属符号：中心一点 */
        cairo_new_path(cr);
        cairo_arc(cr, c, c, lw, 0, 2 * M_PI);
        cairo_fill(cr);
        break;
    }
}

/* cairo ARGB32 是预乘 alpha，GdkPixbuf 需要非预乘 RGBA，这里逐像素还原 */
static GdkPixbuf *surface_to_pixbuf(cairo_surface_t *surf, int size) {
    cairo_surface_flush(surf);
    const unsigned char *src = cairo_image_surface_get_data(surf);
    int sstride = cairo_image_surface_get_stride(surf);
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, size, size);
    if (!pb) return NULL;
    guchar *dst = gdk_pixbuf_get_pixels(pb);
    int dstride = gdk_pixbuf_get_rowstride(pb);
    for (int y = 0; y < size; y++) {
        const unsigned char *sp = src + y * sstride;
        guchar *dp = dst + y * dstride;
        for (int x = 0; x < size; x++) {
            unsigned int p = ((const unsigned int *)sp)[x];
            int a = (p >> 24) & 0xff;
            int r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff;
            if (a > 0 && a < 255) {
                r = r * 255 / a; g = g * 255 / a; b = b * 255 / a;
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
            }
            dp[x * 4 + 0] = (guchar)r;
            dp[x * 4 + 1] = (guchar)g;
            dp[x * 4 + 2] = (guchar)b;
            dp[x * 4 + 3] = (guchar)a;
        }
    }
    return pb;
}

GdkPixbuf *iconstyle_pixbuf(FestKind k, const char *color, int size) {
    if (k < 0 || k >= ICONK_COUNT) return NULL;
    if (size < 8) size = 8;
    if (size > 64) size = 64;
    const char *col = (color && color[0]) ? color : "#2f2b26";
    char key[96];
    snprintf(key, sizeof(key), "%d|%s|%d", (int)k, col, size);
    if (!g_cache) g_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
    GdkPixbuf *hit = g_hash_table_lookup(g_cache, key);
    if (hit) return hit;

    GdkRGBA rgba = { 0.18, 0.17, 0.15, 1.0 };
    if (!gdk_rgba_parse(&rgba, col)) { rgba.red = 0.18; rgba.green = 0.17; rgba.blue = 0.15; }

    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *cr = cairo_create(surf);
    double c = size / 2.0;
    double lw = size >= 16 ? 1.35 : 1.1;
    double rad = size * 0.44;
    draw_roundel(cr, c, rad, rgba.red, rgba.green, rgba.blue, lw);
    draw_glyph(cr, k, c, size * 0.30,
               rgba.red, rgba.green, rgba.blue, lw);
    cairo_destroy(cr);
    GdkPixbuf *pb = surface_to_pixbuf(surf, size);
    cairo_surface_destroy(surf);
    if (pb) g_hash_table_insert(g_cache, g_strdup(key), pb);
    return pb;
}

void iconstyle_clear_cache(void) {
    if (g_cache) { g_hash_table_remove_all(g_cache); }
}
