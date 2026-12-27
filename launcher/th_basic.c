// th_basic.c —— BASIC 主题：纯黑底白字，照 MinUI 的样子。不做动画，只在内容变了时重画，最省电最快。
//   主页形态：HOME_LIST（竖着的平台列表）。
#include <stdio.h>
#include <string.h>
#include "sl.h"
#include "i18n.h"
#define WHITE RGB(255,255,255)
#define BLACK RGB(0,0,0)
#define GREY  RGB(150,150,150)
#define DARK  RGB(42,42,42)
#define PITCH 32
/* 26：时钟和电池同一个框。主页第一行名字太长、放不下时，这一屏不显示时钟 */
static int clock_on(const view *v) { return v->clock && !(v->screen == SC_HOME && v->n && g_text_w(&f16x, v->rows[v->top].label) > (v->bat_ok ? (v->bat_chg ? 124 : 130) : 150)); }
static void battery(canvas *c, const view *v) {
    int ck = clock_on(v), cw = ck ? g_text_w(&f10b, v->clock) + 6 : 0;
    if (!v->bat_ok) { if (ck) { g_rrect(c, 232 - cw - 14, 8, cw + 14, 22, 11, DARK, 1); g_text(c, &f10b, 222, 11, v->clock, WHITE, 1, 2); } return; }
    int chg = v->bat_chg, x = chg ? 190 : 200;
    g_rrect(c, x - cw, 8, 232 - x + cw, 22, 11, DARK, 1); if (ck) g_text(c, &f10b, x - cw + 10, 11, v->clock, WHITE, 1, 0);
    if (chg) { float p[8] = { x + 13, 12, x + 8, 20, x + 11, 20, x + 9, 26 }, q[8] = { x + 9, 26, x + 15, 18, x + 12, 18, x + 13, 12 }; g_poly(c, p, 4, WHITE, 1); g_poly(c, q, 4, WHITE, 1); }
    int low = v->bat_pct < 15 && !chg, w = (v->bat_pct * 12 + 50) / 100; if (w < 1) w = 1;
    uint32_t col = low ? RGB(255, 90, 90) : WHITE;
    g_rrect(c, 207, 14, 16, 10, 2, col, 1); g_rect(c, 209, 16, 12, 6, DARK, 1); g_rect(c, 223, 17, 2, 4, col, 1);
    g_rect(c, 209, 16, w, 6, col, 1);
}
static void hint(canvas *c, float x, const char *btn, const char *label, int right) {   /* right = 1 时 x 是右边界 */
    int bw = strlen(btn) > 1 ? g_text_w(&f9b, btn) + 12 : 18, lw = g_text_w(&f10b, label), w = 6 + bw + 6 + lw + 10;
    if (right) x -= w;
    g_rrect(c, x, 208, w, 26, 13, DARK, 1);
    g_rrect(c, x + 4, 212, bw, 18, 9, RGB(200,200,200), 1);
    g_text(c, &f9b, x + 4 + bw / 2.f, 214, btn, BLACK, 1, 1);
    g_text(c, &f10b, x + 4 + bw + 6, 213, label, WHITE, 1, 0);
}
static void bottom(canvas *c, const view *v) {
    if (v->toast) {
        int w = g_text_w(&f10b, v->toast) + 28; if (w > 224) w = 224;
        g_rrect(c, 120 - w / 2.f, 208, w, 26, 13, WHITE, 1);
        g_text_fit(c, &f10b, 120, 213, 200, v->toast, BLACK, 1, 1);
        return;
    }
    if (v->hl_btn) hint(c, 8, v->hl_btn, v->hl_txt, 0);
    if (v->hr_btn) hint(c, 232, v->hr_btn, v->hr_txt, 1);
}
static void scrollbar(canvas *c, const view *v, float y0, int rows) {
    if (v->n <= rows) return;
    float h = rows * PITCH - 4, th = h * rows / v->n; if (th < 14) th = 14;
    float ty = y0 + (h - th) * v->top / (float)(v->n - rows);
    g_rect(c, 235, y0, 2, h, RGB(50,50,50), 1); g_rect(c, 235, ty, 2, th, GREY, 1);
}
static void list(canvas *c, const view *v, float y0, int rows, int full) {   /* full = 1：选中条占满整行、右边有值（设置页） */
    for (int i = 0; i < rows && v->top + i < v->n; i++) {
        const vrow *r = &v->rows[v->top + i]; int sel = v->top + i == v->sel; float y = y0 + i * PITCH;
        int maxw = full ? (r->value || r->chk ? 160 : 200) : (y0 < 20 && i == 0 && v->bat_ok ? 160 : 200);
        if (sel) { int w = g_text_w(&f16x, r->label) + 24; if (w > maxw + 24) w = maxw + 24; if (full) w = 224; g_rrect(c, 8, y, w, 28, 14, WHITE, 1); }
        g_text_fit(c, &f16x, 20, y + 2, maxw, r->label, sel ? BLACK : WHITE, r->chk > 2 ? .45f : 1, 0);
        if (r->chk) { int on = !(r->chk & 1), dim = r->chk > 2; float sx = 190, a = dim ? .35f : 1;      /* 23：开关 */
            g_rrect(c, sx, y + 6, 32, 16, 8, on ? (sel ? RGB(40,40,40) : WHITE) : (sel ? RGB(190,190,190) : RGB(70,70,70)), a); g_circle(c, on ? sx + 24 : sx + 8, y + 14, 5.5f, on ? (sel ? WHITE : BLACK) : (sel ? WHITE : GREY), a); }
        if (full && r->value) g_text(c, &f11b, 222, y + 7, r->value, sel ? RGB(60,60,60) : GREY, 1, 2);
    }
    scrollbar(c, v, y0, rows);
}
static void draw(canvas *c, const view *v, float t) {
    (void)t;
    g_clear(c, BLACK);
    switch (v->screen) {
    case SC_BOOT:
        g_text(c, &f24x, 120, 92, v->msg_title, WHITE, 1, 1);
        if (v->msg_body) g_text(c, &f10b, 120, 134, v->msg_body, GREY, 1, 1);
        g_rrect(c, 60, 172, 120, 4, 2, RGB(50,50,50), 1);
        if (v->progress > .01f) { float w = 120 * v->progress; if (w < 4) w = 4; g_rrect(c, 60, 172, w, 4, 2, WHITE, 1); }
        return;
    case SC_LOADING:                            /* 21：开游戏时整屏载入画面，模拟器画出第一帧之前一直是它 */
        if (v->thumb) { g_rrect(c, 54, 38, 132, 100, 5, RGB(60,60,60), 1); g_image_fill(c, v->thumb, 128, 96, 56, 40, 128, 96, 3, 1); }
        { float y = v->thumb ? 150 : 84; g_text_fit(c, &f16x, 120, y, 212, v->title, WHITE, 1, 1); g_text(c, &f12b, 120, y + 30, v->msg_title, GREY, 1, 1); if (v->msg_body) g_text(c, &f9b, 120, y + 54, v->msg_body, RGB(100,100,100), 1, 1); }
        return;
    case SC_RESUMEQ:                            /* 开游戏时发现有即时存档：接着玩还是从头开 */
        g_text_fit(c, &f10b, 20, 12, 160, v->title, GREY, 1, 0);
        g_rrect(c, 54, 34, 132, 100, 5, RGB(60,60,60), 1);
        if (v->thumb) g_image_fill(c, v->thumb, 128, 96, 56, 36, 128, 96, 3, 1);
        else { g_rrect(c, 56, 36, 128, 96, 3, BLACK, 1); g_text(c, &f10b, 120, 76, T("No picture"), GREY, 1, 1); }
        g_text(c, &f9b, 120, 135, v->msg_body, GREY, 1, 1);
        for (int i = 0; i < v->n; i++) { float y = 151 + i * 28; int sel = i == v->sel;
            if (sel) g_rrect(c, 54, y, 132, 26, 13, WHITE, 1);
            g_text(c, &f16x, 120, y + 1, v->rows[i].label, sel ? BLACK : WHITE, 1, 1); }
        break;
    case SC_EMPTY:
        g_text(c, &f16x, 120, 84, v->msg_title, WHITE, 1, 1);
        g_text_wrap(c, &f10b, 28, 116, 184, 15, 4, v->msg_body, GREY, 1);
        break;
    case SC_WEB: {                              /* 24：游戏管理：两步 + 网址 + 连接状态 */
        g_text(c, &f10b, 20, 12, v->title, GREY, 1, 0);
        for (int i = 0; i < 2; i++) { float y = 42 + i * 26; char b[4] = { (char)('1' + i), 0 }; g_circle(c, 29, y + 9, 9, RGB(200,200,200), 1); g_text(c, &f10b, 29, y + 1, b, BLACK, 1, 1); g_text_fit(c, &f12b, 46, y, 186, v->rows[i].label, WHITE, 1, 0); }
        g_rrect(c, 20, 94, 200, 36, 12, WHITE, 1); g_text(c, &f16x, 120, 100, v->msg_title, BLACK, 1, 1);
        { char b[80]; snprintf(b, sizeof b, "%s %s", T("or"), v->msg_body); g_text(c, &f10b, 120, 137, b, GREY, 1, 1); }
        g_rect(c, 20, 164, 200, 1, RGB(50,50,50), 1);
        { uint32_t col = v->web >= 2 && v->web < 5 ? RGB(110,220,140) : v->web ? RGB(255,190,90) : RGB(120,120,120); int w = g_text_w(&f12b, v->rows[2].label) + 16; g_circle(c, 120 - w / 2.f + 4, 184, 4, col, 1); g_text(c, &f12b, 120 - w / 2.f + 16, 175, v->rows[2].label, v->web ? WHITE : GREY, 1, 0); }
        break; }
    case SC_HOME:
        list(c, v, 8, TH_BASIC.rows_plain, 0);
        break;
    case SC_GAMES:
        g_text_fit(c, &f10b, 20, 12, 160, v->title, GREY, 1, 0);
        list(c, v, 34, TH_BASIC.rows_titled, 0);
        break;
    case SC_SETTINGS: case SC_SYSTEMS:
        g_text(c, &f10b, 20, 12, v->title, GREY, 1, 0);
        list(c, v, 34, TH_BASIC.rows_titled, 1);
        break;
    case SC_ABOUT:
        g_text(c, &f10b, 20, 12, v->title, GREY, 1, 0);
        for (int i = 0; i < v->n && i < TH_BASIC.rows_about; i++) {
            float y = 40 + i * 23;
            g_text(c, &f11b, 20, y, v->rows[i].label, GREY, 1, 0);
            if (v->rows[i].value) g_text_fit(c, &f11b, 222, y, 150, v->rows[i].value, WHITE, 1, 2);
        }
        break;
    }
    battery(c, v);
    bottom(c, v);
}
const theme TH_BASIC = { "basic", "BASIC", HOME_LIST, 6, 5, 7, 0, draw };
