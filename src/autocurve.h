#pragma once
#include "profile.h"
#include <algorithm>

namespace origin {
enum class AutoCurve { Off, PerChannel, DarkLight };

struct AutoLevels {
    Vec black{},white{1,1,1};
    double map(double code,int c) const {
        return std::clamp((code-black[c])/(white[c]-black[c]),0.,1.);
    }
    Vec map(Vec v) const {return {map(v.x,0),map(v.y,1),map(v.z,2)};}
    QJsonObject json() const;
};

// Analyze encoded RGB ahead of the editable display curves. In DarkLight
// mode each selected pixel contributes its entire color to the endpoint.
class AutoHistogram {
public:
    AutoHistogram(AutoCurve mode,int target);
    void add(Vec rgb);
    // A tail-only histogram still uses the full population for percentiles.
    AutoLevels levels(int population=0) const;
private:
    struct Band {int count=0;Vec total;};
    static constexpr int bins=4096;
    AutoCurve mode;
    Vec luma;
    int samples=0;
    std::vector<Band> colors;
    std::vector<std::array<int,3>> channels;
};
} // namespace origin
