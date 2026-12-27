// fkds_fm.c —— 网页文件管理的后台（2026-10-24，更新包 36），编进 fkds_webd
//
// 浏览器打开 http://10.42.0.1/ 就是文件管理页面（/opt/fkds/www/index.html）；以前的网页远程挪到 /remote.html。
// 所有 /fm/ 请求都在 fork 出来的子进程里处理（阻塞读写，大文件上传 / 下载不卡主循环），处理完就退出。
//
// 接口（都是 UTF-8 文件名，查询参数用 encodeURIComponent 编码）：
//   GET  /fm/list                          游戏列表 + 存档 + 剩余空间（JSON）
//   GET  /fm/cover?p=NDS&f=<文件名>         封面图片
//   POST /fm/upload?p=<平台>&name=<文件名>[&replace=1]   上传一个文件到 roms/<平台>/（41：不再按扩展名猜平台）。
//                                          模拟器不认的扩展名也照收，列表里标出来；图片和同名游戏配成封面
//   POST /fm/move?p=&f=&to=<平台>           挪到别的平台（41）
//   GET  /fm/bios，POST /fm/biosup?name=，POST /fm/biosdel?f=   BIOS 管理（41）
//   POST /fm/rename?p=&f=&to=<新名字，不含扩展名>   改名：游戏 + 封面 + 所有存档一起改，任何一个改不了就全部退回
//   POST /fm/delete?p=&f=[&cover=1][&saves=1]
//   POST /fm/setcover?p=&f=&ext=png|jpg     换封面（请求体是图片）；POST /fm/delcover?p=&f=
//   GET  /fm/saves.zip[?p=&f=]             下载存档（一个游戏 / 全部），zip 不压缩
//   POST /fm/restore                       上传之前下载的存档 zip，原样放回
//
// 一个游戏（roms/<P>/<B>.<ext>，文件名 F = B.ext）的相关文件，改名 / 删除时一起处理：
//   封面      roms/<P>/<B>.png|jpg|jpeg（不分大小写），covers/<B>.png|jpg|jpeg
//   NDS 存档  /opt/fkds/drastic/backup/<B>.dsv（游戏自己的存档），/opt/fkds/drastic/savestates/<B>_<数字>.<扩展名>（DraStic 即时存档）
//   单屏存档  /boot/fkds/saves/<B>.srm（GBA / GB / GBC / PS1 游戏自己的存档）
//   存档位    /boot/fkds/lilvo/states/<F>.<位>.dss|thumb|info，<F>.hot（内容是 DraStic 存档路径，改名时连内容一起改）
//   游戏旁边  roms/<P>/<B>.dsv|sav|srm（早期放法）
//   游戏时长  /boot/fkds/lilvo/playtime.txt 里 "秒数<TAB>F" 那一行
//   合盖存档  /boot/fkds/lilvo/states/lid.game 里记的游戏路径
// 游戏运行中不能改名 / 删除 / 恢复存档（上传可以）。改完写 /run/fkds/library-changed，启动器空闲时重扫游戏库。
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <linux/rtc.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/socket.h>
#include <sys/mman.h>
#include "savehist.h"

#ifndef FM_ROOT
#define FM_ROOT "/boot/fkds"
#endif
#ifndef FM_DRASTIC
#define FM_DRASTIC "/opt/fkds/drastic"
#endif
#ifndef FM_BIN
#define FM_BIN "/opt/fkds/bin"
#endif
#define ROMS FM_ROOT "/roms"
#define COVERS FM_ROOT "/covers"
#define SAVES FM_ROOT "/saves"
#define STATES FM_ROOT "/lilvo/states"
#define PLAYTIME FM_ROOT "/lilvo/playtime.txt"
#define NAMESEL FM_ROOT "/lilvo/name-file.txt"     /* 103：显示文件名（而不是 ROM 自带标题）的 NDS 游戏，一行一个文件名 */
#define DR_BACKUP FM_DRASTIC "/backup"
#define DR_STATES FM_DRASTIC "/savestates"
#define CHANGED "/run/fkds/library-changed"

/* ---------------- 平台 ---------------- */
/* LILVO S（23）：FunKey S 没有 NDS；模拟器在 /opt/fkds/s-emu */
#ifndef S_EMU
#define S_EMU "/opt/fkds/s-emu"
#endif
/* 41：不再按扩展名猜平台——在哪个平台的页面上传就放进哪个平台的文件夹。exts = 这个平台的模拟器能玩的扩展名，
   不在里面的文件照样列出来，但标成"玩不了"，可以挪到别的平台或删掉。（和启动器 lib.c 的 PLAT_EXT 一致） */
static const struct { const char *id, *name, *exts, *need; } PL[] = {
    { "GBA", "Game Boy Advance",  "gba agb",                          S_EMU "/fkds_retro_gba" },
    { "GBC", "Game Boy Color",    "gbc gb",                           S_EMU "/fkds_retro_gb" },
    { "GB",  "Game Boy",          "gb dmg sgb gbc",                   S_EMU "/fkds_retro_gb" },
    { "PS1", "PlayStation",       "cue bin img chd pbp iso",          S_EMU "/fkds_retro_ps1" },
    { "NES", "NES",               "nes unf",                          S_EMU "/fkds_retro_nes" },      /* 49：fceumm（GPLv2） */
    { "SNES", "Super Nintendo",   "sfc smc fig swc",                  S_EMU "/fkds_retro_snes" },     /* snes9x2005（非商业许可） */
    { "MD",  "Mega Drive",        "md gen smd bin",                   S_EMU "/fkds_retro_md" },       /* PicoDrive（非商业许可） */
    { "PCE", "PC Engine",         "pce cue chd",                      S_EMU "/fkds_retro_pce" },      /* 51：beetle-pce-fast（GPLv2） */
    { "NGP", "Neo Geo Pocket",    "ngp ngc ngpc npc",                 S_EMU "/fkds_retro_ngp" },      /* beetle-ngp（GPLv2） */
    { "WS",  "WonderSwan",        "ws wsc pc2",                       S_EMU "/fkds_retro_ws" },       /* beetle-wswan（GPLv2） */
    { "LYNX", "Atari Lynx",       "lnx",                              S_EMU "/fkds_retro_lynx" },     /* handy（zlib） */
    { "SMS", "Master System",     "sms",                              S_EMU "/fkds_retro_sms" },      /* Gearsystem（GPLv3） */
    { "GG",  "Game Gear",         "gg",                               S_EMU "/fkds_retro_sms" },
};
#define NPL ((int)(sizeof PL / sizeof PL[0]))
static int has_word(const char *list, const char *w) {
    size_t n = strlen(w); if (!n) return 0;
    for (const char *p = list; *p; ) { while (*p == ' ') p++; const char *e = p; while (*e && *e != ' ') e++; if ((size_t)(e - p) == n && !strncasecmp(p, w, n)) return 1; p = e; }
    return 0;
}
static int plat_by_id(const char *id) { for (int i = 0; i < NPL; i++) if (!strcmp(PL[i].id, id)) return i; return -1; }
static int playable(int i) { return !access(PL[i].need, X_OK); }
static const char *ext_of(const char *f) { const char *d = strrchr(f, '.'); return d && d != f ? d + 1 : ""; }
static int is_image(const char *e) { return !strcasecmp(e, "png") || !strcasecmp(e, "jpg") || !strcasecmp(e, "jpeg"); }

/* ---------------- 小工具 ---------------- */
typedef struct { char *b; size_t n, cap; } sbuf;
static void sb_add(sbuf *s, const char *d, size_t n) { if (s->n + n + 1 > s->cap) { s->cap = (s->n + n + 1) * 2; s->b = realloc(s->b, s->cap); } memcpy(s->b + s->n, d, n); s->n += n; s->b[s->n] = 0; }
static void sb_puts(sbuf *s, const char *t) { sb_add(s, t, strlen(t)); }
static void sb_printf(sbuf *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void sb_printf(sbuf *s, const char *fmt, ...) { char t[1024]; va_list a; va_start(a, fmt); int n = vsnprintf(t, sizeof t, fmt, a); va_end(a); if (n > 0) sb_add(s, t, n < (int)sizeof t ? (size_t)n : sizeof t - 1); }
static void sb_json(sbuf *s, const char *t) {
    sb_puts(s, "\"");
    for (const unsigned char *p = (const unsigned char *)t; *p; p++) {
        if (*p == '"' || *p == '\\') { char e[2] = { '\\', (char)*p }; sb_add(s, e, 2); }
        else if (*p < 0x20) sb_printf(s, "\\u%04x", *p);
        else sb_add(s, (const char *)p, 1);
    }
    sb_puts(s, "\"");
}
static int wfd;                                   /* 连接的 socket */
static void wall(const void *d, size_t n) { const char *p = d; while (n) { ssize_t w = write(wfd, p, n); if (w <= 0) { if (w < 0 && errno == EINTR) continue; _exit(0); } p += w; n -= w; } }
static void reply(int code, const char *ctype, const void *body, size_t n) {
    char h[512]; int hl = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
                                   code, code == 200 ? "OK" : "Error", ctype, n);
    wall(h, hl); if (n) wall(body, n);
}
static void reply_json(int code, const char *json) { reply(code, "application/json; charset=utf-8", json, strlen(json)); }
static void reply_err(int code, const char *msg) { sbuf s = { 0 }; sb_puts(&s, "{\"error\":"); sb_json(&s, msg); sb_puts(&s, "}"); reply_json(code, s.b); free(s.b); }
static void reply_ok(void) { reply_json(200, "{\"ok\":true}"); }

