#include <metal_stdlib>
using namespace metal;
struct Settings {int w,h,r;};
constant int chunk=32;

// Guarded Guided study settings. The input is log2(Y/0.18).
inline float exposure(float center,float base) {
    return exp2(.8f*(smoothstep(0.f,4.f,-base)-smoothstep(0.f,4.f,base))*smoothstep(-10.f,-6.f,center));
}

inline float2 readPair(device const float *ev,device const float2 *pairs,int i,int pass) {
    if(pass==0) {
        float x=ev[i];
        return float2(x,x*x);
    }
    return pairs[i];
}

kernel void box(device const float *ev [[buffer(0)]],device float *out [[buffer(1)]],
                constant Settings &s [[buffer(2)]],device const float2 *src [[buffer(3)]],
                device float2 *dst [[buffer(4)]],constant int &pass [[buffer(5)]],
                uint tid [[thread_position_in_grid]]) {
    const bool odd=pass%2;
    const int w=odd?s.h:s.w,h=odd?s.w:s.h;
    int x=tid%w,first=(tid/w)*chunk;
    if(first>=h)return;
    float2 sum=0;
    for(int y=first-s.r;y<=first+s.r;++y)
        sum+=readPair(ev,src,clamp(y,0,h-1)*w+x,pass);
    for(int y=first;y<min(h,first+chunk);++y) {
        int i=x*h+y;
        float2 value=sum/float(2*s.r+1);
        if(pass==1) {
            float v=max(0.f,value.y-value.x*value.x);
            float eps=.55f*.55f,u=v/eps;
            float a=v/(v+eps/(1+u*u));
            value=float2(a,(1.f-a)*value.x);
        }
        if(pass==3)out[i]=exposure(ev[i],ev[i]*value.x+value.y);
        else dst[i]=value;
        sum+=readPair(ev,src,min(h-1,y+s.r+1)*w+x,pass)
            -readPair(ev,src,max(0,y-s.r)*w+x,pass);
    }
}
