#include "fit.h"
#include <algorithm>
#include <cmath>

namespace origin {
namespace {
// Mitchell–Netravali, B=C=1/3. Widen the footprint by the reduction
// ratio so, for example, a 4:1 reduction includes all four pixels per cell.
double cubic(double x) {
    x=std::abs(x);
    if(x<1)return ((21*x-36)*x*x+16)/18;
    if(x<2)return (((-7*x+36)*x-60)*x+32)/18;
    return 0;
}
}

FitAxis::FitAxis(int source,int dest) {
    const double step=double(source)/dest;
    taps.reserve(dest);
    for(int i=0;i<dest;++i) {
        const auto offset=int(weights.size());
        if(source==dest) {
            taps.push_back({i,1,offset});
            weights.push_back(1);
            continue;
        }
        const double middle=(i+.5)*step-.5;
        const int first=std::max(0,int(std::ceil(middle-2*step)));
        const int last=std::min(source-1,int(std::floor(middle+2*step)));
        double total=0;
        for(int j=first;j<=last;++j) {
            double w=cubic((j-middle)/step);
            weights.push_back(float(w));
            total+=w;
        }
        // Normalize the truncated support at actual image edges. Strip
        // borders use the complete footprint on both sides.
        for(int j=offset;j<int(weights.size());++j)weights[j]/=total;
        taps.push_back({first,last-first+1,offset});
    }
}

ScenePixel FitAxis::filter(const ScenePixel *start,int index,int origin,int stride) const {
    const auto &t=taps[index];
    const auto *first=start+(t.first-origin)*stride;
    Vec sum;
    for(int i=0;i<t.count;++i)sum=sum+first[i*stride].rgb()*weights[t.offset+i];
    return ScenePixel(sum);
}

FitPlan::FitPlan(QSize source,QSize dest)
    :x(source.width(),dest.width()),y(source.height(),dest.height()) {}

FitBand FitPlan::band(int top,int count,bool xyz) const {
    const int first=y.taps[top].first;
    const auto &end=y.taps[top+count-1];
    return {top,count,first,end.first+end.count-first,int(x.taps.size()),xyz};
}

void FitPlan::horizontal(const ScenePixel *input,ScenePixel *output) const {
    for(int i=0;i<int(x.taps.size());++i)output[i]=x.filter(input,i,0,1);
}

void FitPlan::vertical(const ScenePixel *input,ScenePixel *output,int row,int first) const {
    const int width=int(x.taps.size());
    for(int i=0;i<width;++i)output[i]=y.filter(input+i,row,first,width);
}
}
