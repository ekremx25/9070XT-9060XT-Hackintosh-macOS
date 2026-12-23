#pragma once
#include <stdint.h>
namespace n48dpvideo {
// Only a stationary, unpromoted second 4K DP pipe. No connector-number assumption.
inline bool eligible(bool mode2,bool foreign,bool active,bool changing,bool hdmi,
                     uint32_t w,uint32_t h,uint32_t pixel,uint32_t token){
 return mode2&&foreign&&active&&!changing&&!hdmi&&w==3840&&h==2160&&pixel==533250&&token;
}
// 0.1.191: a foreign DisplayPort main display that is ALONE. Its clock floor (navi48-foreign-clk, for its own refresh rates) keeps the DP memory policy for the
// whole boot, so without the lease every power-up of the video engine was refused (owner-unavailable): no hardware video on such a machine at any rate. The same
// lease, receipts and checks as beside a second 4K display, with one lit pipe. RX 9070 family only: on the RX 9060 XT a short vertical blank needs the p-state
// step (vcnrtPstateBegin), which the lease does not take.
inline bool eligibleAlone(bool mode2,bool foreign,bool navi48,bool second,bool changing,bool hdmi,uint32_t lit,uint32_t token){
 return mode2&&foreign&&navi48&&!second&&!changing&&!hdmi&&lit==1u&&token;
}
// The highest pixel clock of a foreign main display with the video engine, in Hz: 533.25 MHz (4K at 60 Hz, run on several monitors), and 610 MHz for a display that is
// ALONE (0.1.192; 2560x1440 at 144 Hz is 604.25 MHz). Alone, the display's floors are the same at 60 and at 144 Hz - DISPCLK and DPPCLK 720 MHz or more, DCFCLK 750, the
// memory clock held at its maximum, so no p-state change waits for the short vertical blank - and floors() reads them before every power-up; one pipe takes one pixel
// per clock, which leaves 16 % at 604 MHz. Boot-arg navi48-vcnpix=<MHz>: 1..533 = the old limit, 534..620 = that limit.
constexpr uint64_t kProvenPixHz=533250000ull,kAlonePixHz=610000000ull;
constexpr uint64_t maxPixHz(bool alone,uint32_t askedMhz){
 return !alone?kProvenPixHz:askedMhz==0u||askedMhz>620u?kAlonePixHz:askedMhz>533u?uint64_t(askedMhz)*1000000ull:kProvenPixHz;
}
inline bool floors(uint32_t disp,uint32_t dpp,uint32_t dcf,uint32_t mask,uint32_t pipes=3u){
 return disp>=720000&&dpp>=720000&&dcf>=750000&&(pipes==3u||pipes==1u)&&mask==pipes;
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
