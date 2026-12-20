// Optional measurement on macOS. No photo paths are compiled into Origin.
#import <Metal/Metal.h>
#include "raw.h"
#include "scene.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <algorithm>
using namespace origin;
namespace {
using Plane=std::vector<float>;
struct Settings {int w,h,r;};
struct Device {
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue=[gpu newCommandQueue];
    id<MTLComputePipelineState> surface,box;
    id<MTLBuffer> input,output,tmpA,tmpB;
    Device(size_t n) {
        if(!queue)fail("No Metal device.");
        QFile shader(MASKS_FILE);
        if(!shader.open(QIODevice::ReadOnly))fail(shader.errorString());
        NSString *code=QString::fromUtf8(shader.readAll()).toNSString();
        NSError *error=nil;
        auto options=[MTLCompileOptions new];
        if(@available(macOS 15.0,*))options.mathMode=MTLMathModeSafe;
        auto lib=[gpu newLibraryWithSource:code options:options error:&error];
        if(!lib)fail(QString::fromNSString(error.localizedDescription));
        surface=[gpu newComputePipelineStateWithFunction:[lib newFunctionWithName:@"surface"] error:&error];
        box=[gpu newComputePipelineStateWithFunction:[lib newFunctionWithName:@"box"] error:&error];
        if(!surface || !box)fail(QString::fromNSString(error.localizedDescription));
        input=[gpu newBufferWithLength:n*4 options:MTLResourceStorageModeShared];
        output=[gpu newBufferWithLength:n*4 options:MTLResourceStorageModeShared];
        tmpA=[gpu newBufferWithLength:n*8 options:MTLResourceStorageModePrivate];
        tmpB=[gpu newBufferWithLength:n*8 options:MTLResourceStorageModePrivate];
        if(!input || !output || !tmpA || !tmpB)fail("Could not allocate Metal buffers.");
        printf("%s\n",gpu.name.UTF8String);
    }
    void run(bool guided,const Settings &s,const Plane &ev,Plane &result) {
        @autoreleasepool {
            std::memcpy(input.contents,ev.data(),ev.size()*4);
            auto cmd=[queue commandBuffer];
            for(int pass=0;pass<(guided?4:1);++pass) {
                auto encoder=[cmd computeCommandEncoder];
                auto pipeline=guided?box:surface;
                [encoder setComputePipelineState:pipeline];
                [encoder setBuffer:input offset:0 atIndex:0];
                [encoder setBuffer:output offset:0 atIndex:1];
                [encoder setBytes:&s length:sizeof(s) atIndex:2];
                int length=s.w*s.h;
                if(guided) {
                    [encoder setBuffer:(pass%2?tmpB:tmpA) offset:0 atIndex:3];
                    [encoder setBuffer:(pass%2?tmpA:tmpB) offset:0 atIndex:4];
                    [encoder setBytes:&pass length:sizeof(pass) atIndex:5];
                    length=pass%2?s.h*((s.w+31)/32):s.w*((s.h+31)/32);
                }
                const int block=128;
                [encoder dispatchThreadgroups:MTLSizeMake((length+block-1)/block,1,1)
                        threadsPerThreadgroup:MTLSizeMake(block,1,1)];
                [encoder endEncoding];
            }
            [cmd commit];[cmd waitUntilCompleted];
            if(cmd.status!=MTLCommandBufferStatusCompleted)fail("Metal dispatch failed.");
            result.resize(ev.size());
            std::memcpy(result.data(),output.contents,ev.size()*4);
        }
    }
};
template<class F> double timed(F f) {
    QElapsedTimer timer;timer.start();f();return timer.nsecsElapsed()/1.e6;
}
template<class F> double median(F f) {
    f();
    std::array<double,5> t;
    for(auto &a:t)a=timed(f);
    std::sort(t.begin(),t.end());
    return t[2];
}

void run(const QString &path) {
    auto raw=RawPhoto::open(path);
    const Catalog catalog;
    if(raw->size()!=QSize(6000,4000) || raw->matrixOnly())fail("Expected profiled D3500 at 6000 × 4000.");
    Edit e=raw->defaults(catalog);
    e.values["shadowAmount"]=.8;
    e.values["highlightAmount"]=-.8;
    const auto wb=raw->gains(e)*raw->scale;
    const auto &lamp=raw->profile->at(e.lamp);
    const Vec y{.2722287168,.6740817658,.0536895174};
    constexpr int w=1500,h=1000;
    Device gpu(w*h);
    Plane ev(w*h),cpu,metal;
    for(int v=0;v<h;++v)for(int u=0;u<w;++u) {
        auto ap1=lamp.ap1(raw->camera(4*u+2,4*v+2)*wb);
        ev[v*w+u]=float(std::log2(std::max(y.dot(ap1)/.18,0x1p-20)));
    }
    for(double pct:{.5,1.,2.,4.})for(bool guided:{true,false}) {
        e.values["shadowRadius"]=e.values["highlightRadius"]=pct;
        LocalTone tone(e.values,guided?ToneFilter::Guarded:ToneFilter::Surface);
        Settings setup{w,h,qRound(pct*w/100)};
        auto cpuMs=median([&]{cpu.clear();tone.apply(ev,w,h,cpu);});
        auto gpuMs=median([&]{gpu.run(guided,setup,ev,metal);});
        double peak=0,mean=0;
        for(size_t i=0;i<ev.size();++i) {
            double d=std::abs(std::log2(double(cpu[i])/metal[i]));
            if(!std::isfinite(d))fail("Invalid GPU gain.");
            peak=std::max(peak,d);mean+=d;
        }
        printf("%s r=%d CPU %.2f ms Metal %.2f ms mean %.8g EV peak %.8g EV\n",
               guided?"guarded":"surface",setup.r,cpuMs,gpuMs,mean/ev.size(),peak);
        fflush(stdout);
    }
    e.values["shadowRadius"]=e.values["highlightRadius"]=1;
    e.values["ev"]=.35;e.values["contrast"]=10;e.values["addSat"]=8;
    e.autoCurve=AutoCurve::DarkLight;
    for(auto mode:{ToneFilter::Surface,ToneFilter::Guarded}) {
        e.toneFilter=mode;
        raw->clearCache();
        Frame fit,whole;
        const auto size=raw->size();
        const QRect start(1664,1280,2048,1280),next=start.translated(256,0);
        auto fitMs=timed([&]{fit=raw->renderFit(e,catalog,0,{1920,1280});});
        auto zoomMs=timed([&]{raw->refine(fit,e,catalog,0,{size,start});});
        auto panMs=timed([&]{raw->refine(fit,e,catalog,0,{size,next});});
        auto fullMs=timed([&]{whole=raw->render(e,catalog,0,true);});
        if(whole.levels.json()!=fit.levels.json())fail("Different auto levels");
        auto ref=whole.pixels.copy(next);
        int difference=0,peak=0;
        for(int y=0;y<ref.height();++y)for(int x=0;x<ref.width();++x) {
            auto a=ref.pixel(x,y),b=fit.detail.pixels.pixel(x,y);
            if(a!=b) {
                ++difference;
                for(int c=0;c<24;c+=8)peak=std::max(peak,std::abs(int((a>>c)&255)-int((b>>c)&255)));
            }
        }
        printf("%s fit %.1f zoom %.1f pan %.1f (%d new) full %.1f ms, differing pixels %d, peak %d\n",
               mode==ToneFilter::Surface?"surface":"guarded",fitMs,zoomMs,panMs,fit.newPixels,fullMs,difference,peak);
        fflush(stdout);
        if(peak>1 || fit.newPixels!=256*1280)fail("Viewport mismatch");
    }
}
}
int main(int argc,char **argv) {
    @autoreleasepool {
        QCoreApplication app(argc,argv);
        if(argc!=2)return 2;
        try {run(QString::fromLocal8Bit(argv[1]));}
        catch(const std::exception &e) {fprintf(stderr,"%s\n",e.what());return 1;}
    }
}
