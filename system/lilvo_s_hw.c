// lilvo_s_hw —— LILVO S（FunKey S）硬件小工具（初始包，2026-12-26）
//   init       AXP209 充电电流设成 400 mA（REG33 = 0xC1：充电开、4.2 V、10% 截止、400 mA；FunKey S 电池 420 mAh）
//   info       只读：AXP209 状态 / 电池电压、PCAL6416 输入口（0x20，没有再试 0x76）。不写任何寄存器
//   blink N    背光闪 N 下（PB4：拉高 = 灭，拉低 = 亮），最后停在亮
//   bl 0|1     背光灭 / 亮
//   bootok     告诉 U-Boot "这次开机成功"（开机计数清零；计数放在 RTC 通用寄存器 0x01c20500）
//   bootcount  打印当前开机计数
// 约束：PCAL6416 的 P1_2（N_OE）和 P0_5（~RESET）绝不能配成输出，所以这里对 PCAL 只读不写。
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <linux/gpio.h>

#define I2C_DEV "/dev/i2c-0"
#define AXP 0x34
#define BC_ADDR 0x01c20500u
#define BC_MAGIC 0xB0010000u          /* U-Boot 单字模式：高 16 位是标记，低 16 位是次数 */
#define PB4 36                         /* PB 是第 1 组：32 + 4 */

static int i2c_fd = -1;
static int i2c_open(void) { if (i2c_fd < 0) i2c_fd = open(I2C_DEV, O_RDWR); if (i2c_fd < 0) perror(I2C_DEV); return i2c_fd; }
static int rd(int addr, int reg) {
    uint8_t r = reg, v = 0;
    struct i2c_msg m[2] = { { addr, 0, 1, &r }, { addr, I2C_M_RD, 1, &v } };
    struct i2c_rdwr_ioctl_data d = { m, 2 };
    if (i2c_open() < 0 || ioctl(i2c_fd, I2C_RDWR, &d) < 0) return -1;
    return v;
}
static int wr(int addr, int reg, int val) {
    uint8_t b[2] = { reg, val };
    struct i2c_msg m = { addr, 0, 2, b };
    struct i2c_rdwr_ioctl_data d = { &m, 1 };
    if (i2c_open() < 0 || ioctl(i2c_fd, I2C_RDWR, &d) < 0) return -1;
    return 0;
}

static int bl_fd = -1;
static int bl_set(int on) {                    /* on = 1 → 脚拉低（亮） */
    if (bl_fd < 0) {
        int c = open("/dev/gpiochip0", O_RDWR);
        if (c < 0) { perror("/dev/gpiochip0"); return -1; }
        struct gpio_v2_line_request rq; memset(&rq, 0, sizeof rq);
        rq.offsets[0] = PB4; rq.num_lines = 1; strcpy(rq.consumer, "lilvo-s-backlight");
        rq.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
        rq.config.num_attrs = 1;
        rq.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
        rq.config.attrs[0].attr.values = on ? 0 : 1; rq.config.attrs[0].mask = 1;
        if (ioctl(c, GPIO_V2_GET_LINE_IOCTL, &rq) < 0) { perror("gpio PB4"); close(c); return -1; }
        close(c); bl_fd = rq.fd; return 0;
    }
    struct gpio_v2_line_values v = { on ? 0 : 1, 1 };
    return ioctl(bl_fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &v);
}

static volatile uint32_t *bc_map(void) {
    int f = open("/dev/mem", O_RDWR | O_SYNC); if (f < 0) { perror("/dev/mem"); return NULL; }
    long pg = sysconf(_SC_PAGESIZE);
    void *p = mmap(NULL, pg, PROT_READ | PROT_WRITE, MAP_SHARED, f, BC_ADDR & ~(pg - 1));
    close(f); if (p == MAP_FAILED) { perror("mmap"); return NULL; }
    return (volatile uint32_t *)((char *)p + (BC_ADDR & (pg - 1)));
}

