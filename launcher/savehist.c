// savehist.c —— 游戏自己的存档（NDS .dsv / 单屏平台 .srm）的历史备份（2026-10-25，更新包 46）
//
// 起因：白2 的 .dsv 因为"即时存档里没带游戏存档"变得前后不一致，游戏判定坏档（系统 15）。
// 兜底办法：每次开游戏前、网页替换 / 删除 / 恢复存档前，把当前的游戏存档复制一份，每个游戏留最近 5 份。
//   <SH_ROOT>/<ROM 文件名>/<年月日-时分秒>.<dsv|srm>
// 内容和最新一份完全一样就不再存。启动器（lilvo）和网页后台（fkds_webd）共用这个文件。
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include "savehist.h"

#ifndef FM_ROOT
#define FM_ROOT "/boot/fkds"
#endif
#ifndef FM_DRASTIC
#define FM_DRASTIC "/opt/fkds/drastic"
#endif
#define SH_ROOT FM_ROOT "/lilvo/save-history"

static void base_noext(const char *F, char *b, size_t n) { snprintf(b, n, "%s", F); char *d = strrchr(b, '.'); if (d && d != b) *d = 0; }
int sh_game_save(int nds, const char *F, char *out, size_t n) {
    char B[512]; base_noext(F, B, sizeof B);
    if (nds) snprintf(out, n, FM_DRASTIC "/backup/%s.dsv", B); else snprintf(out, n, FM_ROOT "/saves/%s.srm", B);
    return 0;
}
void sh_dir(const char *F, char *out, size_t n) { snprintf(out, n, SH_ROOT "/%s", F); }
static int cmp_desc(const void *a, const void *b) { return strcmp(*(char *const *)b, *(char *const *)a); }
/* 历史版本文件名，新的在前；返回个数 */
int sh_list(const char *F, char names[][64], int max) {
    char d[700]; sh_dir(F, d, sizeof d);
    DIR *dd = opendir(d); if (!dd) return 0;
    char *v[64]; int n = 0; struct dirent *e;
    while ((e = readdir(dd)) && n < 64) if (e->d_name[0] != '.' && strlen(e->d_name) < 64) v[n++] = strdup(e->d_name);
    closedir(dd);
    qsort(v, n, sizeof *v, cmp_desc);
    int k = 0; for (int i = 0; i < n; i++) { if (k < max) snprintf(names[k++], 64, "%s", v[i]); free(v[i]); }
    return k;
}
static int same_file(const char *a, const char *b) {
    struct stat sa, sb; if (stat(a, &sa) || stat(b, &sb) || sa.st_size != sb.st_size) return 0;
    int fa = open(a, O_RDONLY), fb = open(b, O_RDONLY); int same = fa >= 0 && fb >= 0;
    static char x[65536], y[65536]; ssize_t r;
    while (same && (r = read(fa, x, sizeof x)) > 0) { if (read(fb, y, r) != r || memcmp(x, y, r)) same = 0; }
    if (fa >= 0) close(fa); if (fb >= 0) close(fb);
    return same;
}
static int copy_file(const char *from, const char *to) {
    int a = open(from, O_RDONLY); if (a < 0) return -1;
    char tmp[800]; snprintf(tmp, sizeof tmp, "%s.tmp", to);
    int b = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (b < 0) { close(a); return -1; }
    static char buf[65536]; ssize_t n; int err = 0;
    while ((n = read(a, buf, sizeof buf)) > 0) if (write(b, buf, n) != n) { err = 1; break; }
    if (n < 0) err = 1;
    close(a); if (fsync(b)) err = 1; close(b);
    if (err || rename(tmp, to)) { unlink(tmp); return -1; }
    return 0;
}
/* 把 src 存一份历史；返回 1 = 存了，0 = 和最新一份一样 / 没有 src，-1 = 出错 */
int sh_backup(const char *F, const char *src) {
    struct stat st; if (stat(src, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) return 0;
    char d[700]; sh_dir(F, d, sizeof d);
    mkdir(FM_ROOT "/lilvo", 0777); mkdir(SH_ROOT, 0777); mkdir(d, 0777);
    char names[SH_KEEP + 8][64]; int n = sh_list(F, names, SH_KEEP + 8);
    if (n) { char p[800]; snprintf(p, sizeof p, "%s/%s", d, names[0]); if (same_file(p, src)) return 0; }
    const char *x = strrchr(src, '.'); x = x ? x : "";
    time_t t = time(0); struct tm tm; localtime_r(&t, &tm);
    char stamp[32]; strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    char p[800]; snprintf(p, sizeof p, "%s/%s%s", d, stamp, x);
    for (int k = 2; !access(p, F_OK) && k < 50; k++) snprintf(p, sizeof p, "%s/%s-%d%s", d, stamp, k, x);
    if (copy_file(src, p)) return -1;
    n = sh_list(F, names, SH_KEEP + 8);
    for (int i = SH_KEEP; i < n; i++) { char q[800]; snprintf(q, sizeof q, "%s/%s", d, names[i]); unlink(q); }
    return 1;
}
int sh_restore(const char *F, const char *ver, const char *dst) {
    if (!ver[0] || strchr(ver, '/') || ver[0] == '.') return -1;
    char d[700], p[800]; sh_dir(F, d, sizeof d); snprintf(p, sizeof p, "%s/%s", d, ver);
    if (access(p, R_OK)) return -1;
    sh_backup(F, dst);                                             /* 恢复前先把现在的也存一份 */
    return copy_file(p, dst);
}
void sh_rename(const char *F, const char *NF) { char a[700], b[700]; sh_dir(F, a, sizeof a); sh_dir(NF, b, sizeof b); if (!access(a, F_OK) && access(b, F_OK)) rename(a, b); }
void sh_remove(const char *F) {
    char d[700]; sh_dir(F, d, sizeof d); DIR *dd = opendir(d); if (!dd) return; struct dirent *e;
    while ((e = readdir(dd))) if (e->d_name[0] != '.') { char p[800]; snprintf(p, sizeof p, "%s/%s", d, e->d_name); unlink(p); }
    closedir(dd); rmdir(d);
}
