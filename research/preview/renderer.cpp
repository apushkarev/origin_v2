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
        for(int i=1;i<argc;++i)run(QString::fromLocal8Bit(argv[i]),i==1);
    } catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
