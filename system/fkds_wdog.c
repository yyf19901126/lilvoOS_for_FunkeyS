// fkds_wdog —— 死机现场（2026-10-24，更新包 28）
//
// 起因：遇到过两次整机死机（一次在游戏里、一次在主页按菜单之后）：网络、SSH 全断，串口一个字都没有。
// 不追求复现，要保证"下次出现时能看到原因"。这个小服务做两件事：
//   1. 喂硬件看门狗 /dev/watchdog（T113 自带，最长 16 秒）。整机冻住时看门狗把板子复位重启；
//      复位不断电，内存里 pstore/ramoops 留下的内核日志（死机前最后的输出、卡死检测的报告）下次开机能读出来。
//      实时优先级 SCHED_FIFO，游戏跑满 CPU 也照样能喂到。收到 TERM / INT（关机、reboot）时先"魔术关闭"（写 V）再退出，不会误重启。
//   2. 每 5 秒把 /run/fkds 里变化过的日志（lilvo / dispd / keyd / audiod / retro / DraStic …）的最后 256 KB 拷到 SD 卡
//      /boot/fkds/logs/last/。/run 在内存里，断电或复位就没了；拷到卡上的这份下次开机改名成 prev/，能看到死机前几秒各程序在干什么。
// 环境变量：FKDS_WDOG=0 不喂看门狗（只拷日志）。
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <dirent.h>
#include <sched.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <linux/watchdog.h>
#include <pthread.h>
#include <sys/mman.h>

static volatile sig_atomic_t stop, flush_req;
static void on_usr1(int s) { (void)s; flush_req = 1; }
static void on_sig(int s) { (void)s; stop = 1; }
/* 28c：同步到 Linux 分区（ext4，有日志，断电不坏），不再写 FAT——FAT 每 5 秒建文件 / 改名，断电时容易把文件系统写坏
   （2026-10-24 真机：FAT 报 "deleting FAT entry beyond EOF" 后变只读）。死机现场开机时才拷一份到 FAT 给 Mac 看。 */
static const char *OUT = "/var/lib/fkds/logs/last";
#define MAXF 32
static struct { char name[64]; long long size, mtime; } seen[MAXF]; static int nseen;

static void copy_tail(const char *src, const char *name) {
    int a = open(src, O_RDONLY | O_CLOEXEC); if (a < 0) return;
    struct stat st; if (fstat(a, &st)) { close(a); return; }
    off_t from = st.st_size > 262144 ? st.st_size - 262144 : 0; lseek(a, from, SEEK_SET);
    char dst[300], tmp[310]; snprintf(dst, sizeof dst, "%s/%s", OUT, name); snprintf(tmp, sizeof tmp, "%s.tmp", dst);
    int b = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644); if (b < 0) { close(a); return; }
    static char buf[65536]; ssize_t n;
    while ((n = read(a, buf, sizeof buf)) > 0) if (write(b, buf, n) != n) break;
    close(a); fsync(b); close(b); rename(tmp, dst);
}
static void sync_logs(void) {
    static const char *DIRS[] = { "/run/fkds", "/run" };
    mkdir("/var/lib/fkds", 0755); mkdir("/var/lib/fkds/logs", 0755); mkdir(OUT, 0755);
    for (int di = 0; di < 2; di++) {
        DIR *d = opendir(DIRS[di]); if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d))) {
            size_t l = strlen(e->d_name); if (l < 5 || strcmp(e->d_name + l - 4, ".log") || l >= 60) continue;
            char p[300]; snprintf(p, sizeof p, "%s/%s", DIRS[di], e->d_name);
            struct stat st; if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
            char name[64]; snprintf(name, sizeof name, "%s%s", di ? "run-" : "", e->d_name);
            int i; for (i = 0; i < nseen && strcmp(seen[i].name, name); i++) {}
            long long mt = st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
            if (i < nseen && seen[i].size == st.st_size && seen[i].mtime == mt) continue;
            if (i == nseen) { if (nseen >= MAXF) continue; snprintf(seen[nseen].name, sizeof seen[nseen].name, "%s", name); nseen++; }
            seen[i].size = st.st_size; seen[i].mtime = mt;
            copy_tail(p, name);
        }
        closedir(d);
    }
}

