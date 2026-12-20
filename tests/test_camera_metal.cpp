// Exercise camera color independently of tone mapping and 8-bit quantization.
#include "preview.h"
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

QJsonObject probes(const QString &directory,const QString &camera,const QString &revision) {
    QJsonObject result;
    if(revision.isEmpty())return result;
    QFile file(":/config/data/"+directory+"/"+camera+"/"+revision+"/manifest.json");
    if(!file.open(QIODevice::ReadOnly))fail("Missing profile manifest");
    const auto list=QJsonDocument::fromJson(file.readAll()).object()["anchors"].toArray();
    for(auto lamp:list) {
        auto a=lamp.toObject();
        result.insert(a["id"].toString(),a["probes"].toObject()["balanced_rgb"]);
    }
    return result;
}

double peak(Vec v) {return std::max({std::abs(v.x),std::abs(v.y),std::abs(v.z)});}

struct Errors {
    size_t samples=0,flagErrors=0;
    double worst=0,sum=0;
    QString light;
    Vec value;
    void compare(const std::shared_ptr<const Anchor> &lamp,const MetalPixels &input,Vec gains,Matrix tint) {
        double fraction=-1;
        auto ap1=cameraToAP1(input,lamp,gains,tint,fraction);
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

void verify(const QString &camera) {
    auto p=Profile::installed(":/config/data",camera);
    auto samples=probes("cameras",camera,p.revision);
    auto extra=probes("capture",camera,p.captureRevision);
    Errors errors;
    for(const auto &anchor:p.anchors) {
        auto reference=samples.value(anchor->id).toArray();
        if(reference.empty())reference=extra.value(anchor->id).toArray();
        if(reference.empty())fail("Missing balanced RGB probes");
        std::vector<Vec> rgb{{0,0,0},{-.01,.001,.2},{1,0,0},{0,2,0},{0,0,3},{.6,.599,.6},
                             {.1,.1025,.1025},{.001,.4,.3},{.009,.008,.011},{3,2,1}};
        for(auto row:reference) {
            auto v=row.toArray();
            rgb.push_back({v[0].toDouble(),v[1].toDouble(),v[2].toDouble()});
        }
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
        qPrintable(camera),static_cast<long long>(p.anchors.size()),errors.samples,errors.sum/errors.samples,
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
        Errors matrix;
        matrix.compare({},input,{2,1,3},shift);
        if(matrix.worst>1e-6 || matrix.flagErrors)fail("Wrong matrix-only DNG path");
        double fraction=0;
        input.pixels[1].r=std::numeric_limits<float>::infinity();
        if(cameraToAP1(input,{},one,identity,fraction).buffer)fail("Published invalid AP1");
        for(auto key:{"nikon-d3500","nikon-z-f","olympus-stylus-1","olympus-xz-2"})verify(key);
    } catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
