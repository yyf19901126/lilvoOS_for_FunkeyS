// s_retro.c —— LILVO S（FunKey S，单屏 240x240）的 libretro 前端：fkds_retro_<内核>（更新包 14，2026-12-27）
//   从 DS Micro 的 retro.c 改来。内核静态链接（每个内核一个程序），不同的地方：
//   - 画面：直接写显示服务 lilvo_s_dispd 的共享内存（RGB565，sdisp.h），只推画面占的那几行。
//       1x  = 一个游戏像素对一个屏幕像素，放不下就居中裁掉（GBA 240x160 正好；NES 256x224 左右各裁 8 列）
//       fit = 按比例放到最大（GB 160x144 → 240x216，正好 1.5 倍）
//       full = 拉满
//     默认 auto：宽 224–256、高不超过 240 的用 1x（裁一点），能 1x 放下且放大不到 1.25 倍的用 1x，其余 fit。
//   - 声音：自己重采样到 44100 Hz 直接写声卡（s_snd.c），按声卡缓冲的多少微调重采样比例，不会越攒越多或越来越少。
//       音量 0–10 是软件音量（/var/lib/fkds/lilvo/s-volume）。
//   - 15：Fn + 上下调音量、Fn + 左右调亮度（lilvo_s_keyd 做，这里只在屏上提示一下并重读音量）；GB 文件夹里的游戏用原版 Game Boy 的黄绿色单色屏。
//   - 15：合盖 / 长按 MENU 关机时自动存状态，下次开机接着玩（见 resume_save）。
//   - 游戏内菜单自己画（短按 MENU）：继续 / 存档 / 读档（左右换 1–4 号位）/ 音量 / 退出。
//   - 内核要跳帧信息时（gpsp 的自动跳帧）告诉它"现在慢了"。
//   - 电池存档 /boot/fkds/saves/<游戏名>.srm；即时存档 5 个位（位 0 = 退出时自动存），文件布局和 DS Micro 一样，见 s_states.h。
//   - 每 10 秒记一行速度（stat），退出时把这一局的日志尾巴留在 /var/lib/fkds/logs/s-emu.txt。
//   测试：S_RETRO_DUMP=目录（不连显示服务、不出声、不睡），S_RETRO_FRAMES=帧数，
//         S_RETRO_KEYS="帧号:键,..."（键：up down left right a b x y l r start select menu；按一帧），S_RETRO_SHOTS="帧号,..." 存 240x240 原始画面。
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <math.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <signal.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <linux/input.h>
#include "libretro.h"
#include "sdisp.h"
#include "gfx.h"
#include "s_snd.h"
#include "osd.h"
#include "skin.h"
#include "i18n.h"
#include "s_states.h"
#include "bt.h"
#include <pthread.h>
#include <poll.h>

#ifndef CORE_NAME
#define CORE_NAME "gba"
#endif
#define W SD_W
#define H SD_H
static const char *SAVE_DIR = "/boot/fkds/saves", *BIOS_DIR = "/boot/fkds/bios", *VAR = "/var/lib/fkds/lilvo";
static char rom_path[600], rom_title[300], srm_path[760], plat[16] = CORE_NAME;
static const char *dump; static long long t_start;
static void lg(const char *fmt, ...) {
    va_list a; va_start(a, fmt); struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    fprintf(stderr, "[%5ld.%03ld] ", (long)ts.tv_sec % 100000, ts.tv_nsec / 1000000); vfprintf(stderr, fmt, a); fputc('\n', stderr); fflush(stderr); va_end(a);
}
static long long now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static int read_int(const char *name, int def) { char p[200]; snprintf(p, sizeof p, "%s/%s", VAR, name); FILE *f = fopen(p, "r"); if (!f) return def; int v; if (fscanf(f, "%d", &v) != 1) v = def; fclose(f); return v; }
static void write_int(const char *name, int v) { if (dump) return; char p[200], t[210]; snprintf(p, sizeof p, "%s/%s", VAR, name); snprintf(t, sizeof t, "%s.tmp", p); FILE *f = fopen(t, "w"); if (!f) return; fprintf(f, "%d\n", v); fclose(f); rename(t, p); }

/* ================= 内核选项 ================= */
#define MAXV 96
static struct { char key[64], val[64]; } var[MAXV]; static int nvar;
static void var_set(const char *k, const char *v) {
    for (int i = 0; i < nvar; i++) if (!strcmp(var[i].key, k)) { snprintf(var[i].val, sizeof var[i].val, "%s", v); return; }
    if (nvar < MAXV) { snprintf(var[nvar].key, 64, "%s", k); snprintf(var[nvar].val, 64, "%s", v); nvar++; }
}
static void var_overrides(void) {      /* /boot/fkds/lilvo/retro-<内核>.cfg 里 "键=值" 可以改内核选项 */
    char p[200]; snprintf(p, sizeof p, "/boot/fkds/lilvo/retro-%s.cfg", CORE_NAME);
    FILE *f = fopen(p, "r"); if (!f) return;
    char line[200];
    while (fgets(line, sizeof line, f)) {
        char *e = strchr(line, '='); if (!e || line[0] == '#') continue; *e = 0;
        char *v = e + 1; v[strcspn(v, "\r\n")] = 0;
        char *k = line; while (*k == ' ') k++; char *ke = k + strlen(k); while (ke > k && ke[-1] == ' ') *--ke = 0; while (*v == ' ') v++;
        var_set(k, v); lg("option %s = %s (from %s)", k, v, p);
    }
    fclose(f);
}

