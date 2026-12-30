#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "hal/PERF.hpp"
#if BENCH_RTT
#include "SEGGER_RTT.h"
#endif
#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include "DdrClocks.hpp"
#include "hal/MMU.hpp"
#include "hal/boards/beaglebone_black.hpp"
#include "hal/sysTimer.hpp"
#include "kernel/Ipc.hpp"

using namespace BoobOS;

extern "C" {
void boob_install();
[[noreturn]] void boob_restore(void*);
void boob_call(uint32_t number, uint32_t arg = 0);
volatile uint32_t boob_fault[7]{}; // vector, PC, SPSR, DFSR, DFAR, IFSR, IFAR
volatile uint32_t boob_ticks{}, boob_switches{}, boob_preemptions{};
volatile uint32_t bench_irq_entry{}, bench_work{}, bench_stress{}, bench_checks{};
volatile uint32_t bench_bad_word{}, bench_expected{}, bench_actual{}, bench_phase{};
volatile uint32_t bench_rtt_drops{};
void bench_probe(const uint32_t*, uint32_t);
void bench_idle();
extern unsigned char __svc_stack_start[], __svc_stack_end[];
}

namespace {
// SYS SP can be only word-aligned at the exact instruction interrupted by IRQ.
struct Frame {
    uint32_t d[64], fpscr, fpexc, r[13], lr, pc, cpsr;
};
static_assert(sizeof(Frame) == 328 && offsetof(Frame, r) == 264 &&
              offsetof(Frame, pc) == 320 && alignof(Frame) == 4);

enum Call : uint32_t { Yield, Sleep, Exit, Receive, Send, Reply, Mark };
constexpr uint32_t probeA = 0xAABB0011, probeB = 0xBBCC0022;
constexpr uint32_t switches = 1000000;
static_assert(switches % 2 == 0);
constexpr uint32_t samples = 1024, warm = 32;
constexpr unsigned sizes[] = {0, 8, 32, 64};
constexpr uint32_t fillByte = 0xa5;
alignas(8) uint32_t patterns[2][80];
volatile uint32_t stamp{}, tickStart{}, wakeStart{}, irqStart{}, tickEnd{};
uint32_t frequency{};
bool rttReady{};
struct Series {
    uint32_t data[samples]{};
    uint32_t interrupted{};
    void record(uint32_t index, uint32_t delta, bool hit = false) {
        if (index < warm) return;
        data[index - warm] = delta;
        if (hit) ++interrupted;
    }
};
Series baseline, svc, irq, wake, interval, roundtrip[4];
constexpr uint32_t guard = 0xB00B05A8;
constexpr uint32_t stackBytes = 8192;
alignas(8) std::byte stacks[3][stackBytes];
Thread tasks[3];
Dispatcher scheduler;
VirtualClock ticks;
TimerQueue deadlines;
IpcKernel ipc(scheduler, ticks, deadlines);
ChannelHandle channel;
ConnectHandle connection;
ReceiveEvent rx;
std::array<uint8_t, 64> payload{};
uint32_t length{};
volatile uint32_t echoes{};
volatile bool serialReady = false;
}

extern "C" [[gnu::noinline]] void boob_print(const char* s) {
#if BENCH_RTT
    if (rttReady) {
        const auto n = static_cast<unsigned>(std::strlen(s));
        if (SEGGER_RTT_WriteNoLock(0, s, n) != n) bench_rtt_drops = bench_rtt_drops + 1;
    }
#endif
    Board::get_uart0().put_string(s);
}

extern "C" [[gnu::noinline, noreturn]] void boob_panic(uint32_t reason) {
    asm volatile("cpsid if" ::: "memory");
    boob_fault[0] = 0x100u + reason;
    if (serialReady) {
        char msg[] = "BENCH FAIL code=0000 inspect boob_fault and bench_bad_word\r\n";
        for (int i = 19; i >= 16; --i) {
            msg[i] = "0123456789ABCDEF"[reason & 15u];
            reason >>= 4;
        }
        boob_print(msg);
    }
    for (;;) asm volatile("wfi");
}

// Route newlib and Result<T> contract failures to the board fault record.
extern "C" void abort() noexcept {
    boob_panic(18);
}

extern "C" [[gnu::noinline]] void boob_board_init() {
    init_memory(); // initializes PMCCNTR at one count per CPU cycle
    frequency = HAL::PERF::get_mpu_freq_hz();
    EXAMPLES::InitDdrPeripheralClocks();  // Leave PMIC and MPU operating point unchanged.
    HAL::INTC::init();
    Board::init_user_leds();
    Board::get_uart0().init_polling();
}

extern "C" [[gnu::noinline]] void boob_timer_start() {
    HAL::TIMERS::sys_time.init();
}

