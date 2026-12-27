// gfx.c —— 软件绘图实现
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "gfx.h"

uint32_t hexc(const char *s) { if (*s == '#') s++; return (uint32_t)strtoul(s, 0, 16) & 0xffffff; }
uint32_t shade(uint32_t c, float k) {
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    r = (int)(r * k + .5f); g = (int)(g * k + .5f); b = (int)(b * k + .5f);
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    return RGB(r, g, b);
}
static inline void blend(uint32_t *d, uint32_t c, float a) {
    if (a <= 0.f) return;
    if (a >= 0.999f) { *d = c; return; }
    int ia = (int)(a * 256.f), na = 256 - ia; uint32_t o = *d;
    uint32_t r = ((((o >> 16) & 255) * na + ((c >> 16) & 255) * ia) >> 8);
    uint32_t g = ((((o >> 8) & 255) * na + ((c >> 8) & 255) * ia) >> 8);
    uint32_t b = (((o & 255) * na + (c & 255) * ia) >> 8);
    *d = (r << 16) | (g << 8) | b;
}
void g_clear(canvas *c, uint32_t col) { for (int i = 0; i < SW * SH; i++) c->px[i] = col; }
void g_dim(canvas *c, uint32_t col, float a) { for (int i = 0; i < SW * SH; i++) blend(&c->px[i], col, a); }

/* 覆盖率：像素 [px,px+1) 与 [x0,x1) 的重叠 */
static inline float cov(float p, float a0, float a1) { float l = p > a0 ? p : a0, r = p + 1 < a1 ? p + 1 : a1; return r > l ? r - l : 0; }

void g_rect(canvas *c, float x, float y, float w, float h, uint32_t col, float a) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y), x1 = (int)ceilf(x + w), y1 = (int)ceilf(y + h);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > SW) x1 = SW; if (y1 > SH) y1 = SH;
    for (int j = y0; j < y1; j++) {
        float cy = cov(j, y, y + h);
        for (int i = x0; i < x1; i++) blend(&c->px[j * SW + i], col, a * cy * cov(i, x, x + w));
    }
}
void g_rrect(canvas *c, float x, float y, float w, float h, float r, uint32_t col, float a) {
    if (r > w / 2) r = w / 2; if (r > h / 2) r = h / 2;
    if (r < 0.5f) { g_rect(c, x, y, w, h, col, a); return; }
    int x0 = (int)floorf(x), y0 = (int)floorf(y), x1 = (int)ceilf(x + w), y1 = (int)ceilf(y + h);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > SW) x1 = SW; if (y1 > SH) y1 = SH;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float px = i + .5f, py = j + .5f;
        float qx = px < x + r ? x + r - px : px > x + w - r ? px - (x + w - r) : 0;
        float qy = py < y + r ? y + r - py : py > y + h - r ? py - (y + h - r) : 0;
        float k;
        if (qx > 0 && qy > 0) { float d = sqrtf(qx * qx + qy * qy); k = r + .5f - d; if (k > 1) k = 1; if (k < 0) k = 0; }
        else k = cov(i, x, x + w) * cov(j, y, y + h);
        blend(&c->px[j * SW + i], col, a * k);
    }
}
void g_ring(canvas *c, float cx, float cy, float r0, float r1, uint32_t col, float a) {
    int x0 = (int)(cx - r1 - 1), x1 = (int)(cx + r1 + 2), y0 = (int)(cy - r1 - 1), y1 = (int)(cy + r1 + 2);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > SW) x1 = SW; if (y1 > SH) y1 = SH;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
        float dx = i + .5f - cx, dy = j + .5f - cy, d = sqrtf(dx * dx + dy * dy);
        float k1 = r1 + .5f - d, k0 = d - (r0 - .5f);
        if (k1 > 1) k1 = 1; if (k0 > 1) k0 = 1; if (r0 <= 0) k0 = 1;
        float k = k1 < k0 ? k1 : k0; if (k > 0) blend(&c->px[j * SW + i], col, a * k);
    }
}
void g_circle(canvas *c, float cx, float cy, float r, uint32_t col, float a) { g_ring(c, cx, cy, 0, r, col, a); }