/* ================= 画面 ================= */
static uint16_t *shm, local_fb[2][W * H]; static int dsock = -1, dbuf, need_full = 2;
static int disp_open(void) {
    if (dump) return 0;
    if (!shm) { int f = open(SD_SHM, O_RDWR | O_CLOEXEC); if (f < 0) return -1; void *m = mmap(0, SD_FRAME * 2, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0); close(f); if (m == MAP_FAILED) return -1; shm = m; }
    if (dsock < 0) { int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0); struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX; strcpy(a.sun_path, SD_SOCK);
        if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) { close(s); return -1; } dsock = s; }
    return 0;
}
static uint16_t *fb_back(void) { return shm ? shm + dbuf * (SD_FRAME / 2) : local_fb[dbuf]; }
static uint16_t *fb_front(void) { return shm ? shm + (dbuf ^ 1) * (SD_FRAME / 2) : local_fb[dbuf ^ 1]; }
static void fb_present(int y0, int h) {      /* 只推第 y0 行起的 h 行；h = H 时整屏 */
    if (dsock >= 0) { char m[32]; if (h >= H) snprintf(m, sizeof m, "flip %d", dbuf); else snprintf(m, sizeof m, "flip %d %d %d", dbuf, y0, h);
        if (send(dsock, m, strlen(m), MSG_DONTWAIT) < 0 && errno != EAGAIN) { close(dsock); dsock = -1; } }
    dbuf ^= 1;
}
static int pixfmt = RETRO_PIXEL_FORMAT_0RGB1555;
static int last_w, last_h, dx0, dy0, dw, dh, sx0, sy0, one2one;
static uint16_t xi0[W], yi0[H], xw[W], yw[H];
static char scale_mode[8] = "auto"; static float core_aspect;
static void axis_map(int dn, int sn, float k, uint16_t *i0, uint16_t *wt) {
    for (int d = 0; d < dn; d++) {
        float u = (d + .5f) * sn / dn - .5f; if (u < 0) u = 0; if (u > sn - 1) u = sn - 1;
        int i = (int)u; float f = u - i;
        if (k > 1) { f = (f - .5f) * k + .5f; if (f < 0) f = 0; if (f > 1) f = 1; }   /* 放大：锐利双线性 */
        if (i >= sn - 1) { i = sn - 1; f = 0; }
        i0[d] = (uint16_t)i; wt[d] = (uint16_t)(f * 256 + .5f);
    }
}
static void layout(int w, int h) {
    last_w = w; last_h = h;
    float ar = core_aspect > 0 ? core_aspect : (float)w / h;
    int fw = W, fh = (int)(W / ar + .5f); if (fh > H) { fh = H; fw = (int)(H * ar + .5f); }
    float s = fminf((float)W / w, (float)H / h);
    int fits = w <= W && h <= H, nearly = w >= 224 && w <= 256 && h <= H;
    int want1 = !strcmp(scale_mode, "1x") || (!strcmp(scale_mode, "auto") && ((fits && s < 1.25f) || nearly));
    sx0 = sy0 = 0;
    if (want1) { one2one = 1; dw = w > W ? W : w; dh = h > H ? H : h; sx0 = (w - dw) / 2; sy0 = (h - dh) / 2; }
    else { one2one = 0; if (!strcmp(scale_mode, "full")) { dw = W; dh = H; } else { dw = fw; dh = fh; } axis_map(dw, w, (float)dw / w, xi0, xw); axis_map(dh, h, (float)dh / h, yi0, yw); }
    dx0 = (W - dw) / 2; dy0 = (H - dh) / 2; need_full = 2;
    lg("video %dx%d (aspect %.3f, %s) -> %dx%d at (%d,%d)%s", w, h, ar, scale_mode, dw, dh, dx0, dy0, one2one ? (sx0 ? " 1:1 cropped" : " 1:1") : "");
}
static inline uint16_t px565(const uint8_t *row, int x) {
    if (pixfmt == RETRO_PIXEL_FORMAT_RGB565) return ((const uint16_t *)row)[x];
    if (pixfmt == RETRO_PIXEL_FORMAT_XRGB8888) { uint32_t c = ((const uint32_t *)row)[x]; return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F)); }
    uint16_t c = ((const uint16_t *)row)[x]; return (uint16_t)(((c & 0x7FE0) << 1) | ((c >> 4) & 0x20) | (c & 0x1F));
}
static inline uint16_t mix565(uint16_t a, uint16_t b, int w) {      /* a 到 b，w = 0..32 */
    uint32_t x = (a | ((uint32_t)a << 16)) & 0x07E0F81F, y = (b | ((uint32_t)b << 16)) & 0x07E0F81F;
    x = (x + (((y - x) * w) >> 5)) & 0x07E0F81F; return (uint16_t)(x | (x >> 16));
}
static int video_frames, skip_video;
/* 屏上提示：Fn 调音量 / 亮度的 10 格条、低电量提醒、存档后的 SAVED 小标（画法见 osd.c，和启动器共用） */
static canvas cv; static osd_t osd; static int volume = 6;
static long long now_msec(void) { return now_ns() / 1000000; }
static int osd_check(void) {
    if (!osd_poll(&osd, now_msec())) return 0;
    if (osd.kind == OSD_VOL && osd.level >= 0 && osd.level <= 10) volume = osd.level;
    return 1;
}
static void osd_blend(uint16_t *d) {      /* 只转换提示占的那几行 */
    int y0 = osd.kind == OSD_TEXT || osd.kind == OSD_TAG ? 0 : 48, y1 = osd.kind == OSD_TEXT || osd.kind == OSD_TAG ? 36 : 192;
    for (int i = y0 * W; i < y1 * W; i++) { uint16_t c = d[i]; cv.px[i] = RGB((c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3); }
    osd_draw(&cv, &osd);
    for (int i = y0 * W; i < y1 * W; i++) { uint32_t c = cv.px[i]; d[i] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F)); }
}
/* 28：黑屏时靠它判断：画面是不是一直全黑、第一次有内容是第几帧（抽样看，每 8 帧一次） */
extern void ps1_diag(void) __attribute__((weak)); extern int ps1_stuck(void) __attribute__((weak)); static int boot_fail; static void why(const char *k);
/* 29：PS1 有真 BIOS 时，按真光驱的速度读主程序，黑屏好几秒。出第一个画面（或第一声）之前全速跑，不等时间、不出声 */
static int boot_ff;
static int pic_n, pic_chk, pic_lit, pic_first = -1; static long total_frames;
static void pic_check(const void *data, unsigned w, unsigned h, size_t pitch);
static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch) {
    if (!data || !w || !h || skip_video) return;          /* 内核跳过了这一帧：屏上留着上一帧 */
    if (!(pic_n++ & 7) || pic_first < 0) pic_check(data, w, h, pitch);
    if (boot_ff && pic_first < 0) return;                 /* 29：读盘快进时的黑画面不送屏 */
    if ((int)w != last_w || (int)h != last_h) layout(w, h);
    uint16_t *d = fb_back(); int osd_on = osd_active(&osd, now_msec());
    if (osd_on) need_full = 2;                            /* 有提示时每帧整屏重画；提示消失后两块缓冲各再重画一次 */
    if (need_full) memset(d, 0, SD_FRAME);                /* 换了排版 / 刚从菜单回来：两块缓冲的黑边各清一次 */
    const uint8_t *src = data;
    if (one2one) for (int y = 0; y < dh; y++) {
        const uint8_t *row = src + (size_t)(y + sy0) * pitch; uint16_t *o = d + (dy0 + y) * W + dx0;
        if (pixfmt == RETRO_PIXEL_FORMAT_RGB565) memcpy(o, row + sx0 * 2, dw * 2);
        else for (int x = 0; x < dw; x++) o[x] = px565(row, x + sx0);
    } else for (int y = 0; y < dh; y++) {
        int sy = yi0[y], wy = yw[y] >> 3, sy1 = sy + (wy ? 1 : 0);
        const uint8_t *r0 = src + (size_t)sy * pitch, *r1 = src + (size_t)sy1 * pitch; uint16_t *o = d + (dy0 + y) * W + dx0;
        for (int x = 0; x < dw; x++) {
            int sx = xi0[x], wx = xw[x] >> 3, sx1 = sx + (wx ? 1 : 0);
            uint16_t a = px565(r0, sx);
            if (!wx && !wy) { o[x] = a; continue; }
            uint16_t t = wx ? mix565(a, px565(r0, sx1), wx) : a;
            if (wy) { uint16_t c = px565(r1, sx), u = wx ? mix565(c, px565(r1, sx1), wx) : c; t = mix565(t, u, wy); }
            o[x] = t;
        }
    }
    if (osd_on) osd_blend(d);
    if (need_full) { need_full--; fb_present(0, H); } else fb_present(dy0, dh);
    if (!video_frames++ && !dump) { lg("first picture %.2f s after start", (now_ns() - t_start) / 1e9); bt_mark("game"); FILE *u = fopen("/run/fkds/ui-ready", "w"); if (u) fclose(u); }
}
/* 17：GBA 大卡带第二次起只先读 1 MB（gpsp_lazy.py）。画面出来以后，后台慢慢把前 8 MB 读进系统缓存，之后换页基本不用等卡 */
static void *prefetch(void *a) {
    (void)a; int fd = open(rom_path, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0; struct stat st;
    if (!fstat(fd, &st) && st.st_size > (8 << 20)) { usleep(1500000); for (off_t o = 1 << 20; o < (8 << 20); o += 256 << 10) { posix_fadvise(fd, o, 256 << 10, POSIX_FADV_WILLNEED); usleep(40000); } }
    close(fd); return 0;
}

/* ================= 声音 ================= */
static uint32_t arate = 44100; static volatile int snd_ok; static volatile int snd_busy;
/* 22：打开声卡放到后台。功放和耳放上电时内核驱动各固定等 0.7 秒（防爆音），以前游戏停着等满 1.4 秒 */
static void *snd_thread(void *a) { (void)a; long long t0 = now_ns(); int ok = snd_open(44100) == 0; lg(ok ? "sound ready after %.2f s" : "no sound - running silent (%.2f s)", (now_ns() - t0) / 1e9); __sync_synchronize(); snd_ok = ok; snd_busy = 0; return 0; }
static void snd_start(void) { pthread_t th; snd_busy = 1; if (pthread_create(&th, 0, snd_thread, 0)) snd_thread(0); else pthread_detach(th); }
static int16_t abuf[8192 * 2]; static int an;
static int16_t obuf[16384 * 2]; static double rs_pos; static int16_t rs_l, rs_r; static double rs_adj = 1;
static void audio_flush(void) {
    if (!an) return;
    if (!snd_ok || volume <= 0) { an = 0; return; }
    int gain = volume * volume * 256 / 100;                           /* 0..256，平方曲线 */
    /* 按声卡缓冲里的余量微调：目标留 60 ms。少了就多出一点采样，多了就少出一点（最多 ±0.5%，听不出来） */
    int delay = snd_delay(), target = snd_rate * 60 / 1000;
    if (delay >= 0) { double e = (double)(target - delay) / target; if (e > 1) e = 1; if (e < -1) e = -1; rs_adj += ((1 - e * 0.005) - rs_adj) * 0.1; }
    double step = (double)arate / snd_rate * rs_adj; int on = 0;
    while (on < 16384) {
        int i = (int)rs_pos; if (i >= an) break;
        double f = rs_pos - i; int l0 = i ? abuf[(i - 1) * 2] : rs_l, r0 = i ? abuf[(i - 1) * 2 + 1] : rs_r, l1 = abuf[i * 2], r1 = abuf[i * 2 + 1];
        /* 21：机器只有一个喇叭，接在右声道（网表 /HPOUTR）。原装在 asound.conf 里把左右合到右声道，我们以前直接送立体声，偏左的声音全听不到。
           两边各取一半相加：单声道的游戏音量不变，也不会削顶 */
        int mono = (int)((l0 + r0 + (l1 - l0 + r1 - r0) * f) / 2) * gain >> 8; obuf[on * 2] = obuf[on * 2 + 1] = (int16_t)mono; on++;
        rs_pos += step;
    }
    rs_pos -= an; rs_l = abuf[(an - 1) * 2]; rs_r = abuf[(an - 1) * 2 + 1]; an = 0;
    snd_write(obuf, on);
}
static void audio_cb(int16_t l, int16_t r) { if (an < 8192) { abuf[an * 2] = l; abuf[an * 2 + 1] = r; an++; } }
static size_t audio_batch_cb(const int16_t *d, size_t frames) {
    size_t k = frames; if (an + (int)k > 8192) k = 8192 - an;
    memcpy(abuf + an * 2, d, k * 4); an += (int)k;
    if (an > 4096) audio_flush();
    return frames;
}
static retro_audio_buffer_status_callback_t buf_status_cb; static int behind;

/* ================= 按键 ================= */
static int evfd[16], nev; static uint16_t joy, joy_release; static int menu_req;
#define KQ 16
static int kq[KQ], kqn;                                               /* 菜单里用：最近按下的键（evdev 键码） */
static void input_open(void) {
    for (int i = 0; i < nev; i++) close(evfd[i]); nev = 0;
    DIR *d = opendir("/dev/input"); if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && nev < 16) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[300]; snprintf(p, sizeof p, "/dev/input/%s", e->d_name);
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (fd < 0) continue;
        unsigned long bits[(KEY_MAX + 1) / (8 * sizeof(long)) + 1]; memset(bits, 0, sizeof bits);
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits);
        if ((bits[KEY_UP / (8 * sizeof(long))] >> (KEY_UP % (8 * sizeof(long)))) & 1) { char name[64] = ""; ioctl(fd, EVIOCGNAME(sizeof name), name); lg("input: %s (%s)", p, name); evfd[nev++] = fd; } else close(fd);
    }
    closedir(d);
}
static int key_bit(int code) {
    switch (code) {
    case KEY_UP: return RETRO_DEVICE_ID_JOYPAD_UP; case KEY_DOWN: return RETRO_DEVICE_ID_JOYPAD_DOWN;
    case KEY_LEFT: return RETRO_DEVICE_ID_JOYPAD_LEFT; case KEY_RIGHT: return RETRO_DEVICE_ID_JOYPAD_RIGHT;
    case KEY_SPACE: return RETRO_DEVICE_ID_JOYPAD_A; case KEY_LEFTCTRL: return RETRO_DEVICE_ID_JOYPAD_B;
    case KEY_LEFTSHIFT: return RETRO_DEVICE_ID_JOYPAD_X; case KEY_LEFTALT: return RETRO_DEVICE_ID_JOYPAD_Y;
    case KEY_E: return RETRO_DEVICE_ID_JOYPAD_L; case KEY_T: return RETRO_DEVICE_ID_JOYPAD_R;
    case KEY_Q: return RETRO_DEVICE_ID_JOYPAD_L2; case KEY_P: return RETRO_DEVICE_ID_JOYPAD_R2;      /* 16：Fn + Y / Fn + A（PS1） */
    case KEY_ENTER: return RETRO_DEVICE_ID_JOYPAD_START; case KEY_RIGHTCTRL: return RETRO_DEVICE_ID_JOYPAD_SELECT;
    }
    return -1;
}
static void key_event(int code, int value) {
    if (value == 2) return;
    if (value && kqn < KQ) kq[kqn++] = code;
    if (code == KEY_MENU) { if (value) menu_req = 1; return; }
    int b = key_bit(code); if (b < 0) return;
    if (value) { joy |= 1 << b; joy_release &= ~(1 << b); }
    else if (joy & (1 << b)) joy_release |= 1 << b;                   /* 这一帧结束后再松（Fn 单按只有 30 ms） */
}
static void input_read(void) {
    struct input_event ie;
    for (int i = 0; i < nev; i++) {
        ssize_t r;
        while ((r = read(evfd[i], &ie, sizeof ie)) == sizeof ie) if (ie.type == EV_KEY) key_event(ie.code, ie.value);
        if (r < 0 && errno == ENODEV) { input_open(); break; }
    }
}
static void input_poll_cb(void) { joy &= ~joy_release; joy_release = 0; input_read(); kqn = 0; }
static void input_flush(void) { input_read(); joy = joy_release = 0; kqn = 0; menu_req = 0; }
static int16_t input_state_cb(unsigned port, unsigned dev, unsigned idx, unsigned id) {
    (void)idx; if (port || (dev != RETRO_DEVICE_JOYPAD)) return 0;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return joy;
    return id < 16 ? (joy >> id) & 1 : 0;
}
/* 测试脚本："帧号:键,..." */
static const char *key_script; static int tick;
static void script_tick(void) {
    tick++; if (!key_script) return;
    static const struct { const char *n; int c; } K[] = { { "up", KEY_UP }, { "down", KEY_DOWN }, { "left", KEY_LEFT }, { "right", KEY_RIGHT }, { "a", KEY_SPACE }, { "b", KEY_LEFTCTRL },
        { "x", KEY_LEFTSHIFT }, { "y", KEY_LEFTALT }, { "l", KEY_E }, { "r", KEY_T }, { "start", KEY_ENTER }, { "select", KEY_RIGHTCTRL }, { "menu", KEY_MENU } };
    for (const char *q = key_script; q && *q; ) {
        int f = atoi(q); const char *c = strchr(q, ':'); if (!c) break; c++; size_t n = strcspn(c, ",");
        for (size_t i = 0; i < sizeof K / sizeof *K; i++) if (strlen(K[i].n) == n && !strncmp(K[i].n, c, n)) { if (f == tick) key_event(K[i].c, 1); else if (f + 1 == tick) key_event(K[i].c, 0); }
        q = strchr(c, ','); if (q) q++;
    }
}

