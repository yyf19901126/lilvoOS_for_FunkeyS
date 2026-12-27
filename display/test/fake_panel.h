/* 假 ST7789（只在电脑上测 22 的自救用）：FP_LOSE=n 前 n 次"退出睡眠"丢掉；FP_KILL_MS=t 开始后 t 毫秒掉电复位一次。醒着才发 TE */
static int fp_awake, fp_on, fp_dc, fp_lose, fp_cmd, fp_pipe[2], fp_frames_seen; static long fp_px;
static int gpio_out(int line, int val, const char *who) { (void)who; return line == L_RST ? 101 : 102 + 0 * val; }
static void gset(int fd, int v) { if (fd == 102) fp_dc = v; else if (!v) { fp_awake = fp_on = 0; } }
static int xfer(const uint8_t *p, size_t n) {
    if (!fp_dc) { fp_cmd = p[0]; if (p[0] == 0x01) fp_awake = fp_on = 0; if (p[0] == 0x11) { if (fp_lose > 0) fp_lose--; else fp_awake = 1; } if (p[0] == 0x29) fp_on = 1; if (p[0] == 0x2C) fp_px = 0; }
    else if (fp_cmd == 0x2C) { fp_px += n; if (n >= 1000 && n != 4800 && fp_awake && fp_on) fp_frames_seen++; usleep(n * 8 / 60); }
    return 0;
}
static void *fp_run(void *a) {
    (void)a; unsigned q = 1; double t = now_us(), t0 = t, kill = getenv("FP_KILL_MS") ? atof(getenv("FP_KILL_MS")) * 1000 : 0, rep = t;
    for (;;) { t += 16740; struct timespec ts = { (time_t)(t / 1e6), (long)(fmod(t, 1e6) * 1000) }; clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, 0);
        if (kill && t - t0 > kill) { kill = 0; fp_awake = fp_on = 0; fprintf(stderr, "PANEL %.2f power glitch\n", (t - t0) / 1e6); }
        if (t - rep > 500000) { rep = t; fprintf(stderr, "PANEL %.2f awake %d on %d frames %d\n", (t - t0) / 1e6, fp_awake, fp_on, fp_frames_seen); fp_frames_seen = 0; }
        if (!fp_awake) continue; struct gpio_v2_line_event e; memset(&e, 0, sizeof e); e.timestamp_ns = (unsigned long long)(t * 1000); e.line_seqno = q++; if (write(fp_pipe[1], &e, sizeof e)) {} }
    return 0;
}
static int te_open(void) { if (pipe(fp_pipe)) return -1; fcntl(fp_pipe[0], F_SETFL, O_NONBLOCK); fcntl(fp_pipe[1], F_SETFL, O_NONBLOCK); fp_lose = getenv("FP_LOSE") ? atoi(getenv("FP_LOSE")) : 0; pthread_t t; pthread_create(&t, 0, fp_run, 0); return fp_pipe[0]; }