static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
/* 查询参数（URL 解码，UTF-8 原样） */
static int qparam(const char *q, const char *key, char *out, size_t max) {
    size_t kl = strlen(key);
    for (const char *p = q; p && *p; ) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            p += kl + 1; size_t n = 0;
            while (*p && *p != '&' && n + 1 < max) {
                if (*p == '%' && hexv(p[1]) >= 0 && hexv(p[2]) >= 0) { out[n++] = (char)(hexv(p[1]) * 16 + hexv(p[2])); p += 3; }
                else if (*p == '+') { out[n++] = ' '; p++; }
                else out[n++] = *p++;
            }
            out[n] = 0; return 1;
        }
        p = strchr(p, '&'); if (p) p++;
    }
    out[0] = 0; return 0;
}
/* 文件名是否安全：不能有 / \ 控制字符，不能是 . 开头，不能太长 */
static int safe_name(const char *f) {
    size_t n = strlen(f); if (!n || n > 240 || f[0] == '.') return 0;
    for (const unsigned char *p = (const unsigned char *)f; *p; p++) if (*p < 0x20 || *p == '/' || *p == '\\' || *p == 0x7f) return 0;
    return 1;
}
static int exists(const char *p) { struct stat st; return !lstat(p, &st); }
static long long fsize(const char *p) { struct stat st; return stat(p, &st) ? -1 : (long long)st.st_size; }
static long long fmtime(const char *p) { struct stat st; return stat(p, &st) ? 0 : (long long)st.st_mtime; }
static void mark_changed(void) { int fd = open(CHANGED, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) { char t[32]; int n = snprintf(t, sizeof t, "%lld\n", (long long)time(0)); if (write(fd, t, n) != n) {} close(fd); } }
static int game_running(void) {
    DIR *d = opendir("/proc"); if (!d) return 0; struct dirent *e; int r = 0;
    while (!r && (e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char p[64], c[32] = ""; snprintf(p, sizeof p, "/proc/%s/comm", e->d_name); FILE *f = fopen(p, "r");
        if (f) { if (fgets(c, sizeof c, f)) c[strcspn(c, "\n")] = 0; fclose(f); }
        if (!strcmp(c, "drastic") || !strncmp(c, "fkds_retro_", 11)) r = 1;
    }
    closedir(d); return r;
}
static int dir_sync(const char *dir) { int fd = open(dir, O_RDONLY | O_DIRECTORY); if (fd < 0) return -1; int r = fsync(fd); close(fd); return r; }
static void parent_of(const char *p, char *out, size_t n) { snprintf(out, n, "%s", p); char *s = strrchr(out, '/'); if (s) *s = 0; }

/* ---------------- 一个游戏的相关文件 ---------------- */
typedef struct { char dir[256]; char name[512]; } fref;     /* 目录 + 文件名 */
#define MAXREF 96
typedef struct { fref r[MAXREF]; int n; } flist;
static void fl_add(flist *l, const char *dir, const char *name) { if (l->n < MAXREF) { snprintf(l->r[l->n].dir, sizeof l->r[0].dir, "%s", dir); snprintf(l->r[l->n].name, sizeof l->r[0].name, "%s", name); l->n++; } }
static void base_of(const char *f, char *b, size_t n) { snprintf(b, n, "%s", f); char *d = strrchr(b, '.'); if (d && d != b) *d = 0; }
/* name == B + "." + 一段扩展名（不含点） */
static int is_b_ext(const char *name, const char *B, const char **ext) {
    size_t bl = strlen(B); if (strncmp(name, B, bl) || name[bl] != '.') return 0;
    const char *e = name + bl + 1; if (!*e || strchr(e, '.')) return 0; if (ext) *ext = e; return 1;
}
/* DraStic 即时存档：B + "_" + 数字 + "." + 扩展名 */
static int is_b_slot(const char *name, const char *B) {
    size_t bl = strlen(B); if (strncmp(name, B, bl) || name[bl] != '_') return 0;
    const char *p = name + bl + 1; if (*p < '0' || *p > '9') return 0; while (*p >= '0' && *p <= '9') p++;
    return *p == '.' && p[1] && !strchr(p + 1, '.');
}
/* 启动器存档位：F + "." + (hot | 数字 "." 扩展名) */
static int is_f_state(const char *name, const char *F) {
    size_t fl = strlen(F); if (strncmp(name, F, fl) || name[fl] != '.') return 0;
    const char *p = name + fl + 1; if (!strcmp(p, "hot")) return 1;
    if (*p < '0' || *p > '9') return 0; while (*p >= '0' && *p <= '9') p++;
    return *p == '.' && p[1] && !strchr(p + 1, '.');
}
enum { K_COVER = 1, K_SAVE = 2 };
/* 列出游戏 P/F 的封面（K_COVER）或存档（K_SAVE）文件 */
static void related(int pi, const char *F, int kinds, flist *out) {
    char B[512]; base_of(F, B, sizeof B);
    char rdir[300]; snprintf(rdir, sizeof rdir, ROMS "/%s", PL[pi].id);
    struct { const char *dir; int kind; } D[] = { { rdir, 0 }, { COVERS, K_COVER }, { SAVES, K_SAVE }, { STATES, K_SAVE }, { DR_BACKUP, K_SAVE }, { DR_STATES, K_SAVE } };
    for (unsigned i = 0; i < sizeof D / sizeof D[0]; i++) {
        DIR *d = opendir(D[i].dir); if (!d) continue; struct dirent *e;
        while ((e = readdir(d))) {
            const char *n = e->d_name, *x; int k = 0;
            if (n[0] == '.') continue;
            switch (i) {
            case 0: if (!strcmp(n, F)) break;                                                     /* 游戏旁边：封面 / 早期的存档 */
                    if (is_b_ext(n, B, &x)) k = is_image(x) ? K_COVER : (!strcasecmp(x, "dsv") || !strcasecmp(x, "sav") || !strcasecmp(x, "srm")) ? K_SAVE : 0;
                    break;
            case 1: k = is_b_ext(n, B, &x) && is_image(x) ? K_COVER : 0; break;                   /* covers/ */
            case 2: k = is_b_ext(n, B, 0) ? K_SAVE : 0; break;                                    /* saves/<B>.srm */
            case 3: k = is_f_state(n, F) ? K_SAVE : 0; break;                                     /* 存档位 */
            case 4: k = !strcmp(PL[pi].id, "NDS") && is_b_ext(n, B, &x) && !strcasecmp(x, "dsv") ? K_SAVE : 0; break;   /* DraStic 游戏存档 */
            case 5: k = !strcmp(PL[pi].id, "NDS") && is_b_slot(n, B) ? K_SAVE : 0; break;               /* DraStic 即时存档 */
            }
            if (k & kinds) fl_add(out, D[i].dir, n);
        }
        closedir(d);
    }
}
/* 游戏文件是否在 */
static int game_path(int pi, const char *F, char *out, size_t n) {
    if (!safe_name(F)) return -1;
    snprintf(out, n, ROMS "/%s/%s", PL[pi].id, F);
    struct stat st; return stat(out, &st) || !S_ISREG(st.st_mode) ? -1 : 0;
}
static int playtime_of(const char *F) {
    FILE *f = fopen(PLAYTIME, "r"); if (!f) return 0; char line[700]; int r = 0;
    while (fgets(line, sizeof line, f)) { int s; char nm[600]; if (sscanf(line, "%d\t%599[^\n]", &s, nm) == 2 && !strcmp(nm, F)) r = s; }
    fclose(f); return r;
}
/* playtime.txt：把 F 那一行改成 to（to == NULL 就删掉） */
static int playtime_edit(const char *F, const char *to) {
    FILE *f = fopen(PLAYTIME, "r"); if (!f) return 0;
    sbuf s = { 0 }; char line[700]; int hit = 0;
    while (fgets(line, sizeof line, f)) {
        int sec; char nm[600];
        if (sscanf(line, "%d\t%599[^\n]", &sec, nm) == 2 && !strcmp(nm, F)) { hit = 1; if (to) sb_printf(&s, "%d\t%s\n", sec, to); }
        else sb_puts(&s, line);
    }
    fclose(f);
    if (!hit) { free(s.b); return 0; }
    char tmp[300]; snprintf(tmp, sizeof tmp, "%s.tmp", PLAYTIME);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0) { free(s.b); return -1; }
    int ok = (s.n == 0 || write(fd, s.b, s.n) == (ssize_t)s.n) && !fsync(fd); close(fd); free(s.b);
    if (!ok || rename(tmp, PLAYTIME)) { unlink(tmp); return -1; }
    return 0;
}
/* 103：NDS 游戏在机器上显示哪个名字，由玩家在网页上逐个选。默认 = ROM 自带标题；列在 name-file.txt 里的 = 显示文件名。
   namesel_edit：把 F 从名单里去掉；to 不为 NULL 就把 to 加进去（改名 = F→NF，选文件名 = F→F，选自带标题 / 删游戏 = F→NULL） */
static int namesel_has(const char *F) {
    FILE *f = fopen(NAMESEL, "r"); if (!f) return 0; char line[700]; int r = 0;
    while (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; if (!strcmp(line, F)) { r = 1; break; } }
    fclose(f); return r;
}
static int namesel_edit(const char *F, const char *to) {
    sbuf s = { 0 }; char line[700]; int hit = 0;
    FILE *f = fopen(NAMESEL, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0; if (!line[0]) continue;
            if (!strcmp(line, F) || (to && !strcmp(line, to))) { hit = 1; continue; }
            sb_printf(&s, "%s\n", line);
        }
        fclose(f);
    }
    if (!hit && !to) { free(s.b); return 0; }
    if (to) sb_printf(&s, "%s\n", to);
    mkdir(FM_ROOT "/lilvo", 0777);
    char tmp[300]; snprintf(tmp, sizeof tmp, "%s.tmp", NAMESEL);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0) { free(s.b); return -1; }
    int ok = (s.n == 0 || write(fd, s.b, s.n) == (ssize_t)s.n) && !fsync(fd); close(fd); free(s.b);
    if (!ok || rename(tmp, NAMESEL)) { unlink(tmp); return -1; }
    return 0;
}
static int write_small(const char *path, const char *data) {
    char tmp[700]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0) return -1;
    size_t n = strlen(data); int ok = write(fd, data, n) == (ssize_t)n && !fsync(fd); close(fd);
    if (!ok || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}
static int read_line(const char *path, char *out, size_t n) {
    FILE *f = fopen(path, "r"); if (!f) return -1; if (!fgets(out, n, f)) out[0] = 0; fclose(f); out[strcspn(out, "\n")] = 0; return 0;
}

/* 37：被同目录 .cue 引用的 .bin / .img 是轨道文件，不单独当游戏 */
static int cue_uses(const char *dir, const char *name) {
    DIR *d = opendir(dir); if (!d) return 0; struct dirent *e; int hit = 0;
    while (!hit && (e = readdir(d))) {
        if (strcasecmp(ext_of(e->d_name), "cue")) continue;
        char p[800]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name); FILE *f = fopen(p, "r"); if (!f) continue;
        static char b[65536]; size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0;
        if (strcasestr(b, name)) hit = 1;
    }
    closedir(d); return hit;
}
static int is_track(const char *dir, const char *F) { const char *x = ext_of(F); return (!strcasecmp(x, "bin") || !strcasecmp(x, "img")) && cue_uses(dir, F); }
/* ---------------- /fm/list ---------------- */
static void slots_of(int pi, const char *F, int *game_save, int *slot_mask, long long *newest) {
    flist l = { .n = 0 }; related(pi, F, K_SAVE, &l);
    *game_save = 0; *slot_mask = 0; *newest = 0;
    for (int i = 0; i < l.n; i++) {
        char p[800]; snprintf(p, sizeof p, "%s/%s", l.r[i].dir, l.r[i].name);
        long long m = fmtime(p); if (m > *newest) *newest = m;
        if (!strcmp(l.r[i].dir, STATES)) { const char *s = l.r[i].name + strlen(F) + 1; if (*s >= '0' && *s <= '9' && !strcmp(strchr(s, '.'), ".dss")) { int k = atoi(s); if (k >= 0 && k < 8) *slot_mask |= 1 << k; } }
        else if (strcmp(l.r[i].dir, DR_STATES)) *game_save = 1;
    }
}
/* 目录里有没有别的（非图片）文件叫 B.xxx —— 有的话这张图片就是它的封面 */
static int is_cover_in(struct dirent **nl, int n, int self, const char *B) {
    for (int k = 0; k < n; k++) { const char *x; if (k != self && nl[k]->d_name[0] != '.' && is_b_ext(nl[k]->d_name, B, &x) && !is_image(x)) return 1; }
    return 0;
}
static int hidden_in_list(const char *dir, struct dirent **nl, int n, int k) {
    const char *F = nl[k]->d_name, *x = ext_of(F);
    if (F[0] == '.' || !strncasecmp(F, "README", 6)) return 1;
    char p[800]; snprintf(p, sizeof p, "%s/%s", dir, F); struct stat st; if (stat(p, &st) || !S_ISREG(st.st_mode)) return 1;
    if (is_image(x)) { char B[512]; base_of(F, B, sizeof B); return is_cover_in(nl, n, k, B); }
    if (!strcasecmp(x, "dsv") || !strcasecmp(x, "sav") || !strcasecmp(x, "srm")) { char B[512]; base_of(F, B, sizeof B); return is_cover_in(nl, n, k, B); }   /* 游戏旁边的早期存档 */
    return is_track(dir, F);
}
static int nds_banner(const char *path, char *title, int tn, uint8_t *icon);
static int u8_has_cjk(const char *s);
static void fm_list(void) {
    sbuf s = { 0 }; struct statvfs v;
    long long tot = 0, fre = 0; if (!statvfs(FM_ROOT, &v)) { tot = (long long)v.f_blocks * v.f_frsize; fre = (long long)v.f_bavail * v.f_frsize; }
    char lg[8] = ""; { const char *e = getenv("LILVO_S_LANG"); if (e) snprintf(lg, sizeof lg, "%s", e); else { FILE *f = fopen("/var/lib/fkds/lilvo/s-lang", "r"); if (f) { if (fscanf(f, "%7s", lg) != 1) lg[0] = 0; fclose(f); } } }      /* 24：掌机换了语言，网页跟着换 */
    sb_printf(&s, "{\"lang\":\"%s\",", strcmp(lg, "zh") ? "en" : "zh");
    sb_printf(&s, "\"total\":%lld,\"free\":%lld,\"busy\":%s,\"now\":%lld,\"plats\":[", tot, fre, game_running() ? "true" : "false", (long long)time(0));
    int first = 1;
    for (int i = 0; i < NPL; i++) { if (!playable(i)) continue; sb_printf(&s, "%s{\"id\":\"%s\",\"name\":\"%s\",\"ext\":\"%s\"}", first ? "" : ",", PL[i].id, PL[i].name, PL[i].exts); first = 0; }
    sb_puts(&s, "],\"games\":["); first = 1;
    for (int i = 0; i < NPL; i++) {
        if (!playable(i)) continue;
        char dir[300]; snprintf(dir, sizeof dir, ROMS "/%s", PL[i].id);
        struct dirent **nl; int n = scandir(dir, &nl, 0, alphasort); if (n < 0) continue;
        for (int k = 0; k < n; k++) {
            const char *F = nl[k]->d_name;
            if (!hidden_in_list(dir, nl, n, k)) {
                char p[800]; snprintf(p, sizeof p, "%s/%s", dir, F);
                int ok = has_word(PL[i].exts, ext_of(F));
                flist cv = { .n = 0 }; if (!is_image(ext_of(F))) related(i, F, K_COVER, &cv);
                long long cvm = 0; if (cv.n) { char cp[800]; snprintf(cp, sizeof cp, "%s/%s", cv.r[0].dir, cv.r[0].name); cvm = fmtime(cp); }
                int gs = 0, sm = 0; long long nw = 0; if (ok) slots_of(i, F, &gs, &sm, &nw);
                sb_printf(&s, "%s{\"p\":\"%s\",\"f\":", first ? "" : ",", PL[i].id); sb_json(&s, F);
                if (ok && !strcmp(PL[i].id, "NDS")) {                    /* 48：NDS 自带标题 / 图标 */
                    char t[256]; int hb = !nds_banner(p, t, sizeof t, 0);
                    if (hb && t[0]) { sb_puts(&s, ",\"title\":"); sb_json(&s, t); if (namesel_has(F)) sb_puts(&s, ",\"byfile\":true"); }   /* 103：两个名字都给，byfile = 玩家选了显示文件名 */
                    if (hb) sb_puts(&s, ",\"icon\":true");
                }
                sb_printf(&s, ",\"ok\":%s,\"size\":%lld,\"play\":%d,\"cover\":%s,\"cv\":%lld,\"gsave\":%s,\"slots\":%d,\"saved\":%lld}",
                          ok ? "true" : "false", fsize(p), ok ? playtime_of(F) : 0, cv.n ? "true" : "false", cvm, gs ? "true" : "false", sm, nw);
                first = 0;
            }
        }
        for (int k = 0; k < n; k++) free(nl[k]);
        free(nl);
    }
    sb_puts(&s, "]}");
    reply_json(200, s.b); free(s.b);
}

