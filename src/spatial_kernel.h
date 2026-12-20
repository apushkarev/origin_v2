// Shared layout for the scene-referred spatial stages.
#ifndef __METAL_VERSION__
#pragma once
namespace origin {
#endif
struct GuideParams {
    int width,height,local,eq;
    float correction[9],exposure,pivot,contrast,rgb;
};
struct BoxParams { int w,h,r,pass; };
struct BandParams { int w,h,parent; float small,large; };
struct MaskParams {
    int count,eq,surface;
    float dark,light,darkWidth,lightWidth;
};
enum { kRows=32 };
#ifndef __METAL_VERSION__
}
#else
#include <metal_stdlib>
using namespace metal;
inline float transform(constant const float *m,float3 v) {
    return m[0]*v.r+m[1]*v.g+m[2]*v.b;
}
kernel void guides(constant GuideParams &p [[buffer(0)]],
                   device const packed_float3 *rgb [[buffer(1)]],
                   device float *ev [[buffer(2)]],device float *logY [[buffer(3)]],
                   uint i [[thread_position_in_grid]]) {
    if(i>=uint(p.width*p.height))return;
    float3 input=rgb[i];
    float3 v=float3(transform(p.correction,input),transform(p.correction+3,input),
                    transform(p.correction+6,input));
    const float3 y=float3(.2722287168f,.6740817658f,.0536895174f);
    if(p.eq)logY[i]=log2(max(dot(v,y),0x1p-16f));
    if(!p.local)return;
    if(p.rgb!=1.f) {
        float3 s=log2(max(abs(v)*p.exposure/p.pivot,float3(0x1p-24f)));
        v*=exp2(4.f*(p.rgb-1.f)*tanh(s*.25f));
    }
    float luma=dot(y,v)*p.exposure;
    float offset=4.f*(p.contrast-1.f)*tanh(.25f*log2(max(luma/p.pivot,0x1p-24f)));
    ev[i]=luma>0?max(-20.f,log2(luma/.18f)+offset):-20.f;
}

// Transpose between axes. A fresh sum for each short segment limits drift.
// The first pair of passes fits the local model, the second averages it.
inline float2 readMoment(device const float *ev,device const float2 *src,int i,int pass) {
    if(pass)return src[i];
    float v=ev[i];
    return float2(v,v*v);
}
kernel void guidedBox(constant BoxParams &p [[buffer(0)]],device const float *ev [[buffer(1)]],
                      device const float2 *src [[buffer(2)]],device float2 *dst [[buffer(3)]],
                      device float *base [[buffer(4)]],uint id [[thread_position_in_grid]]) {
    int w=(p.pass&1)?p.h:p.w,h=(p.pass&1)?p.w:p.h;
    int x=id%w,first=(id/w)*kRows;
    if(first>=h)return;
    float2 sum=0;
    for(int y=first-p.r;y<=first+p.r;++y)
        sum+=readMoment(ev,src,clamp(y,0,h-1)*w+x,p.pass);
    for(int y=first;y<min(h,first+kRows);++y) {
        int index=x*h+y;
        float2 v=sum/float(2*p.r+1);
        if(p.pass==1) {
            float variance=max(0.f,v.y-v.x*v.x);
            float eps=.55f*.55f,u=variance/eps;
            float a=variance/(variance+eps/(1.f+u*u));
            v=float2(a,(1.f-a)*v.x);
        }
        if(p.pass==3)base[index]=v.x*ev[index]+v.y;
        else dst[index]=v;
        sum+=readMoment(ev,src,min(h-1,y+p.r+1)*w+x,p.pass)
            -readMoment(ev,src,max(0,y-p.r)*w+x,p.pass);
    }
}

