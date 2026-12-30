// One invocation reconstructs a preview pixel in unbalanced camera space.
// Sensor bounds (with the CFA halo) and oriented crop bounds are distinct.
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
#pragma once
#include "geometry.h"
#include <algorithm>
#include <cmath>
namespace origin {
using std::floor;
#elif defined(__METAL_VERSION__)
#include <metal_stdlib>
using namespace metal;
#endif
// Work from absolute pixel centres, even when reconstructing a single strip.
// Cubic interpolation at native resolution, stratified linear samples at Fit.
struct Projection {
    float ax,ay,p,bx,by,q,scale;
    float cx,cy,dx,dy,sx,sy;
    int nx,ny;
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
    static Projection make(const GeometryMap &m,QSize raster) {
        float cx=m.source.width()*.5f,cy=m.source.height()*.5f;
        float sx=float(m.frame.width())/raster.width(),sy=float(m.frame.height())/raster.height();
        return {float(m.ax),float(m.ay),float(m.p),float(m.bx),float(m.by),float(m.q),float(m.scale),
                cx,cy,m.frame.x()-cx,m.frame.y()-cy,sx,sy,
                std::clamp(qRound(sx),1,8),std::clamp(qRound(sy),1,8)};
    }
#endif
};
struct Interpolation {
    int from,n;
    float weights[4];
};
inline Interpolation taps(float pos,bool cubic) {
    int i=int(floor(pos));
    float t=pos-i;
    if(!cubic) {
        Interpolation pair={i,2,{1-t,t,0,0}};
        return pair;
    }
    Interpolation support={i-1,4,{-.5f*t*(1-t)*(1-t),1+t*t*(1.5f*t-2.5f),
                   .5f*t*(1+t*(4-3*t)),-.5f*t*t*(1-t)}};
    return support;
}
inline Interpolation projected(float x,float y,int i,int j,Projection m,bool horizontal) {
    float u=m.dx+(x+(i+.5f)/m.nx)*m.sx;
    float v=m.dy+(y+(j+.5f)/m.ny)*m.sy;
    float d=m.scale+m.p*u+m.q*v;
    float pos=horizontal?m.cx+(m.ax*u+m.bx*v)/d:m.cy+(m.ay*u+m.by*v)/d;
    return taps(pos-.5f,m.nx==1 && m.ny==1);
}
struct SensorParams {
    int width,height,left,top,cropW,cropH,orientation,isLinear;
    int nativeW,nativeH,rasterW,rasterH,x,y,w,h,quarter,recovery;
    int offsetX,offsetY,frameW,frameH,warp,turns,hintCols,hintRows;
    Projection projection;
    int black[4],limit[4],channel[4];
    float normalizer,wb[3],clipStart[3];
};
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
}
#else
#ifdef ORIGIN_HLSL
#define SENSOR_PARAMS SensorParams
#define SENSOR_RAW ByteAddressBuffer
#define SENSOR_FLAGS ByteAddressBuffer
#define SENSOR_HINTS StructuredBuffer<float>
#define SENSOR_HITS inout uint
// Packed little-endian LibRaw samples and per-site clipping bits. The
// uploader pads the final word without extending the visible sensor.
inline int rawAt(SENSOR_RAW raw,int i) {
    return int((raw.Load((i>>1)*4)>>((i&1)*16))&65535u);
}
inline uint flagAt(SENSOR_FLAGS flags,int i) {
    return (flags.Load((i>>2)*4)>>((i&3)*8))&255u;
}
StructuredBuffer<SensorParams> settings : register(t0);
SENSOR_RAW samples : register(t1);
SENSOR_FLAGS clipping : register(t2);
SENSOR_HINTS ratios : register(t3);
#else
#define SENSOR_PARAMS constant SensorParams &
#define SENSOR_RAW device const ushort *
#define SENSOR_FLAGS device const uchar *
#define SENSOR_HINTS device const float *
#define SENSOR_HITS thread uint &
inline int rawAt(SENSOR_RAW raw,int i) {return int(raw[i]);}
inline uint flagAt(SENSOR_FLAGS flags,int i) {return flags[i];}
#endif
inline int site(int2 v) {return ((v.y&1)<<1)+(v.x&1);}
inline int2 upright(int2 xy,SENSOR_PARAMS p) {
    // Undo the edit before applying the camera orientation, as in GeometryMap::unrotate.
    if(p.turns==1)xy=int2(xy.y,p.nativeW-1-xy.x);
    else if(p.turns==2)xy=int2(p.nativeW-1,p.nativeH-1)-xy;
    else if(p.turns==3)xy=int2(p.nativeH-1-xy.y,xy.x);
    return xy;
}
inline int2 position(int2 xy,SENSOR_PARAMS p) {
    xy=upright(xy,p);
    if(p.orientation>=5)xy=xy.yx;
    if(p.orientation&1)xy.x=p.cropW-1-xy.x;
    if(p.orientation&2)xy.y=p.cropH-1-xy.y;
    return xy+int2(p.left,p.top);
}

