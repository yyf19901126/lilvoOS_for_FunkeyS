// lilvo_s —— LILVO S 启动器核心（更新包 13 起；14 加开游戏、音量，2026-12-27）。分层说明见 sl.h。
//   真机：画面交给 lilvo_s_dispd（sdisp.h），按键读 evdev（lilvo_s_keyd 的虚拟键盘 "LILVO keys" + 网页远程的虚拟键盘）。
//   电脑上出图 / 自测：lilvo_s script <输出目录> "<指令> ..."
//     指令：u d l r a b x y L R start select menu（按一下）· shot:名字（存一张图）· wait:毫秒 · bat:电量[c] · rescan
//   环境变量：LILVO_S_ROMS（默认 /boot/fkds/roms）、LILVO_S_THEME、LILVO_EMU_DIR、LILVO_S_RECENT、LILVO_CJK
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <math.h>
#include <signal.h>
#include <poll.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include "sl.h"
#include "i18n.h"
#include "sdisp.h"
#include "osd.h"
#include "skin.h"
#include "s_states.h"
#include "savehist.h"
#include "bt.h"

enum { K_UP, K_DOWN, K_LEFT, K_RIGHT, K_A, K_B, K_X, K_Y, K_L, K_R, K_START, K_SELECT, K_MENU, NKEY };
static const theme *THEMES[] = { &TH_BASIC, &TH_TTY, &TH_NEON };      /* 加主题 = 写一个 th_*.c 再加在这里 */
int th_next_ms = 1000;
#define NTHEME ((int)(sizeof THEMES / sizeof *THEMES))
static const theme *th = &TH_BASIC; static int th_i;
static canvas cv;
static int script; static long long fake_ms;
static long long now_ms(void) { if (script) return fake_ms; struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
void sl_log(const char *fmt, ...) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    fprintf(stderr, "[%5ld.%02ld] ", (long)t.tv_sec, t.tv_nsec / 10000000); va_list a; va_start(a, fmt); vfprintf(stderr, fmt, a); va_end(a); fputc('\n', stderr);
}
static int exists(const char *p) { return access(p, F_OK) == 0; }
static int read_int(const char *p, int def) { FILE *f = fopen(p, "r"); if (!f) return def; int v; if (fscanf(f, "%d", &v) != 1) v = def; fclose(f); return v; }
static void write_str(const char *p, const char *s) { char t[300]; snprintf(t, sizeof t, "%s.tmp", p); FILE *f = fopen(t, "w"); if (!f) return; fprintf(f, "%s\n", s); fclose(f); rename(t, p); }

/* ---------- 显示 ---------- */
static uint16_t *shm; static int dsock = -1, dbuf;
static int disp_open(void) {
    if (!shm) { int f = open(SD_SHM, O_RDWR | O_CLOEXEC); if (f < 0) return -1; void *m = mmap(0, SD_FRAME * 2, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0); close(f); if (m == MAP_FAILED) return -1; shm = m; }
    if (dsock < 0) {
        int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0); struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX; strcpy(a.sun_path, SD_SOCK);
        if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) { close(s); return -1; }
        dsock = s;
    }
    return 0;
}
static void disp_cmd(const char *s) { if (script) return; if (disp_open() < 0) return; if (send(dsock, s, strlen(s), 0) < 0) { close(dsock); dsock = -1; } }
static void disp_present(void) {
    if (script || disp_open() < 0) return;
    uint16_t *o = shm + dbuf * (SD_FRAME / 2); const uint32_t *p = cv.px;
    for (int i = 0; i < SW * SH; i++) { uint32_t c = p[i]; o[i] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F)); }
    char m[16]; snprintf(m, sizeof m, "flip %d", dbuf); disp_cmd(m); dbuf ^= 1;
}

/* ---------- 状态 ---------- */
static const char *roms = "/boot/fkds/roms";
static int screen = SC_BOOT, back_to = SC_HOME;
static struct { int kind; char sub[24]; } HI[NPLAT + 1]; static int nhome;   /* kind：-1 = 最近玩过，其他 = 平台 */
static int home_sel, home_top, game_sel, game_top, set_sel, cur_kind = -2;
static int *GL, ngl;
static vrow *VR; static int vrcap;
static int brightness = 8;
static int bat_ok, bat_pct, bat_chg, bat_mv, bat_usb;
static char toast[64]; static long long toast_until;
static int dirty = 1, quit;
static int ld_thumb; static char ld_title[200], ld_info[64], ld_what[24]; static int ld_plat;      /* 21：载入画面 */
static long long scr_since, key_since;                                                             /* 21：进这页 / 最后一次按键的时刻 */
static osd_t osd; static float boot_p, boot_cap = .9f;                  /* 16：屏上提示；开机进度条（等游戏分区时往 90% 走，挂好就直接进列表，不为动画多等） */
static int rq_game, rq_slot, rq_sel, rq_thumb_ok; static uint32_t rq_thumb[ST_TW * ST_TH]; static char rq_info[64], rq_title[200];
enum { S_WEB, S_VOLUME, S_BRIGHT, S_THEME, S_LANG, S_SYSTEMS, S_RESCAN, S_ABOUT, S_POWEROFF };
static int SET[9], nset; static char bright_s[8], vol_s[8]; static int volume = 6;
static vrow AB[8]; static int nab; static char ab_s[8][48];

static void say(const char *fmt, ...) { va_list a; va_start(a, fmt); vsnprintf(toast, sizeof toast, fmt, a); va_end(a); toast_until = now_ms() + 1800; dirty = 1; }
static vrow *vr_need(int n) { if (n > vrcap) { vrcap = n + 64; VR = realloc(VR, vrcap * sizeof *VR); } memset(VR, 0, (n ? n : 1) * sizeof *VR); return VR; }
/* 23：Systems（和 DS Micro 的 Systems 一样，多一个 AUTO）。
   AUTO 开（默认）：有游戏的平台才显示，下面的开关不起作用；AUTO 关：开着的平台显示，没有游戏也显示。
   存在 /var/lib/fkds/lilvo/s-systems：第一行 auto 0/1，第二行开着的平台，逗号分开 */