/* ---------------- /fm/showname（103）：这个 NDS 游戏在机器上显示哪个名字。use=file 文件名，use=rom ROM 自带标题 ---------------- */
static void fm_showname(const char *q) {
    char P[16], F[512], use[8]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F); qparam(q, "use", use, sizeof use);
    int pi = plat_by_id(P); char gp[800];
    if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "Game not found"); return; }
    if (strcmp(PL[pi].id, "NDS")) { reply_err(400, "Only DS games carry their own title"); return; }
    int file = !strcmp(use, "file"); if (!file && strcmp(use, "rom")) { reply_err(400, "Bad request"); return; }
    if (namesel_edit(F, file ? F : 0)) { reply_err(500, "Can't write to the SD card"); return; }
    sync(); mark_changed(); reply_ok();
}

/* ---------------- /fm/cover ---------------- */
static void send_file(const char *path, const char *ctype) {
    int fd = open(path, O_RDONLY); if (fd < 0) { reply_err(404, "not found"); return; }
    struct stat st; fstat(fd, &st);
    char h[512]; int hl = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lld\r\nCache-Control: max-age=3600\r\nConnection: close\r\n\r\n", ctype, (long long)st.st_size);
    wall(h, hl); static char b[65536]; ssize_t r; while ((r = read(fd, b, sizeof b)) > 0) wall(b, r); close(fd);
}
static void fm_cover(const char *q) {
    char P[16], F[512]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F);
    int pi = plat_by_id(P); char gp[800]; if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "no such game"); return; }
    flist cv = { .n = 0 }; related(pi, F, K_COVER, &cv); if (!cv.n) { reply_err(404, "no cover"); return; }
    int best = 0; for (int i = 0; i < cv.n; i++) if (strcmp(cv.r[i].dir, COVERS)) { best = i; break; }     /* 游戏旁边的优先 */
    char p[800]; snprintf(p, sizeof p, "%s/%s", cv.r[best].dir, cv.r[best].name);
    const char *e = ext_of(cv.r[best].name); send_file(p, !strcasecmp(e, "png") ? "image/png" : "image/jpeg");
}

/* ---------------- 读请求体 ---------------- */
static const char *pre; static size_t pre_n;      /* 父进程已经读进来的那部分请求体 */
static long long body_left;
static ssize_t body_read(void *buf, size_t n) {
    if (body_left <= 0) return 0;
    if ((long long)n > body_left) n = body_left;
    if (pre_n) { size_t k = n < pre_n ? n : pre_n; memcpy(buf, pre, k); pre += k; pre_n -= k; body_left -= k; return k; }
    ssize_t r; do r = read(wfd, buf, n); while (r < 0 && errno == EINTR);
    if (r > 0) body_left -= r;
    return r;
}
/* 请求体写进 dst（先写 dst 同目录下的临时文件，fsync 后改名）。返回 0 成功 */
static int body_to_file_(const char *dst, char *err, size_t en) {
    char dir[700]; parent_of(dst, dir, sizeof dir);
    struct statvfs v; if (!statvfs(dir, &v) && (long long)v.f_bavail * v.f_frsize < body_left + (8 << 20)) { snprintf(err, en, "Not enough space on the SD card"); return -1; }
    char tmp[800]; snprintf(tmp, sizeof tmp, "%s/.upload-%d.part", dir, (int)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0) { snprintf(err, en, "Can't write to the SD card"); return -1; }
    static char b[256 << 10]; ssize_t r; int bad = 0; off_t done = 0, flushed = 0;
    while (body_left > 0) {
        r = body_read(b, sizeof b); if (r <= 0) { bad = 1; break; }
        if (write(fd, b, r) != r) { bad = 2; break; }
        done += r;
        /* 39：每 4 MB 让内核开始写卡，并等上一个 4 MB 写完、把它从内存里丢掉。
           否则几百 MB 的上传会把 245 MB 内存塞满待写数据，SD 卡队列排得很长，别的程序读文件要等十几秒，
           真机上连看门狗都没喂上、整机被复位（2026-10-24 传两张生化危机光盘时）。 */
        if (done - flushed >= (4 << 20)) {
            sync_file_range(fd, flushed, done - flushed, SYNC_FILE_RANGE_WRITE);
            if (flushed >= (4 << 20)) {
                off_t prev = flushed - (4 << 20);
                sync_file_range(fd, prev, 4 << 20, SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER);
                posix_fadvise(fd, prev, 4 << 20, POSIX_FADV_DONTNEED);
            }
            flushed = done;
        }
    }
    if (!bad && fsync(fd)) bad = 2;
    if (!bad) posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
    close(fd);
    if (bad) { unlink(tmp); snprintf(err, en, bad == 1 ? "Upload interrupted" : "Can't write to the SD card"); return -1; }
    if (rename(tmp, dst)) { unlink(tmp); snprintf(err, en, "Can't write to the SD card"); return -1; }
    dir_sync(dir);
    return 0;
}
/* 24：收文件期间留个记号（里面是进程号），掌机的"游戏管理"页看着它显示"正在接收" */
#ifndef RUN
#define RUN "/run/fkds"
#endif
static int body_to_file(const char *dst, char *err, size_t en) { FILE *f = fopen(RUN "/web-up", "w"); if (f) { fprintf(f, "%d\n", (int)getpid()); fclose(f); } int r = body_to_file_(dst, err, en); unlink(RUN "/web-up"); return r; }
static void drain_body(void) { char b[16384]; while (body_left > 0 && body_read(b, sizeof b) > 0) {} }

/* ---------------- /fm/upload ---------------- */
static void remove_other_covers(int pi, const char *F, const char *keep_dir, const char *keep) {
    flist cv = { .n = 0 }; related(pi, F, K_COVER, &cv);
    for (int i = 0; i < cv.n; i++) { if (keep && !strcmp(cv.r[i].dir, keep_dir) && !strcmp(cv.r[i].name, keep)) continue; char p[800]; snprintf(p, sizeof p, "%s/%s", cv.r[i].dir, cv.r[i].name); unlink(p); }
}
static void fm_upload(const char *q) {
    char P[16], name[512], rep[4]; qparam(q, "p", P, sizeof P); qparam(q, "name", name, sizeof name); qparam(q, "replace", rep, sizeof rep);
    char *sl = strrchr(name, '/'); if (sl) memmove(name, sl + 1, strlen(sl));
    int pi = plat_by_id(P);
    if (pi < 0 || !playable(pi)) { drain_body(); reply_err(400, "Pick a system first"); return; }
    if (!safe_name(name)) { drain_body(); reply_err(400, "Bad file name"); return; }
    const char *x = ext_of(name); char d[300], dst[900], err[128] = "";
    snprintf(d, sizeof d, ROMS "/%s", PL[pi].id); mkdir(ROMS, 0777); mkdir(d, 0777);
    snprintf(dst, sizeof dst, "%s/%s", d, name);
    if (exists(dst) && strcmp(rep, "1")) { drain_body(); reply_json(409, "{\"exists\":true}"); return; }
    if (body_to_file(dst, err, sizeof err)) { drain_body(); reply_err(500, err); return; }
    const char *kind = has_word(PL[pi].exts, x) ? "game" : "unknown";
    if (is_image(x)) {                                  /* 图片：同一个游戏只留这一张封面；还没有这个游戏也先放着，游戏传上来就自动配上 */
        char B[512], F[600] = ""; base_of(name, B, sizeof B);
        DIR *dd = opendir(d); struct dirent *e; const char *xx;
        while (dd && (e = readdir(dd))) if (is_b_ext(e->d_name, B, &xx) && !is_image(xx)) { snprintf(F, sizeof F, "%s", e->d_name); break; }
        if (dd) closedir(dd);
        if (F[0]) { remove_other_covers(pi, F, d, name); kind = "cover"; } else kind = "picture";
    }
    mark_changed();
    sbuf s = { 0 }; sb_printf(&s, "{\"ok\":true,\"kind\":\"%s\"}", kind); reply_json(200, s.b); free(s.b);
}

static void cue_tracks(const char *cue, flist *out);
/* ---------------- /fm/move：挪到别的平台（封面、游戏旁边的早期存档、.cue 的轨道文件一起挪；存档按名字找，不用动） ---------------- */
static void fm_move(const char *q) {
    char P[16], F[512], T[16]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F); qparam(q, "to", T, sizeof T);
    int pi = plat_by_id(P), ti = plat_by_id(T); char gp[800];
    if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "Game not found"); return; }
    if (ti < 0 || ti == pi || !playable(ti)) { reply_err(400, "Pick another system"); return; }
    if (game_running()) { reply_err(409, "Quit the game on the console first"); return; }
    char td[300]; snprintf(td, sizeof td, ROMS "/%s", PL[ti].id); mkdir(td, 0777);
    flist l = { .n = 0 }; fl_add(&l, ROMS, F);                       /* 第 0 项 = 游戏本身（目录下面单独处理） */
    if (!strcasecmp(ext_of(F), "cue")) cue_tracks(gp, &l);
    flist r = { .n = 0 }; related(pi, F, K_COVER | K_SAVE, &r);
    char sd[300]; snprintf(sd, sizeof sd, ROMS "/%s", PL[pi].id);
    for (int i = 0; i < r.n; i++) if (!strcmp(r.r[i].dir, sd)) fl_add(&l, r.r[i].dir, r.r[i].name);
    struct { char from[800], to[800]; } R[MAXREF]; int nr = 0;
    for (int i = 0; i < l.n && nr < MAXREF; i++) {
        snprintf(R[nr].from, sizeof R[0].from, "%s/%s", sd, l.r[i].name); snprintf(R[nr].to, sizeof R[0].to, "%s/%s", td, l.r[i].name);
        if (!exists(R[nr].from)) continue;
        if (exists(R[nr].to)) { reply_err(409, i == 0 ? "That system already has a file with this name" : "That system already has a cover or track file with this name"); return; }
        nr++;
    }
    int done = 0; for (; done < nr; done++) if (rename(R[done].from, R[done].to)) break;
    if (done < nr) { for (int i = done - 1; i >= 0; i--) if (rename(R[i].to, R[i].from)) {} reply_err(500, "Move failed - nothing was changed"); return; }
    char lg[800]; if (!read_line(STATES "/lid.game", lg, sizeof lg) && lg[0]) {      /* 合盖存档记的是完整路径 */
        const char *b = strrchr(lg, '/'); b = b ? b + 1 : lg;
        if (!strcmp(b, F)) { char nl2[900]; snprintf(nl2, sizeof nl2, "%s/%s\n", td, F); write_small(STATES "/lid.game", nl2); }
    }
    dir_sync(sd); dir_sync(td); sync(); mark_changed();
    sbuf s = { 0 }; sb_printf(&s, "{\"ok\":true,\"moved\":%d,\"playable\":%s}", nr, has_word(PL[ti].exts, ext_of(F)) ? "true" : "false"); reply_json(200, s.b); free(s.b);
}

/* ---------------- /fm/rename ---------------- */
static void fm_rename(const char *q) {
    char P[16], F[512], to[512]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F); qparam(q, "to", to, sizeof to);
    int pi = plat_by_id(P); char gp[800];
    if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "Game not found"); return; }
    if (game_running()) { reply_err(409, "Quit the game on the console first"); return; }
    /* 去掉首尾空格 */
    char *t = to; while (*t == ' ') t++; size_t tl = strlen(t); while (tl && t[tl - 1] == ' ') t[--tl] = 0;
    char B[512]; base_of(F, B, sizeof B);
    const char *x = ext_of(F);
    char NF[600]; snprintf(NF, sizeof NF, "%s%s%s", t, *x ? "." : "", x);
    if (!safe_name(t) || !safe_name(NF) || strchr(t, '/')) { reply_err(400, "That name can't be used"); return; }
    if (!strcmp(NF, F)) { reply_ok(); return; }
    /* 要改的：游戏本身 + 封面 + 存档 */
    struct { char from[800], to[800]; } R[MAXREF + 1]; int nr = 0;
    snprintf(R[nr].from, sizeof R[0].from, "%s", gp); snprintf(R[nr].to, sizeof R[0].to, ROMS "/%s/%s", PL[pi].id, NF); nr++;
    flist l = { .n = 0 }; related(pi, F, K_COVER | K_SAVE, &l);
    for (int i = 0; i < l.n && nr <= MAXREF; i++) {
        const char *n = l.r[i].name; char nn[600];
        if (!strcmp(l.r[i].dir, STATES)) snprintf(nn, sizeof nn, "%s%s", NF, n + strlen(F));          /* F.<位>.dss → NF.<位>.dss */
        else snprintf(nn, sizeof nn, "%s%s", t, n + strlen(B));                                         /* B.png / B_0.dss → 新名字.png / 新名字_0.dss */
        if (!safe_name(nn)) { reply_err(400, "That name is too long"); return; }
        snprintf(R[nr].from, sizeof R[0].from, "%s/%s", l.r[i].dir, n); snprintf(R[nr].to, sizeof R[0].to, "%s/%s", l.r[i].dir, nn); nr++;
    }
    /* 目标都不能已经存在（不分大小写的文件系统上只改大小写时，目标就是自己，允许） */
    for (int i = 0; i < nr; i++) if (exists(R[i].to) && strcasecmp(R[i].from, R[i].to)) {
        sbuf s = { 0 }; sb_puts(&s, "{\"error\":"); sb_json(&s, i == 0 ? "A game with that name already exists" : "Another file already uses that name"); sb_puts(&s, ",\"file\":"); sb_json(&s, R[i].to); sb_puts(&s, "}"); reply_json(409, s.b); free(s.b); return;
    }
    /* 依次改名；任何一个失败就把已经改了的退回去 */
    int done = 0;
    for (; done < nr; done++) {
        if (!strcasecmp(R[done].from, R[done].to) && strcmp(R[done].from, R[done].to)) {        /* 只改大小写：经过一个临时名 */
            char tmp[820]; snprintf(tmp, sizeof tmp, "%s.renaming", R[done].from);
            if (rename(R[done].from, tmp) || rename(tmp, R[done].to)) { rename(tmp, R[done].from); break; }
        } else if (rename(R[done].from, R[done].to)) break;
    }
    if (done < nr) {
        int e = errno;
        for (int i = done - 1; i >= 0; i--) if (rename(R[i].to, R[i].from)) {}
        sync(); char m[200]; snprintf(m, sizeof m, "Rename failed (%s) - nothing was changed", strerror(e)); reply_err(500, m); return;
    }
    /* 内容里记着名字的：.hot（DraStic 存档路径）、游戏时长、合盖存档 */
    char hp[800]; snprintf(hp, sizeof hp, STATES "/%s.hot", NF); char hot[700];
    if (!read_line(hp, hot, sizeof hot) && hot[0]) {
        char oldp[700]; snprintf(oldp, sizeof oldp, DR_STATES "/%s_", B);
        if (!strncmp(hot, oldp, strlen(oldp))) { char nh[900]; snprintf(nh, sizeof nh, DR_STATES "/%s_%s\n", t, hot + strlen(oldp)); write_small(hp, nh); }
    }
    playtime_edit(F, NF);
    if (namesel_has(F)) namesel_edit(F, NF);                           /* 103：选了"显示文件名"的，选择跟着改名走 */
    sh_rename(F, NF);                                                  /* 46：存档历史跟着改名 */
    char lg[800]; if (!read_line(STATES "/lid.game", lg, sizeof lg) && lg[0]) {
        const char *b = strrchr(lg, '/'); b = b ? b + 1 : lg;
        if (!strcmp(b, F)) { char nl[900]; snprintf(nl, sizeof nl, ROMS "/%s/%s\n", PL[pi].id, NF); write_small(STATES "/lid.game", nl); }
    }
    sync(); mark_changed();
    sbuf s = { 0 }; sb_printf(&s, "{\"ok\":true,\"moved\":%d,\"f\":", nr); sb_json(&s, NF); sb_puts(&s, "}"); reply_json(200, s.b); free(s.b);
}