inline float donor(int2 xy,int2 delta,SENSOR_PARAMS p,
                   SENSOR_RAW raw,SENSOR_FLAGS flags,SENSOR_HITS mask) {
    int2 q=xy+delta;
    if(q.x<0 || q.x>=p.width)q.x=xy.x-delta.x;
    if(q.y<0 || q.y>=p.height)q.y=xy.y-delta.y;
    int i=q.y*p.width+q.x;
    mask|=flagAt(flags,i);
    return float(rawAt(raw,i)-p.black[site(q)]);
}
inline float3 camera(int2 pixel,SENSOR_PARAMS p,SENSOR_RAW raw,
                     SENSOR_FLAGS flags,SENSOR_HITS mask) {
    int2 q=position(pixel,p);
    int i=q.y*p.width+q.x;
    mask=flagAt(flags,i);
    if(p.isLinear) {
        float3 v;
        for(int c=0;c<3;c++)v[c]=float(rawAt(raw,3*i+c)-p.black[c])/float(p.limit[c]-p.black[c]);
        return v;
    }
    float center=float(rawAt(raw,i)-p.black[site(q)]);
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

struct Neighborhood {
    int2 pixel;
#ifdef ORIGIN_HLSL
    float3 fetch(int x,int y) {
        SensorParams p=settings[0];
        int2 q=pixel+int2(x,y);
        if(any(q<0) || any(q>=int2(p.nativeW,p.nativeH)))return 0;
        uint bad=0;
        float3 ref=camera(q,p,samples,clipping,bad);
        return bad?0:ref;
    }
#else
    constant SensorParams *p;
    SENSOR_RAW raw;
    SENSOR_FLAGS flags;

    float3 operator()(int x,int y) const {
        int2 q=pixel+int2(x,y);
        if(any(q<0) || any(q>=int2(p->nativeW,p->nativeH)))return float3(0);
        uint bad=0;
        float3 ref=camera(q,*p,raw,flags,bad);
        return bad?float3(0):ref;
    }
#endif
};
#ifdef ORIGIN_HLSL
#include "recovery_kernel.h"
#endif

inline float3 sampleAt(int2 pixel,SENSOR_PARAMS p,SENSOR_RAW raw,
                       SENSOR_FLAGS flags,SENSOR_HINTS hints,SENSOR_HITS hits) {
    uint mask=0;
    float3 sensor=camera(pixel,p,raw,flags,mask);
    hits|=mask;
    if(!p.recovery)return sensor;
    float3 start=float3(p.clipStart[0],p.clipStart[1],p.clipStart[2]);
    if(p.isLinear && start.x<1)mask=highlight::shoulderMask(sensor,start);
    if(!mask)return sensor;
    float3 wb=float3(p.wb[0],p.wb[1],p.wb[2]);
    if(p.hintCols) {
        int2 ij=upright(pixel,p);
        float3 k=highlight::rimColor(hints,p.hintCols,p.hintRows,ij.x,ij.y);
        if(k.x>0)return highlight::fromRim(sensor,mask,start,k);
    }
#ifdef ORIGIN_HLSL
    Neighborhood neighborhood={pixel};
#else
    Neighborhood neighborhood={pixel,&p,raw,flags};
#endif
    return highlight::recover(sensor,mask,wb,start,p.recovery==2,neighborhood);
}

struct Footprint {
    int first,last;
    float left,right;
};
inline Footprint footprint(uint x,uint n,uint size) {
    uint a=x*n,b=a+n-1;
    Footprint f={int(a/size),int(b/size),float(size-a%size)/size,float(b%size+1)/size};
    return f;
}
inline float weight(Footprint f,int x) {
    return x==f.first?f.left:x==f.last?f.right:1.f;
}

inline float3 reconstructAt(int2 pixel,SENSOR_PARAMS p,SENSOR_RAW raw,SENSOR_FLAGS flags,
                            SENSOR_HINTS hints,SENSOR_HITS hits) {
    float3 rgb=0;
    int2 offset=int2(p.offsetX,p.offsetY);
    if(p.warp) {
        Projection m=p.projection;
        for(int j=0;j<m.ny;j++)for(int i=0;i<m.nx;i++) {
            Interpolation u=projected(pixel.x,pixel.y,i,j,m,true);
            Interpolation v=projected(pixel.x,pixel.y,i,j,m,false);
            for(int y=0;y<v.n;y++)for(int x=0;x<u.n;x++) {
                float weight=u.weights[x]*v.weights[y];
                if(weight==0)continue;
                int2 xy=clamp(int2(u.from+x,v.from+y),int2(0,0),int2(p.nativeW-1,p.nativeH-1));
                rgb+=sampleAt(xy,p,raw,flags,hints,hits)*weight;
            }
        }
        rgb/=float(m.nx*m.ny);
    }
    else if(p.frameW==p.rasterW && p.frameH==p.rasterH)rgb=sampleAt(pixel+offset,p,raw,flags,hints,hits);
    else if(p.quarter && !p.isLinear) {
        // Four 2x2 cells. Use the actual CFA sites, recovering only lost sites.
        for(int y=0;y<4;y++)for(int x=0;x<4;x++) {
            int2 xy=offset+4*pixel+int2(x,y);
            int2 q=position(xy,p);
            int i=q.y*p.width+q.x,k=site(q),c=p.channel[k];
            if(flagAt(flags,i) && p.recovery)rgb[c]+=sampleAt(xy,p,raw,flags,hints,hits)[c]*p.normalizer;
            else {
                hits|=flagAt(flags,i);
                rgb[c]+=float(rawAt(raw,i)-p.black[k]);
            }
        }
        rgb=rgb*float3(.25f,.125f,.25f)/p.normalizer;
    } else {
        // The boundaries use global integer coordinates to make adjacent
        // tiles agree at fractional Fit and zoom scales.
        Footprint u=footprint(pixel.x,p.frameW,p.rasterW);
        Footprint v=footprint(pixel.y,p.frameH,p.rasterH);
        for(int y=v.first;y<=v.last;y++) {
            float3 row=0;
            for(int x=u.first;x<=u.last;x++)
                row+=sampleAt(offset+int2(x,y),p,raw,flags,hints,hits)*weight(u,x);
            rgb+=row*weight(v,y);
        }
        rgb*=(float(p.rasterW)/p.frameW)*(float(p.rasterH)/p.frameH);
    }
    return rgb;
}
#ifdef __METAL_VERSION__
kernel void reconstruct(SENSOR_PARAMS p [[buffer(0)]],
                        SENSOR_RAW raw [[buffer(1)]],SENSOR_FLAGS flags [[buffer(2)]],
                        device packed_float3 *sensor [[buffer(3)]],device uchar *overlay [[buffer(4)]],
                        SENSOR_HINTS hints [[buffer(5)]],
                        uint tid [[thread_position_in_grid]]) {
    if(tid>=uint(p.w*p.h))return;
    int2 pixel=int2(p.x+int(tid%p.w),p.y+int(tid/p.w));
    uint hits=0;
    sensor[tid]=packed_float3(reconstructAt(pixel,p,raw,flags,hints,hits));
    overlay[tid]=hits?255:0;
}
#endif
#undef SENSOR_PARAMS
#undef SENSOR_RAW
#undef SENSOR_FLAGS
#undef SENSOR_HINTS
#undef SENSOR_HITS
#endif
