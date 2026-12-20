#pragma once
#include <stdint.h>
namespace n48dpvideo {
// Only a stationary, unpromoted second 4K DP pipe. No connector-number assumption.
inline bool eligible(bool mode2,bool foreign,bool active,bool changing,bool hdmi,
                     uint32_t w,uint32_t h,uint32_t pixel,uint32_t token){
 return mode2&&foreign&&active&&!changing&&!hdmi&&w==3840&&h==2160&&pixel==533250&&token;
}
inline bool floors(uint32_t disp,uint32_t dpp,uint32_t dcf,uint32_t mask){
 return disp>=720000&&dpp>=720000&&dcf>=750000&&mask==3;
}
inline bool advance(uint64_t old,uint64_t now,uint32_t sent,uint32_t reply){
 return old!=UINT64_MAX&&now==old+1&&sent==1&&reply==1;
}
}

namespace n48dpvideo {
// Physical OTG0 = 1080p165, OTG1 = 4K160 DSC with HUBP3.
constexpr bool dualTiming(uint32_t h0,uint32_t v0,uint64_t pixel0,
                          uint32_t h1,uint32_t v1,uint32_t live) {
 return h0==2080 && v0==1136 && pixel0==389880000ull &&
        h1==3936 && v1==2230 && live==160;
}
constexpr bool dualClock(uint32_t ref,uint32_t dto) {
 // The firmware's primary DPP runs at unity on the 750 MHz floor.
 return ref==750000 && dto==0x00ff00ffu;
}
constexpr bool dualPlan(uint32_t owners,uint32_t main,uint32_t other,uint32_t unused) {
 return owners==11 && main==10 && !other && !unused;
}
}
