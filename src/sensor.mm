#include "metal_support.h"
#include "preview.h"
#include "sensor_params.h"
#include <cstring>

namespace origin {
struct SensorSource {
    metal::Buffer pixels=nil,flags=nil,hints=nil;
};

// RawPhoto owns the source buffers and serializes scene creation. Upload the
// immutable LibRaw result once for Fit, analysis, zoom and incremental pans.
bool sampleMetal(std::shared_ptr<SensorSource> &source,const RawPhoto &raw,QSize raster,QRect area,
                 Recovery recovery,Vec wb,const MetalPixels &dest,QImage &mask,const GeometryMap *mapping) {
    @autoreleasepool {
        static auto kernel=metal::kernel(metal::shaders({":/src/recovery_kernel.h",":/src/sensor_kernel.h"}),@"reconstruct");
        if(!kernel || !dest.buffer)return false;
        const size_t count=dest.pixels.size();
        SensorParams p{};
        if(count!=size_t(area.width())*area.height() ||
           !sensorParams(p,raw,raster,area,recovery,wb,mapping))return false;
        if(!source) {
            auto src=std::make_shared<SensorSource>();
            src->pixels=metal::copy(raw.pixels.data(),raw.pixels.size()*sizeof(quint16));
            src->flags=metal::copy(raw.flags.data(),raw.flags.size());
            // Metal needs a bound buffer even when hintCols is zero and no map is read.
            src->hints=raw.highlightMap.empty()?src->pixels:
                metal::copy(raw.highlightMap.data(),raw.highlightMap.size()*sizeof(raw.highlightMap[0]));
            if(!src->pixels || !src->flags || !src->hints)return false;
            source=std::move(src);
        }
        auto overlay=metal::allocate(count,true);
        metal::Batch batch(@"Origin · camera reconstruction and recovery");
        batch.pass(kernel,p,count,{source->pixels,source->flags,dest.buffer->rgb,overlay,source->hints});
        if(!batch.finish())return false;
        mask=QImage(area.size(),QImage::Format_Grayscale8);
        if(mask.isNull())return false;
        const auto *bits=static_cast<const uchar *>(overlay.contents);
        for(int y=0;y<p.h;y++)std::memcpy(mask.scanLine(y),bits+y*p.w,p.w);
        if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
            qInfo()<<"Metal sensor"<<area.size()<<raw.cfa()<<"recovery"<<p.recovery;
        return true;
    }
}
} // namespace origin