static int sys_auto = 1, plat_on[NPLAT], SYS[NPLAT], nsys, sys_sel, sys_top; static char sys_s[24];
static const char *sys_path(void) { const char *e = getenv("LILVO_S_SYSTEMS"); return e ? e : "/var/lib/fkds/lilvo/s-systems"; }
static void sys_load(void) {
    for (int p = 0; p < NPLAT; p++) plat_on[p] = 1;
    FILE *f = fopen(sys_path(), "r"); if (!f) return;
    char l[200]; int a; if (fgets(l, sizeof l, f) && sscanf(l, "auto %d", &a) == 1) sys_auto = a != 0;
    if (fgets(l, sizeof l, f)) { int any = 0, on[NPLAT] = { 0 }; char *sv; for (char *t = strtok_r(l, ",\r\n", &sv); t; t = strtok_r(0, ",\r\n", &sv)) for (int p = 0; p < NPLAT; p++) if (!strcmp(t, PLAT_ID[p])) on[p] = any = 1;
        if (any) memcpy(plat_on, on, sizeof on); }
    fclose(f);
}
static void sys_save(void) {
    char o[260]; int k = snprintf(o, sizeof o, "auto %d\n", sys_auto), first = 1; for (int p = 0; p < NPLAT; p++) if (plat_on[p]) { k += snprintf(o + k, sizeof o - k, "%s%s", first ? "" : ",", PLAT_ID[p]); first = 0; }
    write_str(sys_path(), o);
}
static void sys_build(void) { nsys = 0; for (int p = 0; p < NPLAT; p++) if (emu_bin(p)) SYS[nsys++] = p; if (sys_sel > nsys) sys_sel = nsys; }
static int sys_shown(int p, int n) { return sys_auto ? n > 0 : plat_on[p] && emu_bin(p); }
static void build_home(void) {
    nhome = 0;
    if (NREC) { HI[nhome].kind = -1; snprintf(HI[nhome].sub, sizeof HI[0].sub, T(NREC == 1 ? "%d GAME" : "%d GAMES"), NREC); nhome++; }
    for (int p = 0; p < NPLAT; p++) { int n = lib_count(p); if (!sys_shown(p, n)) continue; HI[nhome].kind = p; snprintf(HI[nhome].sub, sizeof HI[0].sub, T(n == 1 ? "%d GAME" : "%d GAMES"), n); nhome++; }
    if (home_sel >= nhome) home_sel = nhome ? nhome - 1 : 0;
}
static void build_games(int kind) {
    GL = realloc(GL, (NG + 1) * sizeof *GL); ngl = 0;
    if (kind == -1) for (int i = 0; i < NREC; i++) GL[ngl++] = RECENT[i];
    else for (int i = 0; i < NG; i++) if (G[i].plat == kind) GL[ngl++] = i;
    if (kind != cur_kind) { game_sel = game_top = 0; cur_kind = kind; }
    if (game_sel >= ngl) game_sel = ngl ? ngl - 1 : 0;
}
static void go_home(void) { build_home(); screen = nhome ? SC_HOME : SC_EMPTY; dirty = 1; }
static void rescan(const char *why) {
    long long t0 = now_ms();
    lib_prepare(roms); lib_scan(roms); if (!script) lib_cache_save();
    sl_log("library: %d games (%s, %lld ms)", NG, why, now_ms() - t0);
    build_home();
    if (screen == SC_GAMES) { int k = cur_kind; build_games(k); if (!ngl) go_home(); }
    else if (screen == SC_HOME || screen == SC_EMPTY) go_home();
    dirty = 1;
}
/* 17：后台扫卡。子进程扫，和缓存不一样就重写缓存并返回 9；主进程看到 9 再从缓存重新读。界面全程不卡 */
static pid_t bg_pid; static int bg_want;
static void bg_scan_start(void) {
    bg_want = 0; if (bg_pid > 0) return;
    fflush(stderr); bg_pid = fork();
    if (bg_pid == 0) { if (nice(10)) {} lib_prepare(roms); lib_scan(roms); for (int i = 0; i < NG; i++) st_migrate(G[i].path); _exit(lib_cache_save() == 1 ? 9 : 0); }
}
static void bg_scan_poll(void) {
    int st; if (bg_pid <= 0 || waitpid(bg_pid, &st, WNOHANG) != bg_pid) return;
    bg_pid = 0; if (!WIFEXITED(st) || WEXITSTATUS(st) != 9) { sl_log("background scan: no change (%d games)", NG); return; }
    char keep[512] = ""; if (screen == SC_GAMES && ngl) snprintf(keep, sizeof keep, "%s", G[GL[game_sel]].path);
    int kind = nhome ? HI[home_sel].kind : -2;
    if (lib_cache_load()) return;
    sl_log("background scan: library changed, now %d games", NG);
    build_home(); for (int h = 0; h < nhome; h++) if (HI[h].kind == kind) home_sel = h;
    if (screen == SC_GAMES) { int k = cur_kind; build_games(k); if (!ngl) go_home(); else for (int i = 0; i < ngl; i++) if (!strcmp(G[GL[i]].path, keep)) game_sel = i; }
    else if (screen == SC_RESUMEQ) screen = SC_GAMES, build_games(cur_kind);      /* 询问页记着旧下标，退回列表 */
    else if (screen == SC_HOME || screen == SC_EMPTY) go_home();
    dirty = 1;
}
static void build_settings(void) {
    nset = 0; SET[nset++] = S_WEB; SET[nset++] = S_VOLUME; SET[nset++] = S_BRIGHT; if (NTHEME > 1) SET[nset++] = S_THEME; SET[nset++] = S_LANG; SET[nset++] = S_SYSTEMS; SET[nset++] = S_RESCAN; SET[nset++] = S_ABOUT; SET[nset++] = S_POWEROFF;
    if (set_sel >= nset) set_sel = nset - 1;
}
static void build_about(void) {
    nab = 0; char ver[96] = "LILVO S"; FILE *f = fopen(script ? "/nonexistent" : "/opt/fkds/etc/version", "r");
    if (f) { if (!fgets(ver, sizeof ver, f)) strcpy(ver, "LILVO S"); fclose(f); ver[strcspn(ver, "\r\n")] = 0; } else if (script) strcpy(ver, "LILVO S 0.1.0 (dev 13, 2026-12-26)");
    char *par = strchr(ver, '('), build[48] = "";
    if (par) { snprintf(build, sizeof build, "%s", par + 1); build[strcspn(build, ",)")] = 0; while (par > ver && par[-1] == ' ') par--; *par = 0; }
    #define ROW(l, ...) do { snprintf(ab_s[nab], sizeof ab_s[0], __VA_ARGS__); AB[nab].label = T(l); AB[nab].value = ab_s[nab]; AB[nab].sub = 0; nab++; } while (0)
    ROW("System", "%s", ver);
    if (build[0]) ROW("Build", "%s", build);
    ROW("Theme", "%s", th->name);
    ROW("Games", "%d", NG);
    { struct statvfs s; if (!script && !statvfs("/boot/fkds", &s)) ROW("Free space", "%.1f GB", (double)s.f_bavail * s.f_frsize / 1e9); else if (script) ROW("Free space", "29.4 GB"); }
    if (bat_ok) ROW("Battery", "%d%%  %d.%02d V%s", bat_pct, bat_mv / 1000, bat_mv % 1000 / 10, bat_chg ? T("  charging") : "");
    ROW("Web (USB)", "lilvo-s.local");
    #undef ROW
}
static void set_brightness(int b) {
    if (b < 1) b = 1; if (b > 10) b = 10; if (b == brightness) return;
    brightness = b; char m[24]; snprintf(m, sizeof m, "bright %d", b); disp_cmd(m);
    if (!script) { snprintf(m, sizeof m, "%d", b); write_str("/var/lib/fkds/lilvo/brightness", m); }
    dirty = 1;
}
static void set_volume(int v) {      /* 0–10，模拟器开游戏时读（/var/lib/fkds/lilvo/s-volume），游戏内菜单里也能调 */
    if (v < 0) v = 0; if (v > 10) v = 10; if (v == volume) return;
    volume = v; if (!script) { char m[8]; snprintf(m, sizeof m, "%d", v); write_str("/var/lib/fkds/lilvo/s-volume", m); }
    dirty = 1;
}
static void move(int *sel, int *top, int n, int rows, int d, int wrap);
static void set_theme(int i) {
    th_i = (i % NTHEME + NTHEME) % NTHEME; th = THEMES[th_i]; dirty = 1; if (th != &TH_NEON) neon_release();
    home_top = game_top = 0; move(&home_sel, &home_top, nhome, th->rows_plain, 0, 0); move(&sys_sel, &sys_top, nsys + 1, th->rows_titled, 0, 0); if (ngl) move(&game_sel, &game_top, ngl, th->rows_titled, 0, 0);
    if (!script) write_str("/var/lib/fkds/lilvo/s-theme", th->id);
}
/* 24：游戏管理。开着这一页网页才能用（fkds_webd 看 web-open 这个文件）；离开就关 */
static int web_st, web_back; static long long web_t, web_warn;
static const char *sysroot(void) { const char *e = getenv("LILVO_S_SYSROOT"); return e ? e : ""; }      /* 测试用 */
static int web_state(void) {
    char p[400], s[32] = "", b[64]; snprintf(p, sizeof p, "%s/sys/class/udc", sysroot());
    DIR *d = opendir(p); struct dirent *e; while (d && (e = readdir(d))) if (e->d_name[0] != '.') { snprintf(p, sizeof p, "%s/sys/class/udc/%s/state", sysroot(), e->d_name); FILE *f = fopen(p, "r"); if (f) { if (!fgets(s, sizeof s, f)) s[0] = 0; fclose(f); } break; }
    if (d) closedir(d);
    s[strcspn(s, "\n")] = 0;
    /* 25：电脑认到了设备，不等于网卡能用（Windows 没装上驱动时就是这样）。carrier = 1 才是电脑那边的网卡驱动真的打开了 */
    snprintf(p, sizeof p, "%s/sys/class/net/usb0/carrier", sysroot()); int up = read_int(p, 0) == 1;
    snprintf(p, sizeof p, "%s/sys/class/net/usb0/statistics/rx_packets", sysroot()); int rx = read_int(p, 0);
    int arp = 0; snprintf(p, sizeof p, "%s/proc/net/arp", sysroot()); FILE *f = fopen(p, "r"); if (f) { char l[200]; while (fgets(l, sizeof l, f)) if (!strncmp(l, "10.42.1.2 ", 10) && !strstr(l, "00:00:00:00:00:00")) arp = 1; fclose(f); }
    static char last[64]; snprintf(b, sizeof b, "usb %s, network %s, packets %s, address %s", s[0] ? s : "?", up ? "up" : "down", rx > 0 ? "yes" : "none", arp ? "taken" : "-");
    if (strcmp(b, last)) { snprintf(last, sizeof last, "%s", b); if (!sysroot()[0]) { const char *L = "/var/lib/fkds/logs/s-usb.txt"; struct stat st; FILE *o = fopen(L, !stat(L, &st) && st.st_size > 60000 ? "w" : "a"); if (o) { time_t t = time(0); struct tm tm; localtime_r(&t, &tm); fprintf(o, "%02d-%02d %02d:%02d:%02d %s\n", tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, b); fclose(o); } } else sl_log("%s", b); }
    if (exists("/run/fkds/web-up")) { int q = read_int("/run/fkds/web-up", 0); if (q > 0 && !kill(q, 0)) return 4; }
    if (bat_ok && !bat_usb) return 0;
    if (strcmp(s, "configured")) return bat_ok && bat_usb ? 1 : 0;
    if (!up) return 5;
    struct stat st; return !stat("/run/fkds/web-hit", &st) && time(0) - st.st_mtime < 12 && time(0) >= st.st_mtime ? 3 : 2;
}
static int web_installing(void) { char l[32] = ""; FILE *f = fopen("/var/lib/fkds/update/state", "r"); if (!f) return 0; if (!fgets(l, sizeof l, f)) l[0] = 0; fclose(f); return !strncmp(l, "checking", 8) || !strncmp(l, "installing", 10); }
static void web_open(int back) { web_back = back; web_t = web_warn = 0; screen = SC_WEB; dirty = 1; if (script) return; unlink("/run/fkds/web-hit"); write_str("/run/fkds/web-open", "1"); web_st = web_state(); sl_log("game manager: open"); }
static void web_close(void) { if (!script) { unlink("/run/fkds/web-open"); sl_log("game manager: closed"); } if (web_back == SC_SETTINGS) screen = SC_SETTINGS; else go_home(); dirty = 1; }
static char clock_s[8];      /* 26：时钟，变了才重画（一分钟一次） */
static void clock_poll(void) {
    char s[8] = ""; time_t t = time(0); struct tm tm; localtime_r(&t, &tm); if (tm.tm_year >= 126) snprintf(s, sizeof s, "%02d:%02d", tm.tm_hour, tm.tm_min);
    if (strcmp(s, clock_s)) { strcpy(clock_s, s); dirty = 1; }
}
static void web_poll(long long t) { if (script || screen != SC_WEB || t - web_t < 700) return; web_t = t; int s = web_state(); if (s != web_st) { web_st = s; dirty = 1; } }
static void set_lang(int zh) {      /* 24：网页跟着走，它读同一个文件 */
    lang_zh = zh; if (!script) lang_save();
    build_home(); dirty = 1; sl_log("language: %s", zh ? "zh" : "en");
}
static void power_off(void) {
    sl_log("power off from settings");
    if (script) { say("(power off)"); return; }
    disp_cmd("blank");
    if (system("/opt/fkds/bin/lilvo-s-poweroff < /dev/null > /run/fkds/poweroff.log 2>&1 &")) {}
    quit = 1;
}
static void input_drain(void); static void render(void);
/* 开游戏（14）：模拟器是单独的程序（/opt/fkds/s-emu/fkds_retro_<内核>），它运行时屏、声音、按键都归它，启动器只等它退出。
   它的日志在 /run/fkds/s-emu.log；退出后把尾巴留一份到 /var/lib/fkds/logs/s-emu.txt（里面有每 10 秒一行的速度）。 */
