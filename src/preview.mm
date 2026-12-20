#import <Metal/Metal.h>
#include "preview.h"
#include "preview_kernel.h"
#include "display.h"
#include <QDebug>
#include <QFile>
#include <algorithm>
#include <cstring>
#include <mutex>

namespace origin {
static_assert(sizeof(ScenePixel)==12 && sizeof(Sample)==36 && sizeof(PreviewSegment)==24);
static_assert(sizeof(int)==4 && sizeof(float)==4 && sizeof(QRgb)==4);

// The owning SceneBuffer expires when its camera settings, raster or region
// change. Never key this resource by a vector address that can be recycled.
struct MetalInput {
    id<MTLBuffer> rgb=nil;
};

namespace {
void pack(float *out,Matrix m) {
    for(auto v:{m.a,m.b,m.c})for(int c=0;c<3;c++)*out++=float(v[c]);
}

void configure(const PreviewPass &job,PreviewUniforms &p,std::vector<PreviewSegment> &segments) {
    p.width=job.area.width();p.height=job.area.height();
    p.offset=job.area.y()*job.stride+job.area.x();p.stride=job.stride;
    p.sx=job.sx;p.sy=job.sy;p.target=job.target;p.hasGains=!job.gains.empty();
    pack(p.correction,job.correction);
    pack(p.toP3,ap1ToDisplayP3());
    pack(p.to709,displayP3To709());
    const auto &t=job.tone;
    p.exposure=t.exposure;p.pivot=t.pivot;p.contrast=t.contrast;p.rgbContrast=t.rgbContrast;
    p.blacks=t.blacks;p.shadows=t.shadows;p.highlights=t.highlights;p.whites=t.whites;
    p.add=t.add;p.subtract=t.subtract;
    for(int c=0;c<3;c++) {
        p.black[c]=job.levels.black[c];
        p.inverseRange[c]=1./(job.levels.white[c]-job.levels.black[c]);
    }
    for(int k=0;k<8;++k) {
        const auto &curve=job.edit.curves[k/4][k%4];
        if(curve.size()==2 && curve.first()==QPointF(0,0) && curve.last()==QPointF(1,1))continue;
        p.first[k]=int(segments.size());
        p.count[k]=int(curve.size())-1;
        for(int i=0;i<p.count[k];i++) {
            const auto a=curve[i],b=curve[i+1];
            const auto slope=curveSlopes(curve,i);
            const double h=b.x()-a.x();
            segments.push_back({float(a.x()),float(b.x()),float(a.y()),float(b.y()),
                                float(h*slope[0]),float(h*slope[1])});
        }
    }
}

// Only one preview is in flight in the UI. Serialize use of shared scratch
// even if two independent photos are submitted by different workers.
struct Device {
    std::mutex lock;
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue=[gpu newCommandQueue];
    id<MTLComputePipelineState> pipeline=nil;
    id<MTLBuffer> gains=nil,curves=nil,pixels=nil,scopes=nil,invalid=nil;

    Device() {
        if(!queue)return;
        QFile drt(":/src/drt_kernel.h"),shader(":/src/preview_kernel.h");
        if(!drt.open(QIODevice::ReadOnly) || !shader.open(QIODevice::ReadOnly)) {
            qWarning()<<"Missing Metal preview resources. Using CPU.";
            return;
        }
        QByteArray code=drt.readAll()+'\n'+shader.readAll();
        auto options=[MTLCompileOptions new];
        if(@available(macOS 15.0,*)) {
            options.mathMode=MTLMathModeSafe;
            options.mathFloatingPointFunctions=MTLMathFloatingPointFunctionsPrecise;
        } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            options.fastMathEnabled=NO;
#pragma clang diagnostic pop
        }
        NSError *error=nil;
        auto library=[gpu newLibraryWithSource:QString::fromUtf8(code).toNSString()
                                      options:options error:&error];
        auto fn=[library newFunctionWithName:@"previewPass"];
        if(fn)pipeline=[gpu newComputePipelineStateWithFunction:fn error:&error];
        if(!pipeline)qWarning()<<"Metal preview unavailable"<<QString::fromNSString(error.localizedDescription);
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

    bool run(std::shared_ptr<MetalInput> &cache,const PreviewPass &job,QImage &image,QPoint dest) {
        std::lock_guard guard(lock);
        if(!pipeline)return false;
        PreviewUniforms p{};
        std::vector<PreviewSegment> segments;
        configure(job,p,segments);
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
        if(!reserve(gains,job.gains.size_bytes()) || !reserve(curves,curveBytes) ||
           !reserve(pixels,bytes) || !reserve(scopes,job.samples.size_bytes()) ||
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
        [encoder setBuffer:gains offset:0 atIndex:1];
        [encoder setBuffer:curves offset:0 atIndex:2];
        [encoder setBytes:&p length:sizeof(p) atIndex:3];
        [encoder setBuffer:pixels offset:0 atIndex:4];
        [encoder setBuffer:scopes offset:0 atIndex:5];
        [encoder setBuffer:invalid offset:0 atIndex:6];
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
        // Publish both destinations only after the complete dispatch succeeded.
        const auto *src=static_cast<const QRgb *>(pixels.contents);
        for(int y=0;y<p.height;y++)
            std::memcpy(image.scanLine(dest.y()+y)+4*dest.x(),src+y*p.width,4*p.width);
        if(!job.samples.empty())std::memcpy(job.samples.data(),scopes.contents,job.samples.size_bytes());
        if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
            qInfo()<<"Metal preview"<<job.area.size()<<(reused?"cached AP1":"uploaded AP1")
                   <<(job.samples.empty()?"detail":"overview");
        return true;
    }
};
} // namespace

bool renderMetal(std::shared_ptr<MetalInput> &cache,const PreviewPass &job,QImage &image,QPoint dest) {
    if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU"))return false;
    @autoreleasepool {
        static Device device;
        return device.run(cache,job,image,dest);
    }
}
} // namespace origin
