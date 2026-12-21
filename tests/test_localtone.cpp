#include "scene.h"
#include "edits.h"
#include <QCoreApplication>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace origin;
namespace {
using Plane=std::vector<float>;
void check(bool ok,const char *why) {if(!ok)fail(why);}
double smooth(double x) {x=std::clamp(x,0.,1.);return x*x*(3-2*x);}

// Slow definition, independent of production box sums and cache.
double reference(const Plane &v,int w,int h,int i,int r) {
    auto window=[&](int j,auto sample){
        double sum=0;
        for(int y=j/w-r;y<=j/w+r;++y)for(int x=j%w-r;x<=j%w+r;++x)
            sum+=sample(std::clamp(y,0,h-1)*w+std::clamp(x,0,w-1));
        return sum/((2*r+1)*(2*r+1));
    };
    return window(i,[&](int j){
        double mean=window(j,[&](int k){return v[k];});
        double var=window(j,[&](int k){return (v[k]-mean)*(v[k]-mean);});
        double eps=.55*.55,u=var/eps;
        double slope=var/(var+eps/(1+u*u));
        return mean+slope*(v[i]-mean);
    });
}

void masks(const Catalog &c) {
    auto v=c.defaults.values;
    Plane gain;
    LocalTone(v,ToneFilter::Guarded).apply({},1,1,gain);
    check(gain.empty(),"Neutral edit allocated a gain plane");
    v["shadowAmount"]=.8;v["highlightAmount"]=-.8;
    {
        constexpr auto filter=ToneFilter::Guarded;
        for(float level:{-20.f,-10.f,-8.f,-4.f,-2.f,0.f,2.f,4.f,11.f}) {
            gain.clear();
            LocalTone(v,filter).apply({level},1,1,gain);
            const double expected=.8*(smooth(-level/4)-smooth(level/4))*smooth((level+10)/4);
            check(std::abs(std::log2(gain[0])-expected)<2e-6,"Incorrect plateau, gray or black guard");
        }
        // With the narrowest width and full strength, a gradual input ramp
        // should retain order and the high end should keep rising past white.
        Plane ramp(801);
        for(int i=0;i<801;++i)ramp[i]=float(i-400)/32;
        auto narrow=v;
        narrow["shadowWidth"]=narrow["highlightWidth"]=2;
        gain.clear();
        LocalTone(narrow,filter).apply(ramp,801,1,gain);
        for(int i=1;i<801;++i)
            check(ramp[i]+std::log2(gain[i])>ramp[i-1]+std::log2(gain[i-1]),"Ramp reversal");
    }
    const Vec y{.2722287168,.6740817658,.0536895174};
    v["ev"]=1;v["pivot"]=.28;v["rgbContrast"]=19;v["contrast"]=-24;
    SceneTone tone(v);
    Vec rgb{.13,.28,.31};
    check(std::abs(tone.maskStops(rgb,y)-std::log2(y.dot(tone.apply(rgb,y))/.18))<1e-6,
          "Guide disagrees with exposed and contrasted AP1");
    check(tone.maskStops({-.1,0,0},y)==-20,"Negative guide input");
}

void kernels(const Catalog &c) {
    constexpr int w=401,h=17;
    Plane ev(w*h);
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)
        ev[y*w+x]=float((x<190?-2.1:1.75)+.75*std::sin(.21*x+.33*y)+.18*std::cos(x*.45-y));
    ev[w*4+20]=-20;
    ToneCache cache;
    auto v=c.defaults.values;
    v["shadowAmount"]=.54;v["highlightAmount"]=-.73;
    v["shadowWidth"]=3.1;v["highlightWidth"]=4.8;
    v["shadowRadius"]=.25;v["highlightRadius"]=.75;
    auto plane=[&](ToneFilter filter,ToneCache *target=nullptr){
        Plane g;
        LocalTone(v,filter).apply(ev,w,h,g,target);
        return g;
    };
    {
        constexpr auto filter=ToneFilter::Guarded;
        const auto gains=plane(filter,&cache);
        for(int i=0;i<w*h;i+=17) {
            double s=reference(ev,w,h,i,1),t=reference(ev,w,h,i,3);
            double expected=(.54*smooth(-s/3.1)-.73*smooth(t/4.8))*smooth((ev[i]+10.)/4);
            check(std::abs(std::log2(gains[i])-expected)<2e-6,"Independent masks differ from definition");
        }
        Plane combined(w*h,1.2f);
        LocalTone(v,filter).apply(ev,w,h,combined,&cache);
        for(int i=0;i<w*h;++i)check(std::abs(combined[i]-1.2*gains[i])<1e-6,"Lost EQ gain");
        v["shadowAmount"]=0;
        auto bright=plane(filter);
        v["shadowRadius"]=3;
        check(plane(filter)==bright,"Inactive radius affects other zone");
        v["shadowAmount"]=.54;v["shadowRadius"]=.25;
    }
    ev[2]+=1;
    check(plane(ToneFilter::Guarded,&cache)==plane(ToneFilter::Guarded),"Stale guide after edit");
    v["shadowRadius"]=v["highlightRadius"]=5;
    auto large=plane(ToneFilter::Guarded,&cache);
    check(large==plane(ToneFilter::Guarded),"Large radius cache mismatch");
}

void sidecars(const Catalog &c) {
    auto previous=c.defaults.json();
    previous.remove("toneFilter");
    for(const auto key:{"shadow","highlight"})
        for(auto id:c.sections[key])previous.remove(id);
    previous["shadows"]=31;previous["highlights"]=-17;
    auto e=c.defaults;
    restoreSettings({{"settings",previous}},c,e,{});
    check(e.toneFilter==ToneFilter::Legacy && !LocalTone(e.values,e.toneFilter).enabled(),"Legacy masks active");
    auto tone=SceneTone(e.values,e.toneFilter);
    check(std::abs(std::log2(tone.gain(.18*std::exp2(-2.5)))-.248)<1.e-10 &&
          std::abs(std::log2(tone.gain(.18*4))+.136)<1.e-10,"Legacy rendering changed");
    for(auto filter:{ToneFilter::Legacy,ToneFilter::Guarded}) {
        e.toneFilter=filter;
        auto read=c.defaults;
        restoreSettings({{"settings",e.json()}},c,read,{});
        check(e==read,"Filter did not round trip");
    }
    auto old=e.json();
    old["toneFilter"]="surface";
    auto migrated=c.defaults;
    restoreSettings({{"settings",old}},c,migrated,{});
    check(migrated==e && migrated.json()["toneFilter"]=="guarded","Local mask migration failed");
    for(auto key:{"toneFilter","shadowWidth","highlightRadius","highlightAmount"}) {
        auto broken=e.json();
        broken[key]=-15;
        bool rejected=false;
        try {restoreSettings({{"settings",broken}},c,e,{});}
        catch(const std::exception &){rejected=true;}
        check(rejected,"Invalid filter settings accepted");
    }
}
} // namespace
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
        Catalog c;
        masks(c);kernels(c);sidecars(c);
    } catch(const std::exception &e) {fprintf(stderr,"%s\n",e.what());return 1;}
}
