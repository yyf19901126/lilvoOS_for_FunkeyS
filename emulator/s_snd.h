// s_snd.h —— LILVO S 模拟器前端的声音输出：直接用内核的 ALSA 接口（不依赖 libasound，方便整体静态链接）
#pragma once
#include <stdint.h>
int  snd_open(int rate);                          /* 0 = 成功；失败就静音运行 */
int  snd_write(const int16_t *lr, int frames);    /* 不阻塞；返回写进去的帧数（缓冲满了就丢） */
int  snd_delay(void);                             /* 声卡缓冲里还没播的帧数；< 0 = 不知道 */
void snd_close(void);
extern int snd_rate, snd_buffer_frames; extern long snd_xruns, snd_dropped;
