// 21：LILVO S 用。从 DS Micro 的 model3d.c（s110）搬来：去掉 NDS，画布中心和上下位置可调，其余没动。
// model3d.c —— 上屏的低多边形主机模型（2026-10-25 第二版，更新包 43）
//
// 第一版只能用长方体拼，同类掌机分不出来、PS1 不像。第二版：
//   * 模型按真机尺寸（毫米）建，件可以是"圆角长方体"（每个角单独的圆角，正反面可以倒角）、圆柱（按键、PS1 光盘盖）、
//     任意凸多边形挤出（斜面），并且能在面内旋转（GB 的斜按键、喇叭孔）。
//   * 画法：三角形 + 深度缓冲，2×2 超采样后再缩小（边缘抗锯齿），整体按透明度叠到屏幕上。
//     不再需要按件排序，贴在表面的细节也不会闪。
//   * 屏幕是"自发光"的颜色，转到侧面也不会变得很暗。
// 每个平台的三角形在 model_init 里一次生成（NDS 的盖子在生成时就转好角度）。
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "sl.h"
#include "model3d.h"

typedef struct { float v[3][3], n[3]; uint32_t col; } tri;     /* col 第 24 位 = 自发光（屏幕） */
typedef struct { float a[3], b[3], n1[3], n2[3]; int two, feat; } edge;   /* 64：全息线框用的边（两个相邻面的法线） */
typedef struct { int kind; float w, h, zoom; int nt, cap; tri *t; int ne; edge *e; } model;  /* kind 0 = DS，1 = 掌机，2 = 家用机；w / h 用于缩放 */
#define GLOW 0x1000000u

static model M[NPLAT];
static model *cur;
static float US;                                                   /* 毫米 → 模型单位 */
static int lid_on; static float lid_py, lid_pz, lid_ca, lid_sa;  /* 生成时的盖子旋转（绕 x 轴） */

/* ---------------- 生成 ---------------- */
static void put_tri(const float *a, const float *b, const float *c, uint32_t col, const float *ctr) {
    float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
    float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); if (l < 1e-6f) return;
    n[0] /= l; n[1] /= l; n[2] /= l;
    float m[3] = { (a[0] + b[0] + c[0]) / 3 - ctr[0], (a[1] + b[1] + c[1]) / 3 - ctr[1], (a[2] + b[2] + c[2]) / 3 - ctr[2] };
    if (m[0] * n[0] + m[1] * n[1] + m[2] * n[2] < 0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
    if (cur->nt == cur->cap) { cur->cap = cur->cap ? cur->cap * 2 : 256; cur->t = realloc(cur->t, cur->cap * sizeof(tri)); }
    tri *t = &cur->t[cur->nt++];
    const float *s[3] = { a, b, c };
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) t->v[i][j] = s[i][j];
    for (int j = 0; j < 3; j++) t->n[j] = n[j];
    t->col = col;
}
/* 轴：0 = 沿 z 挤出（轮廓在 x-y 平面，正面朝 +z），1 = 沿 y（轮廓在 x-z，v 向后 = -z，顶面朝 +y），2 = 沿 x（轮廓在 z-y，u = z） */
static void map(int ax, float u, float v, float w, float *o) {
    float x, y, z;
    if (ax == 0) { x = u; y = v; z = w; } else if (ax == 1) { x = u; y = w; z = -v; } else { x = w; y = v; z = u; }
    if (lid_on) { float ry = y - lid_py, rz = z - lid_pz; y = lid_py + ry * lid_ca - rz * lid_sa; z = lid_pz + ry * lid_sa + rz * lid_ca; }
    o[0] = x * US; o[1] = y * US; o[2] = z * US;
}
#define MAXP 96
/* 去掉重合的相邻点 */
static int dedup(float *p, int n) {
    int m = 0;
    for (int i = 0; i < n; i++) {
        float *q = &p[2 * i], *last = m ? &p[2 * (m - 1)] : 0;
        if (last && fabsf(q[0] - last[0]) < 1e-4f && fabsf(q[1] - last[1]) < 1e-4f) continue;
        p[2 * m] = q[0]; p[2 * m + 1] = q[1]; m++;
    }
    if (m > 1 && fabsf(p[0] - p[2 * (m - 1)]) < 1e-4f && fabsf(p[1] - p[2 * (m - 1) + 1]) < 1e-4f) m--;
    return m;
}
/* 凸多边形向内缩 b（逆时针） */
static void inset(const float *p, int n, float b, float *o) {
    for (int i = 0; i < n; i++) {
        const float *a = &p[2 * ((i + n - 1) % n)], *c = &p[2 * i], *d = &p[2 * ((i + 1) % n)];
        float e1x = c[0] - a[0], e1y = c[1] - a[1], e2x = d[0] - c[0], e2y = d[1] - c[1];
        float l1 = sqrtf(e1x * e1x + e1y * e1y), l2 = sqrtf(e2x * e2x + e2y * e2y);
        float n1x = -e1y / l1, n1y = e1x / l1, n2x = -e2y / l2, n2y = e2x / l2;         /* 左法线 = 向内 */
        float bx = n1x + n2x, by = n1y + n2y, bl = sqrtf(bx * bx + by * by);
        if (bl < 1e-5f) { o[2 * i] = c[0] + n1x * b; o[2 * i + 1] = c[1] + n1y * b; continue; }
        bx /= bl; by /= bl; float k = b / (bx * n1x + by * n1y);
        o[2 * i] = c[0] + bx * k; o[2 * i + 1] = c[1] + by * k;
    }
}
/* 61：bev_lo_off = 1 时 w0 那一端（沿 y 挤出时是底面）不倒角——底面的倒角从正面看像多了一层深色的边 */
static int bev_lo_off;
/* 把凸多边形 p（逆时针，n 个点）沿轴挤出：w 从 w0 到 w1；bev = 两个端面的倒角 */
static void extrude(int ax, const float *pin, int n, float w0, float w1, float bev, uint32_t col) {
    float p[2 * MAXP], q[2 * MAXP]; memcpy(p, pin, sizeof(float) * 2 * n); n = dedup(p, n); if (n < 3) return;
    float cu = 0, cv = 0; for (int i = 0; i < n; i++) { cu += p[2 * i]; cv += p[2 * i + 1]; } cu /= n; cv /= n;
    float ctr[3]; map(ax, cu, cv, (w0 + w1) / 2, ctr);
    if (bev > (w1 - w0) / 2) bev = (w1 - w0) / 2;
    if (bev > 0) inset(p, n, bev, q); else memcpy(q, p, sizeof(float) * 2 * n);
    float A[3], B[3], Cc[3], Dd[3]; int lo = bev > 0 && !bev_lo_off;
    for (int s = 0; s < 2; s++) {                                   /* 两个端面：扇形三角 */
        float w = s ? w1 : w0; const float *e = s || lo ? q : p;
        for (int i = 1; i + 1 < n; i++) { map(ax, e[0], e[1], w, A); map(ax, e[2 * i], e[2 * i + 1], w, B); map(ax, e[2 * i + 2], e[2 * i + 3], w, Cc); put_tri(A, B, Cc, col, ctr); }
    }
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float wa = w0 + (lo ? bev : 0), wb = w1 - bev;
        map(ax, p[2 * i], p[2 * i + 1], wa, A); map(ax, p[2 * j], p[2 * j + 1], wa, B); map(ax, p[2 * j], p[2 * j + 1], wb, Cc); map(ax, p[2 * i], p[2 * i + 1], wb, Dd);
        if (wb > wa) { put_tri(A, B, Cc, col, ctr); put_tri(A, Cc, Dd, col, ctr); }
        if (bev > 0) for (int s = lo ? 0 : 1; s < 2; s++) {          /* 倒角斜面 */
            float wo = s ? wb : wa, wi = s ? w1 : w0;
            map(ax, p[2 * i], p[2 * i + 1], wo, A); map(ax, p[2 * j], p[2 * j + 1], wo, B); map(ax, q[2 * j], q[2 * j + 1], wi, Cc); map(ax, q[2 * i], q[2 * i + 1], wi, Dd);
            put_tri(A, B, Cc, col, ctr); put_tri(A, Cc, Dd, col, ctr);
        }
    }
}
/* 圆角矩形轮廓：中心 (cu,cv)，宽高 w,h，四角圆角 r[0] 右上、r[1] 左上、r[2] 左下、r[3] 右下；面内旋转 ang（弧度） */
static int rrect(float cu, float cv, float w, float h, const float *r, float ang, float *o) {
    static const float sx[4] = { 1, -1, -1, 1 }, sy[4] = { 1, 1, -1, -1 };
    int n = 0; float ca = cosf(ang), sa = sinf(ang);
    for (int k = 0; k < 4; k++) {
        float rr = fminf(r[k], fminf(w, h) / 2); int seg = rr <= 0 ? 0 : rr < 1.6f ? 2 : rr < 5 ? 3 : rr < 14 ? 4 : 6;
        float ox = sx[k] * (w / 2 - rr), oy = sy[k] * (h / 2 - rr), a0 = k * (float)M_PI / 2;
        for (int s = 0; s <= seg; s++) {
            float a = a0 + (seg ? s * (float)M_PI / 2 / seg : 0), x = ox + rr * cosf(a), y = oy + rr * sinf(a);
            o[2 * n] = cu + x * ca - y * sa; o[2 * n + 1] = cv + x * sa + y * ca; n++;
        }
    }
    return n;
}
/* 常用：圆角长方体（四角同一个圆角 r 或分别给），中心 (u,v,w)，轮廓 sw×sh，厚 d */
static void rb4(int ax, float u, float v, float w, float sw, float sh, float d, float r0, float r1, float r2, float r3, float bev, float ang, const char *col) {
    float p[2 * MAXP], r[4] = { r0, r1, r2, r3 }; int n = rrect(u, v, sw, sh, r, ang, p);
    extrude(ax, p, n, w - d / 2, w + d / 2, bev, hexc(col));
}
static void rb(int ax, float u, float v, float w, float sw, float sh, float d, float r, float bev, const char *col) { rb4(ax, u, v, w, sw, sh, d, r, r, r, r, bev, 0, col); }
static void rba(int ax, float u, float v, float w, float sw, float sh, float d, float r, float ang, const char *col) { rb4(ax, u, v, w, sw, sh, d, r, r, r, r, 0, ang, col); }
static void cyl(int ax, float u, float v, float w, float dia, float d, float bev, const char *col) { rb(ax, u, v, w, dia, dia, d, dia / 2, bev, col); }
static void glow(int ax, float u, float v, float w, float sw, float sh, float d, float r, const char *col) {
    float p[2 * MAXP], rr[4] = { r, r, r, r }; int n = rrect(u, v, sw, sh, rr, 0, p);
    extrude(ax, p, n, w - d / 2, w + d / 2, 0, hexc(col) | GLOW);
}
/* 十字键：贴在 ax 面上（w = 面的位置，向外凸 h） */
static void dpad(int ax, float u, float v, float w, float s, float arm, float h, const char *col) {
    rb(ax, u, v, w + h / 2, s, arm, h, .8f, .5f, col); rb(ax, u, v, w + h / 2, arm, s, h, .8f, .5f, col);
    cyl(ax, u, v, w + h + .1f, arm * .55f, .2f, 0, "#2A2B30");
}
static void begin(int p, int kind, float wmm, float hmm, float unit) { cur = &M[p]; cur->kind = kind; US = unit; cur->w = wmm * unit; cur->h = hmm * unit; cur->zoom = 1; lid_on = 0; bev_lo_off = 0; }

