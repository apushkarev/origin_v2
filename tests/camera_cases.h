#pragma once
// Exercise camera color independently of tone mapping and 8-bit quantization.
#include "preview.h"
#include "raw.h"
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
namespace cameraCases {
constexpr Matrix identity{{1,0,0},{0,1,0},{0,0,1}};
constexpr Matrix shift{{1.02,-.02,0},{-.005,1.01,-.005},{.01,.01,.98}};
constexpr Vec one{1,1,1};

inline double peak(Vec v) {return std::max({std::abs(v.x),std::abs(v.y),std::abs(v.z)});}

struct Errors {
    size_t samples=0,flagErrors=0;
    double worst=0,sum=0;
    QString light;
    Vec value;
    void compare(const std::shared_ptr<const Anchor> &lamp,std::span<const ScenePixel> input,
                 Vec gains,Matrix tint,std::span<const ScenePixel> ap1,double fraction,
                 std::span<const unsigned> flags={}) {
        if(ap1.size()!=input.size())fail("Missing camera output");
        int count=0;
        for(size_t i=0;i<input.size();i++) {
            auto balanced=tint*(input[i].rgb()*gains);
            bool extended=false;
            auto expected=lamp?lamp->ap1(balanced,&extended):balanced;
            count+=extended;
            if(!flags.empty() && bool(flags[i/32]&(1u<<(i%32)))!=extended)++flagErrors;
            auto result=ap1[i].rgb();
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
        flagErrors+=std::abs(int(std::lround(fraction*input.size()))-count);
    }
};

template<class Run>
void verify(const QString &camera,Run run) {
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
        // Test the original-signal weights, both ends of the shadow
        // transition and colors still near the XYZ floor after scaling.
        for(double top:{.004,.008,.015,.023,.04999,.05,.05001,.065,.09,.09999,.10,.10001}) {
            rgb.push_back(Vec{.275,.57,1}*top);
            rgb.push_back(Vec{.08,.08,1}*top);
            rgb.push_back(Vec{1,.22,.1}*top);
            rgb.push_back(Vec{.0015,top,top*.35});
        }
        std::mt19937 rng(2026);
        auto channel=[&]{return double(rng())/rng.max();};
        for(int i=0;i<768;++i)rgb.push_back({channel(),channel(),channel()});
        run(errors,anchor,rgb);
    }
    std::printf("%s  %lld lights  %zu samples  mean %.8g  max %.8g %s (%g %g %g)  extension delta %zu\n",
        qPrintable(camera),static_cast<long long>(ids.size()),errors.samples,errors.sum/errors.samples,
        errors.worst,qPrintable(errors.light),errors.value.x,errors.value.y,errors.value.z,errors.flagErrors);
    std::fflush(stdout);
    // The single-cell edge blend has a slope of up to 48. Bound both this
    // worst case and the mean relative to full scale (peak AP1 for HDR).
    if(errors.worst>1e-4 || errors.sum/errors.samples>1e-6)fail("Unexpected AP1 error for "+camera);
    if(errors.flagErrors)fail("Unexpected extension mask or count for "+camera);
}
} // namespace cameraCases
