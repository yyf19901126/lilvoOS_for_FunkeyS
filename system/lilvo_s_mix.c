// lilvo_s_mix —— LILVO S 混音器（17）：直接用内核控制接口一次设好 5 项并读回核对，不用起 5 次 amixer。
//   全部成功返回 0；有一项没设上返回 1（lilvo-s-sound 会改用 amixer 再设一遍）。
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sound/asound.h>
static int fd;
static int set1(const char *name, long v, const char *item) {
    struct snd_ctl_elem_info in; memset(&in, 0, sizeof in); in.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER; snprintf((char *)in.id.name, sizeof in.id.name, "%s", name);
    if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &in) < 0) { printf("%s: %s\n", name, strerror(errno)); return 1; }
    struct snd_ctl_elem_value val; memset(&val, 0, sizeof val); val.id = in.id; int n = in.count;
    if (in.type == SNDRV_CTL_ELEM_TYPE_ENUMERATED) {
        unsigned k, items = in.value.enumerated.items; for (k = 0; k < items; k++) { in.value.enumerated.item = k; if (!ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &in) && item && !strcmp(in.value.enumerated.name, item)) break; }
        if (k == items) { printf("%s: no item %s\n", name, item ? item : "-"); return 1; }
        for (int i = 0; i < n; i++) val.value.enumerated.item[i] = k; v = k;
    } else for (int i = 0; i < n; i++) val.value.integer.value[i] = v;
    if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &val) < 0) { printf("%s: write: %s\n", name, strerror(errno)); return 1; }
    memset(&val.value, 0, sizeof val.value); if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &val) < 0) { printf("%s: read back: %s\n", name, strerror(errno)); return 1; }
    int bad = 0; for (int i = 0; i < n; i++) { long r = in.type == SNDRV_CTL_ELEM_TYPE_ENUMERATED ? (long)val.value.enumerated.item[i] : val.value.integer.value[i]; if (r != v) bad = 1; }
    printf("%s = %ld%s\n", name, v, bad ? "  NOT KEPT" : ""); return bad;
}
int main(void) {
    fd = open("/dev/snd/controlC0", O_RDWR | O_CLOEXEC); if (fd < 0) { perror("controlC0"); return 1; }
    int r = set1("Headphone Source Playback Route", 0, "DAC");
    r |= set1("DAC Playback Switch", 1, 0); r |= set1("DAC Playback Volume", 55, 0); r |= set1("Headphone Playback Volume", 55, 0); r |= set1("Headphone Playback Switch", 1, 0);
    return r;
}
