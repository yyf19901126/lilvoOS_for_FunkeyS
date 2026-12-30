// fkds_webd —— 网页远程的常驻服务（取代 busybox httpd + 每个请求一个 shell 的做法）
//
// 高频请求在本进程里直接处理，不启动任何子进程：
//   GET /api/key?down=a | up=a | tap=a     → 写 /run/fkds/key（fkds_inputd 的 FIFO）
//   GET /api/touch?d=x,y | m=x,y | u=x,y   → 写 /run/fkds/touch（libfkds 读）
//   GET /api/shot                          → 回 /run/fkds/screen.bmp，并刷新 /run/fkds/web（告诉 libfkds 继续截图）
//   GET /api/fps                           → "模拟器帧率 最慢一帧ms 屏上显示帧率 5秒丢帧数 SPI时钟MHz"（没有的项是 -1）
//   /fm/...                                → 网页文件管理（fkds_fm.c；36 起），在子进程里处理
//   其它路径                                → /opt/fkds/www 下的静态文件（/ = 文件管理页面，/remote.html = 网页远程）
// 低频请求（/cgi-bin/run、stop、info、roms、time、switch）照旧跑脚本，但在子进程里处理，不会卡住按键。
// 单线程 + poll，支持 HTTP/1.1 长连接（浏览器复用连接，按键请求不用每次重新握手）。
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

#ifndef WWW
#define WWW "/opt/fkds/www"
#endif
#define MAXC 32
typedef struct { int fd; char in[4096]; int inlen; char *out; size_t outlen, outoff; int close_after; } conn;
static conn C[MAXC];

static void out_append(conn *c, const void *d, size_t n) {
    c->out = realloc(c->out, c->outlen + n); memcpy(c->out + c->outlen, d, n); c->outlen += n;
}
static void respond(conn *c, int code, const char *status, const char *ctype, const void *body, size_t n) {
    char h[512];
    int hl = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n%s\r\n",
                      code, status, ctype, n, c->close_after ? "Connection: close\r\n" : "");
    out_append(c, h, hl); if (n) out_append(c, body, n);
}
static void text(conn *c, const char *s) { respond(c, 200, "OK", "text/plain; charset=utf-8", s, strlen(s)); }