/* ---------------- /fm/delete ---------------- */
/* .cue 里引用的轨道文件（FILE "x.bin" BINARY），同一目录 */
static void cue_tracks(const char *cue, flist *out) {
    FILE *f = fopen(cue, "r"); if (!f) return; char dir[700]; parent_of(cue, dir, sizeof dir); char line[700];
    while (fgets(line, sizeof line, f)) {
        char *p = line; while (*p == ' ' || *p == '\t') p++;
        if (strncasecmp(p, "FILE", 4)) continue; p += 4; while (*p == ' ') p++;
        char nm[512] = ""; if (*p == '"') { p++; char *e = strchr(p, '"'); if (!e) continue; *e = 0; snprintf(nm, sizeof nm, "%s", p); }
        else { char *e = p; while (*e && *e != ' ') e++; *e = 0; snprintf(nm, sizeof nm, "%s", p); }
        if (safe_name(nm)) fl_add(out, dir, nm);
    }
    fclose(f);
}
static void fm_delete(const char *q) {
    char P[16], F[512], cv[4], sv[4]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F); qparam(q, "cover", cv, sizeof cv); qparam(q, "saves", sv, sizeof sv);
    int pi = plat_by_id(P); char gp[800];
    if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "Game not found"); return; }
    if (game_running()) { reply_err(409, "Quit the game on the console first"); return; }
    flist l = { .n = 0 };
    if (!strcasecmp(ext_of(F), "cue")) cue_tracks(gp, &l);
    related(pi, F, (!strcmp(cv, "1") ? K_COVER : 0) | (!strcmp(sv, "1") ? K_SAVE : 0), &l);
    int n = 0;
    if (unlink(gp)) { reply_err(500, "Can't delete the game file"); return; }
    for (int i = 0; i < l.n; i++) { char p[800]; snprintf(p, sizeof p, "%s/%s", l.r[i].dir, l.r[i].name); if (!unlink(p)) n++; }
    if (!strcmp(sv, "1")) { playtime_edit(F, 0); sh_remove(F); }
    namesel_edit(F, 0);
    char lg[800]; if (!read_line(STATES "/lid.game", lg, sizeof lg) && lg[0]) {
        const char *b = strrchr(lg, '/'); b = b ? b + 1 : lg; if (!strcmp(b, F)) { unlink(STATES "/lid.game"); unlink(STATES "/lid.dss"); }
    }
    sync(); mark_changed();
    char m[64]; snprintf(m, sizeof m, "{\"ok\":true,\"also\":%d}", n); reply_json(200, m);
}

/* ---------------- /fm/setcover, /fm/delcover ---------------- */
static void fm_setcover(const char *q) {
    char P[16], F[512], E[8]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F); qparam(q, "ext", E, sizeof E);
    int pi = plat_by_id(P); char gp[800];
    if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { drain_body(); reply_err(404, "Game not found"); return; }
    if (strcasecmp(E, "png") && strcasecmp(E, "jpg") && strcasecmp(E, "jpeg")) { drain_body(); reply_err(415, "Use a PNG or JPG picture"); return; }
    if (body_left > (16 << 20)) { drain_body(); reply_err(413, "Picture is too big (16 MB max)"); return; }
    char B[512], nm[600], dst[900], err[128]; base_of(F, B, sizeof B); snprintf(nm, sizeof nm, "%s.%s", B, !strcasecmp(E, "jpeg") ? "jpg" : E);
    for (char *c = strrchr(nm, '.') + 1; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
    char d[300]; snprintf(d, sizeof d, ROMS "/%s", PL[pi].id); snprintf(dst, sizeof dst, "%s/%s", d, nm);
    if (body_to_file(dst, err, sizeof err)) { drain_body(); reply_err(500, err); return; }
    remove_other_covers(pi, F, d, nm); sync(); mark_changed(); reply_ok();
}
static void fm_delcover(const char *q) {
    char P[16], F[512]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F);
    int pi = plat_by_id(P); char gp[800];
    if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "Game not found"); return; }
    remove_other_covers(pi, F, 0, 0); sync(); mark_changed(); reply_ok();
}

