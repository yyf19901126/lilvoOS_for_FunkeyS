// system/test/keyd_test.c：在电脑上测 lilvo_s_keyd：假的 I2C 总线 + 假的虚拟键盘 + 假时间。
//   gcc -O2 -w -o build/host/keyd_test system/test/keyd_test.c && build/host/keyd_test
#include <stdarg.h>
#include <stdlib.h>
#include <setjmp.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/uinput.h>
static int chip, from, gone_at, back_at, bad; static long now10; static unsigned pins; static jmp_buf end; static char out[4000]; static long stop;
static unsigned char ax[256], io[256];
static int t_open(const char *p, int f, ...) { return !strcmp(p, "/dev/i2c-0") ? 100 : 101; }
static int t_ioctl(int fd, unsigned long rq, ...) {
    va_list a; va_start(a, rq); void *arg = va_arg(a, void *); va_end(a); if (fd != 100) return 0;
    struct i2c_rdwr_ioctl_data *d = arg; int ad = d->msgs[0].addr, up = now10 >= from && !(gone_at && now10 >= gone_at && now10 < back_at);
    if (ad != 0x34 && (ad != chip || !up)) return -1;
    unsigned char *r = ad == 0x34 ? ax : io, *w = d->msgs[0].buf;
    if (d->nmsgs == 2) { if (ad != 0x34) { io[0] = pins; io[1] = pins >> 8; } memcpy(d->msgs[1].buf, r + w[0], d->msgs[1].len); return 2; }
    if (ad != 0x34 && w[0] < 0x40) { bad++; printf("  !! wrote register %02x\n", w[0]); }
    if (ad == 0x34 && w[0] >= 0x48 && w[0] <= 0x4C) r[w[0]] &= ~w[1]; else r[w[0]] = w[1]; return 1;      /* AXP209 的中断状态是写 1 清零 */
}
static ssize_t t_write(int fd, const void *b, size_t n) { const struct input_event *e = b; if (e->type == EV_KEY) sprintf(out + strlen(out), "%d%c ", e->code, e->value ? '+' : '-'); return n; }
static void script(void);
static int t_usleep(unsigned us) { now10 += us / 10000; script(); if (now10 > stop) longjmp(end, 1); return 0; }
static int t_system(const char *c) { strcat(out, "OFF "); return 0; }
#define open t_open
#define ioctl t_ioctl
#define write t_write
#define usleep t_usleep
#define system t_system
#define main keyd_main
#include "../lilvo_s_keyd.c"
#undef main
static void script(void) {      /* 每 100 格（1 秒）按一个键：A、上、START；START 按着时看丢芯片会不会松开 */
    long t = now10 % 1500; pins = 0xFBFF;
    if (t >= 600 && t < 620) pins &= ~(1u << 14); if (t >= 700 && t < 720) pins &= ~(1u << 3); if (t >= 800 && t < 1100) pins &= ~(1u << 6);
}
static int run(const char *name, int c, int f, int g, int b, const char *want) {
    chip = c; from = f; gone_at = g; back_at = b; now10 = 0; pins = 0xFBFF; stop = 1300; out[0] = 0; memset(ax, 0, sizeof ax); memset(io, 0, sizeof io); io[6] = io[7] = 0xFF; IO = 0;
    char *av[] = { "keyd", 0 }; if (!setjmp(end)) keyd_main(1, av);
    int ok = !strcmp(out, want); printf("%s %s: [%s]\n", ok ? "PASS" : "FAIL", name, out); return !ok;
}
int main(void) {
    char A[80], L[80]; sprintf(A, "%d+ %d- %d+ %d- %d+ %d- ", MAP[14], MAP[14], MAP[3], MAP[3], MAP[6], MAP[6]);
    sprintf(L, "%d+ %d- %d+ %d- %d+ %d- %d+ %d- ", MAP[14], MAP[14], MAP[3], MAP[3], MAP[6], MAP[6], MAP[6], MAP[6]);
    int n = run("PCAL6416A at 0x20", 0x20, 0, 0, 0, A) + run("PCAL9539A at 0x76", 0x76, 0, 0, 0, A) + run("answers only after 4 s", 0x20, 400, 0, 0, A)
          + run("lost while START is held, comes back", 0x76, 0, 850, 1000, L) + run("no chip at all", 0x55, 0, 0, 0, "");
    printf("%s, direction/output registers written: %d\n", n || bad ? "FAILED" : "all passed", bad); return n || bad;
}
