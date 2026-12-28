// Rank the whole-photo grid *after* manual Display curves. Preserve the
// two tails in raster order for exact resampling and tie handling on CPU.
#define ORIGIN_HLSL 1
#include "drt_kernel.h"
#include "curve_kernel.h"
#include "preview_kernel.h"
StructuredBuffer<AnalysisParams> settings : register(t0);

#ifdef PASS_rankCodes
StructuredBuffer<float3> image : register(t1);
StructuredBuffer<float> spatial : register(t2);
StructuredBuffer<PreviewSegment> segments : register(t3);
RWStructuredBuffer<uint2> codes : register(u0);
RWStructuredBuffer<uint> bins : register(u1);
RWStructuredBuffer<uint> status : register(u3);
#include "display_pass.hlsli"

[numthreads(256,1,1)]
void rankCodes(uint3 id : SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    PreviewUniforms p=settings[0].grade;
    if(i>=uint(p.width*p.height))return;
    float3 v=sceneAt(i,p);
    if(!all(isfinite(v)))InterlockedOr(status[0],1u);
    // Analysis uses identity Auto endpoints.
    float3 rgb=displayOf(v,p);
    uint channels=settings[0].channels;
    if(channels==1)rgb.x=dot(p.target?float3(.22897f,.69174f,.07929f):float3(.2126f,.7152f,.0722f),rgb);
    uint3 q=uint3(saturate(rgb)*4095.f+.5f);
    codes[i]=uint2(q.r|(q.g<<16),q.b);
    for(uint c=0;c<channels;++c)
        InterlockedAdd(bins[((i%8)*channels+c)*4096+q[c]],1u);
}
#elif defined(PASS_rankLimits)
StructuredBuffer<uint> bins : register(t1);
RWStructuredBuffer<int> limits : register(u0);

// Parallel reduction over all eight shards followed by a prefix scan of
// 256 blocks of 16 codes, one thread group per channel and end.
groupshared uint prefix[256];
[numthreads(256,1,1)]
void rankLimits(uint lane : SV_GroupIndex,uint3 group : SV_GroupID) {
    uint tail=group.x,channels=settings[0].channels;
    uint total=0,counts[16];
    for(uint j=0;j<16;++j) {
        uint bin=16*lane+j;
        if(tail&1)bin=4095-bin;
        uint sum=0;
        for(uint shard=0;shard<8;++shard)sum+=bins[(shard*channels+tail/2)*4096+bin];
        counts[j]=sum;
        total+=sum;
    }
    prefix[lane]=total;
    for(uint step=1;step<256;step*=2) {
        GroupMemoryBarrierWithGroupSync();
        if(lane>=step)total+=prefix[lane-step];
        GroupMemoryBarrierWithGroupSync();
        prefix[lane]=total;
    }
    GroupMemoryBarrierWithGroupSync();
    uint first=lane?prefix[lane-1]:0;
    uint rank=settings[0].grade.width*settings[0].grade.height/1000;
    if(first<=rank && total>rank) {
        for(int j=0;j<16;++j) {
            first+=counts[j];
            if(first>rank) {
                int index=16*int(lane)+j;
                // Match the four-bin guard used by the Metal analyzer.
                limits[tail]=(tail&1)?4095-index-4:index+4;
                return;
            }
        }
    }
}
#else
StructuredBuffer<uint2> codes : register(t1);
StructuredBuffer<int> limits : register(t2);
RWStructuredBuffer<uint> selected : register(u0);
[numthreads(256,1,1)]
void rankMask(uint3 id : SV_DispatchThreadID) {
    uint word=id.x+65536*id.y;
    uint n=settings[0].grade.width*settings[0].grade.height;
    if(word*32>=n)return;
    uint mask=0;
    for(uint j=0;j<32 && word*32+j<n;++j) {
        uint2 code=codes[word*32+j];
        int3 q=int3(code.x&65535,code.x>>16,code.y);
        for(int c=0;c<settings[0].channels;++c)
            if(q[c]<=limits[2*c] || q[c]>=limits[2*c+1])mask|=1u<<j;
    }
    selected[word]=mask;
}
#endif
