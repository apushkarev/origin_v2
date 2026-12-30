// Camera-linear highlight repair shared by CPU, Metal and Direct3D.
#ifdef ORIGIN_HLSL
namespace highlight {
typedef float3 RGB;
typedef float Real;
#elif defined(__METAL_VERSION__)
#include <metal_stdlib>
using namespace metal;
namespace highlight {
using RGB=float3;
using Real=float;
#else
#pragma once
#include "profile.h"
#include <algorithm>
#include <cmath>
namespace origin::highlight {
using RGB=Vec;
using Real=double;
using std::min, std::max, std::abs;
#endif

inline Real smooth(Real lo,Real hi,Real x) {
    Real t=min(Real(1),max(Real(0),(x-lo)/(hi-lo)));
    return t*t*(3-2*t);
}

// For a verified DxO plateau, quantization leaves holes even one level
// below the maximum. Include only the roll-in in the repair, not in the
// original mask used for diagnostics, white balance sampling and counts.
inline unsigned int shoulderMask(RGB v,RGB start) {
    return (v.x>start.x?1u:0u)|(v.y>start.y?2u:0u)|(v.z>start.z?4u:0u);
}

// Ratios are in unbalanced sensor space, relative to the last channel
// to saturate. Leave every surviving channel and the original flags intact.
#ifdef ORIGIN_HLSL
static const int pitch=8;
#else
enum : int { pitch=8 };
#endif
// Interpolate the low resolution map in upright photo coordinates. Never
// borrow a missing tile from outside the component or from another source.
#ifdef ORIGIN_HLSL
inline RGB rimColor(StructuredBuffer<float> map,int cols,int rows,int x,int y) {
#elif defined(__METAL_VERSION__)
inline RGB rimColor(device const float *map,int cols,int rows,int x,int y) {
#else
inline RGB rimColor(const float *map,int cols,int rows,int x,int y) {
#endif
    int u=x/pitch,v=y/pitch;
    int i=3*(v*cols+u);
    RGB ratio={0,0,0};
    if(!map[i])return ratio;
    RGB base={map[i],map[i+1],map[i+2]};
    Real dx=(Real(x%pitch)+.5f)/Real(pitch)-.5f,dy=(Real(y%pitch)+.5f)/Real(pitch)-.5f;
    int a=u+(dx<0?-1:1),b=v+(dy<0?-1:1);
    if(a<0 || a>=cols)a=u;
    if(b<0 || b>=rows)b=v;
    for(int j=0;j<4;++j) {
        int q=3*((j&2?b:v)*cols+(j&1?a:u));
        RGB ref={map[q],map[q+1],map[q+2]};
        Real w=(j&1?abs(dx):1-abs(dx))*(j&2?abs(dy):1-abs(dy));
        ratio=ratio+(ref.x>0?ref:base)*w;
    }
    return ratio;
}
inline RGB fromRim(RGB v,unsigned int mask,RGB start,RGB ratio) {
    int last=ratio.x<ratio.y?0:1;
    if(ratio.z<ratio[last])last=2;
    int a=(last+1)%3,b=(last+2)%3;
    Real confidence=smooth(.70f,.90f,min(v[a]/start[a],v[b]/start[b]));
    // The last measured value is also a lower bound in the saturated core.
    // Holding that boundary estimate avoids a hard switch to white.
    RGB result=v;
    for(int c=0;c<3;++c)if(c!=last && (mask&(1u<<c))) {
        Real end=min(start[c]+.05f,Real(1));
        Real weight=smooth(end-.05f,end,v[c])*confidence;
        Real projected=ratio[c]*v[last];
        weight*=smooth(end,end*Real(1.08f),projected);
        result[c]+=weight*max(Real(0),projected-v[c]);
    }
    return result;
}

// Only the original, unclipped neighbors can supply evidence of color.
// Compare both surviving channels, with bounded support over a 9x9 window.
template<typename Sample>
inline Real guidedValue(RGB v,int c,RGB start,Real fallback,Sample neighbor) {
    int a=(c+1)%3,b=(c+2)%3;
    Real total=v[a]+v[b];
    if(total<=.02f)return fallback;
    Real confidence=1-smooth(.80f,1,max(v[a]/start[a],v[b]/start[b]));
    if(confidence<=0)return fallback;
    Real weight=0,sum=0;
    for(int y=-4;y<=4;++y)for(int x=-4;x<=4;++x) {
        if(x==0 && y==0)continue;
#ifdef ORIGIN_HLSL
        RGB ref=neighbor.fetch(x,y);
#else
        RGB ref=neighbor(x,y);
#endif
        Real d=ref[a]+ref[b];
        if(d<=.02f)continue;
        Real level=min(total,d)/max(total,d);
        Real hue=abs(v[a]/total-ref[a]/d);
        Real w=smooth(.18f,.50f,level)*(1-smooth(.025f,.10f,hue))/(1+.25f*(x*x+y*y));
        // A donor that predicts less than was already recorded is suspect.
        Real prediction=ref[c]*total/d;
        w*=smooth(.7f,.95f,prediction/max(v[c],Real(.01f)));
        sum+=w*max(v[c],min(Real(4),prediction));
        weight+=w;
    }
    // Normalizing a single weak match used to give it the entire vote.
    if(weight<=1)return fallback;
    return fallback+(sum/weight-fallback)*(confidence*smooth(1,7,weight));
}

template<typename Sample>
inline RGB recover(RGB v,unsigned int mask,RGB wb,RGB start,bool guided,Sample neighbor) {
    RGB balanced=v*wb;
    if(mask==7) {
        // Fully clipped. Retain a neutral lower bound without adding texture.
        Real peak=max(balanced.x,max(balanced.y,balanced.z));
        RGB neutral={peak/wb.x,peak/wb.y,peak/wb.z};
        return neutral;
    }
    // A Bayer flag covers every pixel that borrowed even one saturated
    // site. Keep the dark side of an edge intact when the interpolated
    // value is well below white. A DxO file can have a lower endpoint.
    RGB loss={0,0,0};
    for(int c=0;c<3;++c)if(mask&(1u<<c)) {
        Real end=min(start[c]+.05f,Real(1));
        loss[c]=smooth(end-.05f,end,v[c]);
    }
    RGB result=v;
    for(int c=0;c<3;++c)if(loss[c]>0) {
        int a=(c+1)%3,b=(c+2)%3;
        // With two survivors, their WB mean minimizes the squared channel
        // differences. A second clipped value is still a lower bound. If
        // it was the lower of the two, ease up to the last survivor.
        int lower=balanced[a]<balanced[b]?a:b;
        Real light=(balanced[a]+balanced[b]+loss[lower]*abs(balanced[a]-balanced[b]))*.5f;
        Real value=max(v[c],light/wb[c]);
        if(guided && mask==(1u<<c))value=guidedValue(v,c,start,value,neighbor);
        result[c]=v[c]+loss[c]*(value-v[c]);
    }
    return result;
}
}
