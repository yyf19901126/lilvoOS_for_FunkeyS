// te_sched.h —— 推屏时刻（19）：让"写画面"和"屏自己从上往下刷新"永远不交叉，画面就不会一半新一半旧。
//   屏每刷一遍：先消隐 blank 行（TE 在这时跳高），再逐行扫 320 行（可见的是前 240 行），一行 T/total。
//   我们从第 0 行写到第 239 行，一行 xfer/240。开始得太早会追上前面的扫描，太晚会被下一遍扫描追上；中间那段随便哪一刻都行。
//   一遍刷新里只写一帧：上一帧刚写过就排到下一遍，避免前一帧还没露面就被盖掉。
#ifndef TE_SCHED_H
#define TE_SCHED_H
#include <math.h>
#define TE_LINES 320
#define TE_MARGIN 400.0            /* 两头各留 0.4 ms */
typedef struct { double te0, T; int total; double last_win; } te_sched;   /* 时间都是微秒 */
static double te_start(te_sched *s, double now, double xfer_us) {
    double line = s->T / s->total, blank = (s->total - TE_LINES) * line, r = xfer_us / 240, diff = 239 * (line - r);
    double dmin = blank + (diff > 0 ? diff : 0) + TE_MARGIN, dmax = s->T + blank + (diff < 0 ? diff : 0) - r - TE_MARGIN;
    if (dmax <= dmin) return now;                                          /* 传得太慢，躲不开：直接写 */
    double win = s->te0 + floor((now - s->te0 - dmin) / s->T) * s->T + dmin;
    if (now - win > dmax - dmin || win < s->last_win + s->T / 2) win += s->T;
    if (win < s->last_win + s->T / 2) win += s->T;
    s->last_win = win; return now > win ? now : win;
}
#endif
