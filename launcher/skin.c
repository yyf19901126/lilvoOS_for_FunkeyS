// skin.c —— 见 skin.h。BASIC 的菜单从 s_retro.c 原样搬来；TTY / NEON 的颜色和 th_tty.c / th_neon.c 一致。
#include <stdio.h>
#include <string.h>
#include "skin.h"
#include "tty_ascii12.h"
#include "tty_zh12.h"
#include "i18n.h"
int skin;
void skin_set(const char *id) { skin = !id ? SK_BASIC : !strcmp(id, "tty") ? SK_TTY : !strcmp(id, "neon") ? SK_NEON : SK_BASIC; }
#define WHITE RGB(255,255,255)
#define GREY  RGB(150,150,150)
#define DARK  RGB(42,42,42)
/* ---------- BASIC ---------- */
static void hint(canvas *c, float x, const char *btn, const char *label, int right) {
    int bw = strlen(btn) > 1 ? g_text_w(&f9b, btn) + 12 : 18, lw = g_text_w(&f10b, label), w = 6 + bw + 6 + lw + 10;
    if (right) x -= w;
    g_rrect(c, x, 210, w, 26, 13, DARK, 1); g_rrect(c, x + 4, 214, bw, 18, 9, RGB(200,200,200), 1);
    g_text(c, &f9b, x + 4 + bw / 2.f, 216, btn, RGB(0,0,0), 1, 1); g_text(c, &f10b, x + 4 + bw + 6, 215, label, WHITE, 1, 0);
}
static void menu_basic(canvas *c, const skin_menu *m) {
    { int x = 20 + g_text_w(&f10b, m->plat) + 8; g_text(c, &f10b, 20, 12, m->plat, GREY, 1, 0); if (m->clock) g_text(c, &f10b, x, 12, m->clock, WHITE, 1, 0); } g_text_fit(c, &f10b, 228, 12, 124, m->title, GREY, 1, 2);
    for (int i = 0; i < m->n; i++) { float y = 32 + i * 29; int s = i == m->sel;
        if (s) g_rrect(c, 8, y, 224, 27, 13.5f, WHITE, 1);
        g_text(c, &f16x, 20, y + 1.5f, m->label[i], s ? RGB(0,0,0) : WHITE, 1, 0);
        if (m->value[i]) g_text(c, &f11b, 222, y + 6.5f, m->value[i], s ? RGB(60,60,60) : GREY, 1, 2); }
    if (m->msg) { int w = g_text_w(&f10b, m->msg) + 28; g_rrect(c, 120 - w / 2.f, 210, w, 26, 13, WHITE, 1); g_text(c, &f10b, 120, 215, m->msg, RGB(0,0,0), 1, 1); return; }
    hint(c, 8, m->l_btn, m->l_txt, 0); hint(c, 232, m->r_btn, m->r_txt, 1);
}
/* ---------- TTY（只有 ASCII；游戏名里的汉字用普通字体画） ---------- */
#define T_BG  0x020803
#define T_G   0x2BE25A
#define T_HI  0x96FFAA
#define T_DIM 0x148C36
static void blk(canvas *c, int x, int y, int w, int h, uint32_t col) { for (int j = y < 0 ? 0 : y; j < y + h && j < SH; j++) for (int i = x < 0 ? 0 : x; i < x + w && i < SW; i++) c->px[j * SW + i] = col; }
/* 24：汉字从 tty_zh12.h 取（只收 i18n.c 里出现的字），全宽 12 */
static const unsigned short *zh12(int cp) { for (unsigned i = 0; i < sizeof tty_zh12 / sizeof *tty_zh12; i++) if (tty_zh12[i].cp == cp) return tty_zh12[i].r; return 0; }
static int tt_w(const char *s) { int w = 0; while (*s) w += g_utf8_next(&s) > 126 ? 12 : 6; return w; }
static int tt(canvas *c, int x, int y, const char *s, uint32_t col) {
    while (*s) { int ch = g_utf8_next(&s), n = ch > 126 ? 12 : 6; const unsigned short *g = ch > 126 ? zh12(ch) : ch < 32 ? 0 : tty_ascii12[ch - 32]; if (!g) g = tty_ascii12['?' - 32];
        for (int r = 0; r < 12; r++) for (int b = 0; b < n; b++) if (g[r] >> (11 - b) & 1) blk(c, x + b, y + r, 1, 1, col);
        x += n; }
    return x;
}
static void frame(canvas *c, int x, int y, int w, int h) { blk(c, x, y, w, h, T_BG); blk(c, x, y, w, 1, T_DIM); blk(c, x, y + h - 1, w, 1, T_DIM); blk(c, x, y, 1, h, T_DIM); blk(c, x + w - 1, y, 1, h, T_DIM); }
static int ascii(const char *s) { for (; *s; s++) if ((unsigned char)*s > 126) return 0; return 1; }
static const char *tagof(const char *m) { return strstr(m, "ailed") || strstr(m, "ould not") || strstr(m, "失败") ? "FAIL" : strstr(m, "empty") || strstr(m, "Battery") || strstr(m, "空的") || strstr(m, "电量") ? "WARN" : strstr(m, "aving") || strstr(m, "oading") || strstr(m, "正在") ? " .. " : " OK "; }
static void menu_tty(canvas *c, const skin_menu *m) {
    char b[96], v[32], lo[24]; int k = 0; for (; m->plat[k] && k < 23; k++) lo[k] = m->plat[k] >= 'A' && m->plat[k] <= 'Z' ? m->plat[k] + 32 : m->plat[k]; lo[k] = 0;
    blk(c, 0, 0, SW, 34, T_BG);
    int x = tt(c, 4, 3, "root@lilvo", T_HI); x = tt(c, x, 3, ":", T_G); x = tt(c, x, 3, "~/", T_DIM); x = tt(c, x, 3, lo, T_DIM); x = tt(c, x, 3, "# ", T_G); tt(c, x, 3, "menu", T_HI);
    if (ascii(m->title)) { snprintf(b, 39, "%s", m->title); if (strlen(m->title) > 38) strcpy(b + 36, ".."); tt(c, 4, 18, b, T_G); } else g_text_fit(c, &f10b, 4, 17, 230, m->title, T_G, 1, 0);
    for (int i = 0; i < m->n; i++) { int y = 44 + i * 26, on = i == m->sel; v[0] = 0;
        if (m->lvl[i]) { char s[12]; for (int q = 0; q < 10; q++) s[q] = q < m->lvl[i] - 1 ? '#' : '-'; s[10] = 0; snprintf(v, sizeof v, "[%s] %2d", s, m->lvl[i] - 1); } else if (m->value[i]) snprintf(v, sizeof v, "%s", m->value[i]);
        int n = 38 - 2 - tt_w(m->label[i]) / 6 - tt_w(v) / 6 - 2; char d[48]; if (n < 1) n = 1; if (n > 40) n = 40; memset(d, '.', n); d[n] = 0;
        if (v[0]) snprintf(b, sizeof b, "%s%s %s %s", on ? "> " : "  ", m->label[i], d, v); else snprintf(b, sizeof b, "%s%s", on ? "> " : "  ", m->label[i]);
        blk(c, 0, y, SW, 20, on ? T_G : T_BG); tt(c, 4, y + 4, b, on ? T_BG : T_G); }
    if (m->msg) { frame(c, 0, 204, SW, 22); int q = tt(c, 5, 209, "[", T_DIM); const char *t = tagof(m->msg); q = tt(c, q, 209, t, !strcmp(t, " OK ") ? T_HI : T_G); q = tt(c, q, 209, "] ", T_DIM); tt(c, q, 209, m->msg, T_HI); }
    blk(c, 0, 228, SW, 12, T_DIM); snprintf(b, sizeof b, " %s %s   %s %s", m->l_btn, m->l_txt, m->r_btn, m->r_txt); tt(c, 0, 228, b, T_BG); if (m->clock) tt(c, SW - 36, 228, m->clock, T_BG);
}
void skin_tty_level(canvas *c, int bright, int v) {
    char s[12], l[64]; for (int i = 0; i < 10; i++) s[i] = i < v ? '#' : '-'; s[10] = 0; snprintf(l, sizeof l, "%s [%s] %2d", T(bright ? "brightness" : "volume"), s, v);
    int w = tt_w(l) + 12; frame(c, 120 - w / 2, 7, w, 20); tt(c, 126 - w / 2, 11, l, T_HI);
}
void skin_tty_note(canvas *c, const char *t, int tag) {
    char l[80]; snprintf(l, sizeof l, "%s", t); const char *g = tagof(t); int w = tt_w(l) + 42 + 12, x = tag ? SW - 4 - w : 120 - w / 2; frame(c, x, 7, w, 20);
    int q = tt(c, x + 6, 11, "[", T_DIM); q = tt(c, q, 11, g, !strcmp(g, " OK ") ? T_HI : T_G); q = tt(c, q, 11, "] ", T_DIM); tt(c, q, 11, l, T_HI);
}
/* ---------- NEON ---------- */
#define N_ACC 0xFF2BD6
#define N_TXT 0xF2F7FF
#define N_TX2 0x7FE9F5
#define N_MUT 0x4FCFE0
#define N_DIM 0x7A6EA6
#define N_S2  0x22143D
#define N_BG  0x0B0716
#define N_TRK 0x2A1A48
#define N_INK 0x12001A
static void cbox(canvas *c, float x, float y, float w, float h, float k, uint32_t col, float a) { float p[] = { x, y, x + w, y, x + w, y + h - k, x + w - k, y + h, x, y + h }; g_poly(c, p, 5, col, a); }
static void menu_neon(canvas *c, const skin_menu *m) {
    g_dim(c, N_BG, .45f);
    g_rect(c, 10, 9, 3, 12, N_ACC, 1); g_text(c, &f10b, 19, 8, m->plat, N_TX2, 1, 0); if (m->clock) g_text(c, &f10b, 27 + g_text_w(&f10b, m->plat), 8, m->clock, N_TXT, 1, 0); g_text_fit(c, &f10b, 230, 8, 124, m->title, N_MUT, 1, 2); g_rect(c, 10, 26, 220, 1, 0x3A2466, 1);
    for (int i = 0; i < m->n; i++) { float y = 34 + i * 29; int on = i == m->sel;
        if (on) { cbox(c, 10, y, 220, 26, 7, N_S2, .95f); g_rect(c, 10, y, 3, 26, N_ACC, 1); }
        g_text(c, &f13x, 21, y + 3, m->label[i], on ? N_TXT : N_TX2, on ? 1 : .85f, 0);
        if (m->lvl[i]) for (int k = 0; k < 10; k++) g_rect(c, 146 + k * 8, y + 8, 6, 10, k < m->lvl[i] - 1 ? (on ? N_ACC : N_MUT) : N_TRK, 1);
        else if (m->value[i]) g_text(c, &f11b, 222, y + 5, m->value[i], on ? N_ACC : N_MUT, 1, 2); }
    if (m->msg) { int w = g_text_w(&f10b, m->msg) + 26; cbox(c, 120 - w / 2.f, 211, w, 22, 6, N_ACC, 1); g_text(c, &f10b, 120, 214, m->msg, N_INK, 1, 1); }
    else { int x = 10 + g_text(c, &f10b, 10, 216, m->l_btn, N_ACC, 1, 0); g_text(c, &f10b, x + 6, 216, m->l_txt, N_TX2, .7f, 0);
           int w = g_text_w(&f10b, m->r_txt); g_text(c, &f10b, 230, 216, m->r_txt, N_TX2, .7f, 2); g_text(c, &f10b, 224 - w, 216, m->r_btn, N_ACC, 1, 2); }
    for (int y = 1; y < SH; y += 2) for (int x = 0; x < SW; x++) { uint32_t p = c->px[y * SW + x]; c->px[y * SW + x] = ((p >> 1) & 0x7F7F7F) + ((p >> 2) & 0x3F3F3F); }
}
void skin_neon_note(canvas *c, const char *t, int tag) {
    int w = g_text_w(&f10b, t) + 24; if (w > 228) w = 228; float x = tag ? SW - 8 - w : 120 - w / 2.f; cbox(c, x, 7, w, 22, 6, N_ACC, 1); g_text_fit(c, &f10b, x + w / 2.f - 1, 10, 210, t, N_INK, 1, 1);
}
void skin_menu_draw(canvas *c, const skin_menu *m) { if (skin == SK_TTY) menu_tty(c, m); else if (skin == SK_NEON) menu_neon(c, m); else menu_basic(c, m); }
