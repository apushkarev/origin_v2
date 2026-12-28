// Shared by the preview and vectorscope, on the CPU and Metal. The guide
// is a ray in the scope's Cb,Cr coordinates. Test before scope magnification.
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
#elif !defined(ORIGIN_HLSL)
#pragma once
#include <cmath>
namespace origin {
using std::fma;
#endif

struct SkinInk {float r,g,b,weight;};

inline float skinRamp(float a,float b,float x) {
    float t=(x-a)/(b-a);
    return t<=0.f?0.f:t>=1.f?1.f:t*t*(3.f-2.f*t);
}

inline float skinY(float r,float g,float b) {
#ifdef ORIGIN_HLSL
    return mad(.2126f,r,mad(.7152f,g,.0722f*b));
#else
    return fma(.2126f,r,fma(.7152f,g,.0722f*b));
#endif
}

inline SkinInk skinInk(float cb,float cr,bool scene) {
    const float along=.8660254f*cr-.5f*cb;
    // Stop-encoded AP1 usually occupies a smaller radius than display RGB.
    const float chroma=scene?2.f*along:along;
    SkinInk ink={0,0,0,0};
    if(chroma<=.019f)return ink; // neutrals and the opposite ray
    const float tangent=(.8660254f*cb+.5f*cr)/along;
    const float distance=tangent<0?-tangent:tangent;
    // Hue offsets in tangent space. Yellow within 3 degrees, full red or
    // green at 13. Feather the edge from 14 to 21 degrees and suppress noise.
    float weight=skinRamp(.019f,.052f,chroma)*(1.f-skinRamp(.249328f,.383864f,distance));
    float tilt=skinRamp(.052408f,.230868f,distance);
    float red=tangent>0?tilt:0,green=tangent<0?tilt:0;
    ink.r=1.f-.92f*green;
    ink.g=.91f-.82f*red+.09f*green;
    ink.b=.045f+.15f*green;
    ink.weight=weight;
    return ink;
}

#ifdef ORIGIN_HLSL
typedef uint SkinCode;
#else
typedef unsigned SkinCode;
#endif
inline SkinCode skinByte(float x) {return SkinCode(x*255.f+.5f);}
inline SkinCode skinPixel(float r,float g,float b,float brightness,bool scene) {
    const float luma=skinY(r,g,b);
    const SkinInk ink=skinInk((b-luma)/1.8556f,(r-luma)/1.5748f,scene);
    // Preserve texture using the developed brightness even in Scene mode.
    const float gray=brightness*(1.f-ink.weight);
    const float value=ink.weight*(.36f+.64f*brightness);
    return 0xff000000u|(skinByte(gray+value*ink.r)<<16)|
           (skinByte(gray+value*ink.g)<<8)|skinByte(gray+value*ink.b);
}
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
} // namespace origin
#endif
