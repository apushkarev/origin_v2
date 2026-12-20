#pragma once
#import <Metal/Metal.h>
#include <QDebug>
#include <QFile>
#include <algorithm>
#include <initializer_list>
#include <memory>
#include <mutex>

namespace origin {
struct SpatialCache;
struct MetalInput {
    id<MTLBuffer> rgb=nil;
    std::mutex spatialLock;
    std::shared_ptr<SpatialCache> spatial;
};

namespace metal {
using Buffer=id<MTLBuffer>;
using Pipeline=id<MTLComputePipelineState>;
inline id<MTLDevice> device() {
    static id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    return gpu;
}
inline Buffer allocate(size_t bytes,bool shared=false) {
    auto gpu=device();
    if(!bytes || bytes>gpu.maxBufferLength)return nil;
    return [gpu newBufferWithLength:bytes options:shared?MTLResourceStorageModeShared:MTLResourceStorageModePrivate];
}
inline Buffer copy(const void *input,size_t bytes) {
    auto gpu=device();
    if(!input || !bytes || bytes>gpu.maxBufferLength)return nil;
    return [gpu newBufferWithBytes:input length:bytes options:MTLResourceStorageModeShared];
}

inline id<MTLLibrary> library(const QByteArray &code) {
    if(!device())return nil;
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
    auto result=[device() newLibraryWithSource:QString::fromUtf8(code).toNSString()
                                      options:options error:&error];
    if(!result)qWarning()<<"Metal compilation failed"<<QString::fromNSString(error.localizedDescription);
    return result;
}
inline id<MTLLibrary> shaders(std::initializer_list<const char *> paths) {
    QByteArray source;
    for(auto path:paths) {
        QFile f(QString::fromLatin1(path));
        if(!f.open(QIODevice::ReadOnly))return nil;
        source+=f.readAll()+'\n';
    }
    return library(source);
}
inline Pipeline kernel(id<MTLLibrary> lib,NSString *name) {
    if(!lib)return nil;
    NSError *error=nil;
    auto fn=[lib newFunctionWithName:name];
    auto state=fn?[device() newComputePipelineStateWithFunction:fn error:&error]:nil;
    if(!state)qWarning()<<"Missing Metal pass"<<QString::fromNSString(name)
                        <<QString::fromNSString(error.localizedDescription);
    return state;
}

// Encoders in a batch share tracked buffers. Wait once, after the last consumer.
class Batch {
    id<MTLCommandBuffer> command;
    bool valid=true;
public:
    explicit Batch(NSString *label) {
        static id<MTLCommandQueue> queue=[device() newCommandQueue];
        command=[queue commandBuffer];
        command.label=label;
        valid=command!=nil;
    }
    void clear(Buffer data) {
        if(!valid || !data){valid=false;return;}
        auto encoder=[command blitCommandEncoder];
        if(!encoder){valid=false;return;}
        [encoder fillBuffer:data range:NSMakeRange(0,data.length) value:0];
        [encoder endEncoding];
    }
    template<class Params>
    void pass(Pipeline fn,const Params &params,size_t count,std::initializer_list<Buffer> buffers) {
        if(!valid || !fn || !count || std::find(buffers.begin(),buffers.end(),nil)!=buffers.end()) {
            valid=false;return;
        }
        auto encoder=[command computeCommandEncoder];
        if(!encoder){valid=false;return;}
        [encoder setComputePipelineState:fn];
        [encoder setBytes:&params length:sizeof(params) atIndex:0];
        NSUInteger slot=1;
        for(auto b:buffers)[encoder setBuffer:b offset:0 atIndex:slot++];
        const auto threads=std::min(4*fn.threadExecutionWidth,fn.maxTotalThreadsPerThreadgroup);
        [encoder dispatchThreadgroups:MTLSizeMake((count+threads-1)/threads,1,1)
                threadsPerThreadgroup:MTLSizeMake(threads,1,1)];
        [encoder endEncoding];
    }
    bool finish() {
        if(!valid)return false;
        [command commit];
        [command waitUntilCompleted];
        if(command.status==MTLCommandBufferStatusCompleted)return true;
        qWarning()<<QString::fromNSString(command.label)<<QString::fromNSString(command.error.localizedDescription);
        return false;
    }
};
}
} // namespace origin
