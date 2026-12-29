// The CPU computes normalized sample weights once per axis. The GPU and C++
// read identical tables. All row coordinates refer to the whole crop.
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
#pragma once
#include "hdr_kernel.h"
namespace origin {
#endif
struct FitTaps {int first,count,offset;};
struct FitBand {int top,rows,sourceTop,sourceRows,width,xyz;};

inline float fitLinear(float value) {
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
    using std::pow;
#endif
    return value<=.04045f?value/12.92f:pow((value+.055f)/1.055f,2.4f);
}
#ifndef ORIGIN_HLSL
inline hdr::RGB linearLight(hdr::RGB rgb,int target) {
    if(target==hdr::Target)return hdr::p3(hdr::linear2020(rgb));
    return {fitLinear(rgb.x),fitLinear(rgb.y),fitLinear(rgb.z)};
}
inline hdr::RGB displaySignal(hdr::RGB light,int target,bool absolute=true) {
    if(target==hdr::Target)return hdr::fromP3(light)*(absolute?hdr::peakCode():1.f);
    return {hdr::srgb(light.x),hdr::srgb(light.y),hdr::srgb(light.z)};
}
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
} // namespace origin
#else
// Grade at native resolution, then average light rather than gamma or PQ
// codes. Scene exports stay in linear AP1 and DNGs bypass the grade entirely.
kernel void fitLight(constant const PreviewUniforms &p [[buffer(0)]],
                     device const packed_float3 *input [[buffer(1)]],
                     device const float *gains [[buffer(2)]],
                     device const PreviewSegment *segments [[buffer(3)]],
                     device packed_float3 *light [[buffer(4)]],
                     device atomic_uint *stats [[buffer(5)]],
                     uint tid [[thread_position_in_grid]]) {
    if(tid>=uint(p.width*p.height))return;
    int i=p.offset+(tid/p.width)*p.stride+tid%p.width;
    float3 v=sceneGrade(float3(input[i]),p.hasGains?gains[i]:1.f,p,segments);
    if(!p.sceneEncoding) {
        float3 rgb=standard(matrixRGB(p.toP3,v),p.target,p.to709);
        v=linearLight(finishDisplay(rgb,p,segments),p.target);
    }
    if(!all(isfinite(v)))atomic_store_explicit(stats,1u,memory_order_relaxed);
    light[tid]=packed_float3(v);
}
struct FitPass {FitBand area;int sourceWidth,offset,bits,target,sceneEncoding;};
kernel void fitHorizontal(constant const FitPass &p [[buffer(0)]],
                          device const packed_float3 *input [[buffer(1)]],
                          device const FitTaps *taps [[buffer(2)]],
                          device const float *weights [[buffer(3)]],
                          device packed_float3 *output [[buffer(4)]],
                          uint tid [[thread_position_in_grid]]) {
    if(tid>=uint(p.area.width*p.area.sourceRows))return;
    FitTaps t=taps[tid%p.area.width];
    int first=p.offset+(tid/p.area.width)*p.sourceWidth+t.first;
    float3 v=0;
    for(int i=0;i<t.count;i++)v+=weights[t.offset+i]*float3(input[first+i]);
    output[tid]=packed_float3(v);
}
kernel void fitVertical(constant const FitPass &p [[buffer(0)]],
                        device const packed_float3 *input [[buffer(1)]],
                        device const FitTaps *taps [[buffer(2)]],
                        device const float *weights [[buffer(3)]],
                        device uchar *output [[buffer(4)]],
                        device atomic_uint *stats [[buffer(5)]],
                        uint tid [[thread_position_in_grid]]) {
    if(tid>=uint(p.area.width*p.area.rows))return;
    FitTaps t=taps[p.area.top+tid/p.area.width];
    int first=tid%p.area.width+(t.first-p.area.sourceTop)*p.area.width;
    float3 v=0;
    for(int i=0;i<t.count;i++)v+=weights[t.offset+i]*float3(input[first+i*p.area.width]);
    if(p.area.xyz || p.sceneEncoding==2) {
        reinterpret_cast<device packed_float3 *>(output)[tid]=packed_float3(v);
        return;
    }
    if(p.sceneEncoding) {
        v=acesCctEncode(v);
        if(any(v<0.f) || any(v>1.f))atomic_fetch_add_explicit(stats+1,1u,memory_order_relaxed);
        v=saturate(v);
    } else v=displaySignal(v,p.target,p.bits!=0);
    packExport(v,p.bits,output,tid);
}
#endif
#endif
