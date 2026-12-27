// osd.c —— 见 osd.h
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <sys/stat.h>
#include "osd.h"
#include "skin.h"
#include "i18n.h"
#define FILE_OSD "/run/fkds/s-osd"
int osd_poll(osd_t *o, long long now_ms) {
    static long long seen = -1; struct stat st;
    long long m = stat(FILE_OSD, &st) ? 0 : (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
    if (seen < 0) { seen = m; return 0; }
    if (m == seen) return 0;
    seen = m; FILE *f = fopen(FILE_OSD, "r"); if (!f) return 0;
    char l[80] = ""; if (!fgets(l, sizeof l, f)) l[0] = 0;
    fclose(f); l[strcspn(l, "\r\n")] = 0;
    if (!strncmp(l, "vol ", 4)) { o->kind = OSD_VOL; o->level = atoi(l + 4); }
    else if (!strncmp(l, "bright ", 7)) { o->kind = OSD_BRIGHT; o->level = atoi(l + 7); }
    else if (!strncmp(l, "text ", 5)) { osd_set(o, OSD_TEXT, T(l + 5), now_ms); return 1; }
    else return 0;
    o->until_ms = now_ms + 1500; return 1;
}
void osd_set(osd_t *o, int kind, const char *text, long long now_ms) { o->kind = kind; snprintf(o->text, sizeof o->text, "%s", text); o->until_ms = now_ms + (kind == OSD_TEXT ? 3500 : 1500); }
int osd_active(osd_t *o, long long now_ms) { if (o->kind && now_ms >= o->until_ms) o->kind = OSD_NONE; return o->kind != OSD_NONE; }
#define WHITE RGB(255,255,255)
static void level(canvas *c, int kind, int v) {
    const float x = 8, w = 30, h = 140, y = (SH - h) / 2; int neon = skin == SK_NEON;      /* 21：NEON 同一个竖条，换颜色、去圆角 */
    g_rrect(c, x, y, w, h, neon ? 0 : 10, neon ? 0x1A1030 : RGB(28,28,28), 1); if (neon) g_rect(c, x, y, 2, h, 0xFF2BD6, 1);
    for (int i = 0; i < 10; i++) g_rrect(c, x + 7, y + h - 38 - i * 10.4f, w - 14, 7.4f, neon ? 0 : 2, i < v ? (neon ? 0xFF2BD6 : WHITE) : neon ? 0x3A2466 : RGB(78,78,78), 1);
    float cx = x + w / 2, cy = y + h - 15;
    if (kind == OSD_BRIGHT) {                                 /* 小太阳 */
        g_circle(c, cx, cy, 3.4f, WHITE, 1);
        for (int k = 0; k < 8; k++) { float an = k * 3.14159f / 4, ca = cosf(an), sa = sinf(an), nx = -sa * .8f, ny = ca * .8f;
            float q[] = { cx + ca * 5.4f + nx, cy + sa * 5.4f + ny, cx + ca * 8 + nx, cy + sa * 8 + ny, cx + ca * 8 - nx, cy + sa * 8 - ny, cx + ca * 5.4f - nx, cy + sa * 5.4f - ny }; g_poly(c, q, 4, WHITE, 1); }
        return;
    }
    cx -= 3;                                                  /* 小喇叭；静音画斜杠 */
    g_rect(c, cx - 4, cy - 2.5f, 3.5f, 5, WHITE, 1);
    float tri[] = { cx - 1, cy - 2.5f, cx + 4, cy - 6, cx + 4, cy + 6, cx - 1, cy + 2.5f }; g_poly(c, tri, 4, WHITE, 1);
    if (v == 0) { float sl[] = { cx + 8, cy - 7, cx + 10, cy - 7, cx - 3, cy + 7, cx - 5, cy + 7 }; g_poly(c, sl, 4, RGB(255,90,90), 1); }
    else { g_rect(c, cx + 6, cy - 2, 1.5f, 4, WHITE, .85f); if (v > 5) g_rect(c, cx + 9, cy - 4, 1.5f, 8, WHITE, .85f); }
}
void osd_draw(canvas *c, const osd_t *o) {
    if (skin == SK_TTY) { if (o->kind == OSD_VOL || o->kind == OSD_BRIGHT) skin_tty_level(c, o->kind == OSD_BRIGHT, o->level); else if (o->kind) skin_tty_note(c, o->text, o->kind == OSD_TAG); return; }
    if (skin == SK_NEON && (o->kind == OSD_TEXT || o->kind == OSD_TAG)) { skin_neon_note(c, o->text, o->kind == OSD_TAG); return; }
    if (o->kind == OSD_VOL || o->kind == OSD_BRIGHT) level(c, o->kind, o->level);
    else if (o->kind == OSD_TEXT) { int w = g_text_w(&f10b, o->text) + 28; if (w > 228) w = 228; g_rrect(c, 120 - w / 2.f, 7, w, 26, 13, WHITE, 1); g_text_fit(c, &f10b, 120, 12, 204, o->text, RGB(0,0,0), 1, 1); }
    else if (o->kind == OSD_TAG) {
        int tw = g_text_w(&f9b, o->text), w = tw + 30; float x = SW - 8 - w, y = 8;
        g_rrect(c, x, y, w, 20, 10, WHITE, 1);
        float a[] = { x + 8, y + 10, x + 9.6f, y + 8.4f, x + 12.6f, y + 11.4f, x + 12.6f, y + 14.6f }, b[] = { x + 12.6f, y + 14.6f, x + 11.2f, y + 13, x + 17.4f, y + 5.8f, x + 19, y + 7.4f };   /* 对勾 */
        g_poly(c, a, 4, RGB(0,0,0), 1); g_poly(c, b, 4, RGB(0,0,0), 1);
        g_text(c, &f9b, x + 22, y + 3, o->text, RGB(0,0,0), 1, 0);
    }
}
