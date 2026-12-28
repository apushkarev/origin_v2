#pragma once
#include "raw.h"
#include "sensor_kernel.h"
#include "recovery_kernel.h"
#include <limits>

namespace origin {
// Identical crop, CFA phase, recovery inputs and projection on both GPUs.
// Validate every indexable plane before binding raw buffers without bounds.
inline bool sensorParams(SensorParams &p,const RawPhoto &raw,QSize raster,QRect area,
                         Recovery recovery,Vec wb,const GeometryMap *mapping) {
    if(raster.isEmpty() || area.isEmpty() || !QRect(QPoint(),raster).contains(area))return false;
    const auto native=mapping?mapping->source:raw.size();
    const size_t sites=size_t(raw.sensorSize.width())*raw.sensorSize.height();
    if(raw.sensorSize.width()<2 || raw.sensorSize.height()<2 || sites!=raw.flags.size() ||
       raw.pixels.size()!=sites*(raw.linear?3:1) ||
       !QRect(QPoint(),raw.sensorSize).contains(raw.crop) ||
       raster.width()>native.width() || raster.height()>native.height())return false;
    // Footprint products use unsigned 32-bit integers in the kernel.
    if(qint64(native.width())*raster.width()>std::numeric_limits<unsigned>::max() ||
       qint64(native.height())*raster.height()>std::numeric_limits<unsigned>::max())return false;
    if(sites>size_t(std::numeric_limits<int>::max())/(raw.linear?3:1) ||
       raw.crop.isEmpty() || (mapping && (mapping->turns<0 || mapping->turns>3 ||
       native!=(mapping->turns%2?raw.size().transposed():raw.size()))))return false;
    if(raw.linear) {
        for(int c=0;c<3;++c)if(raw.limit[c]<=raw.black[c])return false;
    } else {
        if(!(raw.normalizer>0))return false;
        for(int c:raw.channels)if(c<0 || c>2)return false;
    }
    p={};
    p.width=raw.sensorSize.width();p.height=raw.sensorSize.height();
    p.left=raw.crop.x();p.top=raw.crop.y();p.cropW=raw.crop.width();p.cropH=raw.crop.height();
    p.orientation=raw.orientation;p.isLinear=raw.linear;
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
    if(p.hintCols && raw.highlightMap.size()!=size_t(p.hintCols)*p.hintRows*3)return false;
    return true;
}
} // namespace origin
