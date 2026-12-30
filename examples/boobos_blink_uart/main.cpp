#include <algorithm>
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
volatile uint32_t boob_ticks{}, boob_switches{}, boob_preemptions{}, boob_work{};
}

namespace {
// SYS SP can be only word-aligned at the exact instruction interrupted by IRQ.
struct Frame {
    uint32_t d[64], fpscr, fpexc, r[13], lr, pc, cpsr;
};
static_assert(sizeof(Frame) == 328 && offsetof(Frame, r) == 264 &&
              offsetof(Frame, pc) == 320 && alignof(Frame) == 4);

enum Call : uint32_t { Yield, Sleep, Exit, Receive, Send, Reply };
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
constexpr std::array<uint8_t, 4> ping{'P','I','N','G'}, pong{'P','O','N','G'};
volatile uint32_t stage = 0;
volatile bool serialReady = false;
}

extern "C" [[gnu::noinline]] void boob_print(const char* s) {
    Board::get_uart0().put_string(s);
}

extern "C" [[gnu::noinline, noreturn]] void boob_panic(uint32_t reason) {
    asm volatile("cpsid if" ::: "memory");
    boob_fault[0] = 0x100u + reason;
    if (serialReady) boob_print("BoobOS FAIL - inspect boob_fault\r\n");
    for (;;) asm volatile("wfi");
}

// Route newlib and Result<T> contract failures to the board fault record.
extern "C" void abort() noexcept {
    boob_panic(18);
}

extern "C" [[gnu::noinline]] void boob_board_init() {
    init_memory();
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

void syscall(Thread& t, const Frame& f) {
    switch (f.r[0]) {
    case Yield:
        scheduler.yield();
        break;
    case Sleep:
        require(deadlines.arm(t, ticks.now_us() + uint64_t(f.r[1]) * 1000));
        scheduler.block_current(ThreadState::BlockedSleep);
        break;
    case Exit:
        ipc.on_thread_exit(t);
        break;
    case Receive:
        // The client is still runnable behind us at the same FIFO priority.
        if (ipc.msg_receive(t, channel, rx) != Status::Again) boob_panic(3);
        break;
    case Send:
        require(ipc.msg_send(t, connection, ping, ticks.now_us() + 1000000));
        break;
    case Reply:
        require(ipc.msg_reply(t, rx.rcvid, Status::Ok, pong));
        break;
    default: boob_panic(4);
    }
}
}  // namespace

// Called with IRQ masked on the SVC stack. Never print from a normal exception.
extern "C" void* boob_dispatch(Frame* frame, uint32_t irq) {
    Thread* old = scheduler.current();
    if (!old || (frame->cpsr & 0x1fu) != 0x1fu) boob_panic(5);
    check_stack(*old, frame);
    old->saved_frame = frame;
    if (irq) {
        if (boob_ack_irq()) {
            boob_ticks = boob_ticks + 1;
            require(ticks.advance_by(1000));
            ipc.process_timeouts();
        }
    } else {
        syscall(*old, *frame);
    }
    Thread* next = scheduler.preempt();
    if (!next) boob_panic(6);
    if (old != next) {
        boob_switches = boob_switches + 1;
        if (irq) boob_preemptions = boob_preemptions + 1;
    }
    check_stack(*next, next->saved_frame);
    return next->saved_frame;
}

namespace {
void number(uint32_t n) {
    char text[11]{};
    char* end = text + 10;
    do {
        *--end = static_cast<char>('0' + n % 10u);
        n /= 10u;
    } while (n);
    boob_print(end);
}

void server_task() {
    boob_print("SYS server -> yield\r\n");
    stage = 1;
    boob_call(Yield);
    if (stage != 2) boob_panic(7);
    boob_call(Receive);
    rx = ipc.take_receive_result(tasks[0]);
    if (rx.kind != ReceiveEvent::Kind::Message || rx.length != ping.size() ||
        !std::equal(ping.begin(), ping.end(), rx.payload.begin())) boob_panic(8);
    boob_call(Reply);
    boob_print("SVC FIFO PASS, server received PING\r\n");
    for (;;) {
        const uint32_t previous = boob_work;
        const uint32_t before = boob_preemptions;
        boob_call(Sleep, 500);
        if (stage != 3 || boob_work == previous || before == boob_preemptions ||
            tasks[1].state != ThreadState::Dead) boob_panic(9);
        // Deliberately overwrite the worker sentinels in this thread.
        asm volatile("veor d0, d0, d0\n\tveor d31, d31, d31" ::: "d0", "d31");
        boob_led();
        boob_print("IRQ PASS tick="); number(boob_ticks);
        boob_print(" switches="); number(boob_switches);
        boob_print(" preempt="); number(boob_preemptions);
        boob_print(" work="); number(boob_work);
        boob_print("\r\n");
    }
}

void client_task() {
    if (stage != 1) boob_panic(10);
    stage = 2;
    boob_call(Yield);
    boob_call(Send);
    const auto result = ipc.take_client_result(tasks[1]);
    if (!is_ok(result.status) || result.length != pong.size() ||
        !std::equal(pong.begin(), pong.end(), result.payload.begin())) boob_panic(11);
    boob_print("IPC PING/PONG PASS, client returning\r\n");
    stage = 3;
}

// No SVC, no cooperative yield. IRQ must preempt this loop for the LED to toggle.
extern "C" void boob_worker();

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
    boob_print("\r\nBoobOS BBB Cortex-A8 | SYS SVC IRQ | DMTimer1ms\r\n");
    spawn(0, "server", server_task, 20);
    spawn(1, "client", client_task, 20);
    spawn(2, "worker", boob_worker, 1);
    auto ch = ipc.channel_create(tasks[0]);
    if (!ch) boob_panic(13);
    channel = ch.value();
    auto co = ipc.connect_attach(channel);
    if (!co) boob_panic(14);
    connection = co.value();
    if (!ipc.verify_invariants()) boob_panic(15);
    Thread* first = scheduler.start();
    if (first != &tasks[0]) boob_panic(16);
    boob_timer_start();
    boob_restore(first->saved_frame);
}
