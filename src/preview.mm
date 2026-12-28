#include "metal_support.h"
#include "preview.h"
#include "output.h"
#include "fit.h"
#include "publish.h"
#include "preview_kernel.h"
#include "camera_kernel.h"
#include "display.h"
#include "hdr_kernel.h"
#include <QDebug>
#include <QFile>
#include <algorithm>
#include <climits>
#include <bit>
#include <cstring>
#include <cmath>
#include <mutex>

namespace origin {
static_assert(sizeof(ScenePixel)==12 && sizeof(Sample)==36 && sizeof(PreviewSegment)==24);
static_assert(sizeof(int)==4 && sizeof(float)==4 && sizeof(QRgb)==4);

namespace {
id<MTLLibrary> previewLibrary() {
    static auto lib=metal::shaders({":/src/hdr_kernel.h",":/src/drt_kernel.h",":/src/skin_kernel.h",":/src/curve_kernel.h",":/src/preview_kernel.h",":/src/fit_kernel.h",":/src/publish_kernel.h"});
    return lib;
}

void pack(float *out,Matrix m) {
    for(auto v:{m.a,m.b,m.c})for(int c=0;c<3;c++)*out++=float(v[c]);
}

// Fold constant transforms in double precision before quantizing for Metal.
Matrix compose(Matrix left,Matrix right) {
    auto row=[&](Vec v){return right.a*v.x+right.b*v.y+right.c*v.z;};
    return {row(left.a),row(left.b),row(left.c)};
}

void packAdjustments(PreviewUniforms &p,const SceneTone &t,Matrix cat) {
    pack(p.cat,cat);
    p.exposure=t.exposure;p.pivot=t.pivot;p.contrast=t.contrast;p.rgbContrast=t.rgbContrast;
    p.blacks=t.blacks;p.shadows=t.shadows;p.highlights=t.highlights;p.whites=t.whites;
    p.add=t.add;p.subtract=t.subtract;
}
void configure(const PreviewPass &job,PreviewUniforms &p,std::vector<PreviewSegment> &segments) {
    p.width=job.area.width();p.height=job.area.height();
    p.offset=job.area.y()*job.stride+job.area.x();p.stride=job.stride;
    p.sx=job.sx;p.sy=job.sy;p.target=job.target;p.hasGains=bool(job.gpuGains) || !job.gains.empty();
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

// Only one preview is in flight in the UI. Serialize use of shared scratch
// even if two independent photos are submitted by different workers.
struct Device {
    std::mutex lock;
    id<MTLDevice> gpu=metal::device();
    id<MTLCommandQueue> queue=[gpu newCommandQueue];
    id<MTLComputePipelineState> pipeline=nil,camera=nil;
    // Two immutable entries cover the original and edited illuminants.
    struct Table {
        std::weak_ptr<const Anchor> owner;
        id<MTLBuffer> data=nil;
    } tables[2];
    int nextTable=0;
    id<MTLBuffer> transfer=nil;
    id<MTLBuffer> gains=nil,curves=nil,pixels=nil,edr=nil,skin=nil,unused=nil,invalid=nil;

    Device() {
        if(!queue)return;
        auto library=previewLibrary();
        pipeline=metal::kernel(library,@"previewPass");
        QFile source(":/src/camera_kernel.h");
        if(pipeline && source.open(QIODevice::ReadOnly))camera=compile(source.readAll(),@"cameraPass");
    }

    id<MTLComputePipelineState> compile(const QByteArray &code,NSString *name) {
        return metal::kernel(metal::library(code),name);
    }

    bool reserve(id<MTLBuffer> __strong &buffer,size_t length) {
        // Bind a valid placeholder for optional inputs even on identity edits.
        length=std::max<size_t>(length,64);
        if(buffer.length<length || (buffer.length>16*1024*1024 && buffer.length/4>length)) {
            buffer=nil;
            if(length>gpu.maxBufferLength)return false;
            buffer=[gpu newBufferWithLength:length options:MTLResourceStorageModeShared];
        }
        return buffer!=nil;
    }

    MetalPixels allocate(size_t n) {
        if(!camera || !pipeline || !n || n>gpu.maxBufferLength/sizeof(ScenePixel))return {};
        auto handle=std::make_shared<MetalInput>();
        handle->rgb=[gpu newBufferWithLength:n*sizeof(ScenePixel) options:MTLResourceStorageModeShared];
        if(!handle->rgb)return {};
        return {handle,{static_cast<ScenePixel *>(handle->rgb.contents),n}};
    }

    id<MTLBuffer> lookupTable(const std::shared_ptr<const Anchor> &anchor) {
        for(auto &entry:tables)if(entry.owner.lock()==anchor)return entry.data;
        if(anchor->cube.size()!=33*33*33*3)return nil;
        auto buffer=[gpu newBufferWithBytes:anchor->cube.data() length:anchor->cube.size()*sizeof(float)
                              options:MTLResourceStorageModeShared];
        if(buffer) {
            auto &slot=tables[nextTable];
            slot.owner=anchor;
            slot.data=buffer;
            nextTable=1-nextTable;
        }
        return buffer;
    }

    MetalPixels convert(const MetalPixels &input,const std::shared_ptr<const Anchor> &anchor,
                        Vec multiplier,Matrix tint,double &fraction,bool xyz,int first,int length) {
        std::lock_guard guard(lock);
        if(!input.buffer || input.pixels.size_bytes()!=input.buffer->rgb.length ||
           input.pixels.size()>size_t(INT_MAX))return {};
        auto output=allocate(input.pixels.size());
        if(!output.buffer || !reserve(invalid,2*sizeof(unsigned)))return {};
        if(!transfer) {
            if(!reserve(transfer,sizeof(CameraTransfer)))return {};
            auto &lut=*static_cast<CameraTransfer *>(transfer.contents);
            for(int i=0;i<=kPqIntervals;++i)
                lut.forward[i]=float(jz::pq(std::ldexp(1.+(i%2048)/2048.,i/2048-10))-.5);
            for(int i=0;i<=kInverseIntervals;++i)lut.inverse[i]=float(jz::unpq(double(i)/double(kInverseIntervals)));
        }
        auto cube=anchor?lookupTable(anchor):input.buffer->rgb;
        if(!cube)return {};
        CameraUniforms p{};
        p.count=int(input.pixels.size());
        p.first=first;p.end=length?first+length:p.count;
        for(int i=0;i<3;++i)p.multiplier[i]=float(multiplier[i]);
        pack(p.tint,tint);
        if(anchor) {
            p.profiled=1;
            constexpr Matrix pre{{1.15,0,-.15},{.34,.66,0},{0,0,1}};
            const auto xyzToLms=compose(jz::lms,pre);
            pack(p.linear,xyz?anchor->linear:compose(anchor->toAP1,anchor->linear));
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
        std::memset(invalid.contents,0,2*sizeof(unsigned));
        auto command=[queue commandBuffer];
        command.label=@"Origin · camera RGB to linear AP1";
        auto encoder=[command computeCommandEncoder];
        if(!encoder)return {};
        [encoder setComputePipelineState:camera];
        [encoder setBuffer:input.buffer->rgb offset:0 atIndex:0];
        [encoder setBuffer:cube offset:0 atIndex:1];
        [encoder setBytes:&p length:sizeof(p) atIndex:2];
        [encoder setBuffer:output.buffer->rgb offset:0 atIndex:3];
        [encoder setBuffer:invalid offset:0 atIndex:4];
        [encoder setBuffer:transfer offset:0 atIndex:5];
        const auto threads=std::min(camera.threadExecutionWidth*4,camera.maxTotalThreadsPerThreadgroup);
        const auto groups=(input.pixels.size()+threads-1)/threads;
        [encoder dispatchThreadgroups:MTLSizeMake(groups,1,1) threadsPerThreadgroup:MTLSizeMake(threads,1,1)];
        [encoder endEncoding];
        [command commit];[command waitUntilCompleted];
        if(command.status!=MTLCommandBufferStatusCompleted) {
            qWarning()<<"Metal camera conversion failed"<<QString::fromNSString(command.error.localizedDescription);
            camera=nil;
            return {};
        }
        const auto *stats=static_cast<const unsigned *>(invalid.contents);
        if(stats[1])return {};
        fraction=double(stats[0])/(p.end-p.first);
        return output;
    }

    bool run(std::shared_ptr<MetalInput> &cache,const PreviewPass &job,QImage &image,QPoint dest) {
        std::lock_guard guard(lock);
        if(!pipeline)return false;
        PreviewUniforms p{};
        std::vector<PreviewSegment> segments;
        configure(job,p,segments);
        p.monitor=int(job.monitor);
        const size_t bytes=size_t(p.width)*p.height*sizeof(QRgb);
        const size_t curveBytes=segments.size()*sizeof(PreviewSegment);
        const bool reused=bool(cache);
        if(!cache) {
            if(job.input.size_bytes()>gpu.maxBufferLength)return false;
            auto input=std::make_shared<MetalInput>();
            input->rgb=[gpu newBufferWithBytes:job.input.data() length:job.input.size_bytes()
                                       options:MTLResourceStorageModeShared];
            if(!input->rgb)return false;
            cache=std::move(input);
        }
        std::shared_ptr<ScopeStorage> scope;
        if(job.overview) {
            const size_t count=size_t((p.width+p.sx-1)/p.sx)*((p.height+p.sy-1)/p.sy);
            scope=std::make_shared<ScopeStorage>();
            scope->buffer=std::make_shared<MetalInput>();
            scope->buffer->rgb=metal::allocate(count*sizeof(Sample),true);
            if(!scope->buffer->rgb)return false;
            scope->values={static_cast<const Sample *>(scope->buffer->rgb.contents),count};
        }
        if(!reserve(gains,job.gains.size_bytes()) || !reserve(curves,curveBytes) ||
           !reserve(pixels,bytes) || !reserve(unused,0) ||
           (p.target==hdr::Target && (!job.edr || job.edr->isNull() || !reserve(edr,bytes*2))) ||
           (p.monitor && !reserve(skin,bytes)) ||
           !reserve(invalid,sizeof(unsigned)))return false;
        if(!job.gains.empty())std::memcpy(gains.contents,job.gains.data(),job.gains.size_bytes());
        if(curveBytes)std::memcpy(curves.contents,segments.data(),curveBytes);
        std::memset(invalid.contents,0,sizeof(unsigned));
        auto command=[queue commandBuffer];
        command.label=@"Origin · linear AP1 to preview";
        auto encoder=[command computeCommandEncoder];
        if(!encoder)return false;
        [encoder setComputePipelineState:pipeline];
        [encoder setBuffer:cache->rgb offset:0 atIndex:0];
        [encoder setBuffer:job.gpuGains?job.gpuGains->rgb:gains offset:0 atIndex:1];
        [encoder setBuffer:curves offset:0 atIndex:2];
        [encoder setBytes:&p length:sizeof(p) atIndex:3];
        [encoder setBuffer:pixels offset:0 atIndex:4];
        [encoder setBuffer:scope?scope->buffer->rgb:unused offset:0 atIndex:5];
        [encoder setBuffer:invalid offset:0 atIndex:6];
        [encoder setBuffer:p.monitor?skin:unused offset:0 atIndex:7];
        [encoder setBuffer:p.target==hdr::Target?edr:unused offset:0 atIndex:8];
        const auto threads=std::min(pipeline.threadExecutionWidth*8,pipeline.maxTotalThreadsPerThreadgroup);
        const auto groups=(size_t(p.width)*p.height+threads-1)/threads;
        [encoder dispatchThreadgroups:MTLSizeMake(groups,1,1) threadsPerThreadgroup:MTLSizeMake(threads,1,1)];
        [encoder endEncoding];
        [command commit];
        [command waitUntilCompleted];
        if(command.status!=MTLCommandBufferStatusCompleted) {
            qWarning()<<"Metal preview failed"<<QString::fromNSString(command.error.localizedDescription);
            pipeline=nil;
            return false;
        }
        if(*static_cast<const unsigned *>(invalid.contents))return false;
        // Publish all destinations only after the complete dispatch succeeded.
        if(p.target==hdr::Target) {
            const auto *half=static_cast<const uchar *>(edr.contents);
            for(int y=0;y<p.height;y++)
                std::memcpy(job.edr->scanLine(dest.y()+y)+8*dest.x(),half+y*p.width*8,8*p.width);
        }
        if(p.monitor) {
            const auto *overlay=static_cast<const QRgb *>(skin.contents);
            for(int y=0;y<p.height;y++)
                std::memcpy(job.skin->scanLine(dest.y()+y)+4*dest.x(),overlay+y*p.width,4*p.width);
        }
        const auto *src=static_cast<const QRgb *>(pixels.contents);
        for(int y=0;y<p.height;y++)
            std::memcpy(image.scanLine(dest.y()+y)+4*dest.x(),src+y*p.width,4*p.width);
        if(job.overview)job.overview->scope=std::move(scope);
        if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
            qInfo()<<"Metal preview"<<job.area.size()<<(reused?"cached AP1":"uploaded AP1")
                   <<(job.overview?"overview":"detail");
        return true;
    }
};
Device &device() {static Device instance;return instance;}
} // namespace

MetalPixels cameraInput(size_t count) {
    @autoreleasepool {
        auto &d=device();
        std::lock_guard guard(d.lock);
        return d.allocate(count);
    }
}
MetalPixels cameraToLinear(const MetalPixels &input,const std::shared_ptr<const Anchor> &anchor,
                        Vec multiplier,Matrix tint,double &extensionFraction,bool xyz,int first,int length) {
    @autoreleasepool {
        return device().convert(input,anchor,multiplier,tint,extensionFraction,xyz,first,length);
    }
}

MetalPixels gradeFilmInput(const std::shared_ptr<MetalInput> &input,size_t count,
                           const SceneTone &tone,Matrix preCat,const std::shared_ptr<MetalInput> &gains) {
    @autoreleasepool {
        static auto lib=previewLibrary();
        static auto kernel=metal::kernel(lib,@"beforeFilm");
        if(!kernel || !input || !count || count>INT_MAX || input->rgb.length<count*sizeof(ScenePixel) ||
           (gains && gains->rgb.length<count*sizeof(float)))return {};
        auto result=cameraInput(count);
        if(!result.buffer)return {};
        PreviewUniforms p{};
        p.width=int(count);
        p.hasGains=bool(gains);
        packAdjustments(p,tone,preCat);
        metal::Batch batch(@"Origin · scene adjustments before film");
        batch.pass(kernel,p,count,{input->rgb,gains?gains->rgb:input->rgb,result.buffer->rgb});
        if(!batch.finish())return {};
        return result;
    }
}

bool exportMetal(const std::shared_ptr<MetalInput> &cache,const PreviewPass &pass,
                 const ExportOptions &options,uchar *dst,qint64 &outOfRange,
                 const FitPlan *fit,const FitBand &band,bool floating) {
    @autoreleasepool {
        static auto lib=previewLibrary();
        static auto rgb=metal::kernel(lib,@"exportRGB");
        if(!cache || !rgb)return false;
        PreviewUniforms p{};
        std::vector<PreviewSegment> segments;
        configure(pass,p,segments);
        p.bits=floating?0:options.bits();
        p.acesCct=options.acesCct();
        const size_t count=size_t(p.width)*p.height;
        const size_t bytes=size_t(band.width)*band.rows*(band.xyz || floating?sizeof(ScenePixel):3*options.channelBytes());
        auto blank=metal::allocate(64);
        auto curves=segments.empty()?blank:metal::copy(segments.data(),segments.size()*sizeof(PreviewSegment));
        auto output=metal::allocate(bytes,true),stats=metal::allocate(2*sizeof(unsigned),true);
        metal::Batch batch(@"Origin · native export");
        batch.clear(stats);
        auto gains=pass.gpuGains?pass.gpuGains->rgb:blank;
        if(!fit) {
            batch.pass(rgb,p,count,{cache->rgb,gains,curves,output,stats});
        } else {
            static auto light=metal::kernel(lib,@"fitLight");
            static auto horizontal=metal::kernel(lib,@"fitHorizontal");
            static auto vertical=metal::kernel(lib,@"fitVertical");
            struct FitPass {FitBand area;int sourceWidth,offset,bits,target,aces;};
            static_assert(sizeof(FitPass)==44 && sizeof(FitTaps)==12);
            const FitPass params{band,p.width,band.xyz?p.offset:0,p.bits,p.target,p.acesCct};
            auto buffer=[](const auto &values){
                return metal::copy(values.data(),values.size()*sizeof(values[0]));
            };
            const size_t middle=size_t(band.width)*band.sourceRows;
            auto linear=band.xyz?cache->rgb:metal::allocate(count*sizeof(ScenePixel));
            auto temp=metal::allocate(middle*sizeof(ScenePixel));
            if(!band.xyz)batch.pass(light,p,count,{cache->rgb,gains,curves,linear,stats});
            batch.pass(horizontal,params,middle,{linear,buffer(fit->x.taps),buffer(fit->x.weights),temp});
            batch.pass(vertical,params,size_t(band.width)*band.rows,
                       {temp,buffer(fit->y.taps),buffer(fit->y.weights),output,stats});
        }
        if(!batch.finish() || static_cast<unsigned *>(stats.contents)[0])return false;
        outOfRange+=static_cast<unsigned *>(stats.contents)[1];
        std::memcpy(dst,output.contents,bytes);
        return true;
    }
}

bool publishMetal(const PublishSource &src,const PublishParams &p,Frame *frame,QByteArray *bytes) {
    @autoreleasepool {
        if(!src.gpu)return false;
        static auto edges=metal::kernel(previewLibrary(),@"publishEdges");
        static auto finish=metal::kernel(previewLibrary(),@"publishFinish");
        const auto n=src.signal.size();
        auto blank=metal::allocate(64);
        auto mask=p.global?metal::allocate(n*sizeof(float)):blank;
        auto output=metal::allocate(frame?n*4:bytes->size(),true);
        auto edr=frame && p.target==hdr::Target?metal::allocate(n*8,true):blank;
        auto skin=p.monitor?metal::allocate(n*4,true):blank;
        auto trace=src.scene.scopeValues();
        auto input=blank;
        if(frame)input=src.scene.scope && src.scene.scope->buffer?
            src.scene.scope->buffer->rgb:metal::copy(trace.data(),trace.size_bytes());
        auto samples=frame?metal::allocate(trace.size_bytes(),true):blank;
        metal::Batch batch(@"Origin · Publish");
        if(p.global)batch.pass(edges,p,n,{src.gpu->rgb,mask});
        batch.pass(finish,p,n,{src.gpu->rgb,mask,output,edr,input,samples,skin});
        if(!batch.finish())return false;
        if(!frame) {
            std::memcpy(bytes->data(),output.contents,bytes->size());
            return true;
        }
        std::memcpy(frame->pixels.bits(),output.contents,n*4);
        if(p.target==hdr::Target)std::memcpy(frame->edr.bits(),edr.contents,n*8);
        if(p.monitor)std::memcpy(frame->skin.bits(),skin.contents,n*4);
        auto scope=std::make_shared<ScopeStorage>();
        scope->buffer=std::make_shared<MetalInput>();
        scope->buffer->rgb=samples;
        scope->values={static_cast<const Sample *>(samples.contents),trace.size()};
        frame->scope=std::move(scope);
        return true;
    }
}

bool autoCandidates(const std::shared_ptr<MetalInput> &cache,const PreviewPass &pass,
                    std::vector<unsigned> &indices) {
    @autoreleasepool {
        static auto lib=metal::shaders({":/src/hdr_kernel.h",":/src/drt_kernel.h",":/src/skin_kernel.h",":/src/curve_kernel.h",":/src/preview_kernel.h",":/src/analysis_kernel.h"});
        static auto rank=metal::kernel(lib,@"rankCodes"),sum=metal::kernel(lib,@"sumCodes"),
                    cut=metal::kernel(lib,@"cutoffs"),select=metal::kernel(lib,@"candidates");
        if(!rank || !sum || !cut || !select)return false;
        AnalysisParams params{};
        std::vector<PreviewSegment> segments;
        configure(pass,params.grade,segments);
        params.channels=pass.edit.autoCurve==AutoCurve::PerChannel?3:1;
        const size_t n=pass.input.size(),words=(n+31)/32,bins=4096*params.channels;
        auto blank=metal::allocate(64);
        auto input=cache?cache->rgb:metal::copy(pass.input.data(),pass.input.size_bytes());
        auto gains=pass.gains.empty()?blank:metal::copy(pass.gains.data(),pass.gains.size_bytes());
        auto curves=segments.empty()?blank:metal::copy(segments.data(),sizeof(PreviewSegment)*segments.size());
        auto codes=metal::allocate(8*n),parts=metal::allocate(8*4*bins),dist=metal::allocate(4*bins);
        auto limits=metal::allocate(24),mask=metal::allocate(4*words,true),invalid=metal::allocate(4,true);
        metal::Batch batch(@"Origin · Auto Curves endpoint analysis");
        batch.clear(parts);batch.clear(invalid);
        batch.pass(rank,params,n,{input,gains,curves,codes,parts,invalid});
        batch.pass(sum,params,bins,{parts,dist});
        batch.pass(cut,params,params.channels*2,{dist,limits});
        batch.pass(select,params,words,{codes,limits,mask});
        if(!batch.finish() || *static_cast<const unsigned *>(invalid.contents))return false;
        auto bits=static_cast<const unsigned *>(mask.contents);
        for(size_t i=0;i<words;++i)for(unsigned v=bits[i];v;v&=v-1)
            indices.push_back(unsigned(32*i+std::countr_zero(v)));
        if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
            qInfo()<<"Metal Auto Curves"<<params.channels<<"channels,"<<indices.size()<<"of"<<n<<"candidates";
        return indices.size()>n/1000;
    }
}

bool renderMetal(std::shared_ptr<MetalInput> &cache,const PreviewPass &job,QImage &image,QPoint dest) {
    if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU"))return false;
    @autoreleasepool {
        return device().run(cache,job,image,dest);
    }
}
} // namespace origin
