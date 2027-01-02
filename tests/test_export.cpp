#include "raw.h"
#ifdef ORIGIN_D3D12
#include "dng.h"
#include "direct_compute.h"
#endif
#include "fit.h"
#include "publish.h"
#include "preview_kernel.h"
#include "hdr_kernel.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QColorSpace>
#include <QtEndian>
#include <cmath>
#include <cstdio>
#ifdef ORIGIN_HAS_JXL
#include <jxl/decode_cxx.h>
#endif
#ifdef ORIGIN_HAS_AVIF
#include <avif/avif.h>
#endif

using namespace origin;
namespace {
void check(bool value,const char *what) {if(!value)fail(what);}
QByteArray read(const QString &path) {
    QFile file(path);
    check(file.open(QIODevice::ReadOnly),"Missing export");
    return file.readAll();
}
#ifdef ORIGIN_HAS_JXL
std::vector<uint16_t> decodePQ(const QByteArray &data,QSize size,int bits) {
    auto decoder=JxlDecoderMake(nullptr);
    auto *d=decoder.get();
    check(d && JxlDecoderSubscribeEvents(d,JXL_DEC_BASIC_INFO|JXL_DEC_COLOR_ENCODING|JXL_DEC_FULL_IMAGE)==JXL_DEC_SUCCESS,
          "JPEG XL decoder");
    check(JxlDecoderSetInput(d,reinterpret_cast<const uint8_t *>(data.constData()),data.size())==JXL_DEC_SUCCESS,"JXL input");
    JxlDecoderCloseInput(d);
    JxlBasicInfo info{};
    JxlColorEncoding color{};
    check(JxlDecoderProcessInput(d)==JXL_DEC_BASIC_INFO && JxlDecoderGetBasicInfo(d,&info)==JXL_DEC_SUCCESS &&
          info.bits_per_sample==bits && info.exponent_bits_per_sample==0 && QSize(info.xsize,info.ysize)==size,
          "JPEG XL dimensions or encoded precision");
    check(JxlDecoderProcessInput(d)==JXL_DEC_COLOR_ENCODING &&
          JxlDecoderGetColorAsEncodedProfile(d,JXL_COLOR_PROFILE_TARGET_ORIGINAL,&color)==JXL_DEC_SUCCESS &&
          color.primaries==JXL_PRIMARIES_2100 && color.white_point==JXL_WHITE_POINT_D65 &&
          color.transfer_function==JXL_TRANSFER_FUNCTION_PQ,"JPEG XL PQ color tags");
    const JxlPixelFormat fmt{3,JXL_TYPE_UINT16,JXL_NATIVE_ENDIAN,0};
    const JxlBitDepth depth{JXL_BIT_DEPTH_FROM_CODESTREAM,0,0};
    std::vector<uint16_t> out(size_t(size.width())*size.height()*3);
    check(JxlDecoderProcessInput(d)==JXL_DEC_NEED_IMAGE_OUT_BUFFER &&
          JxlDecoderSetImageOutBuffer(d,&fmt,out.data(),out.size()*sizeof(uint16_t))==JXL_DEC_SUCCESS &&
          JxlDecoderSetImageOutBitDepth(d,&depth)==JXL_DEC_SUCCESS &&
          JxlDecoderProcessInput(d)==JXL_DEC_FULL_IMAGE,"JPEG XL lossless decode");
    return out;
}
#endif
#ifdef ORIGIN_HAS_AVIF
void verifyAvif(const QByteArray &data,QSize size,int sampling) {
    std::unique_ptr<avifDecoder,decltype(&avifDecoderDestroy)> decoder(avifDecoderCreate(),avifDecoderDestroy);
    check(decoder && avifDecoderSetIOMemory(decoder.get(),reinterpret_cast<const uint8_t *>(data.constData()),data.size())==AVIF_RESULT_OK &&
          avifDecoderParse(decoder.get())==AVIF_RESULT_OK,"AVIF header");
    const auto *image=decoder->image;
    check(image && QSize(image->width,image->height)==size && image->depth==10 && image->yuvRange==AVIF_RANGE_FULL &&
          image->yuvFormat==(sampling?AVIF_PIXEL_FORMAT_YUV420:AVIF_PIXEL_FORMAT_YUV444) &&
          image->colorPrimaries==AVIF_COLOR_PRIMARIES_BT2020 && image->transferCharacteristics==AVIF_TRANSFER_CHARACTERISTICS_PQ &&
          image->matrixCoefficients==AVIF_MATRIX_COEFFICIENTS_BT2020_NCL,"AVIF PQ signal");
}
#endif
void synthetic(RawPhoto &raw,const QTemporaryDir &temp,QSize crop,int orientation) {
    raw.profile=std::make_shared<Profile>(Profile::installed(dataRoot()));
    raw.linear=true;
    raw.sensorSize=crop+QSize(6,10);
    raw.crop=QRect(QPoint(2,4),crop);
    raw.orientation=orientation;
    raw.black={256,256,256,0};
    raw.limit={16000,16000,16000,0};
    raw.scale=1.6;
    raw.asShot={1.61,1,1.18};
    raw.path=temp.filePath("synthetic.dng");
    QFile src(raw.path);
    check(src.open(QIODevice::WriteOnly),"Create test source");src.close();
    for(int y=0;y<raw.sensorSize.height();++y)for(int x=0;x<raw.sensorSize.width();++x) {
        int a=(x+y)%7;
        raw.pixels.push_back(100+(x*11+y*7+a*80)%12000);
        raw.pixels.push_back(110+(y*13+x*3)%14300);
        raw.pixels.push_back(156+(x*11+y*8)%12500);
        raw.flags.push_back(0);
    }
}

void verifyGeometry(const Catalog &c) {
    const Guide top{{.05,.14},{.93,.19},false},bottom{{.12,.91},{.88,.77},false};
    const Guide left{{.29,.09},{.11,.96},true},right{{.73,.07},{.85,.84},true};
    Geometry g;
    for(auto size:{QSize(6000,4000),QSize(2680,3868)}) {
        for(auto preset:Geometry::aspects()) {
            g={};g.setAspect(preset,size);
            const auto crop=g.pixels(size);
            check(QRect({},size).contains(crop),"Aspect preset leaves image");
            if(preset!="free")check(std::abs(double(crop.width())/crop.height()-g.aspectRatio())<1.e-10,
                                    "Wrong aspect preset");
            auto roundTrip=Geometry::read(g.json());
            check(roundTrip && *roundTrip==g,"Crop round-trip");
            g.rotateClockwise(size);
            check(g.pixels(size).size()==crop.size().transposed(),"Rotated aspect ratio");
            for(int i=0;i<3;++i)g.rotateClockwise(size);
            check(g.pixels(size)==crop && g.aspect==preset,"Four rotations changed crop");
        }
        g={};g.guides={left};
        check(!g.map(size).warped(),"Single vertical should stay pending");
        auto pending=g;
        pending.rotateClockwise(size);
        check(!pending.map(size).warped(),"Rotated pending guide changed projection");
        auto horizon=g;
        horizon.guides={top};
        horizon.rotateClockwise(size);
        auto restored=Geometry::read(horizon.json());
        check(restored && restored->map(size).warped(),"Rotated horizon lost correction");
        auto legacy=g.json();
        legacy.remove("turns");
        check(Geometry::read(legacy)==g,"Legacy geometry");
        legacy["turns"]=4;
        check(!Geometry::read(legacy),"Invalid rotation");
        for(QList<Guide> lines:std::initializer_list<QList<Guide>>{
                {top},{left,right},{left,right,top},{left,right,top,bottom},{top,bottom},
                {left,{{.79,.09},{.61,.96},true}}}) {
            g.guides=lines;
            auto m=g.map(size);
            check(m.valid && m.warped(),"Missing rectification");
            auto toSource=m.toSource();
            auto toOutput=toSource.inverted();
            auto xy=[&](QPointF point){return QPointF(point.x()*size.width(),point.y()*size.height());};
            for(const auto &line:lines) {
                auto delta=toOutput.map(xy(line.b))-toOutput.map(xy(line.a));
                check(std::abs(line.vertical?delta.x():delta.y())<1e-6,"Guide did not become axis-aligned");
            }
            for(int x:{0,1})for(int y:{0,1}) {
                const auto edge=toSource.map(xy({double(x),double(y)}));
                check(QRectF({},size).adjusted(-1e-6,-1e-6,1e-6,1e-6).contains(edge),"Uncovered corner");
            }
            auto roundTrip=Geometry::read(g.json());
            check(roundTrip && *roundTrip==g,"Guide round-trip");
        }
        g.guides={left,left};
        check(!g.map(size).valid && !g.map(size).warped(),"Coincident guides");
        g.guides={{{.2,.1},{.8,.9},true},{{.8,.1},{.2,.9},true}};
        check(!g.map(size).valid,"Crossing guides inside photo");
    }
    g.guides={left,right,left};
    check(!Geometry::read(g.json()),"Accepted too many guides");
    g={};g.crop={-.3,0,.9,1};
    check(!Geometry::read(g.json()),"Accepted out-of-bounds crop");

    QTemporaryDir temp;
    RawPhoto raw;
    synthetic(raw,temp,{1040,555},6);
    auto e=raw.defaults(c);
    const auto full=raw.render(e,c,0,true);
    e.geometry.crop={.08,.05,.8,.9};
    const auto frame=e.geometry.pixels(raw.size());
    check(raw.render(e,c,0,true).pixels==full.pixels.copy(frame),"Crop changed source samples");
    e.geometry.crop.translate(.07,0);
    const auto moved=e.geometry.pixels(raw.size());
    check(raw.render(e,c,0,true).pixels==full.pixels.copy(moved),"Cached previous crop origin");
    check(e.geometry.map(raw.size()).sourcePixel({0,0},moved.size())==moved.topLeft(),"Picker ignored crop");
    const auto cropImage=full.pixels.copy(moved);
    auto turn=QTransform().rotate(90);
    auto rotated=cropImage;
    for(int i=1;i<=4;++i) {
        e.geometry.rotateClockwise(raw.size());
        rotated=rotated.transformed(turn);
        check(raw.render(e,c,0,true).pixels==rotated,"Quarter turn changed native pixels");
        if(i==1)check(e.geometry.map(raw.size()).sourcePixel({0,0},rotated.size())==moved.bottomLeft(),
                      "Picker ignored rotation");
    }
    e.geometry.guides={top,bottom,left,right};
    const auto cpu=raw.render(e,c,0,true);
    check(cpu.pixels!=full.pixels.copy(moved),"Cached previous geometry");
    auto fit=raw.render(e,c,0,false,RenderMode::Preview);
    const QRect tile(36,41,210,290);
    raw.refine(fit,e,c,0,{moved.size(),tile});
    auto compare=[](const QImage &a,const QImage &b) {
        check(a.size()==b.size(),"Geometry render size mismatch");
        int peak=0;
        for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x) {
            auto u=a.pixel(x,y),v=b.pixel(x,y);
            for(int shift:{0,8,16})
                peak=std::max(peak,std::abs(int((u>>shift)&255)-int((v>>shift)&255)));
        }
        check(peak<=2,"Geometry renderer color disagreement");
    };
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_METAL"))
        check(fit.metalSensor && fit.detail.metalSensor,"Geometry fell back to CPU");
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_D3D12"))
        check(fit.direct3dSensor && fit.detail.direct3dSensor,"Geometry fell back to CPU");
    compare(fit.pixels,raw.render(e,c,0,false).pixels);
    compare(fit.detail.pixels,cpu.pixels.copy(tile));
    ExportOptions options;
    options.format=FileFormat::Png;
    const auto path=temp.filePath("projected.png");
    auto report=raw.exportImage(path,e,c,0,options);
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_METAL"))
        check(report["renderer"]=="Metal","Transformed export fell back to CPU");
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_D3D12"))
        check(report["renderer"]=="Direct3D 12","Transformed export fell back to CPU");
    compare(QImage(path),cpu.pixels);
    PublishSource publish;
    publish.grade=e;
    raw.preparePublish(publish,c,0,1920);
    check(publish.size==moved.size(),"Publish did not respect the crop");
    e.geometry.rotateClockwise(raw.size());
    auto expected=cpu.pixels.transformed(turn);
    compare(raw.render(e,c,0,true).pixels,expected);
    auto rotatedReport=raw.exportImage(temp.filePath("rotated.png"),e,c,0,options);
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_METAL"))
        check(rotatedReport["renderer"]=="Metal","Rotated export fell back to CPU");
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_D3D12"))
        check(rotatedReport["renderer"]=="Direct3D 12","Rotated export fell back to CPU");
    compare(QImage(temp.filePath("rotated.png")),expected);
}

