#include "metal_support.h"
#include "preview.h"
#include "raw.h"
#include "sensor_kernel.h"
#include "recovery_kernel.h"
#include <cstring>
#include <limits>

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
        if(!kernel || !dest.buffer || area.isEmpty() || !QRect(QPoint(),raster).contains(area))return false;
        const auto native=mapping?mapping->source:raw.size();
        const size_t sites=size_t(raw.sensorSize.width())*raw.sensorSize.height();
        const auto count=size_t(area.width())*area.height();
        if(raw.sensorSize.width()<2 || raw.sensorSize.height()<2 || sites!=raw.flags.size() ||
           raw.pixels.size()!=sites*(raw.linear?3:1) || count!=dest.pixels.size() ||
           !QRect(QPoint(),raw.sensorSize).contains(raw.crop) ||
           raster.width()>native.width() || raster.height()>native.height())return false;
        // Footprint products use unsigned 32-bit integers in the kernel.
        if(qint64(native.width())*raster.width()>std::numeric_limits<unsigned>::max() ||
           qint64(native.height())*raster.height()>std::numeric_limits<unsigned>::max())return false;
        if(!source) {
            auto src=std::make_shared<SensorSource>();
            src->pixels=metal::copy(raw.pixels.data(),raw.pixels.size()*sizeof(quint16));
            src->flags=metal::copy(raw.flags.data(),sites);
            // Metal needs a bound buffer even when hintCols is zero and no map is read.
            src->hints=raw.highlightMap.empty()?src->pixels:
                metal::copy(raw.highlightMap.data(),raw.highlightMap.size()*sizeof(raw.highlightMap[0]));
            if(!src->pixels || !src->flags || !src->hints)return false;
            source=std::move(src);
        }
        SensorParams p{};
        p.width=raw.sensorSize.width();p.height=raw.sensorSize.height();
        p.left=raw.crop.x();p.top=raw.crop.y();p.cropW=raw.crop.width();p.cropH=raw.crop.height();
        p.orientation=raw.orientation;p.linear=raw.linear;
        p.nativeW=native.width();p.nativeH=native.height();
        p.rasterW=raster.width();p.rasterH=raster.height();
        p.x=area.x();p.y=area.y();p.w=area.width();p.h=area.height();
        const auto frame=mapping?mapping->frame:QRect(QPoint(),native);
        if(!QRect(QPoint(),native).contains(frame) || raster.isEmpty() ||
           frame.width()<raster.width() || frame.height()<raster.height())return false;
        p.frameW=frame.width();p.frameH=frame.height();
        p.offsetX=frame.x();p.offsetY=frame.y();
        p.quarter=frame.size()==4*raster;
        p.turns=mapping?mapping->turns:0;
        p.warp=mapping && mapping->warped();
        if(p.warp)p.projection=Projection::make(*mapping,raster);
        p.recovery=int(recovery);
        if(recovery==Recovery::Guided && !raw.highlightMap.empty()) {
            p.hintCols=(raw.size().width()+highlight::pitch-1)/highlight::pitch;
            p.hintRows=(raw.size().height()+highlight::pitch-1)/highlight::pitch;
        }
        p.normalizer=float(raw.normalizer);
        for(int c=0;c<4;++c) {
            p.black[c]=raw.black[c];p.limit[c]=raw.limit[c];p.channel[c]=raw.channels[c];
            if(c<3) {p.wb[c]=float(wb[c]);p.clipStart[c]=float(raw.clipStart[c]);}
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
