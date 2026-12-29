// SDR, ACEScct and conversion-only XYZ output. One strip is resident at a
// time. Resampling addresses the whole crop, including native filter margins.
#define ORIGIN_HLSL 1
#include "fit_kernel.h"

StructuredBuffer<float3> image : register(t1);
RWStructuredBuffer<uint> status : register(u3);

#ifdef PASS_packRgb
struct Packing { uint channels,bits; };
StructuredBuffer<Packing> settings : register(t0);
RWStructuredBuffer<uint> packed : register(u0);

// Each thread owns a complete word, even for odd widths or an RGB tail.
[numthreads(256,1,1)]
void packRgb(uint3 id : SV_DispatchThreadID) {
    uint word=id.x+65536*id.y;
    Packing p=settings[0];
    uint per=p.bits==8?4:2,first=word*per;
    if(first>=p.channels)return;
    uint codes=0;
    for(uint c=0;c<per && first+c<p.channels;++c) {
        uint k=first+c;
        float v=image[k/3][k%3];
        uint q=uint(saturate(v)*((1u<<p.bits)-1u)+.5f);
        codes|=q<<(c*(32/per));
    }
    packed[word]=codes;
}
#else
RWStructuredBuffer<float3> result : register(u0);

float3 encodeAces(float3 v) {
    float3 rgb=select(v>.0078125f,(log2(max(v,.0078125f))+9.72f)/17.52f,
                      10.5402377416545f*v+.0729055341958355f);
    if(any(rgb<0.f) || any(rgb>1.f))InterlockedAdd(status[1],1u);
    return saturate(rgb);
}

#ifdef PASS_renderExport
#include "drt_kernel.h"
#include "curve_kernel.h"
#include "preview_kernel.h"
struct OutputPass { PreviewUniforms grade; int fit; };
StructuredBuffer<OutputPass> settings : register(t0);
StructuredBuffer<float> spatial : register(t2);
StructuredBuffer<PreviewSegment> segments : register(t3);
#include "display_pass.hlsli"

[numthreads(256,1,1)]
void renderExport(uint3 id : SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    PreviewUniforms p=settings[0].grade;
    if(i>=uint(p.width*p.height))return;
    float3 v=sceneAt(p.offset+(i/p.width)*p.stride+i%p.width,p);
    if(!all(isfinite(v)))InterlockedOr(status[0],1u);
    if(p.sceneEncoding) {
        if(p.sceneEncoding==1 && !settings[0].fit)v=encodeAces(v);
    } else {
        v=displayOf(v,p);
        if(settings[0].fit)v=float3(fitLinear(v.x),fitLinear(v.y),fitLinear(v.z));
    }
    result[i]=v;
}
#else
struct FitPass { FitBand area; int sourceWidth,offset,sceneEncoding; };
StructuredBuffer<FitPass> settings : register(t0);
StructuredBuffer<FitTaps> taps : register(t2);
StructuredBuffer<float> weights : register(t3);
#ifdef PASS_fitHorizontal
[numthreads(256,1,1)]
void fitHorizontal(uint3 id : SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    FitPass p=settings[0];
    if(i>=uint(p.area.width*p.area.sourceRows))return;
    FitTaps t=taps[i%p.area.width];
    int first=p.offset+(i/p.area.width)*p.sourceWidth+t.first;
    float3 v=0;
    for(int k=0;k<t.count;++k)v+=weights[t.offset+k]*image[first+k];
    result[i]=v;
}
#else
float3 displayCode(float3 v) {
    v=saturate(v);
    return select(v<=.0031308f,12.92f*v,1.055f*pow(v,1.f/2.4f)-.055f);
}
[numthreads(256,1,1)]
void fitVertical(uint3 id : SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    FitPass p=settings[0];
    if(i>=uint(p.area.width*p.area.rows))return;
    FitTaps t=taps[p.area.top+i/p.area.width];
    int first=i%p.area.width+(t.first-p.area.sourceTop)*p.area.width;
    float3 v=0;
    for(int k=0;k<t.count;++k)v+=weights[t.offset+k]*image[first+k*p.area.width];
    if(!all(isfinite(v)))InterlockedOr(status[0],1u);
    if(!p.area.xyz && p.sceneEncoding!=2)v=p.sceneEncoding?encodeAces(v):displayCode(v);
    result[i]=v;
}
#endif
#endif
#endif
