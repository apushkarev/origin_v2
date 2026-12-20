// One invocation reconstructs a preview pixel in unbalanced camera space.
// Sensor bounds (with the CFA halo) and oriented crop bounds are distinct.
#ifndef __METAL_VERSION__
#pragma once
namespace origin {
#endif
struct SensorParams {
    int width,height,left,top,cropW,cropH,orientation,linear;
    int nativeW,nativeH,rasterW,rasterH,x,y,w,h,quarter,recovery;
    int black[4],limit[4],channel[4];
    float normalizer,wb[3];
};
#ifndef __METAL_VERSION__
}
#else
#include <metal_stdlib>
using namespace metal;

inline int site(int2 v) {return ((v.y&1)<<1)+(v.x&1);}
inline int2 position(int2 xy,constant SensorParams &p) {
    if(p.orientation>=5)xy=xy.yx;
    if(p.orientation&1)xy.x=p.cropW-1-xy.x;
    if(p.orientation&2)xy.y=p.cropH-1-xy.y;
    return xy+int2(p.left,p.top);
}

inline float donor(int2 xy,int2 delta,constant SensorParams &p,
                   device const ushort *raw,device const uchar *flags,thread uint &mask) {
    int2 q=xy+delta;
    if(q.x<0 || q.x>=p.width)q.x=xy.x-delta.x;
    if(q.y<0 || q.y>=p.height)q.y=xy.y-delta.y;
    int i=q.y*p.width+q.x;
    mask|=flags[i];
    return float(int(raw[i])-p.black[site(q)]);
}
inline float3 camera(int2 point,constant SensorParams &p,device const ushort *raw,
                     device const uchar *flags,thread uint &mask) {
    int2 q=position(point,p);
    int i=q.y*p.width+q.x;
    mask=flags[i];
    if(p.linear) {
        float3 v;
        for(int c=0;c<3;c++)v[c]=float(int(raw[3*i+c])-p.black[c])/float(p.limit[c]-p.black[c]);
        return v;
    }
    float center=float(int(raw[i])-p.black[site(q)]);
    float lr=.5f*(donor(q,int2(-1,0),p,raw,flags,mask)+donor(q,int2(1,0),p,raw,flags,mask));
    float ud=.5f*(donor(q,int2(0,-1),p,raw,flags,mask)+donor(q,int2(0,1),p,raw,flags,mask));
    int c=p.channel[site(q)];
    float3 value;
    if(c==1)value=p.channel[site(q)^1]==0?float3(lr,center,ud):float3(ud,center,lr);
    else {
        float opposite=.25f*(donor(q,int2(-1,-1),p,raw,flags,mask)+donor(q,int2(-1,1),p,raw,flags,mask)
                            +donor(q,int2(1,-1),p,raw,flags,mask)+donor(q,int2(1,1),p,raw,flags,mask));
        float green=.5f*(lr+ud);
        value=c==2?float3(opposite,green,center):float3(center,green,opposite);
    }
    return value/p.normalizer;
}

// Search the same rings and intact guide channel as RawPhoto::recover.
// Donors stay in the original camera data and never use another estimate.
inline float3 sampleAt(int2 point,constant SensorParams &p,device const ushort *raw,
                       device const uchar *flags,thread uint &hits) {
    uint mask;
    float3 sensor=camera(point,p,raw,flags,mask);
    hits|=mask;
    if(!mask || !p.recovery)return sensor;
    float3 wb=float3(p.wb[0],p.wb[1],p.wb[2]);
    if(mask==7) {
        float3 v=sensor*wb;
        return max(v.r,max(v.g,v.b))/wb;
    }
    int guide=-1;
    for(int c=0;c<3;c++)if(!(mask&(1u<<c)) && (guide<0 || sensor[c]>sensor[guide]))guide=c;
    if(guide<0 || sensor[guide]<.01f)return sensor;
    float light=sensor[guide]*wb[guide];
    for(int c=0;c<3;c++)if(!(mask&(1u<<c)))light=max(light,sensor[c]*wb[c]);
    float3 estimate=light/wb;
    if(p.recovery==2) {
        float3 sum=0;
        float weight=0;
        for(int r=1;r<=32 && weight<2;r*=2) {
            for(int y=-r;y<=r;y+=r)for(int x=-r;x<=r;x+=r) {
                int2 q=point+int2(x,y);
                if((!x && !y) || any(q<0) || any(q>=int2(p.nativeW,p.nativeH)))continue;
                uint bad;
                float3 ref=camera(q,p,raw,flags,bad);
                if(bad || ref[guide]<.1f*sensor[guide])continue;
                float d=ref[guide]/sensor[guide]-1.f;
                float w=1.f/(1.f+8.f*d*d);
                sum+=ref*(w*sensor[guide]/ref[guide]);
                weight+=w;
            }
        }
        if(weight>0) {
            float trust=saturate((.99f-sensor[guide])/.24f);
            estimate=estimate*(1.f-trust)+sum*(trust/weight);
        }
    }
    for(int c=0;c<3;c++)if(mask&(1u<<c))
        sensor[c]=max(sensor[c],min(estimate[c],p.recovery==2?4.f:2.f));
    return sensor;
}

struct Footprint {
    int first,last;
    float left,right;
};
inline Footprint footprint(uint x,uint n,uint size) {
    uint a=x*n,b=a+n-1;
    return {int(a/size),int(b/size),float(size-a%size)/size,float(b%size+1)/size};
}
inline float weight(Footprint f,int x) {
    return x==f.first?f.left:x==f.last?f.right:1.f;
}

kernel void reconstruct(constant SensorParams &p [[buffer(0)]],
                        device const ushort *raw [[buffer(1)]],device const uchar *flags [[buffer(2)]],
                        device packed_float3 *sensor [[buffer(3)]],device uchar *overlay [[buffer(4)]],
                        uint tid [[thread_position_in_grid]]) {
    if(tid>=uint(p.w*p.h))return;
    int2 point=int2(p.x+int(tid%p.w),p.y+int(tid/p.w));
    uint hits=0;
    float3 rgb=0;
    if(p.nativeW==p.rasterW && p.nativeH==p.rasterH)rgb=sampleAt(point,p,raw,flags,hits);
    else if(p.quarter && !p.linear) {
        // Four 2x2 cells. Use the actual CFA sites, recovering only lost sites.
        for(int y=0;y<4;y++)for(int x=0;x<4;x++) {
            int2 xy=4*point+int2(x,y);
            int2 q=position(xy,p);
            int i=q.y*p.width+q.x,k=site(q),c=p.channel[k];
            if(flags[i] && p.recovery)rgb[c]+=sampleAt(xy,p,raw,flags,hits)[c]*p.normalizer;
            else {
                hits|=flags[i];
                rgb[c]+=float(int(raw[i])-p.black[k]);
            }
        }
        rgb=rgb*float3(.25f,.125f,.25f)/p.normalizer;
    } else {
        // The boundaries use global integer coordinates to make adjacent
        // tiles agree at fractional Fit and zoom scales.
        Footprint u=footprint(point.x,p.nativeW,p.rasterW);
        Footprint v=footprint(point.y,p.nativeH,p.rasterH);
        for(int y=v.first;y<=v.last;y++) {
            float3 row=0;
            for(int x=u.first;x<=u.last;x++)
                row+=sampleAt(int2(x,y),p,raw,flags,hits)*weight(u,x);
            rgb+=row*weight(v,y);
        }
        rgb*=(float(p.rasterW)/p.nativeW)*(float(p.rasterH)/p.nativeH);
    }
    overlay[tid]=hits?255:0;
    sensor[tid]=packed_float3(rgb);
}
#endif