/* 取查询参数，只保留安全字符 */
static int qget(const char *q, const char *key, char *val, int vmax) {
    size_t kl = strlen(key);
    for (const char *p = q; p && *p; ) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            p += kl + 1; int n = 0;
            while (*p && *p != '&' && n < vmax - 1) { char ch = *p++; if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ',' || ch == '-' || ch == '.') val[n++] = ch; }
            val[n] = 0; return 1;
        }
        p = strchr(p, '&'); if (p) p++;
    }
    return 0;
}
static int key_fd = -1, touch_fd = -1;
static void fifo_send(int *fd, const char *path, const char *line) {
    if (*fd < 0) *fd = open(path, O_WRONLY | O_NONBLOCK);          /* 没有读端时打开会失败，直接放弃这条 */
    if (*fd < 0) return;
    if (write(*fd, line, strlen(line)) < 0) { close(*fd); *fd = -1; }
}
static void api_key(conn *c, const char *q) {
    static const char *cmds[] = { "down", "up", "tap" }; char v[32], line[64];
    for (int i = 0; i < 3; i++) if (qget(q, cmds[i], v, sizeof v)) { snprintf(line, sizeof line, "%s %s\n", cmds[i], v); fifo_send(&key_fd, "/run/fkds/key", line); }
    text(c, "ok");
}
static void api_touch(conn *c, const char *q) {
    static const char *acts[] = { "d", "m", "u" }; char v[32], line[64]; int x, y;
    for (int i = 0; i < 3; i++) if (qget(q, acts[i], v, sizeof v) && sscanf(v, "%d,%d", &x, &y) == 2) {
        snprintf(line, sizeof line, "%s %d %d\n", acts[i], x, y); fifo_send(&touch_fd, "/run/fkds/touch", line);
    }
    text(c, "ok");
}
static char *slurp(const char *path, size_t *n, size_t max) {
    int fd = open(path, O_RDONLY); if (fd < 0) return 0;
    struct stat st; if (fstat(fd, &st) || (size_t)st.st_size > max) { close(fd); return 0; }
    char *b = malloc(st.st_size + 1); size_t got = 0;
    while (got < (size_t)st.st_size) { ssize_t r = read(fd, b + got, st.st_size - got); if (r <= 0) break; got += r; }
    close(fd); b[got] = 0; *n = got; return b;
}
static int fresh(const char *path, int secs) { struct stat st; return stat(path, &st) == 0 && time(0) - st.st_mtime <= secs; }
static void api_shot(conn *c) {
    int fd = open("/run/fkds/web", O_WRONLY | O_CREAT, 0666); if (fd >= 0) close(fd); utime("/run/fkds/web", 0);
    size_t n; char *b = fresh("/run/fkds/screen.bmp", 3) ? slurp("/run/fkds/screen.bmp", &n, 1 << 20) : 0;
    if (b) { respond(c, 200, "OK", "image/bmp", b, n); free(b); }
    else respond(c, 204, "No Content", "text/plain", "", 0);
}
static void api_fps(conn *c) {
    char res[96] = "";
    if (fresh("/run/fkds.log", 5)) {
        int fd = open("/run/fkds.log", O_RDONLY);
        if (fd >= 0) {
            char b[4097]; off_t end = lseek(fd, 0, SEEK_END), st = end > 4096 ? end - 4096 : 0;
            ssize_t r = pread(fd, b, 4096, st); close(fd);
            if (r > 0) {
                b[r] = 0; for (ssize_t i = 0; i < r; i++) if (!b[i]) b[i] = ' ';
                char *last = 0, *p = b; while ((p = strstr(p, "[MAIN] STAT emu "))) { last = p; p++; }
                float f, g; if (last && sscanf(last, "[MAIN] STAT emu %f fps, max frame gap %f", &f, &g) == 2) {
                    /* 推屏统计（屏上实际显示的帧率）：最后一条 "] STAT push"，每 5 秒一条 */
                    char *lp = 0; p = b; while ((p = strstr(p, "] STAT push "))) { lp = p; p++; }
                    float pf = -1, mhz = -1; long dr = -1;
                    if (lp) { if (sscanf(lp, "] STAT push %f fps, dropped %ld", &pf, &dr) != 2) { pf = -1; dr = -1; }
                              char *m = strstr(lp, ", spi "); if (m && m - lp < 400) sscanf(m, ", spi %f MHz", &mhz); }
                    snprintf(res, sizeof res, "%.1f %.1f %.1f %ld %.1f\n", f, g, pf, dr, mhz);
                }
            }
        }
    }
    text(c, res);
}
static const char *mime(const char *p) {
    const char *e = strrchr(p, '.'); if (!e) return "application/octet-stream";
    if (!strcmp(e, ".html")) return "text/html; charset=utf-8";
    if (!strcmp(e, ".js")) return "text/javascript";
    if (!strcmp(e, ".css")) return "text/css";
    if (!strcmp(e, ".png")) return "image/png";
    if (!strcmp(e, ".svg")) return "image/svg+xml";
    if (!strcmp(e, ".woff2")) return "font/woff2";
    if (!strcmp(e, ".bmp")) return "image/bmp";
    return "text/plain; charset=utf-8";
}
static void static_file(conn *c, const char *path) {
    if (strstr(path, "..")) { respond(c, 403, "Forbidden", "text/plain", "", 0); return; }
    char fp[1100]; snprintf(fp, sizeof fp, WWW "%s", !strcmp(path, "/") ? "/index.html" : path);
    size_t n; char *b = slurp(fp, &n, 4 << 20);
    if (!b) { respond(c, 404, "Not Found", "text/plain", "not found", 9); return; }
    respond(c, 200, "OK", mime(fp), b, n); free(b);
}
/* 36：文件管理：整条连接交给子进程（上传 / 下载可能很大、很久） */
void fm_handle(int fd, const char *method, const char *path, const char *query, const char *headers, const char *body, size_t body_n);
static void fm_fork(conn *c, const char *method, const char *path, const char *q, char *hdr_end) {
    pid_t pid = fork();
    if (pid < 0) { c->close_after = 1; respond(c, 500, "Error", "text/plain", "", 0); return; }
    if (pid > 0) { close(c->fd); c->fd = -1; c->inlen = 0; return; }
    for (int i = 0; i < MAXC; i++) if (C[i].fd >= 0 && &C[i] != c) close(C[i].fd);
    char *body = hdr_end + 4; size_t bn = c->inlen - (size_t)(body - c->in);
    fm_handle(c->fd, method, path, q, c->in, body, bn);
    _exit(0);
}
/* 低频的 CGI 脚本：fork 出来的子进程自己把响应写回 socket 然后退出，主循环不等它 */
static void cgi(conn *c, const char *path, const char *q) {
    const char *name = path + strlen("/cgi-bin/");
    if (!*name || strchr(name, '/') || strstr(name, "..") || name[0] == '_') { respond(c, 404, "Not Found", "text/plain", "", 0); return; }
    char sp[1100]; snprintf(sp, sizeof sp, WWW "/cgi-bin/%s", name);
    if (access(sp, X_OK)) { respond(c, 404, "Not Found", "text/plain", "", 0); return; }
    pid_t pid = fork();
    if (pid < 0) { respond(c, 500, "Error", "text/plain", "", 0); return; }
    if (pid > 0) { close(c->fd); c->fd = -1; c->inlen = 0; return; }       /* 父进程：这条连接交给子进程了 */
    /* 子进程 */
    for (int i = 0; i < MAXC; i++) if (C[i].fd >= 0 && &C[i] != c) close(C[i].fd);
    int pfd[2]; if (pipe(pfd)) _exit(1);
    pid_t sp2 = fork();
    if (sp2 == 0) {
        dup2(pfd[1], 1); close(pfd[0]); close(pfd[1]); int nul = open("/dev/null", O_RDWR); dup2(nul, 0); dup2(nul, 2);
        setenv("QUERY_STRING", q ? q : "", 1); setenv("REQUEST_METHOD", "GET", 1);
        if (chdir(WWW "/cgi-bin")) {}
        execl(sp, sp, (char *)0); _exit(127);
    }
    close(pfd[1]);
    char *o = 0; size_t on = 0; char b[4096]; ssize_t r;
    while ((r = read(pfd[0], b, sizeof b)) > 0) { o = realloc(o, on + r); memcpy(o + on, b, r); on += r; }
    waitpid(sp2, 0, 0);
    /* 拆出脚本自己的头（Content-Type / Status） */
    int code = 200; const char *ctype = "text/plain; charset=utf-8"; char ct[128] = ""; size_t bo = 0;
    if (o) {
        char *e = memmem(o, on, "\r\n\r\n", 4); size_t hl = 4; if (!e) { e = memmem(o, on, "\n\n", 2); hl = 2; }
        if (e) {
            *e = 0; bo = e - o + hl;
            for (char *ln = strtok(o, "\r\n"); ln; ln = strtok(0, "\r\n")) {
                if (!strncasecmp(ln, "Status:", 7)) code = atoi(ln + 7);
                else if (!strncasecmp(ln, "Content-Type:", 13)) { snprintf(ct, sizeof ct, "%s", ln + 13 + (ln[13] == ' ')); ctype = ct; }
            }
        }
    }
    c->close_after = 1; c->out = 0; c->outlen = 0;
    respond(c, code, code == 200 ? "OK" : "Status", ctype, o ? o + bo : "", o ? on - bo : 0);
    int fl = fcntl(c->fd, F_GETFL); fcntl(c->fd, F_SETFL, fl & ~O_NONBLOCK);
    size_t off = 0; while (off < c->outlen) { ssize_t w = write(c->fd, c->out + off, c->outlen - off); if (w <= 0) break; off += w; }
    _exit(0);
}
/* 24：LILVO S 的"游戏管理"。启动器打开那一页时建 /run/fkds/web-open，离开就删；没有它，网页只给一张"请先在掌机上打开"的说明。
   服务本身一直在（开机检查要看它）；启动器不在（崩了、没起来）时照常放行，留着救急。/var/lib/fkds/lilvo/s-web-always 存在 = 一直开着（开发用） */
