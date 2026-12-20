#pragma once
#include "processing.h"
#include "scene.h"
#include <span>

namespace origin {
// Camera conversion produces packed, signed linear AP1. A SceneBuffer is
// immutable, so its Metal copy also stays valid across downstream edits.
struct ScenePixel {
    float r,g,b;
    explicit ScenePixel(Vec v={}):r(v.x),g(v.y),b(v.z){}
    Vec rgb() const {return {r,g,b};}
};

#ifdef Q_OS_MACOS
struct MetalInput;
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