/* ---------------- 各平台（单位：毫米，参照真机尺寸） ---------------- */
#define DK "#2B2C31"
static void m_gba(void) {                         /* GBA（靛蓝）：正面外形按 GBA 图标轮廓（144.5 × 83.5），整块挤出、边缘倒角；L/R 是左右上角的灰色块 */
    const float W = 144.5f, H = 83.5f;
    begin(P_GBA, 1, W, H, 1.6f / W);
    const char *B = "#5D52B4", *GR = "#C9C8C4";
    static const float OUT[] = { -72.2f, -20.9f, -70.6f, -24.9f, -68.2f, -28.1f, -61.8f, -32.1f, -32.1f, -38.5f, -28.1f, -39.3f, -24.1f, -40.1f, -19.3f, -40.9f, -12, -41.7f,
        12, -41.7f, 19.3f, -40.9f, 24.1f, -40.1f, 28.9f, -39.3f, 61.8f, -32.1f, 65, -30.5f, 68.2f, -28.1f, 70.6f, -24.9f, 72.2f, -20.9f, 72.2f, -11.2f, 69.8f, 18.5f,
        69, 28.1f, 68.2f, 34.5f, 65.8f, 36.9f, 55.4f, 39.3f, 50.6f, 40.1f, 40.9f, 41.7f, -40.9f, 41.7f, -50.6f, 40.1f, -55.4f, 39.3f, -60.2f, 38.5f, -64.2f, 37.7f,
        -67.4f, 35.3f, -69, 26.5f, -71.4f, -1.6f, -72.2f, -11.2f };
    extrude(0, OUT, sizeof OUT / sizeof OUT[0] / 2, -9, 9, 2.4f, hexc(B));
    { float L[] = { -68.6f, 28.6f, -44, 38.8f, -40.9f, 41.9f, -50.6f, 40.3f, -55.4f, 39.5f, -60.2f, 38.7f, -64.2f, 37.9f, -67.5f, 35.4f, -69.1f, 29.6f };   /* L */
      for (int i = 0; i < 9; i++) { L[2 * i] = -56 + (L[2 * i] + 56) * 1.05f; L[2 * i + 1] = 34 + (L[2 * i + 1] - 34) * 1.05f; }   /* 比机身大一圈，侧面不穿模 */
      extrude(0, L, 9, -9.5f, 9.4f, 1.2f, hexc(GR));
      for (int i = 0; i < 9; i++) L[2 * i] = -L[2 * i];
      float R[18]; for (int i = 0; i < 9; i++) { R[2 * i] = L[2 * (8 - i)]; R[2 * i + 1] = L[2 * (8 - i) + 1]; }                  /* 镜像后倒序，保持逆时针 */
      extrude(0, R, 9, -9.5f, 9.4f, 1.2f, hexc(GR)); }
    const float z = 9;
    rb4(0, .4f, .4f, z + .3f, 78, 65, .6f, 6, 6, 16, 16, 0, 0, "#1E1F23");     /* 黑色镜片（下面两角更圆） */
    glow(0, 0, 4.5f, z + .7f, 64, 41, .4f, .5f, "#8FB8F0");
    rb(0, -2, -24, z + .7f, 36, 3.6f, .3f, .6f, 0, "#D9D9DB");                 /* GAME BOY ADVANCE 白字 */
    cyl(0, 47.4f, 28.1f, z + .3f, 3, .5f, 0, "#2A2560");                        /* 电源灯 */
    dpad(0, -53.4f, 8, z, 18.5f, 6.4f, 2.2f, GR);
    cyl(0, 46.6f, 5.2f, z + 1.1f, 9.6f, 2.2f, .8f, GR); cyl(0, 59, 9.6f, z + 1.1f, 9.6f, 2.2f, .8f, GR);             /* B / A */
    cyl(0, -43.4f, -12.4f, z + .6f, 4.6f, 1.2f, .3f, GR); cyl(0, -43.4f, -20.5f, z + .6f, 4.6f, 1.2f, .3f, GR);        /* START / SELECT */
    for (int i = 0; i < 5; i++) rba(0, 51, -8.8f - i * 3.2f, z + .2f, 15, 1.4f, .4f, .7f, -.2f, "#3A3180");          /* 喇叭：5 条斜横条 */
    rb(0, 0, -8, -9.1f, 62, 44, .4f, 3, 0, "#5348A6");                           /* 背面电池盖（平的） */
}
static void m_gbc(void) {                         /* GBC（青绿）：75 × 133 × 27 */
    const float W = 75, H = 133;
    begin(P_GBC, 1, W, H, 1.6f / H);
    const char *B = "#2E9C9A", *B2 = "#26807E";
    rb4(0, 0, 0, 0, W, H, 20, 5, 5, 13, 13, 2, 0, B);
    rb(0, 0, -28, -11.5f, 56, 52, 5, 6, 1.5f, B2);                              /* 电池仓 */
    const float z = 10;
    rb4(0, 0, 33, z + .3f, 64, 52, .6f, 4, 4, 4, 4, 0, 0, "#3A3C42");           /* 屏幕边框 */
    glow(0, 0, 35, z + .7f, 44, 40, .4f, .5f, "#8FB8F0");
    rb(0, 0, 11.5f, z + .7f, 26, 2, .3f, 1, 0, "#5D6070");                     /* 字样 */
    cyl(0, -27, 40, z + .6f, 2.2f, .4f, 0, "#E2504A");                          /* 电源灯 */
    dpad(0, -18, -17, z, 19, 6.4f, 2, DK);
    cyl(0, 22, -12, z + 1, 9, 2, .7f, "#3A3C42"); cyl(0, 10, -20, z + 1, 9, 2, .7f, "#3A3C42");                       /* A / B */
    rba(0, -7, -44, z + .4f, 9, 3.4f, .8f, 1.7f, .45f, "#4A4C52"); rba(0, 6, -44, z + .4f, 9, 3.4f, .8f, 1.7f, .45f, "#4A4C52");   /* SELECT / START */
    for (int i = 0; i < 3; i++) rba(0, 20 + i * 4.5f, -46 + i * 2, z + .2f, 1.8f, 9, .4f, .9f, .45f, "#1F6A68");          /* 喇叭 */
    rb(0, -12, H / 2, 0, 14, 2, 8, .6f, 0, "#3A3C42");                          /* 顶上的红外口 */
}
static void m_gb(void) {                          /* 初代 Game Boy（DMG，灰）：90 × 148 × 32，右下角大圆角 */
    const float W = 90, H = 148;
    begin(P_GB, 1, W, H, 1.6f / H);
    const char *B = "#C4C4BC", *B2 = "#ABABA2";
    rb4(0, 0, 0, 0, W, H, 24, 4, 4, 4, 26, 1.6f, 0, B);
    (void)B2;                                                                    /* 背面纯平 */
    const float z = 12;
    rb4(0, 0, 37, z + .3f, 78, 58, .6f, 3, 3, 3, 16, 0, 0, "#5C5F6E");          /* 屏幕边框（右下角也是大圆角） */
    glow(0, 3, 39, z + .7f, 48, 43, .4f, .4f, "#9AAE52");
    cyl(0, -32, 42, z + .6f, 2.6f, .4f, 0, "#E2504A");                          /* 电源灯 */
    rb(0, -15, 3.5f, z + .4f, 30, 3, .4f, .6f, 0, "#3E4383");                   /* Nintendo GAME BOY 字样 */
    dpad(0, -24, -20, z, 22, 7, 2.2f, "#26272B");
    cyl(0, 27, -14, z + 1.1f, 10, 2.2f, .8f, "#8C1F4E"); cyl(0, 13, -22, z + 1.1f, 10, 2.2f, .8f, "#8C1F4E");          /* A / B */
    rba(0, -8, -48, z + .4f, 11, 3.6f, .8f, 1.8f, .45f, "#8B8D88"); rba(0, 7, -48, z + .4f, 11, 3.6f, .8f, 1.8f, .45f, "#8B8D88");   /* SELECT / START */
    for (int i = 0; i < 6; i++) rba(0, 18 + i * 3.6f, -52 + i * 2.1f, z + .2f, 2, 15, .4f, 1, .52f, "#8A8A82");        /* 6 条斜喇叭孔 */
}
static void m_ngp(void) {                         /* Neo Geo Pocket（参照真机照片）：130 × 80 × 30，方正，左下角圆，左上摇杆 */
    const float W = 130, H = 82;
    begin(P_NGP, 1, W, H, 1.6f / W);
    const char *B = "#454852", *B2 = "#363840";
    rb4(0, 0, 0, 0, W, H, 18, 6, 6, 22, 12, 2, 0, B);
    rb4(0, 0, -2, -10, W - 8, H - 10, 4, 5, 5, 18, 10, 1.5f, 0, B2);
    const float z = 9;
    rb(0, 6, 6, z + .3f, 66, 64, .6f, 2, 0, "#141518");                         /* 方形屏幕框 */
    glow(0, 6, 8, z + .7f, 52, 50, .4f, .4f, "#A9BCC8");
    rb(0, 6, -21, z + .6f, 18, 2.4f, .3f, .6f, 0, "#C9693C");                   /* NEOGEO POCKET 字样（橙） */
    cyl(0, -44, 14, z + .3f, 24, .8f, .2f, "#2A2C33");                          /* 摇杆底座环 */
    cyl(0, -44, 14, z + 2.4f, 15, 4, 1.4f, "#26272D");                          /* 摇杆 */
    rba(0, -49, 34, z + .5f, 9, 3.6f, 1, 1.8f, 0, "#26272D");                   /* POWER */
    cyl(0, -40, 34, z + .3f, 2, .5f, 0, "#C0392B");
    for (int i = 0; i < 5; i++) for (int j = 0; j < 4; j++) if ((i - 2) * (i - 2) + (j - 1.5f) * (j - 1.5f) < 5.5f)      /* 圆形喇叭孔 */
        cyl(0, -49 + i * 3, -16 + j * 3, z + .1f, 1.5f, .3f, 0, "#1E1F24");
    cyl(0, 44, -4, z + 1.2f, 11, 2.4f, .8f, "#26272D"); cyl(0, 57, 3, z + 1.2f, 11, 2.4f, .8f, "#26272D");            /* A / B */
    cyl(0, 57, 26, z + .6f, 5, 1.2f, .4f, "#26272D");                           /* OPTION */
}
static void m_ws(void) {                          /* WonderSwan Color（水晶蓝）：128 × 74.3 × 24.3，左边两组菱形键 */
    const float W = 128, H = 74.3f;
    begin(P_WS, 1, W, H, 1.6f / W);
    const char *B = "#4E7CC0", *B2 = "#3F68A6";
    rb4(0, 0, 0, 0, W, H, 16, 10, 10, 14, 14, 2, 0, B);
    rb4(0, 0, 0, -9, W - 14, H - 12, 6, 8, 8, 10, 10, 2, 0, B2);
    const float z = 8;
    rb(0, 4, 4, z + .3f, 72, 50, .6f, 3, 0, "#22283A");
    glow(0, 4, 5, z + .7f, 60, 38, .4f, .5f, "#B4CC9C");
    for (int k = 0; k < 4; k++) {                                               /* X1–X4（下）和 Y1–Y4（上），各成菱形 */
        float a = k * (float)M_PI / 2;
        cyl(0, -46 + 7 * cosf(a), -10 + 7 * sinf(a), z + .8f, 6, 1.6f, .5f, "#2A3048");
        cyl(0, -46 + 5.5f * cosf(a), 16 + 5.5f * sinf(a), z + .6f, 4.4f, 1.2f, .4f, "#2A3048");
    }
    cyl(0, 44, -10, z + 1, 8.5f, 2, .7f, "#2A3048"); cyl(0, 54, 0, z + 1, 8.5f, 2, .7f, "#2A3048");                  /* A / B */
    cyl(0, 4, -30, z + .4f, 4, .8f, 0, "#8DB0E0");                              /* START */
    for (int i = 0; i < 3; i++) cyl(0, 44 + i * 4, 22, z + .2f, 2, .4f, 0, "#304E80");
}
static void m_lynx(void) {                        /* Atari Lynx II：216 × 89 × 37 */
    const float W = 216, H = 89;
    begin(P_LYNX, 1, W, H, 1.6f / W);
    const char *B = "#6C6E75", *B2 = "#5E6067";
    rb4(0, 0, 0, 0, W, H, 18, 26, 26, 34, 34, 2.4f, 0, B);
    rb4(0, 0, -2, -10, W - 16, H - 12, 6, 22, 22, 28, 28, 2, 0, B2);
    const float z = 9;
    rb(0, 0, 6, z + .3f, 92, 64, .6f, 6, 0, "#1B1C20");                         /* 屏幕框 */
    glow(0, 0, 7, z + .7f, 68, 43, .4f, .5f, "#8FB8F0");
    rb(0, 0, -22, z + .7f, 30, 2.2f, .3f, 1, 0, "#C9563C");                     /* LYNX 字样（橙） */
    dpad(0, -80, 4, z, 26, 8, 2.4f, "#26272B");
    cyl(0, 72, 12, z + 1.2f, 11, 2.4f, .8f, "#26272B"); cyl(0, 86, 0, z + 1.2f, 11, 2.4f, .8f, "#26272B");            /* A / B */
    cyl(0, 72, -14, z + 1.2f, 11, 2.4f, .8f, "#26272B"); cyl(0, 86, -26, z + .6f, 6, 1.2f, .4f, "#26272B");
    rb(0, -54, -30, z + .4f, 9, 4, .8f, 2, 0, "#4A4C55"); rb(0, 54, -30, z + .4f, 9, 4, .8f, 2, 0, "#4A4C55");        /* OPTION 1 / 2 */
    for (int i = 0; i < 5; i++) rb(0, -88 + i * 4, -30, z + .2f, 1.8f, 10, .4f, .9f, 0, "#2A2B30");                   /* 喇叭 */
}
static void m_gg(void) {                          /* Game Gear（参照真机照片）：209 × 113 × 37；黑色梯形亮面镜片、圆形十字键、蓝色 START */
    const float W = 209, H = 113;
    begin(P_GG, 1, W, H, 1.6f / W);
    const char *B = "#3B3C42", *B2 = "#303136";
    rb4(0, 0, 0, 0, W, H, 22, 24, 24, 40, 40, 2.6f, 0, B);
    rb4(0, 0, -3, -11, W - 14, H - 14, 6, 20, 20, 34, 34, 2, 0, B2);
    const float z = 11;
    { float p[] = { -42, -44, 42, -44, 50, -40, 78, 34, 76, 40, 70, 42, -70, 42, -76, 40, -78, 34, -50, -40 };     /* 镜片：上宽下窄的梯形 */
      extrude(0, p, 10, z - .2f, z + .5f, 0, hexc("#141518")); }
    rb(0, 0, 0, z + .8f, 76, 62, .6f, 4, 0, "#5C5D63");                         /* 灰色屏幕框 */
    glow(0, 0, 1, z + 1.2f, 62, 50, .4f, .5f, "#8FB8F0");
    cyl(0, -60, 33, z + .7f, 3.4f, .4f, 0, "#D0453C"); cyl(0, -55, 33, z + .7f, 3.4f, .4f, 0, "#3FA36B"); cyl(0, -50, 33, z + .7f, 3.4f, .4f, 0, "#3D6FC8");   /* 红绿蓝三个点 */
    rb(0, -55, 25, z + .7f, 16, 3, .3f, .6f, 0, "#D8D8DA"); rb(0, -55, 20.5f, z + .7f, 12, 3, .3f, .6f, 0, "#D8D8DA");   /* GAME GEAR 字样 */
    rb(0, 56, 25, z + .7f, 14, 3.2f, .3f, .6f, 0, "#D8D8DA"); rb(0, 58, 19, z + .7f, 18, 1.6f, .3f, .4f, 0, "#3FA36B"); /* SEGA 字样 */
    cyl(0, -82, 6, z + 1.2f, 30, 2.4f, .8f, "#202125");                          /* 圆形十字键 */
    rb(0, -82, 6, z + 2.5f, 20, 4, .4f, .6f, 0, "#34353B"); rb(0, -82, 6, z + 2.5f, 4, 20, .4f, .6f, 0, "#34353B");
    cyl(0, 74, -10, z + 1.2f, 12, 2.4f, .8f, "#202125"); cyl(0, 88, 2, z + 1.2f, 12, 2.4f, .8f, "#202125");          /* 1 / 2 */
    rba(0, 86, 26, z + 1, 10, 7, 2, 3.5f, -.5f, "#3D6FC8");                      /* START（蓝） */
    for (int i = 0; i < 6; i++) for (int j = 0; j < 4; j++) if ((i - 2.5f) * (i - 2.5f) / 7.f + (j - 1.5f) * (j - 1.5f) / 3.f < 1.05f)   /* 左下喇叭孔 */
        cyl(0, -82 + i * 3.4f, -33 + j * 3.4f, z + .1f, 1.6f, .3f, 0, "#1E1F24");
}
static void m_nes(void) {                         /* NES（前插式）：256 宽 × 203 深 × 85 高 */
    const float W = 256, Dp = 203, H = 85;
    begin(P_NES, 2, W, H, 1.5f / W);
    const char *L = "#C9C6BE", *Dk = "#3E3F44";
    rb4(1, 0, 0, H / 2, W, Dp, H, 3, 3, 3, 3, 2, 0, L);                             /* 机身（y 从 0 到 H，下面再整体下移） */
    const float zf = Dp / 2;
    /* 用 z 轴件贴在正面：正面在 z = zf，y 范围 0..H */
    rb(0, 0, 21, zf + .5f, W - 6, 40, 1, 1.5f, 0, Dk);                          /* 下半深灰带 */
    rb(0, -30, 62, zf + .4f, 172, 36, .8f, 1.5f, 0, "#7E7B74");                 /* 卡带门的缝 */
    rb(0, -30, 62, zf + 1, 168, 32, 1.4f, 1, .4f, "#D3D0C8");                   /* 卡带门 */
    rb(0, -30, 62, zf + 1.9f, 150, 2.4f, .4f, .6f, 0, "#B3B0A8");
    rb(0, 0, 40, zf + .6f, W - 6, 3, .4f, .5f, 0, "#1E1F22");                   /* 黑色字条 */
    rb(0, -96, 20, zf + 1.5f, 22, 11, 2, 1, .4f, "#B9B6AE"); rb(0, -68, 20, zf + 1.5f, 22, 11, 2, 1, .4f, "#B9B6AE");   /* POWER / RESET */
    rb(0, -116, 20, zf + 1.1f, 4, 4, .6f, 1, 0, "#E2504A");                     /* 电源灯 */
    for (int i = 0; i < 2; i++) { rb(0, 72 + i * 32, 20, zf + 1.2f, 22, 28, 1.6f, 2, .4f, "#B9B6AE"); rb(0, 72 + i * 32, 20, zf + 2.1f, 12, 18, .4f, 2, 0, "#2A2B2F"); }   /* 手柄口 */
    for (int i = 0; i < 5; i++) rb(1, 0, 24 + i * 15, H + .2f, W - 40, 3, .4f, .5f, 0, "#A9A69E");                    /* 顶上后半部的棱 */
    for (int i = 0; i < cur->nt; i++) for (int k = 0; k < 3; k++) cur->t[i].v[k][1] -= H / 2 * US;                       /* 竖直居中 */
}
static void m_pce(void) {                         /* PC Engine（白）：140 × 140 × 34；61：按照片重做，缩小
                                                     顶面：后面一大块隆起（前两角大圆角），中间一条凹下去的 HuCARD 槽一直通到前边，前端半圆缺口；左前、右后两组散热格；
                                                     正面左边绿色电源拨杆，右侧面两个口 */
    const float W = 140, Dp = 140, H = 34, HB = 2.6f;
    begin(P_PCE, 2, W, H + HB, 1.5f / W);
    cur->zoom = .8f; bev_lo_off = 1;
    const char *B = "#ECE9E0", *HU = "#F0EDE5", *TR = "#DCD9CF";
    rb4(1, 0, 0, H / 2, W, Dp, H, 6, 6, 6, 6, 2.4f, 0, B);
    const float tw = 46, hw = 100, hv0 = -22, hv1 = 64;                        /* 槽宽、隆起宽、隆起前后（v 向后为正） */
    float sw = (hw - tw) / 2;
    rb4(1, -(tw / 2 + sw / 2), (hv0 + hv1) / 2, H + HB / 2, sw, hv1 - hv0, HB, 3, 3, 22, 2, .6f, 0, HU);   /* 隆起：左块（左前大圆角） */
    rb4(1,  (tw / 2 + sw / 2), (hv0 + hv1) / 2, H + HB / 2, sw, hv1 - hv0, HB, 3, 3, 2, 22, .6f, 0, HU);   /* 右块（右前大圆角） */
    rb4(1, 0, (40 + hv1) / 2, H + HB / 2, tw + 2, hv1 - 40, HB, 3, 3, 0, 0, .6f, 0, HU);                     /* 槽后面接起来 */
    rb4(1, 0, (-Dp / 2 + 40) / 2, H + .2f, tw, 40 + Dp / 2 - 1, .4f, 0, 0, 6, 6, 0, 0, TR);                  /* 凹槽底（比机身顶面稍暗） */
    for (int i = 0; i < 6; i++) rb(1, 0, -32 + i * 12, H + .45f, tw - 10, 1.8f, .2f, .3f, 0, "#CAC6BB");       /* 槽里的横纹 */
    cyl(1, 0, -Dp / 2 + 10, H + .5f, 28, .3f, 0, "#CBC7BD");                                                /* 前端手指缺口 */
    rb(1, -22, 54, H + HB + .2f, 26, 6, .3f, 1, 0, "#D8262E"); rb(1, -22, 47, H + HB + .2f, 20, 2, .3f, .5f, 0, "#D8262E");   /* PC Engine 字样（红） */
    for (int i = 0; i < 5; i++) rba(1, -50, -58 + i * 6.5f, H + .25f, 24, 2.2f, .3f, .6f, -.25f, "#CDC9BF");          /* 左前散热格 */
    for (int i = 0; i < 5; i++) rba(1, 59, 30 + i * 6.5f, H + .25f, 12, 2.2f, .3f, .6f, -.25f, "#CDC9BF");            /* 右后散热格 */
    const float zf = Dp / 2;
    rb(0, 0, 9, zf + .1f, W - 6, .8f, .2f, 0, 0, "#CFCBC1"); rb(2, 0, 9, W / 2 + .1f, Dp - 6, .8f, .2f, 0, 0, "#CFCBC1");   /* 上下壳的缝 */
    rb(2, 0, 9, -W / 2 - .1f, Dp - 6, .8f, .2f, 0, 0, "#CFCBC1");
    rb(0, -46, 15, zf + .2f, 14, 12, .4f, 1.5f, 0, "#5A5852"); rb(0, -49, 15, zf + 1.2f, 7, 10, 2, 1, .3f, "#2E9A55");   /* 电源拨杆（绿） */
    for (int i = 0; i < 2; i++) { rb(2, 44, 11 + i * 10, W / 2 + .3f, 15, 7, .6f, .8f, 0, "#D3D0C7"); rb(2, 44, 11 + i * 10, W / 2 + .6f, 12, 4, .4f, .4f, 0, "#3A3A3E"); }   /* 右侧两个口 */
    rb(0, 0, 14, -zf - .4f, 70, 8, .8f, 1, 0, "#C9C5BB");                      /* 后面的扩展口 */
    for (int i = 0; i < cur->nt; i++) for (int k = 0; k < 3; k++) cur->t[i].v[k][1] -= (H + HB) / 2 * US;
}
static void m_sms(void) {                         /* Master System（黑红）：365 × 170 × 70，后面隆起放卡带 */
    const float W = 365, Dp = 170, H0 = 46;
    begin(P_SMS, 2, W, 70, 1.5f / W);
    const char *B = "#36373D", *R = "#D0312F";
    rb4(1, 0, 0, H0 / 2, W, Dp, H0, 4, 4, 4, 4, 2, 0, B);
    { const float zb = -Dp / 2 + 4, zf = -Dp / 2 + 92;                        /* 侧面看是梯形（后高前斜），沿 x 挤出 */
      float p[8] = { zb, H0 - 1, zf, H0 - 1, zf - 28, H0 + 24, zb, H0 + 24 };
      extrude(2, p, 4, -120, 120, 2, hexc("#404148")); }
    rb(1, 0, Dp / 2 - 34, H0 + 24.4f, 150, 10, .8f, 1, 0, "#0D0E10");        /* 卡带槽 */
    rb(1, -130, -52, H0 + 1.2f, 26, 14, 2.4f, 2, .5f, R); rb(1, -96, -52, H0 + 1.2f, 26, 14, 2.4f, 2, .5f, R);   /* POWER / PAUSE（红） */
    rb(0, 0, H0 * .62f, Dp / 2 + .4f, W - 8, 3, .6f, .5f, 0, R);               /* 正面红线 */
    rb(0, -60, H0 * .3f, Dp / 2 + .5f, 120, 4, .6f, 1, 0, "#0D0E10");           /* 卡片槽 */
    rb(0, 120, H0 * .3f, Dp / 2 + .5f, 60, 5, .6f, 1, 0, R);                   /* MASTER SYSTEM 字样 */
    for (int i = 0; i < cur->nt; i++) for (int k = 0; k < 3; k++) cur->t[i].v[k][1] -= 35 * US;
}
static void m_ps1(void) {                         /* PlayStation SCPH-1001（参照真机照片）：270 × 188 × 48；顶面和正面都是平的，光盘盖居中，后面两侧是平的面板（只有缝） */
    const float W = 270, Dp = 188, H = 48;
    begin(P_PS1, 2, W, H + 4, 1.5f / W);
    cur->zoom = 1.12f;                                                           /* PS1 偏小，放大一点 */
    const char *B = "#BEBEBC", *T = "#C6C6C4", *G = "#8F8F8D", *SEAM = "#A3A3A1";
    rb4(1, 0, 0, H / 2, W, Dp, H, 6, 6, 6, 6, 2.4f, 0, B);
    /* 顶面的缝：后面两侧面板的轮廓、前面中间一块的两条边 */
    rb(1, -104, 70, H + .1f, 62, 1.2f, .3f, .3f, 0, SEAM); rb(1, -73, 82, H + .1f, 1.2f, 24, .3f, .3f, 0, SEAM);
    rb(1, 104, 70, H + .1f, 62, 1.2f, .3f, .3f, 0, SEAM);  rb(1, 73, 82, H + .1f, 1.2f, 24, .3f, .3f, 0, SEAM);
    rb(1, -64, -78, H + .1f, 1.2f, 32, .3f, .3f, 0, SEAM); rb(1, 64, -78, H + .1f, 1.2f, 32, .3f, .3f, 0, SEAM);
    cyl(1, 0, 10, H + .2f, 150, .8f, 0, G);                                      /* 光盘盖的缝 */
    cyl(1, 0, 10, H + 1.8f, 144, 3.6f, 1.6f, "#CACAC8");                         /* 光盘盖 */
    rb(1, 0, 52, H + 3.8f, 22, 4, .4f, .8f, 0, "#3A3A40");                      /* SONY */
    rb(1, -4, -36, H + 3.8f, 6, 6, .4f, .6f, 0, "#E2504A"); rb(1, 3, -36, H + 3.8f, 6, 6, .4f, .6f, 0, "#F2C94C");   /* PS 标志 */
    rb(1, -4, -43, H + 3.8f, 6, 6, .4f, .6f, 0, "#3FA36B"); rb(1, 3, -43, H + 3.8f, 6, 6, .4f, .6f, 0, "#3D6FC8");
    rb(1, 0, -52, H + 3.8f, 26, 2.6f, .4f, .6f, 0, "#4A4A52");                  /* PlayStation 字样 */
    cyl(1, -108, -28, H + .2f, 40, .6f, 0, G); cyl(1, -108, -28, H + 2, 34, 3.6f, 1.2f, T);                          /* POWER（大） */
    rb(1, -108, -28, H + 3.9f, 12, 2, .3f, .5f, 0, "#3FA36B");
    cyl(1, -110, 4, H + .2f, 18, .6f, 0, G); cyl(1, -110, 4, H + 1.4f, 14, 2.4f, .6f, T);                            /* RESET（小） */
    cyl(1, 108, -28, H + .2f, 40, .6f, 0, G); cyl(1, 108, -28, H + 2, 34, 3.6f, 1.2f, T);                            /* OPEN（大） */
    rb(1, 108, -28, H + 3.9f, 10, 2, .3f, .5f, 0, "#3D6FC8");
    const float zf = Dp / 2;
    rb(0, -64, H / 2, zf + .1f, 1.2f, H - 6, .3f, .3f, 0, SEAM); rb(0, 64, H / 2, zf + .1f, 1.2f, H - 6, .3f, .3f, 0, SEAM);   /* 正面的两条缝 */
    for (int s = -1; s <= 1; s += 2) {                                          /* 正面（平的）：1 / 2 两组记忆卡槽 + 手柄口，只是开在面上的槽 */
        rb(0, s * 30, 22, zf + .15f, 44, 20, .3f, 2, 0, "#ABABA9");
        rb(0, s * 30, 27, zf + .3f, 36, 3.6f, .3f, 1, 0, "#2E2E33");            /* 记忆卡槽 */
        rb(0, s * 30, 17, zf + .3f, 36, 7, .3f, 2, 0, "#4A4A4F");               /* 手柄口 */
        rb(0, s * 30, 37, zf + .15f, 4, 5, .3f, .5f, 0, "#3A3A40");             /* 1 / 2 */
    }
    for (int i = 0; i < 9; i++) rb(2, -40 + i * 9, H / 2, W / 2 + .4f, 4, H - 14, .8f, 1, 0, "#A9A9A7");              /* 右侧散热条 */
    for (int i = 0; i < cur->nt; i++) for (int k = 0; k < 3; k++) cur->t[i].v[k][1] -= (H + 4) / 2 * US;
}
/* SNES / MD：许可证不允许商用，暂不提供模拟器；只保留简单的模型 */
static void m_snes(void) {
    begin(P_SNES, 2, 200, 72, 1.5f / 200);
    rb(1, 0, 0, 25, 200, 240 * .75f, 50, 6, 2, "#CFCCC8");
    rb(1, 0, -30, 50, 100, 40, 8, 3, 1.5f, "#A8A5A0");
    rb(1, -62, -45, 50.6f, 22, 12, 3, 2, .5f, "#8E8AA8"); rb(1, 62, -45, 50.6f, 22, 12, 3, 2, .5f, "#8E8AA8");
    for (int i = 0; i < cur->nt; i++) for (int k = 0; k < 3; k++) cur->t[i].v[k][1] -= 29 * US;
}
static void m_md(void) {
    begin(P_MD, 2, 280, 60, 1.5f / 280);
    rb(1, 0, 0, 20, 280, 220, 40, 10, 3, "#3A3C42");
    cyl(1, 0, 0, 40.4f, 140, 1, 0, "#2B2C31"); cyl(1, 0, 0, 41, 100, 1.2f, 0, "#1C1E23");
    rb(1, 0, 0, 44, 80, 16, 6, 2, 1, "#4A4B50"); rb(1, -90, 85, 40.8f, 50, 16, 1.6f, 2, 0, "#B5533C");
    for (int i = 0; i < cur->nt; i++) for (int k = 0; k < 3; k++) cur->t[i].v[k][1] -= 22 * US;
}