/* 22：预载入。出现 Resume 询问页时就把模拟器起起来，让它载入好游戏等着（emu/s_retro.c 的 LILVO_S_HOLD），选完发一个字母过去 */
static pid_t pre_pid; static int pre_fd = -1, pre_gi = -1;
static pid_t emu_spawn(const char *bin, const char *path, int plat_i, int resume, int hold) {
    int pf[2] = { -1, -1 }; if (hold && pipe2(pf, O_CLOEXEC)) return -1;
    unlink("/run/fkds/s-emu.ready"); unlink("/run/fkds/s-emu.err"); fflush(stderr);
    pid_t pid = fork();
    if (pid == 0) {
        int fd = open("/run/fkds/s-emu.log", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) { dup2(fd, 2); dup2(fd, 1); close(fd); }
        setenv("LILVO_S_PLAT", PLAT_ID[plat_i], 1); setenv("LILVO_S_THEME", th->id, 1); if (resume == 1) setenv("LILVO_S_RESUME", "1", 1);
        if (resume >= 2) { char n[8]; snprintf(n, sizeof n, "%d", resume - 2); setenv("LILVO_S_LOAD_SLOT", n, 1); }
        mkdir("/var/lib/fkds/lilvo/gba", 0755); setenv("LILVO_GBA_SIG_DIR", "/var/lib/fkds/lilvo/gba", 1);
        { char n[16]; snprintf(n, sizeof n, "%d", pt_get(path)); setenv("LILVO_S_PLAYED", n, 1); }
        if (hold) { fcntl(pf[0], F_SETFD, 0); char n[8]; snprintf(n, sizeof n, "%d", pf[0]); setenv("LILVO_S_HOLD", n, 1); }
        execl(bin, bin, path, (char *)0); _exit(127);
    }
    if (hold) { close(pf[0]); if (pid > 0) pre_fd = pf[1]; else close(pf[1]); }
    return pid;
}
static void pre_cancel(void) {
    if (pre_pid <= 0) return;
    close(pre_fd); pre_fd = -1; kill(pre_pid, SIGTERM); int st; for (int i = 0; i < 200 && waitpid(pre_pid, &st, WNOHANG) == 0; i++) { if (i == 100) kill(pre_pid, SIGKILL); usleep(10000); }
    pre_pid = 0; pre_gi = -1;
}
static void pre_start(int gi, int slot_n) {
    pre_cancel(); if (script) return; const char *bin = emu_bin(G[gi].plat); if (!bin) return;
    neon_release(); pre_pid = emu_spawn(bin, G[gi].path, G[gi].plat, 2 + slot_n, 1); if (pre_pid > 0) pre_gi = gi; else pre_pid = 0;
}
static void launch(int gi, int resume) {      /* resume：0 = 从头开，1 = 接着合盖 / 关机时的状态，2 + N = 读存档位 N */
    char path[512]; snprintf(path, sizeof path, "%s", G[gi].path); int plat_i = G[gi].plat;
    const char *bin = emu_bin(plat_i);
    if (!bin) { say(T("%s emulator not installed yet"), PLAT_ID[plat_i]); return; }
    if (script) { say("(launch %s)", PLAT_ID[plat_i]); return; }
    int had_recent = NREC > 0;
    /* 21：整屏载入画面（以前只在列表底部有个小提示，像没进去）。模拟器画出第一帧之前屏上一直是它。
       主屏先画好，模拟器起来后第一帧会整屏重画，两边不会混在一起 */
    int pre = pre_pid > 0 && pre_gi == gi && resume != 1, st = 0;
    if (pre && waitpid(pre_pid, &st, WNOHANG) == pre_pid) { pre = 0; pre_pid = 0; close(pre_fd); pre_fd = -1; }      /* 预载入的那个自己退了：按老办法重新开 */
    if (!pre) pre_cancel();
    if (resume != 1 && !(pre && exists("/run/fkds/s-emu.ready"))) { int keep = screen; screen = SC_LOADING; ld_plat = plat_i; snprintf(ld_title, sizeof ld_title, "%s", G[gi].title); ld_info[0] = 0;
      ld_thumb = resume >= 2 && gi == rq_game && rq_thumb_ok; if (ld_thumb) snprintf(ld_info, sizeof ld_info, "%s", rq_info);
      snprintf(ld_what, sizeof ld_what, resume ? T("Resuming...") : T("Loading...")); toast[0] = 0; render(); disp_present(); screen = keep; }
    neon_release();
    sl_log("launch: %s %s%s", bin, path, resume == 1 ? " (resume)" : resume ? " (from a save slot)" : "");
    pid_t pid;
    if (pre) { pid = pre_pid; pre_pid = 0; pre_gi = -1; if (write(pre_fd, resume ? "r" : "s", 1) != 1) sl_log("launch: the waiting emulator is gone"); close(pre_fd); pre_fd = -1; }
    else pid = emu_spawn(bin, path, plat_i, resume, 0);
    if (pid < 0) { say(T("Could not start the game")); return; }
    long long t0 = now_ms();
    /* 17：这两件事放到模拟器起来之后做，不耽误进游戏。模拟器最早 5 秒后才会写游戏存档，不会撞上 */
    if (resume != 1) { char sv[700]; const char *F = strrchr(path, '/'); F = F ? F + 1 : path;      /* 16：把游戏自己的存档备份一份（每个游戏留 5 份，没变就不存）；接着上次玩的不用 */
      sh_game_save(0, F, sv, sizeof sv); int r = sh_backup(F, sv); if (r) sl_log("save history: %s", r > 0 ? "new copy" : "copy failed"); }
    if (!(NREC && RECENT[0] == gi)) recent_add(&G[gi]);
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) if (quit) kill(pid, SIGTERM);
    int code = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    sl_log("game ended: code %d after %lld s", code, (now_ms() - t0) / 1000);
    { char l[700] = ""; FILE *o = fopen("/var/lib/fkds/logs/s-emu.txt", "r"); if (o) { if (!fgets(l, sizeof l, o)) l[0] = 0; fclose(o); l[strcspn(l, "\n")] = 0;      /* 28：换了游戏时，上一个游戏的日志留一份 */
        if (l[0] && strcmp(l, path)) rename("/var/lib/fkds/logs/s-emu.txt", "/var/lib/fkds/logs/s-emu-prev.txt"); } }
    { FILE *in = fopen("/run/fkds/s-emu.log", "r"), *out = in ? fopen("/var/lib/fkds/logs/s-emu.txt", "w") : 0;     /* 留最后 6 KB */
      if (out) { fseek(in, 0, SEEK_END); long n = ftell(in); fseek(in, n > 6000 ? n - 6000 : 0, SEEK_SET); char b[6001]; size_t r = fread(b, 1, 6000, in);
                 fprintf(out, "%s\nexit code %d, played %lld s\n", path, code, (now_ms() - t0) / 1000); fwrite(b, 1, r, out); fclose(out);
                 if (code && (out = fopen("/var/lib/fkds/logs/s-emu-fail.txt", "w"))) { time_t tt = time(0); fprintf(out, "%s%s\nexit code %d\n", ctime(&tt), path, code); fwrite(b, 1, r, out); fclose(out); } }      /* 26：打不开的另留一份，不会被下一个游戏盖掉 */
      if (in) fclose(in); }
    input_drain();
    build_home(); if (!had_recent && NREC > 0 && screen == SC_GAMES && cur_kind >= 0) home_sel++;     /* 主页顶上多了"最近玩过"一行 */
    if (screen == SC_GAMES) { int k = cur_kind, sel = game_sel; build_games(k); if (k >= 0) game_sel = sel; else game_sel = game_top = 0; }
    if (code == 127) say(T("%s emulator could not start"), PLAT_ID[plat_i]);
    else if (code == 3) {      /* 26：模拟器查到了原因就说原因 */
        char k[16] = ""; FILE *f = fopen("/run/fkds/s-emu.err", "r"); if (f) { if (fscanf(f, "%15s", k) != 1) k[0] = 0; fclose(f); }
        say(T(!strcmp(k, "nobin") ? "The .bin file is missing" : !strcmp(k, "bios") ? "This is a BIOS, not a game" : !strcmp(k, "broken") ? "The disc image is incomplete" : !strcmp(k, "notps1") ? "Not a PlayStation disc image" : "This game could not be loaded")); toast_until = now_ms() + 4000;
    }
    else if (code) say(T("The game stopped (code %d)"), code);
    dirty = 1;
}

