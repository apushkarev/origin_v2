#define ORIGIN_HLSL 1
StructuredBuffer<float3> source : register(t1);
RWStructuredBuffer<float3> dest : register(u0);
RWStructuredBuffer<uint> status : register(u3);

#ifdef PASS_beforeFilm
#include "drt_kernel.h"
#include "preview_kernel.h"
StructuredBuffer<PreviewUniforms> settings : register(t0);
StructuredBuffer<float> gains : register(t2);
[numthreads(256,1,1)]
void beforeFilm(uint3 id : SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    PreviewUniforms p=settings[0];
    if(i>=uint(p.width))return;
    float3 v=matrixRGB(p.cat,grade(source[i],p.hasGains?gains[i]:1.f,p));
    if(!all(isfinite(v)))InterlockedOr(status[0],1u);
    dest[i]=v;
}
#else
#include "film_types.hlsli"
#include "film_kernel.h"
#include "curve_kernel.h"
StructuredBuffer<FilmParams> settings : register(t0);
StructuredBuffer<float3> grid : register(t2);
StructuredBuffer<PreviewSegment> segments : register(t3);

float4 weights(float t) {
    float t2=t*t,t3=t2*t;
    return .5f*float4(-t3+2*t2-t,3*t3-5*t2+2,-3*t3+4*t2+t,t3-t2);
}
// Film grids are stored with the third Oklab coordinate varying fastest.
float3 lookup(float3 pos) {
    int n=settings[0].gridSize;
    float3 cell=pos*(n-1);
    int3 base=min(int3(cell),n-2);
    float3 f=cell-base;
    float4 a=weights(f.x),b=weights(f.y),c=weights(f.z);
    int4 taps=int4(-1,0,1,2);
    int4 x=clamp(base.x+taps,0,n-1)*n*n;
    int4 y=clamp(base.y+taps,0,n-1)*n;
    int4 z=clamp(base.z+taps,0,n-1);
    float3 total=0;
    [unroll] for(int i=0;i<4;++i) {
        float3 plane=0;
        [unroll] for(int j=0;j<4;++j) {
            int k=x[i]+y[j];
            plane+=b[j]*(c.x*grid[k+z.x]+c.y*grid[k+z.y]+c.z*grid[k+z.z]+c.w*grid[k+z.w]);
        }
        total+=a[i]*plane;
    }
    return total;
}
float correctEnds(float y) {
    trichromate::ShaperMapping m=settings[0].mapping;
    if(m.black==0 && m.white==0)return y;
    float d=log2(max(y,1e-12f))-m.midLog;
    float t=min(1.f,d<0?-d/m.blackSpan:d/m.whiteSpan);
    return y*exp2((d<0?m.black:m.white)*t*t*(3-2*t));
}
float3 transformFilm(float m[9],float3 v) {
    return float3(dot(float3(m[0],m[1],m[2]),v),dot(float3(m[3],m[4],m[5]),v),
                  dot(float3(m[6],m[7],m[8]),v));
}
static const int N_NODES=16,N_MEDIA=1,film_sel=0,print_sel=0;
static const float REF_EPS=1e-12f;
#define __DEVICE__ inline
#define make_float3 float3
#define _exp2f exp2
#define _expf exp
#define _log2f log2
#define _logf log
#define _powf pow
#define _fmaxf max
#define _clampf clamp
#define shiftGain settings[0].mapping.gain
#define correction settings[0].mapping
#define SH_X settings[0].tables.SH_X
#define SH_Y settings[0].tables.SH_Y
#define SH_D settings[0].tables.SH_D
#define DOM settings[0].tables.DOM
#define BLK settings[0].tables.BLK
#define TONE settings[0].tables.TONE
#define PLACEMENT settings[0].tables.PLACEMENT
#define black_lift settings[0].controls.black_lift
#define lut_strength settings[0].controls.lut_strength
#define shaper_strength settings[0].controls.shaper_strength
#define tone_mode settings[0].controls.tone_mode
#define tone_scale_d settings[0].controls.tone_scale_d
#define density_d settings[0].controls.density_d
#define chroma_taper_d settings[0].controls.chroma_taper_d
#define diag_bypass settings[0].controls.diag_bypass
#define trim_black settings[0].controls.trim_black
#define trim_black_r settings[0].controls.trim_black_r
#define trim_black_b settings[0].controls.trim_black_b
#define trim_white settings[0].controls.trim_white
#define trim_white_r settings[0].controls.trim_white_r
#define trim_white_b settings[0].controls.trim_white_b
#define trim_gamma settings[0].controls.trim_gamma
#define trim_gamma_r settings[0].controls.trim_gamma_r
#define trim_gamma_b settings[0].controls.trim_gamma_b
#include "film_look.hlsli"

[numthreads(256,1,1)]
void simulateFilm(uint3 id : SV_DispatchThreadID) {
    uint i=id.x+65536*id.y;
    FilmParams p=settings[0];
    if(i>=uint(p.size))return;
    float3 v=source[i];
    [unroll] for(int c=0;c<3;c++)if(p.count[0] || p.count[c+1]) {
        float x=stops(v[c]);
        float y=curve(curve(x,0,p,segments),c+1,p,segments);
        v[c]*=exp2((y-x)*12.f);
    }
    int ood=0;
    float3 xyz=transformFilm(p.toFilm,filmInputAP1(v));
    float3 result=transformFilm(p.toAP1,renderLook(xyz,ood));
    if(!all(isfinite(result)))InterlockedOr(status[0],1u);
    dest[i]=result;
}
#endif
