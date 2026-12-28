// Exercise camera color independently of tone mapping and 8-bit quantization.
#include "preview.h"
#include "raw.h"
#include "recovery_kernel.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>

using namespace origin;
namespace {
constexpr Matrix identity{{1,0,0},{0,1,0},{0,0,1}};
constexpr Matrix shift{{1.02,-.02,0},{-.005,1.01,-.005},{.01,.01,.98}};
constexpr Vec one{1,1,1};

double peak(Vec v) {return std::max({std::abs(v.x),std::abs(v.y),std::abs(v.z)});}

struct Errors {
    size_t samples=0,flagErrors=0;
    double worst=0,sum=0;
    QString light;
    Vec value;
    void compare(const std::shared_ptr<const Anchor> &lamp,const MetalPixels &input,Vec gains,Matrix tint) {
        double fraction=-1;
        auto ap1=cameraToLinear(input,lamp,gains,tint,fraction);
        if(!ap1.buffer || ap1.pixels.size()!=input.pixels.size())fail("Missing Metal camera output");
        int count=0;
        for(size_t i=0;i<input.pixels.size();i++) {
            auto balanced=tint*(input.pixels[i].rgb()*gains);
            bool extended=false;
            auto expected=lamp?lamp->ap1(balanced,&extended):balanced;
            count+=extended;
            auto result=ap1.pixels[i].rgb();
            double error=peak(expected-result)/std::max(1.,peak(expected));
            if(!std::isfinite(error))fail("Non-finite AP1");
            if(error>worst) {
                worst=error;
                light=lamp?lamp->id:"matrix";
                value=balanced;
            }
            samples++;
            sum+=error;
        }
        flagErrors+=std::abs(int(std::lround(fraction*input.pixels.size()))-count);
    }
};

void sensorCases() {
    const Vec wb{1.9,1,1.38};
    double largest=0;
    int count=0;
    for(bool linear:{true,false})for(int orientation:{0,3,5,6}) {
        RawPhoto raw;
        raw.orientation=orientation;raw.linear=linear;
        raw.sensorSize={68,52};raw.crop=QRect(1,3,64,48);
        raw.limit={15500,14900,16000,15200};raw.black={310,456,510,392};
        raw.normalizer=15083;
        raw.channels={1,2,0,1};
        if(!linear)raw.clipStart={.93,.93,.93};
        for(int y=0;y<52;y++)for(int x=0;x<68;x++) {
            quint8 mask=0;
            for(int c=0;c<(linear?3:1);c++) {
                const int k=linear?c:2*(y&1)+(x&1);
                const int channel=linear?c:raw.channels[k];
                bool clip=(x+3*y+channel)%17==0 || (y>18 && y<27 && x>=23 && x<=32);
                mask|=clip?(1<<channel):0;
                raw.pixels.push_back(clip?raw.limit[k]:(x*123+y*31+17*channel)%5700);
            }
            raw.flags.push_back(mask);
        }
        // Exercise spatial recovery in upright coordinates after every edit
        // rotation and crop. Vary the color to catch an incorrectly read tile.
        if(orientation>=5) {
            constexpr int step=highlight::pitch;
            int tiles=((raw.size().width()+step-1)/step)*((raw.size().height()+step-1)/step);
            for(int i=0;i<tiles;++i)
                raw.highlightMap.insert(raw.highlightMap.end(),{3.f+.01f*i,3.25f,1.f});
        }
        std::shared_ptr<SensorSource> source;
        for(auto mode:{Recovery::Off,Recovery::Conservative,Recovery::Guided}) {
            for(int turn=0;turn<4;++turn)for(bool cropped:{false,true}) {
                Geometry edit;
                edit.turns=turn;
                if(cropped)edit.crop={.125,.125,.75,.75};
                const auto mapping=edit.map(raw.size());
                const auto native=mapping.frame.size();
                for(auto size:{native,native/4,QSize(31,23)}) {
                    const auto n=size.width()*size.height();
                    auto dest=cameraInput(n);
                    QImage mask;
                    if(!sampleMetal(source,raw,size,QRect({},size),mode,wb,dest,mask,&mapping))fail("No sensor dispatch");
                    auto part=QRect(2,3,size.width()-5,size.height()-7);
                    auto region=cameraInput(part.width()*part.height());
                    QImage detail;
                    if(!sampleMetal(source,raw,size,part,mode,wb,region,detail,&mapping) || detail!=mask.copy(part))
                        fail("Sensor tile overlay disagreement");
                    for(int y=0;y<size.height();y++)for(int x=0;x<size.width();x++) {
                        auto actual=dest.pixels[y*size.width()+x].rgb();
                        if(part.contains(x,y)) {
                            auto sub=region.pixels[(y-3)*part.width()+x-2].rgb();
                            if(peak(actual-sub)>0)fail("Inconsistent sensor tile");
                        }
                        if(size!=native)continue;
                        quint8 bits=0;
                        auto point=mapping.unrotate(x+mapping.frame.x(),y+mapping.frame.y());
                        const int sx=point.x(),sy=point.y();
                        auto v=raw.camera(sx,sy,nullptr,&bits);
                        auto expected=raw.recover(sx,sy,v,bits,wb,mode);
                        if(bool(mask.constScanLine(y)[x])!=bool(bits))fail("Clipping flag changed");
                        largest=std::max(largest,peak(actual-expected));count++;
                    }
                }
            }
        }
    }
    std::printf("%d oriented sensor samples, max absolute error %.9g\n",count,largest);
    if(largest>2.e-6)fail("Metal recovery or demosaic differs");
}

void verify(const QString &camera) {
    auto p=Profile::installed(dataRoot(),camera);
    Errors errors;
    auto ids=p.lights.keys();
    ids<<"P4570";
    for(const auto &id:ids) {
        auto anchor=p.resolve(id);
        std::vector<Vec> rgb{{0,0,0},{-.01,.001,.2},{1,0,0},{0,2,0},{0,0,3},{.6,.599,.6},
                             {.1,.1025,.1025},{.001,.4,.3},{.009,.008,.011},{3,2,1}};
        rgb.insert(rgb.end(),{{0,0,0},{-.01,.002,.001},{.18,.18,.18},{.5,.23,.08},
                              {.85,.96,.76},{.04,.05,.7},{1.6,1.1,.4},{3.2,2.2,.8},{4,4,4}});
        std::mt19937 rng(2026);
        auto channel=[&]{return double(rng())/rng.max();};
        for(int i=0;i<768;++i)rgb.push_back({channel(),channel(),channel()});
        auto input=cameraInput(rgb.size());
        if(!input.buffer)fail("Metal buffer allocation failed");
        for(size_t i=0;i<rgb.size();++i)input.pixels[i]=ScenePixel(rgb[i]);
        errors.compare(anchor,input,one,identity);
        errors.compare(anchor,input,{1.53,1.1,2.02},shift);
    }
    std::printf("%s  %lld lights  %zu samples  mean %.8g  max %.8g %s (%g %g %g)  extension delta %zu\n",
        qPrintable(camera),static_cast<long long>(ids.size()),errors.samples,errors.sum/errors.samples,
        errors.worst,qPrintable(errors.light),errors.value.x,errors.value.y,errors.value.z,errors.flagErrors);
    // The single-cell edge blend has a slope of up to 48. Bound both this
    // worst case and the mean relative to full scale (peak AP1 for HDR).
    if(errors.worst>1e-4 || errors.sum/errors.samples>1e-6)fail("Unexpected AP1 error for "+camera);
    if(errors.flagErrors)fail("Unexpected extension count for "+camera);
}
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
        auto input=cameraInput(17);
        if(!input.buffer)return qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_METAL")?1:77;
        for(auto &pixel:input.pixels)pixel=ScenePixel({-.05,.7,1.2});
        sensorCases();
        Errors matrix;
        matrix.compare({},input,{2,1,3},shift);
        if(matrix.worst>1e-6 || matrix.flagErrors)fail("Wrong matrix-only DNG path");
        double fraction=0;
        input.pixels[1].r=std::numeric_limits<float>::infinity();
        if(cameraToLinear(input,{},one,identity,fraction).buffer)fail("Published invalid AP1");
        const auto cameras=Profile::installedNames(dataRoot());
        if(cameras.isEmpty())fail("Missing camera library");
        for(const auto &name:cameras)verify(measurementKey(name));
    } catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
