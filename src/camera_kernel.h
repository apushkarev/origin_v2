// Camera RGB after reconstruction and any highlight recovery. Row-major
// matrices and packed RGB triples match the CPU-generated fit.
#ifndef __METAL_VERSION__
#pragma once
namespace origin {
#endif
// Piecewise linear tables built once from the double-precision transfer.
// Centering on 0.5 preserves small opponent differences on both transforms.
enum { kPqIntervals=14*2048, kInverseIntervals=16384 };
struct CameraTransfer {
    float forward[kPqIntervals+1]; // Binary octaves from 2^-10 to 2^4
    float inverse[kInverseIntervals+1];   // PQ from 0 to 1
};
struct CameraUniforms {
    int count,profiled,first,end;
    float multiplier[3],tint[9];
    float linear[9],toLms[9],fromLms[9];
    float low[3],high[3],span[3],coefficients[3][19];
    float opponent[9],inverseOpponent[9];
};
#ifndef __METAL_VERSION__
} // namespace origin
#else
#include <metal_stdlib>
using namespace metal;

inline float3 triple(constant const float *v) {return float3(v[0],v[1],v[2]);}
inline float3 apply3(constant const float *m,float3 v) {
    float3 r(m[0],m[3],m[6]),g(m[1],m[4],m[7]),b(m[2],m[5],m[8]);
    return fma(r,v.rrr,fma(g,v.ggg,b*v.b));
}

inline float signedPow(float x,float y) {return copysign(pow(abs(x),y),x);}
inline float pq(float v,device const CameraTransfer &lut) {
    if(v>=1.f/1024 && v<16.f) {
        // 11 high mantissa bits address the interval. The remaining 12
        // give its exact fractional position, including octave boundaries.
        uint bits=as_type<uint>(v)-as_type<uint>(1.f/1024);
        uint i=bits>>12;
        return fma(lut.forward[i+1]-lut.forward[i],float(bits&4095)/4096.f,lut.forward[i]);
    }
    float a=signedPow(.1f*v,.1593017578125f);
    return signedPow((.8359375f+18.8515625f*a)/(1.f+18.6875f*a),134.034375f)-.5f;
}
inline float unpq(float v,device const CameraTransfer &lut) {
    if(v<=-.5f)return 0;
    if(v<.5f) {
        float x=v*kInverseIntervals;
        int i=int(floor(x))+kInverseIntervals/2;
        return fma(lut.inverse[i+1]-lut.inverse[i],fract(x),lut.inverse[i]);
    }
    float a=pow(v+.5f,1.f/134.034375f);
    return 10.f*signedPow(max(0.f,a-.8359375f)/(18.8515625f-18.6875f*a),1.f/.1593017578125f);
}
inline float3 encodeJz(float3 xyz,constant const CameraUniforms &p,device const CameraTransfer &lut) {
    float3 l=apply3(p.toLms,xyz);
    float3 jab=apply3(p.opponent,float3(pq(l.x,lut),pq(l.y,lut),pq(l.z,lut)));
    jab.x=fma(.44f,jab.x,.22f)/fma(-.56f,jab.x,.72f)-1.6295499532821565e-11f;
    return jab;
}
inline float3 decodeJz(float3 jab,constant const CameraUniforms &p,device const CameraTransfer &lut) {
    float j=jab.x+1.6295499532821565e-11f;
    jab.x=fma(.72f,j,-.22f)/fma(.56f,j,.44f);
    float3 l=apply3(p.inverseOpponent,jab);
    return apply3(p.fromLms,float3(unpq(l.x,lut),unpq(l.y,lut),unpq(l.z,lut)));
}

