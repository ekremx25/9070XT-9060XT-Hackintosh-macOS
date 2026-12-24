// Generated DML prerequisites; NOT an earned firmware policy.
#pragma once
#include <stdint.h>
namespace n48thermalmodel {
constexpr uint32_t Channels=16u;
constexpr uint32_t SocMinMHz=417u;
constexpr uint32_t SocMaxMHz=1476u;
constexpr uint32_t UclkMinMHz=1258u;
constexpr uint32_t UclkMaxMHz=1258u;
constexpr uint32_t FclkMinMHz=313u;
constexpr uint32_t FclkMaxMHz=2400u;
constexpr uint32_t DcfMinMHz=238u;
constexpr uint32_t DcfMaxMHz=1800u;

// 0.1.201: the memory clock the displays are held on. The program above is calculated for 1258 MHz; more bandwidth only adds margin, so a start whose
// OverDrive upload raised the highest memory level (n48_tune_pure.h, NVRAM navi48-tune, fourth part) holds THAT level. The rule stays what it was: one
// level, asked for once before any high refresh rate, acknowledged, and then exactly that one everywhere.
//   mhz     what the floor request must have been: the last entry of the firmware's own level table of this start
//   raised  the uploaded UclkFmax, 0 = stock
struct UclkHold { uint32_t mhz=UclkMinMHz,raised=0; };
// One object for the whole driver, defined in smu_v14_0.cpp. NOT an inline variable: -fapple-kext gives every object file its own private copy of
// those, and the uploader and the display's checks (other files) would then each believe something else.
#ifdef KERNEL
extern UclkHold gUclkHold;
#else
inline UclkHold gUclkHold;      // host tests: one program, one copy
#endif
constexpr uint32_t UclkRaisedToleranceMHz=6u;      // the memory PLL's steps: a 1325 MHz request runs at 1324
inline void uclkStock(){gUclkHold=UclkHold{};}
inline void uclkRaise(uint32_t fmax){gUclkHold=UclkHold{};if(fmax>UclkMaxMHz+1u)gUclkHold.raised=fmax;}
inline bool uclkRaised(){return gUclkHold.raised!=0u;}
// The level table read after the upload: its last entry is the floor of this start when it lies between stock and the raised level.
inline void uclkTableTop(uint32_t mhz){if(gUclkHold.raised&&mhz>UclkMinMHz&&mhz<=gUclkHold.raised+1u)gUclkHold.mhz=mhz;}
inline bool uclkFloor(uint32_t mhz){return mhz==gUclkHold.mhz;}
// The measured clock. Raised: it must really BE at the raised level. At the stock level with a higher one allowed the firmware could still want to
// switch under load, which it never can once a display runs fast; such a start gets no high refresh rate.
inline bool uclkMeasured(uint32_t mhz){
    if(!gUclkHold.raised)return mhz>=UclkMinMHz&&mhz<=UclkMaxMHz+1u;
    return mhz+UclkRaisedToleranceMHz>=gUclkHold.raised&&mhz<=gUclkHold.raised+1u;
}
} // namespace n48thermalmodel
