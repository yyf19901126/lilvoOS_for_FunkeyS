// sl_lib.c —— LILVO S 游戏库：扫 /boot/fkds/roms/<平台>/ 下的游戏；最近玩过的记录。
//   从 DS Micro 的 lib.c 精简来的（去掉 NDS、封面、游戏时长），文件夹名和扩展名规则不变，所以网页的文件管理照常用。
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <strings.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include "sl.h"
void sl_log(const char *fmt, ...);

const char *PLAT_ID[NPLAT] = { "GB", "GBC", "GBA", "NES", "SNES", "MD", "SMS", "GG", "PCE", "PS1", "NGP", "WS", "LYNX" };
const char *PLAT_NAME[NPLAT] = { "Game Boy", "Game Boy Color", "Game Boy Advance", "NES", "Super Nintendo", "Mega Drive", "Master System", "Game Gear",
                                 "PC Engine", "PlayStation", "Neo Geo Pocket", "WonderSwan", "Atari Lynx" };
game *G; int NG; static int cap;
static const struct { const char *ext; int plat; } EXT[] = {
    { "gba", P_GBA }, { "gbc", P_GBC }, { "gb", P_GB }, { "nes", P_NES }, { "unf", P_NES }, { "sfc", P_SNES }, { "smc", P_SNES },
    { "md", P_MD }, { "gen", P_MD }, { "smd", P_MD }, { "sms", P_SMS }, { "gg", P_GG }, { "pce", P_PCE },
    { "pbp", P_PS1 }, { "cue", P_PS1 }, { "chd", P_PS1 }, { "iso", P_PS1 }, { "bin", P_PS1 }, { "img", P_PS1 }, { "ngp", P_NGP }, { "ngc", P_NGP }, { "ws", P_WS }, { "wsc", P_WS }, { "lnx", P_LYNX },
};
static void title_from_file(game *g, const char *name) {
    char t[256]; snprintf(t, sizeof t, "%s", name);
    char *dot = strrchr(t, '.'); if (dot) *dot = 0;
    for (char *p = t; *p; p++) if (*p == '_') *p = ' ';
    for (;;) {                                         /* 去掉结尾的 (USA) [!] 之类 */
        int n = (int)strlen(t); while (n && t[n - 1] == ' ') t[--n] = 0;
        if (n && (t[n - 1] == ')' || t[n - 1] == ']')) { char *o = strrchr(t, t[n - 1] == ')' ? '(' : '['); if (o && o > t) { *o = 0; continue; } }
        break;
    }
    snprintf(g->title, sizeof g->title, "%s", t);
}
/* 排序键：英文字母小写；中日韩字换成首字母（拼音 / 罗马字）；其他符号去掉 */
static void finish(game *g) {
    const char *s = g->title;
    if (!strncasecmp(s, "the ", 4)) s += 4;
    int i = 0;
    while (*s && i < 126) {
        int cp = g_utf8_next(&s);
        if (cp < 0x80) { if (isalnum(cp) || cp == ' ') g->sortkey[i++] = (char)tolower(cp); }
        else { int ini = cjk_initial(cp); if (ini) g->sortkey[i++] = (char)tolower(ini); }
    }
    g->sortkey[i] = 0;
}
static int dir_plat(const char *dir) {
    const char *b = strrchr(dir, '/'); b = b ? b + 1 : dir;
    for (int p = 0; p < NPLAT; p++) if (!strcasecmp(b, PLAT_ID[p])) return p;
    return -1;
}
/* PS1 的 .bin / .img 可以单独当游戏，但被同目录 .cue 引用的轨道文件不单独列出来 */
static int cue_uses(const char *dir, const char *name) {
    DIR *d = opendir(dir); if (!d) return 0; struct dirent *e; int hit = 0;
    while (!hit && (e = readdir(d))) {
        const char *x = strrchr(e->d_name, '.'); if (!x || strcasecmp(x, ".cue")) continue;
        char p[800]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name); FILE *f = fopen(p, "r"); if (!f) continue;
        static char b[65536]; size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0;
        if (strcasestr(b, name)) hit = 1;
    }
    closedir(d); return hit;
}
/* 每个平台的模拟器能玩的扩展名——和网页后台 fkds_fm.c 的表保持一致 */
static int plat_plays(int plat, const char *x) {
    const char *L = plat == P_GBA ? "gba agb" : plat == P_GBC ? "gbc gb" : plat == P_GB ? "gb dmg sgb gbc" : plat == P_PS1 ? "cue bin img chd pbp iso" :
                    plat == P_PCE ? "pce cue chd" : plat == P_NGP ? "ngp ngc ngpc npc" : plat == P_WS ? "ws wsc pc2" : plat == P_LYNX ? "lnx" :
                    plat == P_SMS ? "sms" : plat == P_GG ? "gg" : plat == P_SNES ? "sfc smc fig swc" : plat == P_MD ? "md gen smd bin" : 0;      /* 23：加 SNES、MD。MD 的 .bin 只在 MD 文件夹里认 */
    if (!L) { for (size_t i = 0; i < sizeof EXT / sizeof *EXT; i++) if (EXT[i].plat == plat && !strcasecmp(x, EXT[i].ext)) return 1; return 0; }
    size_t n = strlen(x); if (!n) return 0;
    for (const char *s = L; *s; ) { const char *e = strchr(s, ' '); size_t l = e ? (size_t)(e - s) : strlen(s); if (l == n && !strncasecmp(s, x, n)) return 1; s += l; if (*s) s++; }
    return 0;
}
static void scan_in(const char *dir, int depth, int fplat) {
    DIR *d = opendir(dir); if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[512]; if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p) continue;
        struct stat st; if (stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) { if (depth < 2) { int dp = dir_plat(p); scan_in(p, depth + 1, fplat >= 0 ? fplat : dp); } continue; }
        const char *x = strrchr(e->d_name, '.'); if (!x) continue; x++;
        int plat = -1;
        if (fplat >= 0) { if (!plat_plays(fplat, x)) continue; plat = fplat; }   /* 平台文件夹里按文件夹定平台（.gb 放进 GBC 照样当 GBC） */
        else for (size_t i = 0; i < sizeof EXT / sizeof *EXT; i++) if (!strcasecmp(x, EXT[i].ext)) plat = EXT[i].plat;
        if (plat < 0) continue;
        if (plat == P_PS1 && (!strcasecmp(x, "bin") || !strcasecmp(x, "img")) && cue_uses(dir, e->d_name)) continue;
        if (NG == cap) { cap = cap ? cap * 2 : 64; G = realloc(G, cap * sizeof *G); }
        game *g = &G[NG++]; memset(g, 0, sizeof *g);
        snprintf(g->path, sizeof g->path, "%s", p); g->plat = plat; g->size = st.st_size;
        title_from_file(g, e->d_name); finish(g);
    }
    closedir(d);
}
static int cmpg(const void *a, const void *b) { int r = strcmp(((const game *)a)->sortkey, ((const game *)b)->sortkey); return r ? r : strcmp(((const game *)a)->path, ((const game *)b)->path); }
void lib_scan(const char *dir) { NG = 0; scan_in(dir, 0, -1); if (NG) qsort(G, NG, sizeof *G, cmpg); recent_load(); }
/* 17：游戏列表缓存。开机先用它出列表，扫卡放到后台，有变化才重写这个文件。一行：平台 大小 标题 排序键 路径（制表符分开） */
static const char *cache_path(void) { const char *e = getenv("LILVO_S_LIBCACHE"); return e ? e : "/var/lib/fkds/lilvo/s-library.txt"; }
#define CACHE_HEAD "lilvo-s-library 1\n"
int lib_cache_load(void) {
    FILE *f = fopen(cache_path(), "r"); if (!f) return -1;
    char l[1100]; if (!fgets(l, sizeof l, f) || strcmp(l, CACHE_HEAD)) { fclose(f); return -1; }
    int ended = 0; NG = 0;
    while (fgets(l, sizeof l, f)) {
        if (!strcmp(l, "end\n")) { ended = 1; break; }
        l[strcspn(l, "\n")] = 0; char *p[5], *q = l; int k = 0; for (; k < 5 && q; k++) { p[k] = q; q = strchr(q, '\t'); if (q && k < 4) *q++ = 0; }
        int plat = k == 5 ? atoi(p[0]) : -1; if (plat < 0 || plat >= NPLAT || !*p[4]) { ended = 0; break; }
        if (NG == cap) { cap = cap ? cap * 2 : 64; G = realloc(G, cap * sizeof *G); }
        game *g = &G[NG++]; memset(g, 0, sizeof *g); g->plat = plat; g->size = atoll(p[1]);
        snprintf(g->title, sizeof g->title, "%s", p[2]); snprintf(g->sortkey, sizeof g->sortkey, "%s", p[3]); snprintf(g->path, sizeof g->path, "%s", p[4]);
    }
    fclose(f); if (!ended) { NG = 0; return -1; }        /* 没写完 / 坏了：当没有 */
    recent_load(); return 0;
}
int lib_cache_save(void) {
    size_t c = 64 + (size_t)NG * 900, n = 0; char *b = malloc(c); if (!b) return -1;
    n += snprintf(b, c, CACHE_HEAD);
    for (int i = 0; i < NG; i++) if (!strpbrk(G[i].path, "\t\n") && !strpbrk(G[i].title, "\t\n")) n += snprintf(b + n, c - n, "%d\t%lld\t%s\t%s\t%s\n", G[i].plat, G[i].size, G[i].title, G[i].sortkey, G[i].path);
    n += snprintf(b + n, c - n, "end\n");
    int same = 0; FILE *f = fopen(cache_path(), "r");
    if (f) { char *o = malloc(n + 1); if (o) { size_t r = fread(o, 1, n + 1, f); same = r == n && !memcmp(o, b, n); free(o); } fclose(f); }
    if (same) { free(b); return 0; }
    char t[300]; snprintf(t, sizeof t, "%s.tmp", cache_path()); f = fopen(t, "w"); int ok = 0;
    if (f) { ok = fwrite(b, 1, n, f) == n; if (fflush(f) || fsync(fileno(f))) ok = 0; fclose(f); if (ok) ok = !rename(t, cache_path()); else unlink(t); }
    free(b); return ok ? 1 : -1;
}
int lib_count(int plat) { int n = 0; for (int i = 0; i < NG; i++) n += G[i].plat == plat; return n; }