extern "C" [[gnu::noinline]] void boob_led() { Board::USR0.toggle(); }

extern "C" [[gnu::noinline]] bool boob_ack_irq() {
    auto& sir = *reinterpret_cast<volatile uint32_t*>(0x48200040u);
    auto& control = *reinterpret_cast<volatile uint32_t*>(0x48200048u);
    const uint32_t id = sir;
    const bool valid = (id & 0xffffff80u) == 0;
    const bool tick = valid && id == REGS::INTC::TINT1_1MS;
    if (tick) {
        auto& timer = HAL::TIMERS::sys_time;
        timer.IRQ_clear(REGS::DMTIMER::IRQ_OVF);
        (void)timer.IRQ_get(); // Complete peripheral write before AINTC agreement.
        timer.increment();
    } else if (valid) {
        HAL::INTC::mask_interrupt(static_cast<REGS::INTC::e_INT_ID>(id));
    }
    asm volatile("dsb sy" ::: "memory");
    control = 1;
    asm volatile("dsb sy" ::: "memory");
    if (valid && !tick) boob_panic(1000 + id);
    return tick;
}

namespace {
void check_stack(const Thread& t, const void* frame) {
    const auto sp = reinterpret_cast<uintptr_t>(frame);
    if (sp < t.stack_base + 32 || sp > t.stack_base + t.stack_size - sizeof(Frame) ||
        (sp & 3u) || *reinterpret_cast<volatile uint32_t*>(t.stack_base) != guard)
        boob_panic(1);
}

void require(Status status) {
    if (!is_ok(status)) boob_panic(2);
}

[[gnu::always_inline]] inline uint32_t cycles() {
    uint32_t value;
    asm volatile("isb\n\tmrc p15, 0, %0, c9, c13, 0\n\tisb" : "=r"(value) :: "memory");
    return value;
}

void syscall(Thread& t, const Frame& frame) {
    switch (frame.r[0]) {
    case Yield:
    case probeA:
    case probeB:
        scheduler.yield();
        break;
    case Mark:
        // Synchronous sample with no ready-queue operation.
        break;
    case Sleep:
        require(deadlines.arm(t, ticks.now_us() + 1000));
        scheduler.block_current(ThreadState::BlockedSleep);
        break;
    case Exit:
        ipc.on_thread_exit(t);
        break;
    case Send:
        require(ipc.msg_send(t, connection, {payload.data(), length}));
        break;
    case Receive: {
        const auto st = ipc.msg_receive(t, channel, rx);
        if (st != Status::Ok && st != Status::Again) boob_panic(3);
        break;
    }
    case Reply:
        require(ipc.msg_reply(t, rx.rcvid, Status::Ok, {rx.payload.data(), rx.length}));
        break;
    default: boob_panic(4);
    }
}
}  // namespace

extern "C" void* boob_dispatch(Frame* frame, uint32_t fromIrq) {
    auto* old = scheduler.current();
    if (!old || (frame->cpsr & 31u) != 31u) boob_panic(5);
    check_stack(*old, frame);
    old->saved_frame = frame;
    if (fromIrq) {
        if (boob_ack_irq()) {
            boob_ticks = boob_ticks + 1;
            require(ticks.advance_by(1000));
            if (ipc.process_timeouts()) wakeStart = cycles();
        }
    } else {
        syscall(*old, *frame);
    }
    auto* next = scheduler.preempt();
    if (!next) boob_panic(6);
    if (next != old) {
        boob_switches = boob_switches + 1;
        if (fromIrq) {
            irqStart = bench_irq_entry;
            tickEnd = boob_ticks;
            boob_preemptions = boob_preemptions + 1;
        }
    }
    if (!fromIrq && (frame->r[0] == probeA || frame->r[0] == probeB)) {
        const unsigned side = bench_stress & 1u;
        if (old != &tasks[side] || next != &tasks[side ^ 1u] ||
            frame->r[0] != patterns[side][66]) boob_panic(7);
        bench_stress = bench_stress + 1;
        if (bench_stress % 100000u == 0) boob_led();
    }
    check_stack(*next, next->saved_frame);
    return next->saved_frame;
}

extern "C" void bench_check(const uint32_t* actual, const uint32_t* expected) {
    for (unsigned i = 0; i < 80; ++i) {
        if (actual[i] != expected[i]) {
            bench_bad_word = i;
            bench_expected = expected[i];
            bench_actual = actual[i];
            boob_panic(8);
        }
    }
    bench_checks = bench_checks + 1;
}