/* ---------- 按键 ---------- */
static void move(int *sel, int *top, int n, int rows, int d, int wrap) {
    if (n <= 0) return;
    int s = *sel + d;
    if (wrap) { if (s < 0) s = n - 1; else if (s >= n) s = 0; } else { if (s < 0) s = 0; if (s >= n) s = n - 1; }
    *sel = s; if (*top > s) *top = s; if (*top < s - rows + 1) *top = s - rows + 1;
    if (*top > n - rows) *top = n - rows; if (*top < 0) *top = 0;
    dirty = 1;
}
/* 16：按 A 开游戏。和 DS Micro 一样：有即时存档（位 0–4 里最新的那个）就先问 Resume 还是 Start game，没有就直接开 */
static void open_game(int gi) {
    const game *g = &G[gi]; int s = emu_bin(g->plat) ? st_newest(g->path) : -1;
    if (s < 0) { launch(gi, 0); return; }
    rq_game = gi; rq_slot = s; rq_sel = 0; rq_thumb_ok = st_thumb(g->path, s, rq_thumb) == 0; int p = st_play(g->path, s);
    char w[32], d[24] = ""; if (s) snprintf(w, sizeof w, T("Saved in slot %d"), s); else snprintf(w, sizeof w, T("Saved when you quit"));
    if (p >= 3600) snprintf(d, sizeof d, T("  -  %d h %d min"), p / 3600, p / 60 % 60); else if (p >= 60) snprintf(d, sizeof d, T("  -  %d min"), p / 60);
    snprintf(rq_info, sizeof rq_info, "%s%s", w, d); snprintf(rq_title, sizeof rq_title, "%s", g->title); screen = SC_RESUMEQ; dirty = 1;
    render(); disp_present(); dirty = 0; pre_start(gi, s);      /* 先把询问页画出来，再在后面载入 */
}
static void on_key(int k, int rep) {
    key_since = now_ms();
    switch (screen) {
    case SC_HOME: {
        int rows = th->rows_plain;
        if (th->home == HOME_CAROUSEL) { if (k == K_LEFT || k == K_L) move(&home_sel, &home_top, nhome, 1, -1, 1); else if (k == K_RIGHT || k == K_R) move(&home_sel, &home_top, nhome, 1, 1, 1); }
        else if (k == K_UP) move(&home_sel, &home_top, nhome, rows, -1, !rep); else if (k == K_DOWN) move(&home_sel, &home_top, nhome, rows, 1, !rep);
        else if (k == K_LEFT || k == K_L) move(&home_sel, &home_top, nhome, rows, -rows, 0); else if (k == K_RIGHT || k == K_R) move(&home_sel, &home_top, nhome, rows, rows, 0);
        if (rep) break;
        if (k == K_A && nhome) { build_games(HI[home_sel].kind); if (ngl) { screen = SC_GAMES; dirty = 1; } else say(T("No games here yet")); }
        else if (k == K_MENU) { back_to = SC_HOME; build_settings(); screen = SC_SETTINGS; dirty = 1; }
        break; }
    case SC_EMPTY:
        if (!rep && k == K_A) { web_open(SC_EMPTY); break; }
        if (!rep && k == K_MENU) { back_to = SC_EMPTY; build_settings(); screen = SC_SETTINGS; dirty = 1; }
        break;
    case SC_GAMES: {
        int rows = th->rows_titled;
        if (k == K_UP) move(&game_sel, &game_top, ngl, rows, -1, !rep); else if (k == K_DOWN) move(&game_sel, &game_top, ngl, rows, 1, !rep);
        else if (k == K_LEFT || k == K_L) move(&game_sel, &game_top, ngl, rows, -rows, 0); else if (k == K_RIGHT || k == K_R) move(&game_sel, &game_top, ngl, rows, rows, 0);
        if (rep) break;
        if (k == K_A && ngl) open_game(GL[game_sel]);
        else if (k == K_B) go_home();
        else if (k == K_MENU) { back_to = SC_GAMES; build_settings(); screen = SC_SETTINGS; dirty = 1; }
        break; }
    case SC_SETTINGS: {
        int top = 0, it = SET[set_sel];
        if (k == K_UP) { move(&set_sel, &top, nset, nset, -1, !rep); break; } if (k == K_DOWN) { move(&set_sel, &top, nset, nset, 1, !rep); break; }
        if (it == S_BRIGHT && (k == K_LEFT || k == K_RIGHT)) { set_brightness(brightness + (k == K_RIGHT ? 1 : -1)); break; }
        if (it == S_VOLUME && (k == K_LEFT || k == K_RIGHT)) { set_volume(volume + (k == K_RIGHT ? 1 : -1)); break; }
        if (rep) break;
        if (it == S_THEME && (k == K_LEFT || k == K_RIGHT || k == K_A)) set_theme(th_i + (k == K_LEFT ? -1 : 1));
        else if (it == S_LANG && (k == K_LEFT || k == K_RIGHT || k == K_A)) set_lang(!lang_zh);
        else if (k == K_A) {
            if (it == S_BRIGHT) set_brightness(brightness >= 10 ? 1 : brightness + 1);
            else if (it == S_VOLUME) set_volume(volume >= 10 ? 0 : volume + 1);
            else if (it == S_RESCAN) { rescan("settings"); say(T(NG == 1 ? "%d game found" : "%d games found"), NG); }
            else if (it == S_WEB) web_open(SC_SETTINGS);
            else if (it == S_SYSTEMS) { sys_build(); sys_sel = sys_top = 0; screen = SC_SYSTEMS; dirty = 1; }
            else if (it == S_ABOUT) { build_about(); screen = SC_ABOUT; dirty = 1; }
            else if (it == S_POWEROFF) power_off();
        }
        else if (k == K_B || k == K_MENU) { if (back_to == SC_GAMES && ngl) screen = SC_GAMES; else go_home(); dirty = 1; }
        break; }
    case SC_WEB:
        if (rep || (k != K_B && k != K_MENU)) break;
        if ((web_st == 4 || (!script && web_installing())) && now_ms() - web_warn > 4000) { web_warn = now_ms(); say(T("Still working. Press B again to stop")); toast_until = now_ms() + 3500; break; }
        web_close(); break;
    case SC_SYSTEMS:                                                        /* 第 0 行 AUTO，后面是装了模拟器的平台 */
        if (k == K_UP) move(&sys_sel, &sys_top, nsys + 1, th->rows_titled, -1, !rep); else if (k == K_DOWN) move(&sys_sel, &sys_top, nsys + 1, th->rows_titled, 1, !rep);
        if (rep) break;
        if (k == K_A || k == K_LEFT || k == K_RIGHT) {
            if (!sys_sel) sys_auto = !sys_auto;
            else if (sys_auto) { say(T("Turn AUTO off first")); break; }
            else { int p = SYS[sys_sel - 1], n = 0; for (int i = 0; i < nsys; i++) n += plat_on[SYS[i]]; if (plat_on[p] && n <= 1) { say(T("Keep at least one system")); break; } plat_on[p] = !plat_on[p]; }
            sys_save(); dirty = 1;
        } else if (k == K_B || k == K_MENU) { screen = SC_SETTINGS; dirty = 1; }
        break;
    case SC_RESUMEQ:
        if (rep) break;
        if (k == K_UP || k == K_DOWN) { rq_sel ^= 1; dirty = 1; }
        else if (k == K_B) { screen = SC_GAMES; dirty = 1; }
        else if (k == K_A || k == K_START) { screen = SC_GAMES; launch(rq_game, rq_sel == 0 ? 2 + rq_slot : 0); }
        break;
    case SC_ABOUT:
        if (!rep && (k == K_B || k == K_A || k == K_MENU)) { screen = SC_SETTINGS; dirty = 1; }
        break;
    }
}

