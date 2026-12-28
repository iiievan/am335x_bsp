#pragma once
#include <cstdint>
#include <cstring>
namespace X8 {
// Service from the console task, no waits in the ramp or pulse sequence.
// IO owns GPIO, timer and buses. All times use unsigned elapsed milliseconds.
enum class State { Idle, Armed, ProbeStart, Forward, Reverse, Ramp, Settle, Ready, Moving, Locked };
inline const char* Name(State s) {
    constexpr const char* names[]={"OFF","ARMED","PROBE","FWD","REV","RAMP","SETTLE","READY","MOVE","LOCKED"};
    return names[unsigned(s)];
}
template<bool Motor, class IO> struct Bench {
    IO& io;
    State state=State::Idle;
    uint32_t start=0,last=0;
    unsigned requested=0, target=0;
    bool enabled=false;
    const char* event="boot";
    void stop(const char* why,bool lock=false) {
        io.halt();
        const bool disabled=io.disable();
        const bool zero=io.write(0);
        if(disabled) enabled=false;
        if(zero) requested=target=0;
        state=(lock || !disabled || !zero || state==State::Locked)?State::Locked:State::Idle;
        event=(!disabled || !zero)?"OFF failed, cut power":why;
    }
    void poll(uint32_t now) {
        if(state==State::Idle || state==State::Locked) return;
        if(!io.healthy()) return stop("interlock",true);
        if(now-start >= (state==State::Armed?10000u:Motor?20000u:30000u))
            return stop("timeout");
        switch(state) {
        case State::ProbeStart:
            if(now-last>=100) {
                if(!io.move(32,100)) return stop("timer",true);
                state=State::Forward;
            }
            break;
        case State::Forward:
            if(!io.busy()) {
                if(io.done()!=32 || !io.move(-32,100)) return stop("probe failed",true);
                state=State::Reverse;
            }
            break;
        case State::Reverse:
            if(!io.busy()) {
                if(io.done()!=32) return stop("probe failed",true);
                return stop("probe 32+32 complete");
            }
            break;
        case State::Ramp:
            if(now-last>=50) {
                const unsigned next=requested?requested+5:115;
                if(!io.write(next)) return stop("I2C",true);
                requested=next;
                last=now;
                if(next==target) state=State::Settle;
            }
            break;
        case State::Settle:
            if(now-last>=700 && io.settled()) {state=State::Ready; event="settled";}
            break;
        case State::Moving:
            if(!io.busy()) {
                if(io.done()!=expected) return stop("pulse count",true);
                state=State::Ready; event="move complete";
            }
            break;
        default: break;
        }
        if((state==State::Forward || state==State::Reverse || state==State::Moving)
           && now-last>limit) stop("timer timeout",true);
    }
    unsigned expected=0,limit=1200;
    bool command(const char* c,uint32_t now) {
        poll(now);
        if(!std::strcmp(c,"off") || !std::strcmp(c,"stop")) {stop("manual");return true;}
        if(state==State::Locked || !io.healthy() || !io.settled()) return false;
        if constexpr(!Motor) {
            if(state!=State::Idle) return false;
            if(!std::strcmp(c,"probe")) {
                if(!io.enable()) {stop("SPI",true);return false;}
                enabled=true; state=State::ProbeStart; start=last=now; limit=1200;
                return true;
            }
            unsigned ma=!std::strcmp(c,"ref 150")?150:!std::strcmp(c,"ref 200")?200:
                        !std::strcmp(c,"ref 250")?250:!std::strcmp(c,"ref 300")?300:0;
            if(!ma) return false;
            target=ma; start=last=now; state=State::Ramp;
            return true;
        } else {
            if(state==State::Idle && !std::strcmp(c,"arm x8")) {
                state=State::Armed;start=now;
                return true;
            }
            if(state==State::Armed && !std::strcmp(c,"hold")) {
                if(!io.enable()) {stop("SPI",true);return false;}
                enabled=true; start=last=now; target=150; state=State::Ramp;
                return true;
            }
            if(state!=State::Ready || !enabled || now-start>=18000) return false;
            if(!std::strcmp(c,"up") && requested<300) {
                target=requested+50;last=now;state=State::Ramp;
                return true;
            }
            const int steps=!std::strcmp(c,"fwd")?32:!std::strcmp(c,"rev")?-32:
                            !std::strcmp(c,"turn")?3200:0;
            if(!steps || (steps==3200 && now-start>=14000)) return false;
            if(!io.move(steps,steps==3200?800:100)) {stop("timer",true);return false;}
            expected=unsigned(steps<0?-steps:steps);
            last=now;limit=steps==3200?5000:1000;state=State::Moving;
            return true;
        }
    }
};
}
