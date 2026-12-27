// s_snd.c —— 见 s_snd.h。做法照 tinyalsa 的 pcm_open：填 hw_params / sw_params，之后普通 write()。
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sound/asound.h>
#include "s_snd.h"
int snd_rate, snd_buffer_frames; long snd_xruns, snd_dropped;
static int fd = -1;
static void p_init(struct snd_pcm_hw_params *p) {
    memset(p, 0, sizeof *p);
    for (int n = SNDRV_PCM_HW_PARAM_FIRST_MASK; n <= SNDRV_PCM_HW_PARAM_LAST_MASK; n++) { struct snd_mask *m = &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK]; m->bits[0] = ~0u; m->bits[1] = ~0u; }
    for (int n = SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; n <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL; n++) { struct snd_interval *i = &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL]; i->min = 0; i->max = ~0u; }
    p->rmask = ~0u; p->cmask = 0; p->info = ~0u;
}
static void p_mask(struct snd_pcm_hw_params *p, int n, unsigned bit) { struct snd_mask *m = &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK]; m->bits[0] = m->bits[1] = 0; m->bits[bit >> 5] |= 1u << (bit & 31); }
static void p_int(struct snd_pcm_hw_params *p, int n, unsigned v) { struct snd_interval *i = &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL]; i->min = i->max = v; i->integer = 1; }
static unsigned p_get(struct snd_pcm_hw_params *p, int n) { struct snd_interval *i = &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL]; return i->integer || i->min == i->max ? i->max : 0; }
int snd_open(int rate) {
    const char *dev = getenv("LILVO_S_PCM"); if (!dev) dev = "/dev/snd/pcmC0D0p";
    fd = open(dev, O_RDWR | O_NONBLOCK | O_CLOEXEC); if (fd < 0) { fprintf(stderr, "snd: %s: %s\n", dev, strerror(errno)); return -1; }
    struct snd_pcm_hw_params hp; p_init(&hp);
    p_mask(&hp, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
    p_mask(&hp, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
    p_mask(&hp, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
    p_int(&hp, SNDRV_PCM_HW_PARAM_SAMPLE_BITS, 16); p_int(&hp, SNDRV_PCM_HW_PARAM_FRAME_BITS, 32);
    p_int(&hp, SNDRV_PCM_HW_PARAM_CHANNELS, 2); p_int(&hp, SNDRV_PCM_HW_PARAM_RATE, rate);
    p_int(&hp, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, 512); p_int(&hp, SNDRV_PCM_HW_PARAM_PERIODS, 8);
    if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hp) < 0) { fprintf(stderr, "snd: hw_params: %s\n", strerror(errno)); close(fd); fd = -1; return -1; }
    unsigned period = p_get(&hp, SNDRV_PCM_HW_PARAM_PERIOD_SIZE), periods = p_get(&hp, SNDRV_PCM_HW_PARAM_PERIODS);
    if (!period) period = 512; if (!periods) periods = 8;
    snd_buffer_frames = period * periods; snd_rate = rate;
    struct snd_pcm_sw_params sp; memset(&sp, 0, sizeof sp);
    sp.tstamp_mode = SNDRV_PCM_TSTAMP_ENABLE; sp.period_step = 1; sp.avail_min = 1;
    sp.start_threshold = rate / 25;                       /* 攒够 40 ms 再开始播 */
    sp.stop_threshold = snd_buffer_frames;                /* 放空了就停（下次写时重新准备） */
    sp.boundary = snd_buffer_frames; while (sp.boundary * 2 <= (unsigned long)(INT_MAX - snd_buffer_frames)) sp.boundary *= 2;
    if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sp) < 0) { fprintf(stderr, "snd: sw_params: %s\n", strerror(errno)); close(fd); fd = -1; return -1; }
    if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0) { fprintf(stderr, "snd: prepare: %s\n", strerror(errno)); close(fd); fd = -1; return -1; }
    fprintf(stderr, "snd: %s %d Hz, period %u x %u = %d frames\n", dev, rate, period, periods, snd_buffer_frames);
    return 0;
}
int snd_write(const int16_t *lr, int frames) {
    if (fd < 0 || frames <= 0) return 0;
    for (int tries = 0; tries < 2; tries++) {
        ssize_t w = write(fd, lr, (size_t)frames * 4);
        if (w >= 0) { int f = (int)(w / 4); snd_dropped += frames - f; return f; }
        if (errno == EPIPE || errno == ESTRPIPE || errno == EBADFD) { snd_xruns++; if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0) return 0; continue; }   /* 放空过：重新准备再写 */
        if (errno == EAGAIN) { snd_dropped += frames; return 0; }
        return 0;
    }
    return 0;
}
int snd_delay(void) { if (fd < 0) return -1; snd_pcm_sframes_t d = 0; if (ioctl(fd, SNDRV_PCM_IOCTL_DELAY, &d) < 0) return -1; return (int)d; }
void snd_close(void) { if (fd >= 0) { ioctl(fd, SNDRV_PCM_IOCTL_DROP); close(fd); fd = -1; } }
