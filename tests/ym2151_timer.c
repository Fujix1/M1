#include "driver.h"
#include "ym2151.h"
#include <assert.h>
#ifdef NDEBUG
#error Assertions must be enabled in tests
#endif
#include <math.h>
#include <stdio.h>

// Drive the real scheduler without a board, CPU or mixer.
static struct M1Machine machine = {44100};
struct M1Machine *Machine = &machine;
void memory_context_switch(int n) {}
void m1snd_update_dsps(long pos, long total) {}
static int irq, port;
static double irq_time;
static void on_irq(int level) {
    irq = level;
    if (level) irq_time = timer_virtual_time();
}
static void on_port(offs_t offset, data8_t value) { port = value; }

int main(void) {
    timer_init(44100, 60);
    int result = YM2151Init(2, 3579545, 3579545/64);
    assert(result == 0);
    YM2151SetIrqHandler(0, on_irq);
    YM2151SetPortWriteHandler(0, on_port);
    YM2151WriteReg(0, 0x1b, 0xc0);
    assert(port == 3 && (YM2151ReadStatus(0) & 128));
    timer_run_frame();
    assert(YM2151ReadStatus(0) == 0);
    const double settings[] = {1.0, 2.0, 0.8};
    const double expected[] = {4096, 8192, 3276.8};
    for (int i=0; i<3; ++i)
    for (int t=0; t<2; ++t) {
        int mask = 1<<t;
        // Both register settings below give 4096 master clocks.
        ym2151_hack = settings[i];
        YM2151WriteReg(0, 0x10, 240);
        YM2151WriteReg(0, 0x12, 252);
        double start = timer_virtual_time();
        YM2151WriteReg(0, 0x14, mask*5);
        timer_run_frame();
        assert(irq && (YM2151ReadStatus(0) & 3) == mask);
        printf("Timer %c first IRQ after %.2f clocks\n", 'A'+t, (irq_time-start)*3579545);
        assert(fabs((irq_time-start)*3579545 - expected[i]) < 0.01);
        assert(YM2151ReadStatus(1) == 0);
        YM2151WriteReg(0, 0x14, 0x30);
        assert(!irq);
        YM2151WriteReg(0, 0x14, mask*5);
        YM2151ResetChip(0);
        timer_run_frame();
        assert(!irq && YM2151ReadStatus(0) == 0);
    }
    YM2151WriteReg(0, 0x14, 5);
    YM2151Shutdown();
    timer_run_frame();
    puts("YM2151 timers, IRQ, BUSY, port, isolation and shutdown OK");
    return 0;
}
