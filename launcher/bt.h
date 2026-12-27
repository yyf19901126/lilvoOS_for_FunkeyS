// bt.h —— 开机计时（17）：每个节点往 /run/fkds/s-bt 写一段 "名字=秒"（从内核启动算起），第一段是内核启动之前花的时间。
//   通电到内核启动那段靠 CPU 里的通用计数器（24 MHz，通电 / 复位后就在走），不用人掐表。开机脚本会把这一行存进 logs/s-boot-times.txt。
#pragma once
#include <stdio.h>
#include <stdint.h>
#include <time.h>
static inline void bt_mark(const char *name) {
    struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); double up = t.tv_sec + t.tv_nsec / 1e9;
    FILE *f = fopen("/run/fkds/s-bt", "a"); if (!f) return;
#ifdef __arm__
    fseek(f, 0, SEEK_END);
    if (ftell(f) == 0) { uint32_t lo, hi, fr; __asm__ volatile("isb; mrrc p15, 1, %0, %1, c14" : "=r"(lo), "=r"(hi)); __asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(fr));
        if (!fr) fr = 24000000; fprintf(f, "before-kernel=%.2f ", (((uint64_t)hi << 32) | lo) / (double)fr - up); }
#endif
    fprintf(f, "%s=%.2f ", name, up); fclose(f);
}
