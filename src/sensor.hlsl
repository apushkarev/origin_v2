// Preserve signed camera RGB for the next pass. Only the clipping overlay
// and invalid-frame sentinel travel back to the CPU during normal preview.
#define ORIGIN_HLSL 1
#include "sensor_kernel.h"
RWStructuredBuffer<float3> sensor : register(u0);
RWStructuredBuffer<uint> status : register(u1);

[numthreads(16,8,1)]
void sensorPass(uint3 id : SV_DispatchThreadID) {
    SensorParams p=settings[0];
    if(id.x>=uint(p.w) || id.y>=uint(p.h))return;
    uint i=id.y*p.w+id.x;
    uint hits=0;
    float3 value=reconstructAt(int2(id.xy)+int2(p.x,p.y),p,samples,clipping,ratios,hits);
    if(!all(isfinite(value)))InterlockedOr(status[0],1u);
    if(hits)InterlockedOr(status[1+(i>>5)],1u<<(i&31));
    sensor[i]=value;
}
