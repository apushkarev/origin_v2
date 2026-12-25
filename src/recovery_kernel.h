// Camera-linear highlight repair shared by CPU and Metal.
#ifdef __METAL_VERSION__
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

// Only the original, unclipped neighbors can supply evidence of color.
// Compare both surviving channels, with bounded support over a 9x9 window.
template<typename Sample>
inline Real guidedValue(RGB v,int c,RGB start,Real fallback,Sample sample) {
    int a=(c+1)%3,b=(c+2)%3;
    Real total=v[a]+v[b];
    if(total<=.02f)return fallback;
    Real confidence=1-smooth(.80f,1,max(v[a]/start[a],v[b]/start[b]));
    if(confidence<=0)return fallback;
    Real weight=0,sum=0;
    for(int y=-4;y<=4;++y)for(int x=-4;x<=4;++x) {
        if(x==0 && y==0)continue;
        RGB ref=sample(x,y);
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
inline RGB recover(RGB v,unsigned mask,RGB wb,RGB start,bool guided,Sample sample) {
    RGB balanced=v*wb;
    if(mask==7) {
        // Fully clipped. Retain a neutral lower bound without adding texture.
        Real peak=max(balanced.x,max(balanced.y,balanced.z));
        return {peak/wb.x,peak/wb.y,peak/wb.z};
    }
    // A Bayer flag covers every pixel that borrowed even one saturated
    // site. Keep the dark side of an edge intact when the interpolated
    // value is well below white. A clipped Linear DNG channel is >= 1.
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
        if(guided && mask==(1u<<c))value=guidedValue(v,c,start,value,sample);
        result[c]=v[c]+loss[c]*(value-v[c]);
    }
    return result;
}
}
