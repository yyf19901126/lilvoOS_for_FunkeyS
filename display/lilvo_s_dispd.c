// lilvo_s_dispd —— LILVO S（FunKey S）显示服务（更新包 13，2026-12-26）
//   独占屏：ST7789V 240x240，/dev/spidev0.0，SPI 模式 3（真机实测必须），RS = PC0，RESET = PB2，TE = PB1（19 起按它对齐推屏）。
//   画面方向：软件顺时针转 270°，窗口从 (0,0) 起（真机实测）。背光走内核的 pwm-backlight（0–10）。
//   环境变量：LILVO_S_SPI_HZ（默认 60000000；真机 75 MHz 干净、100 MHz 花屏），LILVO_S_FRC（帧率寄存器，默认 0x0F ≈ 60 Hz；写了就不自动微调）。
//   约定见 sdisp.h。14：翻页可以带区域（"flip N 起始行 行数"），游戏里每 10 秒记一行推屏速度。
//   19：屏的刷新率从 48.5 Hz（FunKey 原系统的值）改成和游戏一样的 59.73 Hz（消隐行数微调，按上次实测的 TE 频率算，记在 s-panel），
//       推屏时刻按 TE 排（te_sched.h）。LILVO_S_TE=0 关掉对齐。
//   22：修"背光亮、屏是黑的"。SPI 控制器空闲 2 秒会断电，醒来后的第一条命令前，时钟线和片选同时变化，屏可能多收一位、整条命令错位。
//       以前第一条就是"退出睡眠"（0x11），丢了屏就一直睡着。现在：不让控制器断电；先发空命令和软复位（原装的第一条就是软复位，丢了也无所谓）；
//       初始化后看屏有没有发 TE 信号，没有就重来；运行中 TE 停了也重来。每次重来记一行到 logs/s-panel.txt。
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <signal.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>
#include <linux/gpio.h>
#include <sched.h>
#include <pthread.h>
#include <poll.h>
#include "sdisp.h"
#include "te_sched.h"
#define L_RST 34
#define L_DC 64
#define L_TE 33
#define PANEL_K "/var/lib/fkds/lilvo/s-panel"      /* 实测的 刷新率 x 每遍总行数 */
#define GAME_HZ 59.73
static int spi = -1, dc_fd = -1, rst_fd = -1, hz = 60000000, bufsiz = 4096;
static uint8_t txb[2][SD_FRAME];                               /* 19：一块在传、一块在转换，两件事同时做 */
static long pushed, skipped, synced; static long long push_us, wait_us, stat_t;
static int te_fd = -1; static te_sched sch = { 0, 16742, 344, 0 };
static long long now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
#ifdef FAKE_PANEL
#include "fake_panel.h"
#elif defined FAKE   /* 电脑上自测：不碰硬件，推屏的数据写进 $FAKE_OUT */
static int gpio_out(int line, int val, const char *who) { (void)line; (void)val; (void)who; return 100; }
static void gset(int fd, int v) { (void)fd; (void)v; }
static int te_open(void) { return -1; }
static int xfer(const uint8_t *p, size_t n) { if (getenv("FAKE_CMD") && n <= 16) { for (size_t i = 0; i < n; i++) fprintf(stderr, "%02x ", p[i]); fprintf(stderr, "\n"); } if (n == sizeof txb[0]) { FILE *f = fopen(getenv("FAKE_OUT"), "wb"); fwrite(p, 1, n, f); fclose(f); } return 0; }
#else
static int gpio_out(int line, int val, const char *who) {
    int c = open("/dev/gpiochip0", O_RDWR | O_CLOEXEC); if (c < 0) return -1;
    struct gpio_v2_line_request rq; memset(&rq, 0, sizeof rq);
    rq.offsets[0] = line; rq.num_lines = 1; snprintf(rq.consumer, sizeof rq.consumer, "lilvo-s-%s", who);
    rq.config.flags = GPIO_V2_LINE_FLAG_OUTPUT; rq.config.num_attrs = 1;
    rq.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES; rq.config.attrs[0].attr.values = val ? 1 : 0; rq.config.attrs[0].mask = 1;
    int r = ioctl(c, GPIO_V2_GET_LINE_IOCTL, &rq); close(c);
    if (r < 0) { fprintf(stderr, "lilvo_s_dispd: gpio %d (%s): %s\n", line, who, strerror(errno)); return -1; }
    return rq.fd;
}
static void gset(int fd, int v) { struct gpio_v2_line_values lv = { v ? 1 : 0, 1 }; ioctl(fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &lv); }
static int xfer(const uint8_t *p, size_t n) {
    while (n) {
        size_t k = n > (size_t)bufsiz ? (size_t)bufsiz : n;
        struct spi_ioc_transfer t; memset(&t, 0, sizeof t); t.tx_buf = (unsigned long)p; t.len = k; t.speed_hz = hz; t.bits_per_word = 8;
        if (ioctl(spi, SPI_IOC_MESSAGE(1), &t) < 0) return -1;
        p += k; n -= k;
    }
    return 0;
}
static int te_open(void) {
    int c = open("/dev/gpiochip0", O_RDWR | O_CLOEXEC); if (c < 0) return -1;
    struct gpio_v2_line_request rq; memset(&rq, 0, sizeof rq);
    rq.offsets[0] = L_TE; rq.num_lines = 1; strcpy(rq.consumer, "lilvo-s-lcd-te");
    rq.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_RISING;
    int r = ioctl(c, GPIO_V2_GET_LINE_IOCTL, &rq); close(c);
    if (r < 0) { fprintf(stderr, "lilvo_s_dispd: TE: %s\n", strerror(errno)); return -1; }
    fcntl(rq.fd, F_SETFL, O_NONBLOCK); return rq.fd;
}
#endif
/* 读走攒着的 TE 边沿（内核带时间戳和序号），更新最近一次的时刻和周期。返回 1 = TE 正常 */
static int te_update(int save) {
    static double a_t; static unsigned a_seq; static int have, saved;
    if (te_fd < 0) return 0;
    struct gpio_v2_line_event ev[16]; ssize_t n;
    while ((n = read(te_fd, ev, sizeof ev)) >= (ssize_t)sizeof ev[0])
        for (int i = 0; i < (int)(n / sizeof ev[0]); i++) {
            double t = ev[i].timestamp_ns / 1000.0; unsigned q = ev[i].line_seqno; sch.te0 = t;
            if (!have) { have = 1; a_t = t; a_seq = q; continue; }
            if (q - a_seq < 30) continue;                          /* 至少隔半秒才算得准 */
            double T = (t - a_t) / (q - a_seq);
            if (T > 14000 && T < 24000) {
                sch.T = T;
                if (t - a_t > 10e6) {                              /* 每 10 秒换一次起点，跟着温度漂移走 */
                    if (save && !saved) { FILE *f = fopen(PANEL_K, "w"); if (f) { fprintf(f, "%.0f\n", 1e6 / T * sch.total); fclose(f); } saved = 1; fprintf(stderr, "lilvo_s_dispd: panel refresh %.2f Hz (%d lines)\n", 1e6 / T, sch.total); }
                    a_t = t; a_seq = q; }
            } else { a_t = t; a_seq = q; }
        }
    return now_us() - sch.te0 < 100000;
}
static int cmd(uint8_t c, int n, ...) {
    uint8_t d[16]; va_list a; va_start(a, n); for (int i = 0; i < n && i < 16; i++) d[i] = (uint8_t)va_arg(a, int); va_end(a);
    gset(dc_fd, 0); if (xfer(&c, 1) < 0) return -1;
    if (n) { gset(dc_fd, 1); if (xfer(d, n) < 0) return -1; }
    return 0;
}
static void nap(int ms) { usleep(ms * 1000); }
static int lcd_init(int frc) {
    static const uint8_t zero[4800];
    gset(rst_fd, 0); usleep(20000); gset(rst_fd, 1); usleep(150000);
    cmd(0x00, 0); nap(1); cmd(0x01, 0); nap(10);                       /* 22：空命令、软复位垫在前面 */
    /* 20：参数换成 FunKey 原系统真正在用的那一套（fb_st7789v.c 里 SAEF_SETTINGS 是注释掉的，走 #ifndef 分支）。
       13–19 误用了没启用的那套：VCOM 0.9 V（原装 1.45 V），相邻两遍刷新正负极性不对称，像素一亮一暗，眼睛一动就看出不均匀。 */
    if (cmd(0x11, 0) < 0) return -1;
    usleep(120000);
    cmd(0x36, 1, 0x00); cmd(0x3A, 1, 0x05);
    { int bl = sch.total - TE_LINES; cmd(0xB2, 5, bl / 2, bl - bl / 2, 0x00, 0x33, 0x33); }        /* 原装 0C 0C = 24 行 */
    cmd(0xB7, 1, 0x00); cmd(0xBB, 1, 0x36);                            /* 栅极电压；VCOM */
    cmd(0xC2, 1, 0x01); cmd(0xC3, 1, 0x13); cmd(0xC4, 1, 0x20);        /* VRH、VDV */
    cmd(0xD6, 1, 0xA1); cmd(0xD0, 2, 0xA4, 0xA1);
    cmd(0x21, 0); cmd(0x35, 1, 0x00); cmd(0xC6, 1, frc);
    cmd(0xE0, 14, 0xF0, 0x08, 0x0E, 0x09, 0x08, 0x04, 0x2F, 0x33, 0x45, 0x36, 0x13, 0x12, 0x2A, 0x2D);
    cmd(0xE1, 14, 0xF0, 0x0E, 0x12, 0x0C, 0x0A, 0x15, 0x2E, 0x32, 0x44, 0x39, 0x17, 0x18, 0x2B, 0x2F);
    cmd(0x13, 0);
    cmd(0x2A, 4, 0, 0, 0, 239); cmd(0x2B, 4, 0, 0, 0x01, 0x3F); cmd(0x2C, 0);
    gset(dc_fd, 1); for (int i = 0; i < 32; i++) if (xfer(zero, sizeof zero) < 0) return -1;      /* 整块显存刷黑 240 x 320 x 2 */
    cmd(0x21, 0); return cmd(0x29, 0);
}
static int te_sync = 1, tune = 1, panel_frc, te_ok;
/* 屏活着吗：醒着的屏每秒发约 60 次 TE。等最多 ms 毫秒，看到两个新边沿算活 */
static int panel_alive(int ms) {
    if (te_fd < 0) return 1;                                       /* 没有 TE 就没法查，当作好的 */
    double t0 = now_us(), first = 0;
    for (;;) {
        te_update(0);
        if (sch.te0 > t0) { if (!first) first = sch.te0; else if (sch.te0 > first) return 1; }
        if (now_us() - t0 > ms * 1000.0) return 0;
        usleep(4000);
    }
}
static void panel_note(const char *what, int tries, int ok) {
    double up = now_us() / 1e6; fprintf(stderr, "lilvo_s_dispd: %s: re-initialised %d time(s) -> %s\n", what, tries, ok ? "picture back" : "STILL NO PICTURE");
    FILE *f = fopen("/var/lib/fkds/logs/s-panel.txt", "a"); if (!f) return;
    char d[32]; time_t t = time(0); struct tm tm; localtime_r(&t, &tm); strftime(d, sizeof d, "%m-%d %H:%M:%S", &tm);
    fprintf(f, "%s  %.1f s after boot  %s, re-initialised %d time(s) -> %s\n", d, up, what, tries, ok ? "ok" : "FAILED"); fclose(f);
}
/* 初始化并确认屏真的醒了；最多 5 次 */
static int panel_start(const char *what, int always) {
    int max = access(PANEL_K, F_OK) ? 5 : 15;                      /* 这台机器以前收到过 TE：多试几次 */
    for (int i = 0; i < max; i++) {
        if (lcd_init(panel_frc) < 0) return -1;
        if (te_fd < 0 || panel_alive(80)) { te_ok = te_fd >= 0; if (i || always) panel_note(what, i + always, 1); return 0; }
    }
    panel_note(what, max, 0); return 0;                              /* 一次都没看到 TE：照常往下走，可能只是 TE 这根线的问题 */
}
static void convert(uint8_t *o, const uint16_t *fb, int y0, int h) {
    /* 顺时针 270°：屏上 (x, y) 取源 (239 - y, x)；高字节在前。
       14：可以只推源画面的第 y0 行起 h 行（游戏画面上下有黑边时省三分之一的数据）——转过来后是屏上的第 y0 列起 h 列。 */
    for (int y = 0; y < SD_H; y++) {
        const uint16_t *s = fb + y0 * SD_W + (SD_W - 1 - y);
        for (int x = 0; x < h; x++, s += SD_W) { uint16_t p = *s; *o++ = p >> 8; *o++ = (uint8_t)p; }
    }
}
static void panel_check(void) {                                     /* 22：本来有 TE，现在停了超过 0.1 秒 → 屏掉了，重新初始化 */
    if (!te_ok || te_update(0) || panel_alive(80)) return;
    te_ok = 0; panel_start("panel stopped", 1);
}
static int send_buf(const uint8_t *b, int y0, int h) {             /* 等到合适的时刻，再把转好的一块传出去 */
    panel_check();
    static double line_us = 64.5;                                  /* 传一行 240 点实测多久 */
    if (te_sync && te_update(tune)) {
        double now = now_us(), st = te_start(&sch, now, line_us * h);
        if (st > now) {
            if (st - now > 40000) st = now + 40000;
            struct timespec ts = { (time_t)(st / 1e6), (long)(fmod(st, 1e6) * 1000) };
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, 0); wait_us += (long long)(st - now);
        }
        synced++;
    }
    if (cmd(0x2A, 4, 0, y0, 0, y0 + h - 1) < 0 || cmd(0x2B, 4, 0, 0, 0, 239) < 0 || cmd(0x2C, 0) < 0) return -1;
    gset(dc_fd, 1); long long t0 = now_us(); int rc = xfer(b, (size_t)SD_H * h * 2);
    if (h >= 100) { double u = (double)(now_us() - t0) / h; if (u > 20 && u < 150) line_us += (u - line_us) * 0.1; }
    return rc;
}
/* 推屏线程：txb[k] 的状态 st_[k]：0 空、1 转好了等推、2 正在推 */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int st_[2], by[2], bh[2], nextb;
static void *pusher(void *arg) {
    (void)arg; int k = 0;
    { struct sched_param sp = { .sched_priority = 5 }; pthread_setschedparam(pthread_self(), SCHED_RR, &sp); }   /* 到点就要开始传；绝大部分时间在等 DMA，不占 CPU */
    for (;;) {
        pthread_mutex_lock(&mu);
        while (st_[k] != 1) {
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 1;
            if (pthread_cond_timedwait(&cv, &mu, &ts) != ETIMEDOUT || st_[0] || st_[1] || !te_ok || te_update(0)) continue;
            int j = k ^ 1; if (!bh[j]) continue;                     /* 22：画面没在动时每秒看一眼；屏掉了就重来，并把最后一帧补上 */
            st_[j] = 2; pthread_mutex_unlock(&mu); send_buf(txb[j], by[j], bh[j]); pthread_mutex_lock(&mu); st_[j] = 0; pthread_cond_broadcast(&cv);
        }
        st_[k] = 2; pthread_mutex_unlock(&mu);
        long long w0 = wait_us, t0 = now_us(); int rc = send_buf(txb[k], by[k], bh[k]); long long t1 = now_us();
        if (rc < 0) fprintf(stderr, "lilvo_s_dispd: push failed: %s\n", strerror(errno));
        pthread_mutex_lock(&mu); pushed++; push_us += t1 - t0 - (wait_us - w0);
        if (t1 - stat_t > 10000000) {            /* 14：推得勤的时候（游戏里）每 10 秒记一行 */
            if (pushed > 100) fprintf(stderr, "lilvo_s_dispd: %.1f frames/s pushed, %.1f ms each + %.1f waiting for the panel, %ld coalesced, %ld aligned, panel %.2f Hz\n", pushed * 1e6 / (t1 - stat_t), push_us / 1000.0 / pushed, wait_us / 1000.0 / pushed, skipped, synced, 1e6 / sch.T);
            stat_t = t1; pushed = skipped = synced = 0; push_us = wait_us = 0; }
        st_[k] = 0; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu); k ^= 1;
    }
    return 0;
}
static void push(const uint16_t *fb, int y0, int h) {
    if (y0 < 0) y0 = 0; if (h > SD_H - y0) h = SD_H - y0; if (h <= 0) return;
    int k = nextb; nextb ^= 1;
    pthread_mutex_lock(&mu); while (st_[k]) pthread_cond_wait(&cv, &mu); pthread_mutex_unlock(&mu);
    convert(txb[k], fb, y0, h); by[k] = y0; bh[k] = h;
    pthread_mutex_lock(&mu); st_[k] = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
}
static void push_wait(void) { pthread_mutex_lock(&mu); while (st_[0] || st_[1]) pthread_cond_wait(&cv, &mu); pthread_mutex_unlock(&mu); }
static void backlight(int v) {
    DIR *d = opendir("/sys/class/backlight"); if (!d) return; struct dirent *e;
    while ((e = readdir(d))) { if (e->d_name[0] == '.') continue;
        char p[300]; snprintf(p, sizeof p, "/sys/class/backlight/%s/brightness", e->d_name);
        FILE *f = fopen(p, "w"); if (f) { fprintf(f, "%d\n", v < 0 ? 0 : v > 10 ? 10 : v); fclose(f); } }
    closedir(d);
}
int main(void) {
    signal(SIGPIPE, SIG_IGN);
    const char *e = getenv("LILVO_S_SPI_HZ"); if (e && atoi(e) >= 1000000) hz = atoi(e);
    int frc = 0x0F; e = getenv("LILVO_S_FRC"); if (e) { frc = (int)strtol(e, 0, 0); tune = 0; sch.total = 336; }
    e = getenv("LILVO_S_TE"); if (e && !atoi(e)) te_sync = 0;
    if (tune) { double k = 20550; FILE *f = fopen(PANEL_K, "r"); if (f) { double v; if (fscanf(f, "%lf", &v) == 1 && v > 18500 && v < 22600) k = v; fclose(f); }
        sch.total = (int)(k / GAME_HZ + .5); if (sch.total < 330) sch.total = 330; if (sch.total > 380) sch.total = 380; sch.T = 1e6 * sch.total / k; }
#ifndef FAKE
    spi = open("/dev/spidev0.0", O_RDWR | O_CLOEXEC); if (spi < 0) { perror("/dev/spidev0.0"); return 1; }
    { FILE *f = fopen("/sys/bus/platform/devices/1c68000.spi/power/control", "w"); if (f) { fputs("on\n", f); fclose(f); } }      /* 22：控制器别自动断电 */
    { uint8_t m = 3, b = 8; uint32_t s = hz; ioctl(spi, SPI_IOC_WR_MODE, &m); ioctl(spi, SPI_IOC_WR_BITS_PER_WORD, &b); ioctl(spi, SPI_IOC_WR_MAX_SPEED_HZ, &s); }
    { FILE *f = fopen("/sys/module/spidev/parameters/bufsiz", "r"); if (f) { if (fscanf(f, "%d", &bufsiz) != 1) bufsiz = 4096; fclose(f); } }
#endif
    dc_fd = gpio_out(L_DC, 1, "lcd-dc"); rst_fd = gpio_out(L_RST, 1, "lcd-reset");
    if (dc_fd < 0 || rst_fd < 0) return 1;
#if !defined FAKE || defined FAKE_PANEL
    te_fd = te_open();                                             /* 没有 TE 也能用，只是不对齐 */
#endif
    int sf = open(SD_SHM, O_RDWR | O_CREAT | O_CLOEXEC, 0666); if (sf < 0 || ftruncate(sf, SD_FRAME * 2) < 0) { perror(SD_SHM); return 1; }
    uint16_t *shm = mmap(0, SD_FRAME * 2, PROT_READ | PROT_WRITE, MAP_SHARED, sf, 0); if (shm == MAP_FAILED) { perror("mmap"); return 1; }
    int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0); struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX; strcpy(a.sun_path, SD_SOCK);
    unlink(SD_SOCK); if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) { perror(SD_SOCK); return 1; }
    chmod(SD_SOCK, 0666);
    unlink("/run/fkds/sdisp.ready");
    panel_frc = frc; if (panel_start("no picture at start", 0) < 0) { fprintf(stderr, "lilvo_s_dispd: lcd init failed\n"); return 1; }
    { int b = 8; FILE *f = fopen("/var/lib/fkds/lilvo/brightness", "r"); if (f) { if (fscanf(f, "%d", &b) != 1) b = 8; fclose(f); } if (b < 1) b = 1; backlight(b); }
    { pthread_t th; if (pthread_create(&th, 0, pusher, 0)) { perror("pthread_create"); return 1; } }
    { int f = open("/run/fkds/sdisp.ready", O_WRONLY | O_CREAT | O_CLOEXEC, 0644); if (f >= 0) close(f); }      /* 21：屏点亮了；启动器从这时起算 Logo 的显示时间 */
    fprintf(stderr, "lilvo_s_dispd: ready (spi %d Hz mode 3, frc 0x%02x, %d lines, TE %s, spidev bufsiz %d)\n", hz, frc, sch.total, te_fd < 0 ? "missing" : te_sync ? "on" : "off", bufsiz);
    for (;;) {
        char m[64]; int n = recv(s, m, sizeof m - 1, 0); if (n <= 0) continue; m[n] = 0;
        int flip = -1, y0 = SD_H, y1 = 0;
        for (;;) {                                       /* 积压的翻页只推最后一次（区域取并集） */
            if (!strncmp(m, "flip ", 5)) { int b = 0, a = 0, hh = SD_H; int k = sscanf(m + 5, "%d %d %d", &b, &a, &hh); if (k < 3) { a = 0; hh = SD_H; }
                if (flip >= 0) skipped++; flip = b & 1; if (a < y0) y0 = a; if (a + hh > y1) y1 = a + hh; }
            else if (!strncmp(m, "bright ", 7)) backlight(atoi(m + 7));
            else if (!strcmp(m, "blank")) { memset(shm, 0, SD_FRAME * 2); push(shm, 0, SD_H); push_wait(); backlight(0); flip = -1; }
            else if (!strcmp(m, "quit")) { push_wait(); return 0; }
            n = recv(s, m, sizeof m - 1, MSG_DONTWAIT); if (n <= 0) break; m[n] = 0;
        }
        if (flip >= 0) push(shm + flip * (SD_FRAME / 2), y0, y1 - y0);
    }
}
