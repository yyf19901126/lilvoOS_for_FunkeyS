// fkds_storage —— SD 卡分区与 FAT 状态的小工具（2026-10-24，更新包 30）
//   fkds_storage dirty <分区>    FAT 有没有"没正常卸载"标记：0 = 干净，1 = 脏（要 fsck），2 = 读不了 / 不是 FAT
//                                 看两处：引导扇区的 Linux 脏位（FAT32 0x41 / FAT16 0x25 的 bit0），
//                                 和 FAT[1] 的"正常关机"位（Windows / macOS 用这个；Mac 上没推出就拔会留下）
//   fkds_storage addp3 <整卡>    在最后一个分区后面的空地上建第 3 个主分区（FAT32 LBA，0x0C），4 MB 对齐、占满剩下的空间，
//                                 并马上通知内核（BLKPG），不用重启就有 /dev/mmcblk0p3。只在第 3、4 项都空着时才动。
//   fkds_storage info <整卡>     打印分区表
//   fkds_storage type <分区>     vfat / exfat / unknown（31）；dirty 也认 exFAT 的卷脏位
//   fkds_storage settype <整卡> <n> <十六进制>  改第 n 项的分区类型号（34）
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <linux/fs.h>
#include <linux/blkpg.h>

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static int fat_dirty(const char *dev) {
    int fd = open(dev, O_RDONLY | O_CLOEXEC); if (fd < 0) { perror(dev); return 2; }
    uint8_t bs[512];
    if (pread(fd, bs, 512, 0) != 512 || bs[510] != 0x55 || bs[511] != 0xAA) { fprintf(stderr, "%s: no boot sector\n", dev); close(fd); return 2; }
    if (!memcmp(bs + 3, "EXFAT   ", 8)) {                              /* 31：exFAT —— VolumeFlags（偏移 106）bit1 = 卷脏，bit2 = 介质出过错 */
        uint16_t fl = le16(bs + 106); close(fd);
        if (fl & 2) fprintf(stderr, "%s: exFAT volume-dirty flag set\n", dev);
        if (fl & 4) fprintf(stderr, "%s: exFAT media-failure flag set\n", dev);
        return (fl & 6) ? 1 : 0;
    }
    unsigned bps = le16(bs + 11), rsv = le16(bs + 14), fat16sz = le16(bs + 22);
    if (bps < 512 || bps > 4096 || !rsv || !bs[16]) { fprintf(stderr, "%s: not FAT\n", dev); close(fd); return 2; }
    int fat32 = fat16sz == 0;
    int dirty = 0;
    if (bs[fat32 ? 0x41 : 0x25] & 1) { dirty = 1; fprintf(stderr, "%s: boot-sector dirty flag set\n", dev); }
    uint8_t f[8];
    if (pread(fd, f, 8, (off_t)rsv * bps) != 8) { close(fd); return 2; }
    if (fat32) { uint32_t e1 = le32(f + 4); if (!(e1 & 0x08000000)) { dirty = 1; fprintf(stderr, "%s: FAT[1] clean-shutdown bit clear\n", dev); } if (!(e1 & 0x04000000)) { dirty = 1; fprintf(stderr, "%s: FAT[1] hard-error bit clear\n", dev); } }
    else { uint16_t e1 = le16(f + 2); if (!(e1 & 0x8000)) { dirty = 1; fprintf(stderr, "%s: FAT[1] clean-shutdown bit clear\n", dev); } }
    close(fd);
    return dirty;
}

