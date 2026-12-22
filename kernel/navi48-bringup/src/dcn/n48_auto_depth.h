#pragma once
#include <stdint.h>
namespace n48depth {
inline bool valid(const uint8_t *e) {
    unsigned sum=0;
    for(unsigned i=0;i<128;++i) sum+=e[i];
    return !(sum&255u);
}
inline bool digital(const uint8_t *e,unsigned n) {
    if(!e || n<128 || e[0] || e[7] || e[18]!=1 || !(e[20]&128) || !valid(e)) return false;
    for(unsigned i=1;i<7;++i) if(e[i]!=255) return false;
    return true;
}
inline bool dp(const uint8_t *e,unsigned n) {
    if(!digital(e,n) || e[19]<4) return false;
    unsigned bits=(e[20]>>4)&7;
    return bits>=3 && bits<=6;
}
inline bool hdmi(const uint8_t *e,unsigned n) {
    if(!digital(e,n)) return false;
    for(unsigned j=1;j<=e[126] && (j+1)*128<=n;++j) {
        const uint8_t *b=e+j*128;
        if(b[0]!=2 || !valid(b) || b[2]<4 || b[2]>127) continue;
        for(unsigned i=4;i<b[2];) {
            unsigned tag=b[i]>>5,len=b[i++]&31;
            if(i+len>b[2]) break;
            // HDMI VSDB, IEEE OUI 000C03, DC_30 for RGB.
            if(tag==3 && len>=6 && b[i]==3 && b[i+1]==12 && !b[i+2] && (b[i+5]&16)) return true;
            i+=len;
        }
    }
    return false;
}
// What macOS is told about the second display's plane (10 = its scaler entries list ARGB2101010 too): a live link decides anew, a link that is down
// (sleep, a pulled cable) keeps the last answer, so a question asked meanwhile does not take the 10-bit desktop away.
constexpr bool advertise(bool allowed,bool live,bool tenNow,bool before) { return allowed && (live ? tenNow : before); }
constexpr bool fits(uint32_t pix,uint32_t link) { return pix && link && uint64_t(pix)*30<=uint64_t(link)*32; }
constexpr bool plane32(uint32_t fmt) { return fmt==8u || fmt==10u; }   // HUBP SURFACE_PIXEL_FORMAT: ARGB8888 / ARGB2101010, 4 bytes per pixel both
constexpr uint32_t tmds(uint32_t pix) { return (pix*5u+3u)/4u; }
constexpr bool hdmiFits(uint32_t pix,uint32_t max,bool scdc) {
    return pix && pix<=480000 && tmds(pix)<=max && (tmds(pix)<=340000 || scdc);
}
}