void verifySharpening(const Catalog &c) {
    // A fine, low-contrast checker next to a strong edge and a constant area.
    PublishSource source;
    source.allocate({32,16},0,false);
    for(int y=0;y<16;++y)for(int x=0;x<32;++x) {
        double v=x<12?.45+.035*((x+y)%2):x<22?.12:.88;
        source.signal[32*y+x]=ScenePixel({v,v,v});
    }
    auto render=[&](const Edit &edit) {
        QByteArray result(32*16*3,Qt::Uninitialized);
        check(source.pack(edit,8,result),"Publish packing");
        return result;
    };
    auto sample=[](const QByteArray &pixels,int x){return int(uchar(pixels[3*(32*8+x)]));};
    auto off=c.defaults;
    off.values["pubGlobal"]=0;
    auto plain=render(off);
    auto bypass=c.defaults;
    bypass.bypassed.insert("publish");
    check(render(bypass)==plain,"Global zero must bypass all sharpening");
    auto solo=c.defaults;
    solo.values["pubGlobal"]=100;
    const QStringList effects{"pubHigh","pubDark","pubLight","pubTexture"};
    for(const auto &key:effects)solo.values[key]=0;
    check(render(solo)==plain,"Zero strengths must be neutral");
    for(const auto &key:effects) {
        solo.values[key]=100;
        auto detail=render(solo);
        check(sample(detail,5)-sample(detail,4)>sample(plain,5)-sample(plain,4),"Missing texture enhancement");
        if(key=="pubDark")check(sample(detail,5)==sample(plain,5),"Darken lifted brighter detail");
        if(key=="pubLight")check(sample(detail,4)==sample(plain,4),"Lighten reduced darker detail");
        solo.values[key]=0;
    }
    auto full=c.defaults;
    full.values["pubGlobal"]=100;
    auto strong=render(full),half=render(c.defaults);
    for(int x=0;x<32;++x) {
        check(std::abs(2*sample(half,x)-sample(plain,x)-sample(strong,x))<=2,"Global blend");
        if(x>=14)check(std::abs(sample(strong,x)-sample(plain,x))<=1,"Flat field or strong edge halo");
    }
}