/* ---------- 画 ---------- */
static void render(void) {
    static int was = -1; if (screen != was) { was = screen; scr_since = now_ms(); }
    view v; memset(&v, 0, sizeof v); v.plat = -1; v.t_in = (now_ms() - scr_since) / 1000.f; v.idle = (now_ms() - key_since) / 1000.f;
    v.screen = screen; v.bat_ok = bat_ok; v.bat_pct = bat_pct; v.bat_chg = bat_chg; v.clock = clock_s[0] ? clock_s : 0;
    if (toast[0] && now_ms() < toast_until) v.toast = toast; else toast[0] = 0;
    switch (screen) {
    case SC_LOADING: v.title = ld_title; v.plat = ld_plat; v.msg_title = ld_what; v.msg_body = ld_info[0] ? ld_info : 0; v.thumb = ld_thumb ? rq_thumb : 0; break;
    case SC_BOOT: v.msg_title = "lilvo OS"; v.msg_body = "for FunKey S"; v.progress = boot_p; break;
    case SC_EMPTY: v.msg_title = T("No games yet"); v.msg_body = T("Press A to open Game Manager and add games from a computer.");
        v.hl_btn = "MENU"; v.hl_txt = T("SETTINGS"); v.hr_btn = "A"; v.hr_txt = T("ADD GAMES"); break;
    case SC_WEB: {
        static const char *S[6] = { "Waiting for the USB cable", "Cable in, no computer found yet", "Connected to the computer", "Page is open on the computer", "Receiving files...", "Computer found, no network yet" };
        vrow *r = vr_need(3); r[0].label = T("Connect to a computer by USB"); r[1].label = T("Open this in its browser:"); r[2].label = T(S[web_st]); v.rows = r; v.n = 3; v.sel = -1;
        v.title = T("GAME MANAGER"); v.msg_title = "http://lilvo-s.local"; v.msg_body = "http://10.42.1.1"; v.web = web_st; v.hl_btn = "B"; v.hl_txt = T("CLOSE"); break; }
    case SC_HOME: {
        vrow *r = vr_need(nhome);
        for (int i = 0; i < nhome; i++) { r[i].label = HI[i].kind < 0 ? T("Recently Played") : PLAT_NAME[HI[i].kind]; r[i].sub = HI[i].sub; r[i].plat = HI[i].kind >= 0 ? HI[i].kind : NREC ? G[RECENT[0]].plat : -1; }
        v.rows = r; v.n = nhome; v.sel = home_sel; v.top = home_top;
        v.hl_btn = "MENU"; v.hl_txt = T("SETTINGS"); v.hr_btn = "A"; v.hr_txt = T("OPEN"); break; }
    case SC_GAMES: {
        static char up[48]; const char *t = cur_kind < 0 ? T("Recently Played") : PLAT_NAME[cur_kind]; int i = 0;
        for (; t[i] && i < 47; i++) up[i] = (t[i] >= 'a' && t[i] <= 'z') ? t[i] - 32 : t[i];
        up[i] = 0; v.title = up; v.plat = cur_kind;
        vrow *r = vr_need(ngl); for (int k = 0; k < ngl; k++) r[k].label = G[GL[k]].title;
        v.rows = r; v.n = ngl; v.sel = game_sel; v.top = game_top;
        v.hl_btn = "B"; v.hl_txt = T("BACK"); v.hr_btn = "A"; v.hr_txt = T("PLAY"); break; }
    case SC_SETTINGS: {
        vrow *r = vr_need(nset); snprintf(bright_s, sizeof bright_s, "%d", brightness); snprintf(vol_s, sizeof vol_s, "%d", volume);
        if (!script) { int v = read_int("/var/lib/fkds/lilvo/s-volume", volume); if (v >= 0 && v <= 10) volume = v; snprintf(vol_s, sizeof vol_s, "%d", volume); }
        for (int i = 0; i < nset; i++) switch (SET[i]) {
            case S_WEB: r[i].label = T("Game Manager"); break;
            case S_VOLUME: r[i].label = T("Volume"); r[i].value = vol_s; r[i].lvl = volume + 1; break;
            case S_BRIGHT: r[i].label = T("Brightness"); r[i].value = bright_s; r[i].lvl = brightness + 1; break;
            case S_THEME: r[i].label = T("Theme"); r[i].value = th->name; break;
            case S_LANG: r[i].label = T("Language"); r[i].value = lang_zh ? "中文" : "English"; break;
            case S_SYSTEMS: { int n = 0, m = 0; for (int p = 0; p < NPLAT; p++) if (emu_bin(p)) { m++; n += plat_on[p]; } if (sys_auto) strcpy(sys_s, "AUTO"); else snprintf(sys_s, sizeof sys_s, T("%d of %d"), n, m); r[i].label = T("Systems"); r[i].value = sys_s; break; }
            case S_RESCAN: r[i].label = T("Rescan games"); break;
            case S_ABOUT: r[i].label = T("About"); break;
            case S_POWEROFF: r[i].label = T("Power off"); break;
        }
        v.title = T("SETTINGS"); v.rows = r; v.n = nset; v.sel = set_sel;
        { static int top; int rows = th->rows_titled; if (set_sel < top) top = set_sel; if (set_sel >= top + rows) top = set_sel - rows + 1; if (top > nset - rows) top = nset - rows; if (top < 0) top = 0; v.top = top; }      /* 21：多了 Theme 一行，BASIC 一屏放不下 6 行 */
        v.hl_btn = "B"; v.hl_txt = T("BACK");
        if (SET[set_sel] == S_BRIGHT || SET[set_sel] == S_VOLUME || SET[set_sel] == S_THEME || SET[set_sel] == S_LANG) { v.hr_btn = "< >"; v.hr_txt = SET[set_sel] == S_THEME || SET[set_sel] == S_LANG ? T("CHANGE") : T("ADJUST"); } else { v.hr_btn = "A"; v.hr_txt = "OK"; }
        break; }
    case SC_RESUMEQ: {
        static vrow Q[2]; Q[0].label = T("Resume"); Q[1].label = T("Start game"); v.plat = rq_game < NG ? G[rq_game].plat : -1;
        v.title = rq_title; v.rows = Q; v.n = 2; v.sel = rq_sel; v.thumb = rq_thumb_ok ? rq_thumb : 0; v.msg_body = rq_info;
        v.hl_btn = "B"; v.hl_txt = T("BACK"); v.hr_btn = "A"; v.hr_txt = "OK"; break; }
    case SC_SYSTEMS: {
        vrow *r = vr_need(nsys + 1); r[0].label = "AUTO"; r[0].chk = sys_auto ? 2 : 1;
        for (int i = 0; i < nsys; i++) { r[i + 1].label = PLAT_NAME[SYS[i]]; r[i + 1].chk = sys_auto ? (lib_count(SYS[i]) ? 4 : 3) : plat_on[SYS[i]] ? 2 : 1; }      /* AUTO 时灰着显示"现在算不算开" */
        v.title = T("SYSTEMS"); v.rows = r; v.n = nsys + 1; v.sel = sys_sel; v.top = sys_top; v.hl_btn = "B"; v.hl_txt = T("BACK"); if (!sys_auto || !sys_sel) { v.hr_btn = "A"; v.hr_txt = T("ON/OFF"); } break; }
    case SC_ABOUT: v.title = T("ABOUT"); v.rows = AB; v.n = nab; v.sel = -1; v.hl_btn = "B"; v.hl_txt = T("BACK"); break;
    }
    skin_set(th->id); th->draw(&cv, &v, now_ms() / 1000.f);
    if (osd_active(&osd, now_ms())) osd_draw(&cv, &osd);
}

