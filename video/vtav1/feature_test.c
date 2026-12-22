// Compile only as a standalone test with the simulated Navi48 transport.
#define VTTileDecoderSessionEmitDecodedTile testEmit
#define VTTileDecoderSessionSetTileDecodeRequirements testRequirements
#include "Navi48AV1Decoder.c"
#include "av1_fake_kernel.h"
#include <assert.h>
#include <stdio.h>
static int emits;
OSStatus testEmit(VTTileDecoderSession s,VTTileDecoderFrame f,OSStatus e,VTDecodeInfoFlags flags,CVImageBufferRef dst){emits++;return e;}
OSStatus testRequirements(VTTileDecoderSession s,CFDictionaryRef d,CFDictionaryRef opts){assert(d);return 0;}
static void check(const char *filename,bool ten,bool full){
    FILE *f=fopen(filename,"rb");assert(f);
    unsigned char header[44];assert(fread(header,1,44,f)==44);
    uint32_t n;memcpy(&n,header+32,4);assert(n && n<1000000);
    /* metadata OBU, T.35 type, seven payload bytes, trailing bits and zero. */
    const uint8_t md[]={0x2a,10,4,0xb5,0,0x3c,0,1,4,1,0x80,0};
    uint8_t *bytes=malloc(n+sizeof md);memcpy(bytes,md,sizeof md);
    assert(fread(bytes+sizeof md,1,n,f)==n);fclose(f);
    struct fake *k=fake_new();struct n48_io io=fake_io(k);N48AV1_TestTransport(&io);
    VTVideoDecoderRef dec=NULL;
    assert(!N48AV1_VTDecoder_CreateInstance(kCMVideoCodecType_AV1,NULL,&dec));
    uint8_t cfg[]={0x81,8,ten?76:12,0};
    CFDataRef av=CFDataCreate(NULL,cfg,4);
    const void *ak[]={CFSTR("av1C")},*avals[]={av};
    CFDictionaryRef atoms=CFDictionaryCreate(NULL,ak,avals,1,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    const void *ek[]={kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms,kCMFormatDescriptionExtension_FullRangeVideo},*ev[]={atoms,full?kCFBooleanTrue:kCFBooleanFalse};
    CFDictionaryRef ext=CFDictionaryCreate(NULL,ek,ev,2,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    CMVideoFormatDescriptionRef fmt=NULL;
    assert(!CMVideoFormatDescriptionCreate(NULL,kCMVideoCodecType_AV1,320,192,ext,&fmt));
    assert(!dec_start_tile_session(dec,(VTTileDecoderSession)1,fmt));
    State *s=state_of(dec);
    CVPixelBufferRef dst=NULL;
    assert(!CVPixelBufferCreate(NULL,322,194,ten?(full?'xf20':'x420'):(full?'420f':'420v'),NULL,&dst));
    for(int i=0;i<4;i++){
        size_t len=n+(i==1?0:sizeof md);
        CMBlockBufferRef bb=NULL;CMSampleBufferRef sb=NULL;
        assert(!CMBlockBufferCreateWithMemoryBlock(NULL,bytes+(i==1?sizeof md:0),len,kCFAllocatorNull,NULL,0,len,0,&bb));
        assert(!CMSampleBufferCreateReady(NULL,bb,fmt,1,0,NULL,1,&len,&sb));
        if(i==2)assert(!base_set_property(VTVideoDecoderGetCMBaseObject(dec),kVTDecompressionPropertyKey_PropagatePerFrameHDRDisplayMetadata,kCFBooleanFalse));
        if(i<3){
            CVPixelBufferRef pic=NULL;
            OSStatus err=decode_av1_sample(s,NULL,sb,&pic);
            if(err)fprintf(stderr,"frame %d status %d\n",i,err);
            assert(!err && pic);
            CFDataRef data=CVBufferCopyAttachment(pic,CFSTR("HDR10PlusData"),NULL);
            if(i==0){assert(data && CFDataGetLength(data)==7 && !memcmp(CFDataGetBytePtr(data),md+3,7));CFRelease(data);}
            else assert(!data);
            assert(tile_copy(pic,dst,1,2)==kVTParameterErr);
            assert(tile_copy(pic,dst,322,0)==kVTParameterErr);
            assert(!tile_copy(pic,dst,4,4));
            CVPixelBufferRelease(pic);
        }else{
            int before=emits;
            assert(!dec_decode_tile(dec,NULL,sb,0,0,dst,(2ULL<<32)|2,0,NULL));
            assert(dec_decode_tile(dec,NULL,NULL,0,0,dst,0,0,NULL)==kVTParameterErr);
            assert(emits==before+2);
        }
        CFRelease(sb);CFRelease(bb);
    }
    CFRelease(dst);CFRelease(fmt);CFRelease(ext);CFRelease(atoms);CFRelease(av);
    CFRelease(dec);N48AV1_TestTransport(NULL);fake_free(k);free(bytes);
    printf("PASS tile, error emission, HDR payload, removal and opt-out: %s full=%d\n",filename,full);
}
int main(int argc,char**argv){
    assert(argc==3);
    for(int i=0;i<2;i++){check(argv[1],false,i);check(argv[2],true,i);}
    return 0;
}
