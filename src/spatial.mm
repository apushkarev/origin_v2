#include "metal_support.h"
#include "preview.h"
#include "spatial_kernel.h"
#include <cmath>
#include <cstring>

namespace origin {
namespace {
using namespace metal;
struct SpatialProgram {
    Pipeline guide,box,surface,reduce,band,combine;
    SpatialProgram() {
        auto lib=shaders({":/src/spatial_kernel.h"});
        guide=kernel(lib,@"guides");box=kernel(lib,@"guidedBox");surface=kernel(lib,@"surfaceBox");
        reduce=kernel(lib,@"reduceBand");band=kernel(lib,@"residual");combine=kernel(lib,@"combine");
    }
};

struct Base {int radius;ToneFilter method;Buffer values;};
}
struct SpatialCache {
    GuideParams key{};
    Buffer stops=nil;
    std::vector<Base> bases;
    std::vector<Buffer> levels;
};

// One cache per immutable AP1 raster, including each independently padded
// region. Amount and width edits only change mask application.
std::shared_ptr<MetalInput> spatialMetal(const std::shared_ptr<MetalInput> &input,int w,int h,int length,
                                         Matrix correction,const SceneTone &tone,const LocalTone &local,
                                         const Equalizer &eq,std::span<const float> surface) {
    @autoreleasepool {
        static const SpatialProgram program;
        if(!input || !program.guide || !program.combine)return {};
        std::lock_guard guard(input->spatialLock);
        const int n=w*h;
        const auto bytes=size_t(n)*sizeof(float);
        GuideParams key{w,h,0,0,{},float(tone.exposure),float(tone.pivot),float(tone.contrast),float(tone.rgbContrast)};
        int j=0;
        for(auto v:{correction.a,correction.b,correction.c})for(int c=0;c<3;c++)key.correction[j++]=v[c];
        auto cache=input->spatial;
        if(!cache || cache->key.width!=w || cache->key.height!=h ||
           std::memcmp(key.correction,cache->key.correction,sizeof(key.correction))) {
            cache=std::make_shared<SpatialCache>();
        }
        if(key.exposure!=cache->key.exposure || key.pivot!=cache->key.pivot ||
           key.contrast!=cache->key.contrast || key.rgb!=cache->key.rgb) {
            cache->stops=nil;
            cache->bases.clear();
        }
        cache->key=key;
        // Publish the new cache only on successful completion.
        input->spatial.reset();
        const bool useLocal=local.enabled() && surface.empty();
        const int stride=eq.alignment(length);
        const bool useEQ=stride>1 && n>1;
        auto blank=allocate(16);
        Batch batch(@"Origin · local tone and frequency equalizer");
        key.local=useLocal && !cache->stops;
        key.eq=useEQ && cache->levels.empty();
        if(key.local)cache->stops=allocate(bytes);
        if(key.eq)cache->levels.push_back(allocate(bytes));
        if(key.local || key.eq)batch.pass(program.guide,key,n,
            {input->rgb,key.local?cache->stops:blank,key.eq?cache->levels[0]:blank});
        Buffer a=nil,b=nil;
        int built=0;
        auto base=[&](const LocalTone::Zone &zone)->Buffer {
            if(!useLocal || !zone.amount)return blank;
            const int radius=LocalTone::pixels(zone,length);
            auto &bases=cache->bases;
            auto found=std::find_if(bases.begin(),bases.end(),[&](const Base &entry) {
                return entry.radius==radius && entry.method==local.method;
            });
            if(found!=bases.end()) {
                std::rotate(found,found+1,bases.end());
                return bases.back().values;
            }
            auto plane=allocate(bytes);
            BoxParams p{w,h,radius,0};
            if(local.method==ToneFilter::Guarded) {
                if(!a){a=allocate(2*bytes);b=allocate(2*bytes);}
                for(;p.pass<4;p.pass++) {
                    int width=p.pass%2?h:w,height=p.pass%2?w:h;
                    batch.pass(program.box,p,width*((height+kRows-1)/kRows),
                               {cache->stops,p.pass%2?a:b,p.pass%2?b:a,plane});
                }
            } else batch.pass(program.surface,p,n,{cache->stops,plane});
            if(bases.size()==2)bases.erase(bases.begin());
            bases.push_back({radius,local.method,plane});
            ++built;
            return plane;
        };
        auto dark=base(local.shadow),light=base(local.highlight);
        std::vector<BandParams> bands;
        if(useEQ)for(int step=1,x=w,y=h;step<stride && (x>1 || y>1);step*=2) {
            double spacing=100.*step/length;
            BandParams band{x,y,0,eq.weight(spacing*std::exp2(-.25)),eq.weight(spacing*std::exp2(.25))};
            bands.push_back(band);
            x=(x+1)/2;y=(y+1)/2;
            if(cache->levels.size()==bands.size()) {
                auto plane=allocate(size_t(x)*y*sizeof(float));
                batch.pass(program.reduce,band,x*y,{cache->levels.back(),plane});
                cache->levels.push_back(plane);
            }
        }
        Buffer delta=blank;
        for(int k=int(bands.size())-1;k>=0;--k) {
            auto p=bands[k];
            p.parent=(k+1<int(bands.size()));
            auto out=allocate(size_t(p.w)*p.h*sizeof(float));
            batch.pass(program.band,p,p.w*p.h,{cache->levels[k],cache->levels[k+1],delta,out});
            delta=out;
        }
        MaskParams mask{n,int(useEQ),int(!surface.empty()),useLocal?float(local.shadow.amount):0.f,
                        useLocal?float(local.highlight.amount):0.f,float(local.shadow.width),float(local.highlight.width)};
        auto cpu=surface.empty()?blank:metal::copy(surface.data(),surface.size_bytes());
        auto result=std::make_shared<MetalInput>();
        result->rgb=allocate(bytes);
        batch.pass(program.combine,mask,n,{useLocal?cache->stops:blank,dark,light,delta,cpu,result->rgb});
        if(!batch.finish())return {};
        if(n<=8*1024*1024)input->spatial=cache;
        if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
            qInfo()<<"Metal spatial"<<QSize(w,h)<<"bases built"<<built<<"EQ octaves"<<bands.size()
                   <<"CPU surface"<<!surface.empty();
        return result;
    }
}
} // namespace origin