/* ---------- 电池、输入设备 ---------- */
static void battery_poll(void) {
    struct stat st; if (stat("/run/fkds/battery", &st) || st.st_mtime < time(0) - 15) { if (bat_ok) { bat_ok = 0; dirty = 1; } return; }
    FILE *f = fopen("/run/fkds/battery", "r"); if (!f) return;
    char l[96]; int pct = bat_pct, chg = bat_chg, present = 1;
    while (fgets(l, sizeof l, f)) { char k[32]; int v; if (sscanf(l, "%31[a-z_]=%d", k, &v) != 2) continue;
        if (!strcmp(k, "pct")) pct = v; else if (!strcmp(k, "charging")) chg = v; else if (!strcmp(k, "present")) present = v; else if (!strcmp(k, "mv")) bat_mv = v; else if (!strcmp(k, "usb")) bat_usb = v; }
    fclose(f);
    int shown = (pct * 12 + 50) / 100, was = (bat_pct * 12 + 50) / 100;          /* 图标只有 12 格，格数变了才重画 */
    if (present != bat_ok || chg != bat_chg || shown != was || (pct < 15) != (bat_pct < 15)) dirty = 1;
    bat_ok = present; bat_pct = pct; bat_chg = chg;
    if (screen == SC_ABOUT) { build_about(); dirty = 1; }
}
#define MAXEV 6
static struct { int fd; char path[40]; } EV[MAXEV]; static int nev;
static void input_scan(void) {
    { const char *kf = getenv("LILVO_S_KEYFIFO"); if (kf && !nev) { int fd = open(kf, O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (fd >= 0) { EV[0].fd = fd; strcpy(EV[0].path, "test keys"); nev = 1; } } }      /* 电脑上自测用 */
    DIR *d = opendir("/dev/input"); if (!d) return; struct dirent *e;
    while ((e = readdir(d)) && nev < MAXEV) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[40]; snprintf(p, sizeof p, "/dev/input/%.20s", e->d_name);
        int known = 0; for (int i = 0; i < nev; i++) if (!strcmp(EV[i].path, p)) known = 1;
        if (known) continue;
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC); if (fd < 0) continue;
        unsigned long bits[KEY_MAX / (8 * sizeof(long)) + 1]; memset(bits, 0, sizeof bits); ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits);
        if (!((bits[KEY_UP / (8 * sizeof(long))] >> (KEY_UP % (8 * sizeof(long)))) & 1)) { close(fd); continue; }
        char name[64] = ""; ioctl(fd, EVIOCGNAME(sizeof name), name); sl_log("input: %s (%s)", p, name);
        EV[nev].fd = fd; strcpy(EV[nev].path, p); nev++;
    }
    closedir(d);
}
static int keymap(int code) {
    switch (code) {
    case KEY_UP: return K_UP; case KEY_DOWN: return K_DOWN; case KEY_LEFT: return K_LEFT; case KEY_RIGHT: return K_RIGHT;
    case KEY_SPACE: return K_A; case KEY_LEFTCTRL: return K_B; case KEY_LEFTSHIFT: return K_X; case KEY_LEFTALT: return K_Y;
    case KEY_E: return K_L; case KEY_T: return K_R; case KEY_ENTER: return K_START; case KEY_RIGHTCTRL: return K_SELECT; case KEY_MENU: return K_MENU;
    }
    return -1;
}

