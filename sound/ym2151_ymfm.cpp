// YM2151 bridge for M1's existing 2151intf.c and virtual clock.
#include "ymfm_opm.h"
#include "driver.h"
extern "C" {
#include "ym2151.h"
// Shared board drivers set this during stream updates.
double ym2151_hack = 1.0;
}

namespace {
struct Opm final : ymfm::ymfm_interface {
    Opm(int index, int hz) : id(index), clock(hz), chip(*this) {}
    int id, clock;
    ymfm::ym2151 chip;
    TimerT *timers[2]{};
    double busy_until = 0;
    void (*irq)(int) = nullptr;
    mem_write_handler port = nullptr;

    static void expire(int token);
    void cancel(int t) {
        if (timers[t]) timer_remove(timers[t]);
        timers[t] = nullptr;
    }
    void ymfm_set_timer(uint32_t t, int32_t clocks) override {
        cancel(t);
        // Board-specific timer periods: DECO 2.0, Jaleco Hachoo 0.8.
        if (clocks >= 0)
            timers[t] = timer_set(clocks * ym2151_hack / clock, id * 2 + t, expire);
    }
    void ymfm_set_busy_end(uint32_t clocks) override {
        busy_until = timer_virtual_time() + double(clocks) / clock;
    }
    bool ymfm_is_busy() override { return timer_virtual_time() < busy_until; }
    void ymfm_update_irq(bool state) override { if (irq) irq(state); }
    void ymfm_external_write(ymfm::access_class type, uint32_t, uint8_t value) override {
        if (type == ymfm::ACCESS_IO && port) port(0, value);
    }
    ~Opm() override { cancel(0); cancel(1); }
};
std::unique_ptr<Opm> chips[MAX_2151];
void Opm::expire(int token) {
    auto &opm = *chips[token / 2];
    opm.timers[token % 2] = nullptr;
    opm.m_engine->engine_timer_expired(token % 2);
}
}

extern "C" {
int YM2151Init(int count, int clock, int rate) {
    if (chips[0] || count < 1 || count > MAX_2151 || clock <= 0 || rate != clock / 64)
        return -1;
    ym2151_hack = 1.0;
    for (int n = 0; n < count; ++n) {
        chips[n] = std::make_unique<Opm>(n, clock);
        YM2151ResetChip(n);
    }
    return 0;
}
void YM2151Shutdown() {
    for (auto &opm : chips) opm.reset();
}
void YM2151ResetChip(int n) {
    auto &opm = *chips[n];
    opm.cancel(0);
    opm.cancel(1);
    opm.busy_until = 0;
    opm.chip.reset();
}
void YM2151SetIrqHandler(int n, void (*handler)(int)) { chips[n]->irq = handler; }
void YM2151SetPortWriteHandler(int n, mem_write_handler handler) { chips[n]->port = handler; }
int YM2151ReadStatus(int n) { return chips[n]->chip.read_status(); }
void YM2151WriteReg(int n, int reg, int value) {
    auto &chip = chips[n]->chip;
    chip.write_address(reg);
    chip.write_data(value);
}
void YM2151UpdateOne(int n, INT16 **out, int length) {
    auto &chip = chips[n]->chip;
    for (int i = 0; i < length; ++i) {
        ymfm::ym2151::output_data sample;
        chip.generate(&sample);
        for (int side = 0; side < 2; ++side)
            out[side][i] = std::clamp(sample.data[side], -32768, 32767);
    }
}
}
