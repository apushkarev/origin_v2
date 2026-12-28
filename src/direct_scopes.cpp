#include "direct_compute.h"
#include "wave_kernel.h"
#include "scope_kernel.h"
#include "verticalPass_dxil.h"
#include "horizontalPass_dxil.h"
#include "tracePass_dxil.h"
#include "resolvePass_dxil.h"
#include "distribution_dxil.h"
#include "mergeDistribution_dxil.h"
#include "vectorBins_dxil.h"
#include "vectorColors_dxil.h"

namespace origin {
namespace {
static_assert(sizeof(WaveRGB)==12 && sizeof(WaveSpec)==36 && sizeof(ScopeParams)==20);
static_assert(sizeof(ScopeBins)==2048*sizeof(unsigned));

Plane samples(DirectBatch &batch,const Frame &frame) {
    // All accesses to a published frame's GPU storage run under the queue lock.
    if(frame.scope && frame.scope->direct)return frame.scope->direct;
    auto values=frame.scopeValues();
    auto input=batch.upload(values.data(),values.size_bytes());
    if(frame.scope)frame.scope->direct=input;
    return input;
}

Plane grid(DirectBatch &batch,const Frame &frame,const WaveSpec &s) {
    int n=s.cols*s.rows;
    auto temp=batch.blank(n*sizeof(WaveRGB));
    batch.pass(verticalPassDxil,s,n,{samples(batch,frame)},{temp});
    if(!s.lowPass)return temp;
    auto filtered=batch.blank(n*sizeof(WaveRGB));
    batch.pass(horizontalPassDxil,s,n,{temp},{filtered});
    return filtered;
}
bool supported(const Frame &frame,const QImage &out) {
    return !qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU") &&
           frame.scopeValues().size()<=directPixelLimit && out.sizeInBytes()<=4*directPixelLimit;
}
}

bool runWaveDirect(const Frame &frame,const WaveSpec &s,QImage &out) {
    if(s.pq || !supported(frame,out))return false;
    const int pixels=s.width*s.height;
    return DirectBatch::run([&](DirectBatch &batch) {
        auto filtered=grid(batch,frame,s);
        auto bins=batch.zeros(3*pixels);
        auto surface=batch.blank(out.sizeInBytes());
        batch.pass(tracePassDxil,s,s.cols*s.rows,{filtered},{bins});
        batch.pass(resolvePassDxil,s,pixels,{bins},{surface});
        batch.copy(surface,out.bits(),out.sizeInBytes());
    });
}

bool runHistogramDirect(const Frame &frame,ScopeBins &out) {
    const int n=int(frame.scopeValues().size());
    if(!n || n>directPixelLimit || qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU"))return false;
    ScopeParams p{n};
    return DirectBatch::run([&](DirectBatch &batch) {
        auto bins=batch.zeros(16*2048);
        auto merged=batch.blank(sizeof(out));
        batch.pass(distributionDxil,p,n,{samples(batch,frame)},{bins});
        batch.pass(mergeDistributionDxil,p,2048,{bins},{merged});
        batch.copy(merged,&out,sizeof(out));
    });
}

bool runVectorDirect(const Frame &frame,const WaveSpec &s,int gain,QImage &out,bool isolate) {
    if(!supported(frame,out))return false;
    const int pixels=s.width*s.height;
    ScopeParams p{s.cols*s.rows,s.width,gain,isolate,s.scene};
    return DirectBatch::run([&](DirectBatch &batch) {
        auto filtered=grid(batch,frame,s);
        auto bins=batch.zeros(2*pixels);
        auto surface=batch.blank(out.sizeInBytes());
        batch.pass(vectorBinsDxil,p,p.count,{filtered},{bins});
        batch.pass(vectorColorsDxil,p,pixels,{filtered,bins},{surface});
        batch.copy(surface,out.bits(),out.sizeInBytes());
    });
}
} // namespace origin