void g_poly(canvas *c, const float *xy, int n, uint32_t col, float a) {
    float ymin = 1e9f, ymax = -1e9f;
    for (int i = 0; i < n; i++) { if (xy[2 * i + 1] < ymin) ymin = xy[2 * i + 1]; if (xy[2 * i + 1] > ymax) ymax = xy[2 * i + 1]; }
    int j0 = (int)ceilf(ymin - .5f), j1 = (int)floorf(ymax - .5f);
    if (j0 < 0) j0 = 0; if (j1 > SH - 1) j1 = SH - 1;
    for (int j = j0; j <= j1; j++) {
        float py = j + .5f, xl = 1e9f, xr = -1e9f;
        for (int i = 0; i < n; i++) {
            float ax = xy[2 * i], ay = xy[2 * i + 1], bx = xy[2 * ((i + 1) % n)], by = xy[2 * ((i + 1) % n) + 1];
            if ((ay <= py && by > py) || (by <= py && ay > py)) {
                float x = ax + (py - ay) * (bx - ax) / (by - ay);
                if (x < xl) xl = x; if (x > xr) xr = x;
            }
        }
        if (xr < xl) continue;
        int i0 = (int)floorf(xl), i1 = (int)ceilf(xr);
        if (i0 < 0) i0 = 0; if (i1 > SW) i1 = SW;
        for (int i = i0; i < i1; i++) blend(&c->px[j * SW + i], col, a * cov(i, xl, xr));
    }
}

static const lv_glyph *glyph(const lv_font *f, int cp) {
    for (int i = 0; i < f->n; i++) if (f->g[i].cp == cp) return &f->g[i];
    return 0;
}
/* ---------- 中日韩字形（游戏名用）：/opt/fkds/share/lilvo-cjk.bin，mmap，用到的页才读进内存 ---------- */
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
typedef struct { uint32_t cp; uint8_t w, h; int8_t ox, oy; uint8_t adv, ini; uint16_t pad; uint32_t off; } __attribute__((packed)) cjk_ent;
typedef struct { int px, ascent, n; const cjk_ent *tab; const uint8_t *bm; } cjk_size;
static cjk_size CJK[4]; static int ncjk = -1;
static void cjk_load(void) {
    ncjk = 0;
    const char *p = getenv("LILVO_CJK"); if (!p) p = "/opt/fkds/share/lilvo-zh.bin";      /* 24：14 / 18 / 24 px 三个字号 */
    int fd = open(p, O_RDONLY); if (fd < 0) return;
    struct stat st; if (fstat(fd, &st) || st.st_size < 12) { close(fd); return; }
    const uint8_t *m = mmap(0, st.st_size, PROT_READ, MAP_SHARED, fd, 0); close(fd);
    if (m == MAP_FAILED || memcmp(m, "LVCJK1", 6)) return;
    uint32_t ns; memcpy(&ns, m + 8, 4); if (ns > 4) ns = 4;
    for (uint32_t i = 0; i < ns; i++) {
        const uint8_t *d = m + 12 + 16 * i; uint16_t px, asc; uint32_t n, ot, ob;
        memcpy(&px, d, 2); memcpy(&asc, d + 2, 2); memcpy(&n, d + 4, 4); memcpy(&ot, d + 8, 4); memcpy(&ob, d + 12, 4);
        CJK[i] = (cjk_size){ px, asc, (int)n, (const cjk_ent *)(m + ot), m + ob };
    }
    ncjk = (int)ns;
}
static const cjk_ent *cjk_find(const cjk_size *s, int cp) {
    int lo = 0, hi = s->n - 1;
    while (lo <= hi) { int mid = (lo + hi) / 2; uint32_t c = s->tab[mid].cp; if (c == (uint32_t)cp) return &s->tab[mid]; if (c < (uint32_t)cp) lo = mid + 1; else hi = mid - 1; }
    return 0;
}
int cjk_initial(int cp) {
    if (ncjk < 0) cjk_load();
    if (!ncjk) return 0;
    const cjk_ent *e = cjk_find(&CJK[0], cp); return e ? e->ini : 0;
}
typedef struct { int w, h, ox, oy, adv, bpp; const unsigned char *bm; } gl_t;
static int get_gl(const lv_font *f, int cp, gl_t *o) {
    const lv_glyph *g = glyph(f, cp);
    if (g) { *o = (gl_t){ g->w, g->h, g->ox, g->oy, g->adv, 8, f->bm + g->off }; return 1; }
    if (cp >= 0x2000) {
        if (ncjk < 0) cjk_load();
        if (ncjk > 0) {
            const cjk_size *s = &CJK[ncjk > 2 && f->height >= 30 ? 2 : ncjk > 1 && f->height >= 21 ? 1 : 0];
            const cjk_ent *e = cjk_find(s, cp); if (!e && s == &CJK[2]) e = cjk_find(s = &CJK[1], cp);
            if (e) { *o = (gl_t){ e->w, e->h, e->ox, e->oy + (f->ascent - s->ascent) + (s != &CJK[2]), e->adv, 4, s->bm + e->off }; return 1; }
        }
    }
    g = glyph(f, '?');
    if (g) { *o = (gl_t){ g->w, g->h, g->ox, g->oy, g->adv, 8, f->bm + g->off }; return 1; }
    return 0;
}
static inline int gl_px(const gl_t *g, int i, int j) {
    if (g->bpp == 8) return g->bm[j * g->w + i];
    uint8_t b = g->bm[j * ((g->w + 1) / 2) + i / 2]; return ((i & 1) ? b & 15 : b >> 4) * 17;
}
/* UTF-8 解码 */
static int u8next(const char **s) {
    const unsigned char *p = (const unsigned char *)*s; int cp;
    if (*p < 0x80) { cp = *p; *s += 1; }
    else if ((*p >> 5) == 6 && p[1]) { cp = ((*p & 31) << 6) | (p[1] & 63); *s += 2; }
    else if ((*p >> 4) == 14 && p[1] && p[2]) { cp = ((*p & 15) << 12) | ((p[1] & 63) << 6) | (p[2] & 63); *s += 3; }
    else if ((*p >> 3) == 30 && p[1] && p[2] && p[3]) { cp = ((*p & 7) << 18) | ((p[1] & 63) << 12) | ((p[2] & 63) << 6) | (p[3] & 63); *s += 4; }
    else { cp = '?'; *s += 1; while ((**s & 0xC0) == 0x80) (*s)++; }
    return cp;
}
int g_utf8_next(const char **s) { return u8next(s); }
/* 24：9–11 号字里只要有汉字（14 px），西文和数字也换成 12 号，不然一大一小。dy = 换字号后补的上移 */
static const lv_font *mixed(const lv_font *f, const char *s, float *dy) {
    if (f != &f9b && f != &f10b && f != &f11b) return f;
    for (const char *p = s; *p; p++) if ((unsigned char)*p >= 0xE3) { if (dy) *dy = f == &f9b ? -2 : -1; return &f12b; }
    return f;
}
int g_text_w(const lv_font *f, const char *s) {
    f = mixed(f, s, 0); int w = 0; gl_t g; while (*s) if (get_gl(f, u8next(&s), &g)) w += g.adv; return w;
}
/* 92：DMG 主题整帧只有 4 级绿，抗锯齿的字边缘会被量化成和底色差不多的浅绿，字看起来又细又虚。
   g_text_hard > 0 时字不做抗锯齿：覆盖率到这个值（0–255）的像素整个涂上，不到的不画。启动器在主题是 DMG 滤镜时打开。 */