/* ---------------- zip（不压缩，边读边发） ---------------- */
static uint32_t crc_tab[256];
static void crc_init(void) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; crc_tab[i] = c; } }
static uint32_t crc_upd(uint32_t c, const void *d, size_t n) { const uint8_t *p = d; c = ~c; while (n--) c = crc_tab[(c ^ *p++) & 255] ^ (c >> 8); return ~c; }
static void le16(uint8_t *p, unsigned v) { p[0] = v; p[1] = v >> 8; }
static void le32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static unsigned rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
typedef struct { char name[600]; uint32_t crc, size, off; unsigned dt, dd; } zent;
static zent *ZE; static int nze, cze; static uint32_t zoff;
static void chunk(const void *d, size_t n) { char h[16]; int hl = snprintf(h, sizeof h, "%zx\r\n", n); wall(h, hl); wall(d, n); wall("\r\n", 2); zoff += n; }
static void dos_time(time_t t, unsigned *dt, unsigned *dd) { struct tm tm; localtime_r(&t, &tm); if (tm.tm_year < 80) { *dt = 0; *dd = (1 << 5) | 1; return; } *dt = tm.tm_hour << 11 | tm.tm_min << 5 | tm.tm_sec / 2; *dd = (tm.tm_year - 80) << 9 | (tm.tm_mon + 1) << 5 | tm.tm_mday; }
static void zip_add(const char *zname, const char *path) {
    int fd = open(path, O_RDONLY); if (fd < 0) return; struct stat st; fstat(fd, &st);
    if (nze == cze) { cze = cze ? cze * 2 : 64; ZE = realloc(ZE, cze * sizeof *ZE); }
    zent *z = &ZE[nze++]; snprintf(z->name, sizeof z->name, "%s", zname); z->off = zoff; dos_time(st.st_mtime, &z->dt, &z->dd);
    size_t nl = strlen(z->name); uint8_t h[30]; memset(h, 0, 30);
    le32(h, 0x04034b50); le16(h + 4, 20); le16(h + 6, 0x0808); le16(h + 8, 0); le16(h + 10, z->dt); le16(h + 12, z->dd); le16(h + 26, nl);
    chunk(h, 30); chunk(z->name, nl);
    static char b[65536]; ssize_t r; uint32_t c = 0, n = 0;
    while ((r = read(fd, b, sizeof b)) > 0) { c = crc_upd(c, b, r); n += r; chunk(b, r); }
    close(fd); z->crc = c; z->size = n;
    uint8_t dsc[16]; le32(dsc, 0x08074b50); le32(dsc + 4, c); le32(dsc + 8, n); le32(dsc + 12, n); chunk(dsc, 16);
}
static void zip_end(void) {
    uint32_t cd = zoff, cdn = 0;
    for (int i = 0; i < nze; i++) {
        zent *z = &ZE[i]; size_t nl = strlen(z->name); uint8_t h[46]; memset(h, 0, 46);
        le32(h, 0x02014b50); le16(h + 4, 20); le16(h + 6, 20); le16(h + 8, 0x0808); le16(h + 12, z->dt); le16(h + 14, z->dd);
        le32(h + 16, z->crc); le32(h + 20, z->size); le32(h + 24, z->size); le16(h + 28, nl); le32(h + 42, z->off);
        chunk(h, 46); chunk(z->name, nl); cdn += 46 + nl;
    }
    uint8_t e[22]; memset(e, 0, 22); le32(e, 0x06054b50); le16(e + 8, nze); le16(e + 10, nze); le32(e + 12, cdn); le32(e + 16, cd); chunk(e, 22);
    wall("0\r\n\r\n", 5);
}
/* zip 里的路径 ↔ 掌机上的目录 */
static const struct { const char *z, *dir; } ZMAP[] = { { "drastic/backup/", DR_BACKUP }, { "drastic/savestates/", DR_STATES }, { "states/", STATES }, { "saves/", SAVES } };
static void zip_game(int pi, const char *F) {
    flist l = { .n = 0 }; related(pi, F, K_SAVE, &l);
    for (int i = 0; i < l.n; i++) for (unsigned k = 0; k < sizeof ZMAP / sizeof ZMAP[0]; k++) if (!strcmp(l.r[i].dir, ZMAP[k].dir)) {
        char zn[700], p[800]; snprintf(zn, sizeof zn, "%s%s", ZMAP[k].z, l.r[i].name); snprintf(p, sizeof p, "%s/%s", l.r[i].dir, l.r[i].name); zip_add(zn, p);
    }
}
static void fm_saveszip(const char *q) {
    char P[16], F[512]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F);
    int pi = -1; char gp[800];
    if (P[0]) { pi = plat_by_id(P); if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "Game not found"); return; } }
    crc_init();
    char fn[700], B[512] = ""; if (pi >= 0) base_of(F, B, sizeof B);
    time_t now = time(0); struct tm tm; localtime_r(&now, &tm);
    if (pi >= 0) snprintf(fn, sizeof fn, "%s saves.zip", B); else snprintf(fn, sizeof fn, "LILVO S saves %04d-%02d-%02d.zip", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    sbuf enc = { 0 }; for (const unsigned char *c = (const unsigned char *)fn; *c; c++) { if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '.' || *c == '-') sb_add(&enc, (const char *)c, 1); else sb_printf(&enc, "%%%02X", *c); }
    char h[1600]; int hl = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nContent-Disposition: attachment; filename=\"saves.zip\"; filename*=UTF-8''%s\r\nTransfer-Encoding: chunked\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", enc.b ? enc.b : "saves.zip");
    free(enc.b); wall(h, hl);
    if (pi >= 0) zip_game(pi, F);
    else for (int i = 0; i < NPL; i++) {
        char dir[300]; snprintf(dir, sizeof dir, ROMS "/%s", PL[i].id); DIR *d = opendir(dir); if (!d) continue; struct dirent *e;
        while ((e = readdir(d))) if (e->d_name[0] != '.' && has_word(PL[i].exts, ext_of(e->d_name)) && !is_track(dir, e->d_name)) zip_game(i, e->d_name);
        closedir(d);
    }
    zip_end();
}
/* /fm/restore：只认我们自己下载的 zip（不压缩），路径必须是 ZMAP 里的目录 + 一个文件名 */
static void fm_restore(void) {
    if (game_running()) { drain_body(); reply_err(409, "Quit the game on the console first"); return; }
    if (body_left > (512LL << 20)) { drain_body(); reply_err(413, "That backup is too big"); return; }
    char tmp[300] = FM_ROOT "/.restore.zip.part", err[128];
    if (body_to_file(tmp, err, sizeof err)) { drain_body(); reply_err(500, err); return; }
    /* 40：按 128 MB 内存（T113-S3）设计：备份 zip 不整个读进内存，用 mmap 按需读 */
    int fd = open(tmp, O_RDONLY); struct stat st; if (fd < 0 || fstat(fd, &st) || st.st_size < 22) { if (fd >= 0) close(fd); unlink(tmp); reply_err(400, "That's not a saves backup from this console"); return; }
    size_t n = st.st_size;
    uint8_t *z = mmap(0, n, PROT_READ, MAP_PRIVATE, fd, 0); close(fd);
    if (z == MAP_FAILED) { unlink(tmp); reply_err(500, "Can't read the backup"); return; }
    long eo = -1; for (long i = (long)n - 22; i >= 0 && i >= (long)n - 22 - 65535; i--) if (rd32(z + i) == 0x06054b50) { eo = i; break; }
    if (eo < 0) { munmap(z, n); unlink(tmp); reply_err(400, "That's not a saves backup from this console"); return; }
    unsigned cnt = rd16(z + eo + 10); uint32_t cdo = rd32(z + eo + 16); int ok = 0, skip = 0;
    crc_init();
    for (unsigned i = 0; i < cnt && cdo + 46 <= n; i++) {
        const uint8_t *c = z + cdo; if (rd32(c) != 0x02014b50) break;
        unsigned meth = rd16(c + 10), nl = rd16(c + 28), xl = rd16(c + 30), cl = rd16(c + 32); uint32_t crc = rd32(c + 16), csz = rd32(c + 20), lo = rd32(c + 42);
        char name[700]; snprintf(name, sizeof name, "%.*s", (int)(nl < 699 ? nl : 699), (const char *)c + 46); cdo += 46 + nl + xl + cl;
        const char *dir = 0, *fn = 0;
        for (unsigned k = 0; k < sizeof ZMAP / sizeof ZMAP[0]; k++) if (!strncmp(name, ZMAP[k].z, strlen(ZMAP[k].z))) { dir = ZMAP[k].dir; fn = name + strlen(ZMAP[k].z); }
        if (!dir || !safe_name(fn) || meth != 0 || lo + 30 > n) { skip++; continue; }
        const uint8_t *L = z + lo; if (rd32(L) != 0x04034b50) { skip++; continue; }
        size_t data = lo + 30 + rd16(L + 26) + rd16(L + 28); if (data + csz > n || crc_upd(0, z + data, csz) != crc) { skip++; continue; }
        mkdir(dir, 0777); char dst[900], t2[920]; snprintf(dst, sizeof dst, "%s/%s", dir, fn); snprintf(t2, sizeof t2, "%s.tmp", dst);
        int o = open(t2, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (o < 0) { skip++; continue; }
        int w = write(o, z + data, csz) == (ssize_t)csz && !fsync(o); close(o);
        if (w && !rename(t2, dst)) ok++; else { unlink(t2); skip++; }
    }
    munmap(z, n); unlink(tmp); sync(); mark_changed();
    char m[80]; snprintf(m, sizeof m, "{\"ok\":true,\"restored\":%d,\"skipped\":%d}", ok, skip); reply_json(ok || !skip ? 200 : 400, m);
}

/* ---------------- 入口：fkds_webd 在子进程里调 ---------------- */
/* ---------------- BIOS（41）：/boot/fkds/bios，单屏模拟器的 SYSTEM_DIRECTORY ----------------
   PS1（pcsx_rearmed）：没有 BIOS 也能用内置的 HLE 跑大多数游戏；有真 BIOS 兼容性更好、能看开机画面。512 KB。
   GBA（gpsp）：gba_bios.bin，16 KB，没有就用内置的替代 BIOS。
   上传时按大小认平台，MD5 对上已知版本就改成模拟器找的标准名字；大小不对直接拒绝。 */
#define BIOS FM_ROOT "/bios"
/* 42：网页不再给固定的"位"，有什么列什么。这张表只用来认版本、改成模拟器找的名字。认不出来的照样能用（PS1 找不到标准名会用任意 512 KB 文件）。 */
static const struct { const char *file, *plat, *label, *md5; } BS[] = {
    { "scph5500.bin",     "PS1", "SCPH-5500 · Japan v3.0",          "8dd7d5296a650fac7319bce665a6a53c" },
    { "scph5501.bin",     "PS1", "SCPH-5501 · North America v3.0",  "490f666e1afb15b7362b406ed1cea246" },
    { "scph5502.bin",     "PS1", "SCPH-5502 · Europe v3.0",         "32736f17079d0b2b7024407c39bd3050" },
    { "scph1001.bin",     "PS1", "SCPH-1001 · North America v2.2",  "924e392ed05558ffdb115408c263dccf" },
    { "scph7001.bin",     "PS1", "SCPH-7001 · North America v4.1",  "1e68c231d0896b7eadcad1d7d8e76129" },
    { "scph101.bin",      "PS1", "SCPH-101 · PS one v4.5",          "6e3735ff4c7dc899ee98981385f6f3d0" },
    { "psxonpsp660.bin",  "PS1", "PSP PS1 BIOS (6.60)",             "c53ca5908936d412331790f4426c6c33" },
    { "gba_bios.bin",     "GBA", "Game Boy Advance BIOS",           "a860e8c0b6d573d191e4ec7db1b1e4f6" },
    { "syscard3.pce",     "PCE", "Super CD-ROM2 System Card 3.0",   "38179df8f4ac870017db21ebcbf53114" },   /* 51：PC Engine CD 游戏要它（卡带游戏不用） */
    { "lynxboot.img",     "LYNX", "Atari Lynx boot ROM",            "fcd403db69f54290b51035d82f835e7b" },   /* 51：可选，没有就用 handy 内置的替代 */
};
#define NBS ((int)(sizeof BS / sizeof BS[0]))
/* MD5（RFC 1321） */
static void md5(const uint8_t *msg, size_t len, char out[33]) {
    static const uint32_t K[64] = {
        0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
        0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
        0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
        0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391 };
    static const uint8_t R[64] = { 7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22, 5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20, 4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23, 6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21 };
    uint32_t h[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
    size_t nb = (len + 8) / 64 + 1; uint8_t blk[64];
    for (size_t bi = 0; bi < nb; bi++) {
        for (int j = 0; j < 64; j++) { size_t o = bi * 64 + j; blk[j] = o < len ? msg[o] : o == len ? 0x80 : 0; }
        if (bi == nb - 1) { uint64_t bits = (uint64_t)len * 8; for (int j = 0; j < 8; j++) blk[56 + j] = bits >> (8 * j); }
        uint32_t M[16]; for (int j = 0; j < 16; j++) M[j] = rd32(blk + 4 * j);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; i++) {
            uint32_t f; int g;
            if (i < 16) { f = (b & c) | (~b & d); g = i; } else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
            else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; } else { f = c ^ (b | ~d); g = (7 * i) & 15; }
            uint32_t t = d; d = c; c = b; uint32_t x = a + f + K[i] + M[g]; b = b + (x << R[i] | x >> (32 - R[i])); a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    }
    for (int i = 0; i < 16; i++) sprintf(out + 2 * i, "%02x", (h[i / 4] >> (8 * (i % 4))) & 255);
}
static int file_md5(const char *p, char out[33]) {
    int fd = open(p, O_RDONLY); if (fd < 0) return -1; struct stat st; fstat(fd, &st);
    if (st.st_size <= 0 || st.st_size > (1 << 20)) { close(fd); return -1; }
    uint8_t *m = mmap(0, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd); if (m == MAP_FAILED) return -1;
    md5(m, st.st_size, out); munmap(m, st.st_size); return 0;
}
static const char *bios_plat(long long sz) { return sz == 524288 ? "PS1" : sz == 16384 ? "GBA" : sz == 262144 ? "PCE" : sz == 512 ? "LYNX" : ""; }
/* pcsx_rearmed 按这个顺序找，都没有才用任意 512 KB 文件 */
static const char *PSX_ORDER[] = { "scph5500.bin", "scph5501.bin", "scph5502.bin", "psxonpsp660.bin", "scph101.bin", "scph7001.bin", "scph1001.bin" };
static void fm_bios(void) {
    struct dirent **nl; int n = scandir(BIOS, &nl, 0, alphasort); if (n < 0) n = 0;
    const char *use_ps1 = 0; int n512 = 0;
    for (int o = 0; o < (int)(sizeof PSX_ORDER / sizeof *PSX_ORDER) && !use_ps1; o++)
        for (int k = 0; k < n; k++) if (!strcasecmp(nl[k]->d_name, PSX_ORDER[o])) { use_ps1 = nl[k]->d_name; break; }
    for (int k = 0; k < n; k++) { char p[800]; snprintf(p, sizeof p, BIOS "/%s", nl[k]->d_name); if (nl[k]->d_name[0] != '.' && fsize(p) == 524288) { n512++; if (!use_ps1 && n512 == 1) use_ps1 = nl[k]->d_name; } }
    /* 标准名一定会被用；没有标准名、只有一个 512 KB 文件时也一定是它；有好几个就说不准用哪个 */
    int named = 0; for (int o = 0; o < (int)(sizeof PSX_ORDER / sizeof *PSX_ORDER); o++) if (use_ps1 && !strcasecmp(use_ps1, PSX_ORDER[o])) named = 1;
    int ps1_sure = use_ps1 && (named || n512 == 1);
    sbuf s = { 0 }; sb_puts(&s, "{\"files\":["); int first = 1;
    for (int k = 0; k < n; k++) {
        const char *f = nl[k]->d_name; char p[800]; snprintf(p, sizeof p, BIOS "/%s", f); struct stat st;
        if (f[0] != '.' && !stat(p, &st) && S_ISREG(st.st_mode)) {
            const char *plat = bios_plat(st.st_size), *label = ""; char m[33] = "";
            if (plat[0] && !file_md5(p, m)) for (int i = 0; i < NBS; i++) if (!strcmp(m, BS[i].md5)) label = BS[i].label;
            int inuse = !strcmp(plat, "PS1") ? (ps1_sure && use_ps1 == f) : !strcmp(plat, "GBA") ? !strcasecmp(f, "gba_bios.bin") :
                        !strcmp(plat, "PCE") ? !strcasecmp(f, "syscard3.pce") : !strcmp(plat, "LYNX") ? !strcasecmp(f, "lynxboot.img") : 0;
            sb_printf(&s, "%s{\"f\":", first ? "" : ","); sb_json(&s, f);
            sb_printf(&s, ",\"plat\":\"%s\",\"size\":%lld,\"label\":", plat, (long long)st.st_size); sb_json(&s, label);
            sb_printf(&s, ",\"inuse\":%s}", inuse ? "true" : "false"); first = 0;
        }
    }
    for (int k = 0; k < n; k++) free(nl[k]);
    if (n > 0) free(nl);
    sb_printf(&s, "],\"ps1many\":%s}", n512 > 1 && !ps1_sure ? "true" : "false"); reply_json(200, s.b); free(s.b);
}
static void fm_biosup(const char *q) {
    char name[256], rep[4]; qparam(q, "name", name, sizeof name); qparam(q, "replace", rep, sizeof rep);
    char *sl = strrchr(name, '/'); if (sl) memmove(name, sl + 1, strlen(sl));
    if (!safe_name(name)) { drain_body(); reply_err(400, "Bad file name"); return; }
    if (!bios_plat(body_left)[0]) { drain_body(); reply_err(415, "This doesn't look like a BIOS: PlayStation 512 KB, Game Boy Advance 16 KB, PC Engine System Card 256 KB, Lynx 512 bytes"); return; }
    mkdir(BIOS, 0777);
    char tmp[400], err[128] = ""; snprintf(tmp, sizeof tmp, BIOS "/.bios-%d.tmp", (int)getpid());
    if (body_to_file(tmp, err, sizeof err)) { drain_body(); reply_err(500, err); return; }
    char m[33] = ""; file_md5(tmp, m);
    const char *canon = 0, *region = ""; for (int i = 0; i < NBS; i++) if (!strcmp(m, BS[i].md5)) { canon = BS[i].file; region = BS[i].label; }
    char fin[256]; if (canon) snprintf(fin, sizeof fin, "%s", canon); else { snprintf(fin, sizeof fin, "%s", name); for (char *c = fin; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32; }
    const char *plat = bios_plat(fsize(tmp));
    if (!canon && !strcmp(plat, "GBA")) snprintf(fin, sizeof fin, "gba_bios.bin");      /* gpsp 只认这一个名字 */
    if (!canon && !strcmp(plat, "PCE")) snprintf(fin, sizeof fin, "syscard3.pce");      /* beetle-pce-fast 默认找 System Card 3 */
    if (!canon && !strcmp(plat, "LYNX")) snprintf(fin, sizeof fin, "lynxboot.img");     /* handy 只认这一个名字 */
    char dst[400]; snprintf(dst, sizeof dst, BIOS "/%s", fin);
    if (exists(dst) && strcmp(rep, "1")) { unlink(tmp); sbuf s = { 0 }; sb_puts(&s, "{\"exists\":true,\"as\":"); sb_json(&s, fin); sb_puts(&s, "}"); reply_json(409, s.b); free(s.b); return; }
    if (rename(tmp, dst)) { unlink(tmp); reply_err(500, "Can't write to the SD card"); return; }
    dir_sync(BIOS);
    sbuf s = { 0 }; sb_puts(&s, "{\"ok\":true,\"as\":"); sb_json(&s, fin);
    sb_printf(&s, ",\"plat\":\"%s\",\"known\":%s,\"label\":\"%s\"}", plat, canon ? "true" : "false", region); reply_json(200, s.b); free(s.b);
}
static void fm_biosdel(const char *q) {
    char f[256]; qparam(q, "f", f, sizeof f);
    if (!safe_name(f)) { reply_err(400, "Bad file name"); return; }
    char p[400]; snprintf(p, sizeof p, BIOS "/%s", f);
    if (unlink(p)) { reply_err(404, "Not found"); return; }
    dir_sync(BIOS); reply_ok();
}

/* ---------------- 46：单个游戏的存档管理 ----------------
   k = game（游戏自己的存档：NDS /opt/fkds/drastic/backup/<B>.dsv，其他 /boot/fkds/saves/<B>.srm）
       1 2 3 4（存档位）、auto（退出时的自动存档 = 位 0）、hist（游戏存档的历史版本，v = 文件名）
   GET  /fm/saveinfo?p=&f=            这个游戏 6 项存档 + 历史版本（JSON）
   GET  /fm/save?p=&f=&k=[&v=]        下载一项
   GET  /fm/savethumb?p=&f=&k=        存档位缩略图（BMP）
   POST /fm/saveput?p=&f=&k=[&force=1]  替换（请求体是文件）；游戏存档替换前先备份一份
   POST /fm/savedel?p=&f=&k=          删除；游戏存档删除前先备份一份
   POST /fm/saverestore?p=&f=&v=      把游戏存档恢复成某个历史版本（恢复前也备份当前的） */
static int save_key(const char *k) { if (!strcmp(k, "game")) return -2; if (!strcmp(k, "hist")) return -3; if (!strcmp(k, "auto")) return 0; if (k[0] >= '1' && k[0] <= '4' && !k[1]) return k[0] - '0'; return -9; }
static void slot_path(const char *F, int slot, const char *ext, char *out, size_t n) { snprintf(out, n, STATES "/%s.%d.%s", F, slot, ext); }
static int save_target(const char *q, int *pi, char *F, size_t fn, int *slot, char *path, size_t pn) {
    char P[16], K[8]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, fn); qparam(q, "k", K, sizeof K);
    *pi = plat_by_id(P); char gp[800];
    if (*pi < 0 || game_path(*pi, F, gp, sizeof gp)) { reply_err(404, "Game not found"); return -1; }
    *slot = save_key(K); if (*slot == -9) { reply_err(400, "Unknown save"); return -1; }
    if (*slot == -2) sh_game_save(PL[*pi].id[0] == 'N' && PL[*pi].id[1] == 'D', F, path, pn);
    else if (*slot >= 0) slot_path(F, *slot, "dss", path, pn);
    else { char v[80], d[700]; qparam(q, "v", v, sizeof v); if (!v[0] || strchr(v, '/') || v[0] == '.') { reply_err(400, "Bad version"); return -1; } sh_dir(F, d, sizeof d); snprintf(path, pn, "%s/%s", d, v); }
    return 0;
}
static int is_nds(int pi) { return !strcmp(PL[pi].id, "NDS"); }
static void fm_saveinfo(const char *q) {
    char P[16], F[512]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F);
    int pi = plat_by_id(P); char gp[800];
    if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "Game not found"); return; }
    sbuf s = { 0 }; char p[800]; struct stat st;
    sh_game_save(is_nds(pi), F, p, sizeof p);
    sb_printf(&s, "{\"busy\":%s,\"ext\":\"%s\",\"items\":[", game_running() ? "true" : "false", is_nds(pi) ? "dsv" : "srm");
    int have = !stat(p, &st) && st.st_size > 0;
    sb_printf(&s, "{\"k\":\"game\",\"has\":%s,\"size\":%lld,\"mtime\":%lld}", have ? "true" : "false", have ? (long long)st.st_size : 0, have ? (long long)st.st_mtime : 0);
    static const char *KS[] = { "1", "2", "3", "4", "auto" };
    for (int i = 0; i < 5; i++) {
        int sl = i < 4 ? i + 1 : 0; slot_path(F, sl, "dss", p, sizeof p);
        have = !stat(p, &st) && st.st_size > 0; long long sz = have ? st.st_size : 0, mt = have ? st.st_mtime : 0;
        char ip[800], line[64]; slot_path(F, sl, "info", ip, sizeof ip); int play = -1, bk = 0, up = 0;
        FILE *f = fopen(ip, "r"); if (f) { while (fgets(line, sizeof line, f)) { if (!strncmp(line, "play ", 5)) play = atoi(line + 5); if (!strncmp(line, "bk 1", 4)) bk = 1; if (!strncmp(line, "up 1", 4)) up = 1; } fclose(f); }
        slot_path(F, sl, "thumb", ip, sizeof ip); int th = !access(ip, R_OK);
        sb_printf(&s, ",{\"k\":\"%s\",\"has\":%s,\"size\":%lld,\"mtime\":%lld,\"play\":%d,\"old\":%s,\"uploaded\":%s,\"thumb\":%s}", KS[i], have ? "true" : "false", sz, mt, play,
                  have && is_nds(pi) && !bk && !up ? "true" : "false", up ? "true" : "false", th && have ? "true" : "false");
    }
    sb_puts(&s, "],\"hist\":[");
    char names[SH_KEEP + 8][64]; int n = sh_list(F, names, SH_KEEP + 8); char d[700]; sh_dir(F, d, sizeof d);
    for (int i = 0; i < n; i++) { snprintf(p, sizeof p, "%s/%s", d, names[i]); if (stat(p, &st)) continue; sb_printf(&s, "%s{\"v\":", i ? "," : ""); sb_json(&s, names[i]); sb_printf(&s, ",\"size\":%lld,\"mtime\":%lld}", (long long)st.st_size, (long long)st.st_mtime); }
    sb_puts(&s, "]}"); reply_json(200, s.b); free(s.b);
}
static void fm_save_get(const char *q) {
    int pi, slot; char F[512], p[800]; if (save_target(q, &pi, F, sizeof F, &slot, p, sizeof p)) return;
    int fd = open(p, O_RDONLY); if (fd < 0) { reply_err(404, "No such save"); return; }
    struct stat st; fstat(fd, &st);
    char B[512]; base_of(F, B, sizeof B); char dn[700];
    if (slot == -2) snprintf(dn, sizeof dn, "%s.%s", B, is_nds(pi) ? "dsv" : "srm");
    else if (slot == -3) { char v[80]; qparam(q, "v", v, sizeof v); snprintf(dn, sizeof dn, "%s (%s)", B, v); }
    else if (slot == 0) snprintf(dn, sizeof dn, "%s - auto.dss", B); else snprintf(dn, sizeof dn, "%s - slot %d.dss", B, slot);
    sbuf h = { 0 }; char enc[2200]; size_t o = 0;                         /* RFC 5987 文件名（中文） */
    for (const unsigned char *c = (const unsigned char *)dn; *c && o + 4 < sizeof enc; c++) { if (isalnum(*c) || strchr("-._~", *c)) enc[o++] = *c; else o += snprintf(enc + o, sizeof enc - o, "%%%02X", *c); }
    enc[o] = 0;
    sb_printf(&h, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %lld\r\nContent-Disposition: attachment; filename=\"save.bin\"; filename*=UTF-8''%s\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", (long long)st.st_size, enc);
    wall(h.b, h.n); free(h.b);
    static char b[65536]; ssize_t r; while ((r = read(fd, b, sizeof b)) > 0) wall(b, r); close(fd);
}
static void fm_savethumb(const char *q) {
    int pi, slot; char F[512], p[800]; if (save_target(q, &pi, F, sizeof F, &slot, p, sizeof p)) return;
    if (slot < 0) { reply_err(400, "No picture"); return; }
    slot_path(F, slot, "thumb", p, sizeof p);
    FILE *f = fopen(p, "rb"); static uint8_t t[128 * 96 * 3]; if (!f) { reply_err(404, "No picture"); return; }
    int ok = fread(t, 1, sizeof t, f) == sizeof t; fclose(f); if (!ok) { reply_err(404, "No picture"); return; }
    static uint8_t bmp[54 + sizeof t]; memset(bmp, 0, 54);                 /* 24 位 BMP，自下而上，BGR */
    bmp[0] = 'B'; bmp[1] = 'M'; le32(bmp + 2, sizeof bmp); le32(bmp + 10, 54); le32(bmp + 14, 40); le32(bmp + 18, 128); le32(bmp + 22, 96); le16(bmp + 26, 1); le16(bmp + 28, 24); le32(bmp + 34, sizeof t);
    for (int y = 0; y < 96; y++) for (int x = 0; x < 128; x++) { const uint8_t *s = t + 3 * (y * 128 + x); uint8_t *d = bmp + 54 + 3 * ((95 - y) * 128 + x); d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; }
    reply(200, "image/bmp", bmp, sizeof bmp);
}
static int pow2(long long v) { return v > 0 && !(v & (v - 1)); }
static const char DSV_TAIL[] = "|-DESMUME SAVE-|";
static void fm_saveput(const char *q) {
    int pi, slot; char F[512], p[800]; if (save_target(q, &pi, F, sizeof F, &slot, p, sizeof p)) { drain_body(); return; }
    char force[4]; qparam(q, "force", force, sizeof force);
    if (slot == -3) { drain_body(); reply_err(400, "Use restore for earlier versions"); return; }
    if (game_running()) { drain_body(); reply_err(409, "Quit the game on the console first"); return; }
    long long len = body_left, cur = fsize(p);
    if (len <= 0 || len > (64LL << 20)) { drain_body(); reply_err(413, "That file is too big for a save"); return; }
    if (slot == -2 && len > (8LL << 20)) { drain_body(); reply_err(413, "That file is too big for a game save"); return; }
    char tmp[820]; snprintf(tmp, sizeof tmp, "%s.upload", p);
    { char d[800]; parent_of(p, d, sizeof d); mkdir(d, 0777); }
    char err[128] = ""; if (body_to_file(tmp, err, sizeof err)) { drain_body(); reply_err(500, err); return; }
    if (slot == -2 && is_nds(pi)) {                                        /* DraStic 的 .dsv = 原始存档 + 122 字节 DeSmuME 尾巴 */
        int fd = open(tmp, O_RDONLY); char tail[16] = { 0 }; if (fd >= 0) { if (pread(fd, tail, 16, len - 16) != 16) memset(tail, 0, 16); close(fd); }
        int has_footer = len > 122 && !memcmp(tail, DSV_TAIL, 16) && pow2(len - 122);
        if (!has_footer && pow2(len)) {                                    /* 别的模拟器 / 烧录卡导出的原始 .sav：借现在这个 .dsv 的尾巴（大小一样时） */
            char ft[122]; int ok = 0; int cf = open(p, O_RDONLY);
            if (cf >= 0) { ok = cur == len + 122 && pread(cf, ft, 122, len) == 122 && !memcmp(ft + 106, DSV_TAIL, 16); close(cf); }
            if (!ok) { unlink(tmp); reply_err(415, "This is a raw save without the DraStic ending. It can only replace a save of the same size - play the game once and save, then try again"); return; }
            int wf = open(tmp, O_WRONLY | O_APPEND); int w = wf >= 0 && write(wf, ft, 122) == 122 && !fsync(wf); if (wf >= 0) close(wf);
            if (!w) { unlink(tmp); reply_err(500, "Can't write to the SD card"); return; }
            len += 122;
        } else if (!has_footer) { unlink(tmp); reply_err(415, "This doesn't look like a DS save (.dsv or .sav)"); return; }
        if (cur > 0 && cur != len && strcmp(force, "1")) { unlink(tmp); sbuf s = { 0 }; sb_printf(&s, "{\"sizemismatch\":true,\"cur\":%lld,\"new\":%lld}", cur, len); reply_json(409, s.b); free(s.b); return; }
    } else if (slot == -2 && cur > 0 && cur != len && strcmp(force, "1")) {
        unlink(tmp); sbuf s = { 0 }; sb_printf(&s, "{\"sizemismatch\":true,\"cur\":%lld,\"new\":%lld}", cur, len); reply_json(409, s.b); free(s.b); return;
    }
    if (slot == -2) sh_backup(F, p);                                       /* 替换前把现在的存一份 */
    if (rename(tmp, p)) { unlink(tmp); reply_err(500, "Can't write to the SD card"); return; }
    if (slot >= 0) {                                                       /* 存档位：缩略图不再对得上，删掉；标记成"网页传上来的"（启动器读之前会提醒） */
        char ip[800]; slot_path(F, slot, "thumb", ip, sizeof ip); unlink(ip);
        slot_path(F, slot, "info", ip, sizeof ip); write_small(ip, "play 0\nup 1\n");
    }
    { char d[800]; parent_of(p, d, sizeof d); dir_sync(d); } sync();
    reply_ok();
}
static void fm_savedel(const char *q) {
    int pi, slot; char F[512], p[800]; if (save_target(q, &pi, F, sizeof F, &slot, p, sizeof p)) return;
    if (game_running()) { reply_err(409, "Quit the game on the console first"); return; }
    if (slot == -3) { if (unlink(p)) { reply_err(404, "No such save"); return; } reply_ok(); return; }
    if (slot == -2) { sh_backup(F, p); if (unlink(p) && errno != ENOENT) { reply_err(500, "Can't delete"); return; } }
    else { static const char *E[] = { "dss", "thumb", "info" }; for (int i = 0; i < 3; i++) { char x[800]; slot_path(F, slot, E[i], x, sizeof x); unlink(x); } }
    sync(); reply_ok();
}
static void fm_saverestore(const char *q) {
    char P[16], F[512], v[80]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F); qparam(q, "v", v, sizeof v);
    int pi = plat_by_id(P); char gp[800], p[800];
    if (pi < 0 || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "Game not found"); return; }
    if (game_running()) { reply_err(409, "Quit the game on the console first"); return; }
    sh_game_save(is_nds(pi), F, p, sizeof p);
    { char d[800]; parent_of(p, d, sizeof d); mkdir(d, 0777); }
    if (sh_restore(F, v, p)) { reply_err(404, "That version is gone"); return; }
    sync(); reply_ok();
}

