// Plain 32-bit scalars give C++ and Metal the same layout, including
// packed AP1 inputs and the existing nine-float scope sample format.
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
#pragma once
#include "curve_kernel.h"
#include <cmath>
namespace origin {
// Encode signed linear AP1 before quantizing. Negative values use the toe.
inline double acesCctEncode(double v) {
    return v<=.0078125?10.5402377416545*v+.0729055341958355:(std::log2(v)+9.72)/17.52;
}
#endif
struct PreviewUniforms {
    int width,height,offset,stride;
    int sx,sy,target,hasGains,bits,monitor,sceneEncoding; // 0 display, 1 ACEScct, 2 linear AP1
    // Each pass supplies its own CAT. The spatial guides precede both.
    float cat[9],toP3[9],to709[9];
    float exposure,pivot,contrast,rgbContrast;
    float blacks,shadows,highlights,whites,add,subtract;
    float black[3],inverseRange[3];
    int first[8],count[8];
    float printStrength;
};
struct AnalysisParams { PreviewUniforms grade; int channels; };
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
} // namespace origin
#else
// drt_kernel.h is compiled before this file in the same Metal library.
struct PreviewSample {float x,scene[4],display[4];};
#ifdef ORIGIN_HLSL
static const float3 ap1Y=float3(.2722287168f,.6740817658f,.0536895174f);
inline float3 grade(float3 v,float gain,PreviewUniforms p) {
#else
constant float3 ap1Y=float3(.2722287168f,.6740817658f,.0536895174f);

inline float3 grade(float3 v,float gain,constant const PreviewUniforms &p) {
#endif
    if(p.rgbContrast!=1) {
        float3 s=log2(max(abs(v)*p.exposure/p.pivot,5.9604644775390625e-8f));
        v*=exp2(4.f*(p.rgbContrast-1)*tanh(s*.25f));
    }
    if(p.contrast!=1 || p.blacks!=0 || p.whites!=0 || p.shadows!=0 || p.highlights!=0) {
        float s=log2(max(dot(ap1Y,v)*p.exposure/p.pivot,5.9604644775390625e-8f));
        float shift=4.f*(p.contrast-1)*tanh(s*.25f),t=s+shift;
        float zone;
        if(t<0) {
            float split=smoothstep(-5.75f,-2.75f,t);
            zone=p.blacks*smoothstep(-10.f,-7.f,t)*(1-split)
                +p.shadows*split*(1-smoothstep(-2.25f,0.f,t));
        } else {
            float split=smoothstep(2.2f,5.2f,t);
            zone=p.highlights*smoothstep(0.f,1.8f,t)*(1-split)
                +p.whites*split*(1-smoothstep(6.f,9.f,t));
        }
        gain*=exp2(shift+zone);
    }
    v*=p.exposure*gain;
    float peak=max(v.r,max(v.g,v.b));
    if(peak>0 && (v.r!=v.g || v.g!=v.b)) {
        if(p.subtract>0) {
            for(int c=0;c<3;c++)if(v[c]>0)v[c]*=pow(v[c]/peak,p.subtract);
        } else if(p.subtract<0)v+=(peak-v)*(-p.subtract);
        if(p.add!=0)v+=(v-dot(ap1Y,v))*p.add;
    }
    return v;
}

#ifdef __METAL_VERSION__
kernel void beforeFilm(constant const PreviewUniforms &p [[buffer(0)]],
                       device const packed_float3 *input [[buffer(1)]],
                       device const float *gains [[buffer(2)]],
                       device packed_float3 *output [[buffer(3)]],
                       uint i [[thread_position_in_grid]]) {
    if(i<uint(p.width))
        output[i]=packed_float3(matrixRGB(p.cat,grade(float3(input[i]),p.hasGains?gains[i]:1.f,p)));
}

inline float3 sceneGrade(float3 ap1,float gain,constant const PreviewUniforms &p,
                         device const PreviewSegment *segments) {
    float3 v=grade(ap1,gain,p);
    for(int c=0;c<3;++c)if(p.count[0] || p.count[c+1]) {
        float u=stops(v[c]),z=curve(curve(u,0,p,segments),c+1,p,segments);
        v[c]*=exp2((z-u)*12.f);
    }
    return matrixRGB(p.cat,v);
}

inline float3 displayTransform(float3 v,constant const PreviewUniforms &p) {
    return standard(matrixRGB(p.toP3,v),p.target,p.to709,printRelease(v,p.target,p.printStrength));
}

inline float3 beforeDisplay(float3 ap1,float gain,constant const PreviewUniforms &p,
                            device const PreviewSegment *segments,thread float3 &v) {
    v=sceneGrade(ap1,gain,p,segments);
    return displayTransform(v,p);
}

inline float3 acesCctEncode(float3 v) {
    return select(10.5402377416545f*v+.0729055341958355f,
                  (log2(max(v,.0078125f))+9.72f)/17.52f,v>.0078125f);
}

inline float3 displayCurves(float3 rgb,constant const PreviewUniforms &p,
                            device const PreviewSegment *segments) {
    for(int c=0;c<3;++c)
        rgb[c]=curve(curve(rgb[c],4,p,segments),c+5,p,segments);
    return saturate(rgb);
}

inline float3 finishDisplay(float3 rgb,constant const PreviewUniforms &p,
                            device const PreviewSegment *segments) {
    rgb=displayCurves(rgb,p,segments);
    for(int c=0;c<3;++c)rgb[c]=saturate((rgb[c]-p.black[c])*p.inverseRange[c]);
    return p.target==hdr::Target?hdr::limit(rgb):rgb;
}

inline void packExport(float3 rgb,int bits,device uchar *output,uint tid) {
    // Keep the fitted image unquantized until Publish finishes.
    if(!bits) {
        reinterpret_cast<device packed_float3 *>(output)[tid]=packed_float3(rgb);
        return;
    }
    if(bits>8) {
        ushort3 code=ushort3(rgb*float((1u<<bits)-1u)+.5f);
        for(uint c=0;c<3;c++) {
            output[6*tid+2*c]=uchar(code[c]&255);
            output[6*tid+2*c+1]=uchar(code[c]>>8);
        }
    } else {
        for(uint c=0;c<3;c++)output[3*tid+c]=uchar(rgb[c]*255.f+.5f);
    }
}

kernel void exportRGB(constant const PreviewUniforms &p [[buffer(0)]],
                      device const packed_float3 *input [[buffer(1)]],
                      device const float *gains [[buffer(2)]],
                      device const PreviewSegment *segments [[buffer(3)]],
                      device uchar *output [[buffer(4)]],
                      device atomic_uint *stats [[buffer(5)]],
                      uint tid [[thread_position_in_grid]]) {
    if(tid>=uint(p.width*p.height))return;
    int i=p.offset+(tid/p.width)*p.stride+tid%p.width;
    float3 v=sceneGrade(float3(input[i]),p.hasGains?gains[i]:1.f,p,segments);
    if(p.sceneEncoding==2) {
        if(!all(isfinite(v)))atomic_store_explicit(stats,1u,memory_order_relaxed);
        packExport(v,0,output,tid);
        return;
    }
    float3 rgb=p.sceneEncoding?acesCctEncode(v):displayTransform(v,p);
    if(!all(isfinite(v)) || !all(isfinite(rgb))) {
        atomic_store_explicit(stats,1u,memory_order_relaxed);
        return;
    }
    if(p.sceneEncoding) {
        if(any(rgb<0.f) || any(rgb>1.f))atomic_fetch_add_explicit(stats+1,1u,memory_order_relaxed);
        rgb=saturate(rgb);
    } else {
        rgb=finishDisplay(rgb,p,segments);
        if(p.bits && p.target==hdr::Target)rgb*=hdr::peakCode();
    }
    packExport(rgb,p.bits,output,tid);
}

inline uint previewPixel(float3 rgb,int target,device half4 *edr,uint tid,thread float &luminance) {
    float3 proof=rgb;
    if(target==hdr::Target) {
        float3 linear=hdr::linear2020(rgb);
        float3 relative=clamp(hdr::p3(linear),0.f,hdr::peak())/hdr::white();
        edr[tid]=half4(half3(relative),1.h);
        proof=hdr::proof(relative);
        luminance=hdr::signal(hdr::y2020(linear));
    } else {
        float3 weights=target?float3(.22897f,.69174f,.07929f):float3(.2126f,.7152f,.0722f);
        luminance=dot(weights,rgb);
    }
    uint3 q=uint3(proof*255.f+.5f);
    return 0xff000000u|(q.r<<16)|(q.g<<8)|q.b;
}

kernel void previewPass(device const packed_float3 *input [[buffer(0)]],
                        device const float *gains [[buffer(1)]],
                        device const PreviewSegment *segments [[buffer(2)]],
                        constant const PreviewUniforms &p [[buffer(3)]],
                        device uint *pixels [[buffer(4)]],
                        device PreviewSample *samples [[buffer(5)]],
                        device atomic_uint *invalid [[buffer(6)]],
                        device uint *skin [[buffer(7)]],
                        device half4 *edr [[buffer(8)]],
                        uint tid [[thread_position_in_grid]]) {
    if(tid>=uint(p.width*p.height))return;
    int x=tid%p.width,y=tid/p.width;
    int i=p.offset+y*p.stride+x;
    float3 v;
    float3 rgb=beforeDisplay(float3(input[i]),p.hasGains?gains[i]:1.f,p,segments,v);
    if(!all(isfinite(v)) || !all(isfinite(rgb))) {
        atomic_store_explicit(invalid,1u,memory_order_relaxed);
        return;
    }
    rgb=finishDisplay(rgb,p,segments);
    float luminance;
    pixels[tid]=previewPixel(rgb,p.target,edr,tid,luminance);
    if(p.monitor) {
        float3 sample=p.monitor==2?float3(stops(v.r),stops(v.g),stops(v.b)):rgb;
        skin[tid]=skinPixel(sample.r,sample.g,sample.b,skinY(rgb.r,rgb.g,rgb.b),p.monitor==2);
    }
    if(!p.sx)return;
    if(x%p.sx==0 && y%p.sy==0) {
        int j=(y/p.sy)*((p.width+p.sx-1)/p.sx)+x/p.sx;
        samples[j].x=(x+.5f)/float(p.width);
        for(int c=0;c<3;c++) {
            samples[j].scene[c]=stops(v[c]);
            samples[j].display[c]=rgb[c];
        }
        samples[j].scene[3]=stops(dot(ap1Y,v));
        samples[j].display[3]=luminance;
    }
}
#endif
#endif
