// Camera RGB after reconstruction and any highlight recovery. Row-major
// matrices and packed RGB triples match the CPU-generated fit.
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
#pragma once
namespace origin {
#endif
// Piecewise linear tables built once from the double-precision transfer.
// Centering on 0.5 preserves small opponent differences on both transforms.
#ifdef ORIGIN_HLSL
static const int kPqIntervals=14*2048, kInverseIntervals=16384;
#else
enum { kPqIntervals=14*2048, kInverseIntervals=16384 };
struct CameraTransfer {
    float forward[kPqIntervals+1]; // Binary octaves from 2^-10 to 2^4
    float inverse[kInverseIntervals+1];   // PQ from 0 to 1
};
#endif
struct CameraUniforms {
    int count,profiled,first,end;
    float multiplier[3],tint[9];
    float toLinear[9],toLms[9],fromLms[9];
    float low[3],high[3],span[3],coefficients[3][19];
    float lowTail[3],highTail[3];
    float balance[9],balanceLow[9],coefficientsLow[3][19];
    float opponent[9],inverseOpponent[9];
};
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
} // namespace origin
#else
#ifdef ORIGIN_HLSL
#define CAMERA_PARAMS CameraUniforms
#define CAMERA_PQ StructuredBuffer<float>
#define CAMERA_CUBE StructuredBuffer<float3>
#define CAMERA_FLAG out bool
#define fma mad
#define fract frac
inline float3 triple(float v[3]) {return float3(v[0],v[1],v[2]);}
inline float3 apply3(float m[9],float3 v) {
    float3 r=float3(m[0],m[3],m[6]),g=float3(m[1],m[4],m[7]),b=float3(m[2],m[5],m[8]);
    return mad(r,v.rrr,mad(g,v.ggg,b*v.b));
}
inline float signedPow(float x,float y) {return sign(x)*pow(abs(x),y);}
inline float pqSample(CAMERA_PQ lut,uint i) {return lut[i];}
inline float inverseSample(CAMERA_PQ lut,int i) {return lut[kPqIntervals+1+i];}
#else
#define CAMERA_PARAMS constant const CameraUniforms &
#define CAMERA_PQ device const CameraTransfer &
#define CAMERA_CUBE device const packed_float3 *
#define CAMERA_FLAG thread bool &
#include <metal_stdlib>
using namespace metal;

inline float3 triple(constant const float *v) {return float3(v[0],v[1],v[2]);}
inline float3 apply3(constant const float *m,float3 v) {
    float3 r(m[0],m[3],m[6]),g(m[1],m[4],m[7]),b(m[2],m[5],m[8]);
    return fma(r,v.rrr,fma(g,v.ggg,b*v.b));
}

inline float signedPow(float x,float y) {return copysign(pow(abs(x),y),x);}
inline float pqSample(CAMERA_PQ lut,uint i) {return lut.forward[i];}
inline float inverseSample(CAMERA_PQ lut,int i) {return lut.inverse[i];}
#endif
inline float pq(float v,CAMERA_PQ lut) {
    if(v>=1.f/1024 && v<16.f) {
        // 11 high mantissa bits address the interval. The remaining 12
        // give its exact fractional position, including octave boundaries.
#ifdef ORIGIN_HLSL
        uint bits=asuint(v)-asuint(1.f/1024);
#else
        uint bits=as_type<uint>(v)-as_type<uint>(1.f/1024);
#endif
        uint i=bits>>12;
        float start=pqSample(lut,i);
        return fma(pqSample(lut,i+1)-start,float(bits&4095)/4096.f,start);
    }
    float a=signedPow(.1f*v,.1593017578125f);
    return signedPow((.8359375f+18.8515625f*a)/(1.f+18.6875f*a),134.034375f)-.5f;
}
inline float unpq(float v,CAMERA_PQ lut) {
    if(v<=-.5f)return 0;
    if(v<.5f) {
        float x=v*kInverseIntervals;
        int i=int(floor(x))+kInverseIntervals/2;
        float start=inverseSample(lut,i);
        return fma(inverseSample(lut,i+1)-start,fract(x),start);
    }
    float a=pow(v+.5f,1.f/134.034375f);
    return 10.f*signedPow(max(0.f,a-.8359375f)/(18.8515625f-18.6875f*a),1.f/.1593017578125f);
}
inline float3 encodeJz(float3 xyz,CAMERA_PARAMS p,CAMERA_PQ lut) {
    float3 l=apply3(p.toLms,xyz);
    float3 jab=apply3(p.opponent,float3(pq(l.x,lut),pq(l.y,lut),pq(l.z,lut)));
    jab.x=fma(.44f,jab.x,.22f)/fma(-.56f,jab.x,.72f)-1.6295499532821565e-11f;
    return jab;
}
inline float3 decodeJz(float3 jab,CAMERA_PARAMS p,CAMERA_PQ lut) {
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
inline float3 lookup(CAMERA_CUBE table,float3 q,float3 low,float3 span) {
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
            int row=(ix[i]*33+iy[j])*33;
            lines[j]=cubic(float3(table[row+iz.x])-base,float3(table[row+iz.y])-base,
                           float3(table[row+iz.z])-base,float3(table[row+iz.w])-base,t.z);
        }
        planes[i]=cubic(lines[0],lines[1],lines[2],lines[3],t.y);
    }
    float3 offset=cubic(planes[0],planes[1],planes[2],planes[3],t.x);
    return fma(span,clamp(offset,-base,1.f-base),fma(span,base,low));
}

