#pragma once
#include "preview.h"
#include "camera_kernel.h"
#include "preview_kernel.h"
#include "display.h"

namespace origin::previewParams {
inline void pack(float *out,Matrix m) {
    for(auto v:{m.a,m.b,m.c})for(int c=0;c<3;c++)*out++=float(v[c]);
}

// Fold constant transforms in double precision before quantizing for the GPU.
inline Matrix compose(Matrix left,Matrix right) {
    auto row=[&](Vec v){return right.a*v.x+right.b*v.y+right.c*v.z;};
    return {row(left.a),row(left.b),row(left.c)};
}

inline void initTransfer(CameraTransfer &lut) {
    for(int i=0;i<=kPqIntervals;++i)
        lut.forward[i]=float(jz::pq(std::ldexp(1.+(i%2048)/2048.,i/2048-10))-.5);
    for(int i=0;i<=kInverseIntervals;++i)lut.inverse[i]=float(jz::unpq(double(i)/double(kInverseIntervals)));
}

inline CameraUniforms cameraParams(size_t count,const std::shared_ptr<const Anchor> &anchor,
                                   Vec multiplier,Matrix tint,bool xyz=false,int first=0,int length=0) {
    CameraUniforms p{};
    p.count=int(count);
    p.first=first;p.end=length?first+length:p.count;
    for(int i=0;i<3;++i)p.multiplier[i]=float(multiplier[i]);
    pack(p.tint,tint);
    if(anchor) {
        p.profiled=1;
        constexpr Matrix pre{{1.15,0,-.15},{.34,.66,0},{0,0,1}};
        const auto xyzToLms=compose(jz::lms,pre);
        pack(p.toLinear,xyz?anchor->linear:compose(anchor->toAP1,anchor->linear));
        pack(p.toLms,compose(xyzToLms,anchor->to65));
        pack(p.fromLms,compose(xyz?anchor->to50:compose(anchor->toAP1,anchor->to50),xyzToLms.inverse()));
        pack(p.opponent,jz::opponent);pack(p.inverseOpponent,jz::inverseOpponent);
        for(int i=0;i<3;++i) {
            p.low[i]=float(anchor->low[i]);
            p.high[i]=float(anchor->low[i]+anchor->span[i]);
            p.span[i]=float(anchor->span[i]);
            p.lowTail[i]=float(anchor->low[i]-p.low[i]);
            p.highTail[i]=float(anchor->low[i]+anchor->span[i]-p.high[i]);
            for(int k=0;k<19;k++) {
                const double c=anchor->coefficients[i][k];
                p.coefficients[i][k]=float(c);
                p.coefficientsLow[i][k]=float(c-p.coefficients[i][k]);
            }
            for(int j=0;j<3;j++) {
                const double c=(i==0?tint.a:i==1?tint.b:tint.c)[j]*multiplier[j];
                p.balance[3*i+j]=float(c);
                p.balanceLow[3*i+j]=float(c-p.balance[3*i+j]);
            }
        }
    }
    return p;
}

inline void packAdjustments(PreviewUniforms &p,const SceneTone &t,Matrix cat) {
    pack(p.cat,cat);
    p.exposure=t.exposure;p.pivot=t.pivot;p.contrast=t.contrast;p.rgbContrast=t.rgbContrast;
    p.blacks=t.blacks;p.shadows=t.shadows;p.highlights=t.highlights;p.whites=t.whites;
    p.add=t.add;p.subtract=t.subtract;
}
inline void configure(const PreviewPass &job,PreviewUniforms &p,std::vector<PreviewSegment> &segments) {
    p.width=job.area.width();p.height=job.area.height();
    p.offset=job.area.y()*job.stride+job.area.x();p.stride=job.stride;
    p.sx=job.sx;p.sy=job.sy;p.target=job.target;p.hasGains=bool(job.gpuGains) || !job.gains.empty();
    p.printStrength=printColorStrength(job.edit);
#ifdef ORIGIN_D3D12
    if(job.directGains)p.hasGains=1;
#endif
    packAdjustments(p,job.tone,job.postCat);
    pack(p.toP3,ap1ToDisplayP3());
    pack(p.to709,displayP3To709());
    for(int c=0;c<3;c++) {
        p.black[c]=job.levels.black[c];
        p.inverseRange[c]=1./(job.levels.white[c]-job.levels.black[c]);
    }
    for(int k=0;k<8;++k) {
        const auto &curve=job.edit.curves[k/4][k%4];
        packCurve(curve,p.first[k],p.count[k],segments);
    }
}

} // namespace origin::previewParams
