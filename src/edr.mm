#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CATransaction.h>
#include "metal_support.h"
#include "edr.h"
#include <QWidget>
#include <QGuiApplication>
#include <simd/simd.h>

namespace origin {
namespace {
struct MonitorParams {
    simd_float4 fit,tile;
    simd_float2 size;
    float headroom;
    int grid;
};
static_assert(sizeof(MonitorParams)==48);

// Replace textures only when a new grade or viewport arrives. An in-flight
// command buffer retains its previous textures for the duration of the draw.
struct Texture {
    id<MTLTexture> value=nil;
    qint64 key=0;
    bool upload(const QImage &image) {
        if(value && key==image.cacheKey())return true;
        if(image.isNull() || image.format()!=QImage::Format_RGBA16FPx4)return false;
        auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
              width:image.width() height:image.height() mipmapped:NO];
        desc.usage=MTLTextureUsageShaderRead;
        if(metal::device().hasUnifiedMemory)desc.storageMode=MTLStorageModeShared;
        auto next=[metal::device() newTextureWithDescriptor:desc];
        if(!next)return false;
        [next replaceRegion:MTLRegionMake2D(0,0,image.width(),image.height()) mipmapLevel:0
                  withBytes:image.constBits() bytesPerRow:image.bytesPerLine()];
        value=next;key=image.cacheKey();
        return true;
    }
};

class MacSurface final : public EdrSurface {
    __weak NSView *host;
    CAMetalLayer *layer;
    id<MTLCommandQueue> queue;
    metal::Pipeline pipeline;
    Texture base,tile;
public:
    MacSurface(NSView *view,metal::Pipeline shader):host(view),pipeline(shader) {
        queue=[metal::device() newCommandQueue];
        layer=[CAMetalLayer layer];
        layer.device=metal::device();
        layer.pixelFormat=MTLPixelFormatRGBA16Float;
        layer.framebufferOnly=NO;
        layer.wantsExtendedDynamicRangeContent=YES;
        auto space=CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearDisplayP3);
        layer.colorspace=space;
        CGColorSpaceRelease(space);
        layer.opaque=YES;
        layer.zPosition=1;
        if(!view.wantsLayer)view.wantsLayer=YES;
        [view.layer addSublayer:layer];
    }
    ~MacSurface() override {[layer removeFromSuperlayer];}
    float headroom() const override {
        return std::max(1.f,float(host.window.screen.maximumExtendedDynamicRangeColorComponentValue));
    }
    bool draw(const QImage &image,const QImage &detail,QRectF fit,QRectF area,bool grid) override {
        @autoreleasepool {
            NSView *view=host;
            if(!view || !view.window || !queue || !layer.superlayer)return false;
            const auto bounds=view.bounds;
            CGRect visible=CGRectIntersection(bounds,fit.toCGRect());
            if(CGRectIsEmpty(visible) || !base.upload(image))return false;
            if(area.isEmpty() || detail.isNull()) {tile={};area={};}
            else if(!tile.upload(detail))return false;
            CGFloat scale=view.window.backingScaleFactor;
            const NSUInteger w=std::max(1,qRound(visible.size.width*scale));
            const NSUInteger h=std::max(1,qRound(visible.size.height*scale));
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            layer.frame=visible;
            layer.contentsScale=scale;
            if(layer.drawableSize.width!=w || layer.drawableSize.height!=h)layer.drawableSize=CGSizeMake(w,h);
            [CATransaction commit];
            auto surface=[layer nextDrawable];
            auto command=[queue commandBuffer];
            auto encoder=[command computeCommandEncoder];
            if(!surface || !encoder)return false;
            auto rect=[&](QRectF r) -> simd_float4 {
                return {float(r.x()-visible.origin.x),float(r.y()-visible.origin.y),float(r.width()),float(r.height())};
            };
            const MonitorParams p{rect(fit),rect(area),{float(visible.size.width),float(visible.size.height)},headroom(),grid};
            command.label=@"Origin · HDR monitor";
            [encoder setComputePipelineState:pipeline];
            [encoder setTexture:base.value atIndex:0];
            [encoder setTexture:tile.value?:base.value atIndex:1];
            [encoder setTexture:surface.texture atIndex:2];
            [encoder setBytes:&p length:sizeof(p) atIndex:0];
            [encoder dispatchThreadgroups:MTLSizeMake((w+15)/16,(h+15)/16,1) threadsPerThreadgroup:MTLSizeMake(16,16,1)];
            [encoder endEncoding];
            [command presentDrawable:surface];
            [command commit];
            if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE")) {
                [command waitUntilCompleted];
                qInfo()<<"EDR Metal presentation"<<w<<h<<"detail"<<!area.isEmpty()<<"headroom"<<p.headroom
                       <<"completed"<<(command.status==MTLCommandBufferStatusCompleted);
                if(command.status!=MTLCommandBufferStatusCompleted)return false;
            }
            return true;
        }
    }
};
}

std::unique_ptr<EdrSurface> EdrSurface::create(QWidget *owner) {
    if(QGuiApplication::platformName()!="cocoa" || qEnvironmentVariableIsSet("ORIGIN_EDR_OFF"))return {};
    static auto library=metal::shaders({":/src/hdr_kernel.h",":/src/monitor.metal"});
    static auto shader=metal::kernel(library,@"presentHDR");
    if(!shader)return {};
    owner->setAttribute(Qt::WA_DontCreateNativeAncestors);
    auto view=(__bridge NSView *)reinterpret_cast<void *>(owner->winId());
    if(!view)return {};
    return std::make_unique<MacSurface>(view,shader);
}
} // namespace origin