/* ================= 环境回调 ================= */
static void core_log(enum retro_log_level lv, const char *fmt, ...) {
    if (lv < RETRO_LOG_INFO) return;
    va_list a; va_start(a, fmt); char b[512]; vsnprintf(b, sizeof b, fmt, a); va_end(a);
    b[strcspn(b, "\n")] = 0; lg("core: %s", b);
}
static bool env_cb(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        int f = *(const enum retro_pixel_format *)data;
        if (f != RETRO_PIXEL_FORMAT_0RGB1555 && f != RETRO_PIXEL_FORMAT_XRGB8888 && f != RETRO_PIXEL_FORMAT_RGB565) return false;
        pixfmt = f; lg("pixel format %d", f); return true; }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)data = BIOS_DIR; return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)data = SAVE_DIR; return true;
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS: return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)data)->log = core_log; return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: return false;          /* 让内核退回 SET_VARIABLES */
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        for (const struct retro_variable *v = data; v && v->key; v++) {
            const char *s = strchr(v->value, ';'); if (!s) continue; s++; while (*s == ' ') s++;
            char d[64]; int n = (int)strcspn(s, "|"); if (n > 63) n = 63; memcpy(d, s, n); d[n] = 0;
            var_set(v->key, d);
        }
#ifdef CORE_DEFAULTS
        { char buf[256]; snprintf(buf, sizeof buf, "%s", CORE_DEFAULTS);
          for (char *t = strtok(buf, ";"); t; t = strtok(0, ";")) { char *e = strchr(t, '='); if (e) { *e = 0; var_set(t, e + 1); lg("option %s = %s (frontend default)", t, e + 1); } } }
