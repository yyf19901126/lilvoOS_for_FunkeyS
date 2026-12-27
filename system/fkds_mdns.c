// fkds_mdns —— 让电脑用 http://lilvo.local 找到掌机（2026-10-24，更新包 38）
//
// 最小的 mDNS（Bonjour）应答：只回答 "lilvo.local" 的 A 记录（IPv4 地址 = USB 网卡 usb0 的地址，默认 10.42.0.1）。
// Mac 自带 Bonjour，Windows 10 起也支持 .local。不广播服务、不做冲突检测（USB 线上只有掌机和一台电脑）。
// 网卡还没起来时每 2 秒重试加入组播；之后每 10 秒再加一次（USB 重新插拔后网卡会重建）。
// 用法：fkds_mdns [名字]（默认 lilvo）
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static const char *NAME = "lilvo";
static const char *IFN = "usb0";

static uint32_t if_addr(void) {                          /* usb0 的 IPv4 地址（网络字节序），拿不到就 10.42.0.1 */
    int s = socket(AF_INET, SOCK_DGRAM, 0); struct ifreq r; memset(&r, 0, sizeof r);
    snprintf(r.ifr_name, sizeof r.ifr_name, "%s", IFN);
    uint32_t a = inet_addr("10.42.0.1");
    if (s >= 0 && !ioctl(s, SIOCGIFADDR, &r)) a = ((struct sockaddr_in *)&r.ifr_addr)->sin_addr.s_addr;
    if (s >= 0) close(s);
    return a;
}
static int join(int fd) {
    struct ip_mreqn m; memset(&m, 0, sizeof m);
    m.imr_multiaddr.s_addr = inet_addr("224.0.0.251"); m.imr_ifindex = if_nametoindex(IFN);
    if (!m.imr_ifindex) return -1;
    if (setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m) && errno != EADDRINUSE) return -1;
    struct in_addr ia; ia.s_addr = if_addr(); setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &ia, sizeof ia);
    return 0;
}
/* 读一个域名（支持压缩指针），转成 "a.b.c" */
static int rd_name(const uint8_t *p, int n, int off, char *out, int on, int *next) {
    int o = 0, jumped = 0, hops = 0; *next = -1;
    while (off < n) {
        int l = p[off];
        if (l == 0) { if (!jumped) *next = off + 1; out[o] = 0; return 0; }
        if ((l & 0xC0) == 0xC0) { if (off + 1 >= n || ++hops > 8) return -1; if (!jumped) *next = off + 2; jumped = 1; off = ((l & 0x3F) << 8) | p[off + 1]; continue; }
        if (off + 1 + l > n || o + l + 2 > on) return -1;
        if (o) out[o++] = '.';
        memcpy(out + o, p + off + 1, l); o += l; off += 1 + l;
    }
    return -1;
}
static int put_name(uint8_t *b, const char *name) {          /* "lilvo.local" → 5lilvo5local0 */
    int o = 0; const char *s = name;
    while (*s) { const char *d = strchr(s, '.'); int l = d ? (int)(d - s) : (int)strlen(s); b[o++] = l; memcpy(b + o, s, l); o += l; s += l; if (*s == '.') s++; }
    b[o++] = 0; return o;
}
/* legacy = 普通 DNS 查询（源端口不是 5353）：按 RFC 6762 6.7 带上问题、回原 ID */
static int answer(uint8_t *b, uint16_t id, const char *fq, int legacy) {
    memset(b, 0, 12); b[0] = id >> 8; b[1] = id; b[2] = 0x84; b[7] = 1;      /* 应答 + 权威，1 条回答 */
    int o = 12;
    if (legacy) { b[5] = 1; o += put_name(b + o, fq); uint8_t q[4] = { 0, 1, 0, 1 }; memcpy(b + o, q, 4); o += 4; b[o++] = 0xC0; b[o++] = 12; }
    else o += put_name(b + o, fq);
    uint32_t a = if_addr();
    uint8_t rr[10] = { 0, 1, legacy ? 0 : 0x80, 1, 0, 0, 0, legacy ? 10 : 120, 0, 4 };   /* A、IN（+ cache-flush）、TTL、长度 4 */
    memcpy(b + o, rr, 10); o += 10; memcpy(b + o, &a, 4); o += 4;
    return o;
}

int main(int argc, char **argv) {
    if (argc > 1) NAME = argv[1];
    if (getenv("FKDS_MDNS_IF")) IFN = getenv("FKDS_MDNS_IF");
    signal(SIGPIPE, SIG_IGN);
    char fq[128]; snprintf(fq, sizeof fq, "%s.local", NAME);
    int fd = socket(AF_INET, SOCK_DGRAM, 0), one = 1, ttl = 255;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(5353); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&a, sizeof a)) { perror("fkds_mdns: bind 5353"); return 1; }
    struct sockaddr_in grp; memset(&grp, 0, sizeof grp); grp.sin_family = AF_INET; grp.sin_port = htons(5353); grp.sin_addr.s_addr = inet_addr("224.0.0.251");
    int joined = 0; time_t last_join = 0, last_ann = 0; int ann = 0;
    fprintf(stderr, "fkds_mdns: answering %s\n", fq);
    for (;;) {
        time_t now = time(0);
        if (now - last_join >= (joined ? 10 : 2)) {
            last_join = now; int ok = !join(fd);
            if (ok && !joined) { fprintf(stderr, "fkds_mdns: joined 224.0.0.251 on %s\n", IFN); ann = 2; }
            joined = ok;
        }
        if (joined && ann && now != last_ann) {                           /* 刚连上：主动通告两次 */
            uint8_t b[512]; int n = answer(b, 0, fq, 0); sendto(fd, b, n, 0, (struct sockaddr *)&grp, sizeof grp); ann--; last_ann = now;
        }
        struct pollfd pf = { fd, POLLIN, 0 }; if (poll(&pf, 1, 1000) <= 0) continue;
        uint8_t p[1500]; struct sockaddr_in src; socklen_t sl = sizeof src;
        int n = recvfrom(fd, p, sizeof p, 0, (struct sockaddr *)&src, &sl); if (n < 12) continue;
        if (p[2] & 0x80) continue;                                        /* 别人的应答 */
        int qd = p[4] << 8 | p[5], off = 12, hit = 0, unicast = 0;
        for (int i = 0; i < qd && off < n; i++) {
            char nm[256]; int next; if (rd_name(p, n, off, nm, sizeof nm, &next) || next < 0 || next + 4 > n) break;
            int type = p[next] << 8 | p[next + 1], cls = p[next + 2] << 8 | p[next + 3]; off = next + 4;
            if (!strcasecmp(nm, fq) && (type == 1 || type == 255) && (cls & 0x7FFF) == 1) { hit = 1; if (cls & 0x8000) unicast = 1; }
        }
        if (!hit) continue;
        uint8_t b[512]; int legacy = ntohs(src.sin_port) != 5353;
        int m = answer(b, legacy ? (p[0] << 8 | p[1]) : 0, fq, legacy);
        if (legacy || unicast) sendto(fd, b, m, 0, (struct sockaddr *)&src, sizeof src);
        else sendto(fd, b, m, 0, (struct sockaddr *)&grp, sizeof grp);
    }
}
