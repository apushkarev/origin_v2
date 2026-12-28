#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
#pragma once
namespace origin {
#endif
struct PreviewSegment {
    float x0,x1,y0,y1,left,right;
};
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
} // namespace origin
#else
inline float stops(float x) {
#ifdef ORIGIN_HLSL
    // Keep the endpoints exact even when DXC reassociates the logarithm.
    // An interior sample is interpreted as invertible by the scope tools.
    if(x<=.000703125f)return 0.f;
    if(x>=2.88f)return 1.f;
#endif
    return saturate((log2(max(x,.000703125f)/.18f)+8.f)/12.f);
}

inline float interpolateSegment(float x,PreviewSegment q) {
    float t=saturate((x-q.x0)/(q.x1-q.x0));
    return saturate(q.y0+(q.y1-q.y0)*t*t*(3-2*t)+t*(1-t)*((1-t)*q.left-t*q.right));
}

#ifdef ORIGIN_HLSL
template<typename Params>
inline float curve(float x,int k,Params p,StructuredBuffer<PreviewSegment> segments) {
#else
// Same piecewise Hermite spline as evaluate(). The CPU supplies the
// tangents for each real interval, so even very close knots stay sharp.
template<typename Params>
inline float curve(float x,int k,constant const Params &p,
                   device const PreviewSegment *segments) {
#endif
    int count=p.count[k];
    if(!count)return x;
    int a=p.first[k],b=a+count-1;
    while(a<b) {
        int mid=(a+b)/2;
        if(x<=segments[mid].x1)b=mid;
        else a=mid+1;
    }
    return interpolateSegment(x,segments[a]);
}
#endif
