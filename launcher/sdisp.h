// sdisp.h —— LILVO S 显示服务的约定（lilvo_s_dispd 和它的客户端共用）
//   屏：240x240。客户端把画面（RGB565、正着的方向、每行 240 个）写进共享内存里两块缓冲之一，
//   再往套接字发一句 "flip N"；显示服务负责旋转、字节序、推屏。两块缓冲轮流用，推屏时不会被改写。
//   "flip N y0 h" 只推第 y0 行起的 h 行（其余部分屏上保持原样）。
//   其他命令："bright N"（背光 0–10）、"blank"（黑屏并关背光，关机前用）、"quit"。
#pragma once
#include <stdint.h>
#define SD_W 240
#define SD_H 240
#define SD_FRAME (SD_W * SD_H * 2)
#define SD_SHM  "/run/fkds/sdisp.fb"
#define SD_SOCK "/run/fkds/sdisp.sock"
