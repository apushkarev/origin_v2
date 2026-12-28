#pragma once
#include "processing.h"
#include "curve_kernel.h"
#include "scene.h"
#include <span>

namespace origin {
// Camera conversion produces packed, signed linear AP1. A SceneBuffer is
// immutable, so its AP1 allocation stays valid across downstream edits.
struct ScenePixel {
    float r,g,b;
    explicit ScenePixel(Vec v={}):r(v.x),g(v.y),b(v.z){}
    Vec rgb() const {return {r,g,b};}
};

#ifdef Q_OS_MACOS
inline void packCurve(const Curve &curve,int &first,int &count,std::vector<PreviewSegment> &segments) {
    if(curve.isEmpty())return;
    if(curve.size()==2 && curve.first()==QPointF(0,0) && curve.last()==QPointF(1,1))return;
    first=int(segments.size());
    count=int(curve.size())-1;
    for(int i=0;i<count;i++) {
        const auto a=curve[i],b=curve[i+1];
        const auto slope=curveSlopes(curve,i);
        const double h=b.x()-a.x();
        segments.push_back({float(a.x()),float(b.x()),float(a.y()),float(b.y()),
                            float(h*slope[0]),float(h*slope[1])});
    }
}

struct MetalInput;
// A mapped, shared Metal allocation. Both reconstruction paths can write
// the sensor buffer. CPU spatial filters can read the AP1 buffer.
struct MetalPixels {
    std::shared_ptr<MetalInput> buffer;
    std::span<ScenePixel> pixels;
};
// Materialize the camera grade only when a film pass needs its output.
MetalPixels gradeFilmInput(const std::shared_ptr<MetalInput> &input,size_t count,
                           const SceneTone &tone,Matrix preCat,const std::shared_ptr<MetalInput> &gains);
struct SensorSource;
struct GeometryMap;
struct RawPhoto;
enum class Recovery;
bool sampleMetal(std::shared_ptr<SensorSource> &source,const RawPhoto &raw,QSize raster,QRect area,
                 Recovery recovery,Vec wb,const MetalPixels &dest,QImage &mask,const GeometryMap *mapping=nullptr);
MetalPixels cameraInput(size_t count);
MetalPixels cameraToLinear(const MetalPixels &input,const std::shared_ptr<const Anchor> &anchor,
                        Vec multiplier,Matrix tint,double &extensionFraction,
                           bool xyz=false,int first=0,int length=0);

std::shared_ptr<MetalInput> spatialMetal(const std::shared_ptr<MetalInput> &input,int w,int h,int length,
                                         const SceneTone &tone,const LocalTone &local,
                                         const Equalizer &eq);

struct PreviewPass {
    std::span<const ScenePixel> input;
    std::span<const float> gains;
    std::shared_ptr<MetalInput> gpuGains;
    int stride;
    QRect area; // relative to input, excluding filter margins
    const Edit &edit;
    const SceneTone &tone;
    const Matrix &postCat;
    const AutoLevels &levels;
    int target;
    // Only the whole-photo pass writes scope samples.
    int sx,sy;
    Frame *overview;
    SkinView monitor=SkinView::Off;
    QImage *skin=nullptr;
    QImage *edr=nullptr;
};

// Quantize straight from floating point into packed RGB at the requested depth.
struct ExportOptions;
struct FitPlan;
struct FitBand;
bool exportMetal(const std::shared_ptr<MetalInput> &cache,const PreviewPass &pass,
                 const ExportOptions &options,uchar *dst,qint64 &outOfRange,
                 const FitPlan *fit,const FitBand &band,bool floating);

// Fixed analysis grid. Returns selected sample indices in raster order.
bool autoCandidates(const std::shared_ptr<MetalInput> &cache,const PreviewPass &pass,
                    std::vector<unsigned> &indices);

// Called from the development worker. False leaves both destinations intact.
bool renderMetal(std::shared_ptr<MetalInput> &cache,const PreviewPass &pass,
                 QImage &image,QPoint destination);
#endif
} // namespace origin