/* 建好 roms/<平台> 文件夹 + 说明文件；直接放在 roms/ 下的游戏按扩展名挪进对应文件夹（目标已有同名文件就不动） */
void lib_prepare(const char *roms) {
    mkdir(roms, 0777);
    char p[700], q[900]; struct stat st;
    for (int i = 0; i < NPLAT; i++) { snprintf(p, sizeof p, "%s/%s", roms, PLAT_ID[i]); mkdir(p, 0777); }
    snprintf(p, sizeof p, "%s/README.txt", roms);
    if (stat(p, &st)) {
        FILE *f = fopen(p, "w");
        if (f) {
            fprintf(f, "LILVO S 游戏文件夹\r\n- 游戏放进对应平台的文件夹，比如 GBA 游戏放 GBA/。直接放在这里的游戏，开机或 Settings > Rescan games 时会自动挪进去。\r\n"
                       "- 平台文件夹里可以再分子文件夹（一层）。\r\n\r\nPut games in the folder of their system (e.g. GBA/).\r\n\r\n");
            for (int i = 0; i < NPLAT; i++) {
                fprintf(f, "%-5s %s (", PLAT_ID[i], PLAT_NAME[i]);
                int first = 1; for (size_t k = 0; k < sizeof EXT / sizeof *EXT; k++) if (EXT[k].plat == i) { fprintf(f, "%s.%s", first ? "" : " ", EXT[k].ext); first = 0; }
                fprintf(f, ")\r\n");
            }
            fclose(f);
        }
    }
    DIR *d = opendir(roms); if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", roms, e->d_name);
        if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
        const char *x = strrchr(e->d_name, '.'); if (!x) continue; x++;
        int plat = -1; for (size_t k = 0; k < sizeof EXT / sizeof *EXT; k++) if (!strcasecmp(x, EXT[k].ext)) plat = EXT[k].plat;
        if (plat < 0) continue;
        snprintf(q, sizeof q, "%s/%s/%s", roms, PLAT_ID[plat], e->d_name);
        if (stat(q, &st)) { if (rename(p, q) == 0) sl_log("roms: %s -> %s", p, q); else sl_log("roms: move %s failed", p); }
    }
    closedir(d);
}

