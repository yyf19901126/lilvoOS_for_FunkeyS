/* 模拟：游戏按 fps 出帧（带抖动），显示服务排队推，屏按 Hz 扫；统计撕裂 / 重复 / 丢帧 */
#include <stdio.h>
#include <stdlib.h>
#include "../te_sched.h"
static double rnd(double a){return a*rand()/RAND_MAX;}
int main(void){ struct {const char*n;double hz;int total;int h;int sync;} C[]={{"old GBA",48.5,336,160,0},{"old full",48.5,336,240,0},{"60Hz unsynced GBA",59.74,344,160,0},{"NEW GBA",59.74,344,160,1},{"NEW GBA -1line",59.57,345,160,1},{"NEW GBA +1line",59.91,343,160,1},{"NEW GB fit",59.74,344,216,1},{"NEW full",59.74,344,240,1},{"NEW full -1",59.57,345,240,1},{"NEW full +1",59.91,343,240,1}};
 for(unsigned c=0;c<sizeof C/sizeof*C;c++){ srand(1); double T=1e6/C[c].hz,line=T/C[c].total,blank=(C[c].total-320)*line,xf=C[c].h*65.0,row=xf/240; int N=36000; te_sched s={0,T,C[c].total,-1e9};
  static double ws[40000]; static int id[40000]; int nw=0; double free_t=0; int lost=0;
  for(int i=0;i<N;){ double a=i*1e6/59.73+rnd(1500); static double pf; if(!i)pf=0; if(a<pf){ while(i+1<N&&(i+1)*1e6/59.73+1500<pf){i++;lost++;} a=pf; } double t=a+2000+rnd(800); if(t<free_t)t=free_t; /* 同时做：上一帧开始传时，就能转换下一帧 */ if(C[c].sync){ s.te0=floor(t/T)*T; t=te_start(&s,t,xf)+rnd(150);} ws[nw]=t; id[nw++]=i++; pf=t; free_t=t+xf+150; }
  long tear=0,dup=0,skip=lost,scans=0; int prev=-1,j=0; 
  for(double v=T*10;v<ws[nw-1]-T;v+=T){ while(j+1<nw&&ws[j+1]+row<v+blank+240*line)j++; /* j = 最后一个可能影响这遍的写 */
    int top=-9,mixed=0; for(int y=0;y<240;y+=1){ double st=v+blank+y*line; int k=j; while(k>=0&&ws[k]+(y+1)*row>st)k--; int f=k<0?-1:id[k]; if(y==0)top=f; else if(f!=top)mixed=1; }
    scans++; if(mixed)tear++; if(top==prev)dup++; else if(prev>=0&&top>prev+1)skip+=top-prev-1; prev=top; }
  printf("%-20s torn %5.1f%% of refreshes   repeated %5.2f/s   lost %5.2f/s\n",C[c].n,100.0*tear/scans,dup*C[c].hz/scans,skip*C[c].hz/scans);} }