/* ---------------- 48：NDS 游戏自带的标题和图标（和启动器 lib.c 的 nds_banner 同一套规则） ----------------
   标题：英文 → 日文 → 中文（banner v2 起）→ 韩文（v3），每个 128 个 UTF-16 字，第三行是发行商，只取前两行。
   文件名里有中日韩字 = 用户自己起的名字，启动器优先显示文件名，网页也一样。 */
static int u8_has_cjk(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) { if (*p >= 0xE2 && *p < 0xF0) { unsigned cp = (p[0] & 15) << 12 | (p[1] & 63) << 6 | (p[2] & 63); if (cp >= 0x2E80) return 1; p += 3; } else if (*p >= 0xF0) return 1; else p += *p >= 0xC0 ? 2 : 1; }
    return 0;
}
static void u16_to_u8(const uint8_t *s, int nchar, char *out, int outn) {
    int o = 0;
    for (int i = 0; i < nchar; i++) {
        unsigned c = s[2 * i] | (s[2 * i + 1] << 8); if (!c) break;
        if (c < 0x80) { if (o + 1 >= outn) break; out[o++] = (char)c; }
        else if (c < 0x800) { if (o + 2 >= outn) break; out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
        else { if (o + 3 >= outn) break; out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
    }
    out[o] = 0;
}
/* 读 banner：title（可为 NULL）、icon（32×32 RGBA，可为 NULL）。返回 0 = 有 banner */
static int nds_banner(const char *path, char *title, int tn, uint8_t *icon) {
    int fd = open(path, O_RDONLY); if (fd < 0) return -1;
    uint8_t h[0x70]; static uint8_t b[0xA40];
    if (pread(fd, h, sizeof h, 0) != (ssize_t)sizeof h) { close(fd); return -1; }
    uint32_t off = h[0x68] | h[0x69] << 8 | h[0x6A] << 16 | (uint32_t)h[0x6B] << 24;
    memset(b, 0, sizeof b);
    ssize_t got = off ? pread(fd, b, sizeof b, off) : -1; close(fd);
    if (got < 0x840) return -1;
    if (icon) {
        uint8_t pal[16][4];
        for (int i = 0; i < 16; i++) { unsigned c = b[0x220 + 2 * i] | b[0x221 + 2 * i] << 8; int r = (c & 31) << 3, g = (c >> 5 & 31) << 3, bl = (c >> 10 & 31) << 3; pal[i][0] = r | r >> 5; pal[i][1] = g | g >> 5; pal[i][2] = bl | bl >> 5; pal[i][3] = i ? 255 : 0; }
        for (int t = 0; t < 16; t++) for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
            uint8_t v = b[0x20 + t * 32 + y * 4 + x / 2]; int idx = x & 1 ? v >> 4 : v & 15;
            memcpy(icon + 4 * (((t / 4) * 8 + y) * 32 + (t % 4) * 8 + x), pal[idx], 4);
        }
    }
    if (title) {
        title[0] = 0; unsigned ver = b[0] | b[1] << 8;
        static const int SLOT[4] = { 0x340, 0x240, 0x840, 0x940 };
        for (int k = 0; k < 4 && !title[0]; k++) {
            if ((k == 2 && ver < 2) || (k == 3 && ver < 3)) continue;
            char t[400]; u16_to_u8(b + SLOT[k], 128, t, sizeof t);
            char *l1 = t, *l2 = strchr(t, '\n'), *l3 = 0;
            if (l2) { *l2++ = 0; l3 = strchr(l2, '\n'); if (l3) *l3++ = 0; }
            if (*l1) { if (l3 && *l2) snprintf(title, tn, "%s %s", l1, l2); else snprintf(title, tn, "%s", l1); }
        }
    }
    return 0;
}
/* PNG（RGBA，不压缩：zlib 的 stored 块） */
static uint32_t adler(const uint8_t *d, size_t n) { uint32_t a = 1, b = 0; while (n--) { a = (a + *d++) % 65521; b = (b + a) % 65521; } return b << 16 | a; }
static void png_chunk(sbuf *s, const char *type, const uint8_t *d, uint32_t n) {
    uint8_t h[8] = { n >> 24, n >> 16, n >> 8, n, type[0], type[1], type[2], type[3] }; sb_add(s, (const char *)h, 8); if (n) sb_add(s, (const char *)d, n);
    uint32_t c = crc_upd(0, h + 4, 4); c = crc_upd(c, d, n); uint8_t t[4] = { c >> 24, c >> 16, c >> 8, c }; sb_add(s, (const char *)t, 4);
}
static void fm_icon(const char *q) {
    char P[16], F[512]; qparam(q, "p", P, sizeof P); qparam(q, "f", F, sizeof F);
    int pi = plat_by_id(P); char gp[800];
    if (pi < 0 || strcmp(PL[pi].id, "NDS") || game_path(pi, F, gp, sizeof gp)) { reply_err(404, "No icon"); return; }
    static uint8_t ic[32 * 32 * 4]; if (nds_banner(gp, 0, 0, ic)) { reply_err(404, "No icon"); return; }
    crc_init();
    static uint8_t raw[32 * (1 + 32 * 4)]; for (int y = 0; y < 32; y++) { raw[y * 129] = 0; memcpy(raw + y * 129 + 1, ic + y * 128, 128); }
    sbuf z = { 0 }; uint8_t zh[2] = { 0x78, 0x01 }; sb_add(&z, (const char *)zh, 2);
    uint32_t n = sizeof raw; uint8_t bh[5] = { 1, n & 255, n >> 8, ~n & 255, (~n >> 8) & 255 }; sb_add(&z, (const char *)bh, 5); sb_add(&z, (const char *)raw, n);
    uint32_t a = adler(raw, n); uint8_t at[4] = { a >> 24, a >> 16, a >> 8, a }; sb_add(&z, (const char *)at, 4);
    sbuf s = { 0 }; sb_add(&s, "\x89PNG\r\n\x1a\n", 8);
    uint8_t ih[13] = { 0, 0, 0, 32, 0, 0, 0, 32, 8, 6, 0, 0, 0 }; png_chunk(&s, "IHDR", ih, 13);
    png_chunk(&s, "IDAT", (const uint8_t *)z.b, z.n); png_chunk(&s, "IEND", 0, 0);
    reply(200, "image/png", s.b, s.n); free(z.b); free(s.b);
}

/* ---------------- 59（F26）：网页升级系统 ----------------
   更新包（.tgz，里面一个 fkds-update-NN 或 fkds-lilvo-xxx 目录 + install.sh）存到 ext4 的 UPD/upload.tgz，
   交给 fkds-sysupdate 在后台检查、解开、运行 install.sh（setsid，网页服务关掉也不影响）。
   进度：UPD/state 第一行 = idle / checking / installing / done / failed，第二行 = 给人看的说明；日志 UPD/log.txt。 */
#define UPD "/var/lib/fkds/update"
static void slurp_small(const char *p, char *out, size_t n, int tail) {
    out[0] = 0; int fd = open(p, O_RDONLY); if (fd < 0) return;
    struct stat st; if (tail && !fstat(fd, &st) && st.st_size > (off_t)n - 1) lseek(fd, st.st_size - (off_t)(n - 1), SEEK_SET);
    ssize_t r = read(fd, out, n - 1); close(fd); out[r > 0 ? r : 0] = 0;
}
static int upd_busy(void) {
    char st[256]; slurp_small(UPD "/state", st, sizeof st, 0);
    if (strncmp(st, "checking", 8) && strncmp(st, "installing", 10)) return 0;
    struct stat t; if (!stat(UPD "/state", &t) && time(0) - t.st_mtime > 900) return 0;     /* 15 分钟没动静：当成卡住了，允许重来 */
    return 1;
}
static void fm_sysinfo(void) {
    static char ver[256], st[512], lg[8192], hi[2048];
    slurp_small("/opt/fkds/etc/version", ver, sizeof ver, 0); ver[strcspn(ver, "\n")] = 0;
    slurp_small(UPD "/state", st, sizeof st, 0); char *msg = strchr(st, '\n'); if (msg) { *msg++ = 0; msg[strcspn(msg, "\n")] = 0; } else msg = "";
    /* 装完、已经重启过：不再显示"重启"按钮 */
    if (!strcmp(st, "done") || !strcmp(st, "failed")) { struct stat t; double up = 0; FILE *u = fopen("/proc/uptime", "r"); if (u) { if (fscanf(u, "%lf", &up) != 1) up = 0; fclose(u); }
        if (up > 0 && !stat(UPD "/state", &t) && t.st_mtime < time(0) - (time_t)up) { snprintf(st, sizeof st, "idle"); msg = ""; } }
    slurp_small(UPD "/log.txt", lg, sizeof lg, 1); slurp_small(UPD "/history.txt", hi, sizeof hi, 1);
    sbuf b = { 0 };
    sb_puts(&b, "{\"version\":"); sb_json(&b, ver[0] ? ver : "LILVO (before 1.0)");
    sb_puts(&b, ",\"state\":"); sb_json(&b, st[0] ? st : "idle");
    sb_puts(&b, ",\"msg\":"); sb_json(&b, msg);
    sb_puts(&b, ",\"busy\":"); sb_puts(&b, upd_busy() ? "true" : "false");
    sb_puts(&b, ",\"log\":"); sb_json(&b, lg);
    sb_puts(&b, ",\"history\":"); sb_json(&b, hi);
    sb_puts(&b, "}"); reply_json(200, b.b); free(b.b);
}
static void fm_sysupdate(const char *q) {
    char name[256]; qparam(q, "name", name, sizeof name);
    size_t L = strlen(name);
    if (!(L > 4 && !strcasecmp(name + L - 4, ".tgz")) && !(L > 7 && !strcasecmp(name + L - 7, ".tar.gz"))) { drain_body(); reply_err(400, "That's not an update package (it should end in .tgz)"); return; }
    if (upd_busy()) { drain_body(); reply_err(409, "An update is already being installed"); return; }
    if (game_running()) { drain_body(); reply_err(409, "Quit the game on the console first"); return; }
    if (body_left > (300LL << 20)) { drain_body(); reply_err(413, "That package is too big"); return; }
    mkdir("/var/lib/fkds", 0755); mkdir(UPD, 0755);
    char err[128] = "";
    if (body_to_file(UPD "/upload.tgz", err, sizeof err)) { drain_body(); reply_err(500, err); return; }
    { FILE *n = fopen(UPD "/name", "w"); if (n) { fprintf(n, "%s\n", name); fclose(n); } }
    FILE *f = fopen(UPD "/state.tmp", "w"); if (f) { fprintf(f, "checking\nChecking %s\n", name); fclose(f); rename(UPD "/state.tmp", UPD "/state"); }
    if (system("setsid " FM_BIN "/fkds-sysupdate " UPD "/upload.tgz < /dev/null > /dev/null 2>&1 &")) {}
    reply_ok();
}
/* 69：电池。/fm/battery = fkds_keyd 写的 /run/fkds/battery（key=value 原样转成 JSON 字符串）+ 记录文件列表；
   /fm/batlog?name= = 一个记录文件（CSV） */
#define BATLOG_DIR "/var/lib/fkds/battery"
static int batlog_name_ok(const char *n) {
    size_t l = strlen(n); if (l < 5 || l > 60 || strcmp(n + l - 4, ".csv")) return 0;
    for (const char *p = n; *p; p++) if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_' && *p != '.') return 0;
    return n[0] != '.';
}
static int str_rcmp(const void *a, const void *b) { return strcmp(*(char *const *)b, *(char *const *)a); }
static void fm_battery(void) {
    static char live[2048]; slurp_small("/run/fkds/battery", live, sizeof live, 0);
    struct stat st; int fresh = !stat("/run/fkds/battery", &st) && st.st_mtime > time(0) - 15;
    sbuf b = { 0 }; sb_puts(&b, "{\"live\":{");
    int first = 1; char *save, *l = strtok_r(live, "\n", &save);
    while (l) { char *e = strchr(l, '='); if (e) { *e = 0; if (!first) sb_puts(&b, ","); first = 0; sb_json(&b, l); sb_puts(&b, ":"); sb_json(&b, e + 1); } l = strtok_r(0, "\n", &save); }
    sb_printf(&b, "},\"fresh\":%s,\"logs\":[", fresh ? "true" : "false");
    DIR *d = opendir(BATLOG_DIR); char *v[64]; int n = 0;
    if (d) { struct dirent *e; while ((e = readdir(d)) && n < 64) if (batlog_name_ok(e->d_name)) v[n++] = strdup(e->d_name); closedir(d); }
    qsort(v, n, sizeof *v, str_rcmp);                             /* 新的在前 */
    for (int i = 0; i < n; i++) {
        char p[256]; snprintf(p, sizeof p, BATLOG_DIR "/%s", v[i]); struct stat t; long long sz = stat(p, &t) ? 0 : (long long)t.st_size;
        sb_printf(&b, "%s{\"name\":", i ? "," : ""); sb_json(&b, v[i]); sb_printf(&b, ",\"size\":%lld}", sz); free(v[i]);
    }
    sb_puts(&b, "]}"); reply_json(200, b.b); free(b.b);
}
static void fm_batlog(const char *q) {
    char name[96]; qparam(q, "name", name, sizeof name);
    if (!batlog_name_ok(name)) { reply_err(400, "bad name"); return; }
    char p[256]; snprintf(p, sizeof p, BATLOG_DIR "/%s", name);
    int fd = open(p, O_RDONLY); if (fd < 0) { reply_err(404, "not found"); return; }
    struct stat st; fstat(fd, &st);
    char h[512]; int hl = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: text/csv; charset=utf-8\r\nContent-Length: %lld\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", (long long)st.st_size);
    wall(h, hl); static char bb[65536]; ssize_t r; long long left = st.st_size;
    while (left > 0 && (r = read(fd, bb, sizeof bb < (size_t)left ? sizeof bb : (size_t)left)) > 0) { wall(bb, r); left -= r; }
    if (left > 0) { memset(bb, '\n', sizeof bb); while (left > 0) { size_t k = sizeof bb < (size_t)left ? sizeof bb : (size_t)left; wall(bb, k); left -= k; } }   /* 文件正在被追加：按开头的长度发完 */
    close(fd);
}
static void fm_reboot(void) {
    if (upd_busy()) { reply_err(409, "An update is still being installed"); return; }
    reply_ok();
    if (system("( sleep 1; sync; reboot ) < /dev/null > /dev/null 2>&1 &")) {}
}

/* 88：时钟。Game Manager 的 Settings 页用。
   GET  /fm/time                返回主机现在的时间、硬件时钟（RTC）的时间、时区、自动对时开关、上次对时记录
   POST /fm/time?set=<秒>[&how=auto|manual]   设系统时间（UTC 秒）+ 写 RTC + 更新卡上存的时间
   POST /fm/time?auto=0|1       自动对时开关（存 /var/lib/fkds/lilvo/clock-auto，默认开）
   时区：系统按 TZ（fkds-env 里默认 CST-8，北京时间）显示；网页拿 tzoff（比 UTC 快多少秒）换算，不用浏览器的时区。 */
/* 25：DS Micro 的走时修正（rtcref.h）是给 T113 的，V3s 用不着，也不能照它的地址读寄存器，整个拿掉。
   这里只记录：每次和电脑核对时，差了几秒、距上次对时多久 → clock-drift（网页显示）和 logs/s-clock.txt（查问题） */
#include <sys/mman.h>
#define CLK_LOG "/var/lib/fkds/logs/s-clock.txt"
static int rtc_reg(uint32_t v[2]) {      /* V3s RTC：+0 LOSC_CTRL（位 0 = 选外部晶振），+4 状态（位 0 = 实际在用外部晶振） */
    int c = open("/proc/device-tree/compatible", O_RDONLY | O_CLOEXEC); char b[200] = ""; if (c < 0) return -1; ssize_t n = read(c, b, sizeof b - 1); close(c);
    if (n <= 0 || !memmem(b, n, "allwinner,sun8i-v3s", 19)) return -1;
    int fd = open("/dev/mem", O_RDONLY | O_SYNC | O_CLOEXEC); if (fd < 0) return -1;
    void *p = mmap(0, 4096, PROT_READ, MAP_SHARED, fd, 0x01c20000); close(fd); if (p == MAP_FAILED) return -1;
    v[0] = ((volatile uint32_t *)p)[0x400 / 4]; v[1] = ((volatile uint32_t *)p)[0x404 / 4]; munmap(p, 4096); return 0;
}
#define CLK_DIR "/var/lib/fkds/lilvo"
#define CLK_VALID_FROM 1767225600LL          /* 2026-01-01 00:00 UTC，和 fkds_keyd 一样 */
static long long rtc_read(void) {            /* RTC 现在的时间（UTC 秒），读不到返回 -1 */
    int fd = open("/dev/rtc0", O_RDONLY | O_CLOEXEC); if (fd < 0) return -1;
    struct rtc_time rt; int r = ioctl(fd, RTC_RD_TIME, &rt); close(fd); if (r) return -1;
    struct tm tm = { .tm_sec = rt.tm_sec, .tm_min = rt.tm_min, .tm_hour = rt.tm_hour, .tm_mday = rt.tm_mday, .tm_mon = rt.tm_mon, .tm_year = rt.tm_year };
    return (long long)timegm(&tm);
}
static int rtc_set(time_t t) {
    int fd = open("/dev/rtc0", O_WRONLY | O_CLOEXEC); if (fd < 0) return -1;
    struct tm tm; gmtime_r(&t, &tm);
    struct rtc_time rt = { .tm_sec = tm.tm_sec, .tm_min = tm.tm_min, .tm_hour = tm.tm_hour, .tm_mday = tm.tm_mday, .tm_mon = tm.tm_mon, .tm_year = tm.tm_year };
    int r = ioctl(fd, RTC_SET_TIME, &rt); close(fd); return r ? -1 : 0;
}
static void clk_put(const char *name, const char *text) {
    char p[160], t[170]; snprintf(p, sizeof p, CLK_DIR "/%s", name); snprintf(t, sizeof t, "%s.tmp", p);
    mkdir("/var/lib/fkds", 0755); mkdir(CLK_DIR, 0755);
    FILE *f = fopen(t, "w"); if (!f) return; fputs(text, f); fflush(f); fsync(fileno(f)); fclose(f); rename(t, p);
}
static void clk_check(double pc, int set) {      /* pc = 电脑时间；set = 接下来会对时 */
    struct timeval nv; gettimeofday(&nv, 0); double e = pc - (nv.tv_sec + nv.tv_usec / 1e6);      /* 正 = 掌机慢 */
    char sy[96] = ""; slurp_small(CLK_DIR "/clock-synced", sy, sizeof sy, 0); long long st = 0; char how[32] = ""; sscanf(sy, "%lld %31s", &st, how);
    int lost = !access(CLK_DIR "/clock-lost", F_OK), ok = st >= CLK_VALID_FROM && strcmp(how, "manual") && !lost; double span = pc - st;
    if (ok && span >= 3600) { char b[96]; snprintf(b, sizeof b, "%.1f %.0f %.0f\n", e, span, pc); clk_put("clock-drift", b); }
    struct stat ls; if (set || stat(CLK_LOG, &ls) || nv.tv_sec - ls.st_mtime > 3600 || nv.tv_sec < ls.st_mtime) {
        char rbt[16] = ""; slurp_small("/run/fkds/rtc-boot", rbt, sizeof rbt, 0); rbt[strcspn(rbt, "\n")] = 0; uint32_t v[2] = { 0, 0 }; int rr = rtc_reg(v); time_t t = (time_t)pc; struct tm tm; localtime_r(&t, &tm); char ts[32]; strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tm);
        FILE *f = !stat(CLK_LOG, &ls) && ls.st_size > 60000 ? fopen(CLK_LOG, "w") : fopen(CLK_LOG, "a");
        if (f) { fprintf(f, "%s off %+.1f s, %.1f h since last set%s%s, rtc-boot %s, reg %08x %08x%s\n", ts, e, st ? span / 3600 : 0., lost ? ", power was lost" : "", set ? ", set" : "", rbt[0] ? rbt : "-", v[0], v[1], rr ? " (not read)" : ""); fclose(f); }
    }
    if (set) unlink(CLK_DIR "/clock-lost");
}
static void fm_time_get(void) {
    if (!getenv("TZ")) setenv("TZ", "CST-8", 1);
    tzset();
    time_t now = time(0); struct tm lt; localtime_r(&now, &lt);
    char a[16] = "", sy[96] = "", rb[32] = "";
    slurp_small(CLK_DIR "/clock-auto", a, sizeof a, 0); slurp_small(CLK_DIR "/clock-synced", sy, sizeof sy, 0); slurp_small("/run/fkds/rtc-boot", rb, sizeof rb, 0);
    long long st = 0; char how[32] = ""; sscanf(sy, "%lld %31s", &st, how);
    char dr[96] = ""; slurp_small(CLK_DIR "/clock-drift", dr, sizeof dr, 0); double de = 0, ds = 0, dw = 0; sscanf(dr, "%lf %lf %lf", &de, &ds, &dw);
    char j[640]; snprintf(j, sizeof j, "{\"now\":%lld,\"rtc\":%lld,\"tzoff\":%ld,\"auto\":%s,\"synced\":%lld,\"how\":\"%s\",\"rtc_boot\":\"%s\",\"drift\":%.1f,\"dspan\":%.0f,\"dwhen\":%.0f}",
        (long long)now, rtc_read(), (long)lt.tm_gmtoff, a[0] == '0' ? "false" : "true", st, !strcmp(how, "auto") || !strcmp(how, "manual") || !strcmp(how, "pc") ? how : "",
        !strncmp(rb, "valid", 5) ? "valid" : !strncmp(rb, "invalid", 7) ? "invalid" : "", de, ds, dw);
    reply_json(200, j);
}
static void fm_time_post(const char *q) {
    char v[32] = "", how[16] = "";
    if (qparam(q, "auto", v, sizeof v), v[0]) { clk_put("clock-auto", v[0] == '0' ? "0\n" : "1\n"); fm_time_get(); return; }
    if (qparam(q, "check", v, sizeof v), v[0]) { double pc = atof(v); if (pc >= CLK_VALID_FROM && pc < 4102444800.) clk_check(pc, 0); fm_time_get(); return; }
    qparam(q, "set", v, sizeof v); qparam(q, "how", how, sizeof how);
    long long t = atoll(v);
    if (t < CLK_VALID_FROM || t > 4102444800LL) { reply_err(400, "Time must be between 2026 and 2099"); return; }   /* 2100-01-01 */
    if (!strcmp(how, "auto") || !strcmp(how, "pc")) clk_check((double)t, 1); else { unlink(CLK_DIR "/clock-lost"); unlink(CLK_DIR "/clock-drift"); }
    struct timeval tv = { (time_t)t, 0 };
    if (settimeofday(&tv, 0)) { reply_err(500, "Could not set the clock"); return; }
    int r = rtc_set((time_t)t);
    char b[64]; snprintf(b, sizeof b, "%lld\n", t); clk_put("clock", b);
    snprintf(b, sizeof b, "%lld %s\n", t, !strcmp(how, "auto") ? "auto" : !strcmp(how, "pc") ? "pc" : "manual"); clk_put("clock-synced", b);
    fprintf(stderr, "fm: clock set to %lld (%s), RTC write %s\n", t, how, r ? "FAILED" : "ok");
    fm_time_get();
}

