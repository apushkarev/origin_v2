// Shared by the CPU and Metal. Display curves use normalized PQ so their
// endpoint is the mastering peak. Only the file encoder needs absolute PQ.
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
namespace hdr {
using RGB=float3;
#else
#pragma once
#include "profile.h"
#include <algorithm>
#include <cmath>
namespace origin::hdr {
using RGB=Vec;
using std::clamp, std::pow, std::max, std::min, std::log;
#endif
enum { Target=2 };
inline float peak() {return 1000.f;}
inline float white() {return 203.f;}
inline float peakCode() {return .751827096247041f;}

// SMPTE ST 2084. Write the rational function as 1 + a small correction
// to retain precision near white with single-precision shader arithmetic.
inline float pq(float nits) {
    if(nits<=0)return 0;
    float m=pow(nits*.0001f,2610.f/16384.f);
    return pow(1.f+.1640625f*(m-1.f)/(1.f+18.6875f*m),2523.f/32.f);
}
inline float nits(float code) {
    float v=pow(clamp(code,0.f,1.f),32.f/2523.f);
    float m=max(v-.8359375f,0.f)/(.1640625f+18.6875f*(1.f-v));
    return 10000.f*pow(m,16384.f/2610.f);
}
inline float signal(float light) {
    return clamp(pq(clamp(light,0.f,peak()))/peakCode(),0.f,1.f);
}
inline RGB linear2020(RGB v) {
    return {nits(v.x*peakCode()),nits(v.y*peakCode()),nits(v.z*peakCode())};
}
inline float y2020(RGB v) {return .2627f*v.x+.6780f*v.y+.0593f*v.z;}
inline RGB p3(RGB v) {
    return {1.34357825f*v.x-.28217967f*v.y-.06139858f*v.z,
            -.06529745f*v.x+1.07578792f*v.y-.01049046f*v.z,
             .00282179f*v.x-.01959849f*v.y+1.01677671f*v.z};
}
inline RGB fromP3(RGB v) {
    // Use a shared scale for excursions above the P3 mastering peak.
    float scale=peak()/max(peak(),float(max(v.x,max(v.y,v.z))));
    float r=max(0.f,float(v.x))*scale,g=max(0.f,float(v.y))*scale,b=max(0.f,float(v.z))*scale;
    return {signal(.75383303f*r+.19859737f*g+.04756960f*b),
            signal(.04574385f*r+.94177722f*g+.01247893f*b),
            signal(-.00121034f*r+.01760172f*g+.98360862f*b)};
}
inline RGB limit(RGB code) {
    // Independent channel edits can leave the mastering gamut.
    RGB v=p3(linear2020(code));
    return min(v.x,min(v.y,v.z))<0 || max(v.x,max(v.y,v.z))>peak()?fromP3(v):code;
}
inline float height(float light) {
    return (light<=1.f?light:1.f+log(light))/(1.f+log(peak()));
}
// Extended linear P3, relative to reference white. Preserve channel ratios
// while rolling highlights into the *monitor's* present headroom.
inline RGB monitor(RGB v,float headroom) {
    float x=float(max(v.x,max(v.y,v.z))),top=peak()/white();
    if(headroom>=top)return v;
    float knee=min(1.f,.75f*headroom);
    if(x<=knee)return v;
    float t=x-knee,span=headroom-knee;
    float shoulder=knee+span*t/(t+span*max(top-x,0.f)/(top-knee));
    return v*(shoulder/x);
}
inline float srgb(float x) {
    x=clamp(x,0.f,1.f);
    return x<=.0031308f?12.92f*x:1.055f*pow(x,1.f/2.4f)-.055f;
}
inline RGB proof(RGB relative) {
    RGB v=monitor(relative,1.f);
    return {srgb(v.x),srgb(v.y),srgb(v.z)};
}
}
