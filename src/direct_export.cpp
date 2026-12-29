#include "direct_compute.h"
#include "dng.h"
#include "dngRange_dxil.h"
#include "dngPack_dxil.h"
#include "preview_params.h"
#include "fit.h"
#include "output.h"
#include "publish.h"
#include "renderExport_dxil.h"
#include "fitHorizontal_dxil.h"
#include "fitVertical_dxil.h"
#include "packRgb_dxil.h"
#include "publishEdges_dxil.h"
#include "publishOutput_dxil.h"

namespace origin {
namespace {
static_assert(sizeof(FitBand)==24 && sizeof(FitTaps)==12 && sizeof(PublishParams)==44);
// RGB triplets need not end on a word boundary. The last word is padded on
// the device only. The next strip begins immediately after its last channel.
void pack(DirectBatch &batch,const Plane &source,uchar *dest,int count,int bits) {
    struct Packing {unsigned channels,bits;} p{unsigned(count)*3,unsigned(bits)};
    const size_t bytes=p.channels*(bits>8?2:1);
    const int words=int((bytes+3)/4);
    auto result=batch.blank(words*4);
    batch.pass(packRgbDxil,p,words,{source},{result});
    batch.copy(result,dest,bytes);
}

Plane resize(DirectBatch &batch,const Plane &source,const FitPlan &fit,
             const FitBand &band,int stride,int offset,int sceneEncoding) {
    struct FitPass {FitBand area;int sourceWidth,offset,sceneEncoding;} p{band,stride,offset,sceneEncoding};
    const int n=band.width*band.sourceRows,m=band.width*band.rows;
    auto horizontal=batch.blank(n*sizeof(ScenePixel));
    auto vertical=batch.blank(m*sizeof(ScenePixel));
    auto axis=[&](const auto &shader,const FitAxis &axis,int count,const Plane &src,const Plane &dst) {
        auto taps=batch.upload(axis.taps.data(),axis.taps.size()*sizeof(FitTaps));
        auto weights=batch.upload(axis.weights.data(),axis.weights.size()*sizeof(float));
        batch.pass(shader,p,count,{src,taps,weights},{dst});
    };
    axis(fitHorizontalDxil,fit.x,n,source,horizontal);
    axis(fitVerticalDxil,fit.y,m,horizontal,vertical);
    return vertical;
}
}

DirectDng::DirectDng(QSize dest,size_t limitBytes):limit(limitBytes),size(dest),thumb(dngThumbSize(dest)) {
    result.thumbnail.resize(thumb.width()*thumb.height());
}

bool DirectDng::add(const Plane &source,const FitPlan *fit,const FitBand &band,int stride) {
    const int n=band.width*band.rows;
    if(!source || !band.xyz || band.width!=size.width() || band.top!=rows || band.rows<=0 ||
       rows+band.rows>size.height() || n>directPixelLimit ||
       source->rgb->GetDesc().Width!=sizeof(ScenePixel)*stride*band.sourceRows)return false;
    auto thumbRow=[&](int y){return int((qint64(y)*thumb.height()+size.height()-1)/size.height());};
    const int first=thumbRow(rows),last=thumbRow(rows+band.rows);
    const int samples=thumb.width()*(last-first);
    struct Range {int count,width,height,top,tw,th,first,samples;};
    Range p{n,band.width,size.height(),rows,thumb.width(),thumb.height(),first,samples};
    Strip strip{source,{},n};
    const size_t bytes=n*sizeof(ScenePixel);
    float range[2]{};
    if(!DirectBatch::run([&](DirectBatch &batch) {
        if(fit)strip.data=resize(batch,source,*fit,band,stride,0,false);
        auto bounds=batch.zeros(2);
        auto thumbSamples=batch.blank(std::max(samples,1)*sizeof(ScenePixel));
        batch.pass(dngRangeDxil,p,std::max(n,samples),{strip.data},{bounds,thumbSamples});
        batch.copy(bounds,range,sizeof(range));
        if(samples)batch.copy(thumbSamples,result.thumbnail.data()+first*thumb.width(),samples*sizeof(ScenePixel));
        if(retained+bytes>limit) {
            strip.spill.resize(n);
            batch.copy(strip.data,strip.spill.data(),bytes);
        }
    }))return false;
    if(strip.spill.empty())retained+=bytes;
    else strip.data.reset();
    low=std::min(low,-double(range[0]));
    high=std::max(high,double(range[1]));
    strips.push_back(std::move(strip));
    rows+=band.rows;
    return true;
}

bool DirectDng::finish() {
    if(rows!=size.height() || strips.empty())return false;
    result.scale=DngScale::fromRange(low,high);
    result.pixels.resize(qsizetype(size.width())*size.height()*6);
    char *dest=result.pixels.data();
    for(auto &strip:strips) {
        struct Params {int count,zero; double step;};
        const Params p{strip.count*3,result.scale.zero,result.scale.step};
        const int words=(p.count+1)/2;
        if(!DirectBatch::run([&](DirectBatch &batch) {
            auto image=strip.data?strip.data:batch.upload(strip.spill.data(),strip.count*sizeof(ScenePixel));
            auto out=batch.blank(words*4);
            batch.pass(dngPackDxil,p,words,{image},{out});
            batch.copy(out,dest,p.count*2);
        }))return false;
        dest+=p.count*2;
        strip={};
    }
    return true;
}

bool exportDirect(const Plane &source,const PreviewPass &pass,const ExportOptions &options,
                  uchar *dst,qint64 &outOfRange,const FitPlan *fit,const FitBand &band,bool floating) {
    if(!source || !dst || (band.xyz && !fit) || pass.target==hdr::Target)return false;
    unsigned clipped=0;
    const bool ok=DirectBatch::run([&](DirectBatch &batch) {
        Plane image=source;
        int offset=pass.area.y()*pass.stride+pass.area.x();
        if(!band.xyz) {
            struct OutputPass {PreviewUniforms grade;int fit;} p{};
            std::vector<PreviewSegment> segments;
            previewParams::configure(pass,p.grade,segments);
            p.grade.sceneEncoding=options.sceneEncoding();
            p.fit=bool(fit);
            const int count=p.grade.width*p.grade.height;
            if(segments.empty())segments.emplace_back();
            auto curves=batch.upload(segments.data(),segments.size()*sizeof(PreviewSegment));
            image=batch.blank(count*sizeof(ScenePixel));
            batch.pass(renderExportDxil,p,count,{source,pass.directGains?pass.directGains:source,curves},{image});
            offset=0;
        }
        if(fit)image=resize(batch,image,*fit,band,pass.area.width(),offset,options.sceneEncoding());
        const int count=band.width*band.rows;
        if(floating || band.xyz || options.format==FileFormat::Exr)batch.copy(image,dst,count*sizeof(ScenePixel));
        else pack(batch,image,dst,count,options.bits());
    },&clipped);
    if(ok)outOfRange+=clipped;
    return ok;
}

bool publishDirect(const PublishSource &src,const PublishParams &p,ScenePixel *view,QByteArray *dest) {
    if(p.target==hdr::Target || src.signal.empty() || src.signal.size()>directPixelLimit)return false;
    const int n=int(src.signal.size());
    return DirectBatch::run([&](DirectBatch &batch) {
        // Slider changes reuse the immutable fitted signal. Access to the
        // cache is serialized with all queue submissions.
        if(!src.direct)src.direct=batch.upload(src.signal.data(),src.signal.size_bytes());
        Plane image=src.direct;
        if(p.amount) {
            auto edges=batch.blank(n*sizeof(float));
            batch.pass(publishEdgesDxil,p,n,{src.direct},{edges});
            image=batch.blank(n*sizeof(ScenePixel));
            batch.pass(publishOutputDxil,p,n,{src.direct,edges},{image});
        }
        if(view)batch.copy(image,view,src.signal.size_bytes());
        else pack(batch,image,reinterpret_cast<uchar *>(dest->data()),n,p.bits);
    });
}
} // namespace origin
