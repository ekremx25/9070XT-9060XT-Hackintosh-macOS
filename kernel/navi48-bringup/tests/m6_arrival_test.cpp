#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "../src/amd/m6_order.h"
#include "../src/dcn/navi48_disp2.h"
int main() {
    using namespace n48order;
    assert(!eligible(false,0x7550,0x1849,0x5407,true));
    assert(!eligible(false,0x7590,0x1849,0x5407,true));
    assert(!eligible(true,0x7590,0,0,false));
    assert(eligible(true,0x7590,0x1849,0x5407,false));
    uint32_t normal[]={0,1,2}, swapped[]={0,2,1}, invalid[]={0,1,1};
    assert(!reversed(0,3,normal) && !reversed(1,3,normal) && !reversed(2,2,normal));
    assert(reversed(2,3,normal) && !reversed(2,3,swapped) && !reversed(2,3,invalid));
    assert(route(true,0)==0 && route(true,1)==2 && route(true,2)==1 && route(true,99)==99 && route(false,1)==1);
    assert(mode(0)==kPipes && mode(1)==kFixed && mode(2)==kCross && mode(~0u)==kPipes);
    assert(valid(normal,3) && valid(swapped,3) && !valid(invalid,3) && !valid(normal,2));
    for (const uint32_t *pipes : {normal, swapped}) {
        uint32_t list[]={0,2,1};
        assert(follow(kPipes,pipes,3,list,3));
        for (int i=0;i<3;++i) assert(list[i]==pipes[i]);
        uint32_t fixed[]={0,2,1};
        assert(!follow(kFixed,pipes,3,fixed,3) && !follow(kCross,pipes,3,fixed,3) && !follow(kPipes,pipes,3,fixed,2) && !follow(kPipes,pipes,0,fixed,3));
        // exchanged pipes over the fixed list: display at list position p presents on pipe p, which must scan out that display
        for (int p=0;p<3;++p) assert(route(crossed(kCross,pipes,3),pipes[p])==fixed[p]);
    }
    uint32_t bad3[]={0,2,1};
    assert(!follow(kPipes,invalid,3,bad3,3) && bad3[1]==2 && !crossed(kCross,invalid,3) && !crossed(kPipes,normal,3) && !crossed(kFixed,normal,3));
    n48d2_step steps[N48D2_MAX_STEPS]; uint32_t bad=0;
    assert(n48d2_inst_get(2)==&n48d2_insts[1]);
    n48d2_monb_on_c=1;
    assert(n48d2_inst_get(2)==&n48d2_insts[2]);
    unsigned n=n48d2_build_connect2c(steps);
    assert(n && n<=N48D2_MAX_STEPS && n48d2_guard_list_i(2,steps,n,&bad)==N48D2_OK);
    n=n48d2_build_off2c(steps);
    assert(n && n<=N48D2_MAX_STEPS && n48d2_guard_list_i(2,steps,n,&bad)==N48D2_OK);
    puts("m6 arrival and HDMI-C tests passed");
}
