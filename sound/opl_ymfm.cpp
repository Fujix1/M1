// M1 OPL family adapters. Keep the legacy C interfaces for board drivers.
#include "ymfm_opl.h"
#include <type_traits>
#include "driver.h"
extern "C" {
#include "fmopl.h"
#include "ym2413.h"
#include "ymf262.h"
}

namespace {
// Preserve the wide channel sum until after M1's OPL3 gain adjustment.
// ymf262::generate normally clamps the sum to 16 bits before returning.
struct M1Opl3 : ymfm::ymf262 {
    using ymfm::ymf262::ymf262;
    void generate(output_data *out) {
        m_fm.clock(fm_engine::ALL_CHANNELS);
        m_fm.output(out->clear(), 0, 32767, fm_engine::ALL_CHANNELS);
        for (auto &v : out->data) v /= 2;
    }
};

struct ExternalPort {
    OPL_PORTHANDLER_W write = nullptr;
    OPL_PORTHANDLER_R read = nullptr;
    int param = 0;
};

template<class Chip>
struct Opl final : ymfm::ymfm_interface {
    explicit Opl(int hz) : clock(hz), chip(*this) {}
    const int clock;
    Chip chip;
    OPL_TIMERHANDLER timer = nullptr;
    OPL_IRQHANDLER irq = nullptr;
    OPL_UPDATEHANDLER update = nullptr;
    int timer_base = 0, irq_param = 0, stream = 0;
    bool pending[2]{};
    bool irq_state = false;
    ExternalPort io[2]; // Y8950 general I/O and keyboard
    const UINT8 *rom = nullptr;
    uint32_t rom_size = 0;
    double busy_until = 0;

    uint8_t ymfm_external_read(ymfm::access_class type, uint32_t addr) override {
        if (type == ymfm::ACCESS_IO)
            return addr < 2 && io[addr].read ? io[addr].read(io[addr].param) : 0;
        return rom && addr < rom_size ? rom[addr] : 0xff;
    }
    void ymfm_external_write(ymfm::access_class type, uint32_t addr, uint8_t value) override {
        if (type == ymfm::ACCESS_IO && addr < 2 && io[addr].write)
            io[addr].write(io[addr].param, value);
    }
    void ymfm_set_busy_end(uint32_t clocks) override {
        if constexpr (std::is_same_v<Chip, ymfm::ymf278b>)
            busy_until = timer_virtual_time() + double(clocks) / clock;
    }
    bool ymfm_is_busy() override { return timer_virtual_time() < busy_until; }

    void ymfm_set_timer(uint32_t t, int32_t clocks) override {
        if (!timer) return;
        if (pending[t]) timer(timer_base + t, 0);
        pending[t] = clocks >= 0;
        if (pending[t]) timer(timer_base + t, double(clocks) / clock);
    }
    void cancel() {
        for (unsigned t = 0; t < 2; ++t) ymfm_set_timer(t, -1);
    }
    void expire(int t) {
        pending[t] = false;
        m_engine->engine_timer_expired(t);
    }
    void ymfm_update_irq(bool state) override {
        irq_state = state;
        if (irq) irq(irq_param, state);
    }
};
template<class Chip, int Max>
struct OplBank {
    std::unique_ptr<Opl<Chip>> chips[Max];

