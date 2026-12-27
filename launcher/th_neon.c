// th_neon.c —— NEON 主题（21）：赛博朋克。配色、扫描线、故障闪烁、全息线框主机都照 DS Micro 的 2-neon.theme / ui.c（62–65）。
//   主页形态：HOME_CAROUSEL（1b）：一屏一个平台，全息主机慢慢转；游戏列表是滚轮（中间选中，上下渐远渐淡）。
//   单核 V3s 要省着用：主机一圈 90 个角度，画过的角度存下来（只存当前平台），转第二圈起直接拷；30 秒没按键就停住不转。
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "sl.h"
#include "i18n.h"
#include "model3d.h"
#define BG    0x0B0716
#define SURF  0x1A1030
#define SURF2 0x22143D
#define LINE  0x3A2466
#define TEXT  0xF2F7FF
#define TEXT2 0x7FE9F5
#define MUTED 0x4FCFE0
#define DIM   0x7A6EA6
#define ACC   0xFF2BD6
#define TRACK 0x2A1A48
#define HOLO  0x3CF2D0
#define MY0 22                                             /* 主机画面占的区域：第 22 行起 146 行 */
#define MH  146
#define NYAW 180                                           /* 22：90 → 180，转得更顺（一圈 7 秒，约 26 帧 / 秒） */
#define CX0 24                                             /* 存角度时只存主机所在的列 */
#define CWN 192
static int inited; static double miss_us; static int miss_n;      /* 31：去掉了"开头 20 个角度画得慢就整次开机降到 13 帧"：开机那几秒最忙，第一眼又可能正好是最费的 PS1，一踩线就再也回不来 */
static uint16_t *fc[NYAW]; static int fc_plat = -1, st_n; static double st_us;
void neon_release(void) { for (int i = 0; i < NYAW; i++) { free(fc[i]); fc[i] = 0; } fc_plat = -1; }
static double usec(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }
static uint32_t rnd(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *s = x ? x : 1; }
static void px(canvas *c, int x, int y, uint32_t col) { if (x >= 0 && x < SW && y >= 0 && y < SH) c->px[y * SW + x] = col; }
static void base(canvas *c) {      /* 底色 + 点阵 */
    for (int i = 0; i < SW * SH; i++) c->px[i] = BG;
    for (int y = 6; y < SH; y += 12) for (int x = 6; x < SW; x += 12) px(c, x, y, LINE);
}
static void scan(canvas *c) { for (int y = 1; y < SH; y += 2) for (int x = 0; x < SW; x++) { uint32_t p = c->px[y * SW + x]; c->px[y * SW + x] = ((p >> 1) & 0x7F7F7F) + ((p >> 2) & 0x3F3F3F); } }
static void glitch(canvas *c, uint32_t seed) {      /* 照搬 ui.c 的 glitch_apply：横带错位、马赛克块、红蓝错开 */
    uint32_t r = seed | 1; static uint32_t row[SW];
    for (int k = 1 + rnd(&r) % 4; k > 0; k--) { int h = 2 + rnd(&r) % 14, y0 = rnd(&r) % (SH - h), sh = (4 + rnd(&r) % 18) * (rnd(&r) & 1 ? 1 : -1);
        for (int y = y0; y < y0 + h; y++) { uint32_t *L = &c->px[y * SW]; memcpy(row, L, sizeof row); for (int x = 0; x < SW; x++) L[x] = row[(x - sh + SW * 2) % SW]; } }
    for (int k = rnd(&r) % 5; k > 0; k--) { int bs = rnd(&r) & 1 ? 16 : 8, bw = bs * (1 + rnd(&r) % 3), x0 = rnd(&r) % (SW - bw), y0 = rnd(&r) % (SH - bs);
        for (int bx = x0; bx + bs <= x0 + bw; bx += bs) { unsigned sr = 0, sg = 0, sb = 0; for (int y = y0; y < y0 + bs; y++) for (int x = bx; x < bx + bs; x++) { uint32_t q = c->px[y * SW + x]; sr += q >> 16 & 255; sg += q >> 8 & 255; sb += q & 255; }
            uint32_t m = RGB(sr / (bs * bs), sg / (bs * bs), sb / (bs * bs)); for (int y = y0; y < y0 + bs; y++) for (int x = bx; x < bx + bs; x++) c->px[y * SW + x] = m; } }
    for (int k = rnd(&r) % 3; k > 0; k--) { int h = 6 + rnd(&r) % 20, y0 = rnd(&r) % (SH - h), d = 2 + rnd(&r) % 2;
        for (int y = y0; y < y0 + h; y++) { uint32_t *L = &c->px[y * SW]; memcpy(row, L, sizeof row); for (int x = 0; x < SW; x++) L[x] = (row[x + d < SW ? x + d : SW - 1] & 0xFF0000) | (row[x] & 0x00FF00) | (row[x >= d ? x - d : 0] & 0x0000FF); } }
}
static void battery(canvas *c, const view *v) {
    if (v->clock) g_text(c, &f10b, !v->bat_ok ? 230 : v->bat_chg ? 197 : 206, 7, v->clock, TEXT2, 1, 2);      /* 26 */
    if (!v->bat_ok) return;
    int low = v->bat_pct < 15 && !v->bat_chg, w = (v->bat_pct * 14 + 50) / 100; if (w < 1) w = 1; uint32_t col = low ? ACC : MUTED;
    g_rect(c, 212, 9, 18, 1, col, 1); g_rect(c, 212, 18, 18, 1, col, 1); g_rect(c, 212, 9, 1, 10, col, 1); g_rect(c, 229, 9, 1, 10, col, 1); g_rect(c, 230, 12, 2, 4, col, 1);
    g_rect(c, 214, 11, w, 6, col, 1);
    if (v->bat_chg) { float p[8] = { 206, 8, 201, 15, 204, 15, 202, 20 }, q[8] = { 202, 20, 208, 13, 205, 13, 206, 8 }; g_poly(c, p, 4, ACC, 1); g_poly(c, q, 4, ACC, 1); }
}
static void cut_box(canvas *c, float x, float y, float w, float h, float k, uint32_t col, float a) {      /* 右下切角的面板 */
    float p[] = { x, y, x + w, y, x + w, y + h - k, x + w - k, y + h, x, y + h }; g_poly(c, p, 5, col, a);
}
static void bottom(canvas *c, const view *v) {
    if (v->toast) { int w = g_text_w(&f10b, v->toast) + 26; if (w > 224) w = 224; cut_box(c, 120 - w / 2.f, 210, w, 22, 6, ACC, 1); g_text_fit(c, &f10b, 120, 213, 204, v->toast, 0x12001A, 1, 1); return; }
    if (v->hl_btn) { int x = 10 + g_text(c, &f10b, 10, 216, v->hl_btn, ACC, 1, 0); g_text(c, &f10b, x + 6, 216, v->hl_txt, DIM, 1, 0); }
    if (v->hr_btn) { int w = g_text_w(&f10b, v->hr_txt); g_text(c, &f10b, 230, 216, v->hr_txt, DIM, 1, 2); g_text(c, &f10b, 224 - w, 216, v->hr_btn, ACC, 1, 2); }
}
static void header(canvas *c, const char *s) { g_rect(c, 10, 9, 3, 12, ACC, 1); g_text_fit(c, &f10b, 19, 8, 176, s, TEXT2, 1, 0); g_rect(c, 10, 26, 220, 1, LINE, 1); }
static void corners(canvas *c, float x, float y, float w, float h, uint32_t col) {      /* 四个角的取景框 */
    const float k = 10; for (int i = 0; i < 4; i++) { float cx = i & 1 ? x + w : x, cy = i & 2 ? y + h : y; g_rect(c, i & 1 ? cx - k : cx, i & 2 ? cy - 2 : cy, k, 2, col, 1); g_rect(c, i & 1 ? cx - 2 : cx, i & 2 ? cy - k : cy, 2, k, col, 1); }
}
static void thumb(canvas *c, const view *v, float y) {
    g_rect(c, 56, y, 128, 96, SURF, 1); if (v->thumb) g_image_fill(c, v->thumb, 128, 96, 56, y, 128, 96, 0, 1); else g_text(c, &f10b, 120, y + 40, T("No picture"), DIM, 1, 1);
    corners(c, 52, y - 4, 136, 104, HOLO);
}
/* 主机：转稳了走缓存，切换平台时的放大动画直接画 */
static void hologram(canvas *c, int plat, float turn, float pop) {
    if (plat < 0) return;
    if (!inited) { inited = 1; model_init(); model_style(1, HOLO, 0x0A3A36); }
    model_dy = -10; model_zoom = 1.12f;
    { float xy[64]; for (int k = 0; k < 32; k++) { float a = k * 2 * (float)M_PI / 32; xy[2 * k] = 120 + 78 * cosf(a); xy[2 * k + 1] = 155 + 7 * sinf(a); } g_poly(c, xy, 32, ACC, .16f); }
    int k = (int)(turn * NYAW) % NYAW; if (k < 0) k += NYAW;
    float yaw = k * 2 * (float)M_PI / NYAW;
    if (pop < 1) { model_draw(c, plat, yaw, pop, pop); return; }
    if (plat != fc_plat) { neon_release(); fc_plat = plat; }
    uint32_t *d = &c->px[MY0 * SW];
    if (!fc[k]) {
        double a = usec(); model_draw(c, plat, yaw, 1, 1); miss_us += usec() - a; if (++miss_n == 60) { fprintf(stderr, "neon: %.1f ms to draw one angle (platform %d)\n", miss_us / 60000, plat); miss_n = 0; miss_us = 0; }
        if ((fc[k] = malloc(CWN * MH * 2))) for (int y = 0; y < MH; y++) for (int x = 0; x < CWN; x++) { uint32_t p = d[y * SW + CX0 + x]; fc[k][y * CWN + x] = (uint16_t)(((p >> 8) & 0xF800) | ((p >> 5) & 0x07E0) | ((p >> 3) & 0x1F)); }
    } else for (int y = 0; y < MH; y++) { const uint16_t *s = fc[k] + y * CWN; uint32_t *o = d + y * SW + CX0; for (int x = 0; x < CWN; x++) { uint16_t q = s[x]; o[x] = ((q & 0xF800u) << 8) | ((q & 0x07E0u) << 5) | ((q & 0x1Fu) << 3); } }
}
static void draw(canvas *c, const view *v, float t) {
    static float last_t, pos, turn, pop = 1; static int last_plat = -9, last_screen = -1, last_n; static uint32_t seed = 0x9E3779B9u, ev; static float gl_wait = 3, gl_left;
    double t0 = usec(); float dt = t - last_t; last_t = t; if (dt < 0 || dt > .25f) dt = .25f;
    int slow = v->idle > 30; th_next_ms = slow ? 1000 : 250;
    base(c);
    switch (v->screen) {
    case SC_BOOT:
        for (int k = 0; k < 3; k++) g_text(c, &f24x, 120 + (k == 0 ? -2 : k == 1 ? 2 : 0), 88, v->msg_title, k == 0 ? ACC : k == 1 ? HOLO : TEXT, k < 2 ? .7f : 1, 1);
        g_text(c, &f10b, 120, 128, v->msg_body, MUTED, 1, 1);
        for (int i = 0; i < 20; i++) g_rect(c, 60 + i * 6, 168, 4, 6, i < v->progress * 20 ? ACC : TRACK, 1);
        th_next_ms = 60; break;
    case SC_LOADING:
        if (v->thumb) { thumb(c, v, 44); g_text_fit(c, &f12b, 120, 156, 216, v->title, TEXT, 1, 1); g_text(c, &f16x, 120, 178, v->msg_title, ACC, 1, 1); if (v->msg_body) g_text(c, &f10b, 120, 206, v->msg_body, MUTED, 1, 1); }
        else { corners(c, 14, 72, 212, 92, HOLO); g_text_fit(c, &f13x, 120, 92, 196, v->title, TEXT, 1, 1); g_text(c, &f16x, 120, 122, v->msg_title, ACC, 1, 1); if (v->msg_body) g_text(c, &f10b, 120, 146, v->msg_body, MUTED, 1, 1); }
        scan(c); return;
    case SC_RESUMEQ:
        header(c, v->title); thumb(c, v, 36); g_text(c, &f9b, 120, 138, v->msg_body, MUTED, 1, 1);
        for (int i = 0; i < v->n; i++) { float y = 154 + i * 28; int on = i == v->sel;
            cut_box(c, 48, y, 144, 25, 7, on ? ACC : SURF2, on ? 1 : .8f); g_text(c, &f16x, 120, y, v->rows[i].label, on ? 0x12001A : TEXT2, 1, 1); }
        break;
    case SC_EMPTY:
        corners(c, 14, 66, 212, 104, HOLO); g_text(c, &f16x, 120, 82, v->msg_title, TEXT, 1, 1); g_text_wrap(c, &f10b, 28, 114, 184, 15, 3, v->msg_body, MUTED, 1);
        break;
    case SC_WEB: {      /* 24：游戏管理 */
        header(c, v->title);
        for (int i = 0; i < 2; i++) { float y = 38 + i * 25; char b[4] = { (char)('1' + i), 0 }; g_text(c, &f13x, 14, y - 1, b, ACC, 1, 0); g_text_fit(c, &f12b, 32, y, 200, v->rows[i].label, TEXT2, 1, 0); }
        corners(c, 16, 92, 208, 44, HOLO); g_rect(c, 20, 96, 200, 36, SURF2, 1); g_text(c, &f16x, 120, 102, v->msg_title, TEXT, 1, 1);
        { char b[80]; snprintf(b, sizeof b, "%s %s", T("or"), v->msg_body); g_text(c, &f10b, 120, 143, b, MUTED, 1, 1); }
        { uint32_t col = v->web >= 2 && v->web < 5 ? HOLO : v->web ? 0xFFC857 : DIM; int w = g_text_w(&f12b, v->rows[2].label) + 16; g_rect(c, 120 - w / 2.f, 179, 8, 8, col, v->web == 3 ? 1 : .55f + .45f * sinf(t * 4)); g_text(c, &f12b, 120 - w / 2.f + 16, 174, v->rows[2].label, v->web ? TEXT : MUTED, 1, 0); }
        if (!slow) th_next_ms = 66;
        break; }
    case SC_HOME: {
        if (!v->n) break;
        const vrow *r = &v->rows[v->sel]; char b[32];
        if (last_screen != SC_HOME && last_screen != SC_SETTINGS && last_screen != SC_GAMES && last_screen != SC_ABOUT) pop = 0;
        if (v->sel != last_plat) { last_plat = v->sel; pop = 0; }
        if (pop < 1) { pop += dt / .28f; if (pop > 1) pop = 1; }
        if (!slow) turn += dt / 7; if (turn >= 1) turn -= 1;
        hologram(c, r->plat, turn, pop < 1 ? 1 - (1 - pop) * (1 - pop) : 1);
        snprintf(b, sizeof b, "%d / %d", v->sel + 1, v->n); g_text(c, &f10b, 10, 8, b, DIM, 1, 0);
        g_text_fit(c, &f24x, 120, 166, 220, r->label, TEXT, 1, 1);
        g_text(c, &f11b, 120, 197, r->sub ? r->sub : "", MUTED, 1, 1);
        { float a = .55f + .45f * sinf(t * 4), l[] = { 16, 98, 8, 106, 16, 114 }, q[] = { 224, 98, 232, 106, 224, 114 }; if (v->n > 1) { g_poly(c, l, 3, ACC, a); g_poly(c, q, 3, ACC, a); } }
        if (!slow) th_next_ms = pop < 1 ? 30 : 33;
        break; }
    case SC_GAMES: {
        header(c, v->title);
        if (last_screen != SC_GAMES || v->n != last_n || fabsf(v->sel - pos) > 8) pos = v->sel;
        { float k = 1 - expf(-dt * 16); pos += (v->sel - pos) * k; if (fabsf(v->sel - pos) < .02f) pos = v->sel; }
        cut_box(c, 10, 102, 220, 36, 9, SURF2, 1); g_rect(c, 10, 102, 3, 36, ACC, 1);
        for (int i = (int)floorf(pos) - 4; i <= (int)ceilf(pos) + 4; i++) { if (i < 0 || i >= v->n) continue;
            float d = i - pos, ad = fabsf(d); if (ad > 3.2f) continue;
            float y = 120 + d * 25 + (d > 0 ? 9 : -9) * fminf(1, ad), a = 1 - ad * .26f; if (a < .1f) a = .1f;
            if (ad < .5f) g_text_fit(c, &f16x, 21, y - 13, 200, v->rows[i].label, TEXT, 1, 0); else g_text_fit(c, &f13x, 21, y - 10, 200, v->rows[i].label, TEXT2, a, 0); }
        { char b[24]; snprintf(b, sizeof b, "%d / %d", v->sel + 1, v->n); g_text(c, &f10b, 120, 216, b, DIM, 1, 1); }
        if (v->n > 1) { g_rect(c, 234, 34, 2, 172, TRACK, 1); float h = 172.f / v->n; if (h < 12) h = 12; g_rect(c, 234, 34 + (172 - h) * pos / (v->n - 1), 2, h, ACC, 1); }
        if (pos != v->sel) th_next_ms = 16;
        break; }
    case SC_SETTINGS:
        header(c, v->title);
        if (v->n > 7) { float h = 172.f * 7 / v->n; g_rect(c, 234, 34, 2, 172, TRACK, 1); g_rect(c, 234, 34 + (172 - h) * v->top / (v->n - 7), 2, h, ACC, 1); }
        for (int i = 0; i < 7 && v->top + i < v->n; i++) { const vrow *r = &v->rows[v->top + i]; float y = 32 + i * 25; int on = v->top + i == v->sel;      /* 24：一屏 7 行，多了滚动 */
            if (on) { cut_box(c, 10, y, 220, 23, 7, SURF2, 1); g_rect(c, 10, y, 3, 23, ACC, 1); }
            g_text(c, &f13x, 21, y + 1, r->label, on ? TEXT : TEXT2, on ? 1 : .8f, 0);
            if (r->lvl) for (int k = 0; k < 10; k++) g_rect(c, 146 + k * 8, y + 6, 6, 10, k < r->lvl - 1 ? (on ? ACC : MUTED) : TRACK, 1);
            else if (r->value) g_text(c, &f11b, 222, y + 3, r->value, on ? ACC : MUTED, 1, 2); }
        break;
    case SC_SYSTEMS:
        header(c, v->title);
        for (int i = 0; i < 7 && v->top + i < v->n; i++) { const vrow *r = &v->rows[v->top + i]; float y = 32 + i * 25; int on = v->top + i == v->sel, ck = !(r->chk & 1), dim = r->chk > 2; float a = dim ? .4f : 1;
            if (on) { cut_box(c, 10, y, 220, 23, 7, SURF2, 1); g_rect(c, 10, y, 3, 23, ACC, 1); }
            g_text(c, &f12b, 21, y + 3, r->label, on ? TEXT : TEXT2, a, 0);
            cut_box(c, 186, y + 5, 36, 13, 4, TRACK, 1); g_rect(c, ck ? 205 : 188, y + 7, 15, 9, ck ? ACC : DIM, a); }
        if (v->n > 7) { float h = 172.f * 7 / v->n; g_rect(c, 234, 34, 2, 172, TRACK, 1); g_rect(c, 234, 34 + (172 - h) * v->top / (v->n - 7), 2, h, ACC, 1); }
        break;
    case SC_ABOUT:
        header(c, v->title);
        for (int i = 0; i < v->n; i++) { float y = 38 + i * 21; g_text(c, &f11b, 20, y, v->rows[i].label, DIM, 1, 0); if (v->rows[i].value) g_text_fit(c, &f11b, 222, y, 150, v->rows[i].value, TEXT2, 1, 2); }
        break;
    }
    if (v->screen != SC_BOOT) { battery(c, v); bottom(c, v); }
    scan(c);
    /* 故障闪烁：每 3–6 秒闪 0.05–0.12 秒；没人按键时不闪（省电） */
    if (!slow) { gl_wait -= dt; if (gl_wait <= 0) { ev = rnd(&seed); gl_left = .05f + (rnd(&seed) % 8) * .01f; gl_wait = 3 + (rnd(&seed) % 31) * .1f; }
        if (gl_left > 0) { static int fr; glitch(c, ev ^ (++fr * 0x85EBCA6Bu)); gl_left -= dt; if (th_next_ms > 40) th_next_ms = 40; } }
    last_screen = v->screen; last_n = v->n;
    st_us += usec() - t0; { static double since; double now = usec(); if (!since || slow || v->screen != SC_HOME) { since = now; st_n = 0; st_us = 0; } if (++st_n >= 300) { fprintf(stderr, "neon: %.1f ms per frame, %.1f frames/s (last 300)\n", st_us / st_n / 1000, st_n * 1e6 / (now - since)); since = now; st_n = 0; st_us = 0; } }
}
const theme TH_NEON = { "neon", "NEON", HOME_CAROUSEL, 6, 7, 8, 1, draw };
