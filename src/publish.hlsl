#define ORIGIN_HLSL 1
#include "publish_kernel.h"

StructuredBuffer<PublishParams> settings : register(t0);
StructuredBuffer<float3> signal : register(t1);
#ifdef PASS_publishEdges
RWStructuredBuffer<float> edges : register(u0);

[numthreads(256,1,1)]
void publishEdges(uint3 id : SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    PublishParams p=settings[0];
    if(i<uint(p.width*p.height))edges[i]=pubEdge(signal,p,i%p.width,i/p.width);
}
#else
StructuredBuffer<float> edges : register(t2);
RWStructuredBuffer<float3> sharpened : register(u0);
RWStructuredBuffer<uint> status : register(u3);

[numthreads(256,1,1)]
void publishOutput(uint3 id : SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    PublishParams p=settings[0];
    if(i>=uint(p.width*p.height))return;
    float3 v=pubSharpen(signal,edges,p,i%p.width,i/p.width);
    if(!all(isfinite(v)))InterlockedOr(status[0],1u);
    sharpened[i]=v;
}
#endif