// A one-cell transition to the signed linear transform can magnify rounding
// in nearly cancelling NN-B terms. Only re-evaluate pixels in that band.
// The two components hold the rounded value and its low-order remainder.
inline float2 pairAdd(float2 a,float2 b) {
    float s=a.x+b.x,t=s-a.x;
    return float2(s,(a.x-(s-t))+(b.x-t)+a.y+b.y);
}
inline float2 pairMul(float2 a,float2 b) {
    float p=a.x*b.x;
    return float2(p,fma(a.x,b.x,-p)+a.x*b.y+a.y*b.x);
}
inline float2 pairDiv(float2 a,float2 b) {
    float q=a.x/b.x;
    return float2(q,(fma(-q,b.x,a.x)+a.y-q*b.y)/b.x);
}
inline float3 edgeFit(float3 sensor,CAMERA_PARAMS p,float shadowScale) {
    float2 v[3];
    int top=0;
    for(int i=0;i<3;i++) {
        float2 x=0.f;
        for(int j=0;j<3;j++) {
            int k=3*i+j;
            x=pairAdd(x,pairMul(float2(p.balance[k],p.balanceLow[k]),float2(sensor[j],0.f)));
        }
        v[i]=x;
        if(x.x>v[top].x)top=i;
    }
    if(v[top].x+v[top].y>1.05f) {
        // Normalize to 1.05 = 21/20 without rounding the constant first.
        float2 inverse=pairDiv(float2(21.f,0.f),pairMul(float2(20.f,0.f),v[top]));
        for(int i=0;i<3;i++)v[i]=pairMul(v[i],inverse);
    } else if(shadowScale!=1.f) {
        for(int i=0;i<3;i++)v[i]=pairMul(v[i],float2(shadowScale,0.f));
    }
    float2 r=v[0],g=v[1],b=v[2],rg=pairAdd(r,-g),rb=pairAdd(r,-b),gb=pairAdd(g,-b);
    float2 rr=pairMul(r,r),gg=pairMul(g,g),bb=pairMul(b,b);
    const float2 basis[19]={r,g,b,pairMul(r,rg),pairMul(r,rb),pairMul(g,gb),pairMul(g,-rg),pairMul(b,-rb),
        pairMul(rr,rg),pairMul(rr,rb),pairMul(gg,-rg),pairMul(gg,gb),pairMul(bb,-rb),pairMul(bb,-gb),
        pairMul(pairMul(r,g),rb),pairMul(pairMul(r,b),rg),pairMul(pairMul(g,b),-rg),
        float2(log((r.x+.005f)/(g.x+.005f)),0.f),float2(log((r.x+.005f)/(b.x+.005f)),0.f)};
    float3 nn;
    for(int i=0;i<3;i++) {
        float2 sum=0.f;
        for(int k=0;k<19;k++)
            sum=pairAdd(sum,pairMul(float2(p.coefficients[i][k],p.coefficientsLow[i][k]),basis[k]));
        nn[i]=sum.x+sum.y;
    }
    return nn;
}