// Replicate edge samples and evaluate all 4 × 4 × 4 Catmull–Rom taps.
// Differences from the central sample avoid summing 64 large near-equals.
inline float3 cubic(float3 a,float3 b,float3 c,float3 d,float t) {
    return b+.5f*t*((c-a)+t*((2*(a-b)+4*(c-b)+(b-d))+t*((b-a)+3*(b-c)+(d-b))));
}
inline float3 lookup(device const packed_float3 *table,float3 q,float3 low,float3 span) {
    float3 position=q*32.f;
    int3 cell=int3(position);
    float3 t=position-float3(cell);
    int4 offsets=int4(-1,0,1,2);
    int4 ix=clamp(cell.x+offsets,0,32);
    int4 iy=clamp(cell.y+offsets,0,32);
    int4 iz=clamp(cell.z+offsets,0,32);
    // Keep all three interpolation passes relative to one stored node.
    // Adding the base at each pass loses low bits on saturated colors.
    float3 base=table[(cell.x*33+cell.y)*33+cell.z];
    float3 planes[4];
    for(int i=0;i<4;i++) {
        float3 lines[4];
        for(int j=0;j<4;j++) {
            device const packed_float3 *line=table+(ix[i]*33+iy[j])*33;
            lines[j]=cubic(float3(line[iz.x])-base,float3(line[iz.y])-base,float3(line[iz.z])-base,float3(line[iz.w])-base,t.z);
        }
        planes[i]=cubic(lines[0],lines[1],lines[2],lines[3],t.y);
    }
    float3 offset=cubic(planes[0],planes[1],planes[2],planes[3],t.x);
    return fma(span,clamp(offset,-base,1.f-base),fma(span,base,low));
}

inline float3 profileLinear(float3 x,device const packed_float3 *table,
                        constant const CameraUniforms &p,device const CameraTransfer &lut,thread bool &extended) {
    float gain=max(1.f,max(x.r,max(x.g,x.b))/1.05f);
    float3 v=max(x/gain,0.f),linear=apply3(p.linear,x);
    float r=v.r,g=v.g,b=v.b,lo=min(r,min(g,b)),hi=max(r,max(g,b));
    float w=smoothstep(0.f,.002f,lo)*smoothstep(.005f,.020f,hi)*smoothstep(0.f,.002f,hi-lo);
    extended=true;
    if(w==0.f)return linear;
    const float basis[19]={r,g,b,r*(r-g),r*(r-b),g*(g-b),g*(g-r),b*(b-r),
        r*r*(r-g),r*r*(r-b),g*g*(g-r),g*g*(g-b),b*b*(b-r),b*b*(b-g),
        r*g*(r-b),r*b*(r-g),g*b*(g-r),log((r+.005f)/(g+.005f)),log((r+.005f)/(b+.005f))};
    float3 nn=0;
    for(int k=0;k<19;k++) {
        float3 term=float3(p.coefficients[0][k],p.coefficients[1][k],p.coefficients[2][k]);
        nn=fma(term,float3(basis[k]),nn);
    }
    float3 low=triple(p.low),span=triple(p.span);
    float3 jab=encodeJz(max(nn,1.f/84.97f),p,lut);
    if(!all(isfinite(jab)))return float3(NAN);
    float3 q=saturate((jab-low)/span);
    // Measure distance from either bound directly to avoid cancellation
    // in the uppermost cell. Test support before the cubic ramp rounds to 1.
    float3 edge=min(jab-low,triple(p.high)-jab)/span;
    float distance=min(edge.x,min(edge.y,edge.z));
    w*=smoothstep(0.f,1.f/32,distance);
    extended=gain>1.f || lo<.002f || hi<.020f || hi-lo<.002f || distance<1.f/32;
    if(w==0.f)return linear;
    float3 mapped=lookup(table,q,low,span);
    return decodeJz(mapped,p,lut)*(gain*w)+linear*(1.f-w);
}

kernel void cameraPass(device const packed_float3 *sensor [[buffer(0)]],
                       device const packed_float3 *table [[buffer(1)]],
                       constant const CameraUniforms &p [[buffer(2)]],
                       device packed_float3 *ap1 [[buffer(3)]],
                       device atomic_uint *stats [[buffer(4)]],
                       device const CameraTransfer &lut [[buffer(5)]],
                       uint i [[thread_position_in_grid]]) {
    if(i>=uint(p.count))return;
    float3 value=apply3(p.tint,float3(sensor[i])*triple(p.multiplier));
    bool extended=false;
    if(p.profiled)value=profileLinear(value,table,p,lut,extended);
    if(!all(isfinite(value)))atomic_store_explicit(stats+1,1u,memory_order_relaxed);
    if(extended && i>=uint(p.first) && i<uint(p.end))atomic_fetch_add_explicit(stats,1u,memory_order_relaxed);
    ap1[i]=packed_float3(value);
}
#endif
