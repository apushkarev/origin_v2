// Shared CPU / Metal / Direct3D web sharpening. All distances are in final output pixels.
// The inputs are display signals. PQ uses the same normalized 1000-nit range
// as the display curves until packExport converts it to absolute PQ.
#ifdef ORIGIN_HLSL
namespace hdr { typedef float3 RGB; }
#define PUB_IMAGE StructuredBuffer<float3>
#define PUB_MASK StructuredBuffer<float>
#elif !defined(__METAL_VERSION__)
#pragma once
#include "preview.h"
#include "hdr_kernel.h"
namespace origin {
using std::min, std::max, std::clamp, std::abs;
using PublishPixel=ScenePixel;
#define PUB_READ
#else
using PublishPixel=packed_float3;
#define PUB_READ device
#endif

#ifndef ORIGIN_HLSL
#define PUB_IMAGE PUB_READ const PublishPixel *
#define PUB_MASK PUB_READ const float *
#endif
struct PublishParams {
    int width,height,target,bits,step,monitor;
    float high,light,dark,textureStrength,amount;
};

inline int pubIndex(int x,int y,int w,int h) {
    return clamp(y,0,h-1)*w+clamp(x,0,w-1);
}
inline hdr::RGB pubRead(PUB_IMAGE src,int i) {
#if defined(__METAL_VERSION__) || defined(ORIGIN_HLSL)
    return float3(src[i]);
#else
    return src[i].rgb();
#endif
}
inline float pubRamp(float a,float b,float v) {
    float t=clamp((v-a)/(b-a),0.f,1.f);
    return t*t*(3.f-2.f*t);
}
// Approximate Find Edges on the green selection. The second pass smooths
// this mask at 1 px and remaps its output levels to [64,255].
inline float pubEdge(PUB_IMAGE src,PublishParams p,int x,int y) {
    float lo=1,hi=0;
    for(int j=-1;j<=1;j++)for(int i=-1;i<=1;i++) {
        float g=pubRead(src,pubIndex(x+i,y+j,p.width,p.height)).y;
        lo=min(lo,g);hi=max(hi,g);
    }
    return pubRamp(.04f,.23f,hi-lo);
}
inline float pubWeight(int i) {
    return i==0?.402619947f:abs(i)==1?.244201342f:.054488685f;
}
inline float pubSpline(float t,float a,float b,float da,float db) {
    return a+t*(da+t*(3.f*(b-a)-2.f*da-db+t*(2.f*(a-b)+da+db)));
}
// Monotone cubic through the action's clipped Curves points. The stamp
// of a 50% inverted, surface-blurred copy carries half the residual.
// Center on 127 so flat fields have exactly zero correction.
inline float pubTexture(float difference) {
    float x=clamp(127.f+127.5f*difference,81.f,255.f);
    float y=x<114.f?pubSpline((x-81.f)/33.f,0.f,98.f,115.4f,82.5f):
            x<127.f?pubSpline((x-114.f)/13.f,98.f,127.f,32.5f,10.7f):
            x<141.f?pubSpline((x-127.f)/14.f,127.f,134.f,11.52f,1.68f):
                     pubSpline((x-141.f)/114.f,134.f,140.f,13.68f,0.f);
    return (y-127.f)*(2.f/255.f);
}
inline hdr::RGB pubSharpen(PUB_IMAGE src,PUB_MASK edge,
                            PublishParams p,int x,int y) {
    const int index=y*p.width+x;
    hdr::RGB center=pubRead(src,index);
    if(p.amount==0)return center;
    hdr::RGB hp={0,0,0},surface=hp,darker=hp,lighter=hp;
    float mask=0,support=0,span=0;
    for(int j=-2;j<=2;j++)for(int i=-2;i<=2;i++) {
        int k=pubIndex(x+i,y+j,p.width,p.height);
        float w=pubWeight(i)*pubWeight(j);
        mask+=edge[k]*w;
        hdr::RGB delta=center-pubRead(src,k);
        hp=hp+delta*w;
        float distance=max(abs(float(delta.x)),max(abs(float(delta.y)),abs(float(delta.z))));
        span=max(span,distance);
        if(abs(i)>1 || abs(j)>1)continue;
        // Integrate the subpixel Gaussian footprints over pixel cells.
        // The 0.4 and 0.3 px high-boost filters approximate Smart Sharpen.
        darker=darker+delta*((i==0?.78870f:.10565f)*(j==0?.78870f:.10565f));
        lighter=lighter+delta*((i==0?.90442f:.04779f)*(j==0?.90442f:.04779f));
        float range=1.f-pubRamp(0.f,32.f/255.f,distance);
        surface=surface+delta*(w*range);
        support+=w*range;
    }
    const float weight=1.f-mask*(191.f/255.f);
    const float grey=.299f*center.x+.587f*center.y+.114f*center.z;
    // Gray Blend If, split black and white handles respectively.
    const float dark=p.dark*weight*clamp(grey*(255.f/127.f),0.f,1.f);
    const float light=p.light*weight*clamp((1.f-grey)*(255.f/128.f),0.f,1.f);
    // Limit ringing at strong transitions, including red or blue edges
    // that a mask made from green alone would miss.
    const float guard=1.f-.96f*pubRamp(.065f,.36f,span);
    hdr::RGB result=center;
    for(int c=0;c<3;c++) {
        float base=center[c];
        float v=base+dark*max(-base,min(0.f,5.f*float(darker[c])))
                    +light*min(1.f-base,max(0.f,5.f*float(lighter[c])));
        v=clamp(v+p.textureStrength*pubTexture(surface[c]/support),0.f,1.f);
        // Overlay of the 1 px high pass at the recorded 50% opacity.
        v+=p.high*min(v,1.f-v)*clamp(float(hp[c]),-.5f,.5f);
        float change=(v-base)*guard;
        result[c]=base+p.amount*change/(1.f+8.f*abs(change));
    }
#ifdef ORIGIN_HLSL
    return result; // SDR
#else
    return p.target==hdr::Target?hdr::limit(result):result;
#endif
}
#undef PUB_IMAGE
#undef PUB_MASK
#undef PUB_READ
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
} // namespace origin
#elif defined(__METAL_VERSION__)
kernel void publishEdges(constant PublishParams &p [[buffer(0)]],
                         device const packed_float3 *input [[buffer(1)]],
                         device float *edges [[buffer(2)]],
                         uint tid [[thread_position_in_grid]]) {
    if(tid<uint(p.width*p.height))edges[tid]=pubEdge(input,p,tid%p.width,tid/p.width);
}

