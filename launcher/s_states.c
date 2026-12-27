// s_states.c —— 见 s_states.h
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "s_states.h"
static const char *root(void) { const char *e = getenv("LILVO_S_DATA"); return e ? e : "/boot/fkds"; }      /* 测试时换目录 */
static const char *base(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
void st_path(const char *rom, int slot, const char *ext, char *out, size_t n) { snprintf(out, n, "%s/lilvo/states/%s.%d.%s", root(), base(rom), slot, ext); }
static void mkdirs(void) { char p[300]; snprintf(p, sizeof p, "%s/lilvo", root()); mkdir(p, 0777); snprintf(p, sizeof p, "%s/lilvo/states", root()); mkdir(p, 0777); }
int st_exists(const char *rom, int slot) { char p[900]; struct stat st; st_path(rom, slot, "dss", p, sizeof p); return !stat(p, &st) && st.st_size > 0; }
int st_newest(const char *rom) {
    int best = -1; long long bm = 0;
    for (int s = 0; s <= 4; s++) { char p[900]; struct stat st; st_path(rom, s, "dss", p, sizeof p); if (stat(p, &st) || st.st_size <= 0) continue;
        long long m = (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec; if (best < 0 || m > bm) { best = s; bm = m; } }
    return best;
}
int st_play(const char *rom, int slot) { char p[900]; int s = -1; st_path(rom, slot, "info", p, sizeof p); FILE *f = fopen(p, "r"); if (f) { if (fscanf(f, "play %d", &s) != 1) s = -1; fclose(f); } return s; }
int st_thumb(const char *rom, int slot, uint32_t *out) {
    char p[900]; st_path(rom, slot, "thumb", p, sizeof p); FILE *f = fopen(p, "rb"); if (!f) return -1;
    static uint8_t b[ST_TW * ST_TH * 3]; int ok = fread(b, 1, sizeof b, f) == sizeof b; fclose(f); if (!ok) return -1;
    for (int i = 0; i < ST_TW * ST_TH; i++) out[i] = (uint32_t)b[3 * i] << 16 | (uint32_t)b[3 * i + 1] << 8 | b[3 * i + 2];
    return 0;
}
void st_delete(const char *rom, int slot) { static const char *E[] = { "dss", "thumb", "info" }; char p[900]; for (int i = 0; i < 3; i++) { st_path(rom, slot, E[i], p, sizeof p); unlink(p); } }
int st_write(const char *path, const void *d, size_t n) {
    mkdirs(); char tmp[960]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0) return -1;
    size_t off = 0; while (off < n) { ssize_t w = write(fd, (const uint8_t *)d + off, n - off); if (w <= 0) { close(fd); unlink(tmp); return -1; } off += w; }
    if (fsync(fd)) { close(fd); unlink(tmp); return -1; }
    close(fd); if (rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}
static void pt_file(char *p, size_t n) { snprintf(p, n, "%s/lilvo/playtime.txt", root()); }
int pt_get(const char *rom) {
    char p[300], l[700], nm[600]; int s, r = 0; pt_file(p, sizeof p); FILE *f = fopen(p, "r"); if (!f) return 0;
    while (fgets(l, sizeof l, f)) if (sscanf(l, "%d\t%599[^\r\n]", &s, nm) == 2 && !strcmp(nm, base(rom))) r = s;
    fclose(f); return r;
}
void pt_add(const char *rom, int secs) {
    if (secs <= 0) return;
    char p[300], l[700], nm[600]; int s, done = 0; pt_file(p, sizeof p);
    size_t cap = 4096, n = 0; char *b = malloc(cap); if (!b) return;
    FILE *f = fopen(p, "r");
    #define PUT(sec, name) do { if (n + 720 > cap) { char *q = realloc(b, cap *= 2); if (!q) { free(b); if (f) fclose(f); return; } b = q; } n += snprintf(b + n, cap - n, "%d\t%s\n", sec, name); } while (0)
    if (f) { while (fgets(l, sizeof l, f)) if (sscanf(l, "%d\t%599[^\r\n]", &s, nm) == 2) { if (!strcmp(nm, base(rom))) { if (done) continue; s += secs; done = 1; } PUT(s, nm); } fclose(f); f = 0; }
    if (!done) PUT(secs, base(rom));
    st_write(p, b, n); free(b);
}
void st_migrate(const char *rom) {
    char dir[300]; snprintf(dir, sizeof dir, "%s/saves/states", root()); if (access(dir, F_OK)) return;
    char t[400]; snprintf(t, sizeof t, "%s", base(rom)); char *dot = strrchr(t, '.'); if (dot) *dot = 0;
    for (int s = 1; s <= 4; s++) { char a[900], b[900]; snprintf(a, sizeof a, "%s/%s.%d.state", dir, t, s); if (access(a, F_OK)) continue;
        st_path(rom, s, "dss", b, sizeof b); mkdirs(); if (access(b, F_OK) && !rename(a, b)) fprintf(stderr, "states: moved %s\n", a); }
}
