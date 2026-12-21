#pragma once
#include "preview.h"
#include "look.h"

namespace origin {
// Only adjustments upstream of post-conversion CAT belong in the film cache.
struct FilmKey {
    FilmSettings settings;
    QMap<QString,double> values;
    FilmKey(const Edit &edit,const Catalog &catalog);
    bool operator==(const FilmKey &) const = default;
};

struct FilmPass {
    const trichromate::Look &look;
    trichromate::Controls controls;
    trichromate::Renderer renderer;
    std::array<Curve,4> before;
    explicit FilmPass(const FilmKey &key);
    Vec apply(Vec ap1) const;
#ifdef Q_OS_MACOS
    MetalPixels run(const std::shared_ptr<MetalInput> &input,std::span<const ScenePixel> pixels) const;
#endif
};
} // namespace origin
