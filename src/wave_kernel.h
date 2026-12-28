// Shared by Metal, Direct3D and C++. Keep the sample layout identical to Sample.
#if defined(ORIGIN_HLSL)
struct WaveSample { float x,scene[4],display[4]; };
#define WAVE_SAMPLES StructuredBuffer<WaveSample>
#define WAVE_COLORS StructuredBuffer<WaveRGB>
#define WAVE_WRITE RWStructuredBuffer<uint>
#define WAVE_READ StructuredBuffer<uint>
typedef uint WaveCode;
#elif defined(__METAL_VERSION__)
#include <metal_stdlib>
using namespace metal;
struct WaveSample { float x,scene[4],display[4]; };
#define WAVE_DEVICE device
using Bin = atomic_uint;
inline void addBin(device Bin *p,uint n) {atomic_fetch_add_explicit(p,n,memory_order_relaxed);}
inline uint readBin(device Bin *p) {return atomic_load_explicit(p,memory_order_relaxed);}
#else
#pragma once
#include "processing.h"
#include "hdr_kernel.h"
#include <algorithm>
#include <cmath>
namespace origin {
using WaveSample=Sample;
static_assert(sizeof(Sample)==9*sizeof(float));
#define WAVE_DEVICE
using Bin=unsigned int;
inline void addBin(Bin *p,unsigned n) {*p+=n;}
inline unsigned readBin(Bin *p) {return *p;}
using std::min,std::max,std::clamp,std::exp;
#endif

struct WaveSpec {
    int cols,rows,width,height,scene,mode,lowPass;
    float gain;
    int pq; // HDR waveform only. Histogram and vectorscope use encoded display samples.
};
struct WaveRGB {float v[3];};

#ifndef ORIGIN_HLSL
#define WAVE_SAMPLES WAVE_DEVICE const WaveSample *
#define WAVE_COLORS WAVE_DEVICE const WaveRGB *
#define WAVE_WRITE WAVE_DEVICE Bin *
#define WAVE_READ WAVE_DEVICE Bin *
typedef unsigned WaveCode;
// Convert each PQ sample just once, before either spatial pass. The fourth
// display component is PQ of linear BT.2020 Y, never luma of the PQ channels.
inline WaveRGB waveNits(WAVE_DEVICE const WaveSample *src,WaveSpec s,int i) {
    WaveRGB v;
    for(int c=0;c<3;c++)v.v[c]=hdr::nits(src[i].display[s.mode==1?3:c]*hdr::peakCode());
    return v;
}

inline float waveHeight(float v,int pq) {return pq?hdr::height(v):v;}
#else
// Windows supports SDR output only.
inline float waveHeight(float v,int pq) {return v;}
#endif

// A reciprocal multiply can move samples across a vector bin boundary.
// Correct its rounding error before selecting a pixel or weighting a tap.
inline float scopeRatio(float a,float b) {
    float q=a/b;
#ifdef ORIGIN_HLSL
    q=mad(mad(-q,b,a),1.f/b,q);
#endif
    return q;
}

// Filter the image samples, never a finished histogram. A tent in each
// direction suppresses high spatial frequencies before projection.
inline WaveRGB vertical(WAVE_SAMPLES src,WaveSpec s,int i) {
    int x=i%s.cols,y=i/s.cols;
    int radius=s.lowPass?max(1,s.rows/58):0;
    WaveRGB result={{0,0,0}};
    for(int k=-radius;k<=radius;++k) {
        int j=clamp(y+k,0,s.rows-1)*s.cols+x;
        float w=scopeRatio(float(radius+1-abs(k)),float((radius+1)*(radius+1)));
        for(int c=0;c<3;++c) {
            int a=s.mode==1?3:c;
            result.v[c]+=w*(s.scene?src[j].scene[a]:src[j].display[a]);
        }
    }
    return result;
}
inline WaveRGB filterWave(WAVE_COLORS src,WaveSpec s,int i,bool rows) {
    int x=i%s.cols;
    int pos=rows?x:i/s.cols,step=rows?1:s.cols,length=rows?s.cols:s.rows;
    int radius=s.lowPass?max(1,length/(rows?101:58)):0;
    WaveRGB result={{0,0,0}};
    for(int k=-radius;k<=radius;++k) {
        int j=i+(clamp(pos+k,0,length-1)-pos)*step;
        float w=scopeRatio(float(radius+1-abs(k)),float((radius+1)*(radius+1)));
        for(int c=0;c<3;++c)result.v[c]+=w*src[j].v[c];
    }
    return result;
}

inline WaveRGB horizontal(WAVE_COLORS src,WaveSpec s,int i) {
    return filterWave(src,s,i,true);
}

// Trace neighboring samples on each scanline at subpixel precision. Bound
// vertical interpolation at hard edges so jumps do not paint bright columns.
inline void projectWave(WAVE_COLORS src,WAVE_WRITE bins,WaveSpec s,int i) {
    int col=i%s.cols;
    int j=col+1==s.cols?i:i+1;
    float dx=float(s.width)/float(s.cols)/(s.mode==2?3.f:1.f);
    for(int c=0;c<3;++c) {
        float a=src[i].v[c],b=src[j].v[c];
        float start=(1.f-waveHeight(a,s.pq))*(s.height-1);
        float end=(1.f-waveHeight(b,s.pq))*(s.height-1);
        float x0=col*dx+(s.mode==2?c*s.width/3.f:0.f);
        int steps=clamp(int(ceil(max(dx,abs(end-start))-.0001f)),1,s.lowPass?12:4);
        for(int k=0;k<steps;++k) {
            float t=(k+.5f)/steps;
            float x=clamp(x0+t*dx-.5f,0.f,float(s.width-1));
            float y=clamp(start+t*(end-start),0.f,float(s.height-1));
            int px=int(x),py=int(y);
            for(int b=0;b<2;++b)for(int a=0;a<2;++a) {
                float weight=(a?x-px:1-(x-px))*(b?y-py:1-(y-py));
                WaveCode value=WaveCode(4096*weight/steps+.5f);
                if(value && px+a<s.width && py+b<s.height)
                {
                    int index=3*((py+b)*s.width+px+a)+c;
#ifdef ORIGIN_HLSL
                    InterlockedAdd(bins[index],value);
#else
                    addBin(bins+index,value);
#endif
                }
            }
        }
    }
}

inline WaveCode wavePixel(WAVE_READ bins,WaveSpec s,int i) {
    float light[3];
    for(int c=0;c<3;++c) {
#ifdef ORIGIN_HLSL
        float hits=bins[3*i+c]/4096.f;
#else
        float hits=readBin(bins+3*i+c)/4096.f;
#endif
        light[c]=1.f-exp(-s.gain*hits);
    }
    const float peak=max(light[0],max(light[1],light[2]));
    const float base=min(light[0],min(light[1],light[2]));
    float glow=.20f*peak;
    WaveCode result=0xff000000u;
    // Tint only the channel differences. Shared density stays neutral and
    // Luma retains the original response. Positions and bins never change.
    if(peak>base && s.mode!=1) {
        const WaveCode ink[3]={0xff4a2bu,0x57f56fu,0x267affu};
        float gray=base+.20f*base*(1-base);
        float high=peak+glow*(1-peak);
        for(int c=0;c<3;++c) {
            int shift=16-c*8;
            float residual=1.f;
            for(int k=0;k<3;++k) {
                float color=float((ink[k]>>shift)&255u)/255.f;
                residual*=1.f-color*((light[k]-base)/(peak-base));
            }
            result|=WaveCode(255*(gray+(high-gray)*(1.f-residual))+.5f)<<shift;
        }
        return result;
    }
    for(int c=0;c<3;++c)
        result|=WaveCode(255*(light[c]+glow*(1-light[c]))+.5f)<<(16-8*c);
    return result;
}
#undef WAVE_SAMPLES
#undef WAVE_COLORS
#undef WAVE_READ
#undef WAVE_WRITE
#undef WAVE_DEVICE
#ifdef __METAL_VERSION__
kernel void waveDecode(device const WaveSample *src [[buffer(1)]],device WaveRGB *dst [[buffer(2)]],
                       constant WaveSpec &s [[buffer(0)]],uint i [[thread_position_in_grid]]) {
    if(i<uint(s.cols*s.rows))dst[i]=waveNits(src,s,i);
}
kernel void waveVertical(device const WaveRGB *src [[buffer(1)]],device WaveRGB *dst [[buffer(2)]],
                         constant WaveSpec &s [[buffer(0)]],uint i [[thread_position_in_grid]]) {
    if(i<uint(s.cols*s.rows))dst[i]=filterWave(src,s,i,false);
}
kernel void verticalPass(device const WaveSample *src [[buffer(1)]],device WaveRGB *dst [[buffer(2)]],
                         constant WaveSpec &s [[buffer(0)]],uint i [[thread_position_in_grid]]) {
    if(i<uint(s.cols*s.rows))dst[i]=vertical(src,s,i);
}
kernel void horizontalPass(device const WaveRGB *src [[buffer(1)]],device WaveRGB *dst [[buffer(2)]],
                           constant WaveSpec &s [[buffer(0)]],uint i [[thread_position_in_grid]]) {
    if(i<uint(s.cols*s.rows))dst[i]=horizontal(src,s,i);
}
kernel void tracePass(device const WaveRGB *src [[buffer(1)]],device Bin *dst [[buffer(2)]],
                      constant WaveSpec &s [[buffer(0)]],uint i [[thread_position_in_grid]]) {
    if(i<uint(s.cols*s.rows))projectWave(src,dst,s,i);
}
kernel void resolvePass(device Bin *src [[buffer(1)]],device uint *dst [[buffer(2)]],
                        constant WaveSpec &s [[buffer(0)]],uint i [[thread_position_in_grid]]) {
    if(i<uint(s.width*s.height))dst[i]=wavePixel(src,s,i);
}
#elif !defined(ORIGIN_HLSL)
#ifdef ORIGIN_D3D12
bool runWaveDirect(const Frame &frame,const WaveSpec &spec,QImage &out);
bool runVectorDirect(const Frame &frame,const WaveSpec &spec,int gain,QImage &out,bool isolate);
bool runHistogramDirect(const Frame &frame,ScopeBins &out);
#elif defined(Q_OS_MACOS)
bool runWaveMetal(const Frame &frame,const WaveSpec &spec,QImage &out);
bool runVectorMetal(const Frame &frame,const WaveSpec &spec,int gain,QImage &out,bool isolate);
bool runHistogramMetal(const Frame &frame,ScopeBins &out);
#endif
} // namespace origin
#endif