int g_text_hard;
/* 93：DMG 主题的字用 4 级灰度做平滑（Game Boy 本来就有 4 级）。g_text_dmg = { t1, t2, t3 }（覆盖率 0–255，t1 > t2 > t3）：
   覆盖率 ≥ t1 的像素整个涂上；t2–t1 涂 65%；t3–t2 涂 40%；更低不画。65% / 40% 是按 DMG 滤镜的亮度分档取的：
   黑字在浅底上分别落在"深绿"和"浅绿"两档，浅字在黑底上反过来，所以边缘有一到两级过渡。t1 = 0 时不用这个办法。 */
int g_text_dmg[3];
int g_text(canvas *c, const lv_font *f, float x, float y, const char *s, uint32_t col, float a, int align) {
    int w = g_text_w(f, s); { float dy = 0; f = mixed(f, s, &dy); y += dy; }
    int px = (int)lroundf(align == 1 ? x - w / 2.f : align == 2 ? x - w : x), py = (int)lroundf(y);
    gl_t g;
    while (*s) {
        if (!get_gl(f, u8next(&s), &g)) continue;
        for (int j = 0; j < g.h; j++) {
            int yy = py + g.oy + j; if (yy < 0 || yy >= SH) continue;
            for (int i = 0; i < g.w; i++) {
                int xx = px + g.ox + i; if (xx < 0 || xx >= SW) continue;
                int v = gl_px(&g, i, j);
                if (g_text_dmg[0]) v = v >= g_text_dmg[0] ? 255 : v >= g_text_dmg[1] ? 166 : v >= g_text_dmg[2] ? 102 : 0;
                else if (g_text_hard) v = v >= g_text_hard ? 255 : 0;
                if (v) blend(&c->px[yy * SW + xx], col, a * v / 255.f);
            }
        }
        px += g.adv;
    }
    return w;
}
int g_text_fit(canvas *c, const lv_font *f, float x, float y, float maxw, const char *s, uint32_t col, float a, int align) {
    if (g_text_w(f, s) <= maxw) return g_text(c, f, x, y, s, col, a, align);
    char buf[256]; int n = (int)strlen(s); if (n > 250) n = 250;
    while (n > 0) {
        memcpy(buf, s, n); buf[n] = 0;
        while (n > 0 && (buf[n - 1] & 0xC0) == 0x80) buf[--n] = 0;    /* 不截断 UTF-8 */
        if (n > 0 && (buf[n - 1] & 0xC0) == 0xC0) buf[--n] = 0;
        while (n > 0 && buf[n - 1] == ' ') buf[--n] = 0;
        strcat(buf, "\xE2\x80\xA6");
        if (g_text_w(f, buf) <= maxw) break;
        n--;
    }
    return g_text(c, f, x, y, buf, col, a, align);
}
void g_glyph_scaled(canvas *c, const lv_font *f, int cp, float cx, float cy, float scale, uint32_t col, float a) {
    const lv_glyph *g = glyph(f, cp); if (!g || !g->w) return;
    float w = g->w * scale, h = g->h * scale, x0 = cx - w / 2, y0 = cy - h / 2;
    int i0 = (int)floorf(x0), i1 = (int)ceilf(x0 + w), j0 = (int)floorf(y0), j1 = (int)ceilf(y0 + h);
    for (int j = j0; j < j1; j++) {
        if (j < 0 || j >= SH) continue;
        for (int i = i0; i < i1; i++) {
            if (i < 0 || i >= SW) continue;
            float u = (i + .5f - x0) / scale - .5f, v = (j + .5f - y0) / scale - .5f;
            int ui = (int)floorf(u), vi = (int)floorf(v); float fu = u - ui, fv = v - vi;
            float s = 0;
            for (int dj = 0; dj < 2; dj++) for (int di = 0; di < 2; di++) {
                int uu = ui + di, vv = vi + dj;
                if (uu < 0 || vv < 0 || uu >= g->w || vv >= g->h) continue;
                s += f->bm[g->off + vv * g->w + uu] * (di ? fu : 1 - fu) * (dj ? fv : 1 - fv);
            }
            if (s > 0) blend(&c->px[j * SW + i], col, a * s / 255.f);
        }
    }
}
void g_icon(canvas *c, const uint32_t *src, float x, float y, float w, float h, float a) {
    int i0 = (int)floorf(x), j0 = (int)floorf(y), i1 = (int)ceilf(x + w), j1 = (int)ceilf(y + h);
    for (int j = j0; j < j1; j++) {
        if (j < 0 || j >= SH) continue;
        int v = (int)((j + .5f - y) * 32 / h); if (v < 0 || v > 31) continue;
        for (int i = i0; i < i1; i++) {
            if (i < 0 || i >= SW) continue;
            int u = (int)((i + .5f - x) * 32 / w); if (u < 0 || u > 31) continue;
            uint32_t p = src[v * 32 + u]; if (!(p >> 24)) continue;
            blend(&c->px[j * SW + i], p & 0xffffff, a);
        }
    }
}

