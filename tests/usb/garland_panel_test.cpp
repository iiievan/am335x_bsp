#include "../../examples/usb0_cdc_console/src/GarlandStore.hpp"
#include <cassert>
using namespace Garland;

struct Memory {
    uint8_t raw[4096];
    bool wp = false;
    unsigned writes = 0;
    Memory() {
        std::memset(raw,255,sizeof raw);
        const uint8_t id[]{0xaa,0x55,0x33,0xee,'A','3','3','5','B','N','L','T'};
        std::memcpy(raw,id,12);
    }
    bool read(unsigned a,uint8_t* p,unsigned n) {
        assert(a+n <= sizeof raw);
        std::memcpy(p,raw+a,n);
        return true;
    }
    bool write(unsigned a,const uint8_t* p) {
        assert(a == 0xfc0 || a == 0xfe0);
        ++writes;
        if (!wp) std::memcpy(raw+a,p,16);
        return true;
    }
};
int main() {
    Panel p;
    Controls c;
    uint32_t t = 0xfffffe00u;
    auto hold = [&](unsigned keys,unsigned ms) {
        for (unsigned i=0;i<ms;i+=5,t+=5)
            p.apply(c.sample(keys&1,keys&2,t),t);
    };
    hold(3,2500); hold(0,50);
    hold(1,20); hold(0,60);
    assert(p.s.mode==9);
    hold(1,800); hold(0,50);
    assert(p.s.mode==8);
    hold(1,100); hold(0,50);
    assert(p.s.mode==9);
    hold(2,100); hold(0,50);
    assert(p.s.brightness==60);
    hold(2,800); hold(0,50);
    assert(p.s.brightness==65);
    hold(1,50); hold(3,100); hold(2,100); hold(0,100);
    assert(p.s.mode==8 && p.s.brightness==65);
    hold(3,100); hold(0,100);
    assert(p.s.mode==9 && p.s.last==8);
    hold(3,2200); hold(1,100); hold(0,100);
    assert(p.s==Settings{});
    Memory m;
    Store s;
    assert(s.load(m)==Settings{} && s.ready);
    Settings a{8,25,8}, b{9,75,8};
    s.flush(m,a,false); s.flush(m,a,false);
    assert(m.writes==1 && Store{}.load(m)==a);
    Slot candidate;
    candidate.encode(b,2);
    for (unsigned n=0;n<=16;++n) {
        Memory interrupted=m;
        std::memcpy(interrupted.raw+0xfe0,candidate.bytes,n);
        const auto restored=Store{}.load(interrupted);
        assert(restored==a || restored==b);
        if (n==16) assert(restored==b);
    }
    m.wp=true;
    s.flush(m,b,false); s.flush(m,b,false);
    assert(m.writes==2 && s.blocked && Store{}.load(m)==a);
    m.wp=false;
    s.flush(m,b,true);
    assert(!s.blocked && Store{}.load(m)==b);
    s.flush(m,Settings{2,99,2},false);
    m.raw[0xfc0+11]^=1;
    assert(Store{}.load(m)==b);
    m.raw[0xfc0]=0;
    Store other;
    assert(other.load(m)==b && !other.ready);
    other.flush(m,a,true);
    m.raw[0]=0;
    Store foreign;
    assert(foreign.load(m)==Settings{} && !foreign.ready && m.writes==4);
}
