// skin.h —— 跟主题走的公共画法（21）：游戏内菜单、屏上提示（音量条 / 小标 / 文字）。启动器和模拟器共用。
//   模拟器从环境变量 LILVO_S_THEME 知道现在是哪个主题。菜单的内容、顺序、按键三个主题完全一样，只是画法不同。
#pragma once
#include "gfx.h"
#include "osd.h"
enum { SK_BASIC, SK_TTY, SK_NEON };
extern int skin;
void skin_set(const char *theme_id);
typedef struct { const char *plat, *title; const char *label[8], *value[8]; int lvl[8]; int n, sel; const char *msg, *l_btn, *l_txt, *r_btn, *r_txt; const char *clock; } skin_menu;   /* lvl：同 vrow.lvl */
void skin_menu_draw(canvas *c, const skin_menu *m);      /* 画布上已经是压暗的游戏画面 */
void skin_tty_level(canvas *c, int bright, int v); void skin_tty_note(canvas *c, const char *t, int tag);
void skin_neon_note(canvas *c, const char *t, int tag);