void fm_handle(int fd, const char *method, const char *path, const char *query, const char *headers, const char *body, size_t body_n) {
    wfd = fd;
    int fl = fcntl(fd, F_GETFL); fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
    const char *cl = strcasestr(headers, "\r\nContent-Length:"); body_left = cl ? atoll(cl + 17) : 0;
    pre = body; pre_n = body_n < (size_t)body_left ? body_n : (size_t)body_left;
    const char *q = query ? query : "";
    int post = !strcmp(method, "POST");
    if (!strcmp(path, "/fm/list")) fm_list();
    else if (!strcmp(path, "/fm/cover")) fm_cover(q);
    else if (!strcmp(path, "/fm/icon")) fm_icon(q);
    else if (!strcmp(path, "/fm/saves.zip")) fm_saveszip(q);
    else if (!strcmp(path, "/fm/bios")) fm_bios();
    else if (!strcmp(path, "/fm/saveinfo")) fm_saveinfo(q);
    else if (!strcmp(path, "/fm/save")) fm_save_get(q);
    else if (!strcmp(path, "/fm/savethumb")) fm_savethumb(q);
    else if (post && !strcmp(path, "/fm/saveput")) fm_saveput(q);
    else if (post && !strcmp(path, "/fm/savedel")) fm_savedel(q);
    else if (post && !strcmp(path, "/fm/saverestore")) fm_saverestore(q);
    else if (post && !strcmp(path, "/fm/biosup")) fm_biosup(q);
    else if (post && !strcmp(path, "/fm/biosdel")) fm_biosdel(q);
    else if (post && !strcmp(path, "/fm/upload")) fm_upload(q);
    else if (post && !strcmp(path, "/fm/rename")) fm_rename(q);
    else if (post && !strcmp(path, "/fm/showname")) fm_showname(q);
    else if (post && !strcmp(path, "/fm/move")) fm_move(q);
    else if (post && !strcmp(path, "/fm/delete")) fm_delete(q);
    else if (post && !strcmp(path, "/fm/setcover")) fm_setcover(q);
    else if (post && !strcmp(path, "/fm/delcover")) fm_delcover(q);
    else if (post && !strcmp(path, "/fm/restore")) fm_restore();
    else if (post && !strcmp(path, "/fm/time")) fm_time_post(q);
    else if (!strcmp(path, "/fm/time")) fm_time_get();
    else if (!strcmp(path, "/fm/sysinfo")) fm_sysinfo();
    else if (!strcmp(path, "/fm/battery")) fm_battery();
    else if (!strcmp(path, "/fm/batlog")) fm_batlog(q);
    else if (post && !strcmp(path, "/fm/sysupdate")) fm_sysupdate(q);
    else if (post && !strcmp(path, "/fm/reboot")) fm_reboot();
    else reply_err(404, "unknown");
    shutdown(fd, SHUT_WR);
}
