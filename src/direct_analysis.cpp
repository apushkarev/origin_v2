#include "direct_compute.h"
#include "preview_params.h"
#include "rankCodes_dxil.h"
#include "rankLimits_dxil.h"
#include "rankMask_dxil.h"
#include <bit>
#include <QDebug>

namespace origin {
bool autoCandidatesDirect(const Plane &cache,const PreviewPass &pass,std::vector<unsigned> &indices) {
    const size_t count=pass.input.size();
    if(!count || count>directPixelLimit || size_t(pass.area.width())*pass.area.height()!=count ||
       (!pass.gains.empty() && pass.gains.size()!=count))return false;
    AnalysisParams p{};
    std::vector<PreviewSegment> segments;
    previewParams::configure(pass,p.grade,segments);
    if(segments.empty())segments.emplace_back();
    p.channels=pass.edit.autoCurve==AutoCurve::PerChannel?3:1;
    std::vector<unsigned> bits((count+31)/32);
    if(!DirectBatch::run([&](DirectBatch &batch) {
        auto input=cache?cache:batch.upload(pass.input.data(),pass.input.size_bytes());
        auto gains=pass.gains.empty()?input:batch.upload(pass.gains.data(),pass.gains.size_bytes());
        auto curves=batch.upload(segments.data(),segments.size()*sizeof(PreviewSegment));
        auto codes=batch.blank(8*count);
        auto bins=batch.zeros(8*p.channels*4096);
        auto limits=batch.blank(2*p.channels*sizeof(int));
        auto selected=batch.blank(bits.size()*sizeof(unsigned));
        batch.pass(rankCodesDxil,p,int(count),{input,gains,curves},{codes,bins});
        batch.pass(rankLimitsDxil,p,2*p.channels*256,{bins},{limits});
        batch.pass(rankMaskDxil,p,int(bits.size()),{codes,limits},{selected});
        batch.copy(selected,bits.data(),bits.size()*sizeof(unsigned));
    }))return false;
    for(size_t i=0;i<bits.size();++i)
        for(auto value=bits[i];value;value&=value-1)
            indices.push_back(unsigned(32*i+std::countr_zero(value)));
    if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
        qInfo()<<"Direct3D 12 Auto Curves"<<p.channels<<"channels,"<<indices.size()<<"of"<<count<<"candidates";
    return indices.size()>count/1000;
}
} // namespace origin
