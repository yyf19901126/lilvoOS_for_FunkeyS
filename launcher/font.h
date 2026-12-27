#pragma once
typedef struct { int cp, w, h, ox, oy, adv, off; } lv_glyph;   /* ox/oy：位图相对于笔位置（基线上方 ascent）的偏移 */
typedef struct { int height, ascent, n; const lv_glyph *g; const unsigned char *bm; } lv_font;
extern const lv_font f9b, f10b, f11b, f12b, f13x, f16x, f24x, f96x;