#ifndef RUN
#define RUN "/run/fkds"
#endif
#define CLOSED "{\"error\":\"Game Manager is closed on the console\",\"closed\":true}"
static int web_open(void) {
    if (!access(RUN "/web-open", F_OK) || !access(RUN "/keys-missing", F_OK) /* 33：按键芯片没找到，没法按键打开游戏管理 */ || !access("/var/lib/fkds/lilvo/s-web-always", F_OK)) return 1;
    FILE *f = fopen(RUN "/s-ui.pid", "r"); int p = 0; if (f) { if (fscanf(f, "%d", &p) != 1) p = 0; fclose(f); }
    return p <= 0 || (kill(p, 0) && errno == ESRCH);
}
static void lang_js(conn *c) {      /* 语言跟掌机的设置走；/fm/open 给说明页轮询用 */
    char l[8] = "", o[64]; const char *e = getenv("LILVO_S_LANG"); if (e) snprintf(l, sizeof l, "%s", e); else { FILE *f = fopen("/var/lib/fkds/lilvo/s-lang", "r"); if (f) { if (fscanf(f, "%7s", l) != 1) l[0] = 0; fclose(f); } }
    int n = snprintf(o, sizeof o, "window.LANG=\"%s\";", strcmp(l, "zh") ? "en" : "zh"); respond(c, 200, "OK", "text/javascript; charset=utf-8", o, n);
}
static void handle(conn *c) {
    char *end = strstr(c->in, "\r\n\r\n"); if (!end) return;
    *end = 0;
    char method[8], target[1024]; if (sscanf(c->in, "%7s %1023s", method, target) != 2) { c->close_after = 1; respond(c, 400, "Bad Request", "text/plain", "", 0); goto done; }
    c->close_after = strcasestr(c->in, "Connection: close") != 0;
    char *q = strchr(target, '?'); if (q) *q++ = 0;
    int open_ = web_open();
    if (open_ && !strcmp(target, "/")) {      /* 25：是什么电脑打开的，记进 s-usb.txt（查 Windows 兼容用），同一台只记一次 */
        static char last[200]; const char *u = strcasestr(c->in, "\r\nUser-Agent:"); char ua[200] = ""; if (u) { u += 13; while (*u == ' ') u++; int n = strcspn(u, "\r\n"); snprintf(ua, sizeof ua, "%.*s", n > 190 ? 190 : n, u); }
        if (strcmp(ua, last)) { snprintf(last, sizeof last, "%s", ua); FILE *f = fopen("/var/lib/fkds/logs/s-usb.txt", "a"); if (f) { time_t t = time(0); struct tm tm; localtime_r(&t, &tm); fprintf(f, "%02d-%02d %02d:%02d:%02d page opened by: %s\n", tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, ua); fclose(f); } }
    }
    if (!strcmp(target, "/fm/lang.js")) lang_js(c);
    else if (!strcmp(target, "/fm/open")) respond(c, 200, "OK", "application/json", open_ ? "{\"open\":true}" : "{\"open\":false}", open_ ? 13 : 14);
    else if (!open_ && (!strncmp(target, "/fm/", 4) || !strncmp(target, "/api/", 5) || !strncmp(target, "/cgi-bin/", 9))) { c->close_after = 1; respond(c, 403, "Forbidden", "application/json; charset=utf-8", CLOSED, strlen(CLOSED)); }
    else if (!open_ && (!strcmp(target, "/") || !strcmp(target, "/index.html"))) static_file(c, "/closed.html");
    else if (!strcmp(target, "/api/key")) api_key(c, q);
    else if (!strcmp(target, "/api/touch")) api_touch(c, q);
    else if (!strcmp(target, "/api/shot")) api_shot(c);
    else if (!strcmp(target, "/api/fps")) api_fps(c);
    else if (!strncmp(target, "/cgi-bin/", 9)) { cgi(c, target, q); if (c->fd < 0) return; }
    else if (!strncmp(target, "/fm/", 4)) { if (!strcmp(target, "/fm/list")) { FILE *f = fopen(RUN "/web-hit", "w"); if (f) fclose(f); } fm_fork(c, method, target, q, end); if (c->fd < 0) return; }
    else static_file(c, target);
done:;
    size_t used = end + 4 - c->in; memmove(c->in, c->in + used, c->inlen - used); c->inlen -= used; c->in[c->inlen] = 0;
}
static void drop(conn *c) { if (c->fd >= 0) close(c->fd); c->fd = -1; free(c->out); c->out = 0; c->outlen = c->outoff = 0; c->inlen = 0; }

