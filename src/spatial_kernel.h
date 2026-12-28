// Shared layout for the scene-referred spatial stages.
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
#pragma once
namespace origin {
#endif
struct GuideParams {
    int width,height,local,eq;
    float exposure,pivot,contrast,rgb;
};
struct BoxParams { int w,h,r,axisPass; };
struct BandParams { int w,h,parent; float fineWeight,coarseWeight; };
struct MaskParams {
    int count,eq;
    float dark,light,darkWidth,lightWidth;
};
#ifdef ORIGIN_HLSL
static const int kRows=32;
#else
enum { kRows=32 };
#endif
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
}
#else
#ifdef ORIGIN_HLSL
#define FLOAT_INPUT StructuredBuffer<float>
#define PAIR_INPUT StructuredBuffer<float2>
#else
#include <metal_stdlib>
using namespace metal;
#define FLOAT_INPUT device const float *
#define PAIR_INPUT device const float2 *
#endif
#if !defined(ORIGIN_HLSL) || defined(PASS_guides)
#ifdef ORIGIN_HLSL
StructuredBuffer<GuideParams> settings : register(t0);
StructuredBuffer<float3> rgb : register(t1);
RWStructuredBuffer<float> ev : register(u0);
RWStructuredBuffer<float> logY : register(u1);
[numthreads(256,1,1)]
void guides(uint3 threadId : SV_DispatchThreadID) {
    GuideParams p=settings[0];
    uint i=threadId.x+65536*threadId.y;
#else
kernel void guides(constant GuideParams &p [[buffer(0)]],
                   device const packed_float3 *rgb [[buffer(1)]],
                   device float *ev [[buffer(2)]],device float *logY [[buffer(3)]],
                   uint i [[thread_position_in_grid]]) {
#endif
    if(i>=uint(p.width*p.height))return;
    float3 v=rgb[i];
    const float3 y=float3(.2722287168f,.6740817658f,.0536895174f);
    if(p.eq)logY[i]=log2(max(dot(v,y),1.52587890625e-5f));
    if(!p.local)return;
    if(p.rgb!=1.f) {
        float3 s=log2(max(abs(v)*p.exposure/p.pivot,5.9604644775390625e-8f));
        v*=exp2(4.f*(p.rgb-1.f)*tanh(s*.25f));
    }
    float luma=dot(y,v)*p.exposure;
    float offset=4.f*(p.contrast-1.f)*tanh(.25f*log2(max(luma/p.pivot,5.9604644775390625e-8f)));
    ev[i]=luma>0?max(-20.f,log2(luma/.18f)+offset):-20.f;
}
#endif

// Transpose between axes. A fresh sum for each short segment limits drift.
// The first pair of passes fits the local model, the second averages it.
inline float2 readMoment(FLOAT_INPUT ev,PAIR_INPUT src,int i,int axisPass) {
    if(axisPass)return src[i];
    float v=ev[i];
    return float2(v,v*v);
}
#if !defined(ORIGIN_HLSL) || defined(PASS_guidedBox)
#ifdef ORIGIN_HLSL
StructuredBuffer<BoxParams> settings : register(t0);
StructuredBuffer<float> ev : register(t1);
StructuredBuffer<float2> src : register(t2);
RWStructuredBuffer<float2> dst : register(u0);
RWStructuredBuffer<float> base : register(u1);
[numthreads(256,1,1)]
void guidedBox(uint3 threadId : SV_DispatchThreadID) {
    BoxParams p=settings[0];
    uint id=threadId.x+65536*threadId.y;
#else
kernel void guidedBox(constant BoxParams &p [[buffer(0)]],device const float *ev [[buffer(1)]],
                      device const float2 *src [[buffer(2)]],device float2 *dst [[buffer(3)]],
                      device float *base [[buffer(4)]],uint id [[thread_position_in_grid]]) {
#endif
    int w=(p.axisPass&1)?p.h:p.w,h=(p.axisPass&1)?p.w:p.h;
    int x=id%w,first=(id/w)*kRows;
    if(first>=h)return;
    float2 sum=0;
    for(int y=first-p.r;y<=first+p.r;++y)
        sum+=readMoment(ev,src,clamp(y,0,h-1)*w+x,p.axisPass);
    for(int y=first;y<min(h,first+kRows);++y) {
        int index=x*h+y;
        float2 v=sum/float(2*p.r+1);
        if(p.axisPass==1) {
            float variance=max(0.f,v.y-v.x*v.x);
            float eps=.55f*.55f,u=variance/eps;
            float a=variance/(variance+eps/(1.f+u*u));
            v=float2(a,(1.f-a)*v.x);
        }
        if(p.axisPass==3)base[index]=v.x*ev[index]+v.y;
        else dst[index]=v;
        sum+=readMoment(ev,src,min(h-1,y+p.r+1)*w+x,p.axisPass)
            -readMoment(ev,src,max(0,y-p.r)*w+x,p.axisPass);
    }
}
#endif

inline float column5(FLOAT_INPUT input,int w,int h,int x,int y) {
    return (input[max(0,y-2)*w+x]+4*input[max(0,y-1)*w+x]+6*input[y*w+x]
        +4*input[min(h-1,y+1)*w+x]+input[min(h-1,y+2)*w+x])/16.f;
}
#if !defined(ORIGIN_HLSL) || defined(PASS_reduceBand)
#ifdef ORIGIN_HLSL
StructuredBuffer<BandParams> settings : register(t0);
StructuredBuffer<float> src : register(t1);
RWStructuredBuffer<float> dst : register(u0);
[numthreads(256,1,1)]
void reduceBand(uint3 threadId : SV_DispatchThreadID) {
    BandParams p=settings[0];
    uint i=threadId.x+65536*threadId.y;
#else
kernel void reduceBand(constant BandParams &p [[buffer(0)]],device const float *src [[buffer(1)]],
                       device float *dst [[buffer(2)]],uint i [[thread_position_in_grid]]) {
#endif
    int w=p.w,h=p.h,nw=(w+1)/2;
    if(i>=uint(nw*((h+1)/2)))return;
    int x=2*(i%nw),y=2*(i/nw);
    dst[i]=(column5(src,w,h,max(0,x-2),y)+4*column5(src,w,h,max(0,x-1),y)
        +6*column5(src,w,h,x,y)+4*column5(src,w,h,min(w-1,x+1),y)
        +column5(src,w,h,min(w-1,x+2),y))/16.f;
}
#endif
inline float expandBand(FLOAT_INPUT src,int w,int h,int x,int y) {
    int left=x/2,right=min(w-1,left+1),top=(y/2)*w,bottom=min(h-1,y/2+1)*w;
    float a=src[top+left],b=src[bottom+left];
    if(x&1) {a=.5f*(a+src[top+right]);b=.5f*(b+src[bottom+right]);}
    return y&1?.5f*(a+b):a;
}
inline float column3(FLOAT_INPUT input,int w,int h,int x,int y) {
    return (input[max(y-1,0)*w+x]+4*input[y*w+x]+input[min(h-1,y+1)*w+x])/6.f;
}
#if !defined(ORIGIN_HLSL) || defined(PASS_residual)
#ifdef ORIGIN_HLSL
StructuredBuffer<BandParams> settings : register(t0);
StructuredBuffer<float> fine : register(t1);
StructuredBuffer<float> coarse : register(t2);
StructuredBuffer<float> parent : register(t3);
RWStructuredBuffer<float> residualOut : register(u0);
[numthreads(256,1,1)]
void residual(uint3 threadId : SV_DispatchThreadID) {
    BandParams p=settings[0];
    uint i=threadId.x+65536*threadId.y;
#else
kernel void residual(constant BandParams &p [[buffer(0)]],device const float *fine [[buffer(1)]],
                     device const float *coarse [[buffer(2)]],device const float *parent [[buffer(3)]],
                     device float *residualOut [[buffer(4)]],uint i [[thread_position_in_grid]]) {
#endif
    int w=p.w,h=p.h,nw=(w+1)/2,nh=(h+1)/2;
    if(i>=uint(w*h))return;
    int x=i%w,y=i/w;
    float v=fine[i],d=v-expandBand(coarse,nw,nh,x,y),band=p.coarseWeight*d;
    if(p.fineWeight!=p.coarseWeight) {
        float m=(column3(fine,w,h,max(0,x-1),y)+4*column3(fine,w,h,x,y)
                +column3(fine,w,h,min(w-1,x+1),y))/6.f;
        band+=(p.fineWeight-p.coarseWeight)*(v-m);
    }
    float previous=p.parent?expandBand(parent,nw,nh,x,y):0.f;
    residualOut[i]=previous+band/(1.f+.7f*d*d);
}
#endif
#if !defined(ORIGIN_HLSL) || defined(PASS_combine)
#ifdef ORIGIN_HLSL
StructuredBuffer<MaskParams> settings : register(t0);
StructuredBuffer<float> ev : register(t1);
StructuredBuffer<float> dark : register(t2);
StructuredBuffer<float> light : register(t3);
StructuredBuffer<float> detail : register(t4);
RWStructuredBuffer<float> gain : register(u0);
[numthreads(256,1,1)]
void combine(uint3 threadId : SV_DispatchThreadID) {
    MaskParams p=settings[0];
    uint i=threadId.x+65536*threadId.y;
#else
kernel void combine(constant MaskParams &p [[buffer(0)]],device const float *ev [[buffer(1)]],
                    device const float *dark [[buffer(2)]],device const float *light [[buffer(3)]],
                    device const float *detail [[buffer(4)]],
                    device float *gain [[buffer(5)]],uint i [[thread_position_in_grid]]) {
#endif
    if(i>=uint(p.count))return;
    float stops=p.eq?clamp(detail[i],-1.5f,1.5f):0.f;
    if(p.dark!=0 || p.light!=0) {
        float s=p.dark!=0?p.dark*smoothstep(0.f,p.darkWidth,-dark[i]):0;
        float t=p.light!=0?p.light*smoothstep(0.f,p.lightWidth,light[i]):0;
        stops+=(s+t)*smoothstep(-10.f,-6.f,ev[i]);
    }
    gain[i]=exp2(stops);
#ifdef ORIGIN_HLSL
    if(!isfinite(gain[i]))InterlockedOr(status[0],1u);
#endif
}
#endif
#endif
#undef FLOAT_INPUT
#undef PAIR_INPUT
