// OpenDRT v1.1.0 Standard, by Jed Smith. GNU GPL v3.
// Derived from the Trichromate NumPy port of OpenDRT.dctl.
// https://github.com/jedypod/open-display-transform/tree/v1.1.0
// See licenses/OpenDRT-GPLv3.txt. SDR and 1,000-nit Rec.2100 PQ.

#ifdef ORIGIN_HLSL
inline float3 matrixRGB(float m[9],float3 v) {
    return float3(dot(float3(m[0],m[1],m[2]),v),dot(float3(m[3],m[4],m[5]),v),
                  dot(float3(m[6],m[7],m[8]),v));
}
#elif defined(__METAL_VERSION__)
#include <metal_stdlib>
using namespace metal;
inline float3 matrixRGB(constant const float *m,float3 v) {
    return float3(dot(float3(m[0],m[1],m[2]),v),dot(float3(m[3],m[4],m[5]),v),
                  dot(float3(m[6],m[7],m[8]),v));
}
#else
#pragma once
#include "display.h"
#include "hdr_kernel.h"
#include <algorithm>
#include <cmath>
namespace origin::drt {
using std::atan2, std::clamp, std::exp, std::exp2, std::fmod, std::log, std::log2, std::pow, std::sqrt;
#endif

// Combined was evaluated for SDR. Use D50 Y at the entrance to
// OpenDRT, after the film, trims, scene curves and final adaptation.
#if defined(__METAL_VERSION__) || defined(ORIGIN_HLSL)
inline float printRelease(float3 v,int target,float strength) {
#else
inline float printRelease(Vec v,int target,float strength) {
#endif
    if(strength<=0)return 0;
#ifndef ORIGIN_HLSL
    if(target==hdr::Target)return 0;
#endif
    const float y=float(v.x)*.284528f+float(v.y)*.67166552f+float(v.z)*.04380648f;
    if(y<=.18f)return 0;
    const float t=clamp((log2(y/.18f)-.5f)/2.5f,0.f,1.f);
    return strength*t*t*(3-2*t);
}

// One tone scale, gamut mapping and transfer function for CPU export and
// GPU preview. The CPU transforms the primaries at double precision.
inline float drtNorm(float x,float y) {return sqrt(x*x+y*y);}
inline float hueWeight(float hue,float offset,float width) {
    const float pi=3.14159265358979323846f;
    float x=fmod(hue-offset+pi,2*pi)-pi;
    return exp(-x*x/width);
}
inline float drtCode(float x,float softness,float scale,bool linearLight=false) {
    if (x<=10*softness)x=softness*log(1+exp(x/softness));
    if(linearLight)return x*scale;
    float u=clamp(x*scale,0.f,1.f);
    // Request linear display light from the preset. Both SDR targets use sRGB transfer.
    return u<=.0031308f?12.92f*u:1.055f*pow(u,1/2.4f)-.055f;
}
#if defined(__METAL_VERSION__) || defined(ORIGIN_HLSL)
#ifdef ORIGIN_HLSL
inline float3 standard(float3 p,int target,float p3To709[9],float release) {
#else
inline float3 standard(float3 p,int target,constant const float *p3To709,float release) {
#endif
    const float lift=dot(p,float3(.25f,.2f,.55f))*.35f+.005f;
#else
inline Vec standard(Vec p,int target,const Matrix &to709,const Matrix &fromP3,float release) {
    const float lift=float(p.dot({.25,.2,.55}))*.35f+.005f;
#endif
    float r=float(p.x)*.65f+lift,g=float(p.y)*.65f+lift,b=float(p.z)*.65f+lift;
    float n=sqrt(r*r+g*g+b*b)/sqrt(3.f);
#ifdef ORIGIN_HLSL
    if(n==0)return 0.f;
#else
    if(n==0)return {0.f,0.f,0.f};
#endif
    r/=n;g/=n;b/=n;
    const float ox=r-b,oy=g-(r+b)*.5f;
    float d=drtNorm(ox,oy)*.5f;
    d=1.25f*d*d/(d+.25f);
    const float hue=fmod(atan2(ox,oy)+4.248741963589793f,2*3.14159265358979323846f);
    const float red=hueWeight(hue,.1f,.66f),green=hueWeight(hue,4.3f,.66f),blue=hueWeight(hue,2.3f,.66f);
    const float wr=hueWeight(hue,-.4f,.66f),wb=hueWeight(hue,2.5f,.66f);
    const float wc=hueWeight(hue,3.3f,.5f);

    const float brilliance=(-2.5f*red-1.5f*green-1.5f*blue)*pow(d,1/.35f);
    n*=exp2(brilliance*sqrt(n/(1+n)));
#ifdef ORIGIN_HLSL
    const bool pqOutput=false;
#else
    const bool pqOutput=target==hdr::Target;
#endif
    // OpenDRT 1.1.0 Standard. HDR grey boost .13, HDR purity .5, dark surround.
    const float exponent=pqOutput?1.66f:target?1.509090909090909f:1.580952380952381f;
    const float t=pow(n/(n+.5555960083320487f),exponent),u=1-t;
    const float pt=pqOutput?pow(n/(n+1.3688234126791856f),exponent):t,pu=1-pt;
    n=pow(n/(n+(pqOutput?2.1820508170263224f:.5472814274214447f)),exponent);

    const float hc=(u*(1-d)+d*t)*d*red;
    const float factor=1+hc*(1-2*pow(u,1/.3f));
    g*=factor;b*=factor;
    const float hx=wr*d*pow(pt,1/.6f)*.6f,hy=green*d*pt*(-.35f),hz=wb*d*pt*(-.66f);
    r+=hz-hy;g+=hx-hz;b+=hy-hx;
    const float cyan=wc*d*pu*(-.25f);
    g+=cyan;b-=cyan;

    const float low=1+4*pu*(.25f+.5f*wr+.1f*wb);
    const float high=(1-d*.5f*(1-release)*wr)*(1-.25f*(1-release)*d);
    float purity=pow(1-pow(pt,low),high);
    purity*=1+.4f*exp(-4*d*d)*u*u*u*u;
    purity*=1-(.8f-.3f*release)*exp(-5*d*d)*pow(pt,1/1.4f);
    r=r*purity+(1-purity);g=g*purity+(1-purity);b=b*purity+(1-purity);
    const float sat=(r*.25f+g*.2f+b*.55f)*.35f;
    r=(r-sat)/.65f;g=(g-sat)/.65f;b=(b-sat)/.65f;
    if(!target) {
#if defined(__METAL_VERSION__) || defined(ORIGIN_HLSL)
        const float3 rec=matrixRGB(p3To709,float3(r,g,b));
#else
        const auto rec=to709*(fromP3*Vec{r,g,b});
#endif
        r=rec.x;g=rec.y;b=rec.z;
    }
    float distance=drtNorm(r-b,g-(r+b)*.5f)*.25f;
    distance=1.1f*distance*distance/(distance+.1f);
    const float post=exp2((-.5f+(-1.25f*red-1.25f*green-.25f*blue)*d)*distance*n);
    r*=post;g*=post;b*=post;
    n*=pqOutput?10.05548882767193f:1.0100415324384389f;
    n=n*n/(n+.003f);
#ifndef ORIGIN_HLSL
    if(pqOutput)return hdr::fromP3({drtCode(r,.06f,n*100,true),drtCode(g,.08f,n*100,true),drtCode(b,.06f,n*100,true)});
    return {drtCode(r,.06f,n),drtCode(g,.08f,n),drtCode(b,.06f,n)};
#else
    return float3(drtCode(r,.06f,n),drtCode(g,.08f,n),drtCode(b,.06f,n));
#endif
}

#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
} // namespace origin::drt
#endif