inline float3 profileLinear(float3 sensor,float3 x,CAMERA_CUBE table,
                        CAMERA_PARAMS p,CAMERA_PQ lut,CAMERA_FLAG extended) {
    float gain=max(1.f,max(x.r,max(x.g,x.b))/1.05f);
    float3 v=max(x/gain,0.f),matrixValue=apply3(p.toLinear,x);
    float r=v.r,g=v.g,b=v.b,lo=min(r,min(g,b)),hi=max(r,max(g,b));
    float w=smoothstep(0.f,.002f,lo)*smoothstep(.005f,.020f,hi)*smoothstep(0.f,.002f,hi-lo);
    extended=true;
    if(w==0.f)return matrixValue;
    // As in Anchor::xyz, measure the weights before scaling. Only the
    // nonlinear branch receives the temporary exposure and its inverse.
    const float shadowEnd=.10f, xyzFloor=1.f/84.97f;
    float shadowScale=1.f,t=0.f;
    if(hi<shadowEnd) {
        t=max(0.f,hi/shadowEnd-.5f);
        shadowScale=shadowEnd*(.75f+t*t)/hi;
        r*=shadowScale;g*=shadowScale;b*=shadowScale;
    }
    const float basis[19]={r,g,b,r*(r-g),r*(r-b),g*(g-b),g*(g-r),b*(b-r),
        r*r*(r-g),r*r*(r-b),g*g*(g-r),g*g*(g-b),b*b*(b-r),b*b*(b-g),
        r*g*(r-b),r*b*(r-g),g*b*(g-r),log((r+.005f)/(g+.005f)),log((r+.005f)/(b+.005f))};
    float3 nn=0;
    for(int k=0;k<19;k++) {
        float3 term=float3(p.coefficients[0][k],p.coefficients[1][k],p.coefficients[2][k]);
        nn=fma(term, float3(basis[k],basis[k],basis[k]),nn);
    }
    float3 low=triple(p.low),span=triple(p.span);
    float3 jab=encodeJz(max(nn,xyzFloor),p,lut);
    if(!all(isfinite(jab)))return jab;
    // Measure distance from either bound directly to avoid cancellation
    // in the uppermost cell. Test support before the cubic ramp rounds to 1.
    float3 edge=min(jab-low,triple(p.high)-jab)/span;
    float distance=min(edge.x,min(edge.y,edge.z));
    const float guard=.0001f;
    if(distance>=-guard && distance<=1.f/32+guard) {
        nn=edgeFit(sensor,p,shadowScale);
        jab=encodeJz(max(nn,xyzFloor),p,lut);
        // Subtract the nearest floats first, then restore the tail of each
        // bound. A rounded upper bound can move the extension mask by one ULP.
        edge=min((jab-low)-triple(p.lowTail),(triple(p.high)-jab)+triple(p.highTail))/span;
        distance=min(edge.x,min(edge.y,edge.z));
    }
    if(hi<shadowEnd) {
        float confidence=smoothstep(xyzFloor,1.5f*xyzFloor,min(nn.x,min(nn.y,nn.z)));
        w*=confidence+(1.f-confidence)*smoothstep(0.f,1.f,2.f*t);
    }
    float3 q=saturate((jab-low)/span);
    w*=smoothstep(0.f,1.f/32,distance);
    extended=gain>1.f || lo<.002f || hi<shadowEnd || hi-lo<.002f || distance<1.f/32;
    if(w==0.f)return matrixValue;
    float3 mapped=lookup(table,q,low,span);
    return decodeJz(mapped,p,lut)*(gain*w/shadowScale)+matrixValue*(1.f-w);
}

#ifdef ORIGIN_HLSL
#undef fma
#undef fract
#else
kernel void cameraPass(device const packed_float3 *sensor [[buffer(0)]],
                       CAMERA_CUBE table [[buffer(1)]],
                       constant const CameraUniforms &p [[buffer(2)]],
                       device packed_float3 *ap1 [[buffer(3)]],
                       device atomic_uint *stats [[buffer(4)]],
                       CAMERA_PQ lut [[buffer(5)]],
                       uint i [[thread_position_in_grid]]) {
    if(i>=uint(p.count))return;
    float3 value=apply3(p.tint,float3(sensor[i])*triple(p.multiplier));
    bool extended=false;
    if(p.profiled)value=profileLinear(float3(sensor[i]),value,table,p,lut,extended);
    if(!all(isfinite(value)))atomic_store_explicit(stats+1,1u,memory_order_relaxed);
    if(extended && i>=uint(p.first) && i<uint(p.end))atomic_fetch_add_explicit(stats,1u,memory_order_relaxed);
    ap1[i]=packed_float3(value);
}
#endif
#undef CAMERA_PARAMS
#undef CAMERA_PQ
#undef CAMERA_CUBE
#undef CAMERA_FLAG
#endif
