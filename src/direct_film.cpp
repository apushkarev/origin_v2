#include "film.h"
#include "film_kernel.h"
#include "preview_params.h"
#include "direct_compute.h"
#include "beforeFilm_dxil.h"
#include "simulateFilm_dxil.h"
#include <QDebug>

namespace origin {
namespace {
#include "film_matrices.inc"
static_assert(sizeof(FilmParams)==492 && sizeof(trichromate::RGB)==12);
}

Plane FilmPass::runDirect(const Plane &input,std::span<const ScenePixel> pixels,std::span<ScenePixel> result,
                           const SceneTone *tone,Matrix preCat,const Plane &gains,std::span<ScenePixel> graded) const {
    const size_t bytes=input?input->rgb->GetDesc().Width:pixels.size_bytes();
    const size_t count=bytes/sizeof(ScenePixel);
    if(!count || count>directPixelLimit || count*sizeof(ScenePixel)!=bytes ||
       (!pixels.empty() && pixels.size()!=count) || result.size()!=pixels.size() ||
       (!graded.empty() && graded.size()!=count) ||
       (gains && gains->rgb->GetDesc().Width!=count*sizeof(float)))return {};
    FilmParams p{};
    p.tables=renderer.preparedTables();
    p.controls=controls;
    p.mapping=renderer.shaperMapping();
    p.gridSize=int(look.size);
    p.size=int(count);
    previewParams::pack(p.toFilm,ap1ToFilm);
    previewParams::pack(p.toAP1,filmToAP1);
    std::vector<PreviewSegment> parts;
    for(int i=0;i<4;++i)packCurve(before[i],p.first[i],p.count[i],parts);
    if(parts.empty())parts.emplace_back();

    Plane print;
    bool ok=DirectBatch::run([&](DirectBatch &batch) {
        // Look objects are pinned by FilmLibrary. Only the selected cube
        // occupies device memory, with access serialized by the compute queue.
        static const trichromate::Look *last=nullptr;
        static Plane grid;
        if(last!=&look) {
            grid=batch.upload(look.grid.data(),look.grid.size()*sizeof(trichromate::RGB));
            last=&look;
        }
        Plane source=input?input:batch.upload(pixels.data(),bytes);
        if(tone) {
            PreviewUniforms scene{};
            previewParams::packAdjustments(scene,*tone,preCat);
            scene.width=p.size;
            scene.hasGains=bool(gains);
            auto adjusted=batch.blank(bytes);
            batch.pass(beforeFilmDxil,scene,p.size,{source,gains?gains:source},{adjusted});
            source=adjusted;
            if(!graded.empty())batch.copy(source,graded.data(),bytes);
        }
        auto segments=batch.upload(parts.data(),parts.size()*sizeof(PreviewSegment));
        print=batch.blank(bytes);
        batch.pass(simulateFilmDxil,p,p.size,{source,grid,segments},{print});
        if(!result.empty())batch.copy(print,result.data(),bytes);
    });
    if(ok && qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
        qInfo()<<"Direct3D 12 film"<<p.size<<"pixels, grid"<<p.gridSize;
    return ok?print:nullptr;
}
} // namespace origin