#endif
        if (!strcmp(CORE_NAME, "gb") && !strcasecmp(plat, "GB")) {      /* 15：GB 文件夹里的游戏当原版 Game Boy 跑——黄绿色的单色屏（GBC 文件夹不变） */
            var_set("gambatte_gb_hwmode", "GB"); var_set("gambatte_gb_colorization", "internal"); var_set("gambatte_gb_internal_palette", "GB - DMG"); lg("GB: original Game Boy green screen");
        }
        var_overrides(); return true; }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *v = data; v->value = 0;
        for (int i = 0; i < nvar; i++) if (!strcmp(var[i].key, v->key)) { v->value = var[i].val; return true; }
        return false; }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
    case RETRO_ENVIRONMENT_SET_MESSAGE: { const struct retro_message *m = data; if (m && m->msg) lg("core message: %s", m->msg); return true; }
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME: return false;
    case RETRO_ENVIRONMENT_SET_GEOMETRY: { const struct retro_game_geometry *g = data; if (g && g->aspect_ratio > 0 && fabsf(g->aspect_ratio - core_aspect) > .001f) { core_aspect = g->aspect_ratio; last_w = 0; } return true; }
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: { const struct retro_system_av_info *a = data; if (a && a->geometry.aspect_ratio > 0) { core_aspect = a->geometry.aspect_ratio; last_w = 0; } return true; }
    case RETRO_ENVIRONMENT_GET_INPUT_DEVICE_CAPABILITIES: *(uint64_t *)data = 1 << RETRO_DEVICE_JOYPAD; return true;
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL: return true;
    case RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK: { const struct retro_audio_buffer_status_callback *c = data; buf_status_cb = c ? c->callback : 0; lg("core %s frame-skip hints", c ? "wants" : "does not want"); return true; }
    }
    return false;
}

