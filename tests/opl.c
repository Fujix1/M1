#include <windows.h>
#include <assert.h>
#ifdef NDEBUG
#error Assertions must be enabled in tests
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
static const char *export_name(const char *chip, const char *suffix) {
    static char name[64];
    snprintf(name,sizeof name,"%s%s",chip,suffix);
    return name;
}
#define API(ret,name,args) ret (*name) args = (void *)GetProcAddress(lib,export_name(chip,#name)); assert(name)
#define REG(n,r,v) do { Write(n,0,r); Write(n,1,v); } while(0)
enum { N=16384, CLOCK=3579545 };
static short pcm[N], reference[N];
static double periods[4];
static int irq, updates;
static void timer(int id,double sec) { assert(id>=2 && id<4); periods[id]=sec; }
static void interrupt(int id,int level) { assert(id==1); irq=level; }
static void flush(int id,int interval) { assert(id==42 && interval==0); ++updates; }

static double run(const char *chip, const char *path, int tl, int split, int modern) {
    HMODULE lib=LoadLibraryA(path);
    assert(lib);
    API(int,Init,(int,int,int));
    API(void,Shutdown,(void));
    API(void,ResetChip,(int));
    API(int,Write,(int,int,int));
    API(unsigned char,Read,(int,int));
    API(void,UpdateOne,(int,short *,int));
    API(void,SetTimerHandler,(int,void(*)(int,double),int));
    API(void,SetIRQHandler,(int,void(*)(int,int),int));
    API(void,SetUpdateHandler,(int,void(*)(int,int),int));
    API(int,TimerOver,(int,int));
    int rc=Init(2,CLOCK,CLOCK/72);
    assert(rc==0);
    if (modern) {
        SetTimerHandler(1,timer,2);
        SetIRQHandler(1,interrupt,1);
        SetUpdateHandler(1,flush,42);
        updates=0;
        for (int t=0;t<2;t++) {
            REG(1,2+t,255);
            REG(1,4,1<<t);
            assert(fabs(periods[2+t]*CLOCK-(t?1152:288))<0.01);
            TimerOver(1,t);
            assert(irq && Read(1,0)==(0x86|(0x40>>t)));
            assert(Read(0,0)==6);
            REG(1,4,0x80);
            assert(!irq);
            ResetChip(1);
            assert(periods[2+t]==0 && Read(1,0)==6);
        }
        assert(updates==6);
        REG(1,4,3);
    }
    // Channel 0, sustained carrier, silent modulator.
    REG(0,0x20,0x21); REG(0,0x23,0x21);
    REG(0,0x40,63); REG(0,0x43,tl);
    REG(0,0x60,0); REG(0,0x63,0xf0);
    REG(0,0xa0,0x44); REG(0,0xb0,0x32);
    for(int i=0;i<N;) {
        int len=split && N-i>127 ? 127 : N-i;
        UpdateOne(0,pcm+i,len);
        i+=len;
    }
    double sum=0;
    int peak=0;
    for(int i=1024;i<N;i++) {
        int v=pcm[i];
        sum+=v*v;
        if(abs(v)>peak) peak=abs(v);
    }
    assert(peak>0 && peak<32767);
    if (modern && tl==0) {
        // OPL ignores waveform select. OPL2 waveform 1 suppresses negative halves.
        short wave[1024];
        REG(0,1,0x20);
        REG(0,0xe3,1);
        UpdateOne(0,wave,1024);
        int low=0, high=0;
        for (int i=32;i<1024;i++) {
            if (wave[i]<low) low=wave[i];
            if (wave[i]>high) high=wave[i];
        }
        assert(high>3000);
        assert(strcmp(chip,"YM3526")==0 ? low < -3000 : low >= -1);
    }
    Shutdown();
    assert(periods[2]==0 && periods[3]==0);
    FreeLibrary(lib);
    if(!split) printf(" peak=%d RMS=%.2f",peak,sqrt(sum/(N-1024)));
    return sum;
}
static void compare(const char *chip) {
    for(int tl=0;tl<=32;tl+=16) {
        printf("%s TL=%d legacy",chip,tl);
        double old=run(chip,"build/legacy/m1.dll",tl,0,0);
        printf(" ymfm");
        double current=run(chip,"build/m1.dll",tl,0,1);
        double delta=10*log10(current/old);
        printf(" delta=%+.4f dB\n",delta);
        assert(fabs(delta)<0.1);
        memcpy(reference,pcm,sizeof pcm);
        run(chip,"build/m1.dll",tl,1,1);
        assert(!memcmp(reference,pcm,sizeof pcm));
    }
}

int main(void) {
    compare("YM3526");
    compare("YM3812");
    return 0;
}