void verifyFit(const Catalog &c,const Edit &grade) {
    verifySharpening(c);
    ExportOptions o;
    const QSize landscape(6000,4000);
    check(o.fittedSize(landscape)==landscape,"Fit must be opt-in");
    o.longEdge=2560;
    check(o.fittedSize(landscape)==QSize(2560,1707) &&
          o.fittedSize(landscape.transposed())==QSize(1707,2560),"Long-edge rounding");
    o.longEdge=3840;
    check(o.fittedSize(landscape)==QSize(3840,2560) && o.fittedSize({800,600})==QSize(800,600),
          "Fit upscaled a small input");
    o.longEdge=1234;
    bool rejected=false;
    try {o.validate();}catch(const std::exception &){rejected=true;}
    check(rejected,"Unknown size accepted");
    // A black/white pattern must average to half the light. A constant
    // channel must stay constant even where the filter meets image edges.
    FitPlan plan({128,1},{32,1});
    ScenePixel input[128],output[32];
    for(int i=0;i<128;++i)input[i]=ScenePixel({double(i%2),.42,0});
    plan.horizontal(input,output);
    for(int i=0;i<32;++i) {
        check(std::abs(output[i].g-.42)<1.e-6,"Fit edge darkening");
        if(i>=2 && i<30)
            check(std::abs(displaySignal(output[i].rgb(),0).x-.735357)<1.e-5,"Aliasing or gamma averaging");
    }

    QTemporaryDir temp;
    RawPhoto raw;
    synthetic(raw,temp,{3000,250},6);
    const QSize expected(160,1920);
    o.longEdge=1920;o.zip=false;
    auto run=[&](QString name,int target) {
        const auto path=temp.filePath(name);
        const auto report=raw.exportImage(path,grade,c,target,o);
        if(o.gpu && qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_METAL"))
            check(report["renderer"]=="Metal","Fit fell back to CPU");
        if(o.gpu && qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_D3D12"))
            check(report["renderer"]=="Direct3D 12","Fit fell back to CPU");
        if(o.gpu && o.format==FileFormat::Dng && qEnvironmentVariableIsSet("ORIGIN_REQUIRE_DNG_D3D12"))
            check(report["packing"]=="Direct3D 12","Fitted DNG fell back to CPU packing");
        check(report["nativeWidth"]==250 && report["nativeHeight"]==3000 &&
              report["width"]==expected.width() && report["height"]==expected.height(),
              "Fit used sensor dimensions instead of oriented crop");
        return read(path);
    };
    // A rotated crop spans several export strips. Include local edits and
    // film, and compare the entire image including the overlap regions.
    const int bytes=expected.width()*expected.height()*6;
    for(bool scene:{false,true}) {
        o.format=scene?FileFormat::SceneTiff:FileFormat::Tiff;
        o.withCorrections=scene;
        o.gpu=false;
        auto cpu=run("fit-cpu.tif",1).right(bytes);
        o.gpu=true;
        auto gpu=run("fit.tif",1).right(bytes);
        double error=0;
        for(int i=0;i<bytes;i+=2)
            error+=std::abs(int(qFromLittleEndian<quint16>(cpu.constData()+i))-
                            int(qFromLittleEndian<quint16>(gpu.constData()+i)));
        check(error/(bytes/2)<1,"Fit CPU and GPU mismatch");
    }
    o.format=FileFormat::Tiff;o.withCorrections=false;
    // Inspect output at 1:1 in the selected space. A fitted 8-bit display
    // export must use the same processed output pixels, even around seams.
    PublishSource base;
    base.grade=grade;
    raw.preparePublish(base,c,1,o.longEdge);
    const auto before=base.preview(grade,SkinView::Off,true);
    const auto after=base.preview(grade,SkinView::Off);
    check(after.pixels.size()==expected && after.pixels!=before.pixels,"Publish preview extent or missing effect");
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"))
        check(after.metal && base.accelerated,"Publish preview fell back to CPU");
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_D3D12"))
        check(after.direct3d && base.accelerated,"Direct3D Publish preview fell back to CPU");
    check(before.scopeValues().size()==after.scopeValues().size() && !after.scopeValues().empty(),"Publish scopes");
    o.tiffBits=8;
    o.gpu=base.accelerated;
    auto published=run("publish.tif",1).right(bytes/2);
    auto disabled=grade;
    disabled.bypassed.insert("publish");
    auto path=temp.filePath("bypass.tif");
    auto record=raw.exportImage(path,disabled,c,1,o);
    check(!record["publishApplied"].toBool(true),"Bypassed sharpening was applied");
#ifdef ORIGIN_D3D12
    if(after.direct3d) {
        // A non-word-aligned RGB tail exercises the last work item at each
        // precision. Use the same floating-point signal for both packers.
        PublishSource odd;
        odd.allocate({17,9},1,true);
        std::copy_n(base.signal.data(),odd.signal.size(),odd.signal.data());
        for(int depth:{8,10,12,16}) {
            const int step=depth>8?2:1;
            const int length=int(odd.signal.size())*3*step;
            QByteArray cpu(length+4,'!'),gpu(cpu);
            odd.accelerated=false;
            check(odd.pack(grade,depth,cpu),"CPU output packing");
            odd.accelerated=true;
            check(odd.pack(grade,depth,gpu),"Direct3D output packing");
            check(gpu.right(4)=="!!!!","Export overwrote the last partial word");
            for(int i=0;i<length;i+=step) {
                auto code=[&](const QByteArray &v)->int {
                    return step==1?uchar(v[i]):qFromLittleEndian<quint16>(v.constData()+i);
                };
                check(std::abs(code(cpu)-code(gpu))<=1,"Publish code did not match CPU");
            }
        }
    }
#endif
    auto clean=read(path).right(bytes/2);
    check(clean!=published,"Fit failed to sharpen");
    auto compare=[&](const Frame &preview,const QByteArray &file) {
        auto rgb=preview.pixels.convertToFormat(QImage::Format_RGB888);
        for(int i=0;i<file.size();++i)
            check(std::abs(int(rgb.constBits()[i])-int(uchar(file[i])))<=1,"Publish preview disagrees with TIFF");
    };
    compare(after,published);
    compare(before,clean);
    o.tiffBits=16;
    o.gpu=true;
    if(hdrOutputEnabled) {
#ifdef ORIGIN_HAS_JXL
        o.format=FileFormat::Jxl;o.jxlBits=12;o.effort=2;
        const auto codes=decodePQ(run("fit.jxl",hdr::Target),expected,12);
        auto peak=*std::max_element(codes.begin(),codes.end());
        check(peak>0 && peak<=std::round(hdr::peakCode()*4095),"Fit HDR range");
#endif
#ifdef ORIGIN_HAS_AVIF
        o.format=FileFormat::Avif;
        verifyAvif(run("fit.avif",hdr::Target),expected,0);
#endif
    }
    o.format=FileFormat::Dng;
    run("fit.dng",1);
    auto dng=RawPhoto::open(temp.filePath("fit.dng"));
    check(dng->matrixOnly() && dng->size()==expected,"Fitted DNG layout");
    o.gpu=false;
    auto plain=raw.defaults(c);plain.values["place"]=grade.values["place"];
    raw.exportImage(temp.filePath("plain.dng"),plain,c,0,o);
    auto ref=RawPhoto::open(temp.filePath("plain.dng"));
    for(int y=0;y<expected.height();++y)for(int x=0;x<expected.width();x+=17) {
        auto a=dng->camera(x,y)*dng->scale,b=ref->camera(x,y)*ref->scale;
        for(int k=0;k<3;++k)check(std::abs(a[k]-b[k])<.0003,"Fitted DNG changed XYZ or applied grade");
    }
}

void verify() {
    check(std::abs(acesCctEncode(-.001)-.062365296454181)<1.e-12 &&
          std::abs(acesCctEncode(0)-.0729055341958355)<1.e-12 &&
          std::abs(acesCctEncode(.0078125)-.155251141552511)<1.e-12 &&
          std::abs(acesCctEncode(.18)-.4135884024924423)<1.e-12 &&
          std::abs(acesCctEncode(1)-.5547945205479452)<1.e-12,"ACEScct reference values");
    Catalog c;
    verifyGeometry(c);
    QTemporaryDir temp;
    RawPhoto raw;
    synthetic(raw,temp,{535,1039},3);
    const auto size=raw.size();
    auto e=raw.defaults(c);
    e.values["ev"]=.5;e.values["temp"]=5200;e.values["tint"]=9;
    e.values["place"]=.55;e.values["contrast"]=11;e.values["rgbContrast"]=-4;
    e.values["eq055"]=45;e.values["eq1"]=-16;e.values["eq016"]=17;
    e.values["shadowAmount"]=.7;e.values["highlightAmount"]=-.45;
    e.values["shadowRadius"]=3.1;e.values["highlightRadius"]=5;
    e.curves[1][2]={{0,0},{.4,.49},{1,1}};
    e.autoCurve=AutoCurve::PerChannel;
    const auto cpu=raw.render(e,c,1,true);
    ExportOptions o;
    check(o.zip && o.lossless,"Expected ZIP TIFF and lossless JPEG XL defaults");
    o.zip=false; // Read the packed RGB strip for numeric comparisons.
    auto run=[&](QString name,int target=1) {
        const auto path=temp.filePath(name);
        const auto legacy=path+".edits.json";
        const bool existing=QFile::exists(legacy);
        const auto before=existing?read(legacy):QByteArray{};
        auto report=raw.exportImage(path,e,c,target,o);
        check(QFile::exists(legacy)==existing && (!existing || read(legacy)==before) &&
              !QFile::exists(path+".origin.json"),"Image export created or changed a sidecar");
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_METAL") && o.gpu)
            check(report["renderer"]=="Metal","Export fell back to CPU");
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_D3D12") && o.gpu)
            check(report["renderer"]=="Direct3D 12","Export fell back to CPU");
        if(!o.gpu)check(report["renderer"]=="CPU","Forced reference failed");
        check(report["width"]==size.width() && report["height"]==size.height(),"Wrong export extent");
        return report;
    };
    bool rejected=false;
    try {run("bad.tif",hdr::Target);}catch(const std::exception &){rejected=true;}
    check(rejected && !QFile::exists(temp.filePath("bad.tif")),"HDR written as SDR TIFF");
    if(!hdrOutputEnabled) {
        for(auto format:{FileFormat::Jxl,FileFormat::Avif}) {
            ExportOptions options;
            options.format=format;
            const auto path=temp.filePath("blocked"+options.suffix());
            bool blocked=false;
            try {raw.exportImage(path,e,c,hdr::Target,options);}
            catch(const std::exception &ex) {blocked=QString::fromUtf8(ex.what()).contains("HDR PQ");}
            check(blocked && !QFile::exists(path) && !QFile::exists(path+".edits.json"),"HDR escaped SDR-only export guard");
            if(format==FileFormat::Avif ? ExportOptions::hasAvif() : ExportOptions::hasJxl()) {
                auto record=raw.exportImage(path,e,c,0,options);
                check(record["target"]=="sRGB" && QFile::exists(path),"SDR codec was disabled with HDR");
                if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_D3D12"))
                    check(record["renderer"]=="Direct3D 12","SDR codec fell back to CPU");
            }
        }
    }
    if(hdrOutputEnabled && ExportOptions::hasJxl()) {
        ExportOptions scratch=o;
        o.format=FileFormat::Jxl;o.effort=2;
        std::vector<uint16_t> reference;
        for(int b:{16,12,10}) {
            o.jxlBits=b;
            auto report=run(QString("hdr-%1.jxl").arg(b),hdr::Target);
            check(report["target"]=="Rec.2100 PQ" && report["bits"]==b && report["peakNits"]==1000 &&
                  report["referenceWhiteNits"]==203 && report["transfer"]=="ST 2084","HDR JXL metadata");
#ifdef ORIGIN_HAS_JXL
            auto codes=decodePQ(read(temp.filePath(QString("hdr-%1.jxl").arg(b))),size,b);
            const int maxCode=(1<<b)-1;
            auto peak=*std::max_element(codes.begin(),codes.end());
            check(peak>.5*maxCode && peak<=std::round(hdr::peakCode()*maxCode),"Absolute PQ code range");
            if(b==16)reference=std::move(codes);
            else for(size_t i=0;i<codes.size();i++) {
                // Allow half a code for each independent rounding from float.
                const double scale=maxCode/65535.;
                check(std::abs(codes[i]-reference[i]*scale)<=.5*(1.+scale)+.0001,"JPEG XL depth rescale");
            }
#endif
        }
        o=scratch;
    }
    if(hdrOutputEnabled && ExportOptions::hasAvif()) {
        ExportOptions scratch=o;
        o.format=FileFormat::Avif;o.avifSpeed=10;
        for(int sampling:{0,1}) {
            o.avifSampling=sampling;
            auto report=run(QString("hdr-%1.avif").arg(sampling),hdr::Target);
            check(report["bits"]==10 && report["subsampling"]==(sampling?"4:2:0":"4:4:4"),"HDR AVIF settings");
#ifdef ORIGIN_HAS_AVIF
            verifyAvif(read(temp.filePath(QString("hdr-%1.avif").arg(sampling))),size,sampling);
#endif
        }
        o=scratch;
    }
    // Compare the full 16-bit strips, including GPU output when available.
    const auto saved=e;
    e.values["subSat"]=42;
    e.curves[0][0]={{0,0},{.38,.46},{1,1}};
    for(const auto &id:gradingSections)e.bypassed.insert(id);
    const auto muted=run("bypassed.tif");
    check(!muted.contains("autoLevels") && muted["settings"].toObject()==e.json(),
          "Disabled Auto Curves analyzed or export forgot the edit");
    e=raw.defaults(c);
    e.values["place"]=saved.values["place"];
    run("conversion.tif");
    const int bytes=size.width()*size.height()*6;
    check(read(temp.filePath("bypassed.tif")).right(bytes)==read(temp.filePath("conversion.tif")).right(bytes),
          "Disabled section affected exported pixels");
    e=saved;
    auto rgb=run("rgb.tif");
    check(rgb["autoLevels"].toObject()==cpu.levels.json(),"Auto endpoint changed");
    const auto packed=read(temp.filePath("rgb.tif")).right(size.width()*size.height()*6);
    auto checkStrips=[&](const QByteArray &strip,const Frame &frame) {
        int maxDelta=0;
        for(int y=0;y<size.height();++y)for(int x=0;x<size.width();++x) {
            auto px=frame.pixels.pixel(x,y);
            const int color[]={qRed(px),qGreen(px),qBlue(px)};
            for(int k=0;k<3;++k) {
                int v=qFromLittleEndian<quint16>(strip.constData()+6*(y*size.width()+x)+2*k);
                maxDelta=std::max(maxDelta,std::abs(color[k]-qRound(v/257.)));
            }
        }
        check(maxDelta<=1,"Native spatial strip differs from the full render");
    };
    checkStrips(packed,cpu);
    o.gpu=false;run("reference.tif");
    auto reference=read(temp.filePath("reference.tif")).right(packed.size());
    int peak=0;
    double mean=0.;
    for(int i=0;i<packed.size();i+=2) {
        const int v=qFromLittleEndian<quint16>(packed.constData()+i);
        const int r=qFromLittleEndian<quint16>(reference.constData()+i);
        peak=std::max(peak,std::abs(v-r));
        mean+=std::abs(v-r);
    }
    mean/=packed.size()/2;
    std::printf("Spatial export vs reference: mean %.6f peak %d in 16 bits\n",mean,peak);
    check(peak<128 && mean<.25,"Excessive 16-bit export error");
    e.film.enabled=true;
    e.film.before[0]={{0,0},{.4,.33},{1,1}};
    e.values["printGamma"]=.33;
    e.values["preTemp"]=7300;e.values["preTint"]=-9;
    e.values["shaperStrength"]=.73;
    e.values["trimBlack"]=-1;
    o.gpu=true;
    auto printed=run("film.tif");
    check(printed["settings"].toObject()["filmOn"].toBool(),"Film missing from RGB record");
    auto filmBytes=read(temp.filePath("film.tif")).right(bytes);
    check(filmBytes!=packed,"Film missing from RGB export");
    checkStrips(filmBytes,raw.render(e,c,1,true));
    o.gpu=false;run("film-reference.tif");
    auto filmCPU=read(temp.filePath("film-reference.tif")).right(bytes);
    double filmError=0;
    for(int i=0;i<bytes;i+=2)
        filmError+=std::abs(int(qFromLittleEndian<quint16>(filmBytes.constData()+i))-
                            int(qFromLittleEndian<quint16>(filmCPU.constData()+i)));
    std::printf("Film export vs CPU mean %.6f in 16 bits\n",filmError/(bytes/2));
#ifdef ORIGIN_D3D12
    if(printed["renderer"]=="Direct3D 12") {
        // Force a failure after camera conversion and again at the film
        // stage. An incomplete device-only strip must never reach a codec.
        for(auto key:{"ORIGIN_SPATIAL_CPU","ORIGIN_FILM_CPU"}) {
            const auto path=temp.filePath(QString(key)+".tif");
            qputenv(key,"1");
            auto fallback=o;
            fallback.gpu=true;
            const auto report=raw.exportImage(path,e,c,1,fallback);
            qunsetenv(key);
            check(report["renderer"]=="CPU" && read(path).right(bytes)==filmCPU,
                  "Failed GPU strip did not restart on CPU");
        }
    }
#endif
    check(filmError/(bytes/2)<1,"Film export differed from reference");
    // A scene master includes the film, CAT and spatial grade, independent
    // of display target, Auto Curves and the display-referred curve.
    const auto filmGrade=e;
    verifyFit(c,filmGrade);
    // Original and scene outputs are independent of the publication recipe.
    ExportOptions skip;
    skip.zip=false;
    auto quiet=filmGrade;
    quiet.values["pubGlobal"]=0;
    for(bool scene:{false,true}) {
        skip.format=scene?FileFormat::SceneTiff:FileFormat::Tiff;
        skip.withCorrections=scene;
        skip.longEdge=scene?1920:0;
        auto a=temp.filePath(scene?"scene-pub.tif":"native-pub.tif");
        auto b=temp.filePath(scene?"scene-off.tif":"native-off.tif");
        raw.exportImage(a,filmGrade,c,1,skip);
        raw.exportImage(b,quiet,c,1,skip);
        check(read(a).right(bytes)==read(b).right(bytes),"Sharpened an original or scene export");
    }
    // Default scene export must be independent of the entire creative stack.
    // Profile EV is part of conversion and must survive. Test both backends.
    for(auto format:{FileFormat::SceneTiff,FileFormat::Exr}) {
        o.format=format;
        const auto suffix=o.suffix();
        check(!o.withCorrections && o.scene(),"Scene default must be conversion only");
        for(bool gpu:{false,true}) {
            o.gpu=gpu;
            e=filmGrade;
            auto data=run("unedited"+suffix);
            check(data["conversionOnly"].toBool() && data["sceneReferred"].toBool() &&
                  !data.contains("autoLevels"),"Conversion-only stage");
            auto original=read(temp.filePath("unedited"+suffix));
            if(format==FileFormat::Exr) {
                check(data["bits"]==32 && data["transfer"]=="Linear" && data["compression"]=="ZIP" &&
                      original.startsWith(QByteArray::fromHex("762f310102000000")),"EXR format");
            }
            e=raw.defaults(c);
            e.values["place"]=filmGrade.values["place"];
            run("same"+suffix,0);
            check(read(temp.filePath("same"+suffix))==original,"Grading changed conversion-only output");
            e.values["place"]=0;
            run("profile"+suffix);
            check(read(temp.filePath("profile"+suffix))!=original,"Scene export lost Profile EV");
            o.withCorrections=true;
            e=filmGrade;
            check(!run("graded"+suffix)["conversionOnly"].toBool(),"Graded scene stage");
            auto graded=read(temp.filePath("graded"+suffix));
            check(graded!=original,"Scene corrections missing");
            e.autoCurve=AutoCurve::Off;
            e.curves[1]=c.defaults.curves[1];
            run("graded-again"+suffix,0);
            check(read(temp.filePath("graded-again"+suffix))==graded,"Display edits leaked into scene output");
            o.withCorrections=false;
        }
    }
    e=filmGrade;
    o.gpu=false;
    o.format=FileFormat::SceneTiff;
    o.withCorrections=true;
    o.tiffBits=8;
    const auto aces=run("scene.tif");
    check(aces["target"]=="ACES AP1 / ACEScct" && aces["bits"]==16 &&
          !aces.contains("autoLevels") && aces.contains("outOfRangePixels"),"Scene TIFF metadata");
    const auto master=read(temp.filePath("scene.tif"));
    check(master.left(master.size()-bytes).contains("ACES AP1 / ACEScct") &&
          master.right(bytes)!=filmCPU,"ACEScct was tagged or encoded for display");
    e.autoCurve=AutoCurve::Off;
    e.curves[1]=c.defaults.curves[1];
    run("no-display.tif",0);
    check(read(temp.filePath("no-display.tif"))==master,"Display edits changed ACEScct");
    for(const QString id:{"preCat","cat"}) {
        e.bypassed.insert(id);
        const auto filename="no-"+id+".tif";
        run(filename);
        check(read(temp.filePath(filename)).right(bytes)!=master.right(bytes),"Missing CAT in ACEScct");
        e.bypassed.remove(id);
    }
    e.curves[0][0]={{0,0},{.4,.7},{1,1}};
    run("scene-curve.tif");
    check(read(temp.filePath("scene-curve.tif"))!=master,"Missing scene curve in ACEScct");
    e=filmGrade;
    e.film.enabled=false;
    run("no-film.tif");
    check(read(temp.filePath("no-film.tif"))!=master,"Missing film in ACEScct");
    e=filmGrade;
    o.gpu=true;
    run("scene-metal.tif",0);
    const auto gpuMaster=read(temp.filePath("scene-metal.tif")).right(bytes);
    const auto cpuMaster=master.right(bytes);
    double acesError=0;
    for(int i=0;i<bytes;i+=2)
        acesError+=std::abs(int(qFromLittleEndian<quint16>(gpuMaster.constData()+i))-
                            int(qFromLittleEndian<quint16>(cpuMaster.constData()+i)));
    std::printf("ACEScct with film vs CPU mean %.6f in 16 bits\n",acesError/(bytes/2));
    check(acesError/(bytes/2)<1,"ACEScct GPU parity");
    // Synthetic extreme values exercise each renderer's out-of-range counter.
    e=raw.defaults(c);
    e.values["ev"]=14;
    for(bool gpu:{true,false}) {
        o.gpu=gpu;
        const auto clipped=run("over.tif")["outOfRangePixels"].toInteger();
        check(clipped>0 && clipped<=size.width()*size.height(),"Missing clipped-pixel count");
    }
    e=filmGrade;
    o.format=FileFormat::Tiff;o.withCorrections=false;
    o.tiffBits=16;
    o.gpu=true;o.format=FileFormat::Dng;
    const auto record=run("conversion.dng");
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_DNG_D3D12"))
        check(record["packing"]=="Direct3D 12","Full DNG fell back to CPU packing");
    check(!record.contains("autoLevels") && record["conversionOnly"].toBool(),"DNG included Auto Curves");
    check(!record.contains("settings") && !record.contains("sourceSettings"),"DNG returned a grade");
    check(!QFile::exists(temp.filePath("conversion.dng.edits.json")) &&
          !QFile::exists(temp.filePath("conversion.dng.origin.json")),"DNG wrote a sidecar");
    auto dng=RawPhoto::open(temp.filePath("conversion.dng"));
    check(dng->linear && dng->size()==size && dng->matrixOnly(),"DNG layout or re-profiling");
    check(dng->scale>1 && dng->underBlack>0,"DNG lost highlight or signed shadow range");
    const auto wb=raw.gains(e)*(raw.scale*std::exp2(e.values["place"]));
    const auto lamp=raw.profile->resolve(e.lamp);
    double error=0.;
    for(int y=0;y<size.height();y+=5)for(int x=0;x<size.width();x+=5) {
        const auto xyz=lamp->xyz(raw.camera(x,y)*wb);
        const auto actual=dng->camera(x,y)*dng->scale;
        for(int k=0;k<3;k++)error=std::max(error,std::abs(xyz[k]-actual[k]));
    }
    double quantum=dng->scale/(dng->limit[0]-dng->black[0]);
    std::printf("DNG peak XYZ error %.8g, encoding step %.8g\n",error,quantum);
    check(error<quantum*.51+5.e-5,"Conversion-only XYZ mismatch");
    const auto place=e.values["place"];
    e=raw.defaults(c);e.values["place"]=place;
    QFile unrelated(temp.filePath("plain.dng.edits.json"));
    check(unrelated.open(QIODevice::WriteOnly) && unrelated.write("keep")==4,"Create unrelated JSON");
    unrelated.close();
    run("plain.dng",0);
    check(read(unrelated.fileName())=="keep","DNG touched an existing JSON");
    check(read(temp.filePath("conversion.dng"))==read(temp.filePath("plain.dng")),
          "Display target or creative edits changed the DNG");
    e.values["place"]=0;run("gain.dng");
    check(read(temp.filePath("plain.dng"))!=read(temp.filePath("gain.dng")),"DNG dropped Profile EV");
    bool protectedFile=false;
    try {run("plain.dng");}catch(const std::exception &){protectedFile=true;}
    check(protectedFile,"DNG overwrite");
    o.format=FileFormat::Jpeg;
    for(o.subsampling=0;o.subsampling<=2;++o.subsampling) {
        o.progressive=o.subsampling!=1;
        auto name=QString("export%1.jpg").arg(o.subsampling);
        run(name);
        QImage jpeg(temp.filePath(name));
        check(jpeg.size()==size && jpeg.colorSpace()==targetSpace(1),"JPEG size or profile");
    }
    o.format=FileFormat::Tiff;
    for(int bits:{8,16})for(bool zip:{false,true}) {
        o.tiffBits=bits;o.zip=zip;
        auto report=run("depth.tif");
        check(report["bits"]==bits && report["compression"]==(zip?"ZIP":"None"),"TIFF options");
    }
    if(ExportOptions::hasJxl()) {
        o.format=FileFormat::Jxl;o.effort=3;
        for(int bits:{10,12,16}) {
            o.jxlBits=bits;
            check(run("lossless.jxl")["bits"]==bits,"SDR JPEG XL depth");
        }
        o.lossless=false;run("lossy.jxl");
    }
}

// Optional whole-photo measurement. Include the encoder and the disk write
// in the timer. Exclude RAW decoding, profiling and verification reads.
void benchmark(const QString &path) {
    Catalog c;
    auto raw=RawPhoto::open(path);
    auto grade=raw->defaults(c);
    grade.film.enabled=true;
    grade.film.before[0]={{0,0},{.45,.51},{1,1}};
    grade.values["shadowAmount"]=.55;grade.values["highlightAmount"]=-.65;
    grade.values["shadowRadius"]=3;grade.values["highlightRadius"]=1.5;
    grade.values["eq055"]=25;grade.values["eq1"]=-15;
    QTemporaryDir temp;
    check(temp.isValid(),"Missing export benchmark directory");
    for(int edge:{0,1920}) {
        ExportOptions o;
        o.longEdge=edge;o.zip=false;
        const auto size=o.fittedSize(raw->outputSize(grade));
        const qsizetype bytes=qsizetype(size.width())*size.height()*6;
        auto run=[&](bool accelerated) {
            const auto dest=temp.filePath(accelerated?"device.tif":"reference.tif");
            o.gpu=accelerated;
            QElapsedTimer clock;
            clock.start();
            const auto report=raw->exportImage(dest,grade,c,0,o);
            const double ms=clock.nsecsElapsed()/1e6;
            const auto renderer=report["renderer"].toString();
            check(accelerated?(renderer=="Direct3D 12" || renderer=="Metal"):renderer=="CPU",
                  "Unexpected renderer in export benchmark");
            std::printf("%s %dx%d TIFF16 %.2f ms\n",qPrintable(renderer),size.width(),size.height(),ms);
            auto pixels=read(dest).right(bytes);
            check(pixels.size()==bytes,"Incomplete benchmark TIFF");
            return pixels;
        };
        auto cpu=run(false);
        auto gpu=run(true);
        double sum=0;
        int peak=0;
        for(qsizetype i=0;i<bytes;i+=2) {
            int delta=std::abs(int(qFromLittleEndian<quint16>(cpu.constData()+i))-
                               int(qFromLittleEndian<quint16>(gpu.constData()+i)));
            sum+=delta;
            peak=std::max(peak,delta);
        }
        std::printf("TIFF16 mean %.6f, peak %d\n",sum/(bytes/2),peak);
        check(sum/(bytes/2)<1,"Whole-photo GPU export did not match the CPU");
    }
}
}
#ifdef ORIGIN_D3D12
// Use identical input floats so this comparison tests packing in isolation.
// Odd dimensions, a partial strip, both signs and a peak in the final strip.
static void dngPacking() {
    if(!directDoublePrecision()) {
        check(!qEnvironmentVariableIsSet("ORIGIN_REQUIRE_DNG_D3D12"),"No Direct3D FP64 support");
        return;
    }
    const QSize size(519,571);
    const int w=size.width(),h=size.height();
    std::vector<ScenePixel> input(w*h);
    for(int i=0;i<w*h;i++)input[i]=ScenePixel({i/65536.,double(i%10007)/10007.-.12,(i%13)/16.});
    input.back().b=8.125f;
    QTemporaryDir dir;
    QJsonObject ref;
    encodeDng(dir.filePath("cpu.dng"),size,input,ref);
    const auto expected=read(dir.filePath("cpu.dng"));
    for(size_t limit:{size_t(0),size_t(1<<24)}) {
        DirectDng dng(size,limit);
        for(int y=0;y<h;y+=117) {
            const int rows=std::min(117,h-y);
            Plane plane;
            check(DirectBatch::run([&](DirectBatch &batch) {
                plane=batch.upload(input.data()+w*y,w*rows*sizeof(ScenePixel));
            }),"XYZ upload failed");
            check(dng.add(plane,nullptr,FitBand{y,rows,y,rows,w,1},w),"DNG reduction failed");
        }
        check(dng.finish(),"DNG packing failed");
        QJsonObject report;
        encodeDng(dir.filePath("gpu.dng"),size,{},report,&dng.packed());
        check(report==ref && read(dir.filePath("gpu.dng"))==expected,"DNG packed bytes differ");
    }
}
#endif

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
#ifdef ORIGIN_D3D12
        dngPacking();
#endif
        verify();
        auto source=qEnvironmentVariable("ORIGIN_EXPORT_BENCHMARK");
        if(!source.isEmpty())benchmark(source);
    }
    catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