// The CPU switches to a range histogram above radius 16. Keep that branch
// separate so a different approximation cannot change the look.
kernel void surfaceBox(constant BoxParams &p [[buffer(0)]],device const float *ev [[buffer(1)]],
                       device float *base [[buffer(2)]],uint i [[thread_position_in_grid]]) {
    if(i>=uint(p.w*p.h))return;
    int x=i%p.w,y=i/p.w;
    float c=ev[i],mass=0,delta=0;
    for(int a=y-p.r;a<=y+p.r;++a) {
        int row=clamp(a,0,p.h-1)*p.w;
        for(int b=x-p.r;b<=x+p.r;++b) {
            float d=ev[row+clamp(b,0,p.w-1)]-c;
            float wt=max(0.f,1.10f-abs(d));
            mass+=wt;delta+=wt*d;
        }
    }
    base[i]=c+delta/mass;
}

inline float column5(device const float *input,int w,int h,int x,int y) {
    return (input[max(0,y-2)*w+x]+4*input[max(0,y-1)*w+x]+6*input[y*w+x]
        +4*input[min(h-1,y+1)*w+x]+input[min(h-1,y+2)*w+x])/16.f;
}
kernel void reduceBand(constant BandParams &p [[buffer(0)]],device const float *src [[buffer(1)]],
                       device float *dst [[buffer(2)]],uint i [[thread_position_in_grid]]) {
    int w=p.w,h=p.h,nw=(w+1)/2;
    if(i>=uint(nw*((h+1)/2)))return;
    int x=2*(i%nw),y=2*(i/nw);
    dst[i]=(column5(src,w,h,max(0,x-2),y)+4*column5(src,w,h,max(0,x-1),y)
        +6*column5(src,w,h,x,y)+4*column5(src,w,h,min(w-1,x+1),y)
        +column5(src,w,h,min(w-1,x+2),y))/16.f;
}
inline float expandBand(device const float *src,int w,int h,int x,int y) {
    int left=x/2,right=min(w-1,left+1),top=(y/2)*w,bottom=min(h-1,y/2+1)*w;
    float a=src[top+left],b=src[bottom+left];
    if(x&1) {a=.5f*(a+src[top+right]);b=.5f*(b+src[bottom+right]);}
    return y&1?.5f*(a+b):a;
}
inline float column3(device const float *input,int w,int h,int x,int y) {
    return (input[max(y-1,0)*w+x]+4*input[y*w+x]+input[min(h-1,y+1)*w+x])/6.f;
}
kernel void residual(constant BandParams &p [[buffer(0)]],device const float *fine [[buffer(1)]],
                     device const float *coarse [[buffer(2)]],device const float *parent [[buffer(3)]],
                     device float *out [[buffer(4)]],uint i [[thread_position_in_grid]]) {
    int w=p.w,h=p.h,nw=(w+1)/2,nh=(h+1)/2;
    if(i>=uint(w*h))return;
    int x=i%w,y=i/w;
    float v=fine[i],d=v-expandBand(coarse,nw,nh,x,y),band=p.large*d;
    if(p.small!=p.large) {
        float m=(column3(fine,w,h,max(0,x-1),y)+4*column3(fine,w,h,x,y)
                +column3(fine,w,h,min(w-1,x+1),y))/6.f;
        band+=(p.small-p.large)*(v-m);
    }
    float previous=p.parent?expandBand(parent,nw,nh,x,y):0.f;
    out[i]=previous+band/(1.f+.7f*d*d);
}
kernel void combine(constant MaskParams &p [[buffer(0)]],device const float *ev [[buffer(1)]],
                    device const float *dark [[buffer(2)]],device const float *light [[buffer(3)]],
                    device const float *detail [[buffer(4)]],device const float *surface [[buffer(5)]],
                    device float *gain [[buffer(6)]],uint i [[thread_position_in_grid]]) {
    if(i>=uint(p.count))return;
    float stops=p.eq?clamp(detail[i],-1.5f,1.5f):0.f;
    if(p.dark!=0 || p.light!=0) {
        float s=p.dark!=0?p.dark*smoothstep(0.f,p.darkWidth,-dark[i]):0;
        float t=p.light!=0?p.light*smoothstep(0.f,p.lightWidth,light[i]):0;
        stops+=(s+t)*smoothstep(-10.f,-6.f,ev[i]);
    }
    gain[i]=exp2(stops)*(p.surface?surface[i]:1.f);
}
#endif
