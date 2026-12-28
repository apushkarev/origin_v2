#ifdef PASS_dngRange
struct Range {uint count,width,height,top,tw,th,first,samples;};
StructuredBuffer<Range> params : register(t0);
StructuredBuffer<float3> xyz : register(t1);
RWStructuredBuffer<uint> bounds : register(u0);
RWStructuredBuffer<float3> thumbnail : register(u1);
RWStructuredBuffer<uint> status : register(u3);
groupshared uint negative,positive;

// Positive IEEE floats have the same order as their unsigned bit patterns.
// Accumulate negative magnitude and positive peak separately. Only two
// global atomics are needed per workgroup, including on very bright frames.
[numthreads(256,1,1)]
void dngRange(uint3 id:SV_DispatchThreadID,uint lane:SV_GroupIndex) {
    uint i=id.x+65536*id.y;
    Range p=params[0];
    if(!lane){negative=0;positive=0;}
    GroupMemoryBarrierWithGroupSync();
    if(i<p.count) {
        float3 v=xyz[i];
        if(!all(isfinite(v)))InterlockedOr(status[0],1);
        float lo=min(v.x,min(v.y,v.z)),hi=max(v.x,max(v.y,v.z));
        InterlockedMax(negative,lo<0?asuint(-lo):0u);
        InterlockedMax(positive,hi>0?asuint(hi):0u);
    }
    GroupMemoryBarrierWithGroupSync();
    if(!lane) {
        InterlockedMax(bounds[0],negative);
        InterlockedMax(bounds[1],positive);
    }
    if(i<p.samples) {
        uint x=(i%p.tw)*p.width/p.tw;
        uint y=(p.first+i/p.tw)*p.height/p.th-p.top;
        thumbnail[i]=xyz[y*p.width+x];
    }
}
#else
struct Packing {int count,zero;double step;};
StructuredBuffer<Packing> params : register(t0);
StructuredBuffer<float> xyz : register(t1);
RWStructuredBuffer<uint> packed : register(u0);

uint encode(int i,Packing p) {
    if(i>=p.count)return 0;
    // Keep half-step rounding identical to the CPU for signed XYZ.
    double code=double(p.zero)+double(xyz[i])*p.step;
    return uint(clamp(code+.5L,0.L,65535.L));
}

[numthreads(256,1,1)]
void dngPack(uint3 id:SV_DispatchThreadID) {
    int i=int(id.x+65536*id.y);
    Packing p=params[0];
    if(2*i<p.count)packed[i]=encode(2*i,p)|(encode(2*i+1,p)<<16);
}
#endif