/* 只在程序启动时调一次（main.c）。61：以前放在 ui_init 里，55 起开机扫库完、Rescan、网页改库都会再调 ui_init，模型就被重复生成叠在一起 */
void model_init(void) {
    m_gba(); m_gbc(); m_gb(); m_nes(); m_snes(); m_md(); m_sms(); m_gg(); m_pce(); m_ps1(); m_ngp(); m_ws(); m_lynx();
}

/* ---------------- 64：全息线框（NEON 主题） ----------------
 * 面画成很暗、半透明的青色（侧着看的面亮一点），棱线画成亮青色；被挡住的棱线也画，但暗（像透明的玻璃壳）。
 * 棱线 = 两个相邻面夹角大于约 28° 的边、只属于一个面的边，以及每帧的轮廓线（一面朝前一面朝后）。
 * 边第一次用到时才算（只算一次）。 */
static int holo; static uint32_t holo_line = 0x3CF2D0, holo_fill = 0x0A3A36;
void model_style(int h, uint32_t line, uint32_t fill) { holo = h; holo_line = line; holo_fill = fill; }
typedef struct { int k[6]; int t, e; } hedge;
static int hcmp(const void *a, const void *b) { const int *x = ((const hedge *)a)->k, *y = ((const hedge *)b)->k; for (int i = 0; i < 6; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1; return 0; }
static void build_edges(model *m) {
    hedge *h = malloc(sizeof(hedge) * m->nt * 3); int nh = 0;
    for (int i = 0; i < m->nt; i++) for (int e = 0; e < 3; e++) {
        const float *a = m->t[i].v[e], *b = m->t[i].v[(e + 1) % 3]; int qa[3], qb[3];
        for (int j = 0; j < 3; j++) { qa[j] = (int)lrintf(a[j] * 20000); qb[j] = (int)lrintf(b[j] * 20000); }
        int sw = memcmp(qa, qb, sizeof qa) > 0; hedge *x = &h[nh++];
        memcpy(x->k, sw ? qb : qa, sizeof qa); memcpy(x->k + 3, sw ? qa : qb, sizeof qa); x->t = i; x->e = e;
    }
    qsort(h, nh, sizeof *h, hcmp);
    m->e = malloc(sizeof(edge) * nh); m->ne = 0;
    for (int i = 0; i < nh; ) {
        int j = i + 1; while (j < nh && !hcmp(&h[i], &h[j])) j++;
        const tri *t1 = &m->t[h[i].t]; edge *E = &m->e[m->ne];
        memcpy(E->a, t1->v[h[i].e], 12); memcpy(E->b, t1->v[(h[i].e + 1) % 3], 12); memcpy(E->n1, t1->n, 12);
        E->two = j - i == 2; E->feat = 1;
        if (E->two) { const tri *t2 = &m->t[h[i + 1].t]; memcpy(E->n2, t2->n, 12);
            float d = E->n1[0] * E->n2[0] + E->n1[1] * E->n2[1] + E->n1[2] * E->n2[2];
            if (d > .9995f) { i = j; continue; }                                  /* 同一个平面里的分割线，永远不画 */
            E->feat = d < .88f; }
        m->ne++; i = j;
    }
    free(h);
}

/* ---------------- 画：2×2 超采样 + 深度缓冲 ---------------- */
#define SS 2
#define BW (SW * SS)
#define BH (SH * SS)
static uint32_t cbuf[BW * BH];
static float zbuf[BW * BH];
static float lbuf[BW * BH];                                    /* 64：全息棱线亮度 */

static float cyaw, syaw, cpit, spit, Fz; static const float DZ = 4.f; static float CX = 120, CYp; float model_dy, model_zoom = 1;
/* 31：取整写成内联的：ceilf / floorf 在这颗 CPU 上每次都是一次函数调用，一个画面要几万次 */
static inline int iceil(float x) { int i = (int)x; return i + (x > (float)i); }
static inline int ifloor(float x) { int i = (int)x; return i - (x < (float)i); }
static inline __attribute__((always_inline)) void rot(const float *v, float *o) {
    float x1 = v[0] * cyaw + v[2] * syaw, z1 = -v[0] * syaw + v[2] * cyaw;
    o[0] = x1; o[1] = v[1] * cpit - z1 * spit; o[2] = v[1] * spit + z1 * cpit;
}
static float model_scale(const model *m, float *pitch, float *cy) {
    float s;
    if (m->kind == 0) { *pitch = .42f; s = .72f; *cy = 124; }
    else if (m->kind == 1) { *pitch = .14f; s = fminf(1.78f / m->w, 1.55f / m->h); *cy = 100; }
    else { *pitch = .5f; s = 1.55f / m->w; *cy = 112; }
    return s * m->zoom;
}
float model_width_px(int p, float pop) {
    const model *m = &M[p]; float pitch, cy, s = model_scale(m, &pitch, &cy);
    return m->w * 270.f * s * (.55f + .45f * pop) / 4.f;
}
void model_draw(canvas *cv, int p, float yaw, float pop, float alpha) {
    const model *m = &M[p]; if (!m->nt) return;
    float pitch, scale = model_scale(m, &pitch, &CYp) * model_zoom; CYp += model_dy;
    scale *= .55f + .45f * pop;
    Fz = 270.f * scale; cyaw = cosf(yaw); syaw = sinf(yaw); cpit = cosf(pitch); spit = sinf(pitch);
    float LT[3] = { -.42f, .72f, .55f }; { float l = sqrtf(LT[0] * LT[0] + LT[1] * LT[1] + LT[2] * LT[2]); LT[0] /= l; LT[1] /= l; LT[2] /= l; }
    int bx0 = BW, by0 = BH, bx1 = -1, by1 = -1;
    static float (*sv)[3]; static int svcap;                             /* 投影后的顶点（屏幕 x, y, 1/w） */
    if (svcap < m->nt * 3) { svcap = m->nt * 3; sv = realloc(sv, svcap * sizeof *sv); }
    for (int i = 0; i < m->nt; i++) for (int k = 0; k < 3; k++) {
        float o[3]; rot(m->t[i].v[k], o); float iw = 1.f / (DZ - o[2]), s = Fz * iw;
        float *q = sv[i * 3 + k]; q[0] = (CX + o[0] * s) * SS; q[1] = (CYp - o[1] * s) * SS; q[2] = iw;
        int x0 = ifloor(q[0]), y0 = ifloor(q[1]);
        if (x0 < bx0) bx0 = x0; if (x0 + 1 > bx1) bx1 = x0 + 1; if (y0 < by0) by0 = y0; if (y0 + 1 > by1) by1 = y0 + 1;
    }
    bx0 &= ~(SS - 1); by0 &= ~(SS - 1); bx1 |= SS - 1; by1 |= SS - 1;          /* 对齐到整像素：缩小时读的每个子样本都在清过的范围里（否则右 / 下边会读到上一帧留下的白线） */
    if (bx0 < 0) bx0 = 0; if (by0 < 0) by0 = 0; if (bx1 > BW - 1) bx1 = BW - 1; if (by1 > BH - 1) by1 = BH - 1;
    if (bx1 < bx0 || by1 < by0) return;
    for (int y = by0; y <= by1; y++) { memset(&zbuf[y * BW + bx0], 0, (bx1 - bx0 + 1) * sizeof(float)); }
    for (int i = 0; i < m->nt; i++) {
        const tri *t = &m->t[i]; float *a = sv[i * 3], *b = sv[i * 3 + 1], *c = sv[i * 3 + 2];
        float n[3]; rot(t->n, n);
        { float o[3]; rot(t->v[0], o); if (-o[0] * n[0] - o[1] * n[1] + (DZ - o[2]) * n[2] <= 0) continue; }   /* 背面 */
        float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        if (fabsf(area) < 1e-6f) continue;
        float l = n[0] * LT[0] + n[1] * LT[1] + n[2] * LT[2]; if (l < 0) l = 0;
        uint32_t col = (t->col & GLOW) ? shade(t->col & 0xffffff, .86f + .14f * l) : shade(t->col, .46f + .58f * l);
        if (holo) { float o[3]; rot(t->v[0], o); float vx = -o[0], vy = -o[1], vz = DZ - o[2], vl = sqrtf(vx * vx + vy * vy + vz * vz);
                    float fr = 1 - fabsf((vx * n[0] + vy * n[1] + vz * n[2]) / vl);                       /* 侧着看的面亮一点 */
                    col = shade(holo_fill, (t->col & GLOW) ? 1.6f : .55f + 1.1f * fr * fr); }
        /* 深度平面 z = z0 + dzx (x - x0) + dzy (y - y0) */
        float ia = 1.f / area;
        float dzx = ((b[2] - a[2]) * (c[1] - a[1]) - (c[2] - a[2]) * (b[1] - a[1])) * ia;
        float dzy = ((c[2] - a[2]) * (b[0] - a[0]) - (b[2] - a[2]) * (c[0] - a[0])) * ia;
        /* 按 y 排序后逐行扫描（只走三角形实际覆盖的像素，细长三角形不再扫整个外框） */
        float *v0 = a, *v1 = b, *v2 = c, *tp;
        if (v1[1] < v0[1]) { tp = v0; v0 = v1; v1 = tp; } if (v2[1] < v0[1]) { tp = v0; v0 = v2; v2 = tp; } if (v2[1] < v1[1]) { tp = v1; v1 = v2; v2 = tp; }
        int ys = iceil(v0[1] - .5f), ye = iceil(v2[1] - .5f) - 1;
        if (ys < by0) ys = by0; if (ye > by1) ye = by1;
        float dl = v2[1] - v0[1]; if (dl < 1e-6f) continue;
        float d1 = v1[1] - v0[1], d2 = v2[1] - v1[1], ka = (v2[0] - v0[0]) / dl, k1 = d1 > 1e-6f ? (v1[0] - v0[0]) / d1 : 0, k2 = d2 > 1e-6f ? (v2[0] - v1[0]) / d2 : 0;
        for (int y = ys; y <= ye; y++) {
            float py = y + .5f;
            float xa = v0[0] + ka * (py - v0[1]), xb;
            if (py < v1[1]) xb = d1 > 1e-6f ? v0[0] + k1 * (py - v0[1]) : v1[0];
            else xb = d2 > 1e-6f ? v1[0] + k2 * (py - v1[1]) : v1[0];
            if (xb < xa) { float q = xa; xa = xb; xb = q; }
            int xs = iceil(xa - .5f), xe = iceil(xb - .5f) - 1;
            if (xs < bx0) xs = bx0; if (xe > bx1) xe = bx1;
            if (xe < xs) continue;
            float z = a[2] + dzx * (xs + .5f - a[0]) + dzy * (py - a[1]);
            float *zb = &zbuf[y * BW + xs]; uint32_t *cb = &cbuf[y * BW + xs];
            for (int x = xs; x <= xe; x++, zb++, cb++, z += dzx) if (z > *zb) { *zb = z; *cb = col; }
        }
    }
    if (holo) {
        if (!m->e) build_edges((model *)m);
        for (int y = by0; y <= by1; y++) memset(&lbuf[y * BW + bx0], 0, (bx1 - bx0 + 1) * sizeof(float));
        for (int i = 0; i < m->ne; i++) {
            const edge *E = &m->e[i];
            float A[3], B[3]; rot(E->a, A); rot(E->b, B);
            int sil = 0;
            if (E->two) { float n1[3], n2[3]; rot(E->n1, n1); rot(E->n2, n2);
                float f1 = -A[0] * n1[0] - A[1] * n1[1] + (DZ - A[2]) * n1[2], f2 = -A[0] * n2[0] - A[1] * n2[1] + (DZ - A[2]) * n2[2];
                sil = (f1 > 0) != (f2 > 0); }
            if (!E->feat && !sil) continue;
            float ia = 1.f / (DZ - A[2]), ib = 1.f / (DZ - B[2]);
            float x0 = (CX + A[0] * Fz * ia) * SS, y0 = (CYp - A[1] * Fz * ia) * SS, x1 = (CX + B[0] * Fz * ib) * SS, y1 = (CYp - B[1] * Fz * ib) * SS;
            float ax = fabsf(x1 - x0), ay = fabsf(y1 - y0); int st = iceil(ax > ay ? ax : ay); if (st < 1) st = 1;
            int horiz = ax > ay, ox = horiz ? 0 : 1, oy = horiz ? 1 : 0; float is = 1.f / st, sx = (x1 - x0) * is, sy = (y1 - y0) * is, sz = (ib - ia) * is;
            for (int k = 0; k <= st; k++) {
                float x = x0 + sx * k, y = y0 + sy * k, z = ia + sz * k;
                int xi = (int)x, yi = (int)y;
                for (int w = 0; w < 2; w++) {                                    /* 两个子像素宽 = 缩小后 1 像素 */
                    int xx = xi + ox * w, yy = yi + oy * w;
                    if (xx < bx0 || xx > bx1 || yy < by0 || yy > by1) continue;
                    int q = yy * BW + xx; float v = z >= zbuf[q] - .004f ? 1.f : .28f;   /* 被挡住的棱线暗一些 */
                    if (v > lbuf[q]) lbuf[q] = v;
                }
            }
        }
        static float lp[SW * SH];
        int px0 = bx0 / SS, py0 = by0 / SS, px1 = bx1 / SS, py1 = by1 / SS; if (px1 >= SW) px1 = SW - 1; if (py1 >= SH) py1 = SH - 1;
        for (int y = py0; y <= py1; y++) { const float *a = &lbuf[y * SS * BW], *b = a + BW; float *o = &lp[y * SW]; for (int x = px0; x <= px1; x++) o[x] = (a[x * 2] + a[x * 2 + 1] + b[x * 2] + b[x * 2 + 1]) * .25f; }
        /* 31：面的半透明 a = alpha * .82 * n / 4，颜色平均 = 和 / n，乘起来 n 约掉，不用除法 */
        const float K = alpha * .82f / (SS * SS), lr = alpha * ((holo_line >> 16) & 255), lg = alpha * ((holo_line >> 8) & 255), lb = alpha * (holo_line & 255);
        for (int y = py0; y <= py1; y++) {
            const float *z0 = &zbuf[y * SS * BW], *z1 = z0 + BW, *l = &lp[y * SW], *lu = y > 0 ? l - SW : 0, *ld = y < SH - 1 ? l + SW : 0; const uint32_t *c0 = &cbuf[y * SS * BW], *c1 = c0 + BW; uint32_t *d = &cv->px[y * SW];
            for (int x = px0; x <= px1; x++) {
                unsigned rb = 0, g = 0, r = 0; int n = 0;
                if (z0[x * 2] > 0) { uint32_t c = c0[x * 2]; r += c >> 16 & 255; g += c >> 8 & 255; rb += c & 255; n++; }
                if (z0[x * 2 + 1] > 0) { uint32_t c = c0[x * 2 + 1]; r += c >> 16 & 255; g += c >> 8 & 255; rb += c & 255; n++; }
                if (z1[x * 2] > 0) { uint32_t c = c1[x * 2]; r += c >> 16 & 255; g += c >> 8 & 255; rb += c & 255; n++; }
                if (z1[x * 2 + 1] > 0) { uint32_t c = c1[x * 2 + 1]; r += c >> 16 & 255; g += c >> 8 & 255; rb += c & 255; n++; }
                float gl = 0; if (x > 0) gl += l[x - 1]; if (x < SW - 1) gl += l[x + 1]; if (lu) gl += lu[x]; if (ld) gl += ld[x];      /* 棱线外面一圈淡淡的光 */
                float L = l[x] + gl * .12f; if (!n && L <= 0) continue; if (L > 1) L = 1;
                uint32_t o = d[x]; float q = 1 - K * n;
                int R0 = (int)((float)(o >> 16 & 255) * q + (float)r * K + lr * L), G0 = (int)((float)(o >> 8 & 255) * q + (float)g * K + lg * L), B0 = (int)((float)(o & 255) * q + (float)rb * K + lb * L);
                d[x] = RGB(R0 > 255 ? 255 : R0, G0 > 255 ? 255 : G0, B0 > 255 ? 255 : B0);
            }
        }
        return;
    }
    for (int y = by0 / SS; y <= by1 / SS && y < SH; y++) for (int x = bx0 / SS; x <= bx1 / SS && x < SW; x++) {
        int r = 0, g = 0, bl = 0, n = 0;
        for (int j = 0; j < SS; j++) for (int i = 0; i < SS; i++) {
            int k = (y * SS + j) * BW + x * SS + i;
            if (zbuf[k] > 0) { uint32_t c = cbuf[k]; r += (c >> 16) & 255; g += (c >> 8) & 255; bl += c & 255; n++; }
        }
        if (!n) continue;
        uint32_t c = RGB(r / n, g / n, bl / n); float a = alpha * n / (SS * SS);
        uint32_t *d = &cv->px[y * SW + x];
        if (a >= .999f) *d = c;
        else { int ia = (int)(a * 256), na = 256 - ia; uint32_t o = *d;
            *d = RGB((((o >> 16) & 255) * na + ((c >> 16) & 255) * ia) >> 8, (((o >> 8) & 255) * na + ((c >> 8) & 255) * ia) >> 8, ((o & 255) * na + (c & 255) * ia) >> 8); }
    }
}
