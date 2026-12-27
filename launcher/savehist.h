// savehist.h —— 游戏存档历史备份（见 savehist.c）
#pragma once
#include <stddef.h>
#define SH_KEEP 5
int  sh_game_save(int nds, const char *F, char *out, size_t n);   /* F = ROM 文件名 */
void sh_dir(const char *F, char *out, size_t n);
int  sh_list(const char *F, char names[][64], int max);            /* 新的在前 */
int  sh_backup(const char *F, const char *src);
int  sh_restore(const char *F, const char *ver, const char *dst);
void sh_rename(const char *F, const char *NF);
void sh_remove(const char *F);
