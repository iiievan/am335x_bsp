#pragma once
#include <cstdint>
#include <cstring>

namespace Thermal {
enum class State { Off, Armed, Ramp, Settling, Hold, Run, Locked };
inline const char* Name(State s) {
    constexpr const char* names[]={"OFF","ARMED","RAMP","SETTLING","HOLD","RUN","LOCKED"};
    return names[unsigned(s)];
}

// Single owner: CDC task. Only DMTimer4 generates steps. A monotonic elapsed
// interval is used for each deadline so the tick wrap does not terminate RUN.
template<class IO> struct Bench {
    IO& io;
    State state=State::Off;
    unsigned requested=0, target=0;
    bool enabled=false;
    const char* event="boot";
    uint32_t since=0, last=0, progress=0, count=0, runStart=0, logAt=0;
    bool running=false;
    void stop(const char* why, bool lock=false) {
        io.halt();
        const bool disabled=io.disable();
        const bool minimum=io.write(0);
        if(disabled) enabled=false;
        if(minimum) requested=target=0;
        running=false;
        state=(lock || !disabled || !minimum || state==State::Locked)?State::Locked:State::Off;
        event=(!disabled || !minimum)?"OFF unconfirmed - remove power":why;
    }
    void poll(uint32_t now) {
        if(state==State::Off || state==State::Locked) return;
        if(!io.healthy()) return stop("interlock",true);
        if(state==State::Armed && now-since>=10000) return stop("arm timeout");
        if(enabled && !running && now-since>=20000) return stop("hold timeout");
        if(running) {
            if(!io.busy()) return stop("timer stopped",true);
            const auto n=io.done();
            if(n!=count) {count=n;progress=now;}
            if(now-progress>=250) return stop("no STEP progress",true);
            if(now-logAt>=30000) {logAt=now; event="thermal sample";}
        }
        if(state==State::Ramp && now-last>=50) {
            unsigned next=!requested?115:(requested<target?requested+5:requested-5);
            if(!io.write(next)) return stop("IREF write/readback",true);
            last=now;
            requested=next;
            if(next==target) state=State::Settling;
        }
        if(state==State::Settling && now-last>=700 && io.settled()) {
            state=running?State::Run:State::Hold;
            event="reference settled";
        }
    }
    bool command(const char* c,uint32_t now) {
        poll(now);
        if(!std::strcmp(c,"off") || !std::strcmp(c,"stop")) {stop("manual"); return true;}
        if(state==State::Locked || !io.healthy() || !io.settled()) return false;
        if(state==State::Off && !std::strcmp(c,"arm xyz")) {
            state=State::Armed; since=now; return true;
        }
        if(state==State::Armed && !std::strcmp(c,"hold")) {
            if(!io.enable()) {stop("enable failed",true);return false;}
            enabled=true; target=150; state=State::Ramp; last=since=now; return true;
        }
        if(state==State::Hold && (!std::strcmp(c,"run") || !std::strcmp(c,"slow"))) {
            if(!io.start(!std::strcmp(c,"slow") ? 100u : 800u)) {stop("start failed",true);return false;}
            state=State::Run; running=true; runStart=progress=logAt=now; count=0;return true;
        }
        if(state==State::Run || state==State::Hold) {
            if(!std::strcmp(c,"up") && requested<300) target=requested+50;
            else if(!std::strcmp(c,"down") && requested>150) target=requested-50;
            else return false;
            state=State::Ramp; last=now; return true;
        }
        return false;
    }
};
}