    int init(int count, int clock, int rate) {
        if (chips[0] || count < 1 || count > Max || clock <= 0 || rate <= 0)
            return -1;
        for (int n = 0; n < count; ++n) {
            chips[n] = std::make_unique<Opl<Chip>>(clock);
            if (chips[n]->chip.sample_rate(clock) != unsigned(rate)) {
                shutdown();
                return -1;
            }
            chips[n]->chip.reset();
        }
        return 0;
    }
    void shutdown() {
        for (auto &op : chips) {
            if (op) op->cancel();
            op.reset();
        }
    }
    void reset(int n) {
        chips[n]->cancel();
        chips[n]->chip.reset();
    }
    void setTimer(int n, OPL_TIMERHANDLER handler, int base) {
        chips[n]->timer = handler;
        chips[n]->timer_base = base;
    }
    void setIRQ(int n, OPL_IRQHANDLER handler, int param) {
        chips[n]->irq = handler;
        chips[n]->irq_param = param;
    }
    void setUpdate(int n, OPL_UPDATEHANDLER handler, int stream) {
        chips[n]->update = handler;
        chips[n]->stream = stream;
    }
    int write(int n, int port, int data) {
        auto &op = *chips[n];
        if ((port & 1) && op.update) op.update(op.stream, 0);
        op.chip.write(port, data);
        // A Y8950 status read can change the ADPCM interrupt state.
        return op.irq_state;
    }
    unsigned char read(int n, int port) { return chips[n]->chip.read(port); }
    int timerOver(int n, int timer) {
        chips[n]->expire(timer);
        return chips[n]->irq_state;
    }
    template<int First = 0, int Count = Chip::OUTPUTS>
    void render(int n, INT16 **buffers, int length) {
        static_assert(First + Count <= Chip::OUTPUTS);
        auto &chip = chips[n]->chip;
        for (int i = 0; i < length; ++i) {
            typename Chip::output_data sample;
            chip.generate(&sample);
            for (int ch = 0; ch < Count; ++ch) {
                int value = sample.data[First + ch];
                // OPLL's multiplexed DAC is scaled by 128/9 in ymfm. Match
                // the legacy single-carrier level on both MO and RO.
                if constexpr (std::is_same_v<Chip, ymfm::ym2413>) value = value * 9 / 16;
                buffers[ch][i] = std::clamp(value, -32768, 32767);
            }
        }
    }
    void update(int n, INT16 *buffer, int length) { render<0,1>(n, &buffer, length); }
};

OplBank<ymfm::ym3526, MAX_3526> opl;
OplBank<ymfm::ym3812, MAX_3812> opl2;
OplBank<ymfm::y8950, MAX_8950> msx;
OplBank<ymfm::ym2413, MAX_2413> opll;
OplBank<M1Opl3, MAX_262> opl3;
OplBank<ymfm::ymf278b, MAX_YMF278B> opl4;
TimerT *opl4_timers[MAX_YMF278B * 2]{};
const YMF278B_interface *opl4_config = nullptr;

void opl4Expire(int id) {
    opl4_timers[id] = nullptr;
    opl4.chips[id / 2]->expire(id % 2);
}
void opl4Timer(int id, double period) {
    if (opl4_timers[id]) timer_remove(opl4_timers[id]);
    opl4_timers[id] = period ? timer_set(period, id, opl4Expire) : nullptr;
}
void opl4IRQ(int n, int state) {
    if (auto fn = opl4_config->irq_callback[n]) fn(state);
}
void opl4Update(int n, INT16 **out, int length) {
    // DO2 carries the stereo mix with the chip's FM and PCM level registers.
    opl4.render<4,2>(n, out, length);
}
void opl4Write(int n, int port, int value) {
    auto &op = *opl4.chips[n];
    if (port & 1) stream_update(op.stream, 0);
    // Reading status after every write would consume the one-shot chip ID.
    op.chip.write(port, value);
}
UINT8 opl4Status(int n) {
    // Wave loading advances as samples are rendered, even during CPU polling.
    stream_update(opl4.chips[n]->stream, 0);
    return opl4.read(n, 0);
}
}

