// gfx.h —— LILVO 的小型软件绘图（LILVO S：240x240，XRGB8888，在 CPU 上画）
#pragma once
#include <stdint.h>
#include "font.h"

#define SW 240
#define SH 240

typedef struct { uint32_t px[SW * SH]; } canvas;

static inline uint32_t RGB(int r, int g, int b) { return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b; }
uint32_t hexc(const char *s);                     /* "#RRGGBB" */
uint32_t shade(uint32_t c, float k);              /* 颜色乘系数 */

void g_clear(canvas *c, uint32_t col);
void g_rect(canvas *c, float x, float y, float w, float h, uint32_t col, float a);
void g_rrect(canvas *c, float x, float y, float w, float h, float r, uint32_t col, float a);
void g_circle(canvas *c, float cx, float cy, float r, uint32_t col, float a);
void g_ring(canvas *c, float cx, float cy, float r0, float r1, uint32_t col, float a);   /* 圆环 r0..r1 */
void g_poly(canvas *c, const float *xy, int n, uint32_t col, float a);  /* 凸多边形 */
void g_dim(canvas *c, uint32_t col, float a);                           /* 整屏盖一层 */

/* 文字：x,y = 文字框左上角；返回宽度。scale 用于鱼眼字母（双线性缩放）。align: 0 左 1 中 2 右 */
int  g_text_w(const lv_font *f, const char *s);
int  g_text(canvas *c, const lv_font *f, float x, float y, const char *s, uint32_t col, float a, int align);
void g_glyph_scaled(canvas *c, const lv_font *f, int cp, float cx, float cy, float scale, uint32_t col, float a);  /* 以 (cx,cy) 为中心 */
int  g_text_fit(canvas *c, const lv_font *f, float x, float y, float maxw, const char *s, uint32_t col, float a, int align);  /* 太长加 … */

/* 32x32 RGBA 图标（NDS banner），缩放到 w x h，最近邻 */
void g_icon(canvas *c, const uint32_t *argb32x32, float x, float y, float w, float h, float a);
void g_image_fill(canvas *c, const uint32_t *src, int iw, int ih, float x, float y, float w, float h, float r, float a);
/* 任意多边形（多条轮廓，奇偶规则），4 倍纵向超采样抗锯齿；pts 为 short 坐标，按 sx,sy 缩放并平移 */
void g_shape(canvas *c, const short *pts, const int *start, int ncont, float ox, float oy, float sc, uint32_t col, float a);
/* 自动换行，返回用掉的行数 */
int  g_text_wrap(canvas *c, const lv_font *f, float x, float y, float maxw, float lh, int maxlines, const char *s, uint32_t col, float a);
extern int g_text_dmg[3];             /* 93：DMG 主题的字用 4 级灰度平滑，见 gfx.c */
extern int g_text_hard;               /* 92：> 0 = 字不做抗锯齿（DMG 主题），值是覆盖率门限 0–255 */
int  cjk_initial(int cp);                 /* 中日韩字的"首字母"（拼音 / 罗马字），没有返回 0 */
int  g_utf8_next(const char **s);
