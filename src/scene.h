#pragma once
#include "profile.h"
#include "localtone.h"
#include <QMap>

namespace origin {
// The same tone and chroma operations serve preview, TIFF and rendered inputs.
struct SceneTone {
    explicit SceneTone(const QMap<QString,double> &settings,ToneFilter filter=ToneFilter::Surface);
    Vec channelContrast(Vec rgb) const;
    float maskStops(Vec rgb,Vec luma) const;
    double gain(double luminance) const;
    Vec apply(Vec rgb,Vec luma,double detail=1.) const;
    Vec saturate(Vec v,Vec luma) const;
    double exposure,pivot,contrast,rgbContrast;
    double blacks,shadows,highlights,whites,add,subtract;
    bool neutral;
};

struct Equalizer {
    explicit Equalizer(const QMap<QString,double> &settings);
    bool enabled=false;
    std::array<float,6> levels{};
    int alignment(int longEdge) const;
    float weight(double scale) const;
    // Consume a linear luminance plane and return per-pixel linear gains.
    std::vector<float> gains(std::vector<float> luminance,int width,int height,int longEdge=0) const;
};
} // namespace origin