extern "C" {
int YM3526Init(int count, int clock, int rate) { return opl.init(count, clock, rate); }
void YM3526Shutdown() { opl.shutdown(); }
void YM3526ResetChip(int n) { opl.reset(n); }
void YM3526SetTimerHandler(int n, OPL_TIMERHANDLER fn, int base) { opl.setTimer(n, fn, base); }
void YM3526SetIRQHandler(int n, OPL_IRQHANDLER fn, int param) { opl.setIRQ(n, fn, param); }
void YM3526SetUpdateHandler(int n, OPL_UPDATEHANDLER fn, int stream) { opl.setUpdate(n, fn, stream); }
int YM3526Write(int n, int port, int data) { return opl.write(n, port, data); }
unsigned char YM3526Read(int n, int port) { return opl.read(n, port); }
int YM3526TimerOver(int n, int timer) { return opl.timerOver(n, timer); }
void YM3526UpdateOne(int n, INT16 *buffer, int length) { opl.update(n, buffer, length); }

int YM3812Init(int count, int clock, int rate) { return opl2.init(count, clock, rate); }
void YM3812Shutdown() { opl2.shutdown(); }
void YM3812ResetChip(int n) { opl2.reset(n); }
void YM3812SetTimerHandler(int n, OPL_TIMERHANDLER fn, int base) { opl2.setTimer(n, fn, base); }
void YM3812SetIRQHandler(int n, OPL_IRQHANDLER fn, int param) { opl2.setIRQ(n, fn, param); }
void YM3812SetUpdateHandler(int n, OPL_UPDATEHANDLER fn, int stream) { opl2.setUpdate(n, fn, stream); }
int YM3812Write(int n, int port, int data) { return opl2.write(n, port, data); }
unsigned char YM3812Read(int n, int port) { return opl2.read(n, port); }
int YM3812TimerOver(int n, int timer) { return opl2.timerOver(n, timer); }
void YM3812UpdateOne(int n, INT16 *buffer, int length) { opl2.update(n, buffer, length); }

int Y8950Init(int count, int clock, int rate) { return msx.init(count, clock, rate); }
void Y8950Shutdown() { msx.shutdown(); }
void Y8950ResetChip(int n) { msx.reset(n); }
void Y8950SetTimerHandler(int n, OPL_TIMERHANDLER fn, int base) { msx.setTimer(n, fn, base); }
void Y8950SetIRQHandler(int n, OPL_IRQHANDLER fn, int param) { msx.setIRQ(n, fn, param); }
void Y8950SetUpdateHandler(int n, OPL_UPDATEHANDLER fn, int stream) { msx.setUpdate(n, fn, stream); }
int Y8950Write(int n, int port, int data) { return msx.write(n, port, data); }
unsigned char Y8950Read(int n, int port) { return msx.read(n, port); }
int Y8950TimerOver(int n, int timer) { return msx.timerOver(n, timer); }
void Y8950UpdateOne(int n, INT16 *buffer, int length) { msx.update(n, buffer, length); }

int YMF262Init(int count, int clock, int rate) { return opl3.init(count, clock, rate); }
void YMF262Shutdown() { opl3.shutdown(); }
void YMF262ResetChip(int n) { opl3.reset(n); }
void YMF262SetTimerHandler(int n, OPL_TIMERHANDLER fn, int base) { opl3.setTimer(n, fn, base); }
void YMF262SetIRQHandler(int n, OPL_IRQHANDLER fn, int param) { opl3.setIRQ(n, fn, param); }
void YMF262SetUpdateHandler(int n, OPL_UPDATEHANDLER fn, int stream) { opl3.setUpdate(n, fn, stream); }
int YMF262Write(int n, int port, int data) { return opl3.write(n, port, data); }
unsigned char YMF262Read(int n, int port) { return opl3.read(n, port); }
int YMF262TimerOver(int n, int timer) { return opl3.timerOver(n, timer); }
void YMF262UpdateOne(int n, INT16 **buffer, int length) { opl3.render(n, buffer, length); }

void Y8950SetDeltaTMemory(int n, void *data, int size) {
    msx.chips[n]->rom = static_cast<const UINT8 *>(data);
    msx.chips[n]->rom_size = size > 0 ? size : 0;
}
void Y8950SetPortHandler(int n, OPL_PORTHANDLER_W w, OPL_PORTHANDLER_R r, int param) {
    msx.chips[n]->io[0] = {w, r, param};
}
void Y8950SetKeyboardHandler(int n, OPL_PORTHANDLER_W w, OPL_PORTHANDLER_R r, int param) {
    msx.chips[n]->io[1] = {w, r, param};
}

int YM2413Init(int count, int clock, int rate) { return opll.init(count, clock, rate); }
void YM2413Shutdown() { opll.shutdown(); }
void YM2413ResetChip(int n) { opll.reset(n); }
void YM2413SetUpdateHandler(int n, OPLL_UPDATEHANDLER fn, int stream) { opll.setUpdate(n, fn, stream); }
void YM2413Write(int n, int port, int data) { opll.write(n, port, data); }
unsigned char YM2413Read(int n, int port) { return opll.read(n, port); }
void YM2413UpdateOne(int n, INT16 **out, int length) { opll.render(n, out, length); }

int YMF278B_sh_start(const MachineSound *sound) {
    auto cfg = static_cast<const YMF278B_interface *>(sound->sound_interface);
    if (opl4_config || cfg->num < 1 || cfg->num > MAX_YMF278B) return 1;
    for (int n = 0; n < cfg->num; ++n)
        if (cfg->clock[n] < 768 || !memory_region(cfg->region[n]) ||
            memory_region_length(cfg->region[n]) <= 0) return 1;

    opl4_config = cfg;
    for (int n = 0; n < cfg->num; ++n) {
        auto &op = opl4.chips[n];
        op = std::make_unique<Opl<ymfm::ymf278b>>(cfg->clock[n]);
        op->rom = memory_region(cfg->region[n]);
        op->rom_size = memory_region_length(cfg->region[n]);
        op->chip.reset();
        opl4.setTimer(n, opl4Timer, n * 2);
        opl4.setIRQ(n, opl4IRQ, n);
        const char *names[] = {"YMF278B L", "YMF278B R"};
        int levels[] = {cfg->mixing_level[n] & 0xffff, (cfg->mixing_level[n] >> 16) & 0xffff};
        op->stream = stream_init_multi(2, names, levels, op->chip.sample_rate(op->clock), n, opl4Update);
    }
    return 0;
}
void YMF278B_sh_stop() {
    opl4.shutdown();
    opl4_config = nullptr;
}
READ_HANDLER(YMF278B_status_port_0_r) { return opl4Status(0); }
READ_HANDLER(YMF278B_data_port_0_r) { return opl4.read(0, 5); }
WRITE_HANDLER(YMF278B_control_port_0_A_w) { opl4Write(0, 0, data); }
WRITE_HANDLER(YMF278B_data_port_0_A_w) { opl4Write(0, 1, data); }
WRITE_HANDLER(YMF278B_control_port_0_B_w) { opl4Write(0, 2, data); }
WRITE_HANDLER(YMF278B_data_port_0_B_w) { opl4Write(0, 3, data); }
WRITE_HANDLER(YMF278B_control_port_0_C_w) { opl4Write(0, 4, data); }
WRITE_HANDLER(YMF278B_data_port_0_C_w) { opl4Write(0, 5, data); }
READ_HANDLER(YMF278B_status_port_1_r) { return opl4Status(1); }
READ_HANDLER(YMF278B_data_port_1_r) { return opl4.read(1, 5); }
WRITE_HANDLER(YMF278B_control_port_1_A_w) { opl4Write(1, 0, data); }
WRITE_HANDLER(YMF278B_data_port_1_A_w) { opl4Write(1, 1, data); }
WRITE_HANDLER(YMF278B_control_port_1_B_w) { opl4Write(1, 2, data); }
WRITE_HANDLER(YMF278B_data_port_1_B_w) { opl4Write(1, 3, data); }
WRITE_HANDLER(YMF278B_control_port_1_C_w) { opl4Write(1, 4, data); }
WRITE_HANDLER(YMF278B_data_port_1_C_w) { opl4Write(1, 5, data); }
}
