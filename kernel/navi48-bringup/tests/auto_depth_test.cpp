#include "../src/dcn/n48_auto_depth.h"
#include <cassert>
static void seal(uint8_t *b) {
    unsigned sum=0;for(int i=0;i<127;i++)sum+=b[i];b[127]=(uint8_t)(0u-sum);
}
int main(){
    uint8_t ed[256]={};for(unsigned i=1;i<7;i++)ed[i]=255;
    ed[18]=1;ed[19]=4;ed[20]=0xb5;ed[126]=1;seal(ed);
    assert(n48depth::dp(ed,256));assert(!n48depth::hdmi(ed,256));
    ed[20]=0xa5;seal(ed);assert(!n48depth::dp(ed,256));
    uint8_t *b=ed+128;b[0]=2;b[1]=3;b[2]=11;b[4]=0x66;b[5]=3;b[6]=12;b[10]=16;seal(b);
    assert(n48depth::hdmi(ed,256));assert(!n48depth::hdmi(ed,255));
    b[10]=0;seal(b);assert(!n48depth::hdmi(ed,256));
    b[10]=16;b[2]=10;seal(b);assert(!n48depth::hdmi(ed,256));
    static_assert(n48depth::advertise(true,true,true,false) && !n48depth::advertise(true,true,false,true));      // a live link decides
    static_assert(n48depth::advertise(true,false,false,true) && !n48depth::advertise(true,false,true,false));    // a link that is down keeps the last answer
    static_assert(!n48depth::advertise(false,true,true,true));                                                    // rdna4-10bit=0
    static_assert(n48depth::plane32(8) && n48depth::plane32(10) && !n48depth::plane32(0) && !n48depth::plane32(26));
    assert(n48depth::fits(389880,540000));                                                                        // 1080p 165 Hz on HBR2 x4
    assert(n48depth::fits(576000,540000));assert(!n48depth::fits(576001,540000));
    assert(n48depth::hdmiFits(389880,600000,true));assert(!n48depth::hdmiFits(389880,600000,false));
    assert(!n48depth::hdmiFits(594000,600000,true));assert(!n48depth::hdmiFits(389880,450000,true));
}
