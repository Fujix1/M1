#include "driver.h"
#include "fmopl.h"
#include "ym2413.h"
#include "ymf262.h"
#include <assert.h>
#ifdef NDEBUG
#error Assertions must be enabled in tests
#endif
#include <math.h>
#include <stdio.h>

enum { N = 4096, HZ = 3579545 };
static INT16 pcm[4][N];
static INT16 *out[] = {pcm[0],pcm[1],pcm[2],pcm[3]};
static unsigned char rom[65536];
static struct M1Machine machine = {44100};
struct M1Machine *Machine = &machine;
static void (*render)(int,INT16 **,int);
static int irq, io;
static double period[2];
static void timer(int t,double sec) { period[t] = sec; }
static void on_irq(int n,int state) { irq=state; }
static void opl4_irq(int state) { irq=state; }
static void port_w(int n,UINT8 value) { io=value+n; }
static UINT8 port_r(int n) { return 0x50+n; }

// Supply synthetic sample memory and capture the OPL4 stream without DirectSound.
unsigned char *rom_getregion(int n) { return rom; }
long rom_getregionsize(int n) { return sizeof rom; }
void logerror(char *fmt,...) {}
void memory_context_switch(int n) {}
void m1snd_update_dsps(long pos,long total) {}
void stream_update(int stream,int us) {}
int stream_init_multi(int channels,const char **names,const int *vol,int rate,int n,
                      void (*fn)(int,INT16 **,int)) {
    assert(channels==2 && rate==44100);
    render=fn;
    return 0;
}

