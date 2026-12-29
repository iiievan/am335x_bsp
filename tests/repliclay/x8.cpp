#include "../../src/hal/boards/repliclay_iref.hpp"
#include "../../examples/repliclay_stepper_test/src/Bench.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace HAL::BOARD::REPLICLAY::Iref;
using X8::State;
struct Mock {
    bool on=false, valid=true, running=false, i2c=true, spi=true, stable=true;
    unsigned count=0,ma=0;
    std::vector<int> moves;
    bool enable(){return on=spi;}
    bool disable(){on=false;return spi;}
    bool settled(){return stable;}
    bool healthy(){return valid;}
    bool move(int n,unsigned hz){
        assert(on && !running && (hz==100 || hz==800));
        moves.push_back(n);running=true;count=unsigned(n<0?-n:n);return true;
    }
    bool busy(){return running;}
    unsigned done(){return count;}
    void halt(){running=false;}
    bool write(unsigned m){ assert(m<=300);ma=m;return i2c;}
};
int main(){
    uint16_t n=0;
    assert(!Ticks(5,100,n));
    for(unsigned a=0;a<5;a++){
        assert(!Ticks(a,100,n) && !Ticks(a,1000,n));
        assert(Ticks(a,0,n) && n==0);
        for(unsigned m=115;m<=300;m++){
            assert(Ticks(a,m,n) && n<=1024);
            auto uv=Voltage(a,n);
            assert(uv<=m*1325.825+1 && uv>m*1325.825-752);
            if(m%50==0) std::printf("%u %u %u %u\n",a,m,n,uv);
        }
    }
    Mock p;
    X8::Bench<false,Mock> logic{p};
    assert(!logic.command("hold",0) && !logic.command("arm x8",0));
    assert(logic.command("probe",0) && p.on);
    logic.poll(99);assert(!p.running);
    logic.poll(100);assert(p.moves[0]==32);
    p.running=false;logic.poll(420);assert(p.moves[1]==-32);
    p.running=false;logic.poll(740);assert(!p.on && logic.state==State::Idle);
    assert(logic.command("ref 300",800));
    for(unsigned t=800;t<3500;t+=5){logic.poll(t);assert(!p.on);}
    assert(p.ma==300 && logic.state==State::Ready);
    logic.poll(30800);assert(!p.ma);
    Mock h;
    X8::Bench<true,Mock> b{h};
    assert(!b.command("hold",0) && !b.command("probe",0) && !b.command("ref 300",0));
    assert(b.command("arm x8",0));b.poll(10000);assert(!b.command("hold",10001));
    h.stable=false;assert(!b.command("arm x8",11000));h.stable=true;
    assert(b.command("arm x8",11000) && b.command("hold",11100));
    assert(!b.command("fwd",11200));
    b.poll(11250);assert(h.ma==120);
    for(unsigned t=11300;t<=12400;t+=50)b.poll(t);
    assert(h.ma==150 && b.command("fwd",12400));
    h.running=false;b.poll(12720);assert(b.state==State::Ready);
    for(unsigned t=13000;t<17500;t+=1500){
        assert(b.command("up",t));
        for(unsigned dt=50;dt<=1400;dt+=50)b.poll(t+dt);
    }
    assert(h.ma==300 && !b.command("up",17500));
    assert(b.command("turn",17500));h.valid=false;b.poll(17505);
    assert(!h.on && !h.running && !h.ma && b.state==State::Locked);
    h.valid=true;assert(!b.command("arm x8",18000));
    for(int fail=0;fail<5;fail++){
        Mock m;
        X8::Bench<true,Mock> a{m};
        unsigned t=0xffffff00u;
        assert(a.command("arm x8",t));
        if(fail==0)m.spi=false;
        a.command("hold",t+10);
        if(fail==1)m.i2c=false;
        for(unsigned j=60;j<=1210;j+=50)a.poll(t+j);
        if(fail==2){assert(a.command("rev",t+1300));a.poll(t+2500);}
        if(fail==3)a.poll(t+20010);
        if(fail==4)a.command("off",t+1400);
        assert(!m.on && !m.running && a.state==(fail<3?State::Locked:State::Idle));
    }
    puts("PASS");
}
