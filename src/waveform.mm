#include "metal_support.h"
#include "scope_kernel.h"
#include "wave_kernel.h"
#include <QDebug>
#include <cstring>

namespace origin {
namespace {
struct ScopeProgram {
    id<MTLLibrary> lib=metal::shaders({":/src/hdr_kernel.h",":/src/wave_kernel.h",":/src/skin_kernel.h",":/src/scope_kernel.h"});
    metal::Pipeline decode=metal::kernel(lib,@"waveDecode"),pqVertical=metal::kernel(lib,@"waveVertical");
    metal::Pipeline vertical=metal::kernel(lib,@"verticalPass"),horizontal=metal::kernel(lib,@"horizontalPass");
    metal::Pipeline trace=metal::kernel(lib,@"tracePass"),resolve=metal::kernel(lib,@"resolvePass");
    metal::Pipeline count=metal::kernel(lib,@"distribution"),sum=metal::kernel(lib,@"mergeDistribution");
    metal::Pipeline project=metal::kernel(lib,@"vectorBins"),color=metal::kernel(lib,@"vectorColors");
};
const ScopeProgram &scopeProgram() {static const ScopeProgram program;return program;}
metal::Buffer samples(const Frame &f) {
    if(f.scope)return f.scope->buffer->rgb;
    return metal::copy(f.scopeValues().data(),f.scopeValues().size_bytes());
}

metal::Buffer scopeGrid(metal::Batch &batch,const Frame &frame,const WaveSpec &spec) {
    const auto &gpu=scopeProgram();
    const size_t n=size_t(spec.cols)*spec.rows;
    auto temp=metal::allocate(n*sizeof(WaveRGB));
    if(spec.pq) {
        auto decoded=metal::allocate(n*sizeof(WaveRGB));
        batch.pass(gpu.decode,spec,n,{samples(frame),decoded});
        if(!spec.lowPass)return decoded;
        batch.pass(gpu.pqVertical,spec,n,{decoded,temp});
    } else batch.pass(gpu.vertical,spec,n,{samples(frame),temp});
    if(!spec.lowPass)return temp;
    auto filtered=metal::allocate(n*sizeof(WaveRGB));
    batch.pass(gpu.horizontal,spec,n,{temp,filtered});
    return filtered;
}
}

bool runWaveMetal(const Frame &frame,const WaveSpec &s,QImage &out) {
    @autoreleasepool {
        const auto &gpu=scopeProgram();
        const size_t count=size_t(s.width)*s.height;
        auto bins=metal::allocate(count*3*sizeof(Bin)),rgb=metal::allocate(count*4,true);
        metal::Batch batch(@"Origin · waveform");
        batch.clear(bins);
        auto grid=scopeGrid(batch,frame,s);
        batch.pass(gpu.trace,s,frame.scopeValues().size(),{grid,bins});
        batch.pass(gpu.resolve,s,count,{bins,rgb});
        if(!batch.finish())return false;
        std::memcpy(out.bits(),rgb.contents,count*4);
        return true;
    }
}

bool runHistogramMetal(const Frame &f,ScopeBins &out) {
    @autoreleasepool {
        const auto &gpu=scopeProgram();
        const ScopeParams params{int(f.scopeValues().size()),0,0,0,0};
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

bool runVectorMetal(const Frame &f,const WaveSpec &spec,int gain,QImage &out,bool isolate) {
    @autoreleasepool {
        const auto &gpu=scopeProgram();
        const ScopeParams params{int(f.scopeValues().size()),out.width(),gain,isolate,spec.scene};
        auto bins=metal::allocate(2*out.sizeInBytes()),result=metal::allocate(out.sizeInBytes(),true);
        metal::Batch batch(@"Origin · vectorscope");
        batch.clear(bins);
        auto input=scopeGrid(batch,f,spec);
        batch.pass(gpu.project,params,params.count,{input,bins});
        batch.pass(gpu.color,params,size_t(out.width())*out.height(),{input,bins,result});
        if(!batch.finish())return false;
        std::memcpy(out.bits(),result.contents,out.sizeInBytes());
        return true;
    }
}
} // namespace origin
