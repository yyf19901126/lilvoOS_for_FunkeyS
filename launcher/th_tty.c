// th_tty.c —— TTY 主题（21）：黑底绿字的终端样子。规矩照 DS Micro 的 tty_ui.inc（95）：
//   只是外观，不能输入命令；文字用原文，只换包装：root@lilvo 提示符、[ OK ] 前缀、点线、[####----] 滑条、反色选中条、底部状态条。
//   字：Fusion Pixel 12px 等宽（tty_font12.c，OFL），半宽 6、全宽 12，一屏 40 列 x 20 行，不做抗锯齿。存档缩略图保持彩色。
//   主页形态：HOME_LIST（竖列表，1a）：左边平台列表，右边是选中平台的字符画主机。
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "sl.h"
#include "i18n.h"
#include "tty_art.h"
extern const int tty12_n; extern const uint16_t tty12_cp[]; extern const uint16_t tty12_bm[][12]; extern const uint8_t tty12_half[];
#define T_BG  0x020803
#define T_G   0x2BE25A
#define T_HI  0x96FFAA
#define T_DIM 0x148C36
#define T_DK  0x0A461C
#define ST_Y  228                                      /* 状态条 */
#define HOME_ROWS 11
#define GAME_ROWS 12
static int find(int cp) {
    if (cp < 0 || cp > 0xFFFF) return -1;
    int lo = 0, hi = tty12_n - 1;
    while (lo <= hi) { int m = (lo + hi) / 2; if (tty12_cp[m] == cp) return m; if (tty12_cp[m] < cp) lo = m + 1; else hi = m - 1; }
    return -1;
}
/* 自己画的半宽制表符：位 0 上 1 下 2 左 3 右；16 = 双横线；32 = ▒；64 = █；128 = ░ */
static int box(int cp) {
    switch (cp) {
    case 0x2500: return 4 | 8;      case 0x2502: return 1 | 2;      case 0x250C: return 2 | 8;      case 0x2510: return 2 | 4;
    case 0x2514: return 1 | 8;      case 0x2518: return 1 | 4;      case 0x251C: return 1 | 2 | 8;  case 0x2524: return 1 | 2 | 4;
    case 0x252C: return 2 | 4 | 8;  case 0x2534: return 1 | 4 | 8;  case 0x253C: return 15;         case 0x2550: return 4 | 8 | 16;
    case 0x255E: return 1 | 2 | 8 | 16; case 0x2561: return 1 | 2 | 4 | 16;
    case 0x2592: return 32;         case 0x2588: return 64;         case 0x2591: return 128;
    }
    return 0;
}
static int cpw(int cp) { if (box(cp)) return 6; int i = find(cp); if (i < 0) return 6; return tty12_half[i >> 3] >> (i & 7) & 1 ? 6 : 12; }
static void blk(canvas *c, int x, int y, int w, int h, uint32_t col) {
    if (x < 0) { w += x; x = 0; } if (y < 0) { h += y; y = 0; } if (x + w > SW) w = SW - x; if (y + h > SH) h = SH - y;
    for (int j = 0; j < h; j++) { uint32_t *p = &c->px[(y + j) * SW + x]; for (int i = 0; i < w; i++) p[i] = col; }
}
static int glyph(canvas *c, int cp, int x, int y, uint32_t col) {
    int m = box(cp);
    if (m) {
        if (m & (32 | 64 | 128)) { for (int r = 0; r < 12; r++) for (int b = 0; b < 6; b++) if (m & 64 || (m & 32 && ((r + b) & 1)) || (m & 128 && !(r & 1) && !((b + r / 2) & 1))) blk(c, x + b, y + r, 1, 1, col); return 6; }
        if (m & 1) blk(c, x + 2, y, 1, 6, col);
        if (m & 2) blk(c, x + 2, y + 5, 1, 7, col);
        if (m & 16) { int x0 = m & 4 ? x : x + 2, x1 = m & 8 ? x + 6 : x + 3; blk(c, x0, y + 4, x1 - x0, 1, col); blk(c, x0, y + 6, x1 - x0, 1, col); }
        else { if (m & 4) blk(c, x, y + 5, 3, 1, col); if (m & 8) blk(c, x + 2, y + 5, 4, 1, col); }
        return 6;
    }
    int i = find(cp); if (i < 0) i = find('?'); if (i < 0) return 6;
    int w = tty12_half[i >> 3] >> (i & 7) & 1 ? 6 : 12; const uint16_t *g = tty12_bm[i];
    for (int r = 0; r < 12; r++) { unsigned v = g[r]; if (!v) continue; for (int b = 0; b < w; b++) if (v >> (11 - b) & 1) blk(c, x + b, y + r, 1, 1, col); }
    return w;
}
static int tw(const char *s) { int w = 0; const char *p = s; while (*p) { int cp = g_utf8_next(&p); if (cp < 0) break; w += cpw(cp); } return w; }
static int text(canvas *c, int x, int y, const char *s, uint32_t col) { const char *p = s; while (*p) { int cp = g_utf8_next(&p); if (cp < 0) break; x += glyph(c, cp, x, y, col); } return x; }
static void center(canvas *c, int cx, int y, const char *s, uint32_t col) { text(c, cx - tw(s) / 2, y, s, col); }
static void right(canvas *c, int xr, int y, const char *s, uint32_t col) { text(c, xr - tw(s), y, s, col); }
static void cut(char *o, int n, const char *s, int maxw) {      /* 太长就截断加 ".." */
    snprintf(o, n, "%s", s); if (tw(o) <= maxw) return;
    int k = (int)strlen(o);
    while (k > 0) { do k--; while (k > 0 && (o[k] & 0xC0) == 0x80); o[k] = 0; if (tw(o) + 12 <= maxw) break; }
    if (k + 3 < n) strcat(o, "..");
}
static int fit(canvas *c, int x, int y, int maxw, const char *s, uint32_t col) { char b[320]; cut(b, sizeof b, s, maxw); return text(c, x, y, b, col); }
static void frame(canvas *c, int x, int y, int w, int h, uint32_t col) { blk(c, x, y, w, 1, col); blk(c, x, y + h - 1, w, 1, col); blk(c, x, y, 1, h, col); blk(c, x + w - 1, y, 1, h, col); }
static void rule(canvas *c, int x0, int x1, int y, uint32_t col) { blk(c, x0, y, x1 - x0, 1, col); }
static void lead(char *o, int n, int cols, const char *pre, const char *l, const char *r) {      /* "前缀 左 ....... 右" */
    int k = cols - (tw(pre) + tw(l) + tw(r)) / 6 - 2; if (k < 1) k = 1; if (k > 60) k = 60;
    char d[64]; memset(d, '.', k); d[k] = 0;
    if (r && r[0]) snprintf(o, n, "%s%s %s %s", pre, l, d, r); else snprintf(o, n, "%s%s", pre, l);
}
static int wrap(canvas *c, int x, int y, int cols, int maxlines, const char *s, uint32_t col) {
    int line = 0; const char *p = s;
    while (*p && line < maxlines) {
        while (*p == ' ') p++;
        const char *q = p, *brk = 0; int w = 0;
        while (*q) { const char *q0 = q; int cp = g_utf8_next(&q); if (cp < 0) break; int cw = cpw(cp) / 6; if (w + cw > cols) { q = q0; break; } w += cw; if (cp == ' ') brk = q0; else if (cp >= 0x2E80) brk = q; }
        const char *end = *q && brk && brk > p ? brk : q;
        char b[200]; int n = (int)(end - p); if (n > 199) n = 199; memcpy(b, p, n); b[n] = 0;
        text(c, x, y + line * 14, b, col); line++; p = end;
    }
    return line;
}
static int tag(canvas *c, int x, int y, const char *t, uint32_t col) { x = text(c, x, y, "[", T_DIM); x = text(c, x, y, t, col); return text(c, x, y, "] ", T_DIM); }
static const char *tagof(const char *m) {      /* 提示语原文不改，只按内容挑前缀 */
    if (strstr(m, "ailed") || strstr(m, "ould not") || strstr(m, "stopped") || strstr(m, "失败") || strstr(m, "没能") || strstr(m, "缺少") || strstr(m, "不完整") || strstr(m, "不是") || strstr(m, "missing") || strstr(m, "incomplete") || !strncmp(m, "Not a ", 6) || strstr(m, "停止")) return "FAIL";      /* 24：中文提示按中文挑 */
    if (strstr(m, "not ") || strstr(m, " first") || strstr(m, "at least") || strstr(m, "No games") || strstr(m, "empty") || strstr(m, "Battery") || strstr(m, "没有") || strstr(m, "没装") || strstr(m, "请") || strstr(m, "至少") || strstr(m, "电量")) return "WARN";
    if (strstr(m, "oading") || strstr(m, "aving") || strstr(m, "正在")) return " .. ";
    return " OK ";
}
static void path_of(char *o, int n, const view *v) { snprintf(o, n, v->plat < 0 ? "~/recent" : "~/%s", v->plat < 0 ? "" : PLAT_ID[v->plat]); for (int i = 2; o[i]; i++) o[i] = (char)tolower((unsigned char)o[i]); }
static int prompt(canvas *c, int y, const char *path, const char *cmd, float t, int cursor) {
    int x = text(c, 4, y, "root@lilvo", T_HI); x = text(c, x, y, ":", T_G); x = text(c, x, y, path, T_DIM); x = text(c, x, y, "# ", T_G);
    x = fit(c, x, y, SW - x - 10, cmd, T_HI);
    if (cursor && !((int)(t * 2) & 1)) blk(c, x + 2, y + 1, 6, 11, T_G);
    return x;
}
static void art(canvas *c, int p, int x, int y) {
    if (p < 0 || p >= NPLAT) return;
    for (int r = 0; r < 9; r++) { const char *s = TTY_ART[p][r]; int xx = x;
        while (*s) { int cp = g_utf8_next(&s); if (cp < 0) break; xx += cp == '#' ? glyph(c, 0x2592, xx, y + r * 12, T_DK) : glyph(c, cp, xx, y + r * 12, T_G); } }
}
static int artw(int p) { int m = 0; if (p >= 0 && p < NPLAT) for (int r = 0; r < 9; r++) { int w = tw(TTY_ART[p][r]); if (w > m) m = w; } return m; }
static void banner(canvas *c, int x, int y, uint32_t col) {      /* 大字 LILVO */
    static const char *B[5][5] = { { "X...", "X...", "X...", "X...", "XXXX" }, { "XXX", ".X.", ".X.", ".X.", "XXX" }, { "X...", "X...", "X...", "X...", "XXXX" },
                                   { "X...X", "X...X", ".X.X.", ".X.X.", "..X.." }, { "XXXX", "X..X", "X..X", "X..X", "XXXX" } };
    for (int k = 0; k < 5; k++) { int w = (int)strlen(B[k][0]); for (int r = 0; r < 5; r++) for (int q = 0; q < w; q++) if (B[k][r][q] == 'X') blk(c, x + q * 8, y + r * 10, 7, 9, col); x += w * 8 + 8; }
}
static void status(canvas *c, const view *v) {
    char l[64] = "", bt[16] = "", b[32];
    blk(c, 0, ST_Y, SW, 12, T_DIM);
    if (v->hl_btn) { snprintf(b, sizeof b, " %s %s", v->hl_btn, v->hl_txt); strcat(l, b); }
    if (v->hr_btn) { snprintf(b, sizeof b, "%s%s %s", l[0] ? "   " : " ", v->hr_btn, v->hr_txt); strcat(l, b); }
    text(c, 0, ST_Y, l, T_BG);
    if (v->bat_ok) snprintf(bt, sizeof bt, "%d%%%s ", v->bat_pct, v->bat_chg ? "+" : ""); if (v->clock) { char q[24]; snprintf(q, sizeof q, "%s %s", v->clock, bt); right(c, SW, ST_Y, q, T_BG); } else if (bt[0]) right(c, SW, ST_Y, bt, T_BG);
}
static void toast(canvas *c, const view *v) {
    if (!v->toast) return;
    const char *t = tagof(v->toast); int lines = tw(v->toast) / 6 > 31 ? 2 : 1, h = lines * 14 + 8, y = ST_Y - h - 2;
    blk(c, 0, y, SW, h, T_BG); frame(c, 0, y, SW, h, T_DIM);
    int x = tag(c, 5, y + 5, t, !strcmp(t, " OK ") ? T_HI : T_G); wrap(c, x, y + 5, 31, lines, v->toast, T_HI);
}
static void thumb(canvas *c, const view *v, int x, int y) {
    frame(c, x - 2, y - 2, 132, 100, T_DIM);
    if (v->thumb) for (int j = 0; j < 96; j++) memcpy(&c->px[(y + j) * SW + x], v->thumb + j * 128, 128 * 4);
    else { for (int j = 0; j < 96; j += 12) for (int i = 0; i + 6 <= 128; i += 6) glyph(c, 0x2591, x + i, y + j, T_DK); center(c, x + 64, y + 42, T(" no picture "), T_DIM); }
}
static void draw(canvas *c, const view *v, float t) {
    char b[320], p[24];
    for (int i = 0; i < SW * SH; i++) c->px[i] = T_BG;
    th_next_ms = 500;                                      /* 只有光标在闪 */
    switch (v->screen) {
    case SC_BOOT: {
        static const char *L[4] = { "Started display service", "Started key service", "Mounted game card", "Loaded game list" };
        static const char SP[4] = { '|', '/', '-', '\\' };
        banner(c, 28, 26, T_HI); text(c, 28, 86, "lilvo OS", T_G); right(c, 212, 86, "for FunKey S", T_DIM);
        int n = v->progress < .15f ? 1 : v->progress < .4f ? 2 : v->progress < .85f ? 3 : 4;
        for (int i = 0; i < n; i++) { int last = i == n - 1 && v->progress < .98f; char s[8] = " OK "; if (last) { strcpy(s, " .. "); s[1] = s[2] = SP[(int)(t * 10) & 3]; }
            int x = tag(c, 28, 114 + i * 14, s, last ? T_G : T_HI); text(c, x, 114 + i * 14, T(L[i]), T_G); }
        int k = (int)(v->progress * 28 + .5f); if (k > 28) k = 28; for (int i = 0; i < 28; i++) b[i] = i < k ? '#' : '-'; b[28] = 0;
        int x = text(c, 28, 186, "[", T_DIM); x = text(c, x, 186, b, T_G); text(c, x, 186, "]", T_DIM);
        th_next_ms = 90; return; }
    case SC_LOADING: {
        path_of(p, sizeof p, v); snprintf(b, sizeof b, "run"); prompt(c, 3, p, b, t, 0);
        int y = v->thumb ? 24 : 84;
        if (v->thumb) { thumb(c, v, 56, y); y += 108; }
        fit(c, 4, y, SW - 8, v->title, T_HI); { int x = tag(c, 4, y + 20, " .. ", T_G); x = text(c, x, y + 20, v->msg_title, T_G); blk(c, x + 4, y + 21, 6, 11, T_G); }
        blk(c, 0, ST_Y, SW, 12, T_DIM); text(c, 0, ST_Y, v->msg_body ? " " : T(" Loading"), T_BG); if (v->msg_body) text(c, 6, ST_Y, v->msg_body, T_BG);
        return; }
    case SC_RESUMEQ: {
        path_of(p, sizeof p, v); prompt(c, 3, p, "resume?", t, 1);
        fit(c, 4, 20, SW - 8, v->title, T_HI); thumb(c, v, 56, 40); center(c, 120, 141, v->msg_body, T_DIM);
        for (int i = 0; i < v->n; i++) { int y = 162 + i * 20, on = i == v->sel; if (on) blk(c, 40, y, 160, 17, T_G);
            text(c, 46, y + 3, on ? ">" : " ", T_BG); text(c, 60, y + 3, v->rows[i].label, on ? T_BG : T_G); }
        break; }
    case SC_EMPTY: {
        int x = prompt(c, 3, "~", "ls roms", t, 0); (void)x; text(c, 4, 30, v->msg_title, T_HI); wrap(c, 4, 54, 38, 4, v->msg_body, T_G);
        break; }
    case SC_WEB: {      /* 24：游戏管理 */
        prompt(c, 3, "~", "web start", t, 1);
        for (int i = 0; i < 2; i++) { snprintf(b, sizeof b, "%d. %s", i + 1, v->rows[i].label); text(c, 4, 34 + i * 20, b, T_G); }
        frame(c, 20, 78, 200, 34, T_DIM); center(c, 120, 89, v->msg_title, T_HI); snprintf(b, sizeof b, "%s %s", T("or"), v->msg_body); center(c, 120, 120, b, T_DIM);
        rule(c, 4, 236, 146, T_DK); { int x = tag(c, 4, 158, v->web == 2 || v->web == 3 ? " OK " : v->web == 1 || v->web == 5 ? "WARN" : " .. ", v->web >= 2 ? T_HI : T_G); x = text(c, x, 158, v->rows[2].label, v->web ? T_HI : T_G); if ((int)(t * 2) & 1) blk(c, x + 4, 159, 6, 11, T_G); }
        break; }
    case SC_HOME: {
        prompt(c, 3, "~", "ls roms", t, 1);
        if (v->n > HOME_ROWS) { snprintf(b, sizeof b, "%d/%d", v->sel + 1, v->n); right(c, SW - 4, 3, b, T_DIM); }
        for (int i = 0; i < HOME_ROWS && v->top + i < v->n; i++) { const vrow *r = &v->rows[v->top + i]; int y = 20 + i * 18, on = v->top + i == v->sel;
            if (on) blk(c, 0, y, 136, 17, T_G);
            text(c, 4, y + 3, on ? ">" : " ", T_BG); fit(c, 16, y + 3, 118, r->label, on ? T_BG : T_G); }
        blk(c, 140, 20, 1, 198, T_DK);
        if (v->n) { const vrow *r = &v->rows[v->sel]; int w = artw(r->plat); art(c, r->plat, 191 - w / 2, 26);
            rule(c, 146, 236, 142, T_DK); int l = wrap(c, 146, 150, 15, 2, r->label, T_HI); text(c, 146, 152 + l * 14, r->sub ? r->sub : "", T_G); }
        break; }
    case SC_GAMES: {
        path_of(p, sizeof p, v); prompt(c, 3, p, "ls", t, 1);
        if (v->n > GAME_ROWS) { snprintf(b, sizeof b, "%d/%d", v->sel + 1, v->n); right(c, SW - 4, 3, b, T_DIM); }
        for (int i = 0; i < GAME_ROWS && v->top + i < v->n; i++) { int y = 20 + i * 17, on = v->top + i == v->sel;
            if (on) blk(c, 0, y, SW, 16, T_G);
            text(c, 4, y + 2, on ? ">" : " ", T_BG); fit(c, 16, y + 2, SW - 24, v->rows[v->top + i].label, on ? T_BG : T_G); }
        break; }
    case SC_SETTINGS:
        prompt(c, 3, "~", "settings", t, 1);
        for (int i = 0; i < v->n; i++) { const vrow *r = &v->rows[i]; int y = 24 + i * 22, on = i == v->sel; char val[32] = "";
            if (r->lvl) { char s[12]; for (int k = 0; k < 10; k++) s[k] = k < r->lvl - 1 ? '#' : '-'; s[10] = 0; snprintf(val, sizeof val, "[%s] %2d", s, r->lvl - 1); }
            else if (r->value) snprintf(val, sizeof val, "%s", r->value);
            if (on) blk(c, 0, y, SW, 18, T_G);
            lead(b, sizeof b, 38, on ? "> " : "  ", r->label, val); text(c, 4, y + 3, b, on ? T_BG : T_G); }
        break;
    case SC_SYSTEMS:
        prompt(c, 3, "~", "systems", t, 1);
        if (v->n > GAME_ROWS) { snprintf(b, sizeof b, "%d/%d", v->sel + 1, v->n); right(c, SW - 4, 3, b, T_DIM); }
        for (int i = 0; i < GAME_ROWS && v->top + i < v->n; i++) { const vrow *r = &v->rows[v->top + i]; int y = 20 + i * 17, on = v->top + i == v->sel, ck = !(r->chk & 1), dim = r->chk > 2; char pre[16];
            if (on) blk(c, 0, y, SW, 16, T_G);
            snprintf(pre, sizeof pre, "%s[%c] ", on ? "> " : "  ", ck ? 'x' : ' '); lead(b, sizeof b, 38, pre, r->label, T(ck ? "ON" : "OFF")); text(c, 4, y + 2, b, on ? T_BG : dim ? T_DIM : T_G); }
        break;
    case SC_ABOUT:
        prompt(c, 3, "~", "about", t, 1);
        for (int i = 0; i < v->n; i++) { int y = 26 + i * 20; text(c, 4, y, v->rows[i].label, T_DIM); if (v->rows[i].value) right(c, SW - 6, y, v->rows[i].value, T_HI); }
        break;
    }
    status(c, v); toast(c, v);
}
const theme TH_TTY = { "tty", "TTY", HOME_LIST, HOME_ROWS, GAME_ROWS, 8, 1, draw };
