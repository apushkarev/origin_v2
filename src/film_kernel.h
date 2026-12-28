// Compiled after Trichromate's linear XYZ kernel and Origin's shared spline.
#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
#pragma once
#include <algorithm>
namespace origin {
#endif
struct FilmParams {
    trichromate::LookTables tables;
    trichromate::Controls controls;
    trichromate::ShaperMapping mapping;
    float toFilm[9],toAP1[9];
    int first[4],count[4],gridSize,size;
};

// The print normalizes XYZ by Y and gives zero gain to nonpositive Y.
// Roll off only negative AP1 channels, with unit slope at zero. Limiting
// undershoot to 1/256 of the peak keeps D50 Y above 4% of that peak even
// for pure blue (.04380648 - (1 - .04380648)/256). No exposure ceiling.
template<typename RGB>
inline RGB filmInputAP1(RGB v) {
#ifdef ORIGIN_HLSL
    float peak=max(v.x,max(v.y,v.z));
    if(peak<=0)return 0;
    float limit=peak*(1.f/256.f);
#else
#ifndef __METAL_VERSION__
    using std::max;
#endif
    const auto peak=max(v.x,max(v.y,v.z));
    if(peak<=0)return RGB{0,0,0};
    const auto limit=peak*(1.f/256.f);
#endif
    for(int c=0;c<3;++c)
        if(v[c]<0)v[c]=limit*(v[c]/(limit-v[c]));
    return v;
}

#if !defined(__METAL_VERSION__) && !defined(ORIGIN_HLSL)
} // namespace origin
#elif defined(__METAL_VERSION__)
inline float3 transformFilm(constant const float *m,float3 v) {
    return float3(dot(float3(m[0],m[1],m[2]),v),
                  dot(float3(m[3],m[4],m[5]),v),
                  dot(float3(m[6],m[7],m[8]),v));
}

kernel void simulateFilm(constant const FilmParams &p [[buffer(0)]],
                         device const packed_float3 *source [[buffer(1)]],
                         device const packed_float3 *grid [[buffer(2)]],
                         device const PreviewSegment *segments [[buffer(3)]],
                         device packed_float3 *dest [[buffer(4)]],
                         uint i [[thread_position_in_grid]]) {
    if(i>=uint(p.size))return;
    float3 v=source[i];
    for(int c=0;c<3;c++)if(p.count[0] || p.count[c+1]) {
        float x=stops(v[c]);
        float y=curve(curve(x,0,p,segments),c+1,p,segments);
        v[c]*=exp2((y-x)*12.f);
    }
    const FilmPixel film{p.tables,p.controls,grid,p.gridSize,1.f,p.mapping};
    const float3 xyz=transformFilm(p.toFilm,filmInputAP1(v));
    dest[i]=packed_float3(transformFilm(p.toAP1,film.linearXYZ(xyz)));
}
#endif
