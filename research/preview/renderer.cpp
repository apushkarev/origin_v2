// Release benchmark for the same renderFit/refine calls used by the editor.
// Accepts one timing input and optional extra verification inputs. Read only.
#include "raw.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <algorithm>
#include <cmath>
#include <cstdio>
using namespace origin;
namespace {
void compare(const Rendered &a,const Rendered &b) {
    if(!b.metalCamera && !qEnvironmentVariableIsSet("ORIGIN_PROFILE_CPU"))
        fail("Camera shader did not run");
    if(a.metal || !b.metal || a.pixels.size()!=b.pixels.size() || a.sensorMask!=b.sensorMask)
        fail("Missing Metal path or mismatched image/mask");
    int different=0,peak=0;
    for(int y=0;y<a.pixels.height();++y) {
        auto *cpu=reinterpret_cast<const QRgb *>(a.pixels.constScanLine(y));
        auto *gpu=reinterpret_cast<const QRgb *>(b.pixels.constScanLine(y));
        for(int x=0;x<a.pixels.width();++x)if(cpu[x]!=gpu[x]) {
            ++different;
            for(int shift:{0,8,16})
                peak=std::max(peak,std::abs(int((cpu[x]>>shift)&255)-int((gpu[x]>>shift)&255)));
        }
    }
    std::printf("  %dx%d  differing pixels %d  peak %d\n",a.pixels.width(),a.pixels.height(),different,peak);
    std::fflush(stdout);
    if(peak>1)fail("Mismatch > 1 RGB code");
}
template<typename Work>
double median(Work fn) {
    std::array<double,5> ms;
    fn(-1);
    for(int i=0;i<5;++i) {
        QElapsedTimer timer;timer.start();
        fn(i);
        ms[i]=timer.nsecsElapsed()/1.e6;
    }
    std::sort(ms.begin(),ms.end());
    return ms[2];
}
// Compare the same UI path, varying only the camera backend. Decode and
// compile once. Flush photo caches before each complete sequence of edits.
void cameraBenchmark(const QString &path) {
    Catalog catalog;
    auto raw=RawPhoto::open(path);
    const auto native=raw->size();
    const auto fit=native.scaled(1920,1440,Qt::KeepAspectRatio);
    const int width=std::min(2048,native.width()/2),height=std::min(1280,native.height()/2);
    Viewport zoom{native,QRect((native.width()-width)/2,(native.height()-height)/2,width,height)};
    auto pan=zoom;
    pan.area.translate(171,67);
    if(!raw->profile->anchors.contains("Sun-50") || !raw->profile->anchors.contains("D50"))
        fail("Camera benchmark requires Sun and D50");
    std::printf("Fit %dx%d  native detail %dx%d\n",fit.width(),fit.height(),width,height);
    const char *names[]={"First Fit","Profile EV","Scene light","White balance (Off)","Scene EV",
                         "First zoom","Pan 171 x 67"};
    constexpr int steps=std::size(names);
    std::array<double,5> timings[2][steps];
    for(int round=-1;round<5;round++)for(int j=0;j<2;j++) {
        const int gpu=(j+round+1)%2;
        if(gpu)qunsetenv("ORIGIN_PROFILE_CPU");
        else qputenv("ORIGIN_PROFILE_CPU","1");
        raw->clearCache();
        auto e=raw->defaults(catalog);
        e.lamp="Sun-50";e.wb="As shot";e.recovery="Off";
        Frame f;
        auto measure=[&](int step,const Viewport *view=nullptr) {
            QElapsedTimer t;t.start();
            if(view)raw->refine(f,e,catalog,0,*view);
            else f=raw->renderFit(e,catalog,0,fit,RenderMode::Preview);
            if(round>=0)timings[gpu][step][round]=t.nsecsElapsed()/1.e6;
            const auto &result=view?f.detail:static_cast<const Rendered &>(f);
            if(!result.metal || result.metalCamera!=bool(gpu))fail("Unexpected preview backend");
        };
        measure(0);
        e.values["place"]=.35;measure(1);
        e.lamp="D50";measure(2);
        e.wb="Follow source";measure(3);
        e.values["ev"]=.25;measure(4);
        measure(5,&zoom);measure(6,&pan);
        if(f.newPixels!=width*height-(width-171)*(height-67))fail("Incorrect pan overlap");
    }
    for(int i=0;i<steps;i++) {
        for(auto &pathTimes:timings)std::sort(pathTimes[i].begin(),pathTimes[i].end());
        std::printf("%-22s CPU profile %.2f ms   Metal profile %.2f ms\n",
                    names[i],timings[0][i][2],timings[1][i][2]);
    }
}

void recoveryTest(const QString &path) {
    Catalog catalog;
    auto raw=RawPhoto::open(path);
    const auto size=raw->size();
    std::printf("%s, %d clipped\n",qPrintable(QFileInfo(path).fileName()),raw->clipped);
    for(auto recovery:{"Conservative","Guided"}) {
        auto e=raw->defaults(catalog);
        e.recovery=recovery;
        e.values["place"]=-.35;
        e.values["ev"]=-.25;
        e.autoCurve=e.recovery=="Guided"?AutoCurve::DarkLight:AutoCurve::PerChannel;
        const auto fit=size.scaled(1277,835,Qt::KeepAspectRatio);
        auto cpu=raw->renderFit(e,catalog,0,fit);
        auto gpu=raw->renderFit(e,catalog,0,fit,RenderMode::Preview);
        std::printf("  %s",recovery);
        if(!gpu.metalSensor || !gpu.metalAuto || cpu.levels.json()!=gpu.levels.json())
            fail("Missing RAW or Auto pass or inconsistent endpoints");
        compare(cpu,gpu);
        Viewport view{size,QRect(size.width()/5,2*size.height()/3,
                      std::min(1536,size.width()/2),std::min(1024,size.height()/3))};
        raw->refine(cpu,e,catalog,0,view);
        raw->refine(gpu,e,catalog,0,view);
        if(!gpu.detail.metalSensor)fail("Missing RAW detail shader");
        std::printf("  native detail");
        compare(cpu.detail,gpu.detail);
    }
}
void run(const QString &path,bool timing) {
    Catalog catalog;
    auto raw=RawPhoto::open(path);
    auto fit=raw->size().scaled(1920,1440,Qt::KeepAspectRatio);
    auto base=raw->defaults(catalog);
    base.values["temp"]=5700;base.values["tint"]=8;
    base.values["contrast"]=10;base.values["rgbContrast"]=-4;
    base.values["whites"]=-11;base.values["blacks"]=12;
    base.values["addSat"]=8;base.values["subSat"]=14;
    base.curves[0][0]={{0,0},{.2,.17},{.7,.74},{1,1}};
    base.curves[1][2]={{.015,0},{.25,.22},{.7,.71},{.98,1}};
    std::printf("%s\n",qPrintable(QFileInfo(path).fileName()));
    for(int preset=0;preset<4;++preset) {
        if(!timing && preset!=3)continue;
        auto e=base;
        if(preset==1 || preset==3) {
            e.toneFilter=ToneFilter::Guarded;
            e.values["shadowAmount"]=.6;e.values["highlightAmount"]=-.55;
            e.values["eq016"]=18;e.values["eq1"]=-12;
        }
        if(preset>=2)e.autoCurve=AutoCurve::DarkLight;
        Frame cpu,gpu;
        auto render=[&](RenderMode mode,Frame &result){
            auto grade=[&](int i) {
                e.values["ev"]=.12+.05*i;
                result=raw->renderFit(e,catalog,0,fit,mode);
                if(mode==RenderMode::Preview && !result.metal)fail("Metal required for measurement");
            };
            if(timing)return median(grade);
            grade(4);
            return 0.;
        };
        // A reference request never evicts the user's Metal preview.
        // Start each group with an empty cache so both warm-ups populate it.
        raw->clearCache();
        const double c=render(RenderMode::Reference,cpu);
        const double g=render(RenderMode::Preview,gpu);
        if(cpu.levels.json()!=gpu.levels.json())fail("Auto levels changed");
        static const char *names[]={"grade","grade + local + EQ","grade + auto","all"};
        std::printf("  %s",names[preset]);
        if(timing)std::printf(" CPU %.2f ms Metal %.2f ms",c,g);
        compare(cpu,gpu);
        if(preset==0 || preset==3) {
            auto size=raw->size();
            auto w=std::min(2048,size.width()/2),h=std::min(1280,size.height()/2);
            Viewport view{size,QRect((size.width()-w)/2,(size.height()-h)/2,w,h)};
            auto zoom=[&](Frame &f) {
                f.detail={};f.viewport={};
                raw->refine(f,e,catalog,0,view);
            };
            if(timing && preset==0) {
                auto a=median([&](int){zoom(cpu);});
                auto b=median([&](int){zoom(gpu);});
                std::printf("  zoom grade CPU %.2f ms Metal %.2f ms",a,b);
            } else {
                zoom(cpu);zoom(gpu);
                std::printf("  zoom");
            }
            compare(cpu.detail,gpu.detail);
            view.area.translate(171,67);
            raw->refine(cpu,e,catalog,0,view);
            raw->refine(gpu,e,catalog,0,view);
            std::printf("  pan");
            compare(cpu.detail,gpu.detail);
        }
        if(preset==3) {
            const auto proof=raw->renderFit(e,catalog,1,fit);
            const auto display=raw->renderFit(e,catalog,1,fit,RenderMode::Preview);
            std::printf("  all P3");
            compare(proof,display);
        }
    }
}
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    if(argc<2)return 2;
    try {
        if(QString::fromLocal8Bit(argv[1])=="--recovery") {
            if(argc<3)return 2;
            for(int i=2;i<argc;++i)recoveryTest(QString::fromLocal8Bit(argv[i]));
            return 0;
        }
        if(argc==3 && QString::fromLocal8Bit(argv[1])=="--camera") {
            cameraBenchmark(QString::fromLocal8Bit(argv[2]));
            return 0;
        }
        for(int i=1;i<argc;++i)run(QString::fromLocal8Bit(argv[i]),i==1);
    } catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