/* ---------- 模拟器（程序名和 DS Micro 一样） ---------- */
static const char *EMU[NPLAT] = { [P_GBA] = "fkds_retro_gba", [P_GB] = "fkds_retro_gb", [P_GBC] = "fkds_retro_gb", [P_PS1] = "fkds_retro_ps1", [P_NES] = "fkds_retro_nes",
    [P_SNES] = "fkds_retro_snes", [P_MD] = "fkds_retro_md", [P_PCE] = "fkds_retro_pce", [P_NGP] = "fkds_retro_ngp", [P_WS] = "fkds_retro_ws", [P_LYNX] = "fkds_retro_lynx",
    [P_SMS] = "fkds_retro_sms", [P_GG] = "fkds_retro_sms" };
const char *emu_bin(int plat) {
    static char p[200]; if (plat < 0 || plat >= NPLAT || !EMU[plat]) return 0;
    const char *d = getenv("LILVO_EMU_DIR"); snprintf(p, sizeof p, "%s/s-emu/%s", d ? d : "/opt/fkds", EMU[plat]);
    return access(p, X_OK) ? 0 : p;
}

/* ---------- 最近玩过（存完整路径，一行一个，新的在前） ---------- */
int RECENT[NRECENT], NREC;
static const char *rec_path(void) { const char *e = getenv("LILVO_S_RECENT"); return e ? e : "/var/lib/fkds/lilvo/s-recent.txt"; }
void recent_load(void) {
    NREC = 0; FILE *f = fopen(rec_path(), "r"); if (!f) return;
    char l[600];
    while (NREC < NRECENT && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        for (int i = 0; i < NG; i++) if (!strcmp(G[i].path, l)) { RECENT[NREC++] = i; break; }
    }
    fclose(f);
}
void recent_add(const game *g) {
    char tmp[300]; snprintf(tmp, sizeof tmp, "%s.tmp", rec_path());
    FILE *f = fopen(tmp, "w"); if (!f) return;
    fprintf(f, "%s\n", g->path);
    for (int i = 0, n = 1; i < NREC && n < NRECENT; i++) if (strcmp(G[RECENT[i]].path, g->path)) { fprintf(f, "%s\n", G[RECENT[i]].path); n++; }
    fclose(f); rename(tmp, rec_path()); recent_load();
}
