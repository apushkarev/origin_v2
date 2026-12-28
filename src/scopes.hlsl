#define ORIGIN_HLSL 1
#include "wave_kernel.h"
#include "skin_kernel.h"
#include "scope_kernel.h"

#if defined(PASS_verticalPass) || defined(PASS_horizontalPass) || defined(PASS_tracePass) || defined(PASS_resolvePass)
StructuredBuffer<WaveSpec> spec : register(t0);
#else
StructuredBuffer<ScopeParams> params : register(t0);
#endif

#if defined(PASS_verticalPass) || defined(PASS_distribution)
StructuredBuffer<WaveSample> samples : register(t1);
#elif defined(PASS_mergeDistribution) || defined(PASS_resolvePass)
StructuredBuffer<uint> counts : register(t1);
#else
StructuredBuffer<WaveRGB> colors : register(t1);
#endif
#if defined(PASS_verticalPass) || defined(PASS_horizontalPass)
RWStructuredBuffer<WaveRGB> filtered : register(u0);
#else
RWStructuredBuffer<uint> result : register(u0);
#endif

#if defined(PASS_verticalPass)
[numthreads(256,1,1)]
void verticalPass(uint3 id:SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    if(i<uint(spec[0].cols*spec[0].rows))filtered[i]=vertical(samples,spec[0],i);
}
#elif defined(PASS_horizontalPass)
[numthreads(256,1,1)]
void horizontalPass(uint3 id:SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    if(i<uint(spec[0].cols*spec[0].rows))filtered[i]=horizontal(colors,spec[0],i);
}
#elif defined(PASS_tracePass)
[numthreads(256,1,1)]
void tracePass(uint3 id:SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    if(i<uint(spec[0].cols*spec[0].rows))projectWave(colors,result,spec[0],i);
}
#elif defined(PASS_resolvePass)
[numthreads(256,1,1)]
void resolvePass(uint3 id:SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    if(i<uint(spec[0].width*spec[0].height))result[i]=wavePixel(counts,spec[0],i);
}
#elif defined(PASS_distribution)
[numthreads(256,1,1)]
void distribution(uint3 id:SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    if(i>=uint(params[0].count))return;
    uint offset=(i%16)*2048;
    [unroll] for(int c=0;c<4;c++) {
        uint a=uint(saturate(samples[i].scene[c])*255.f+.5f);
        uint b=uint(saturate(samples[i].display[c])*255.f+.5f);
        InterlockedAdd(result[offset+256*c+a],1u);
        InterlockedAdd(result[offset+256*(c+4)+b],1u);
    }
}
#elif defined(PASS_mergeDistribution)
[numthreads(256,1,1)]
void mergeDistribution(uint3 id:SV_DispatchThreadID) {
    uint sum=0;
    for(int k=0;k<16;++k)sum+=counts[2048*k+id.x];
    result[id.x]=sum;
}
#else
float2 chroma(uint i,int gain) {
    WaveRGB v=colors[i];
    float y=skinY(v.v[0],v.v[1],v.v[2]);
    return float2(scopeRatio((v.v[2]-y)*gain,1.8556f),scopeRatio((v.v[0]-y)*gain,1.5748f));
}
#ifdef PASS_vectorBins
// Add optical density but pick hue in raster order, even when workgroups
// arrive out of order.
[numthreads(256,1,1)]
void vectorBins(uint3 id:SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    ScopeParams p=params[0];
    if(i>=uint(p.count))return;
    float2 uv=chroma(i,p.gain);
    if(length(uv)>=.5f)return;
    int2 xy=clamp(int2((.5f+uv*float2(1,-1))*p.side),0,p.side-1);
    uint index=2*(xy.x+p.side*xy.y);
    uint density=85;
    if(p.isolate) {
        SkinInk ink=skinInk(uv.x/p.gain,uv.y/p.gain,p.scene!=0);
        density=uint(85.f*ink.weight+.5f);
        if(!density)return;
    }
    InterlockedAdd(result[index],density);
    InterlockedMax(result[index+1],i);
}
#else
StructuredBuffer<uint> bins : register(t2);
[numthreads(256,1,1)]
void vectorColors(uint3 id:SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    ScopeParams p=params[0];
    if(i>=uint(p.side*p.side))return;
    uint count=bins[2*i];
    if(!count){result[i]=0;return;}
    float2 uv=chroma(bins[2*i+1],p.gain);
    uint3 q;
    if(p.isolate) {
        SkinInk ink=skinInk(uv.x/p.gain,uv.y/p.gain,p.scene!=0);
        q=uint3(skinByte(ink.r),skinByte(ink.g),skinByte(ink.b));
    } else {
        float norm=1.f/(length(uv)+.05f);
        float3 rgb=float3(200,206,210)+float3(285*uv.y,-94*uv.y-54*uv.x,276*uv.x)*norm;
        q=uint3(clamp(rgb,0.f,255.f));
    }
    result[i]=(min(255u,count)<<24)|(q.x<<16)|(q.y<<8)|q.z;
}
#endif
#endif
