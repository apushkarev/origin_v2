#pragma once
#include "fit_kernel.h"
#include "preview.h"

namespace origin {
struct FitAxis {
    std::vector<FitTaps> taps;
    std::vector<float> weights;
    FitAxis(int source,int dest);
    ScenePixel filter(const ScenePixel *start,int index,int origin,int stride) const;
};

struct FitPlan {
    FitAxis x,y;
    FitPlan(QSize source,QSize dest);
    FitBand band(int top,int count,bool xyz=false) const;
    void horizontal(const ScenePixel *input,ScenePixel *output) const;
    void vertical(const ScenePixel *input,ScenePixel *output,int row,int first) const;
};
}
