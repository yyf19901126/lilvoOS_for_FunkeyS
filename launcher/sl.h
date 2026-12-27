// sl.h —— LILVO S 启动器（FunKey S，单屏 240x240）公共定义
//   分三层，换主题不动前两层：
//     sl_lib.c   游戏库（扫卡、最近玩过）
//     sl_main.c  核心：页面、选中项、按键、设置、电池、开游戏、关机 —— 每帧整理成一个 view 交给主题
//     th_*.c     主题：只管把 view 画出来。主题声明主页是哪种形态：
//                  HOME_LIST     竖着的平台列表（BASIC、TTY）
//                  HOME_CAROUSEL 一屏一个平台，左右 / L R 切换（NEON）
//                核心按形态处理按键；游戏列表、设置、关于页各主题都是列表。
#pragma once
#include <stdint.h>
#include "gfx.h"

enum { P_GB, P_GBC, P_GBA, P_NES, P_SNES, P_MD, P_SMS, P_GG, P_PCE, P_PS1, P_NGP, P_WS, P_LYNX, NPLAT };
extern const char *PLAT_ID[NPLAT], *PLAT_NAME[NPLAT];
typedef struct { char path[512], title[192], sortkey[128]; int plat; long long size; } game;
extern game *G; extern int NG;
void lib_prepare(const char *roms);
void lib_scan(const char *roms);
int  lib_cache_load(void);                      /* 17：上次扫到的游戏列表（系统分区上的一个文件）；0 = 读到了 */
int  lib_cache_save(void);                      /* 和现在的 G 不一样才写；1 = 写了 */
int  lib_count(int plat);
const char *emu_bin(int plat);                  /* 这个平台的模拟器程序；没装返回 NULL */
#define NRECENT 10
extern int RECENT[NRECENT], NREC;               /* 最近玩过的游戏在 G 里的下标，新的在前 */
void recent_load(void);
void recent_add(const game *g);

enum { SC_BOOT, SC_HOME, SC_GAMES, SC_SETTINGS, SC_ABOUT, SC_EMPTY, SC_RESUMEQ, SC_LOADING, SC_SYSTEMS, SC_WEB };      /* SC_LOADING（21）：开游戏时的整屏载入画面 */
enum { HOME_LIST, HOME_CAROUSEL };
typedef struct { const char *label, *value, *sub; int lvl, plat, chk; } vrow;   /* 23：chk = 开关：0 不是开关，1 关，2 开，+2 = 灰掉（AUTO 开着时）。21：lvl = 音量 / 亮度格数 + 1（0 = 不是滑条）；plat = 主页这一行画哪台主机 */
     /* value：右边的小字（设置的值）；sub：副标题（轮播形态用，"12 GAMES"） */
typedef struct {
    int screen;
    const char *title;                          /* 页眉；主页没有 */
    const vrow *rows; int n, sel, top;          /* sel < 0 = 这页没有选中项（关于页） */
    const char *hl_btn, *hl_txt, *hr_btn, *hr_txt;   /* 底部左右两个按键提示，没有就是 NULL */
    int bat_ok, bat_pct, bat_chg; const char *clock;      /* 26：clock = "17:59"；时间没对过（早于 2026 年）= 0，不显示 */
    const char *toast;                          /* 临时提示，没有就是 NULL */
    const char *msg_title, *msg_body;           /* SC_BOOT / SC_EMPTY；SC_RESUMEQ / SC_LOADING 时 msg_body = 存在哪、玩了多久 */
    float progress;                             /* SC_BOOT：开机进度条 0–1（16） */
    const uint32_t *thumb;                      /* SC_RESUMEQ：存档时的画面 128x96，没有就是 NULL（16） */
    int web;                                    /* 24：SC_WEB（游戏管理）：0 没插线 1 插了线、电脑没认出 2 连上了 3 网页开着 4 正在收文件 5 认到了电脑、网卡还没通；msg_title = 网址，msg_body = 备用网址，rows = 两步说明 + 状态 */
    int plat;                                   /* 21：SC_GAMES / SC_RESUMEQ / SC_LOADING：平台，-1 = 最近玩过 */
    float t_in, idle;                           /* 21：进这页多少秒了；多少秒没按键了（NEON 用来省电） */
} view;
extern int th_next_ms;                          /* 21：有动画的主题每次画完写：隔多久画下一帧 */
typedef struct {
    const char *id, *name;
    int home;                                   /* HOME_LIST / HOME_CAROUSEL */
    int rows_plain, rows_titled, rows_about;    /* 一屏几行：没页眉的列表 / 有页眉的列表 / 关于页 */
    int tick_ms;                                /* 0 = 只在内容变了时重画（BASIC）；> 0 = 有动画，每隔这么久画一帧（NEON） */
    void (*draw)(canvas *c, const view *v, float t);
} theme;
extern const theme TH_BASIC, TH_TTY, TH_NEON;
void neon_release(void);                        /* 开游戏前把 NEON 存着的主机画面放掉（约 6 MB），内存留给模拟器 */