static double rms(int ch) {
    double sum=0;
    for(int i=128;i<N;i++) sum+=(double)pcm[ch][i]*pcm[ch][i];
    return sqrt(sum/(N-128));
}
#define REG(fn,r,v) do { fn(0,0,r); fn(0,1,v); } while(0)
#define KEY(fn) do { REG(fn,0x23,0x21); REG(fn,0x63,0xf0); REG(fn,0xa0,0x44); REG(fn,0xb0,0x32); } while(0)
#define LL(r,v) REG(YM2413Write,r,v)
static void test_opll(void) {
    int result=YM2413Init(1,HZ,HZ/72);
    assert(result==0);
    // User patch: silent modulator and one sustained carrier.
    LL(0,0x21); LL(1,0x21); LL(2,63); LL(3,0); LL(4,0); LL(5,0xf0); LL(6,0); LL(7,0);
    LL(0x30,0); LL(0x10,0x80); LL(0x20,0x19);
    YM2413UpdateOne(0,out,N);
    printf("YM2413 user %.2f ",rms(0));
    assert(fabs(rms(0)-1443.98)<10 && rms(1)==0);
    for(int patch=1;patch<=13;patch+=4) {
        YM2413ResetChip(0);
        LL(0x30,patch<<4); LL(0x10,0x80); LL(0x20,0x19);
        YM2413UpdateOne(0,out,N);
        printf("patch%d %.2f ",patch,rms(0));
    }
    YM2413ResetChip(0);
    LL(0x16,0x80); LL(0x26,0x09); LL(0x0e,0x3f);
    YM2413UpdateOne(0,out,N);
    printf("rhythm %.2f\n",rms(1));
    assert(rms(1)>0);
    YM2413Shutdown();
}
#define MS(r,v) REG(Y8950Write,r,v)
static void test_msx(void) {
    int result=Y8950Init(1,HZ,HZ/72);
    assert(result==0);
    memset(rom,0x17,sizeof rom);
    Y8950SetDeltaTMemory(0,rom,sizeof rom);
    Y8950SetPortHandler(0,port_w,port_r,1);
    Y8950SetKeyboardHandler(0,port_w,port_r,2);
    MS(0x18,15); MS(0x19,7);
    assert(io==8 && Y8950Read(0,1)==0x51);
    MS(6,12); Y8950Write(0,0,5);
    assert(io==14 && Y8950Read(0,1)==0x52);
    KEY(Y8950Write);
    Y8950UpdateOne(0,pcm[0],N);
    printf("Y8950 FM %.2f ",rms(0));
    assert(rms(0)>0);
    Y8950ResetChip(0);
    for(int i=0;i<sizeof rom;i++) rom[i]=(i&1)?0xaa:0x22;
    MS(8,1); MS(9,0); MS(10,0); MS(11,127); MS(12,0);
    MS(16,0xff); MS(17,0x7f); MS(18,0xff); MS(7,0xa0);
    Y8950UpdateOne(0,pcm[0],N);
    printf("ADPCM %.2f\n",rms(0));
    assert(rms(0)>0);
    Y8950Shutdown();
}
#define F3(r,v) REG(YMF262Write,r,v)
static void test_opl3(void) {
    int result=YMF262Init(1,HZ*4,HZ*4/288);
    assert(result==0);
    YMF262SetTimerHandler(0,timer,0);
    YMF262SetIRQHandler(0,on_irq,0);
    F3(2,255); F3(4,1);
    assert(fabs(period[0]*HZ*4-1152)<0.01);
    YMF262TimerOver(0,0);
    assert(irq);
    F3(4,0x80);
    assert(!irq);
    YMF262Write(0,2,5); YMF262Write(0,3,1);
    KEY(YMF262Write);
    for(int ch=0;ch<4;ch++) {
        F3(0xc0,16<<ch);
        YMF262UpdateOne(0,out,N);
        for(int i=0;i<4;i++) assert((rms(i)>0)==(i==ch));
    }
    printf("YMF262 FM %.2f\n",rms(3));
    assert(fabs(rms(3)-2885.61)<10);
#ifdef MODERN
    // Five phase-aligned carriers exceed 16-bit range before M1's 1/2 gain.
    YMF262ResetChip(0);
    YMF262Write(0,2,5); YMF262Write(0,3,1);
    const int slots[]={3,4,5,11,12};
    for(int i=0;i<5;i++) {
        F3(0x20+slots[i],0x21);
        F3(0x60+slots[i],0xf0);
        F3(0xc0+i,0x10);
        F3(0xa0+i,0x44);
        F3(0xb0+i,0x32);
    }
    YMF262UpdateOne(0,out,N);
    int peak=0;
    for(int i=0;i<N;i++) if(pcm[0][i]>peak) peak=pcm[0][i];
    printf("YMF262 five-carrier peak %d\n",peak);
    assert(peak>20000 && peak<21000);
#endif
    YMF262Shutdown();
}
#define PORT(p,r,v) do { YMF278B_control_port_0_##p##_w(0,r); YMF278B_data_port_0_##p##_w(0,v); } while(0)
static void test_opl4(void) {
    struct YMF278B_interface cfg={1,{33868800},{0},{0},{opl4_irq}};
    struct MachineSound sound={SOUND_YMF278B,&cfg};
    memset(rom,0,sizeof rom);
    rom[1]=1; rom[5]=0xff; rom[6]=0xc0; rom[8]=0xf0;
    for(int i=0;i<64;i++) rom[256+i]=(i&8)?32:224;
    timer_init(44100,60);
    int result=YMF278B_sh_start(&sound);
    assert(result==0 && render);
    PORT(B,5,3);
#ifdef MODERN
    assert(YMF278B_status_port_0_r(0)==2);
    PORT(C,2,1); PORT(C,3,0); PORT(C,4,1); PORT(C,5,0);
    YMF278B_control_port_0_C_w(0,6);
    assert(YMF278B_data_port_0_r(0)==rom[256]);
    PORT(C,2,0);
#endif
    PORT(C,8,0); PORT(C,0x38,0); PORT(C,0x50,1); PORT(C,0xf9,0); PORT(C,0x68,0x80);
#ifdef MODERN
    assert((YMF278B_status_port_0_r(0)&3)==3);
    timer_run_frame();
    assert((YMF278B_status_port_0_r(0)&3)==2);
#endif
    render(0,out,N);
    printf("YMF278B PCM %.2f / %.2f\n",rms(0),rms(1));
    assert(rms(0)>0 && rms(0)==rms(1));
#ifdef MODERN
    assert((YMF278B_status_port_0_r(0)&3)==0);
    PORT(C,0xf9,0x3f); PORT(C,0xf8,0);
    PORT(A,0xc0,0x10); PORT(A,0x23,0x21); PORT(A,0x63,0xf0);
    PORT(A,0xa0,0x44); PORT(A,0xb0,0x32);
    render(0,out,N);
    assert(rms(0)>0 && rms(1)==0);
    PORT(A,2,250); PORT(A,4,1);
    timer_run_frame();
    assert(irq);
    PORT(A,4,0x80);
    assert(!irq);
#endif
    YMF278B_sh_stop();
    timer_run_frame();
}
int main(void) {
    setbuf(stdout,NULL);
    test_opll(); test_msx(); test_opl3(); test_opl4();
    return 0;
}