/* ---------- 电脑上出图 ---------- */
static void shot(const char *dir, const char *name) {
    render(); char p[400]; snprintf(p, sizeof p, "%s/%s.raw", dir, name); FILE *f = fopen(p, "wb"); if (!f) { perror(p); exit(1); }
    fwrite(cv.px, 4, SW * SH, f); fclose(f);
}
static int run_script(const char *dir, char *cmds) {
    static const char *N[NKEY] = { "u", "d", "l", "r", "a", "b", "x", "y", "L", "R", "start", "select", "menu" };
    script = 1; fake_ms = 100000; sys_load(); bat_ok = 1; bat_pct = 72; strcpy(clock_s, getenv("LILVO_S_CLOCK") ? getenv("LILVO_S_CLOCK") : "20:48");
    rescan("script"); go_home();
    for (char *c = strtok(cmds, " \n"); c; c = strtok(0, " \n")) {
        if (!strncmp(c, "shot:", 5)) shot(dir, c + 5);
        else if (!strncmp(c, "wait:", 5)) fake_ms += atoi(c + 5);
        else if (!strncmp(c, "bat:", 4)) { bat_pct = atoi(c + 4); bat_chg = strchr(c, 'c') != 0; bat_mv = 3300 + bat_pct * 9; }
        else if (!strncmp(c, "boot:", 5)) { screen = SC_BOOT; boot_p = atoi(c + 5) / 100.f; }
        else if (!strncmp(c, "vol:", 4) || !strncmp(c, "bri:", 4)) { osd.kind = c[0] == 'v' ? OSD_VOL : OSD_BRIGHT; osd.level = atoi(c + 4); osd.until_ms = fake_ms + 1500; }
        else if (!strncmp(c, "loading:", 8)) { int k = atoi(c + 8); screen = SC_LOADING; ld_plat = G[GL[game_sel]].plat; snprintf(ld_title, sizeof ld_title, "%s", G[GL[game_sel]].title); ld_thumb = k && rq_thumb_ok; ld_info[0] = 0; if (ld_thumb) snprintf(ld_info, sizeof ld_info, "%s", rq_info); strcpy(ld_what, k ? T("Resuming...") : T("Loading...")); }
        else if (!strcmp(c, "home")) go_home();
        else if (!strncmp(c, "theme:", 6)) set_theme(atoi(c + 6));
        else if (!strncmp(c, "run:", 4)) { for (int n = atoi(c + 4) / 50; n > 0; n--) { fake_ms += 50; render(); } }
        else if (!strncmp(c, "web:", 4)) { web_open(SC_SETTINGS); web_st = atoi(c + 4); }
        else if (!strcmp(c, "lowbat")) osd_set(&osd, OSD_TEXT, T("Battery 10%. Plug in to charge"), fake_ms);
        else if (!strcmp(c, "rescan")) rescan("script");
        else if (!strncmp(c, "hold:", 5)) { int k = -1; char *x = strchr(c + 5, ':'); int n = x ? atoi(x + 1) : 10; if (x) *x = 0;
            for (int i = 0; i < NKEY; i++) if (!strcmp(c + 5, N[i])) k = i;
            if (k < 0) { fprintf(stderr, "bad key %s\n", c); return 1; }
            on_key(k, 0); for (int i = 0; i < n; i++) on_key(k, 1); }
        else { int k = -1; for (int i = 0; i < NKEY; i++) if (!strcmp(c, N[i])) k = i;
            if (k < 0) { fprintf(stderr, "bad command %s\n", c); return 1; }
            on_key(k, 0); fake_ms += 50; }
        printf("%-14s screen %d  home %d/%d top %d  game %d/%d top %d  set %d  toast \"%s\"\n", c, screen, home_sel, nhome, home_top, game_sel, ngl, game_top, set_sel, toast[0] && fake_ms < toast_until ? toast : "");
    }
    return 0;
}
static void input_drain(void) { struct input_event ie[16]; for (int i = 0; i < nev; i++) while (read(EV[i].fd, ie, sizeof ie) > 0) {} }
static void on_term(int s) { (void)s; quit = 1; }