int main(int argc, char **argv) {
    int port = argc > 1 ? atoi(argv[1]) : 80;
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = SIG_DFL; sa.sa_flags = SA_NOCLDWAIT; sigaction(SIGCHLD, &sa, 0);
    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(port);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 16)) { perror("bind"); return 1; }
    fcntl(ls, F_SETFL, O_NONBLOCK);
    for (int i = 0; i < MAXC; i++) C[i].fd = -1;
    fprintf(stderr, "fkds_webd: listening on %d\n", port);
    for (;;) {
        struct pollfd pf[MAXC + 1]; int map[MAXC + 1], n = 0;
        pf[n].fd = ls; pf[n].events = POLLIN; map[n++] = -1;
        for (int i = 0; i < MAXC; i++) if (C[i].fd >= 0) { pf[n].fd = C[i].fd; pf[n].events = C[i].outoff < C[i].outlen ? POLLOUT : POLLIN; map[n++] = i; }
        if (poll(pf, n, -1) < 0) continue;
        for (int k = 0; k < n; k++) {
            if (!pf[k].revents) continue;
            if (map[k] < 0) {
                int fd; while ((fd = accept(ls, 0, 0)) >= 0) {
                    int i = 0; while (i < MAXC && C[i].fd >= 0) i++;
                    if (i == MAXC) { close(fd); continue; }
                    fcntl(fd, F_SETFL, O_NONBLOCK); setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                    memset(&C[i], 0, sizeof C[i]); C[i].fd = fd;
                }
                continue;
            }
            conn *c = &C[map[k]];
            if (pf[k].revents & POLLOUT) {
                ssize_t w = write(c->fd, c->out + c->outoff, c->outlen - c->outoff);
                if (w < 0 && errno != EAGAIN) { drop(c); continue; }
                if (w > 0) c->outoff += w;
                if (c->outoff >= c->outlen) { free(c->out); c->out = 0; c->outlen = c->outoff = 0; if (c->close_after) { drop(c); continue; } if (strstr(c->in, "\r\n\r\n")) handle(c); }
                continue;
            }
            if (pf[k].revents & (POLLIN | POLLHUP | POLLERR)) {
                ssize_t r = read(c->fd, c->in + c->inlen, sizeof c->in - 1 - c->inlen);
                if (r <= 0) { if (r < 0 && errno == EAGAIN) continue; drop(c); continue; }
                c->inlen += r; c->in[c->inlen] = 0;
                if (c->inlen >= (int)sizeof c->in - 1 && !strstr(c->in, "\r\n\r\n")) { drop(c); continue; }
                if (!c->outlen) handle(c);
                if (c->fd < 0) { c->fd = -1; free(c->out); c->out = 0; c->outlen = c->outoff = 0; }   /* 交给了 CGI 子进程 */
            }
        }
    }
}
