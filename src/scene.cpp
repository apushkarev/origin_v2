#include "scene.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace origin {
namespace {
double ramp(double low,double high,double value) {
    const double x=std::clamp((value-low)/(high-low),0.,1.);
    return x*x*(3-2*x);
}
constexpr std::array<double,6> scales{.05,.1,.16,.3,.55,1};
constexpr std::array keys{"eq005","eq01","eq016","eq03","eq055","eq1"};
double contrastOffset(double stops,double slope) {
    return 4*(slope-1)*std::tanh(stops/4);
}
}

SceneTone::SceneTone(const QMap<QString,double> &v,ToneFilter filter)
    :exposure(std::exp2(v["ev"])),pivot(v["pivot"]),contrast(std::exp2(v["contrast"]/100)),
     rgbContrast(std::exp2(v["rgbContrast"]/100)),blacks(-v["blacks"]*.008),
     shadows(filter==ToneFilter::Legacy?v["shadowAmount"]:0.),
     highlights(filter==ToneFilter::Legacy?v["highlightAmount"]:0.),
     whites(v["whites"]*.008),
     add(v["addSat"]*.01),subtract(v["subSat"]*.01),
     neutral(contrast==1 && !blacks && !shadows && !highlights && !whites) {}

double SceneTone::gain(double luminance) const {
    if(neutral)return exposure;
    const double s=std::log2(std::max(luminance*exposure/pivot,0x1p-24));
    const double contrastEv=contrastOffset(s,contrast);
    const double t=s+contrastEv;
    // Overlapping zones crossfade over three stops. At opposite extremes
    // the steepest subtraction is 1.6 * 1.5 / 3 = 0.8 EV per stop.
    double zone=0;
    if(t<0) {
        const double split=ramp(-5.75,-2.75,t);
        zone=blacks*ramp(-10,-7,t)*(1-split)+shadows*split*(1-ramp(-2.25,0,t));
    } else {
        const double split=ramp(2.2,5.2,t);
        zone=highlights*ramp(0,1.8,t)*(1-split)+whites*split*(1-ramp(6,9,t));
    }
    return exposure*std::exp2(contrastEv+zone);
}

Vec SceneTone::channelContrast(Vec rgb) const {
    // Both controls see exposed values at the same linear pivot. Keep
    // signed AP1 excursions, and apply exposure once in the shared gain.
    if(rgbContrast!=1) {
        for(int c=0;c<3;++c) {
            const double s=std::log2(std::max(std::abs(rgb[c])*exposure/pivot,0x1p-24));
            rgb[c]*=std::exp2(contrastOffset(s,rgbContrast));
        }
    }
    return rgb;
}

// Guide from exposed and contrasted AP1, before the end trims, EQ and chroma.
// The local mask stays referenced to 18% even when the contrast pivot moves.
float SceneTone::maskStops(Vec rgb,Vec luma) const {
    const double y=luma.dot(channelContrast(rgb))*exposure;
    if(y<=0)return -20;
    const double shift=contrast==1?0:contrastOffset(std::log2(std::max(y/pivot,0x1p-24)),contrast);
    return float(std::max(-20.,std::log2(y/.18)+shift));
}

Vec SceneTone::apply(Vec rgb,Vec luma,double detail) const {
    rgb=channelContrast(rgb);
    return saturate(rgb*(gain(luma.dot(rgb))*detail),luma);
}

Vec SceneTone::saturate(Vec v,Vec luma) const {
    if(!subtract && !add)return v;
    const double peak=std::max({v.x,v.y,v.z});
    if(peak<=0 || (v.x==v.y && v.y==v.z))return v;
    // Density-style control. Keep the strongest channel, reduce weaker
    // channels with a power law, and leave signed undershoots intact.
    if(subtract>0) {
        for(int c=0;c<3;++c)if(v[c]>0)v[c]*=std::pow(v[c]/peak,subtract);
    } else if(subtract<0) {
        v=v+(Vec{peak,peak,peak}-v)*(-subtract);
    }
    if(add) {
        const double y=luma.dot(v);
        v=v+(v-Vec{y,y,y})*add;
    }
    return v;
}

Equalizer::Equalizer(const QMap<QString,double> &v) {
    for(size_t i=0;i<levels.size();++i) {
        levels[i]=float(v[keys[i]]*.008);
        enabled|=levels[i]!=0;
    }
}

