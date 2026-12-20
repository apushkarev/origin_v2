#include "metal_support.h"
#include "scope_kernel.h"
#include "wave_kernel.h"
#include <QDebug>
#include <cstring>

namespace origin {
namespace {
struct MetalWave {
    id<MTLDevice> device=metal::device();
    id<MTLCommandQueue> queue=[device newCommandQueue];
    id<MTLComputePipelineState> passes[4];
    bool ready=false;
    MetalWave() {
        if(!queue)return;
        NSError *error=nil;
        auto source=QString::fromUtf8(resource("src/wave_kernel.h"));
        auto options=[MTLCompileOptions new];
        if(@available(macOS 15.0,*))options.mathMode=MTLMathModeSafe;
        id<MTLLibrary> lib=[device newLibraryWithSource:source.toNSString() options:options error:&error];
        NSArray *names=@[@"verticalPass",@"horizontalPass",@"tracePass",@"resolvePass"];
        for(int i=0;i<4;++i) {
            auto fn=[lib newFunctionWithName:names[i]];
            if(fn)passes[i]=[device newComputePipelineStateWithFunction:fn error:&error];
            if(!fn || !passes[i]) {
                qWarning()<<"Waveform Metal initialization failed"<<QString::fromNSString(error.localizedDescription);
                return;
            }
        }
        ready=true;
    }
};
}

bool runWaveMetal(const Frame &frame,const WaveSpec &s,QImage &out) {
    @autoreleasepool {
        static const MetalWave gpu;
        if(!gpu.ready)return false;
        NSUInteger n=s.rows*s.cols,count=s.width*s.height;
        auto input=frame.scope?frame.scope->buffer->rgb:metal::copy(frame.scopeValues().data(),n*sizeof(Sample));
        auto a=[gpu.device newBufferWithLength:n*sizeof(WaveRGB) options:MTLResourceStorageModePrivate];
        auto b=[gpu.device newBufferWithLength:n*sizeof(WaveRGB) options:MTLResourceStorageModePrivate];
        auto bins=[gpu.device newBufferWithLength:count*3*sizeof(Bin) options:MTLResourceStorageModePrivate];
        auto rgb=[gpu.device newBufferWithLength:count*4 options:MTLResourceStorageModeShared];
        if(!input || !a || !b || !bins || !rgb)return false;
        auto cmd=[gpu.queue commandBuffer];
        auto clear=[cmd blitCommandEncoder];
        [clear fillBuffer:bins range:NSMakeRange(0,bins.length) value:0];
        [clear endEncoding];
        auto pass=[&](int i,id<MTLBuffer> src,id<MTLBuffer> dest,NSUInteger length){
            auto encoder=[cmd computeCommandEncoder];
            auto pipeline=gpu.passes[i];
            [encoder setComputePipelineState:pipeline];
            [encoder setBuffer:src offset:0 atIndex:0];
            [encoder setBuffer:dest offset:0 atIndex:1];
            [encoder setBytes:&s length:sizeof(s) atIndex:2];
            NSUInteger group=pipeline.threadExecutionWidth*4;
            [encoder dispatchThreadgroups:MTLSizeMake((length+group-1)/group,1,1)
                     threadsPerThreadgroup:MTLSizeMake(group,1,1)];
            [encoder endEncoding];
        };
        pass(0,input,a,n);pass(1,a,b,n);pass(2,b,bins,n);pass(3,bins,rgb,count);
        [cmd commit];
        [cmd waitUntilCompleted];
        if(cmd.status!=MTLCommandBufferStatusCompleted)return false;
        std::memcpy(out.bits(),rgb.contents,count*4);
        return true;
    }
}
namespace {
struct ScopeProgram {
    id<MTLLibrary> lib=metal::shaders({":/src/scope_kernel.h"});
    metal::Pipeline count=metal::kernel(lib,@"distribution"),sum=metal::kernel(lib,@"mergeDistribution");
    metal::Pipeline project=metal::kernel(lib,@"vectorBins"),color=metal::kernel(lib,@"vectorColors");
};
const ScopeProgram &scopeProgram() {static const ScopeProgram program;return program;}
metal::Buffer samples(const Frame &f) {
    if(f.scope)return f.scope->buffer->rgb;
    return metal::copy(f.scopeValues().data(),f.scopeValues().size_bytes());
}
}

bool runHistogramMetal(const Frame &f,ScopeBins &out) {
    @autoreleasepool {
        const auto &gpu=scopeProgram();
        const ScopeParams params{int(f.scopeValues().size()),0,0,0};
        auto shards=metal::allocate(16*sizeof(out)),result=metal::allocate(sizeof(out),true);
        metal::Batch batch(@"Origin · scene and display histograms");
        batch.clear(shards);
        batch.pass(gpu.count,params,params.count,{samples(f),shards});
        batch.pass(gpu.sum,params,2048,{shards,result});
        if(!batch.finish())return false;
        std::memcpy(&out,result.contents,sizeof(out));
        return true;
    }
}

bool runVectorMetal(const Frame &f,bool scene,int gain,QImage &out) {
    @autoreleasepool {
        const auto &gpu=scopeProgram();
        const ScopeParams params{int(f.scopeValues().size()),out.width(),int(scene),gain};
        auto input=samples(f),bins=metal::allocate(2*out.sizeInBytes()),result=metal::allocate(out.sizeInBytes(),true);
        metal::Batch batch(@"Origin · vectorscope");
        batch.clear(bins);
        batch.pass(gpu.project,params,params.count,{input,bins});
        batch.pass(gpu.color,params,size_t(out.width())*out.height(),{input,bins,result});
        if(!batch.finish())return false;
        std::memcpy(out.bits(),result.contents,out.sizeInBytes());
        return true;
    }
}
} // namespace origin
