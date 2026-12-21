#include "metal_support.h"
#include "film.h"
#include "film_kernel.h"

namespace origin {
namespace {
#include "film_matrices.inc"

// The resource catalog owns every decoded look for the process lifetime.
// Commands already submitted retain their grid when a new stock is chosen.
metal::Buffer gridFor(const trichromate::Look &look) {
    static std::mutex lock;
    static const trichromate::Look *last=nullptr;
    static metal::Buffer grid=nil;
    std::lock_guard guard(lock);
    if(last!=&look || !grid) {
        grid=metal::copy(look.grid.data(),look.grid.size()*sizeof(trichromate::RGB));
        last=&look;
    }
    return grid;
}

void matrix(float *out,const Matrix &m) {
    for(auto v:{m.a,m.b,m.c})for(int c=0;c<3;c++)*out++=float(v[c]);
}
}

MetalPixels FilmPass::run(const std::shared_ptr<MetalInput> &input,std::span<const ScenePixel> pixels) const {
    @autoreleasepool {
        static auto lib=metal::shaders({":/film/simulation.metal",":/src/curve_kernel.h",":/src/film_kernel.h"});
        static auto kernel=metal::kernel(lib,@"simulateFilm");
        if(!kernel || pixels.empty() || pixels.size()>INT_MAX)return {};
        FilmParams p{};
        p.tables=renderer.preparedTables();
        p.controls=controls;
        p.mapping=renderer.shaperMapping();
        p.gridSize=int(look.size);
        p.size=int(pixels.size());
        matrix(p.toFilm,ap1ToFilm);
        matrix(p.toAP1,filmToAP1);
        std::vector<PreviewSegment> parts;
        for(int i=0;i<4;++i)packCurve(before[i],p.first[i],p.count[i],parts);
        auto curves=parts.empty()?metal::allocate(sizeof(PreviewSegment)):metal::copy(parts.data(),parts.size()*sizeof(PreviewSegment));
        auto source=input?input->rgb:metal::copy(pixels.data(),pixels.size_bytes());
        auto dest=cameraInput(pixels.size());
        if(!dest.buffer || source.length<pixels.size_bytes())return {};
        metal::Batch batch(@"Trichromate · Oklab film and print");
        batch.pass(kernel,p,pixels.size(),{source,gridFor(look),curves,dest.buffer->rgb});
        if(!batch.finish())return {};
        return dest;
    }
}
} // namespace origin