/* ================= 电池存档、即时存档 ================= */
static uint8_t *srm_shadow; static size_t srm_size;
static int write_atomic(const char *path, const void *d, size_t n) {
    char tmp[800]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0) return -1;
    size_t off = 0; while (off < n) { ssize_t w = write(fd, (const uint8_t *)d + off, n - off); if (w <= 0) { close(fd); unlink(tmp); return -1; } off += w; }
    if (fsync(fd)) { close(fd); unlink(tmp); return -1; }
    close(fd); return rename(tmp, path);
}
static void srm_load(void) {
    srm_size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM); void *m = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if (!srm_size || !m) { lg("no battery save memory"); return; }
    FILE *f = fopen(srm_path, "rb");
    if (f) { size_t r = fread(m, 1, srm_size, f); fclose(f); lg("loaded %s (%zu of %zu bytes)", srm_path, r, srm_size); }
    srm_shadow = malloc(srm_size); memcpy(srm_shadow, m, srm_size);
}
static void srm_save(int force) {
    void *m = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM); size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (!m || !n || !srm_shadow) return;
    if (n != srm_size) { free(srm_shadow); srm_shadow = calloc(1, n); srm_size = n; force = 1; }
    if (!force && !memcmp(m, srm_shadow, n)) return;
    mkdir(SAVE_DIR, 0777);
    if (write_atomic(srm_path, m, n) == 0) { memcpy(srm_shadow, m, n); lg("wrote %s", srm_path); } else lg("write %s failed: %s", srm_path, strerror(errno));
}
/* 即时存档位（16 起文件布局和 DS Micro 一样：网页 Saves 页能看、能下载，改名会带上） */
static int played_base; static double core_fps = 60;
static int played_secs(void) { return played_base + (int)(total_frames / core_fps); }
static int state_exists(int slot) { return st_exists(rom_path, slot); }
static int mdx, mdy, mdw, mdh;      /* 开菜单那一刻的画面位置（菜单里可能改了 Screen，背景还是旧的） */
static void thumb_make(const uint16_t *fb, uint8_t *t) {      /* 游戏画面那一块按比例缩进 128x96，四周黑 */
    memset(t, 0, ST_TW * ST_TH * 3); if (mdw <= 0 || mdh <= 0) return;
    int tw = ST_TW, tt = mdh * ST_TW / mdw; if (tt > ST_TH) { tt = ST_TH; tw = mdw * ST_TH / mdh; }
    int ox = (ST_TW - tw) / 2, oy = (ST_TH - tt) / 2;
    for (int y = 0; y < tt; y++) for (int x = 0; x < tw; x++) {
        int xa = x * mdw / tw, xb = (x + 1) * mdw / tw, ya = y * mdh / tt, yb = (y + 1) * mdh / tt; if (xb <= xa) xb = xa + 1; if (yb <= ya) yb = ya + 1;
        int r = 0, g = 0, b = 0, n = 0; for (int j = ya; j < yb; j++) for (int i = xa; i < xb; i++) { uint16_t c = fb[(mdy + j) * W + mdx + i]; r += (c >> 11) << 3; g += ((c >> 5) & 63) << 2; b += (c & 31) << 3; n++; }
        uint8_t *o = t + 3 * ((y + oy) * ST_TW + x + ox); o[0] = (uint8_t)(r / n); o[1] = (uint8_t)(g / n); o[2] = (uint8_t)(b / n); }
}
static int state_save(int slot, const uint16_t *fb) {
    char p[900]; size_t n = retro_serialize_size(); void *b = n ? malloc(n) : 0; long long t0 = now_ns(); int rc = -1;
    st_path(rom_path, slot, "dss", p, sizeof p);
    if (b && retro_serialize(b, n) && st_write(p, b, n) == 0) rc = 0;
    free(b);
    if (!rc) { static uint8_t t[ST_TW * ST_TH * 3]; char i[48]; thumb_make(fb, t);
        st_path(rom_path, slot, "thumb", p, sizeof p); st_write(p, t, sizeof t);
        st_path(rom_path, slot, "info", p, sizeof p); st_write(p, i, snprintf(i, sizeof i, "play %d\nbk 1\n", played_secs())); }
    lg("save state %d: %s (%zu bytes, %.0f ms)", slot, rc ? "FAILED" : "ok", n, (now_ns() - t0) / 1e6); return rc;
}
static void *read_state(int slot, long *n) {
    char p[900]; st_path(rom_path, slot, "dss", p, sizeof p); FILE *f = fopen(p, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    void *b = *n > 0 ? malloc(*n) : 0; size_t r = b ? fread(b, 1, *n, f) : 0; fclose(f);
    if (b && (long)r != *n) { free(b); b = 0; }
    return b;
}
static void *pre_buf; static long pre_n; static int pre_slot = -1;      /* 22：等玩家选的时候先读进来的状态 */
static int state_load(int slot) {
    long n = 0; void *b = pre_slot == slot && pre_buf ? pre_buf : read_state(slot, &n); if (b == pre_buf && b) { n = pre_n; pre_buf = 0; }
    int rc = (b && retro_unserialize(b, n)) ? 0 : -1;
    free(b); lg("load state %d: %s", slot, rc ? "FAILED" : "ok"); return rc;
}

/* ================= 合盖 / 关机时自动存档，下次开机接着玩（15） =================
 * 做法和 FunKey S 原系统、DS Micro 一样：系统要关机时（合盖、长按 MENU）关机脚本给模拟器发 SIGTERM，
 * 模拟器把当前状态存下来并留一个"接着玩"的记号；下次开机启动器看到记号就直接开这个游戏并读回状态。
 * 为了稳、少写卡：
 *   - 状态只写一个文件，放系统分区（ext4，有日志，断电不会坏文件系统），不放游戏分区（exFAT 怕写一半断电）。每次覆盖同一个文件。
 *   - 先写临时文件 → fsync → 改名 → fsync 目录，状态落盘之后才写记号。中途断电：要么是上一次完整的状态且没有记号（不接着玩），不会读到半个文件。
 *   - 记号在启动器开游戏之前就删掉，读档出问题也不会每次开机都卡在同一个游戏上。
 *   - 游戏自己的电池存档平时每 5 秒有变化就写，这里只在还有没写的变化时补写一次。
 * 从菜单选 Exit game 是正常退出，不留记号。 */
static void dir_sync(const char *file) { char d[800]; snprintf(d, sizeof d, "%s", file); char *sl = strrchr(d, '/'); if (!sl) return; *sl = 0; int fd = open(d, O_RDONLY | O_DIRECTORY); if (fd >= 0) { fsync(fd); close(fd); } }
static void resume_save(void) {
    char sp[240], mp[240]; snprintf(sp, sizeof sp, "%s/s-resume.state", VAR); snprintf(mp, sizeof mp, "%s/s-resume", VAR);
    long long t0 = now_ns(); unlink(mp);
    size_t n = retro_serialize_size(); void *b = n ? malloc(n) : 0;
    if (!b || !retro_serialize(b, n) || write_atomic(sp, b, n)) { lg("resume: saving the state FAILED"); free(b); return; }
    free(b); dir_sync(sp);
    char m[800]; int ms = (int)((now_ns() - t0) / 1000000); int k = snprintf(m, sizeof m, "%s\n%zu bytes in %d ms\n", rom_path, n, ms);
    if (write_atomic(mp, m, k) == 0) dir_sync(mp);
    lg("resume: state saved (%zu bytes, %d ms + marker %d ms)", n, ms, (int)((now_ns() - t0) / 1000000) - ms);
}
static void resume_load(void) {
    char sp[240]; snprintf(sp, sizeof sp, "%s/s-resume.state", VAR); FILE *f = fopen(sp, "rb"); if (!f) { lg("resume: no state file"); return; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *b = n > 0 ? malloc(n) : 0; size_t r = b ? fread(b, 1, n, f) : 0; fclose(f);
    int ok = b && (long)r == n && retro_unserialize(b, n); free(b);
    lg("resume: %s (%ld bytes)", ok ? "continuing where the game was" : "state could not be loaded - starting the game normally", n);
    if (ok) osd_set(&osd, OSD_TAG, T("RESUMED"), now_msec());
}

/* ================= 游戏内菜单 ================= */
static int quit_req, slot = 1;
enum { M_CONT, M_SAVE, M_LOAD, M_SCREEN, M_VOL, M_EXIT, M_N };
static int just_quit;            /* Exit game 那一行左右换：0 = 存好再退（位 0，下次开游戏问 Resume），1 = 直接退 */
static const char *scale_now(void) { return one2one ? "1x" : !strcmp(scale_mode, "full") ? "full" : "fit"; }
static void scale_cycle(int d) {
    static const char *S[3] = { "1x", "fit", "full" }; int i = 0; const char *n = scale_now(); for (int k = 0; k < 3; k++) if (!strcmp(S[k], n)) i = k;
    int ok1 = last_w && last_w <= 256 && last_h <= H;       /* 1:1 放得下（最多左右各裁 8 列）才给 */
    do i = (i + d + 3) % 3; while (i == 0 && !ok1);
    snprintf(scale_mode, sizeof scale_mode, "%s", S[i]); { int w = last_w, h = last_h; if (w) layout(w, h); }
    if (dump) return;
    char key[80], lp[16]; int k = 0; for (; plat[k] && k < 15; k++) lp[k] = (char)tolower((unsigned char)plat[k]); lp[k] = 0;
    snprintf(key, sizeof key, "%s/s-scale-%s", VAR, lp); FILE *f = fopen(key, "w"); if (f) { fprintf(f, "%s\n", S[i]); fclose(f); }
}
static void menu_draw(const uint16_t *bg, int sel, const char *msg) {      /* 21：画法在 skin.c，跟主题走 */
    for (int i = 0; i < W * H; i++) { uint16_t c = bg[i]; int r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3; cv.px[i] = RGB(r * 3 / 10, g * 3 / 10, b * 3 / 10); }   /* 游戏画面压暗当背景 */
    char up[20]; int k = 0; for (; plat[k] && k < 19; k++) up[k] = (char)toupper((unsigned char)plat[k]); up[k] = 0;
    char sv[24], lv[24], vv[8]; snprintf(sv, sizeof sv, T("SLOT %d"), slot); snprintf(lv, sizeof lv, state_exists(slot) ? T("SLOT %d") : T("SLOT %d  EMPTY"), slot); snprintf(vv, sizeof vv, "%d", volume);
    const char *sc = scale_now();
    skin_menu m = { up, rom_title, { T("Continue"), T("Save state"), T("Load state"), T("Screen"), T("Volume"), T("Exit game") }, { 0, sv, lv, !strcmp(sc, "1x") ? "1:1" : !strcmp(sc, "fit") ? T("FIT") : T("FULL"), vv, just_quit ? T("DON'T SAVE") : T("SAVE FIRST") }, { 0 }, M_N, sel, msg, "B", T("BACK"), "A", "OK" };
    m.lvl[M_VOL] = volume + 1;
    if (sel == M_SAVE || sel == M_LOAD || sel == M_VOL || sel == M_SCREEN || sel == M_EXIT) { m.r_btn = "< >"; m.r_txt = sel == M_SAVE || sel == M_LOAD ? T("SLOT") : sel == M_VOL ? T("ADJUST") : T("CHANGE"); }
    { static char ck[8]; time_t t = time(0); struct tm tm; localtime_r(&t, &tm); if (tm.tm_year >= 126) { snprintf(ck, sizeof ck, "%02d:%02d", tm.tm_hour, tm.tm_min); m.clock = ck; } }      /* 26：时钟 */
    skin_menu_draw(&cv, &m);
    if (osd_active(&osd, now_msec())) osd_draw(&cv, &osd);
    uint16_t *o = fb_back(); for (int i = 0; i < W * H; i++) { uint32_t c = cv.px[i]; o[i] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F)); }
    fb_present(0, H);
}
static void shot(int n);
static void menu_run(void) {
    static uint16_t bg[W * H]; memcpy(bg, fb_front(), sizeof bg);
    mdx = dx0; mdy = dy0; mdw = dw; mdh = dh;
    int sel = 0, redraw = 1, done = 0; const char *msg = 0; long long msg_t = 0;
    lg("menu open"); kqn = 0; menu_req = 0; joy = joy_release = 0;
    while (!done && !quit_req) {
        if (msg && now_ns() - msg_t > 1500000000LL) { msg = 0; redraw = 1; }
        if (redraw) { menu_draw(bg, sel, msg); redraw = 0; }
        if (dump) { script_tick(); shot(tick); if (tick > 100000) break; } else { usleep(15000); input_read(); if (osd_check()) redraw = 1; if (osd.kind && !osd_active(&osd, now_msec())) redraw = 1; }
        extern volatile sig_atomic_t sig_quit; if (sig_quit) break;
        for (int i = 0; i < kqn; i++) { int k = kq[i]; redraw = 1;
            if (k == KEY_UP) sel = (sel + M_N - 1) % M_N; else if (k == KEY_DOWN) sel = (sel + 1) % M_N;
            else if (k == KEY_LEFTCTRL || k == KEY_MENU) done = 1;
            else if (k == KEY_LEFT || k == KEY_RIGHT) { int d = k == KEY_RIGHT ? 1 : -1;
                if (sel == M_SAVE || sel == M_LOAD) slot = (slot - 1 + d + 4) % 4 + 1;
                else if (sel == M_SCREEN) scale_cycle(d);
                else if (sel == M_EXIT) { just_quit = !just_quit; write_int("s-justquit", just_quit); }
                else if (sel == M_VOL) { volume += d; if (volume < 0) volume = 0; if (volume > 10) volume = 10; write_int("s-volume", volume); } }
            else if (k == KEY_SPACE) {
                if (sel == M_CONT) done = 1;
                else if (sel == M_SAVE) { menu_draw(bg, sel, T("Saving")); if (state_save(slot, bg) == 0) { write_int("s-slot", slot); osd_set(&osd, OSD_TAG, T("SAVED"), now_msec()); done = 1; } else { msg = T("Save failed"); msg_t = now_ns(); } }
                else if (sel == M_LOAD) { if (!state_exists(slot)) { msg = T("This slot is empty"); msg_t = now_ns(); } else if (state_load(slot) == 0) { write_int("s-slot", slot); osd_set(&osd, OSD_TAG, T("LOADED"), now_msec()); done = 1; } else { msg = T("Load failed"); msg_t = now_ns(); } }
                else if (sel == M_VOL) { volume = volume >= 10 ? 0 : volume + 1; write_int("s-volume", volume); }
                else if (sel == M_SCREEN) scale_cycle(1);
                else if (sel == M_EXIT) {      /* 和 DS Micro 一样：存好再退 → 位 0；直接退 → 删掉旧的位 0，免得下次 Resume 读到很旧的状态 */
                    if (just_quit) { st_delete(rom_path, 0); quit_req = 1; }
                    else { menu_draw(bg, sel, T("Saving")); if (state_save(0, bg) == 0) quit_req = 1; else { msg = T("Save failed"); msg_t = now_ns(); } } }
            } }
        kqn = 0;
    }
    need_full = 2; last_w = 0; menu_req = 0; joy = joy_release = 0; kqn = 0;
    if (!dump) input_flush();
    lg("menu closed");
}

