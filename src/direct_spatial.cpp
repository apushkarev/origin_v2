#include "direct_compute.h"
#include "spatial_kernel.h"
#include "guides_dxil.h"
#include "guidedBox_dxil.h"
#include "reduceBand_dxil.h"
#include "residual_dxil.h"
#include "combine_dxil.h"
#include <QDebug>
#include <algorithm>
#include <cmath>

namespace origin {
struct DirectSpatial {
    struct Base {int radius;Plane values;};
    GuideParams key{};
    Plane stops;
    std::vector<Base> bases;
    std::vector<Plane> levels;
};

// Keep two radii per camera raster. Changing widths and amounts reuses both.
// Frequency bands depend on the original AP1 raster, even when tone changes.
Plane spatialDirect(const Plane &input,int w,int h,int length,const SceneTone &tone,
                    const LocalTone &local,const Equalizer &eq) {
    if(!input || w<=0 || h<=0 || size_t(w)*h>directPixelLimit ||
       input->rgb->GetDesc().Width!=size_t(w)*h*sizeof(ScenePixel))return {};
    int n=w*h,built=0,octaves=0;
    size_t bytes=size_t(n)*sizeof(float);
    Plane result;
    bool ok=DirectBatch::run([&](DirectBatch &batch) {
        GuideParams key{w,h,0,0,float(tone.exposure),float(tone.pivot),float(tone.contrast),float(tone.rgbContrast)};
        auto &cache=input->spatial;
        if(!cache || cache->key.width!=w || cache->key.height!=h) {
            cache=std::make_shared<DirectSpatial>();
        }
        if(key.exposure!=cache->key.exposure || key.pivot!=cache->key.pivot ||
           key.contrast!=cache->key.contrast || key.rgb!=cache->key.rgb) {
            cache->stops=nullptr;
            cache->bases.clear();
        }
        cache->key=key;
        const bool useLocal=local.enabled();
        const int stride=eq.alignment(length);
        const bool useEQ=stride>1 && n>1;
        const Plane blank=input; // full-sized binding for inactive channels
        key.local=useLocal && !cache->stops;
        key.eq=useEQ && cache->levels.empty();
        if(key.local)cache->stops=batch.blank(bytes);
        if(key.eq)cache->levels.push_back(batch.blank(bytes));
        if(key.local || key.eq) {
            auto unused=batch.blank(4);
            batch.pass(guidesDxil,key,n,{input},
                       {key.local?cache->stops:unused,key.eq?cache->levels[0]:unused});
        }
        Plane a=nullptr,b=nullptr;
        Plane unusedPair;
        auto base=[&](const LocalTone::Zone &zone)->Plane {
            if(!useLocal || !zone.amount)return blank;
            const int radius=LocalTone::pixels(zone,length);
            auto &bases=cache->bases;
            auto found=std::find_if(bases.begin(),bases.end(),[&](const DirectSpatial::Base &entry) {
                return entry.radius==radius;
            });
            if(found!=bases.end()) {
                std::rotate(found,found+1,bases.end());
                return bases.back().values;
            }
            auto plane=batch.blank(bytes);
            BoxParams p{w,h,radius,0};
            if(!a){a=batch.blank(2*bytes);b=batch.blank(2*bytes);unusedPair=batch.blank(8);}
            for(;p.axisPass<4;p.axisPass++) {
                int width=p.axisPass%2?h:w,height=p.axisPass%2?w:h;
                batch.pass(guidedBoxDxil,p,width*((height+kRows-1)/kRows),
                           {cache->stops,p.axisPass==0?blank:p.axisPass%2?a:b},
                           {p.axisPass==3?unusedPair:p.axisPass%2?b:a,plane});
            }
            if(bases.size()==2)bases.erase(bases.begin());
            bases.push_back({radius,plane});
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
                auto plane=batch.blank(size_t(x)*y*sizeof(float));
                batch.pass(reduceBandDxil,band,x*y,{cache->levels.back()},{plane});
                cache->levels.push_back(plane);
            }
        }
        Plane delta=blank;
        for(int k=int(bands.size())-1;k>=0;--k) {
            auto p=bands[k];
            p.parent=(k+1<int(bands.size()));
            auto out=batch.blank(size_t(p.w)*p.h*sizeof(float));
            batch.pass(residualDxil,p,p.w*p.h,{cache->levels[k],cache->levels[k+1],delta},{out});
            delta=out;
        }
        MaskParams mask{n,int(useEQ),useLocal?float(local.shadow.amount):0.f,
                        useLocal?float(local.highlight.amount):0.f,float(local.shadow.width),float(local.highlight.width)};
        result=batch.blank(bytes);
        batch.pass(combineDxil,mask,n,{useLocal?cache->stops:blank,dark,light,delta},{result});
        octaves=int(bands.size());
        if(n>8*1024*1024)cache.reset();
    });
    if(ok && qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
        qInfo()<<"Direct3D 12 spatial"<<QSize(w,h)<<"bases built"<<built<<"EQ octaves"<<octaves;
    return ok?result:nullptr;
}
} // namespace origin
