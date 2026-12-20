// Offline comparison only. No research operator is linked into Origin.
#include "raw.h"
#include "scene.h"
#include "display.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QBuffer>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <thread>
#include <atomic>
using namespace origin;
using Field=std::vector<double>;
namespace {
constexpr Vec Y{.2722287168,.6740817658,.0536895174};
constexpr double pivot=.18;
enum Kind {None,Current,Global,Guided,Surface,Adaptive};
struct Trial {QString name;Kind kind;double sigma=0;double radius=1;};
const std::vector<Trial> methods{
    {"original",None},{"current",Current},{"wide",Global},{"guided",Guided,.55},
    {"surface",Surface,.55},{"fine",Guided,.30},{"soft",Surface,1.10},{"adapt",Adaptive,.55}
};
template<class F> void rows(int h,F f) {
    std::atomic_int next{0};
    auto run=[&]{for(;;){int i=next++;if(i>=h)return;f(i);}};
    std::vector<std::thread> pool;
    if(h>64)for(int i=1;i<8;++i)pool.emplace_back(run);
    run();
    for(auto &t:pool)t.join();
}
double smooth(double t) {t=std::clamp(t,0.,1.);return t*t*(3-2*t);}
double shift(double x,double base,double amount=.8,double width=4) {
    // Ramp from gray to a plateau, with a deep-shadow guard tied to
    // unsmoothed Y. Apply one bounded gain to the original linear RGB.
    return amount*(smooth(-base/width)-smooth(base/width))*smooth((x+10)/4);
}
Field box(const Field &z,int w,int h,int r) {
    Field a(z.size()),b(z.size());
    auto line=[&](int n,int stride,const double *in,double *out) {
        auto at=[&](int i){return in[std::clamp(i,0,n-1)*stride];};
        double sum=0;
        for(int i=-r;i<=r;++i)sum+=at(i);
        for(int i=0;i<n;++i) {
            out[i*stride]=sum/(2*r+1);sum+=at(i+r+1)-at(i-r);
        }
    };
    for(int y=0;y<h;++y)line(w,1,z.data()+y*w,a.data()+y*w);
    for(int x=0;x<w;++x)line(h,w,a.data()+x,b.data()+x);
    return b;
}
Field guide(const Field &x,int w,int h,int r,double sigma,bool adaptive) {
    auto m=box(x,w,h,r);
    Field a=x;
    for(auto &v:a)v*=v;
    a=box(a,w,h,r);
    for(size_t i=0;i<a.size();++i) {
        const double v=std::max(0.,a[i]-m[i]*m[i]);
        // Experiment: lower regularization in windows with strong edges.
        // This variant is specific to the study, separate from WGIF.
        const double eps=sigma*sigma,u=v/eps;
        a[i]=v/(v+(adaptive?eps/(1+u*u):eps));
        m[i]*=1-a[i];
    }
    a=box(a,w,h,r);m=box(m,w,h,r);
    for(size_t i=0;i<a.size();++i)a[i]=a[i]*x[i]+m[i];
    return a;
}
// Surface blur analogue. Use a triangular range weight in an EV window.
// This is a reference implementation, with no claim about Adobe internals.
Field surface(const Field &x,int w,int h,int r,double cutoff) {
    Field z(x.size());
    rows(h,[&](int y){
        for(int u=0;u<w;++u) {
            const int i=y*w+u;
            double sum=0,total=0;
            for(int v=y-r;v<=y+r;++v) {
                const double *p=x.data()+std::clamp(v,0,h-1)*w;
                for(int j=u-r;j<=u+r;++j) {
                    const double d=p[std::clamp(j,0,w-1)]-x[i];
                    const double wt=std::max(0.,1.-std::abs(d)/cutoff);
                    total+=wt;sum+=wt*d;
                }
            }
            z[i]=x[i]+sum/total;
        }
    });
    return z;
}
Field changes(const Trial &t,const Field &x,int w,int h,int r) {
    if(t.kind==None)return Field(x.size());
    if(t.kind==Current) {
        SceneTone tone({{"pivot",pivot},{"shadowAmount",.8},{"highlightAmount",-.8}},ToneFilter::Legacy);
        Field out=x;
        for(auto &s:out)s=std::log2(tone.gain(pivot*std::exp2(s)));
        return out;
    }
    Field out=(t.kind==Guided || t.kind==Adaptive)?guide(x,w,h,r,t.sigma,t.kind==Adaptive):
              t.kind==Surface?surface(x,w,h,r,t.sigma):x;
    for(size_t k=0;k<x.size();++k)out[k]=shift(x[k],out[k]);
    return out;
}
QJsonObject synthetic(const Trial &t,int r) {
    // One-dimensional sections of vertical edge, texture and ramp targets.
    constexpr int n=1024;
    Field x(n);
    auto run=[&]{return changes(t,x,n,1,r);};
    double minSlope=1,halo=0,halo4=0;
    for(int i=0;i<n;++i)x[i]=-12+21.*i/(n-1);
    auto d=run();
    for(int i=1;i<n;++i)minSlope=std::min(minSlope,1+(d[i]-d[i-1])/(x[i]-x[i-1]));
    QJsonArray edge,texture;
    double avg=0;
    for(double ev=.25;ev<=6;ev+=.25) {
        double peak=0;
        for(int centre=-4;centre<=4;++centre) {
            for(int i=0;i<n;++i)x[i]=centre+(i<n/2?-.5:.5)*ev;
            auto shift=run();
            for(int i=0;i<n;++i)
                peak=std::max(peak,std::abs(shift[i]-shift[i<n/2?0:n-1]));
        }
        edge.append(peak);halo=std::max(halo,peak);
        if(ev==4)halo4=peak;
    }
    for(double centre:{-3.5,-3.,-2.5,-2.,-1.5,-1.,-.5,.5,1.,1.5,2.,2.5,3.,3.5}) {
        for(int i=0;i<n;++i)x[i]=centre+.12*std::sin(2*std::numbers::pi*i/6.);
        auto z=run();
        double p=0,q=0;
        for(int i=128;i<896;++i) {
            double detail=x[i]-centre;
            p+=detail*(detail+z[i]);q+=detail*detail;
        }
        avg+=p/q;texture.append(100*p/q);
    }
    return {{"slope",minSlope},{"halo",halo},{"halo4",halo4},{"steps",edge},{"retention",100*avg/texture.size()},{"texture",texture}};
}
QJsonObject photo(QString path,const Catalog &cat) {
    auto raw=RawPhoto::open(path);
    if(raw->matrixOnly() || raw->linear)fail("Choose a profiled Bayer RAW");
    auto edit=raw->defaults(cat);
    const auto &lamp=raw->profile->at("Sun-50");
    auto mul=raw->asShot*raw->scale;
    int w=raw->size().width()/4,h=raw->size().height()/4;
    if(w*4!=raw->size().width() || h*4!=raw->size().height())fail("Use dimensions divisible by four");
    std::vector<Vec> clean(w*h);
    Field x(w*h);
    rows(h,[&](int y){
        for(int u=0;u<w;++u) {
            // Match Origin's Bayer fit preview, recovery off, no grade.
            Vec v;
            for(int dy=0;dy<4;++dy)for(int dx=0;dx<4;++dx) {
                int i=4*u+dx,j=4*y+dy;
                if(raw->orientation>=5)std::swap(i,j);
                if(raw->orientation&1)i=raw->crop.width()-1-i;
                if(raw->orientation&2)j=raw->crop.height()-1-j;
                i+=raw->crop.x();j+=raw->crop.y();
                int site=2*(j&1)+(i&1),ch=raw->channels[site];
                v[ch]+=(double(raw->pixels[j*raw->sensorSize.width()+i])-raw->black[site])/(ch==1?8.:4.)/raw->normalizer;
            }
            const int k=y*w+u;
            clean[k]=lamp.ap1(v*mul);
            x[k]=std::log2(std::max(Y.dot(clean[k])/pivot,0x1p-20));
        }
    });
    QJsonObject results;
    const int r=std::max(1,qRound(.01*std::max(w,h)));
    auto meanAbs=[](const Field &f) {
        double sum=0;
        for(double v:f)sum+=std::abs(v);
        return sum/f.size();
    };
    const double reference=meanAbs(changes({"guided",Guided,.55},x,w,h,r));
    for(auto &t:methods) {
        int radius=std::max(1,qRound(.01*std::max(w,h)*t.radius));
        auto delta=changes(t,x,w,h,radius);
        const double absolute=meanAbs(delta);
        const double fraction=absolute>0?reference/absolute:1.;
        auto render=[&](double amount) {
            QImage img(w,h,QImage::Format_RGB32);
            auto start=img.bits();
            const auto pitch=img.bytesPerLine();
            rows(h,[&](int y){
                auto p=reinterpret_cast<QRgb *>(start+pitch*y);
                for(int u=0;u<w;++u) {
                    int k=y*w+u;
                    auto v=openDrt(clean[k]*std::exp2(delta[k]*amount),0);
                    p[u]=qRgb(qRound(255*v.x),qRound(255*v.y),qRound(255*v.z));
                }
            });
            QByteArray jpeg;
            QBuffer dst(&jpeg);dst.open(QIODevice::WriteOnly);
            if(!img.save(&dst,"JPG",96))fail("JPEG encoder unavailable");
            return QString::fromLatin1(jpeg.toBase64());
        };
        double rev=0,n=0,square=0,dot=0;
        for(int j=0;j<w*h;++j)for(int k:{j+1,j+w}) {
            if(k>=w*h || (k==j+1 && k%w==0) || std::min(x[j],x[k])< -6 || std::max(x[j],x[k])>4)continue;
            double a=x[j]-x[k],b=a+delta[j]-delta[k];
            if(std::abs(a)<.02)continue;
            if(a*b<0)++rev;
            ++n;
            if(std::abs(a)<=.2) {square+=a*a;dot+=a*b;}
        }
        results[t.name]=QJsonObject{{"reverse",100.*rev/std::max(1.,n)},{"fine",100*dot/std::max(square,1e-10)},
            {"absGain",absolute},{"fraction",fraction},{"radius",radius},{"jpg",render(1.)},
            {"matched",std::abs(fraction-1.)>1.e-9?render(fraction):QString()}};
        printf("%s %s | %.5f%% flips, %.3f%% detail\n",qPrintable(QFileInfo(path).fileName()),qPrintable(t.name),
                100*rev/std::max(1.,n),100*dot/std::max(square,1e-10));fflush(stdout);
    }
    return {{"name",QFileInfo(path).fileName()},{"camera",edit.camera},{"rev",raw->profile->revision},{"width",w},{"height",h},{"results",results}};
}
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
        if(argc<2)fail("usage: tone_study new-file.json [source.ORF ...]");
        QJsonObject tests;
        for(const auto &m:methods) {
            tests[m.name]=synthetic(m,10);
            printf("%s %.2f%% texture, %.5f halo\n",qPrintable(m.name),tests[m.name].toObject()["retention"].toDouble(),
                   tests[m.name].toObject()["halo"].toDouble());
        }
        QJsonArray sweep;
        for(int r:{5,10,20,40})for(double s:{.2,.3,.4,.55,.75,1.}) {
            auto result=synthetic({"sweep",Guided,s},r);
            result["sigma"]=s;result["r"]=r;sweep.append(result);
        }
        QJsonArray photos;
        for(int i=2;i<argc;++i)photos.append(photo(QString::fromLocal8Bit(argv[i]),Catalog{}));
        QFile out(QString::fromLocal8Bit(argv[1]));
        const auto data=QJsonDocument(QJsonObject{{"tests",tests},{"sweep",sweep},{"photos",photos}}).toJson(QJsonDocument::Compact);
        if(!out.open(QIODevice::WriteOnly|QIODevice::NewOnly) || out.write(data)!=data.size())fail("Choose a new writable output");
        return 0;
    }catch(const std::exception &ex) {fprintf(stderr,"%s\n",ex.what());return 1;}
}
