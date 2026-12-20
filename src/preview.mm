#import <Metal/Metal.h>
#include "preview.h"
#include "preview_kernel.h"
#include "camera_kernel.h"
#include "display.h"
#include <QDebug>
#include <QFile>
#include <algorithm>
#include <climits>
#include <cstring>
#include <cmath>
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

// Fold constant transforms in double precision before quantizing for Metal.
Matrix compose(Matrix left,Matrix right) {
    auto row=[&](Vec v){return right.a*v.x+right.b*v.y+right.c*v.z;};
    return {row(left.a),row(left.b),row(left.c)};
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
    id<MTLComputePipelineState> pipeline=nil,camera=nil;
    // Two immutable entries cover the original and edited illuminants.
    struct Table {
        std::weak_ptr<const Anchor> owner;
        id<MTLBuffer> data=nil;
    } tables[2];
    int nextTable=0;
    id<MTLBuffer> transfer=nil;
    id<MTLBuffer> gains=nil,curves=nil,pixels=nil,scopes=nil,invalid=nil;

    Device() {
        if(!queue)return;
        QFile drt(":/src/drt_kernel.h"),shader(":/src/preview_kernel.h");
        if(!drt.open(QIODevice::ReadOnly) || !shader.open(QIODevice::ReadOnly)) {
            qWarning()<<"Missing Metal preview resources. Using CPU.";
            return;
        }
        QByteArray code=drt.readAll()+'\n'+shader.readAll();
        pipeline=compile(code,@"previewPass");
        QFile source(":/src/camera_kernel.h");
        if(pipeline && source.open(QIODevice::ReadOnly))camera=compile(source.readAll(),@"cameraPass");
    }

    id<MTLComputePipelineState> compile(const QByteArray &code,NSString *name) {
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
        auto fn=[library newFunctionWithName:name];
        auto state=fn?[gpu newComputePipelineStateWithFunction:fn error:&error]:nil;
        if(!state)qWarning()<<"Metal preview unavailable"<<QString::fromNSString(name)
                            <<QString::fromNSString(error.localizedDescription);
        return state;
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
                        Vec multiplier,Matrix tint,double &fraction) {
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
        for(int i=0;i<3;++i)p.multiplier[i]=float(multiplier[i]);
        pack(p.tint,tint);
        if(anchor) {
            p.profiled=1;
            constexpr Matrix pre{{1.15,0,-.15},{.34,.66,0},{0,0,1}};
            const auto xyzToLms=compose(jz::lms,pre);
            pack(p.linear,compose(anchor->toAP1,anchor->linear));
            pack(p.toLms,compose(xyzToLms,anchor->to65));
            pack(p.fromLms,compose(compose(anchor->toAP1,anchor->to50),xyzToLms.inverse()));
            pack(p.opponent,jz::opponent);pack(p.inverseOpponent,jz::inverseOpponent);
            for(int i=0;i<3;++i) {
                p.low[i]=float(anchor->low[i]);
                p.high[i]=float(anchor->low[i]+anchor->span[i]);
                p.span[i]=float(anchor->span[i]);
                for(int k=0;k<19;k++)p.coefficients[i][k]=float(anchor->coefficients[i][k]);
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
        fraction=double(stats[0])/p.count;
        return output;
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
Device &device() {static Device instance;return instance;}
} // namespace

MetalPixels cameraInput(size_t count) {
    @autoreleasepool {
        auto &d=device();
        std::lock_guard guard(d.lock);
        return d.allocate(count);
    }
}
MetalPixels cameraToAP1(const MetalPixels &input,const std::shared_ptr<const Anchor> &anchor,
                        Vec multiplier,Matrix tint,double &extensionFraction) {
    @autoreleasepool {
        return device().convert(input,anchor,multiplier,tint,extensionFraction);
    }
}

bool renderMetal(std::shared_ptr<MetalInput> &cache,const PreviewPass &job,QImage &image,QPoint dest) {
    if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU"))return false;
    @autoreleasepool {
        return device().run(cache,job,image,dest);
    }
}
} // namespace origin