/* ================= 测试用：存画面 ================= */
static const char *shots;
static void shot(int n) {
    if (!dump || !shots) return;
    char key[16], s2[400]; snprintf(key, sizeof key, ",%d,", n); snprintf(s2, sizeof s2, ",%s,", shots); if (!strstr(s2, key)) return;
    char p[300]; snprintf(p, sizeof p, "%s/f%05d.565", dump, n); FILE *f = fopen(p, "wb"); if (!f) return;
    fwrite(fb_front(), 2, W * H, f); fclose(f);
}

volatile sig_atomic_t sig_quit;
static void on_sig(int s) { (void)s; sig_quit = 1; }

/* 26：PS1 打不开时查一下为什么。原因写进 /run/fkds/s-emu.err（启动器按它提示），细节进日志 */
static void why(const char *k) { FILE *f = fopen("/run/fkds/s-emu.err", "w"); if (f) { fprintf(f, "%s\n", k); fclose(f); } lg("reason: %s", k); }
static void ps1_why(const char *path) {
    char bin[700]; snprintf(bin, sizeof bin, "%s", path); const char *x = strrchr(path, '.');
    if (x && !strcasecmp(x, ".cue")) {
        FILE *f = fopen(path, "rb"); char l[400], n[256]; int got = 0; if (!f) return;
        while (!got && fgets(l, sizeof l, f)) { char *p = strstr(l, "FILE"); if (!p) continue; if (sscanf(p, "FILE \"%255[^\"]\"", n) != 1 && sscanf(p, "FILE %255s", n) != 1) continue; got = 1; } fclose(f);
        if (!got) { why("notps1"); return; }
        char *b = strrchr(n, '\\'); if (!b) b = strrchr(n, '/'); b = b ? b + 1 : n; char *s = strrchr(bin, '/'); snprintf(s ? s + 1 : bin, s ? sizeof bin - (s + 1 - bin) : sizeof bin, "%s", b);
        lg("cue points to \"%s\"", n);
        if (access(bin, R_OK)) { static const char *E[] = { ".bin", ".BIN", ".img", ".IMG" }; int k; for (k = 0; k < 4; k++) { snprintf(bin, sizeof bin, "%.*s%s", (int)(x - path), path, E[k]); if (!access(bin, R_OK)) break; } if (k == 4) { why("nobin"); return; } }
    } else if (x && (!strcasecmp(x, ".pbp") || !strcasecmp(x, ".chd"))) return;
    FILE *f = fopen(bin, "rb"); if (!f) return; struct stat st; fstat(fileno(f), &st); long long sz = st.st_size;
    size_t N = 4 << 20; unsigned char *b = malloc(N); size_t n = b ? fread(b, 1, N, f) : 0; fclose(f); if (!b) return;
    char h[64] = ""; for (size_t i = 0; i < 16 && i < n; i++) sprintf(h + i * 3, "%02x ", b[i]);
    long long pv = -1; int ss = 0; for (size_t i = 0; i + 90 < n; i++) if (b[i] == 1 && !memcmp(b + i, "\1CD001\1", 7)) { pv = i; for (size_t j = i + 2000; j < i + 2600 && j + 6 < n; j++) if (!memcmp(b + j + 1, "CD001", 5)) { ss = j - i; break; } break; }
    unsigned vol = pv >= 0 ? b[pv + 80] | b[pv + 81] << 8 | b[pv + 82] << 16 | (unsigned)b[pv + 83] << 24 : 0;
    lg("image %s: %lld bytes (%%2352 = %lld, %%2048 = %lld), starts %s, volume at %lld, sector size %d, volume %u sectors", bin, sz, sz % 2352, sz % 2048, h, pv, ss, vol); free(b);
    if (sz == 524288) why("bios"); else if (pv < 0) why("notps1"); else if (vol && ss && (long long)vol * ss > sz + 300LL * ss) why("broken");
}
static void pic_check(const void *data, unsigned w, unsigned h, size_t pitch) {
    pic_chk++; for (unsigned y = 4; y < h; y += 6) for (unsigned x = 4; x < w; x += 6) if (px565((const uint8_t *)data + y * pitch, x) & 0xE71C) { pic_lit++; if (pic_first < 0) pic_first = total_frames; return; }
}
static void diag(void) { lg("picture: %d drawn, lit in %d of %d checked, first lit at frame %d of %ld", pic_n, pic_lit, pic_chk, pic_first, total_frames); if (ps1_diag) ps1_diag(); }
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s game-file\n", argv[0]); return 2; }
    if (getenv("FKDS_SAVE_DIR")) SAVE_DIR = getenv("FKDS_SAVE_DIR");
    if (getenv("FKDS_BIOS_DIR")) BIOS_DIR = getenv("FKDS_BIOS_DIR");
    if (getenv("LILVO_S_VAR")) VAR = getenv("LILVO_S_VAR");
    dump = getenv("S_RETRO_DUMP"); int dump_frames = getenv("S_RETRO_FRAMES") ? atoi(getenv("S_RETRO_FRAMES")) : 600;
    shots = getenv("S_RETRO_SHOTS"); key_script = getenv("S_RETRO_KEYS");
    snprintf(rom_path, sizeof rom_path, "%s", argv[1]);
    { const char *b = strrchr(rom_path, '/'); b = b ? b + 1 : rom_path; snprintf(rom_title, sizeof rom_title, "%s", b); char *dot = strrchr(rom_title, '.'); if (dot) *dot = 0; snprintf(srm_path, sizeof srm_path, "%s/%s.srm", SAVE_DIR, rom_title); }
    if (getenv("LILVO_S_PLAT")) snprintf(plat, sizeof plat, "%s", getenv("LILVO_S_PLAT"));
    skin_set(getenv("LILVO_S_THEME")); lang_load();
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGPIPE, SIG_IGN); t_start = now_ns();
    { char key[40]; int k = 0; char lp[16]; for (; plat[k] && k < 15; k++) lp[k] = (char)tolower((unsigned char)plat[k]); lp[k] = 0;
      snprintf(key, sizeof key, "%s/s-scale-%s", VAR, lp); FILE *f = fopen(key, "r"); if (f) { char m[8] = ""; if (fscanf(f, "%7s", m) == 1 && (!strcmp(m, "1x") || !strcmp(m, "fit") || !strcmp(m, "full"))) strcpy(scale_mode, m); fclose(f); } }
    if (getenv("S_RETRO_SCALE")) snprintf(scale_mode, sizeof scale_mode, "%s", getenv("S_RETRO_SCALE"));
    volume = read_int("s-volume", 6); if (volume < 0) volume = 0; if (volume > 10) volume = 10;
    just_quit = read_int("s-justquit", 0) == 1; if (getenv("LILVO_S_PLAYED")) played_base = atoi(getenv("LILVO_S_PLAYED"));
    slot = read_int("s-slot", 1); if (slot < 1 || slot > 4) slot = 1;

    struct retro_system_info si; memset(&si, 0, sizeof si); retro_get_system_info(&si);
    lg("s_retro (%s, %s): core %s %s, rom %s", CORE_NAME, plat, si.library_name, si.library_version, rom_path);
    retro_set_environment(env_cb);
    retro_set_video_refresh(video_cb); retro_set_audio_sample(audio_cb); retro_set_audio_sample_batch(audio_batch_cb);
    retro_set_input_poll(input_poll_cb); retro_set_input_state(input_state_cb);
    retro_init();
    struct retro_game_info gi = { rom_path, 0, 0, 0 }; void *romdata = 0;
    if (!si.need_fullpath) {
        FILE *f = fopen(rom_path, "rb"); if (!f) { lg("cannot open %s", rom_path); return 1; }
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); romdata = malloc(n);
        if (!romdata || fread(romdata, 1, n, f) != (size_t)n) { lg("read %s failed", rom_path); return 1; } fclose(f);
        gi.data = romdata; gi.size = n;
    }
    if (!retro_load_game(&gi)) { lg("core could not load %s", rom_path); if (!strcmp(CORE_NAME, "ps1")) ps1_why(rom_path); return 3; }
    struct retro_system_av_info av; memset(&av, 0, sizeof av); retro_get_system_av_info(&av);
    arate = (uint32_t)(av.timing.sample_rate + .5); double fps = av.timing.fps > 1 ? av.timing.fps : 60;
    if (av.geometry.aspect_ratio > 0) core_aspect = av.geometry.aspect_ratio;
    lg("av: %ux%u, %.3f fps, %u Hz", av.geometry.base_width, av.geometry.base_height, fps, arate);
    srm_load();
    core_fps = fps;
    lg("game loaded %.2f s after start", (now_ns() - t_start) / 1e9);
    /* 22：学 FunKey S 原装：启动器问 Resume / Start game 的时候，这边已经把游戏载入好、存档也读进内存了，选完马上进。
       没选之前不碰屏、按键和任何存档；收到 r = 接着玩，s = 从头开，管道断了 / 收到关机信号 = 直接退出，什么都不写 */
    if (getenv("LILVO_S_HOLD")) {
        int hf = atoi(getenv("LILVO_S_HOLD")); char go = 0;
        snd_start(); pre_slot = getenv("LILVO_S_LOAD_SLOT") ? atoi(getenv("LILVO_S_LOAD_SLOT")) : -1; if (pre_slot >= 0) pre_buf = read_state(pre_slot, &pre_n);
        { FILE *f = fopen("/run/fkds/s-emu.ready", "w"); if (f) fclose(f); }
        while (!sig_quit) { struct pollfd pf = { hf, POLLIN, 0 }; int r = poll(&pf, 1, -1); if (r < 0) continue; if (read(hf, &go, 1) != 1) go = 0; break; }
        close(hf); unlink("/run/fkds/s-emu.ready"); if (sig_quit || !go) { lg("cancelled before start"); _exit(0); }
        t_start = now_ns(); lg("go: %s", go == 'r' ? "resume" : "start"); if (go != 'r') { unsetenv("LILVO_S_LOAD_SLOT"); free(pre_buf); pre_buf = 0; }
    }
    if (getenv("LILVO_S_RESUME") && !dump) resume_load();
    else if (getenv("LILVO_S_LOAD_SLOT")) { if (state_load(atoi(getenv("LILVO_S_LOAD_SLOT"))) == 0) osd_set(&osd, OSD_TAG, T("RESUMED"), now_msec()); else osd_set(&osd, OSD_TEXT, T("Could not resume - started normally"), now_msec()); }
    if (!dump) {
        for (int i = 0; i < 20 && disp_open() < 0; i++) usleep(100000);
        if (disp_open() < 0) lg("no display service - running without display");
        input_open(); input_flush();
        if (!getenv("LILVO_S_HOLD")) snd_start();
        { FILE *f = fopen("/run/fkds/s-emu.pid", "w"); if (f) { fprintf(f, "%d\n", getpid()); fclose(f); } }
    }
    if (!dump && !strcmp(CORE_NAME, "gba")) { pthread_t th; if (!pthread_create(&th, 0, prefetch, 0)) pthread_detach(th); }
    int quit_after = getenv("S_RETRO_QUIT_AFTER") ? atoi(getenv("S_RETRO_QUIT_AFTER")) : 0;      /* 测试：正常模式跑这么多帧就退出 */
    long long frame_ns = (long long)(1e9 / fps), next = now_ns(), last_srm = next, stat_t = next; int frame = 0, stat_f = 0, stat_v = 0, late = 0; double busy = 0;
    boot_ff = !strcmp(CORE_NAME, "ps1") && !getenv("LILVO_S_RESUME") && !getenv("LILVO_S_LOAD_SLOT") && (!dump || getenv("S_RETRO_FF"));
    while (!quit_req && !sig_quit) {
        if (dump) { script_tick(); if (tick > dump_frames) break; }
        if (menu_req) { srm_save(0); menu_run(); next = now_ns(); continue; }
        long long t0 = now_ns();
        if (buf_status_cb) buf_status_cb(true, behind ? 0 : 50, behind);        /* 慢了：让内核这一帧别画 */
        retro_run();
        if (boot_ff) { int loud = 0; for (int i = 0; i < an * 2; i++) if (abuf[i] > 300 || abuf[i] < -300) { loud = 1; break; }
            if (pic_first >= 0 || loud || frame >= 3600 || now_ns() - next > 15000000000LL) { lg("boot: fast-forwarded %d frames in %.2f s (%s)", frame, (now_ns() - next) / 1e9, pic_first >= 0 ? "picture" : loud ? "sound" : "nothing on screen yet"); if (pic_first < 0) { diag(); if (!loud && ps1_stuck && ps1_stuck()) { why("broken"); boot_fail = 1; break; } } boot_ff = 0; need_full = 2; next = now_ns(); behind = 0; }
            else { an = 0; frame++; total_frames++; if (dump) { shot(tick); if (++tick > dump_frames) break; } continue; } }
        audio_flush();
        if (frame < 5 && !dump) lg("frame %d took %.0f ms", frame, (now_ns() - t0) / 1e6);
        frame++; total_frames++; shot(tick);
        if (!dump && frame == 1200 && (!strcmp(CORE_NAME, "ps1") || pic_first < 0)) diag();      /* 20 秒 */
        long long t = now_ns(); busy += (t - t0) / 1e6;
        if (dump) continue;
        if (quit_after && frame >= quit_after) break;
        if (frame % 6 == 0) osd_check();
        if (t - last_srm > 5000000000LL) { last_srm = t; srm_save(0); }
        if (t - stat_t > 10000000000LL) {
            int avail = -1; { FILE *mf = fopen("/proc/meminfo", "r"); char ml[96]; while (mf && fgets(ml, sizeof ml, mf)) if (sscanf(ml, "MemAvailable: %d", &avail) == 1) break; if (mf) fclose(mf); }
            lg("stat: %.1f fps (target %.1f), drawn %.1f, core %.1f ms/frame, late %d, sound: delay %d xruns %ld dropped %ld adj %.4f, mem free %d kB",
               (frame - stat_f) * 1e9 / (t - stat_t), fps, (video_frames - stat_v) * 1e9 / (t - stat_t), busy / (frame - stat_f), late, snd_delay(), snd_xruns, snd_dropped, rs_adj, avail);
            stat_t = t; stat_f = frame; stat_v = video_frames; busy = 0; late = 0; }
        next += frame_ns;
        behind = t > next + frame_ns / 2; if (behind) late++;
        if (t > next + 3 * frame_ns) next = t;                 /* 落后太多：不追 */
        else if (next > t) { struct timespec ts = { next / 1000000000LL, next % 1000000000LL }; clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, 0); }
    }
    lg("quit after %d frames%s", frame, sig_quit ? " (signal)" : ""); diag();
    if (sig_quit && !dump) resume_save();          /* 系统要关机：先把"接着玩"的状态存好（最要紧，放最前） */
    srm_save(0);
    if (!dump || getenv("LILVO_S_DATA")) pt_add(rom_path, played_secs() - played_base);      /* 游戏时长（网页和 Resume 页显示） */
    retro_unload_game(); retro_deinit(); if (!snd_busy) snd_close();
    if (!dump) { unlink("/run/fkds/s-emu.pid"); sync(); }
    return boot_fail ? 3 : 0;      /* 30：BIOS 一直没读到主程序：退回列表，说镜像坏了 */
}
