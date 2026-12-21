#include "localtone.h"
#include "profile.h"
#include <algorithm>
#include <cmath>
#include <future>
#include <thread>

namespace origin {
namespace {
using Plane=std::vector<float>;
constexpr double epsilon=.55*.55;

double smooth(double t) {
    t=std::clamp(t,0.,1.);
    return t*t*(3-2*t);
}

// Independent strips, including their full halo. A failed allocation in a
// worker reaches the calling render job through the future.
template<class Job> void strips(int size,Job job) {
    int count=std::min((size+31)/32,int(std::clamp(std::thread::hardware_concurrency(),1u,10u)));
    std::vector<std::future<void>> workers;
    for(int i=1;i<count;++i)
        workers.push_back(std::async(std::launch::async,job,size*i/count,size*(i+1)/count));
    job(0,size/count);
    for(auto &worker:workers)worker.get();
}

struct Pair {
    double a=0,b=0;
    void add(Pair v) {a+=v.a;b+=v.b;}
    void remove(Pair v) {a-=v.a;b-=v.b;}
};

// Two coupled box means. Keep only column sums, with replicated edge
// samples. Double accumulators keep variance stable in nearly flat areas.
template<class Sample,class Store>
void box(int w,int h,int r,Sample sample,Store store) {
    const double scale=1./((2.*r+1)*(2.*r+1));
    strips(h,[&](int first,int end){
        std::vector<Pair> columns(w);
        auto row=[&](int y){return std::clamp(y,0,h-1)*w;};
        for(int y=first-r;y<=first+r;++y)
            for(int x=0;x<w;++x)columns[x].add(sample(row(y)+x));
        for(int y=first;y<end;++y) {
            Pair sum;
            for(int x=-r;x<=r;++x)sum.add(columns[std::clamp(x,0,w-1)]);
            for(int x=0;x<w;++x) {
                store(y*w+x,sum.a*scale,sum.b*scale);
                sum.add(columns[std::min(x+r+1,w-1)]);
                sum.remove(columns[std::max(x-r,0)]);
            }
            if(y+1==end)break;
            const int top=row(y-r),bottom=row(y+r+1);
            for(int x=0;x<w;++x) {
                columns[x].remove(sample(top+x));
                columns[x].add(sample(bottom+x));
            }
        }
    });
}

Plane guarded(const Plane &ev,int w,int h,int r) {
    Plane a(ev.size()),b(ev.size()),out(ev.size());
    box(w,h,r,[&](int i){double x=ev[i];return Pair{x,x*x};},[&](int i,double mean,double square){
        const double v=std::max(0.,square-mean*mean),u=v/epsilon;
        // Relax regularization across high-variance boundaries. In a flat
        // window this reduces to the ordinary self-guided filter.
        const double slope=v/(v+epsilon/(1+u*u));
        a[i]=float(slope);
        b[i]=float((1-slope)*mean);
    });
    box(w,h,r,[&](int i){return Pair{a[i],b[i]};},[&](int i,double m,double c){
        out[i]=float(m*ev[i]+c);
    });
    return out;
}

} // namespace

LocalTone::LocalTone(const QMap<QString,double> &v,ToneFilter filter)
    :method(filter),
     shadow{v["shadowAmount"],v.value("shadowWidth",4),v.value("shadowRadius",1)},
     highlight{v["highlightAmount"],v.value("highlightWidth",4),v.value("highlightRadius",1)} {}

int LocalTone::pixels(Zone zone,int length) {
    return std::max(1,qRound(.01*zone.radius*length));
}

int LocalTone::padding(int longEdge) const {
    if(!enabled())return 0;
    const int r=std::max(shadow.amount?pixels(shadow,longEdge):0,
                         highlight.amount?pixels(highlight,longEdge):0);
    return 2*r;
}

void LocalTone::apply(const Plane &ev,int w,int h,Plane &gains,ToneCache *cache,int longEdge) const {
    if(!enabled())return;
    if(w<1 || h<1 || ev.size()!=size_t(w)*h || (!gains.empty() && gains.size()!=ev.size()))
        fail("Invalid local tone plane.");
    if(!longEdge)longEdge=std::max(w,h);
    const int sr=pixels(shadow,longEdge),hr=pixels(highlight,longEdge);
    // Keep up to two radii at preview sizes. Large exports use
    // temporary planes and share a single base when the radii match.
    if(ev.size()>8*1024*1024)cache=nullptr;
    QMutexLocker lock(cache?&cache->mutex:nullptr);
    if(cache && (cache->width!=w || cache->guide!=ev)) {
        cache->entries.clear();
        cache->width=w;
        cache->guide=ev;
    }
    auto withBase=[&](int r,auto use) {
        if(!cache) {use(guarded(ev,w,h,r));return;}
        auto &entries=cache->entries;
        auto found=std::find_if(entries.begin(),entries.end(),[&](const auto &e){
            return e.radius==r;
        });
        if(found==entries.end()) {
            if(entries.size()==2)entries.erase(entries.begin());
            entries.push_back({r,guarded(ev,w,h,r)});
        } else std::rotate(found,found+1,entries.end());
        use(entries.back().base);
    };
    if(gains.empty())gains.resize(ev.size(),1.f);
    auto applyMask=[&](int r,bool dark,bool bright) {
        withBase(r,[&](const Plane &base){
            strips(h,[&](int first,int end){
                for(int i=first*w;i<end*w;++i) {
                    const double s=dark?shadow.amount*smooth(-base[i]/shadow.width):0.;
                    const double t=bright?highlight.amount*smooth(base[i]/highlight.width):0.;
                    // Anchor black using the unfiltered pixel, even beside a bright edge.
                    gains[i]*=float(std::exp2((s+t)*smooth((ev[i]+10.)/4)));
                }
            });
        });
    };
    if(sr==hr)applyMask(sr,shadow.amount!=0,highlight.amount!=0);
    else {
        if(shadow.amount)applyMask(sr,true,false);
        if(highlight.amount)applyMask(hr,false,true);
    }
}
} // namespace origin