namespace {
struct Plane {
    int w,h;
    std::vector<float> p;
    float sample(int x,int y) const {return p[y*w+x];}
    // Integer positions in the coarser plane coincide with even fine pixels.
    float expand(int x,int y) const {
        int x0=x/2,y0=y/2,x1=std::min(w-1,x0+1),y1=std::min(h-1,y0+1);
        float a=sample(x0,y0),b=sample(x0,y1);
        if(x&1) {a=.5f*(a+sample(x1,y0));b=.5f*(b+sample(x1,y1));}
        return y&1?.5f*(a+b):a;
    }
    Plane reduce() const {
        const int nw=(w+1)/2,nh=(h+1)/2;
        Plane out{nw,nh,std::vector<float>(nw*nh)};
        // Separable binomial kernel, clamped borders. Downsample after
        // low-pass filtering and handle the last odd row/column explicitly.
        auto filter=[](const float *row,int stride,int x,int n) {
            int m=std::max(x-1,0),l=std::max(x-2,0);
            int r=std::min(x+1,n-1),t=std::min(x+2,n-1);
            return (row[stride*l]+4*row[stride*m]+6*row[stride*x]+4*row[stride*r]+row[stride*t])/16;
        };
        std::vector<float> line(w);
        for(int y=0;y<nh;++y) {
            for(int x=0;x<w;++x)line[x]=filter(p.data()+x,w,2*y,h);
            for(int x=0;x<nw;++x)out.p[y*nw+x]=filter(line.data(),1,2*x,w);
        }
        return out;
    }
};
}

float Equalizer::weight(double size) const {
    if(size<=scales.front())return levels.front();
    for(size_t i=1;i<scales.size();++i)if(size<=scales[i]) {
        double t=std::log(size/scales[i-1])/std::log(scales[i]/scales[i-1]);
        return std::lerp(levels[i-1],levels[i],float(t));
    }
    // Taper the last control out over one octave instead of boosting global shading.
    return levels.back()*float(std::max(0.,1-std::log2(size/scales.back())));
}

// Anchor downsampling to the whole image, even when developing a strip.
// One active band needs the next coarser plane for its residual.
int Equalizer::alignment(int longEdge) const {
    int align=1;
    if(enabled)for(int stride=1;stride<longEdge;stride*=2) {
        const double spacing=100.*stride/longEdge;
        if(spacing*std::exp2(-.25)>=2)break;
        if(weight(spacing*std::exp2(-.25)) || weight(spacing*std::exp2(.25)))align=2*stride;
    }
    return align;
}

std::vector<float> Equalizer::gains(std::vector<float> luminance,int width,int height,int longEdge) const {
    if(!enabled)return {};
    if(width<1 || height<1 || luminance.size()!=size_t(width)*height)fail("Invalid equalizer plane.");
    if(!longEdge)longEdge=std::max(width,height);
    // Log Y makes the controls independent of exposure. Guard sensor noise.
    for(auto &value:luminance)value=std::log2(std::max(value,0x1p-16f));
    std::vector<Plane> pyramid;
    pyramid.push_back({width,height,std::move(luminance)});
    while(std::max(pyramid.back().w,pyramid.back().h)>1)
        pyramid.push_back(pyramid.back().reduce());

    // Reconstruct just the weighted residuals. Reuse the fine plane for
    // the result. The unmodified parent is needed by the next finer octave.
    Plane delta=pyramid.back();
    std::fill(delta.p.begin(),delta.p.end(),0.f);
    for(int i=int(pyramid.size())-2;i>=0;--i) {
        const Plane &fine=pyramid[i],&coarse=pyramid[i+1];
        // Split each octave at half a stop in scale so adjacent controls
        // such as 0.10% and 0.16% can act separately. The extra separable
        // [1 4 1]/6 adds 1/3 pixel² variance to the current Gaussian level.
        const double spacing=std::ldexp(100.,i)/longEdge;
        const float small=weight(spacing*std::exp2(-.25)),large=weight(spacing*std::exp2(.25));
        std::vector<float> middle;
        if(small!=large) {
            middle.resize(fine.p.size());
            std::vector<float> row(fine.w);
            for(int y=0;y<fine.h;++y) {
                int top=std::max(y-1,0),bottom=std::min(fine.h-1,y+1);
                for(int x=0;x<fine.w;++x)
                    row[x]=(fine.sample(x,top)+4*fine.sample(x,y)+fine.sample(x,bottom))/6;
                for(int x=0;x<fine.w;++x)
                    middle[y*fine.w+x]=(row[std::max(0,x-1)]+4*row[x]+row[std::min(fine.w-1,x+1)])/6;
            }
        }
        Plane output{i==0?std::move(pyramid[0]):Plane{fine.w,fine.h,std::vector<float>(fine.p.size())}};
        for(int y=0;y<fine.h;++y)for(int x=0;x<fine.w;++x) {
            const int j=y*fine.w+x;
            const float v=i==0?output.p[j]:fine.p[j],d=v-coarse.expand(x,y);
            const float band=large*d+(middle.empty()?0.f:(small-large)*(v-middle[j]));
            // Reduce boosts along strong edges to limit bright and dark halos.
            output.p[j]=delta.expand(x,y)+band/(1.f+d*d*.7f);
        }
        delta=std::move(output);
    }
    for(float &offset:delta.p)offset=std::exp2(std::clamp(offset,-1.5f,1.5f));
    return std::move(delta.p);
}
} // namespace origin
