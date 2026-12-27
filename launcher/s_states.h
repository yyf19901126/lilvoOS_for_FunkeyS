// s_states.h —— LILVO S 的即时存档位和游戏时长（16）：文件布局和 DS Micro 完全一样，所以网页的 Saves 页、改名带存档都直接能用
//   /boot/fkds/lilvo/states/<ROM 文件名>.<位>.dss    内核状态（位 0 = 退出时自动存，1–4 = 手动）
//                                          .thumb  缩略图 128x96，RGB 各 1 字节
//                                          .info   "play 秒数" + "bk 1"
//   /boot/fkds/lilvo/playtime.txt         "秒数<TAB>ROM 文件名"
#pragma once
#include <stddef.h>
#include <stdint.h>
#define ST_TW 128
#define ST_TH 96
void st_path(const char *rom, int slot, const char *ext, char *out, size_t n);
int  st_exists(const char *rom, int slot);
int  st_newest(const char *rom);                       /* 0–4 里最新的那个；一个都没有 = -1 */
int  st_play(const char *rom, int slot);               /* 存的时候累计玩了多少秒；不知道 = -1 */
int  st_thumb(const char *rom, int slot, uint32_t *out /* 128*96，0xRRGGBB */);
void st_delete(const char *rom, int slot);
int  st_write(const char *path, const void *d, size_t n);   /* 临时文件 → 落盘 → 改名 */
int  pt_get(const char *rom);
void pt_add(const char *rom, int secs);
void st_migrate(const char *rom);                      /* 14 / 15 存在 saves/states/<名>.<位>.state 的，挪到新位置 */
