// osd.h —— LILVO S 屏上提示（16）：启动器和模拟器共用同一份画法
//   别的程序往 /run/fkds/s-osd 写一行（临时文件 + 改名）：
//     "vol N" / "bright N"   左侧竖条，10 格 + 图标，不写数字（样子照 DS Micro 的音量条）
//     "text ..."             一句话（低电量提醒）
//   模拟器自己还用 "tag SAVED"：右上角小标，带对勾
#pragma once
#include "gfx.h"
enum { OSD_NONE, OSD_VOL, OSD_BRIGHT, OSD_TEXT, OSD_TAG };
typedef struct { int kind, level; char text[64]; long long until_ms; } osd_t;
int  osd_poll(osd_t *o, long long now_ms);                    /* 有新的提示返回 1 */
void osd_set(osd_t *o, int kind, const char *text, long long now_ms);
int  osd_active(osd_t *o, long long now_ms);
void osd_draw(canvas *c, const osd_t *o);
