// lilvo_s_keyd —— LILVO S（FunKey S）按键服务（更新包 10 起；13 加电池，2026-12-26）
//   按键芯片（I2C0，PCAL9539A 0x76 或 PCAL6416A 0x20）上的 12 个键 + 合盖脚，AXP209（0x34）上的电源键（机器上印着 MENU）→ 虚拟键盘 "LILVO keys"。
//   键码和 DS Micro 的 fkds_keyd 一样，启动器和模拟器前端不用改：
//     方向键；A = 空格，B = 左 Ctrl，X = 左 Shift，Y = 左 Alt；L = E，R = T；START = 回车；
//     Fn：按下 / 松开发 F13（原始状态），单按松开时再发一下右 Ctrl（当 SELECT 用）；
//     电源键短按 = KEY_MENU，长按 2 秒 = KEY_POWER；合盖 = KEY_SLEEP，开盖 = KEY_WAKEUP。
//   各脚（FunKey-S-Hardware 网表 Rev.E）：
//     P0_0 右  P0_1 下  P0_2 L  P0_3 上  P0_4 左  P0_5 整机复位线（不碰）  P0_6 START  P0_7 Fn
//     P1_0 / P1_1 空  P1_2 N_OE（合盖 = 高）  P1_3 X  P1_4 A  P1_5 Y  P1_6 B  P1_7 R
//     （11：真机实测 X/Y、A/B 和网表上的名字正好相反，以真机为准；其余 9 个键、电源键、合盖都对）
//   约束：P0_5 和 P1_2 绝不配成输出，也不开上拉。这里从不写方向寄存器（上电默认全是输入），
//         上拉只开按键脚：P0 = 0xDF，P1 = 0xF8（和 FunKey 原版 U-Boot 一样）。
//   关机：长按电源键、或合盖时，如果没有别的程序接管（/run/fkds/power-handled 不存在），
//         就运行 /opt/fkds/bin/lilvo-s-poweroff（写盘 → 卸载 → AXP209 断电）。合盖后硬件 3 秒内会硬断电，所以要快。
//   13：每 2 秒读一次 AXP209 的电池电压和充电状态，写到 /run/fkds/battery（key=value，和 DS Micro 的格式一样，启动器和网页读）。
//       电量百分比只按电压粗估（充电时先减掉约 0.1 V 的抬升），够画电池图标用；以后要准再学 DS Micro 的做法（电流积分）。
//   15：Fn + 上 / 下 = 音量加 / 减（0–10），Fn + 右 / 左 = 亮度加 / 减（1–10），按住连调。这时方向键不发给游戏。
//       音量写 /var/lib/fkds/lilvo/s-volume（模拟器和启动器读），亮度直接写内核背光并存 /var/lib/fkds/lilvo/brightness；
//       同时把 "vol 7" / "bright 5" 写到 /run/fkds/s-osd，启动器和模拟器看到后在屏上画 10 格的条（osd.h）。
//   16：Fn + Y = L2、Fn + A = R2（PS1，和 DS Micro 一样）；低电量（没插 USB 时）：10% 和 5% 各提醒一次，
//       到 0% 或电压低于 3.50 V 连续约 16 秒 → 存档关机（和长按 MENU 同一条路，游戏里会留"接着玩"的状态）；
//       时钟：RTC 有 32K 晶振、关机也走，内核开机读它；这里只兜底：每 5 分钟把时间存一份，开机时发现时间比存的还早（电池拔过）就从存的接着走。
//   21：和 FunKey S 原系统逐项核对后补上：
//       电源键开机要按多久（REG36 位 7:6）明确设成 1 秒——以前没设，换过电池后会变成芯片默认的 3 秒；
//       电量改用 AXP209 自带的电量计（REG B9，和原装一样乘 1.2 封顶 100），读不到才用电压估；电量计 ≤ 2% 且电压也低才算没电。
//   33：按键芯片有两种：PCAL9539A（0x76）和 PCAL6416A（0x20），寄存器一样。和原装一样先试 0x76 再试 0x20。
//       没找到不再退出：接着试，电源键和电池照常；3 秒还没有就建 /run/fkds/keys-missing（网页见到它就直接开放，不用先按键打开游戏管理）。
//       找到的是哪一种记在 /var/lib/fkds/logs/s-keys.txt。
//   用法：lilvo_s_keyd [-v]
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <time.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/uinput.h>

