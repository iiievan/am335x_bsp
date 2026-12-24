#pragma once
#include "CalPoints.hpp"
namespace IrefCal {
// Fixed decimal, dot or comma, up to three fractional digits.
inline bool Decimal(const char* p, unsigned limit, unsigned& result) noexcept {
    if (*p < '0' || *p > '9') return false;
    unsigned n=0;
    while (*p >= '0' && *p <= '9') {
        n=n*10u+unsigned(*p++-'0');
        if(n>limit) return false;
    }
    n*=1000u;
    if (*p=='.' || *p==',') {
        ++p;
        if(!*p) return false;
        unsigned scale=100;
        while (*p) {
            if (!scale || *p<'0' || *p>'9') return false;
            n+=scale*unsigned(*p++-'0');
            scale/=10;
        }
    }
    if (*p || n>limit*1000u) return false;
    result=n;
    return true;
}
constexpr unsigned count = sizeof(points)/sizeof(points[0]);
static_assert(points[0]==0 && points[count-1]==1024);
struct Series {
    int uv[count]{};
    unsigned mask=0;
    int temp_mc=-1;
    bool has(unsigned i) const {return (mask & (1u<<i))!=0;}
    void put(unsigned n,int value) {
        for(unsigned i=0;i<count;i++) if(points[i]==n) {
            uv[i]=value;
            mask|=1u<<i;
            return;
        }
    }
    int span() const {return uv[count-1]-uv[0];}
    bool ready() const {return has(0) && has(count-1) && span()>0;}
    int predict(unsigned n) const {
        return uv[0]+(span()*int(n)+512)/1024;
    }
};
}
