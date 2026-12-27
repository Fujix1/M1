// Exercise the actual board handlers without requiring a game ROM.
#include "boards/brd_psycho.cpp"
#include <assert.h>
#ifdef NDEBUG
#error Assertions must be enabled in tests
#endif

static M1GameT game;
M1GameT *games = &game;
int curgame, nDSoundSegLen = 735;
static M1Machine machine = {44100};
M1Machine *Machine = &machine;
static int irq, edges, pulses;
void m1snd_addToCmdQueue(int) {}
void cpu_set_irq_line(int cpu,int line,int state) {
    assert(cpu == 0 && line == 0);
    irq = state;
    ++edges;
}
TimerT *timer_set(double period,int,void (*fn)(int)) {
    assert(period == 1.0/120 && fn == snk_timer);
    ++pulses;
    return NULL;
}
double timer_get_cur_dsp_time(void) { return 0; }
void timer_yield(void) {}
READ_HANDLER(YM3526_status_port_0_r) { return 0; }
READ_HANDLER(Y8950_status_port_0_r) { return 0; }
WRITE_HANDLER(YM3526_control_port_0_w) {}
WRITE_HANDLER(YM3526_write_port_0_w) {}
WRITE_HANDLER(Y8950_control_port_0_w) {}
WRITE_HANDLER(Y8950_write_port_0_w) {}

static void check_psychos(char *set) {
    game.zipname = set;
    edges = 0;
    SNK_Init(44100);
    assert(!pulses);
    SNK_SendCmd(42,0);
    assert(irq == ASSERT_LINE && latch_r(0)==42 && snk_sound_register_r(0)==12);
    snk_sound_callback0_w(1);
    snk_sound_callback1_w(1);
    snk_sound_callback0_w(0);
    assert(snk_sound_register_r(0)==15 && edges==1);
    snk_sound_register_w(0,0x7f);
    snk_sound_register_w(0,0xef);
    assert(irq == ASSERT_LINE && snk_sound_register_r(0)==6);
    snk_sound_register_w(0,0xdf);
    assert(irq == CLEAR_LINE && snk_sound_register_r(0)==4 && edges==2);
    snk_sound_register_w(0,0xbf);
    assert(!snk_sound_register_r(0));
    snk_sound_callback1_w(1);
    assert(irq == ASSERT_LINE && edges==3);
    snk_sound_register_w(0,0x0f);
    assert(irq == CLEAR_LINE && edges==4);
}
static void source(int, INT16 *buf, int len) {
    for(int i=0;i<len;i++) buf[i] = i==0 ? 24000 : i==1 ? -24000 : 1024;
}
int main() {
    check_psychos("psychos");
    check_psychos("psychosj");
    game.zipname = "tnk3";
    SNK_Init(44100);
    SNK_SendCmd(42,0);
    assert(pulses==1 && latch_r(0)==42 && snk_sound_register_r(0)==0);
    streams_sh_start();
    stream_init("A",100,44100,0,source);
    stream_init("B",100,44100,0,source);
    INT16 out[6];
    StreamSys_Run(out,3);
    assert(out[0]==32767 && out[1]==32767);
    assert(out[2]==-32768 && out[3]==-32768);
    assert(out[4]==2040 && out[5]==2040);
    streams_sh_stop();
    puts("Psycho Soldier IRQ, legacy polling and mixer saturation OK");
    return 0;
}