static int IO;                            /* 按键芯片地址，0 = 还没找到 */
#define PMIC 0x34
static int i2c = -1, ufd = -1, verbose;
static int rd(int a, int reg, uint8_t *b, int n) {
    uint8_t r = reg; struct i2c_msg m[2] = { { a, 0, 1, &r }, { a, I2C_M_RD, n, b } }; struct i2c_rdwr_ioctl_data d = { m, 2 };
    return ioctl(i2c, I2C_RDWR, &d) == 2 ? 0 : -1;
}
static int wr1(int a, int reg, int v) {
    uint8_t b[2] = { reg, v }; struct i2c_msg m = { a, 0, 2, b }; struct i2c_rdwr_ioctl_data d = { &m, 1 };
    return ioctl(i2c, I2C_RDWR, &d) == 1 ? 0 : -1;
}
/* 位号 = P0_n → n，P1_n → 8 + n */
static const int MAP[16] = { KEY_RIGHT, KEY_DOWN, KEY_E, KEY_UP, KEY_LEFT, 0, KEY_ENTER, 0 /* Fn 单独处理 */,
                             0, 0, 0 /* 合盖 */, KEY_LEFTSHIFT, KEY_SPACE, KEY_LEFTALT, KEY_LEFTCTRL, KEY_T };
