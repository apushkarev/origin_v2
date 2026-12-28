// SDR display pass. Keep packed triples and scope samples in structured buffers
// (constant buffer arrays would allocate a full register for every scalar).
#define ORIGIN_HLSL 1
#include "drt_kernel.h"
#include "skin_kernel.h"
#include "curve_kernel.h"
#include "preview_kernel.h"

StructuredBuffer<PreviewUniforms> settings : register(t0);
StructuredBuffer<float3> image : register(t1);
StructuredBuffer<float> spatial : register(t2);
StructuredBuffer<PreviewSegment> segments : register(t3);
RWStructuredBuffer<uint> pixels : register(u0);
RWStructuredBuffer<PreviewSample> samples : register(u1);
RWStructuredBuffer<uint> overlay : register(u2);
RWStructuredBuffer<uint> status : register(u3);

#include "display_pass.hlsli"

[numthreads(16,16,1)]
void previewPass(uint3 id : SV_DispatchThreadID) {
    PreviewUniforms p=settings[0];
    int x=id.x,y=id.y;
    if(x>=p.width || y>=p.height)return;
    int i=p.offset+y*p.stride+x;
    int tid=y*p.width+x;
    float3 v=sceneAt(i,p);
    if(!all(isfinite(v)))InterlockedOr(status[0],1u);
    float3 rgb=displayOf(v,p);
    uint3 q=uint3(rgb*255.f+.5f);
    pixels[tid]=0xff000000u|(q.r<<16)|(q.g<<8)|q.b;
    [branch] if(p.monitor) {
        float3 s=p.monitor==2?float3(stops(v.r),stops(v.g),stops(v.b)):rgb;
        overlay[tid]=skinPixel(s.r,s.g,s.b,skinY(rgb.r,rgb.g,rgb.b),p.monitor==2);
    }
    if(p.sx==0)return;
    if(x%p.sx==0 && y%p.sy==0) {
        int j=(y/p.sy)*((p.width+p.sx-1)/p.sx)+x/p.sx;
        PreviewSample trace;
        trace.x=(x+.5f)/float(p.width);
        [unroll] for(int c=0;c<3;c++) {
            trace.scene[c]=stops(v[c]);
            trace.display[c]=rgb[c];
        }
        float Y=dot(ap1Y,v);
        trace.scene[3]=stops(Y);
        // A small residual beside very large signed components can lose
        // significant bits in the CAT. Log scopes amplify that rounding.
        // Request a double-precision recheck of just the affected samples.
        float peak=max(abs(v.x),max(abs(v.y),abs(v.z)));
        float margin=peak/1024.f;
        if(margin>.000703125f && any(abs(float4(v,Y))<margin))
            InterlockedOr(status[1+(j>>5)],1u<<(j&31));
        trace.display[3]=dot(p.target?float3(.22897f,.69174f,.07929f):float3(.2126f,.7152f,.0722f),rgb);
        samples[j]=trace;
    }
}