/* 拷日志放在普通优先级的线程里：SD 卡写得慢（甚至卡住）也不影响喂狗 */
static void write_clean(void) { char p[300]; snprintf(p, sizeof p, "%s/CLEAN", OUT); int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) { if (write(fd, "clean\n", 6) != 6) {} fsync(fd); close(fd); } }
/* 29：USR1 = 启动器马上要自己断电（合盖 / 长按 POWER 关机）：立刻同步日志、写 CLEAN（下次开机不当成死机），再给启动器回一个 /run/fkds/wdog-flushed */
static void *log_thread(void *arg) {
    (void)arg;
    while (!stop) {
        sync_logs();
        for (int i = 0; i < 50 && !stop && !flush_req; i++) usleep(100000);
        if (flush_req) { flush_req = 0; sync_logs(); write_clean(); int fd = open("/run/fkds/wdog-flushed", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) close(fd); }
    }
    return 0;
}

int main(void) {
    /* 39：整个进程锁在内存里。大文件上传时内存吃紧，内核会把不常用的程序代码页丢掉、要用时再从 SD 卡读回来；
       SD 卡被写满时这一读要等十几秒 → 没喂上看门狗 → 整机复位。锁住以后喂狗不用碰 SD 卡。 */
    if (mlockall(MCL_CURRENT | MCL_FUTURE)) fprintf(stderr, "fkds_wdog: mlockall failed\n");
    signal(SIGTERM, on_sig); signal(SIGINT, on_sig); signal(SIGUSR1, on_usr1); signal(SIGHUP, SIG_IGN); signal(SIGPIPE, SIG_IGN);
    int wd = -1;
    const char *e = getenv("FKDS_WDOG");
    if (!e || strcmp(e, "0")) {
        wd = open("/dev/watchdog", O_WRONLY | O_CLOEXEC);
        if (wd < 0) fprintf(stderr, "fkds_wdog: /dev/watchdog: %s (logs only)\n", strerror(errno));
        else {
            int t = 16; ioctl(wd, WDIOC_SETTIMEOUT, &t); ioctl(wd, WDIOC_GETTIMEOUT, &t);
            fprintf(stderr, "fkds_wdog: watchdog armed, timeout %d s\n", t);
        }
    }
    { char p[300]; mkdir("/var/lib/fkds", 0755); mkdir("/var/lib/fkds/logs", 0755); mkdir(OUT, 0755); snprintf(p, sizeof p, "%s/CLEAN", OUT); unlink(p); }   /* 跑起来了 = 这次开机还没正常结束 */
    pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 << 10); pthread_create(&th, &at, log_thread, 0);   /* 小栈：mlockall 会把整个栈锁进内存 */
    struct sched_param sp = { .sched_priority = 50 };
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp)) fprintf(stderr, "fkds_wdog: SCHED_FIFO failed\n");
    while (!stop) { if (wd >= 0) ioctl(wd, WDIOC_KEEPALIVE, 0); sleep(1); }
    if (wd >= 0) { if (write(wd, "V", 1) != 1) {} close(wd); fprintf(stderr, "fkds_wdog: watchdog disarmed\n"); }
    pthread_join(th, 0);
    /* 正常关机 / reboot（收到 TERM）：留个 CLEAN 标记，下次开机就知道 pstore 里的内容不是死机留下的 */
    { char p[300]; snprintf(p, sizeof p, "%s/CLEAN", OUT); int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) { if (write(fd, "clean\n", 6) != 6) {} fsync(fd); close(fd); } }
    return 0;
}
