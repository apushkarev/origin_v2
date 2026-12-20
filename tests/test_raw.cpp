#include "raw.h"
#include "display.h"
#include <QCoreApplication>
#include <QFile>
#include <QDir>
#include <cstdio>
#include <cmath>

using namespace origin;
namespace {
void require(bool ok,const char *reason){if(!ok)fail(reason);}
struct Error {
    double peak=0;
    void add(Vec actual,Vec expected) {
        for(int c=0;c<3;++c) {
            require(std::isfinite(actual[c]),"Non-finite color");
            peak=std::max(peak,std::abs(actual[c]-expected[c]));
        }
    }
};
template<class F>
int rows(QString file,F function) {
    QFile table(QString(TEST_DIR)+"/"+file+".csv");
    require(table.open(QIODevice::ReadOnly),"Missing reference CSV");
    int count=0;
    while(!table.atEnd()) {
        auto line=table.readLine().trimmed().split(',');
        auto vector=[&](int i)->Vec{return {line.at(i).toDouble(),line.at(i+1).toDouble(),line.at(i+2).toDouble()};};
        function(line,vector);++count;
    }
    return count;
}
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
        auto p=Profile::installed(":/config/data");
        const auto &a=p.at("Honeycomb-4690");
        require(p.anchors.size()==57,"Expected 56 camera anchors and one capture anchor");
        Error xyz,ap1,srgb,p3;
        int count=rows("patches",[&](auto,auto v){
            auto value=a.xyz(v(0));
            xyz.add(value,v(3));ap1.add(a.toAP1*value,v(6));
        });
        printf("%d patch and range vectors, max XYZ %.3g AP1 %.3g\n",count,xyz.peak,ap1.peak);
        require(count==1742 && xyz.peak<1.e-8 && ap1.peak<1.e-8,"Color transform mismatch");
        int n=rows("pixels",[&](auto,auto v){
            srgb.add(openDrt(v(5),0),v(8));p3.add(openDrt(v(5),1),v(11));
        });
        printf("%d OpenDRT vectors, max sRGB %.3g P3 %.3g\n",n,srgb.peak,p3.peak);
        require(n==864 && srgb.peak<2.e-5 && p3.peak<2.e-5,"Display transform mismatch");
        Catalog data;
        // A clipped blue patch surrounded by intact samples of the same hue.
        RawPhoto patch;
        patch.linear=true;patch.crop=QRect(0,0,11,11);patch.sensorSize=patch.crop.size();
        patch.limit={1000,1000,1000,0};
        patch.flags.resize(121);
        for(int i=0;i<121;++i)patch.pixels.insert(patch.pixels.end(),{200,300,600});
        Vec input{.5,.75,1},wb{1,1,.5};
        auto guided=patch.recover(5,5,input,4,wb,Recovery::Guided);
        require(guided.x==input.x && guided.y==input.y && std::abs(guided.z-1.5)<1.e-9,"Channel ratio recovery");
        require(patch.recover(5,5,input,4,wb,Recovery::Off).z==1 &&
                patch.recover(5,5,input,7,wb,Recovery::Guided).z==1 &&
                patch.recover(5,5,input,4,wb,Recovery::Conservative).z==1.5,"Recovery limits");
        if(argc==3 && QString::fromUtf8(argv[1])=="--linear") {
            QDir folder(QString::fromUtf8(argv[2]));
            auto files=folder.entryList({"*.dng"},QDir::Files);
            require(!files.isEmpty(),"No Linear DNGs");
            for(const auto &name:files) {
                auto r=RawPhoto::open(folder.filePath(name));
                auto e=r->defaults(data);
                require(r->linear && r->size()==QSize(6000,4000) && e.lamp=="Sun-50","D3500 Linear DNG framing");
                auto frame=r->render(e,data,0,false);
                require(frame.pixels.size()==QSize(1500,1000),"Linear preview size");
                printf("%s %dx%d -> %dx%d at %d,%d   %s   clip %d\n",qPrintable(name),
                    r->sensorSize.width(),r->sensorSize.height(),r->size().width(),r->size().height(),
                    r->crop.x(),r->crop.y(),qPrintable(r->sensorDigest),r->clipped);
                if(name=="DSC_5630.dng") {
                    e.recovery="Guided";
                    auto recovered=r->render(e,data,0,false);
                    require(recovered.sensorMask==frame.sensorMask && recovered.pixels!=frame.pixels,"Recovery and file mask");
                    for(int y=0;y<frame.pixels.height();++y)for(int x=0;x<frame.pixels.width();++x)
                        if(!frame.sensorMask.constScanLine(y)[x])
                            require(frame.pixels.pixel(x,y)==recovered.pixels.pixel(x,y),"Recovery changed a trusted RGB pixel");
                    auto full=RawPhoto::open(folder.filePath(name),dataRoot(),Framing::Full);
                    require(full->size()==QSize(6143,4000) && full->render(e,data,0,false).pixels.size()==QSize(1536,1000),
                            "Odd-width output lost a column");
                    require(full->camera(6142,3999).y==double(full->pixels[3*(6143*4000-1)+1])/65535,"RGB stride");
                }
            }
            return 0;
        }
        for(int i=1;i<argc;++i) {
            auto r=RawPhoto::open(QString::fromUtf8(argv[i]));
            auto e=r->defaults(data);
            require(r->calibrated && r->clipped==0 && r->underBlack>0 &&
                r->size()==QSize(6000,4000) && e.lamp=="Sun-50","DSC_9435 calibration failed");
            printf("%s %s  M13 %.10f, below black %d, clipped %d\n",qPrintable(r->format),qPrintable(r->decoder),r->scale,r->underBlack,r->clipped);
            if(r->format=="DNG") {
                auto clean=r->render(e,data,0,false);
                e.recovery="Guided";
                auto guided=r->render(e,data,0,false);
                require(clean.pixels==guided.pixels && clean.sensorMask==guided.sensorMask,
                        "Recovery changed a trusted Bayer pixel");
                Error camera,linear;
                rows("pixels",[&](auto row,auto v) {
                    auto rgb=r->camera(row[0].toInt(),row[1].toInt());
                    camera.add(rgb,v(2));
                    linear.add(a.ap1(rgb*a.wb*r->scale),v(5));
                });
                printf("Sensor RGB %.3g, developed AP1 %.3g\n",camera.peak,linear.peak);
                require(camera.peak<1.e-9 && linear.peak<1.e-8,"Demosaicing or scaling mismatch");
            }
        }
    }catch(const std::exception &ex) {
        fprintf(stderr,"%s\n",ex.what());return 1;
    }
}
