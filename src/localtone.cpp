#include "localtone.h"
#include "profile.h"
#include <algorithm>
#include <cmath>
#include <future>
#include <thread>

namespace origin {
namespace {
using Plane=std::vector<float>;
constexpr double cutoff=1.10;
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

// Direct triangular range kernel. Accumulate across adjacent output pixels
// so the compiler can vectorize the typical Fit preview.
Plane surfaceSmall(const Plane &ev,int w,int h,int r) {
    Plane out(ev.size());
    strips(h,[&](int first,int end){
        Plane line(w+2*r),mass(w),delta(w);
        for(int y=first;y<end;++y) {
            const float *center=ev.data()+y*w;
            std::fill(mass.begin(),mass.end(),0.f);
            std::fill(delta.begin(),delta.end(),0.f);
            for(int v=y-r;v<=y+r;++v) {
                const float *p=ev.data()+std::clamp(v,0,h-1)*w;
                std::fill_n(line.data(),r,*p);
                std::copy_n(p,w,line.data()+r);
                std::fill_n(line.data()+r+w,r,p[w-1]);
                for(int dx=0;dx<=2*r;++dx) {
                    for(int x=0;x<w;++x) {
                        const float d=line[x+dx]-center[x];
                        const float weight=std::max(0.f,float(cutoff)-std::abs(d));
                        mass[x]+=weight;
                        delta[x]+=weight*d;
                    }
                }
            }
            for(int x=0;x<w;++x)out[y*w+x]=center[x]+delta[x]/mass[x];
        }
    });
    return out;
}

// For large radii, slide a histogram down each column. The triangular
// kernel is linear on either side of the center, so count, sum and sum of
// squares integrate every complete bin exactly. Use the bin mean only in
// the three bins cut by the two ends of the triangle and its peak.
struct Moments {
    double count=0,sum=0,square=0;
    void add(double x,double n) {count+=n;sum+=n*x;square+=n*x*x;}
};
Plane surfaceLarge(const Plane &ev,int w,int h,int r) {
    constexpr int half=32;
    constexpr double bins=half/cutoff;
    // Keep all tiles on the same range grid. The guide is floored at −20 EV.
    const auto high=std::max_element(ev.begin(),ev.end());
    constexpr double start=-20.;
    auto index=[&](float v){return half+int((v-start)*bins);};
    Plane out(ev.size());
    strips(w,[&](int first,int end){
        std::vector<Moments> hist(index(*high)+half+1);
        for(int x=first;x<end;++x) {
            std::fill(hist.begin(),hist.end(),Moments{});
            const int left=std::max(x-r,0),right=std::min(x+r,w-1);
            auto addRow=[&](int y,double n){
                const float *p=ev.data()+std::clamp(y,0,h-1)*w;
                for(int u=left;u<=right;++u)hist[index(p[u])].add(p[u],n);
                if(x<r)hist[index(*p)].add(*p,n*(r-x));
                if(x+r>=w)hist[index(p[w-1])].add(p[w-1],n*(x+r-w+1));
            };
            addRow(0,r+1);
            for(int y=1;y<=r;++y)addRow(y,1);
            for(int y=0;y<h;++y) {
                const double c=ev[y*w+x];
                const auto *mid=hist.data()+index(c);
                double mass=0,delta=0;
                for(int k=1;k<half;++k) {
                    const auto &a=mid[-k],&b=mid[k];
                    const double da=a.sum-a.count*c,db=b.sum-b.count*c;
                    mass+=cutoff*(a.count+b.count)+da-db;
                    delta+=cutoff*(da+db)+a.square-b.square-c*(a.sum-b.sum+da-db);
                }
                for(int k:{-half,0,half})if(mid[k].count>0) {
                    const double d=mid[k].sum/mid[k].count-c;
                    const double wt=mid[k].count*std::max(0.,cutoff-std::abs(d));
                    mass+=wt;
                    delta+=d*wt;
                }
                out[y*w+x]=float(c+delta/mass);
                if(y+1<h) {addRow(y-r,-1);addRow(y+r+1,1);}
            }
        }
    });
    return out;
}

Plane filterBase(ToneFilter method,const Plane &guide,int w,int h,int r) {
    if(method==ToneFilter::Guarded)return guarded(guide,w,h,r);
    return r<=16?surfaceSmall(guide,w,h,r):surfaceLarge(guide,w,h,r);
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
    return method==ToneFilter::Guarded?2*r:r;
}

void LocalTone::apply(const Plane &ev,int w,int h,Plane &gains,ToneCache *cache,int longEdge) const {
    if(!enabled())return;
    if(w<1 || h<1 || ev.size()!=size_t(w)*h || (!gains.empty() && gains.size()!=ev.size()))
        fail("Invalid local tone plane.");
    if(!longEdge)longEdge=std::max(w,h);
    const int sr=pixels(shadow,longEdge),hr=pixels(highlight,longEdge);
    // Keep up to two radii per method at preview sizes. Large exports use
    // temporary planes and share a single base when the radii match.
    if(ev.size()>8*1024*1024)cache=nullptr;
    QMutexLocker lock(cache?&cache->mutex:nullptr);
    if(cache && (cache->width!=w || cache->guide!=ev)) {
        cache->entries.clear();
        cache->width=w;
        cache->guide=ev;
    }
    auto withBase=[&](int r,auto use) {
        if(!cache) {use(filterBase(method,ev,w,h,r));return;}
        auto &entries=cache->entries;
        auto found=std::find_if(entries.begin(),entries.end(),[&](const auto &e){
            return e.radius==r && e.filter==method;
        });
        if(found==entries.end()) {
            if(entries.size()==4)entries.erase(entries.begin());
            entries.push_back({method,r,filterBase(method,ev,w,h,r)});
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