#define BIT_FN 7
#define BIT_LID 10
#define KEYMASK 0xF8DF
static void emit(int t, int c, int v) { struct input_event e; memset(&e, 0, sizeof e); e.type = t; e.code = c; e.value = v; if (write(ufd, &e, sizeof e) < 0) {} }
static void key(int k, int v) { emit(EV_KEY, k, v); emit(EV_SYN, SYN_REPORT, 0); if (verbose) fprintf(stderr, "key %d %s\n", k, v ? "down" : "up"); }
static void tap(int k) { key(k, 1); key(k, 0); }
/* 电池：REG00 位 5 = 插着 USB；REG01 位 6 = 正在充电，位 5 = 有电池；REG78/79 = 电池电压（12 位，1.1 mV 一格） */
static int bat_pct(int mv) {
    static const int T[][2] = { { 4150, 100 }, { 4050, 90 }, { 3970, 80 }, { 3900, 70 }, { 3840, 60 }, { 3790, 50 }, { 3750, 40 }, { 3710, 30 }, { 3670, 20 }, { 3600, 10 }, { 3450, 3 }, { 3300, 0 } };
    if (mv >= T[0][0]) return 100;
    for (int i = 1; i < (int)(sizeof T / sizeof *T); i++) if (mv >= T[i][0]) return T[i][1] + (T[i - 1][1] - T[i][1]) * (mv - T[i][0]) / (T[i - 1][0] - T[i][0]);
    return 0;
}
static int rd_int(const char *p, int def); static void wr_str(const char *p, const char *s); static void poweroff(const char *why);
#define CLOCK_FILE "/var/lib/fkds/lilvo/clock"
#define CLOCK_OK 1767225600LL             /* 2026-01-01 */
static void clock_restore(void) {
    long long t = 0; FILE *f = fopen(CLOCK_FILE, "r"); if (f) { if (fscanf(f, "%lld", &t) != 1) t = 0; fclose(f); }
    long long now = time(0); if (t < CLOCK_OK || now >= t) { fprintf(stderr, "lilvo_s_keyd: clock %lld (saved %lld) - kept\n", now, t); if (t >= CLOCK_OK) wr_str("/run/fkds/rtc-boot", "valid"); return; }
    wr_str("/run/fkds/rtc-boot", "invalid"); wr_str("/var/lib/fkds/lilvo/clock-lost", "1");      /* 25：关机期间时钟断过电（或没在走）；网页下次对时不拿这一段算快慢 */
    struct timeval tv = { (time_t)t, 0 }; int r = settimeofday(&tv, 0);
    fprintf(stderr, "lilvo_s_keyd: clock was %lld, behind the saved %lld -> %s\n", now, t, r ? "FAILED" : "continued from the saved time");
}
static void clock_save(void) { long long now = time(0); char s[32]; if (now < CLOCK_OK) return; snprintf(s, sizeof s, "%lld", now); wr_str(CLOCK_FILE, s); }
static int gauge = -1;                    /* AXP209 电量计原始读数 0–100；-1 = 读不到 / 不可信 */
static int percent(int mv) {
    int v = bat_pct(mv); if (gauge < 0) return v;
    int p = (gauge * 120 + 50) / 100; if (p > 100) p = 100;
    return p;
}
static void battery(void) {
    { uint8_t g; if (!rd(PMIC, 0xB9, &g, 1) && (g & 0x7F) >= 1 && (g & 0x7F) <= 100) gauge = g & 0x7F; else gauge = -1; }      /* 0 = 读错（原装也这么当） */
    static float avg; uint8_t s0, s1, a[2];
    if (rd(PMIC, 0x00, &s0, 1) || rd(PMIC, 0x01, &s1, 1) || rd(PMIC, 0x78, a, 2)) return;
    int mv = (int)(((a[0] << 4) | (a[1] & 15)) * 1.1f), usb = (s0 >> 5) & 1, chg = (s1 >> 6) & 1, present = (s1 >> 5) & 1;
    int rest = mv - (chg ? 100 : 0);
    avg = avg > 0 ? avg + (rest - avg) * 0.2f : rest;
    /* 16：低电量 */
    { static int w10, w5, low_n; int p = percent((int)avg);
      if (!present || usb) { low_n = 0; if (p > 15) w10 = w5 = 0; }
      else {
          if (p <= 5 && !w5) { w5 = w10 = 1; wr_str("/run/fkds/s-osd", "text Battery 5%. Plug in now"); fprintf(stderr, "lilvo_s_keyd: battery very low, %d mV\n", mv); }
          else if (p <= 10 && !w10) { w10 = 1; wr_str("/run/fkds/s-osd", "text Battery 10%. Plug in to charge"); fprintf(stderr, "lilvo_s_keyd: battery low, %d mV\n", mv); }
          low_n = mv < 3500 || (gauge >= 0 && gauge <= 2 && mv < 3650) || (gauge < 0 && p <= 0) ? low_n + 1 : 0;
          if (low_n == 8) { wr_str("/run/fkds/s-osd", "text Battery empty. Powering off"); usleep(1500000); poweroff("battery empty"); }
      } }
    int full = usb && !chg && mv >= 4100, pct = full ? 100 : percent((int)avg);
    if (chg && pct > 99) pct = 99;
    FILE *f = fopen("/run/fkds/battery.tmp", "w"); if (!f) return;
    fprintf(f, "present=%d\nusb=%d\ncharging=%d\nfull=%d\npct=%d\nmv=%d\ngauge=%d\nvolt_pct=%d\n", present, usb, chg, full, pct, mv, gauge, bat_pct((int)avg));
    fclose(f); rename("/run/fkds/battery.tmp", "/run/fkds/battery");
}
/* 15：Fn + 方向键 */
static int rd_int(const char *p, int def) { FILE *f = fopen(p, "r"); if (!f) return def; int v; if (fscanf(f, "%d", &v) != 1) v = def; fclose(f); return v; }
static void wr_str(const char *p, const char *s) { char t[200]; snprintf(t, sizeof t, "%s.tmp", p); FILE *f = fopen(t, "w"); if (!f) return; fprintf(f, "%s\n", s); fclose(f); rename(t, p); }
static void fn_action(int bit) {      /* bit：0 右，1 下，3 上，4 左 */
    char s[32];
    if (bit == 3 || bit == 1) {
        int v = rd_int("/var/lib/fkds/lilvo/s-volume", 6) + (bit == 3 ? 1 : -1); if (v < 0) v = 0; if (v > 10) v = 10;
        snprintf(s, sizeof s, "%d", v); wr_str("/var/lib/fkds/lilvo/s-volume", s); snprintf(s, sizeof s, "vol %d", v);
    } else {
        int v = rd_int("/var/lib/fkds/lilvo/brightness", 8) + (bit == 0 ? 1 : -1); if (v < 1) v = 1; if (v > 10) v = 10;
        snprintf(s, sizeof s, "%d", v); wr_str("/var/lib/fkds/lilvo/brightness", s);
        FILE *f = fopen("/sys/class/backlight/backlight/brightness", "w"); if (f) { fprintf(f, "%d\n", v); fclose(f); }
        snprintf(s, sizeof s, "bright %d", v);
    }
    wr_str("/run/fkds/s-osd", s);
}
#define FN_DIRS 0x001B
static void poweroff(const char *why) {
    if (!access("/run/fkds/power-handled", F_OK)) return;          /* 启动器接管了 */
    fprintf(stderr, "lilvo_s_keyd: %s -> power off\n", why);
    if (system("/opt/fkds/bin/lilvo-s-poweroff < /dev/null > /run/fkds/poweroff.log 2>&1 &")) {}
}
static void keys_note(const char *s) {     /* 和上次一样就不写卡 */
    char old[120] = ""; FILE *f = fopen("/var/lib/fkds/logs/s-keys.txt", "r"); if (f) { if (!fgets(old, sizeof old, f)) old[0] = 0; fclose(f); old[strcspn(old, "\n")] = 0; }
    if (strcmp(old, s)) wr_str("/var/lib/fkds/logs/s-keys.txt", s);
}
static int io_probe(void) {
    static const struct { int a; const char *n; } C[] = { { 0x76, "PCAL9539A" }, { 0x20, "PCAL6416A" } };
    uint8_t b[2], c[2] = { 0, 0 }, e[2] = { 0, 0 }; char s[120];
    for (int i = 0; i < 2; i++) {
        int a = C[i].a; if (rd(a, 0x4C, b, 2) || rd(a, 0x00, b, 2)) continue;
        /* 上拉：先选"上拉"，再打开（只开按键脚）。方向寄存器只读不写：上电默认就是全输入 */
        if (wr1(a, 0x48, 0xFF) || wr1(a, 0x49, 0xFF) || wr1(a, 0x46, 0xDF) || wr1(a, 0x47, 0xF8)) continue;
        rd(a, 0x06, c, 2); rd(a, 0x46, e, 2); IO = a;
        fprintf(stderr, "lilvo_s_keyd: %s at 0x%02x, dir %02x %02x (ff ff = all inputs), pull-ups %02x %02x\n", C[i].n, a, c[0], c[1], e[0], e[1]);
        snprintf(s, sizeof s, "%s at 0x%02x, dir %02x %02x", C[i].n, a, c[0], c[1]); keys_note(s); unlink("/run/fkds/keys-missing");
        return 1;
    }
    return 0;
}
int main(int argc, char **argv) {
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    for (int i = 0; i < 100 && (i2c = open("/dev/i2c-0", O_RDWR | O_CLOEXEC)) < 0; i++) usleep(100000);
    if (i2c < 0) { perror("/dev/i2c-0"); return 1; }
    uint8_t b[2], v;
    io_probe();
    for (int i = 0; i < 100 && (ufd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC)) < 0; i++) usleep(100000);
    if (ufd < 0) { perror("/dev/uinput"); return 1; }
    ioctl(ufd, UI_SET_EVBIT, EV_KEY);
    for (int i = 0; i < 16; i++) if (MAP[i]) ioctl(ufd, UI_SET_KEYBIT, MAP[i]);
    static const int extra[] = { KEY_RIGHTCTRL, KEY_F13, KEY_MENU, KEY_POWER, KEY_SLEEP, KEY_WAKEUP, KEY_Q, KEY_P };
    for (unsigned i = 0; i < sizeof extra / sizeof *extra; i++) ioctl(ufd, UI_SET_KEYBIT, extra[i]);
    struct uinput_setup us; memset(&us, 0, sizeof us);
    us.id.bustype = BUS_VIRTUAL; us.id.vendor = 0x464b; us.id.product = 0x4b59; us.id.version = 2; snprintf(us.name, sizeof us.name, "LILVO keys");
    if (ioctl(ufd, UI_DEV_SETUP, &us) < 0 || ioctl(ufd, UI_DEV_CREATE) < 0) { perror("uinput create"); return 1; }
    /* AXP209：开机按 1 秒（REG36 位 7:6 = 10，同原装），电源键长按 2 秒（位 5:4 = 10），一直按住 10 秒硬断电（位 3 = 1，位 1:0 = 11）；开短按 / 长按中断状态（REG42 位 1:0）；
       合盖后硬断电的延时调到最长 3 秒（REG32 位 1:0 = 11）；关机电压 3.3 V（REG31 位 2:0 = 111）和 DS Micro 一样 */
    if (!rd(PMIC, 0x36, &v, 1)) { int n = (v & 0x04) | 0xAB; wr1(PMIC, 0x36, n); fprintf(stderr, "lilvo_s_keyd: REG36 %02x -> %02x\n", v, n); }
    if (!rd(PMIC, 0x42, &v, 1)) wr1(PMIC, 0x42, v | 0x03);
    wr1(PMIC, 0x4A, 0x03);
    if (!rd(PMIC, 0x32, &v, 1)) { wr1(PMIC, 0x32, (v & 0x7F) | 0x03); fprintf(stderr, "lilvo_s_keyd: REG32 %02x -> %02x (lid power-cut delay 3 s)\n", v, (v & 0x7F) | 0x03); }
    if (!rd(PMIC, 0x31, &v, 1)) { wr1(PMIC, 0x31, v | 0x07); fprintf(stderr, "lilvo_s_keyd: REG31 %02x -> %02x (power-off voltage 3.3 V)\n", v, v | 0x07); }
    clock_restore();
    fprintf(stderr, "lilvo_s_keyd: ready\n");
    int stable = 0, cand = -1, same = 0, lid = 0, lid_n = 0, fn_used = 0, div = 0, err = 0, eaten = 0, l2r2 = 0, rep_bit = -1, rep_n = 0, miss = 0;
    for (;;) {
        if (!IO) {      /* 33：没找到按键芯片：前 10 秒每 0.1 秒试一次，之后每秒一次 */
            miss++;
            if (miss % (miss < 1000 ? 10 : 100) == 0 && io_probe()) { fprintf(stderr, "lilvo_s_keyd: buttons found after %d tries\n", miss); miss = 0; cand = -1; same = 0; err = 0; }
            else if (miss == 300) { fprintf(stderr, "lilvo_s_keyd: no button chip at 0x76 or 0x20, still trying\n"); keys_note("no button chip at 0x76 or 0x20"); wr_str("/run/fkds/keys-missing", "1"); wr_str("/run/fkds/s-osd", "text Buttons not found"); }
        } else if (!rd(IO, 0x00, b, 2)) {
            err = 0;
            int in = b[0] | (b[1] << 8), pressed = ~in & KEYMASK;
            if (pressed == cand) same++; else { cand = pressed; same = 1; }
            int l = (in >> BIT_LID) & 1;
            if (l != lid) { if (++lid_n >= 3) { lid = l; lid_n = 0; fprintf(stderr, "lilvo_s_keyd: lid %s\n", l ? "closed" : "open"); tap(l ? KEY_SLEEP : KEY_WAKEUP); if (l) poweroff("lid closed"); } }
            else lid_n = 0;
            if (same >= 2 && cand != stable) {
                int ch = cand ^ stable;
                for (int i = 0; i < 16; i++) if ((ch >> i) & 1) {
                    int down = (cand >> i) & 1;
                    if (i == BIT_FN) { key(KEY_F13, down); if (down) fn_used = 0; else if (!fn_used) tap(KEY_RIGHTCTRL); }
                    else if (down && ((cand >> BIT_FN) & 1) && ((FN_DIRS >> i) & 1)) { fn_action(i); fn_used = 1; eaten |= 1 << i; rep_bit = i; rep_n = 0; }   /* Fn + 方向：不发给游戏 */
                    else if (down && ((cand >> BIT_FN) & 1) && (i == 13 || i == 12)) { key(i == 13 ? KEY_Q : KEY_P, 1); fn_used = 1; l2r2 |= 1 << i; }   /* Fn + Y = L2，Fn + A = R2 */
                    else if (!down && ((l2r2 >> i) & 1)) { key(i == 13 ? KEY_Q : KEY_P, 0); l2r2 &= ~(1 << i); }
                    else if (!down && ((eaten >> i) & 1)) { eaten &= ~(1 << i); if (rep_bit == i) rep_bit = -1; }
                    else if (MAP[i]) { key(MAP[i], down); if (down && (stable >> BIT_FN & 1)) fn_used = 1; }
                }
                stable = cand;
            }
            if (rep_bit >= 0) { if (!((stable >> BIT_FN) & 1)) rep_bit = -1; else if (++rep_n >= 40 && (rep_n - 40) % 15 == 0) fn_action(rep_bit); }   /* 按住 0.4 秒后每 0.15 秒再调一格 */
        } else if (++err >= 100) {      /* 约 1 秒读不到：松开所有键，重新找 */
            fprintf(stderr, "lilvo_s_keyd: the button chip at 0x%02x stopped answering, looking again\n", IO);
            for (int i = 0; i < 16; i++) if ((stable >> i) & 1) { if (i == BIT_FN) key(KEY_F13, 0); else if ((l2r2 >> i) & 1) key(i == 13 ? KEY_Q : KEY_P, 0); else if (MAP[i] && !((eaten >> i) & 1)) key(MAP[i], 0); }
            stable = l2r2 = eaten = 0; rep_bit = -1; IO = 0; miss = 0;
        }
        if (++div >= 3) {
            div = 0;
            if (!rd(PMIC, 0x4A, &v, 1) && (v & 0x03)) {
                wr1(PMIC, 0x4A, v & 0x03);
                if (v & 0x01) { tap(KEY_POWER); poweroff("MENU held"); } else if (v & 0x02) tap(KEY_MENU);
            }
        }
        { static int cdiv; if (++cdiv >= 30000) { cdiv = 0; clock_save(); } }
        { static int bdiv = 190; if (++bdiv >= 200) { bdiv = 0; battery(); } }
        usleep(10000);
    }
}
