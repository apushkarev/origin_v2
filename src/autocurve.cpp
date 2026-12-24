#include "autocurve.h"
#include "hdr_kernel.h"
#include <QJsonArray>
#include <cmath>

namespace origin {
QJsonObject AutoLevels::json() const {
    return {{"black",QJsonArray{black.x,black.y,black.z}},{"white",QJsonArray{white.x,white.y,white.z}}};
}

AutoHistogram::AutoHistogram(AutoCurve m,int target)
    :mode(m),luma(target==hdr::Target?Vec{.2627,.678,.0593}:target?Vec{.22897,.69174,.07929}:Vec{.2126,.7152,.0722}) {
    if(m==AutoCurve::PerChannel)channels.resize(bins);
    if(m==AutoCurve::DarkLight)colors.resize(bins);
}
void AutoHistogram::add(Vec rgb) {
    if(mode==AutoCurve::Off || !std::isfinite(rgb.x+rgb.y+rgb.z))return;
    auto index=[](double x){return qRound(std::clamp(x,0.,1.)*(bins-1));};
    if(mode==AutoCurve::PerChannel) {
        for(int c=0;c<3;++c)++channels[index(rgb[c])][c];
    } else {
        auto &bin=colors[index(luma.dot(rgb))];
        ++bin.count;
        bin.total=bin.total+rgb;
    }
    ++samples;
}

AutoLevels AutoHistogram::levels(int population) const {
    if(!population)population=samples;
    if(!samples)return {};
    auto endpoint=[&](bool upper) {
        auto at=[&](int i){return upper?bins-1-i:i;};
        Vec value;
        if(mode==AutoCurve::PerChannel) {
            for(int c=0;c<3;++c) {
                int skip=population/1000;
                for(int i=0;i<bins;++i) {
                    skip-=channels[at(i)][c];
                    if(skip<0) {value[c]=double(at(i))/(bins-1);break;}
                }
            }
        } else {
            // Average the outer 0.1% by display luma. Fractionally include
            // a boundary bin so tied colors are independent of scan order.
            const int count=(population+999)/1000;
            int left=count;
            for(int i=0;i<bins && left>0;++i) {
                const auto &b=colors[at(i)];
                if(!b.count)continue;
                const int take=std::min(left,b.count);
                value=value+b.total*(double(take)/b.count);
                left-=take;
            }
            value=value*(1./count);
        }
        return value;
    };
    AutoLevels result{endpoint(false),endpoint(true)};
    // Do not invert a channel or amplify a nearly constant signal.
    for(int c=0;c<3;++c)if(result.white[c]-result.black[c]<.01) {
        result.black[c]=0;
        result.white[c]=1;
    }
    return result;
}
} // namespace origin
