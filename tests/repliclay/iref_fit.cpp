#include "../../examples/repliclay_stepper_test/iref_cal/Linear.hpp"
#include <initializer_list>
#include <cassert>
using namespace IrefCal;
int main() {
    unsigned x=0;
    assert(Decimal("150.0",1500,x) && x==150000);
    assert(Decimal("917,601",1500,x) && x==917601);
    for(auto p: {"", "-3","2e3","1500.001","1.","19.1234","325mV","99999999999999"})
        assert(!Decimal(p,1500,x));
    Series v[5]{};
    const int y[]={150000,198200,246300,274000,342300,399300,534200,917600};
    const int err[]={0,225,350,314,400,430,400,0};
    for(unsigned i=0;i<count;i++) v[0].put(points[i],y[i]);
    assert(v[0].ready() && v[0].span()==767600);
    for(unsigned i=0;i<count;i++) assert(y[i]-v[0].predict(points[i])==err[i]);
    for(unsigned i=1;i<5;i++) {
        assert(!v[i].mask);
        v[i].put(0,150000);
        v[i].put(1024,149000);
        assert(!v[i].ready());
        v[i].put(1024,900000);
        assert(v[i].ready() && v[i].predict(512)==525000);
        v[i]={};
        assert(!v[i].mask && v[i].temp_mc==-1);
    }
}