static int read_mbr(int fd, uint8_t *mbr) {
    if (pread(fd, mbr, 512, 0) != 512) { perror("read MBR"); return -1; }
    if (mbr[510] != 0x55 || mbr[511] != 0xAA) { fprintf(stderr, "no MBR signature\n"); return -1; }
    return 0;
}
static int info(const char *disk) {
    int fd = open(disk, O_RDONLY | O_CLOEXEC); if (fd < 0) { perror(disk); return 1; }
    uint8_t m[512]; if (read_mbr(fd, m)) return 1;
    unsigned long long sz = 0; ioctl(fd, BLKGETSIZE64, &sz);
    printf("disk %s: %llu sectors (%.1f GB)\n", disk, sz / 512, sz / 1e9);
    for (int i = 0; i < 4; i++) { const uint8_t *e = m + 446 + 16 * i; uint32_t s = le32(e + 8), n = le32(e + 12);
        if (e[4]) printf("p%d type 0x%02x%s start %u sectors %u (%.1f GB)\n", i + 1, e[4], e[0] == 0x80 ? " boot" : "", s, n, n * 512.0 / 1e9); else printf("p%d empty\n", i + 1); }
    close(fd); return 0;
}
static int addp3(const char *disk) {
    int fd = open(disk, O_RDWR | O_CLOEXEC); if (fd < 0) { perror(disk); return 1; }
    uint8_t m[512]; if (read_mbr(fd, m)) return 1;
    unsigned long long bytes = 0; if (ioctl(fd, BLKGETSIZE64, &bytes) || !bytes) { off_t o = lseek(fd, 0, SEEK_END); if (o <= 0) { perror("size"); return 1; } bytes = o; }
    uint64_t total = bytes / 512, end_used = 1;
    for (int i = 0; i < 4; i++) { const uint8_t *e = m + 446 + 16 * i;
        if (i >= 2) { for (int k = 0; k < 16; k++) if (e[k]) { fprintf(stderr, "partition entry %d is not empty - not touching the card\n", i + 1); return 1; } continue; }
        if (!e[4]) { fprintf(stderr, "partition %d missing - unexpected layout, not touching the card\n", i + 1); return 1; }
        if (e[4] == 0x05 || e[4] == 0x0F || e[4] == 0xEE) { fprintf(stderr, "extended / GPT partition table - not supported\n"); return 1; }
        uint64_t en = (uint64_t)le32(e + 8) + le32(e + 12); if (en > end_used) end_used = en; }
    const uint64_t AL = 8192;                                              /* 4 MB */
    uint64_t start = (end_used + AL - 1) / AL * AL, end = total / AL * AL;
    if (total > 0xFFFFFFFFull) end = 0xFFFFFFFFull / AL * AL;            /* MBR 最多 2 TB */
    if (end <= start || (end - start) < 2097152) { fprintf(stderr, "only %llu free sectors after the last partition - need at least 1 GB\n", (unsigned long long)(end > start ? end - start : 0)); return 1; }
    uint64_t n = end - start;
    uint8_t *e = m + 446 + 32;
    memset(e, 0, 16);
    e[0] = 0x00; e[1] = 0xFE; e[2] = 0xFF; e[3] = 0xFF;                   /* CHS 用"超出范围"，只认 LBA */
    e[4] = 0x0C;
    e[5] = 0xFE; e[6] = 0xFF; e[7] = 0xFF;
    put32(e + 8, (uint32_t)start); put32(e + 12, (uint32_t)n);
    if (pwrite(fd, m, 512, 0) != 512 || fsync(fd)) { perror("write MBR"); return 1; }
    uint8_t chk[512]; if (pread(fd, chk, 512, 0) != 512 || memcmp(chk, m, 512)) { fprintf(stderr, "MBR read-back mismatch!\n"); return 1; }
    printf("p3 created: start %llu, %llu sectors (%.1f GB)\n", (unsigned long long)start, (unsigned long long)n, n * 512.0 / 1e9);
    struct blkpg_partition p = { .start = (long long)start * 512, .length = (long long)n * 512, .pno = 3 };
    struct blkpg_ioctl_arg a = { .op = BLKPG_ADD_PARTITION, .datalen = sizeof p, .data = &p };
    if (ioctl(fd, BLKPG, &a)) { if (errno == EBUSY) printf("kernel already knows p3\n"); else { perror("BLKPG add (reboot to see p3)"); close(fd); return 3; } }
    else printf("kernel: p3 added\n");
    close(fd); return 0;
}
/* 31：分区格式：打印 vfat / exfat / unknown */
static int fstype(const char *dev) {
    int fd = open(dev, O_RDONLY | O_CLOEXEC); uint8_t bs[512];
    if (fd < 0 || pread(fd, bs, 512, 0) != 512) { puts("unknown"); if (fd >= 0) close(fd); return 2; }
    close(fd);
    if (!memcmp(bs + 3, "EXFAT   ", 8)) { puts("exfat"); return 0; }
    if (bs[510] == 0x55 && bs[511] == 0xAA && le16(bs + 11) >= 512 && bs[13] && le16(bs + 14) && bs[16]) { puts("vfat"); return 0; }
    puts("unknown"); return 2;
}
/* 34：改分区表里第 n 项的类型号（只改这 1 个字节，数据不动）。exFAT = 0x07；0xEF（EFI 系统分区）电脑不自动挂载 */
static int settype(const char *disk, int n, int type) {
    if (n < 1 || n > 4 || type <= 0 || type > 255 || type == 0x05 || type == 0x0F || type == 0x85 || type == 0xEE) { fprintf(stderr, "bad partition number or type\n"); return 2; }
    int fd = open(disk, O_RDWR | O_CLOEXEC); if (fd < 0) { perror(disk); return 1; }
    uint8_t m[512]; if (read_mbr(fd, m)) { close(fd); return 1; }
    uint8_t *e = m + 446 + 16 * (n - 1);
    if (!e[4]) { fprintf(stderr, "partition %d is empty - not touching it\n", n); close(fd); return 1; }
    if (e[4] == type) { printf("p%d already type 0x%02x\n", n, type); close(fd); return 0; }
    int old = e[4]; e[4] = (uint8_t)type;
    if (pwrite(fd, m, 512, 0) != 512 || fsync(fd)) { perror("write MBR"); close(fd); return 1; }
    uint8_t chk[512]; if (pread(fd, chk, 512, 0) != 512 || memcmp(chk, m, 512)) { fprintf(stderr, "MBR read-back mismatch!\n"); close(fd); return 1; }
    printf("p%d type 0x%02x -> 0x%02x\n", n, old, type); close(fd); return 0;
}
int main(int argc, char **argv) {
    if (argc == 5 && !strcmp(argv[1], "settype")) return settype(argv[2], atoi(argv[3]), (int)strtol(argv[4], 0, 16));
    if (argc == 3 && !strcmp(argv[1], "type")) return fstype(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "dirty")) return fat_dirty(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "addp3")) return addp3(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "info")) return info(argv[2]);
    fprintf(stderr, "usage: fkds_storage dirty <partition> | type <partition> | settype <disk> <n> <hex> | addp3 <disk> | info <disk>\n"); return 2;
}
