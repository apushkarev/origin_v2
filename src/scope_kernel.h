#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
#pragma once
namespace origin {
#endif
struct ScopeParams {int count,side,gain,isolate,scene;};
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
}
#elif defined(__METAL_VERSION__)
#include <metal_stdlib>
using namespace metal;
// Compiled after wave_kernel.h. Both displays use the same filtered RGB grid.

// Count all channels once. Shards reduce contention in clipped channels.
kernel void distribution(constant ScopeParams &p [[buffer(0)]],device const WaveSample *src [[buffer(1)]],
                         device atomic_uint *bins [[buffer(2)]],uint i [[thread_position_in_grid]]) {
    if(i>=uint(p.count))return;
    uint offset=(i%16)*2048;
    for(int c=0;c<8;c++) {
        float v=c<4?src[i].scene[c]:src[i].display[c-4];
        uint bin=uint(floor(saturate(v)*255.f+.5f));
        atomic_fetch_add_explicit(bins+offset+256*c+bin,1u,memory_order_relaxed);
    }
}
kernel void mergeDistribution(constant ScopeParams &p [[buffer(0)]],device const uint *bins [[buffer(1)]],
                              device uint *out [[buffer(2)]],uint i [[thread_position_in_grid]]) {
    if(i>=2048)return;
    uint sum=0;
    for(int k=0;k<16;++k)sum+=bins[2048*k+i];
    out[i]=sum;
}

inline float2 chroma(device const WaveRGB *src,constant ScopeParams &p,uint i) {
    device const float *v=src[i].v;
    float y=fma(.2126f,v[0],fma(.7152f,v[1],.0722f*v[2]));
    return float2((v[2]-y)*p.gain/1.8556f,(v[0]-y)*p.gain/1.5748f);
}
// The CPU keeps the last sample's hue and accumulates alpha per bin.
// Keep both values deterministic regardless of thread scheduling.
kernel void vectorBins(constant ScopeParams &p [[buffer(0)]],device const WaveRGB *src [[buffer(1)]],
                       device atomic_uint *bins [[buffer(2)]],uint i [[thread_position_in_grid]]) {
    if(i>=uint(p.count))return;
    float2 uv=chroma(src,p,i);
    if(length(uv)>=.5f)return;
    int2 xy=clamp(int2((.5f+uv*float2(1,-1))*p.side),0,p.side-1);
    uint index=2*(xy.x+p.side*xy.y);
    uint density=85;
    if(p.isolate) {
        SkinInk ink=skinInk(uv.x/p.gain,uv.y/p.gain,p.scene!=0);
        density=uint(85.f*ink.weight+.5f);
        if(!density)return;
    }
    atomic_fetch_add_explicit(bins+index,density,memory_order_relaxed);
    atomic_fetch_max_explicit(bins+index+1,i,memory_order_relaxed);
}
kernel void vectorColors(constant ScopeParams &p [[buffer(0)]],device const WaveRGB *src [[buffer(1)]],
                         device const uint *bins [[buffer(2)]],device uint *out [[buffer(3)]],
                         uint i [[thread_position_in_grid]]) {
    if(i>=uint(p.side*p.side))return;
    uint count=bins[2*i];
    if(!count){out[i]=0;return;}
    float2 uv=chroma(src,p,bins[2*i+1]);
    if(p.isolate) {
        SkinInk ink=skinInk(uv.x/p.gain,uv.y/p.gain,p.scene!=0);
        out[i]=(min(255u,count)<<24)|(skinByte(ink.r)<<16)|(skinByte(ink.g)<<8)|skinByte(ink.b);
        return;
    }
    float norm=1.f/(length(uv)+.05f);
    float3 rgb=float3(200,206,210)+float3(285*uv.y,-94*uv.y-54*uv.x,276*uv.x)*norm;
    uint3 q=uint3(clamp(rgb,0.f,255.f));
    out[i]=(min(255u,count)<<24)|(q.x<<16)|(q.y<<8)|q.z;
}
#endif
