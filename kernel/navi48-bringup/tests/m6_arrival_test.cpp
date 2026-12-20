#include <cassert>
#include <cstdio>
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
