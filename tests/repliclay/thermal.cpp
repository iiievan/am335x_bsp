#include "Thermal.hpp"
#include "hal/boards/repliclay_iref.hpp"
#include <cassert>
#include <cstdio>
using Thermal::State;
struct Mock {
    bool good=true,spi=true,i2c=true,active=false;
    unsigned rate=0,n=0,current=0;
    bool healthy() const {return good;}
    bool settled() const {return true;}
    bool enable(){active=spi;return active;}
    bool disable(){active=false;return spi;}
    bool write(unsigned ma){
        assert(!ma || (active && ma>=115 && ma<=300));
        for(unsigned a=0;a<3;a++) {
            uint16_t ticks;
            assert(HAL::BOARD::REPLICLAY::Iref::Ticks(a,ma,ticks));
        }
        current=ma;return i2c;
    }
    bool start(unsigned hz){assert(current==150 && active);rate=hz;return true;}
    void halt(){rate=0;}
    bool busy()const{return rate!=0;}
    unsigned done()const{return n;}
};
int main(){
    for(int mode=0;mode<9;mode++){
        Mock io;
        Thermal::Bench<Mock> b{io};
        uint32_t t=0xfffff000;
        assert(!b.command("run",t) && !b.command("hold",t) && !b.command("arm x8",t));
        assert(b.command("arm xyz",t) && !io.active);
        if(mode==0){b.poll(t+10000);assert(b.state==State::Off);continue;}
        if(mode==1){io.spi=false;assert(!b.command("hold",t));assert(b.state==State::Locked);continue;}
        assert(b.command("hold",t));
        if(mode==2){io.i2c=false;b.poll(t+50);assert(!io.active && b.state==State::Locked);continue;}
        assert(!b.command("run",t+10));
        for(unsigned j=0;j<22;j++)b.poll(t+=50);
        assert(b.state==State::Hold && io.current==150);
        if(mode==3){b.poll(t+20000);assert(!io.active && b.state==State::Off);continue;}
        assert(b.command(mode==4?"slow":"run",t));
        assert(io.rate==(mode==4?100:800));
        if(mode==4){b.poll(t+250);assert(!io.active && b.state==State::Locked);continue;}
        for(unsigned j=0;j<18000;j++){io.n+=80;b.poll(t+=100);}
        assert(b.running && b.state==State::Run && io.active && io.rate==800);
        for(unsigned j=0;j<6;j++){
            assert(b.command(j<3?"up":"down",t));
            assert(!b.command("up",t));
            for(unsigned k=0;k<24;k++){io.n+=40;b.poll(t+=50);}
            assert(b.state==State::Run && io.rate==800);
            if(j==2)assert(!b.command("up",t) && io.current==300);
        }
        assert(io.current==150 && !b.command("down",t));
        if(mode==5) {io.good=false;b.poll(t+5);}
        if(mode==6) b.stop("!",true);
        if(mode==7) {io.rate=0;b.poll(t+5);}
        if(mode==8) assert(b.command("off",t));
        assert(!io.rate && !io.active && !io.current && !b.running);
        assert(b.state==(mode==8?State::Off:State::Locked));
    }
    puts("XYZ thermal PASS (mock 30 min, wrap, ramp, fault, link/power, timer, manual stop)");
}
