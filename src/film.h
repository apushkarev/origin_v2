#pragma once
#include "preview.h"
#include "look.h"

namespace origin {
// The cached print depends on all effective scene and film sliders, but
// the shared CAT, manual curves, auto levels and the output target remain downstream.
struct FilmKey {
    FilmSettings settings;
    QMap<QString,double> values;
    ToneFilter toneFilter;
    explicit FilmKey(const Edit &edit)
        :settings(edit.film),values(edit.values),toneFilter(edit.toneFilter) {
        values.remove("temp");
        values.remove("tint");
    }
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
