#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#ifdef NDEBUG
#error Assertions must be enabled in tests
#endif

#define API(ret,name,args) ret (*name) args = (void *)GetProcAddress(lib,#name); assert(name)
enum { N = 16384 };
static short pcm[2][N], reference[2][N];
static double measure(const char *path, int pan, int tl, int operators, int split) {
    HMODULE lib = LoadLibraryA(path);
    assert(lib);
    API(void,timer_init,(long,double));
    API(int,YM2151Init,(int,int,int));
    API(void,YM2151Shutdown,(void));
    API(void,YM2151WriteReg,(int,int,int));
    API(void,YM2151UpdateOne,(int,short **,int));
    timer_init(44100,60);
    int result = YM2151Init(1,3579545,3579545/64);
    assert(result == 0);
    // Constant key code, no modulation, parallel carriers.
    YM2151WriteReg(0,0x20,pan|7);
    YM2151WriteReg(0,0x28,0x4a);
    for (int i=0;i<4;i++) {
        YM2151WriteReg(0,0x40+i*8,i+1);
        YM2151WriteReg(0,0x60+i*8,tl);
        YM2151WriteReg(0,0x80+i*8,31);
    }
    YM2151WriteReg(0,8,operators==1 ? 8 : 0x78);
    for (int i=0;i<N;) {
        int len = split && N-i>127 ? 127 : N-i;
        short *out[2]={pcm[0]+i,pcm[1]+i};
        YM2151UpdateOne(0,out,len);
        i+=len;
    }
    double sum=0;
    for (int side=0;side<2;side++) {
        int peak=0;
        double power=0;
        for (int i=1024;i<N;i++) {
            int v=pcm[side][i];
            if(abs(v)>peak) peak=abs(v);
            power+=v*v;
        }
        assert((peak>0)==!!(pan & (64<<side)));
        sum+=power;
        if (!split) printf(" %d/%.2f",peak,sqrt(power/(N-1024)));
    }
    YM2151Shutdown();
    FreeLibrary(lib);
    return sum;
}
int main(void) {
    int cases[][3]={{64,0,1},{128,24,1},{192,0,4},{192,32,4}};
    for(int i=0;i<4;i++) {
        int *c=cases[i];
        printf("pan=%02x TL=%d carriers=%d legacy",c[0],c[1],c[2]);
        double old=measure("build/legacy/m1.dll",c[0],c[1],c[2],0);
        printf(" ymfm");
        double current=measure("build/m1.dll",c[0],c[1],c[2],0);
        double delta=10*log10(current/old);
        printf(" delta=%+.4f dB\n",delta);
        assert(fabs(delta)<0.1);
        memcpy(reference,pcm,sizeof pcm);
        measure("build/m1.dll",c[0],c[1],c[2],1);
        assert(!memcmp(reference,pcm,sizeof pcm));
    }
}
