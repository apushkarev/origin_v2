// One invocation per sampled camera pixel. The C++ worker validates the
// layout and uploads only changed camera inputs, lights and parameters.
#define ORIGIN_HLSL 1
#include "camera_kernel.h"

StructuredBuffer<CameraUniforms> settings : register(t0);
StructuredBuffer<float3> sensor : register(t1);
StructuredBuffer<float3> cube : register(t2);
StructuredBuffer<float> transfer : register(t3);
RWStructuredBuffer<float3> ap1 : register(u0);
RWStructuredBuffer<uint> status : register(u1);

// The first word flags an invalid frame. The following bitset identifies
// each sample that used the profile's linear extension.
[numthreads(256,1,1)]
void cameraPass(uint3 id : SV_DispatchThreadID) {
    CameraUniforms p=settings[0];
    uint i=id.x+id.y*65536;
    if(i>=uint(p.count))return;
    float3 base=sensor[i];
    float3 value=apply3(p.tint,base*triple(p.multiplier));
    bool extended=false;
    if(p.profiled)value=profileLinear(base,value,cube,p,transfer,extended);
    if(!all(isfinite(base)) || !all(isfinite(value)))InterlockedOr(status[0],1u);
    if(extended && i>=uint(p.first) && i<uint(p.end))InterlockedOr(status[1+(i>>5)],1u<<(i&31));
    ap1[i]=value;
}