namespace {
// Single producer. No normal logging from the IRQ/SVC path or timed sections.
void line(const char* format, ...) {
    char buf[192];
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(buf, sizeof(buf) - 2, format, args);
    va_end(args);
    if (n < 0 || n >= int(sizeof(buf)) - 2) boob_panic(9);
    std::memcpy(buf + n, "\r\n", 3);
    boob_print(buf);
}

void report(const char* label, Series& series) {
    auto& data = series.data;
    std::sort(data, data + samples);
    uint64_t total = 0;
    for (auto v : data) total += v;
    const auto mean = static_cast<uint32_t>(total / samples);
    const auto ns = static_cast<uint32_t>((uint64_t(mean) * 1000000000u) / frequency);
    line("%s min=%u p50=%u avg=%u p99=%u max=%u avg_ns=%u irq_hits=%u",
         label, unsigned(data[0]), unsigned(data[(samples - 1) / 2]), unsigned(mean),
         unsigned(data[(samples * 99 + 99) / 100 - 1]), unsigned(data[samples - 1]),
         unsigned(ns), unsigned(series.interrupted));
}

void peer() {
    bench_probe(patterns[1], switches / 2);
    boob_call(Yield); // A now knows that B verified its final restored frame.
    for (unsigned i = 0; i < samples + warm; ++i) {
        const uint32_t stop = cycles();
        svc.record(i, stop - stamp, boob_ticks != tickStart);
        boob_call(Yield);
    }
    for (unsigned i = 0; i < std::size(sizes) * (samples + warm); ++i) {
        boob_call(Receive);
        if (rx.kind == ReceiveEvent::Kind::None) rx = ipc.take_receive_result(tasks[1]);
        if (rx.kind != ReceiveEvent::Kind::Message || rx.length != length) boob_panic(10);
        echoes = echoes + 1;
        boob_call(Reply);
    }
    // Same server path for the final sample: finish by waiting for a stop request.
    boob_call(Receive);
    if (rx.kind == ReceiveEvent::Kind::None) rx = ipc.take_receive_result(tasks[1]);
    if (rx.kind != ReceiveEvent::Kind::Message || rx.length != 0) boob_panic(11);
    boob_call(Reply);
}

uint32_t watermark(const void* base, uint32_t bytes) {
    auto* p = static_cast<const volatile uint8_t*>(base);
    uint32_t spare = 0;
    while (spare < bytes && p[spare] == fillByte) ++spare;
    return bytes - spare;
}

void leader() {
    bench_phase = 1;
    line("Stress begin: %u SVC transfers, IRQ enabled", unsigned(switches));
    const auto start = boob_ticks;
    bench_probe(patterns[0], switches / 2);
    boob_call(Yield); // final check by B, excluded from stress count
    const uint32_t elapsed = boob_ticks - start;
    if (bench_stress != switches || bench_checks != switches || !ipc.verify_invariants())
        boob_panic(12);
    line("STRESS PASS switches=%u checks=%u ticks=%u", unsigned(bench_stress),
         unsigned(bench_checks), unsigned(elapsed));

    bench_phase = 2;
    for (unsigned i = 0; i < samples + warm; ++i) {
        tickStart = boob_ticks;
        const auto begin = cycles();
        boob_call(Mark);
        const auto stop = cycles();
        baseline.record(i, stop - begin, boob_ticks != tickStart);
    }
    for (unsigned i = 0; i < samples + warm; ++i) {
        tickStart = boob_ticks;
        stamp = cycles();
        boob_call(Yield);
    }

    bench_phase = 3;
    for (unsigned k = 0; k < std::size(sizes); ++k) {
        length = sizes[k];
        for (unsigned i = 0; i < samples + warm; ++i) {
            for (unsigned j = 0; j < length; ++j)
                payload[j] = static_cast<uint8_t>(i + 37u * j + k);
            tickStart = boob_ticks;
            const auto begin = cycles();
            boob_call(Send);
            const auto result = ipc.take_client_result(tasks[0]);
            const auto stop = cycles();
            roundtrip[k].record(i, stop - begin, boob_ticks != tickStart);
            if (!is_ok(result.status) || result.length != length ||
                !std::equal(payload.begin(), payload.begin() + length, result.payload.begin()))
                boob_panic(13);
        }
    }
    length = 0;
    boob_call(Send);
    if (!is_ok(ipc.take_client_result(tasks[0]).status) ||
        echoes != std::size(sizes) * (samples + warm) || tasks[1].state != ThreadState::Dead)
        boob_panic(14);
    require(ipc.connect_detach(connection));
    if (!ipc.verify_invariants() || ipc.message_stats().used || ipc.channel_stats().used)
        boob_panic(15);
    line("IPC PASS echoes=%u. Starting timer preemption", unsigned(echoes));

    bench_phase = 4;
    uint32_t last = 0, lastTick = 0, gaps = 0;
    for (unsigned i = 0; i < samples + warm; ++i) {
        const auto pre = boob_preemptions;
        boob_call(Sleep);
        const auto resumed = cycles();
        if (boob_preemptions != pre + 1) boob_panic(16);
        irq.record(i, resumed - irqStart);
        wake.record(i, resumed - wakeStart);
        if (i >= warm && tickEnd - lastTick != 1) ++gaps;
        interval.record(i, irqStart - last);
        last = irqStart;
        lastTick = tickEnd;
    }
    if (!bench_work || !ipc.verify_invariants()) boob_panic(17);
    bench_phase = 5;
    line("CYCLES n=%u warmup=%u DPLL_Hz=%u", unsigned(samples), unsigned(warm),
         unsigned(frequency));
    report("svc_no_switch", baseline);
    report("svc_A_to_B", svc);
    report("irq_entry_to_task", irq);
    report("ready_to_task", wake);
    report("tick_spacing", interval);
    report("ipc_0", roundtrip[0]);
    report("ipc_8", roundtrip[1]);
    report("ipc_32", roundtrip[2]);
    report("ipc_64", roundtrip[3]);
    line("IRQ preempt=%u tick_gaps=%u work=%u", unsigned(boob_preemptions),
         unsigned(gaps), unsigned(bench_work));
    for (unsigned i = 0; i < 3; ++i) {
        check_stack(tasks[i], tasks[i].saved_frame);
        line("stack %s used~%u/%u B", tasks[i].name,
             unsigned(watermark(stacks[i] + 4, stackBytes - 4)), unsigned(stackBytes));
    }
    const auto size = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__svc_stack_end) -
                                             reinterpret_cast<uintptr_t>(__svc_stack_start));
    if (__svc_stack_start[0] != fillByte) boob_panic(19);
    line("stack SVC used~%u/%u B", unsigned(watermark(__svc_stack_start, size)), unsigned(size));
    line("BOOBOS BENCH PASS stress=%u total_switches=%u RTT_drops=%u", unsigned(bench_stress),
         unsigned(boob_switches), unsigned(bench_rtt_drops));
    bench_phase = 6;
    for (;;) asm volatile("wfi");
}

