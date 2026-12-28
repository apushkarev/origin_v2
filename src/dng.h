#pragma once
#include "preview.h"
#include <QByteArray>

namespace origin {
struct DngScale {
    int ev,zero;
    double step;
    static DngScale fromRange(double low,double high);
};
QSize dngThumbSize(QSize size);
struct PackedDng {
    DngScale scale{};
    QByteArray pixels;
    std::vector<ScenePixel> thumbnail;
};

#ifdef ORIGIN_D3D12
// Retain signed XYZ until a common BlackLevel and scale are known. Spill
// additional strips to system memory instead of pinning an entire huge
// panorama (or several concurrent exports) in video memory.
class DirectDng {
    struct Strip {
        std::shared_ptr<DirectImage> data;
        std::vector<ScenePixel> spill;
        int count;
    };
    std::vector<Strip> strips;
    size_t retained=0,limit;
    int rows=0;
    double low=0,high=1;
    QSize size,thumb;
    PackedDng result;
public:
    explicit DirectDng(QSize size,size_t limitBytes=256u<<20);
    bool add(const std::shared_ptr<DirectImage> &source,const FitPlan *fit,const FitBand &band,int stride);
    bool finish();
    const PackedDng &packed() const {return result;}
};
#endif
} // namespace origin
