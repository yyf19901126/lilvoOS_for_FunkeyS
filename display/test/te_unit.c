#define FAKE
#define main dispd_main
#include "../lilvo_s_dispd.c"
#undef main
static int pfd[2]; static double period=16700;
static void *gen(void*a){ (void)a; unsigned q=1; double t=now_us(); for(;;){ t+=period; struct timespec ts={(time_t)(t/1e6),(long)(fmod(t,1e6)*1000)}; clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,0); struct gpio_v2_line_event e; memset(&e,0,sizeof e); e.timestamp_ns=(unsigned long long)(t*1000); e.line_seqno=q++; if(write(pfd[1],&e,sizeof e)){} } return 0; }
int main(void){ pipe(pfd); fcntl(pfd[0],F_SETFL,O_NONBLOCK); te_fd=pfd[0]; setenv("FAKE_OUT","/tmp/fake.bin",1); pthread_t th; pthread_create(&th,0,gen,0); usleep(100000);
 int bad=0,n=0; long long end=now_us()+13000000; double lastw=0;
 while(now_us()<end){ usleep(8000); if(!te_update(1)) {bad+=1000;continue;} double now=now_us(), st=te_start(&sch,now,160*65); double ph=fmod(st-sch.te0,sch.T); double line=sch.T/sch.total,bl=(sch.total-320)*line; if(st<now) bad++; if(n&&st-lastw<sch.T*0.02) bad++; lastw=st; n++; (void)ph;(void)bl;
   struct timespec ts={(time_t)(st/1e6),(long)(fmod(st,1e6)*1000)}; clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,0); }
 printf("n %d (%.1f/s) bad %d T %.2f (true %.2f)\n",n,n/13.0,bad,sch.T,period); return 0; }
