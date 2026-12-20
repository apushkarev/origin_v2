#include "raw.h"
#include "edits.h"
#include <QCoreApplication>
#include <QtEndian>
#include <QTemporaryDir>
#include <QFile>
#include <cstdio>
#include <cmath>

using namespace origin;
namespace {
void check(bool value,const char *message){if(!value)fail(message);}

void endpoints(const Catalog &catalog) {
    for(auto mode:{AutoCurve::PerChannel,AutoCurve::DarkLight}) {
        AutoHistogram stats(mode,0);
        for(int i=0;i<999;++i)stats.add({.46,.49,.51});
        stats.add({.06,.12,.08});
        stats.add({.10,.08,.04});
        stats.add({.94,.91,.95});
        stats.add({.90,.95,.91});
        for(int i=0;i<997;++i)stats.add({.25,.6,.79});
        const auto levels=stats.levels();
        if(mode==AutoCurve::PerChannel) {
            check(std::abs(levels.black.x-.25)<.001 && std::abs(levels.white.y-.60)<.001,
                  "Per-channel clipping thresholds");
        } else {
            check(std::abs(levels.black.x-.08)<.001 && std::abs(levels.white.y-.93)<.001,
                  "Averaged dark and light RGB endpoints");
        }
        check(levels.map(-.1,0)==0 && levels.map(1.1,0)==1,"Clamping");
        AutoHistogram uniform(mode,1);
        uniform.add({.8,.4,.02});
        check(uniform.levels().map(.37,0)==.37,"Constant field amplified");
        auto e=catalog.defaults;
        e.autoCurve=mode;
        auto back=catalog.defaults;
        restoreSettings({{"settings",e.json()}},catalog,back,{});
        check(e==back,"Auto curve sidecar round trip");
    }
    auto e=catalog.defaults;
    auto record=e.json();
    record.remove("autoCurve");
    restoreSettings({{"settings",record}},catalog,e,{});
    check(e.autoCurve==AutoCurve::Off,"Missing auto mode changed old edit");
    record["autoCurve"]="invalid";
    bool caught=false;
    try {restoreSettings({{"settings",record}},catalog,e,{});}catch(const std::exception &){caught=true;}
    check(caught,"Invalid auto mode accepted");
}

int difference(const QImage &x,const QImage &y) {
    check(x.size()==y.size() && !x.isNull(),"Image geometry");
    int peak=0;
    for(int row=0;row<x.height();++row)for(int col=0;col<x.width();++col) {
        const auto a=x.pixel(col,row),b=y.pixel(col,row);
        for(int shift:{0,8,16})peak=std::max(peak,std::abs(int((a>>shift)&255)-int((b>>shift)&255)));
    }
    return peak;
}

void verify(const RawPhoto &raw,Edit e,const Catalog &catalog,QSize raster,int target) {
    auto proof=raw.renderFit(e,catalog,target,raster);
    auto view=raw.renderFit(e,catalog,target,{301,207});
    check(view.levels.json()==proof.levels.json(),"Resize changed automatic endpoints");
    const auto whole=view.pixels.cacheKey();
    auto move=[&](QRect part){
        auto overlap=view.viewport.area.intersected(part);
        int count=part.width()*part.height()-overlap.width()*overlap.height();
        raw.refine(view,e,catalog,target,{raster,part});
        check(view.newPixels==count,"Regenerated unchanged pixels");
        check(view.pixels.cacheKey()==whole && view.levels.json()==proof.levels.json(),"Pan changed Fit preview");
        check(difference(view.detail.pixels,proof.pixels.copy(part))<=1,"Tile edge mismatch");
        check(view.detail.sensorMask==proof.sensorMask.copy(part),"Wrong crop for sensor overlay");
    };
    move({53,27,251,143});
    move({101,79,251,143});
    move({101,79,251,143});
    move({0,0,241,167});
    move({raster.width()-193,raster.height()-130,193,130});
    raw.refine(view,e,catalog,target,{});
    check(view.detail.pixels.isNull(),"Stale zoom on Fit");
}

void integration(const Catalog &c) {
    QTemporaryDir temp;
    RawPhoto raw;
    raw.profile=std::make_shared<Profile>(Profile::installed(":/config/data"));
    raw.asShot={1.3,1,1.75};
    raw.linear=true;
    raw.crop=QRect(0,0,689,437);
    raw.sensorSize=raw.size();
    raw.limit={12000,12000,12000,0};
    raw.scale=1;
    raw.path=temp.filePath("photo.dng");
    QFile placeholder(raw.path);
    check(placeholder.open(QIODevice::WriteOnly),"Temporary source");
    placeholder.close();
    const auto native=raw.size();
    for(int y=0;y<native.height();++y)for(int x=0;x<native.width();++x) {
        raw.pixels.push_back(130+x*10+400*std::sin(.1*x)*std::sin(.3*y)+400);
        raw.pixels.push_back(70+y*10+(x>275?2400:0));
        raw.pixels.push_back(200+(x*81+y*171)%3800);
        raw.flags.push_back(x%47==0?1:0);
    }
    auto e=raw.defaults(c);
    e.values["eq055"]=42;e.values["eq1"]=-27;
    e.values["shadowAmount"]=.6;e.values["highlightAmount"]=-.8;
    e.values["shadowRadius"]=3;e.values["highlightRadius"]=1.5;
    e.values["temp"]=5850;e.values["ev"]=.3;
    e.curves[0][1]={{0,0},{.5,.58},{1,1}};
    const auto initial=raw.render(e,c,0,true);
    for(auto method:{ToneFilter::Surface,ToneFilter::Guarded}) {
        e.toneFilter=method;
        e.autoCurve=method==ToneFilter::Surface?AutoCurve::PerChannel:AutoCurve::DarkLight;
        auto automatic=raw.render(e,c,0,true);
        check(automatic.pixels!=initial.pixels,"Auto mode ineffective");
        e.curves[1][0]={{0,0},{.51,.6},{1,.98}};
        const auto result=raw.render(e,c,0,true);
        check(result.levels.json()==automatic.levels.json(),"Display curve changed input analysis");
        check(result.pixels!=automatic.pixels,"Lost manual display curve");
        verify(raw,e,c,native,0);
        verify(raw,e,c,{389,247},1);
        auto path=temp.filePath(method==ToneFilter::Surface?"A.tif":"B.tif");
        auto record=raw.exportTiff(path,e,c,0);
        check(record["autoLevels"].toObject()==result.levels.json(),"TIFF endpoint mismatch");
        QFile f(path);
        check(f.open(QIODevice::ReadOnly),"Read exported TIFF");
        const auto rgb=f.readAll().right(native.width()*native.height()*6);
        for(int y=0;y<native.height();y+=7)for(int x=0;x<native.width();x+=5) {
            auto p=result.pixels.pixel(x,y);
            int values[]={qRed(p),qGreen(p),qBlue(p)};
            for(int k=0;k<3;++k) {
                const auto sample=qFromLittleEndian<quint16>(rgb.constData()+6*(y*native.width()+x)+k*2);
                check(std::abs(values[k]-sample/257.)<.51,"Auto Curve TIFF and preview differ");
            }
        }
        e.curves[1]=c.defaults.curves[1];
    }
}
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {Catalog c;endpoints(c);integration(c);}
    catch(const std::exception &e) {fprintf(stderr,"%s\n",e.what());return 1;}
}
