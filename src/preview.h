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
// A mapped, shared Metal allocation. CPU reconstruction writes the sensor
// buffer directly. Only CPU spatial masks need to read the AP1 buffer.
struct MetalPixels {
    std::shared_ptr<MetalInput> buffer;
    std::span<ScenePixel> pixels;
};
MetalPixels cameraInput(size_t count);
MetalPixels cameraToAP1(const MetalPixels &input,const std::shared_ptr<const Anchor> &anchor,
                        Vec multiplier,Matrix tint,double &extensionFraction);

struct PreviewPass {
    std::span<const ScenePixel> input;
    std::span<const float> gains;
    int stride;
    QRect area; // relative to input, excluding filter margins
    const Edit &edit;
    const SceneTone &tone;
    const Matrix &correction;
    const AutoLevels &levels;
    int target;
    // Only the whole-photo pass writes scope samples.
    int sx,sy;
    std::span<Sample> samples;
};

// Called from the development worker. False leaves both destinations intact.
bool renderMetal(std::shared_ptr<MetalInput> &cache,const PreviewPass &pass,
                 QImage &image,QPoint destination);
#endif
} // namespace origin
