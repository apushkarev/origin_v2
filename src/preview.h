#pragma once
#include "processing.h"
#include "curve_kernel.h"
#include "scene.h"
#include <algorithm>
#include <span>

namespace origin {
inline float printColorStrength(const Edit &edit) {
    if(edit.film.enabled)return float(std::clamp(edit.values.value("colorStrength",1.),0.,1.));
    return 0.f;
}

// Camera conversion produces packed, signed linear AP1. A SceneBuffer is
// immutable, so its AP1 allocation stays valid across downstream edits.
struct ScenePixel {
    float r,g,b;
    explicit ScenePixel(Vec v={}):r(v.x),g(v.y),b(v.z){}
    Vec rgb() const {return {r,g,b};}
};

#if defined(Q_OS_MACOS) || defined(ORIGIN_D3D12)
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

struct ExportOptions;
struct FitPlan;
struct FitBand;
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
#ifdef ORIGIN_D3D12
    std::shared_ptr<struct DirectImage> directGains;
#endif
};

struct SensorSource;
struct GeometryMap;
struct RawPhoto;
enum class Recovery;
#endif

#ifdef ORIGIN_D3D12
struct DirectImage;
bool directDoublePrecision();
bool classifyDirect(std::shared_ptr<SensorSource> &source,RawPhoto &raw);
inline constexpr size_t directPixelLimit=16u*1024*1024;
// The optional RGB mirror is only used for parity testing. In the viewer
// the reconstruction stays on the GPU through camera conversion.
std::shared_ptr<DirectImage> sampleDirect(std::shared_ptr<SensorSource> &source,const RawPhoto &raw,
    QSize raster,QRect area,Recovery recovery,Vec wb,QImage &mask,const GeometryMap *mapping=nullptr,
    std::span<ScenePixel> mirror={},bool overlay=true);
// Upload unbalanced camera samples if sensor is empty. On success replace
// pixels with AP1 (XYZ D50 for DNG). Count extensions only inside the requested rows.
// With a sensor buffer, an empty span keeps the output on the GPU.
// The optional per-pixel bitset is used by the camera parity suite.
std::shared_ptr<DirectImage> cameraDirect(std::shared_ptr<DirectImage> &sensor,
    std::span<ScenePixel> pixels,const std::shared_ptr<const Anchor> &anchor,
    Vec multiplier,Matrix tint,double &fraction,std::span<unsigned> extensionMask={},
    bool xyz=false,int first=0,int length=0);
std::shared_ptr<DirectImage> spatialDirect(const std::shared_ptr<DirectImage> &input,int w,int h,int length,
    const SceneTone &tone,const LocalTone &local,const Equalizer &eq);
bool exportDirect(const std::shared_ptr<DirectImage> &source,const PreviewPass &pass,
                  const ExportOptions &options,uchar *dst,qint64 &outOfRange,
                  const FitPlan *fit,const FitBand &band,bool floating);
bool autoCandidatesDirect(const std::shared_ptr<DirectImage> &cache,const PreviewPass &pass,
                          std::vector<unsigned> &indices);
bool renderDirect(std::shared_ptr<DirectImage> &cache,const PreviewPass &pass,
                  QImage &image,QPoint destination,std::vector<int> &recheck);
#endif
#ifdef Q_OS_MACOS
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
bool sampleMetal(std::shared_ptr<SensorSource> &source,const RawPhoto &raw,QSize raster,QRect area,
                 Recovery recovery,Vec wb,const MetalPixels &dest,QImage &mask,const GeometryMap *mapping=nullptr);
MetalPixels cameraInput(size_t count);
MetalPixels cameraToLinear(const MetalPixels &input,const std::shared_ptr<const Anchor> &anchor,
                        Vec multiplier,Matrix tint,double &extensionFraction,
                           bool xyz=false,int first=0,int length=0);

std::shared_ptr<MetalInput> spatialMetal(const std::shared_ptr<MetalInput> &input,int w,int h,int length,
                                         const SceneTone &tone,const LocalTone &local,
                                         const Equalizer &eq);

// Quantize straight from floating point into packed RGB at the requested depth.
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