int main(int argc, char **argv) {
    lang_load();
    const char *e = getenv("LILVO_S_ROMS"); if (e) roms = e;
    e = getenv("LILVO_S_THEME"); char tid[32] = "";
    if (e) snprintf(tid, sizeof tid, "%s", e); else { FILE *f = fopen("/var/lib/fkds/lilvo/s-theme", "r"); if (f) { if (fscanf(f, "%31s", tid) != 1) tid[0] = 0; fclose(f); } }
    for (int i = 0; i < NTHEME; i++) if (!strcmp(THEMES[i]->id, tid)) { th_i = i; th = THEMES[i]; }
    if (argc >= 4 && !strcmp(argv[1], "script")) return run_script(argv[2], argv[3]);
    signal(SIGTERM, on_term); signal(SIGINT, on_term); signal(SIGPIPE, SIG_IGN);
    brightness = read_int("/var/lib/fkds/lilvo/brightness", 8); if (brightness < 1) brightness = 1; if (brightness > 10) brightness = 10;
    sl_log("lilvo_s: theme %s, roms %s", th->id, roms);
    unlink("/run/fkds/web-open"); { char p[16]; snprintf(p, sizeof p, "%d", getpid()); write_str("/run/fkds/s-ui.pid", p); }      /* 24：网页服务看这两个文件 */
    for (int i = 0; i < 100 && disp_open() < 0; i++) usleep(50000);
    if (disp_open() < 0) sl_log("display service not reachable yet (will keep trying)");
    sys_load(); int cached = lib_cache_load() == 0; sl_log("saved library: %s, %d games", cached ? "ok" : "none", NG);
    render(); disp_present(); sl_log("first frame"); bt_mark("screen");
    int ready = 0, held = -1, first_list = 0, hold_home = 0; long long lit = 0, t_start = now_ms(); key_since = t_start; long long next_rep = 0, t_house = 0, t_input = 0, t_tick = 0, lib_seen = -1;
    while (!quit) {
        long long t = now_ms();
        if (screen == SC_BOOT) {      /* 进度条：等游戏分区时慢慢逼近 55%，挂好了到 80%，扫完库补满 */
            static long long bt; float dt = bt ? (t - bt) / 1000.f : 0; bt = t; boot_p += (boot_cap - boot_p) * (1 - expf(-2.2f * dt)); if (t - t_tick >= 90) dirty = 1;      /* 单核：别画太勤，和挂分区抢时间 */
            if (!ready && (exists("/run/fkds/storage-ready") || exists("/run/fkds/storage-dev"))) t_house = 0; }
        if (!lit && exists("/run/fkds/sdisp.ready")) lit = t;
        if (hold_home && screen == SC_BOOT && ((lit && t - lit >= 700) || t - t_start > 4000)) { hold_home = 0; boot_p = 1; go_home(); }
        if (t - t_house >= 1000) {
            t_house = t; battery_poll(); clock_poll(); web_poll(t);
            if (dsock < 0 && disp_open() == 0) { sl_log("display service connected"); dirty = 1; }   /* 显示服务晚起来 / 重启过：连上后重画 */
            if (!ready && (exists("/run/fkds/storage-ready") || exists("/run/fkds/storage-dev"))) { ready = 1; bt_mark("storage");
                /* 17：有上次的列表就直接用，不等扫卡；没有（第一次）才当场扫。上次是合盖 / 关机时还在游戏里 → 直接进游戏，列表都不画。
                   记号先删再开游戏：读档出问题也不会每次开机都卡在同一个游戏。 */
                if (cached) build_home(); else { boot_p = .8f; render(); disp_present(); rescan("first scan"); screen = SC_BOOT; }
                bg_want = cached; int resumed = 0;
                { FILE *mf = fopen("/var/lib/fkds/lilvo/s-resume", "r"); char rp[600] = "", info[80] = "";
                  if (mf) { if (!fgets(rp, sizeof rp, mf)) rp[0] = 0; if (!fgets(info, sizeof info, mf)) info[0] = 0; fclose(mf); rp[strcspn(rp, "\r\n")] = 0; info[strcspn(info, "\r\n")] = 0;
                    unlink("/var/lib/fkds/lilvo/s-resume"); sl_log("resume marker: %s (%s)", rp, info);
                    int hit = -1; for (int i = 0; i < NG; i++) if (!strcmp(G[i].path, rp)) hit = i;
                    if (hit < 0 && cached && exists(rp)) { rescan("resume: game not in the saved list"); for (int i = 0; i < NG; i++) if (!strcmp(G[i].path, rp)) hit = i; }
                    if (hit >= 0 && exists(rp)) { for (int h = 0; h < nhome; h++) if (HI[h].kind == G[hit].plat) { home_sel = h; move(&home_sel, &home_top, nhome, th->rows_plain, 0, 0); }
                                    boot_p = 1; render(); disp_present(); launch(hit, 1); resumed = 1; }
                    else sl_log("resume: that game is not on the card any more"); } }
                /* 21：没有要接着玩的游戏时，Logo 从屏真正点亮起至少留 0.7 秒。以前列表准备得太快，屏还在初始化，Logo 那一帧就被列表盖掉了 */
                if (resumed) go_home(); else { hold_home = 1; boot_cap = 1; }
                /* 测试：LILVO_S_AUTOLAUNCH=游戏完整路径，扫完库直接开这个游戏 */
                const char *al = getenv("LILVO_S_AUTOLAUNCH"); if (al && !resumed) for (int i = 0; i < NG; i++) if (!strcmp(G[i].path, al)) { hold_home = 0; go_home(); render(); disp_present(); launch(i, 0); break; } }
            if (ready) { struct stat st; long long m = stat("/run/fkds/library-changed", &st) ? 0 : (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
                if (lib_seen < 0) lib_seen = m; else if (m != lib_seen) { lib_seen = m; rescan("changed on the web page"); } }
        }
        if (t - t_input >= 2000 || !nev) { t_input = t; input_scan(); }
        if (osd_poll(&osd, t)) {      /* Fn + 方向键调了音量 / 亮度（lilvo_s_keyd 写 /run/fkds/s-osd）、低电量提醒；设置页里的数字跟着变 */
            int b = read_int("/var/lib/fkds/lilvo/brightness", brightness); if (b >= 1 && b <= 10) brightness = b;
            if (osd.kind == OSD_TEXT) { say("%s", osd.text); toast_until = t + 3500; osd.kind = OSD_NONE; }      /* 一句话的提示放屏幕底部，不盖列表 */
            dirty = 1; }
        if (osd.kind && !osd_active(&osd, t)) dirty = 1;
        if (ready && first_list) { if (bg_want) bg_scan_start(); bg_scan_poll(); }
        if (pre_pid > 0 && screen != SC_RESUMEQ) pre_cancel();      /* 22：按 B 退回、卡上内容变了等等 */
        if (toast[0] && t >= toast_until) { toast[0] = 0; dirty = 1; }
        if (th->tick_ms && screen != SC_BOOT && t - t_tick >= th_next_ms) dirty = 1;      /* 21：间隔由主题每次画完定 */
        if (dirty) { dirty = 0; t_tick = t; render(); disp_present(); if (ready && !first_list && screen != SC_BOOT) { first_list = 1; bt_mark("list"); { FILE *u = fopen("/run/fkds/ui-ready", "w"); if (u) fclose(u); } sl_log("first list frame (%d systems, %d games)", nhome, NG); } }
        struct pollfd pf[MAXEV]; for (int i = 0; i < nev; i++) { pf[i].fd = EV[i].fd; pf[i].events = POLLIN; }
        int to = screen == SC_BOOT ? 20 : 120; if (held >= 0) { long long d = next_rep - now_ms(); to = d < 0 ? 0 : d > 120 ? 120 : (int)d; }
        if (th->tick_ms) { long long d = t_tick + th_next_ms - now_ms(); if (d < 1) d = 1; if (to > d) to = (int)d; }
        if (dirty) to = 0;
        poll(pf, nev, to);
        for (int i = 0; i < nev; i++) {
            if (pf[i].revents & (POLLERR | POLLHUP)) { sl_log("input: %s gone", EV[i].path); close(EV[i].fd); EV[i] = EV[--nev]; break; }
            if (!(pf[i].revents & POLLIN)) continue;
            struct input_event ie[16]; int n = read(EV[i].fd, ie, sizeof ie);
            for (int j = 0; j < n / (int)sizeof *ie; j++) {
                if (ie[j].type != EV_KEY || ie[j].value == 2) continue;
                int k = keymap(ie[j].code); if (k < 0) continue;
                if (ie[j].value) { on_key(k, 0); if (k <= K_RIGHT || k == K_L || k == K_R) { held = k; next_rep = now_ms() + 350; } }
                else if (k == held) held = -1;
            }
        }
        if (held >= 0 && now_ms() >= next_rep) { on_key(held, 1); next_rep = now_ms() + 90; }
    }
    pre_cancel();
    return 0;
}