int main(int argc, char **argv) {
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "init")) {
        int b = rd(AXP, 0x33);
        if (b < 0) { printf("axp209: not answering on %s 0x34 (%s)\n", I2C_DEV, strerror(errno)); return 1; }
        int r = wr(AXP, 0x33, 0xC1), a = rd(AXP, 0x33);
        printf("axp209: REG33 0x%02x -> 0x%02x (charge 400 mA)%s\n", b, a, (r < 0 || a != 0xC1) ? "  WRITE FAILED" : "");
        return (r < 0 || a != 0xC1) ? 1 : 0;
    }
    if (!strcmp(c, "info")) {
        static const int regs[] = { 0x00, 0x01, 0x30, 0x31, 0x32, 0x33, 0x34, 0x36, 0x4a, 0x4b };
        if (rd(AXP, 0x00) < 0) printf("axp209: not answering on %s 0x34\n", I2C_DEV);
        else {
        printf("axp209:");
        for (unsigned i = 0; i < sizeof regs / sizeof *regs; i++) printf(" %02x=%02x", regs[i], rd(AXP, regs[i]) & 0xff);
        int h = rd(AXP, 0x78), l = rd(AXP, 0x79);
        if (h >= 0 && l >= 0) printf("  vbat=%d mV", ((h << 4) | (l & 15)) * 11 / 10);
        printf("\n");
        }
        for (int a = 0x20; a; a = (a == 0x20) ? 0x76 : 0) {
            int p0 = rd(a, 0x00), p1 = rd(a, 0x01);
            if (p0 < 0) { printf("pcal @0x%02x: no answer\n", a); continue; }
            printf("pcal @0x%02x: in0=%02x in1=%02x cfg0=%02x cfg1=%02x  (lid/N_OE = P1_2 = %d)\n", a, p0, p1, rd(a, 0x06) & 0xff, rd(a, 0x07) & 0xff, (p1 >> 2) & 1);
            break;
        }
        return 0;
    }
    if (!strcmp(c, "blink")) {
        int n = argc > 2 ? atoi(argv[2]) : 3;
        if (bl_set(1) < 0) return 1;
        for (int i = 0; i < n; i++) { bl_set(0); usleep(150000); bl_set(1); usleep(200000); }
        return 0;
    }
    if (!strcmp(c, "bl")) return bl_set(argc > 2 ? atoi(argv[2]) : 1) < 0;
    if (!strcmp(c, "bootok") || !strcmp(c, "bootcount")) {
        volatile uint32_t *p = bc_map(); if (!p) return 1;
        uint32_t v = *p;
        int n = ((v & 0xffff0000u) == BC_MAGIC) ? (int)(v & 0xffff) : 0;
        if (c[4] == 'c') { printf("%d\n", n); return 0; }
        *p = BC_MAGIC;
        printf("bootcount %d -> 0 (raw 0x%08x -> 0x%08x)\n", n, v, *p);
        return (*p == BC_MAGIC) ? 0 : 1;
    }
    if (!strcmp(c, "poweroff")) {
        /* 10：让 AXP209 断电（REG32 位 7）。调用前要自己先写盘、卸载；之后按 MENU 或合盖再开就能开机 */
        int v = rd(AXP, 0x32); if (v < 0) { printf("axp209: not answering\n"); return 1; }
        sync(); wr(AXP, 0x32, v | 0x80); sleep(2); printf("still running?\n"); return 1;
    }
    if (!strcmp(c, "stage") || !strcmp(c, "stages")) {
        /* 06：启动进度。U-Boot 把每一步记在 RTC 通用寄存器 GP1（0x01c20504），GP2 / GP3 是前两次启动的记录 */
        volatile uint32_t *p = bc_map(); if (!p) return 1;
        if (c[5] == 0) { if (argc < 3) return 2; p[1] = (p[1] & 0xffffff00u) | (strtoul(argv[2], 0, 0) & 0xff); return 0; }
        static const char *nm[] = { "this boot", "previous boot", "boot before that" };
        for (int i = 1; i <= 3; i++) {
            uint32_t v = p[i]; int st = v & 0xff; const char *d = "?";
            static const struct { int st; const char *d; } T[] = {
                { 0x00, "(nothing recorded)" }, { 0x01, "SPL started" }, { 0x02, "SPL: DRAM init ok" }, { 0x03, "SPL: board_init_r" },
                { 0x04, "SPL: looking for the card" }, { 0x05, "SPL: card found, initialising it" }, { 0x06, "SPL: card init ok" },
                { 0x07, "SPL: U-Boot proper loaded, checksum ok" }, { 0x08, "SPL: jumping to U-Boot proper" },
                { 0x09, "U-Boot: first instruction" }, { 0x0a, "U-Boot: low-level init done" }, { 0x0b, "U-Boot: first C code" },
                { 0x0c, "U-Boot: console up" }, { 0x0d, "U-Boot: dram_init done" }, { 0x0e, "U-Boot: about to relocate" },
                { 0x0f, "U-Boot: relocated" }, { 0x10, "U-Boot: board_init" }, { 0x11, "U-Boot: misc_init_r" },
                { 0x12, "U-Boot: autoboot started" }, { 0x13, "U-Boot: sysboot reading the boot menu" }, { 0x15, "U-Boot: jumping into the kernel" },
                { 0x20, "Linux boot script started" }, { 0x2f, "Linux boot complete" } };
            for (unsigned k = 0; k < sizeof T / sizeof *T; k++) if (T[k].st == st) d = T[k].d;
            printf("%-17s raw 0x%08x  stage %02x %s\n", nm[i - 1], v, st, d);
            if (v >> 8) printf("                    card init failures: SPL %u, U-Boot %u; image load failures %u; last error %u\n",
                               (v >> 8) & 15, (v >> 24) & 15, (v >> 12) & 15, (v >> 16) & 255);
        }
        return 0;
    }
    fprintf(stderr, "usage: lilvo_s_hw init|info|blink N|bl 0|1|bootok|bootcount|stages|stage N|poweroff\n");
    return 2;
}
