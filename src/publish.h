#pragma once
#include "publish_kernel.h"

namespace origin {
// One immutable floating-point display raster per photo, grade, target and
// output size. A slider drag only executes the final neighborhood filters.
struct PublishSource {
    PublishSource()=default;
    PublishSource(const PublishSource &)=delete;
    PublishSource &operator=(const PublishSource &)=delete;
    QSize size;
    int target=0,step=1;
    Edit grade;
    std::vector<ScenePixel> storage;
    std::span<ScenePixel> signal;
    std::shared_ptr<MetalInput> gpu;
#ifdef ORIGIN_D3D12
    mutable std::shared_ptr<DirectImage> direct;
#endif
    Frame scene;
    bool accelerated=false;
    void allocate(QSize extent,int space,bool useGpu);
    void fromGallery(const Frame &frame,int space,bool useGpu);
    PublishParams params(const Edit &edit) const;
    Frame preview(const Edit &edit,SkinView monitor,bool before=false) const;
    bool pack(const Edit &edit,int bits,QByteArray &dest) const;
};
#ifdef Q_OS_MACOS
bool publishMetal(const PublishSource &src,const PublishParams &params,Frame *frame,QByteArray *bytes);
#elif defined(ORIGIN_D3D12)
bool publishDirect(const PublishSource &src,const PublishParams &p,ScenePixel *view,QByteArray *dest);
#endif
} // namespace origin
