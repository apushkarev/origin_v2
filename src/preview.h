#pragma once
#include "processing.h"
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
struct MetalInput;
// A mapped, shared Metal allocation. Both reconstruction paths can write
// the sensor buffer. CPU spatial filters can read the AP1 buffer.
struct MetalPixels {
    std::shared_ptr<MetalInput> buffer;
    std::span<ScenePixel> pixels;
};
struct SensorSource;
struct RawPhoto;
enum class Recovery;
bool sampleMetal(std::shared_ptr<SensorSource> &source,const RawPhoto &raw,QSize raster,QRect area,
                 Recovery recovery,Vec wb,const MetalPixels &dest,QImage &mask);
MetalPixels cameraInput(size_t count);
MetalPixels cameraToAP1(const MetalPixels &input,const std::shared_ptr<const Anchor> &anchor,
                        Vec multiplier,Matrix tint,double &extensionFraction);

std::shared_ptr<MetalInput> spatialMetal(const std::shared_ptr<MetalInput> &input,int w,int h,int length,
                                         Matrix correction,const SceneTone &tone,const LocalTone &local,
                                         const Equalizer &eq,std::span<const float> surface);

struct PreviewPass {
    std::span<const ScenePixel> input;
    std::span<const float> gains;
    std::shared_ptr<MetalInput> gpuGains;
    int stride;
    QRect area; // relative to input, excluding filter margins
    const Edit &edit;
    const SceneTone &tone;
    const Matrix &correction;
    const AutoLevels &levels;
    int target;
    // Only the whole-photo pass writes scope samples.
    int sx,sy;
    Frame *overview;
};

// Fixed analysis grid. Returns selected sample indices in raster order.
bool autoCandidates(const std::shared_ptr<MetalInput> &cache,const PreviewPass &pass,
                    std::vector<unsigned> &indices);

// Called from the development worker. False leaves both destinations intact.
bool renderMetal(std::shared_ptr<MetalInput> &cache,const PreviewPass &pass,
                 QImage &image,QPoint destination);
#endif
} // namespace origin