kernel void publishFinish(constant PublishParams &p [[buffer(0)]],
                          device const packed_float3 *input [[buffer(1)]],
                          device const float *edges [[buffer(2)]],
                          device uchar *output [[buffer(3)]],
                          device half4 *edr [[buffer(4)]],
                          device const PreviewSample *scene [[buffer(5)]],
                          device PreviewSample *samples [[buffer(6)]],
                          device uint *skin [[buffer(7)]],
                          uint tid [[thread_position_in_grid]]) {
    if(tid>=uint(p.width*p.height))return;
    int x=tid%p.width,y=tid/p.width;
    float3 rgb=pubSharpen(input,edges,p,x,y);
    if(p.bits) {
        if(p.target==hdr::Target)rgb*=hdr::peakCode();
        packExport(rgb,p.bits,output,tid);
        return;
    }
    int j=(y/p.step)*((p.width+p.step-1)/p.step)+x/p.step;
    float luma;
    reinterpret_cast<device uint *>(output)[tid]=previewPixel(rgb,p.target,edr,tid,luma);
    if(p.monitor) {
        float3 v=p.monitor==2?float3(scene[j].scene[0],scene[j].scene[1],scene[j].scene[2]):rgb;
        skin[tid]=skinPixel(v.x,v.y,v.z,skinY(rgb.x,rgb.y,rgb.z),p.monitor==2);
    }
    if(x%p.step==0 && y%p.step==0) {
        samples[j]=scene[j];
        samples[j].x=(x+.5f)/p.width;
        for(int c=0;c<3;c++)samples[j].display[c]=rgb[c];
        samples[j].display[3]=luma;
    }
}
#endif