[[noreturn]] void returned() {
    boob_call(Exit);
    boob_panic(12);
}

void spawn(unsigned i, const char* name, void (*entry)(), uint8_t priority) {
    auto& t = tasks[i];
    auto* base = stacks[i];
    ::new (base) uint32_t(guard);
    auto* frame = ::new (base + stackBytes - sizeof(Frame)) Frame{};
    frame->pc = reinterpret_cast<uintptr_t>(entry);
    frame->lr = reinterpret_cast<uintptr_t>(&returned);
    frame->cpsr = 0x5fu; // SYS, A32, FIQ masked, IRQ enabled
    frame->fpexc = 1u << 30;
    t.saved_frame = frame;
    t.tid = i + 1;
    t.stack_base = reinterpret_cast<uintptr_t>(base);
    t.stack_size = stackBytes;
    t.name = name;
    require(scheduler.add_thread(t, priority));
}
}  // namespace

extern "C" int main() {
    boob_install();
    boob_board_init();
    serialReady = true;
#if BENCH_RTT
    SEGGER_RTT_Init();
    rttReady = SEGGER_RTT_SetFlagsUpBuffer(0, SEGGER_RTT_MODE_NO_BLOCK_SKIP) == 0;
    if (!rttReady) boob_panic(20);
#endif
    line("BoobOS 1C | UART0 + RTT=%u | CPU_Hz=%u", unsigned(rttReady), unsigned(frequency));
    const auto c0 = cycles();
    for (unsigned i = 0; i < 128; ++i) asm volatile("nop");
    if (!frequency || cycles() == c0) boob_panic(21);
    std::memset(stacks, fillByte, sizeof(stacks));
    const auto svcSize = reinterpret_cast<uintptr_t>(__svc_stack_end) -
                         reinterpret_cast<uintptr_t>(__svc_stack_start);
    std::memset(__svc_stack_start, fillByte, svcSize); // still on the bootstrap SYS stack
    for (unsigned side = 0; side < 2; ++side) {
        for (unsigned j = 0; j < 80; ++j)
            patterns[side][j] = (0x1357acf0u + j * 0x10204081u) ^ (side ? 0xffffffffu : 0u);
        patterns[side][64] = side ? 0x00400000u : 0x00800000u;
        patterns[side][65] = side ? 0xa0000000u : 0x50000000u;
        patterns[side][66] = side ? probeB : probeA;
    }
    spawn(0, "leader", leader, 20);
    spawn(1, "peer", peer, 20);
    spawn(2, "idle", bench_idle, 1);
    channel = ipc.channel_create(tasks[1]).value();
    connection = ipc.connect_attach(channel).value();
    if (!ipc.verify_invariants() || scheduler.start() != &tasks[0]) boob_panic(22);
    boob_timer_start();
    boob_restore(tasks[0].saved_frame);
}