static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return x < y ? -1 : x > y; }
void g_shape(canvas *c, const short *pts, const int *start, int ncont, float ox, float oy, float sc, uint32_t col, float a) {
    float ymin = 1e9f, ymax = -1e9f; int npt = start[ncont];
    for (int i = 0; i < npt; i++) { float y = oy + pts[2 * i + 1] * sc; if (y < ymin) ymin = y; if (y > ymax) ymax = y; }
    int j0 = (int)floorf(ymin), j1 = (int)ceilf(ymax); if (j0 < 0) j0 = 0; if (j1 > SH) j1 = SH;
    static float acc[SW + 2]; float xs[256];
    for (int j = j0; j < j1; j++) {
        memset(acc, 0, sizeof acc);
        for (int sub = 0; sub < 4; sub++) {
            float py = j + (sub + .5f) / 4.f; int nx = 0;
            for (int ci = 0; ci < ncont; ci++) for (int i = start[ci]; i < start[ci + 1]; i++) {
                int k = i + 1 < start[ci + 1] ? i + 1 : start[ci];
                float ax = ox + pts[2 * i] * sc, ay = oy + pts[2 * i + 1] * sc, bx = ox + pts[2 * k] * sc, by = oy + pts[2 * k + 1] * sc;
                if (((ay <= py && by > py) || (by <= py && ay > py)) && nx < 256) xs[nx++] = ax + (py - ay) * (bx - ax) / (by - ay);
            }
            qsort(xs, nx, sizeof *xs, cmpf);
            for (int q = 0; q + 1 < nx; q += 2) {
                float xl = xs[q], xr = xs[q + 1];
                int i0 = (int)floorf(xl), i1 = (int)ceilf(xr); if (i0 < 0) i0 = 0; if (i1 > SW) i1 = SW;
                for (int i = i0; i < i1; i++) acc[i] += cov(i, xl, xr) / 4.f;
            }
        }
        for (int i = 0; i < SW; i++) if (acc[i] > 0) blend(&c->px[j * SW + i], col, a * (acc[i] > 1 ? 1 : acc[i]));
    }
}
int g_text_wrap(canvas *c, const lv_font *f, float x, float y, float maxw, float lh, int maxlines, const char *s, uint32_t col, float a) {
    /* 按字符量宽度；空格处或中日韩字后面可以断行 */
    if (mixed(f, s, 0) != f) { f = &f12b; y -= 1; lh += 2; }
    int lines = 0;
    while (*s && lines < maxlines) {
        const char *p = s, *brk = 0; float w = 0; gl_t g;
        while (*p) {
            const char *q = p; int cp = u8next(&q);
            float cw = get_gl(f, cp, &g) ? g.adv : 0;
            if (w + cw > maxw && p > s) break;
            w += cw; p = q;
            if (cp == ' ' || cp >= 0x2E80) brk = p;
        }
        const char *end = *p && brk ? brk : p;
        char line[512]; int n = (int)(end - s); if (n > 511) n = 511; memcpy(line, s, n); line[n] = 0;
        while (n > 0 && line[n - 1] == ' ') line[--n] = 0;
        if (lines == maxlines - 1 && *end) g_text_fit(c, f, x, y + lines * lh, maxw, s, col, a, 0);
        else g_text(c, f, x, y + lines * lh, line, col, a, 0);
        s = end; while (*s == ' ') s++;
        lines++;
    }
    return lines;
}
/* 图片填满矩形（等比放大、多出来的裁掉，居中），圆角 r，双线性取样。封面用（2026-10-23） */
void g_image_fill(canvas *c, const uint32_t *src, int iw, int ih, float x, float y, float w, float h, float r, float a) {
    float k = fmaxf(w / iw, h / ih), sw = w / k, sh = h / k, sx0 = (iw - sw) / 2, sy0 = (ih - sh) / 2;
    int i0 = (int)floorf(x), j0 = (int)floorf(y), i1 = (int)ceilf(x + w), j1 = (int)ceilf(y + h);
    if (i0 < 0) i0 = 0; if (j0 < 0) j0 = 0; if (i1 > SW) i1 = SW; if (j1 > SH) j1 = SH;
    for (int j = j0; j < j1; j++) for (int i = i0; i < i1; i++) {
        float px = i + .5f, py = j + .5f, cov = 1;
        /* 覆盖率：矩形边缘 + 圆角 */
        cov *= fminf(1, fmaxf(0, px - x + .5f)) * fminf(1, fmaxf(0, x + w - px + .5f)) * fminf(1, fmaxf(0, py - y + .5f)) * fminf(1, fmaxf(0, y + h - py + .5f));
        if (r > 0) {
            float cx = px < x + r ? x + r : px > x + w - r ? x + w - r : px, cy = py < y + r ? y + r : py > y + h - r ? y + h - r : py;
            float d = sqrtf((px - cx) * (px - cx) + (py - cy) * (py - cy)); cov *= fminf(1, fmaxf(0, r - d + .5f));
        }
        if (cov <= 0) continue;
        float u = sx0 + (px - x) / k - .5f, v = sy0 + (py - y) / k - .5f;
        int u0 = (int)floorf(u), v0 = (int)floorf(v); float fu = u - u0, fv = v - v0;
        float R = 0, G2 = 0, B = 0;
        for (int q = 0; q < 4; q++) {
            int uu = u0 + (q & 1), vv = v0 + (q >> 1); if (uu < 0) uu = 0; if (vv < 0) vv = 0; if (uu >= iw) uu = iw - 1; if (vv >= ih) vv = ih - 1;
            uint32_t p = src[vv * iw + uu]; float wt = ((q & 1) ? fu : 1 - fu) * ((q >> 1) ? fv : 1 - fv);
            R += ((p >> 16) & 255) * wt; G2 += ((p >> 8) & 255) * wt; B += (p & 255) * wt;
        }
        blend(&c->px[j * SW + i], ((uint32_t)(R + .5f) << 16) | ((uint32_t)(G2 + .5f) << 8) | (uint32_t)(B + .5f), a * cov);
    }
}
