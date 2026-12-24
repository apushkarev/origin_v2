#include "raw.h"
#include "preview_kernel.h"
#include "hdr_kernel.h"
#include <QCoreApplication>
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
void verify() {
    check(std::abs(acesCctEncode(-.001)-.062365296454181)<1.e-12 &&
          std::abs(acesCctEncode(0)-.0729055341958355)<1.e-12 &&
          std::abs(acesCctEncode(.0078125)-.155251141552511)<1.e-12 &&
          std::abs(acesCctEncode(.18)-.4135884024924423)<1.e-12 &&
          std::abs(acesCctEncode(1)-.5547945205479452)<1.e-12,"ACEScct reference values");
    Catalog c;
    QTemporaryDir temp;
    RawPhoto raw;
    raw.profile=std::make_shared<Profile>(Profile::installed(dataRoot()));
    raw.linear=true;
    raw.sensorSize={541,1049};
    raw.crop={2,4,535,1039};
    raw.orientation=3;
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
        auto report=raw.exportImage(temp.filePath(name),e,c,target,o);
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EXPORT_METAL") && o.gpu)
            check(report["renderer"]=="Metal","Export fell back to CPU");
        if(!o.gpu)check(report["renderer"]=="CPU","Forced reference failed");
        check(report["width"]==size.width() && report["height"]==size.height(),"Wrong export extent");
        return report;
    };
    bool rejected=false;
    try {run("bad.tif",hdr::Target);}catch(const std::exception &){rejected=true;}
    check(rejected && !QFile::exists(temp.filePath("bad.tif")),"HDR written as SDR TIFF");
    if(ExportOptions::hasJxl()) {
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
    if(ExportOptions::hasAvif()) {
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
    // Compare the full 16-bit strips, including Metal when available.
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
    check(filmError/(bytes/2)<1,"Film export differed from reference");
    // A scene master includes the film, CAT and spatial grade, independent
    // of display target, Auto Curves and the display-referred curve.
    const auto filmGrade=e;
    o.tiffAces=true;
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
    check(acesError/(bytes/2)<1,"ACEScct Metal parity");
    // Synthetic extreme values exercise each renderer's out-of-range counter.
    e=raw.defaults(c);
    e.values["ev"]=14;
    for(bool gpu:{true,false}) {
        o.gpu=gpu;
        const auto clipped=run("over.tif")["outOfRangePixels"].toInteger();
        check(clipped>0 && clipped<=size.width()*size.height(),"Missing clipped-pixel count");
    }
    e=filmGrade;
    o.tiffAces=false;
    o.tiffBits=16;
    o.gpu=true;o.format=FileFormat::Dng;
    const auto record=run("conversion.dng");
    check(!record.contains("autoLevels") && record["conversionOnly"].toBool(),"DNG included Auto Curves");
    check(!record.contains("settings") && !record.contains("sourceSettings"),"DNG returned a grade");
    check(!QFile::exists(temp.filePath("conversion.dng.edits.json")) &&
          !QFile::exists(temp.filePath("conversion.dng.origin.json")),"DNG wrote a sidecar");
    auto dng=RawPhoto::open(temp.filePath("conversion.dng"));
    check(dng->linear && dng->size()==size && dng->matrixOnly(),"DNG layout or re-profiling");
    check(dng->scale>1 && dng->underBlack>0,"DNG lost highlight or signed shadow range");
    const auto wb=raw.gains(e)*(raw.scale*std::exp2(e.values["place"]));
    const auto &lamp=raw.profile->at(e.lamp);
    double error=0.;
    for(int y=0;y<size.height();y+=5)for(int x=0;x<size.width();x+=5) {
        const auto xyz=lamp.xyz(raw.camera(x,y)*wb);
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
        run("lossless.jxl");o.lossless=false;run("lossy.jxl");
    }
}
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {verify();}
    catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
