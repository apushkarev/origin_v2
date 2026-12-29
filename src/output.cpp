#include "output.h"
#include "dng.h"
#include "hdr_kernel.h"
#ifdef ORIGIN_HAS_AVIF
#include <avif/avif.h>
#endif
#include "preview.h"
#include "profile.h"
#include <QColorSpace>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QtEndian>
#include <turbojpeg.h>
#include <zlib.h>
#ifdef ORIGIN_HAS_JXL
#include <jxl/encode_cxx.h>
#include <jxl/thread_parallel_runner_cxx.h>
#endif
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <thread>

namespace origin {
bool ExportOptions::hasJxl() {
#ifdef ORIGIN_HAS_JXL
    return true;
#else
    return false;
#endif
}
bool ExportOptions::hasAvif() {
#ifdef ORIGIN_HAS_AVIF
    return avifCodecName(AVIF_CODEC_CHOICE_AUTO,AVIF_CODEC_FLAG_CAN_ENCODE)!=nullptr;
#else
    return false;
#endif
}
QSize ExportOptions::fittedSize(QSize source) const {
    const int longest=std::max(source.width(),source.height());
    if(format==FileFormat::Recipe || longEdge<=0 || longest<=longEdge)return source;
    auto fit=[&](int n){return std::max(1,int((qint64(n)*longEdge+longest/2)/longest));};
    return {fit(source.width()),fit(source.height())};
}
int ExportOptions::bits() const {
    if(format==FileFormat::Avif)return 10;
    if(format==FileFormat::Jxl)return jxlBits;
    if(format==FileFormat::Exr)return 32;
    if(format==FileFormat::Tiff)return tiffBits;
    return format==FileFormat::Jpeg || format==FileFormat::Png?8:16;
}
QString ExportOptions::suffix() const {
    switch(format) {
    case FileFormat::Exr:return ".exr";
    case FileFormat::SceneTiff:
    case FileFormat::Tiff:return ".tif";
    case FileFormat::Jpeg:return ".jpg";
    case FileFormat::Jxl:return ".jxl";
    case FileFormat::Avif:return ".avif";
    case FileFormat::Dng:return ".dng";
    case FileFormat::Png:return ".png";
    case FileFormat::Recipe:return ".json";
    }
    fail("Unknown export format.");
}
QString ExportOptions::filter() const {
    switch(format) {
    case FileFormat::Exr:return "Open EXR (*.exr)";
    case FileFormat::SceneTiff:
    case FileFormat::Tiff:return "TIFF (*.tif *.tiff)";
    case FileFormat::Jpeg:return "JPEG (*.jpg *.jpeg)";
    case FileFormat::Jxl:return "JPEG XL (*.jxl)";
    case FileFormat::Avif:return "AVIF (*.avif)";
    case FileFormat::Dng:return "Linear DNG (*.dng)";
    case FileFormat::Png:return "PNG (*.png)";
    case FileFormat::Recipe:return "Edit recipe (*.json)";
    }
    fail("Unknown export format.");
}
void validateDisplayTarget(int target) {
    if(target<0 || target>hdr::Target)fail("Unknown output color space.");
    if(!hdrOutputEnabled && target==hdr::Target)fail("HDR PQ output is only available on macOS with HDR enabled.");
}

void ExportOptions::validate(int target) const {
    if(longEdge!=0 && longEdge!=1920 && longEdge!=2560 && longEdge!=3840)
        fail("Choose Original, 1920, 2560 or 3840 px for the long edge.");
    validateDisplayTarget(target);
    if(target==hdr::Target && format!=FileFormat::Jxl && format!=FileFormat::Avif &&
       format!=FileFormat::Dng && format!=FileFormat::Recipe && !scene())
        fail("Use JPEG XL or AVIF for HDR PQ output.");
    if(format==FileFormat::Avif) {
        if(!hasAvif())fail("AVIF encoder is unavailable.");
        if(avifQuality<1 || avifQuality>100 || avifSpeed<0 || avifSpeed>10 || avifSampling<0 || avifSampling>1)
            fail("Invalid AVIF settings.");
    }
    if(format==FileFormat::Tiff && tiffBits!=8 && tiffBits!=16)fail("Invalid TIFF depth.");
    if(format==FileFormat::Jpeg && (quality<1 || quality>100 || subsampling<0 || subsampling>2))
        fail("Invalid JPEG settings.");
    if(format==FileFormat::Jxl) {
        if(jxlBits!=10 && jxlBits!=12 && jxlBits!=16)fail("Invalid JPEG XL depth.");
        if(!hasJxl())fail("JPEG XL encoder is unavailable.");
        if(effort<1 || effort>9 || !(distance>=.1 && distance<=10))fail("Invalid JPEG XL settings.");
    }
}

bool exportPathAvailable(const QString &path,const ExportOptions &options) {
    auto taken=[](const QString &name){QFileInfo f(name);return f.exists() || f.isSymLink();};
    return !taken(path) && !taken(path+".origin.json") &&
           (options.format==FileFormat::Dng || !taken(path+".edits.json"));
}

QString nextExportPath(const QString &folder,const QString &source,const ExportOptions &options,
                       QSet<QString> *reserved) {
    const QString base=QDir(folder).filePath(QFileInfo(source).completeBaseName()+"-origin");
    const auto suffix=options.suffix();
    for(int i=1;i<1000000;++i) {
        QString path=base+(i==1?QString():QString("-%1").arg(i))+suffix;
        // Batch destinations can alias on a case-insensitive or normalizing volume
        // before any worker has created a file.
        const auto key=path.normalized(QString::NormalizationForm_C).toCaseFolded();
        if(reserved && reserved->contains(key))continue;
        if(!exportPathAvailable(path,options))continue;
        if(reserved)reserved->insert(key);
        return path;
    }
    fail("Choose a different destination folder.");
}

namespace {
void write(QSaveFile &out,QByteArrayView bytes) {
    if(out.write(bytes.data(),bytes.size())!=bytes.size())fail(out.errorString());
}

void jpeg(QSaveFile &out,QSize size,const QByteArray &pixels,QByteArray icc,const ExportOptions &o) {
    std::unique_ptr<void,decltype(&tj3Destroy)> handle(tj3Init(TJINIT_COMPRESS),tj3Destroy);
    auto encoder=handle.get();
    auto check=[&](int error){
        if(error)fail("JPEG encoder — "+QString::fromUtf8(tj3GetErrorStr(encoder)));
    };
    check(!encoder);
    constexpr int sampling[]={TJSAMP_444,TJSAMP_422,TJSAMP_420};
    check(tj3Set(encoder,TJPARAM_QUALITY,o.quality));
    check(tj3Set(encoder,TJPARAM_SUBSAMP,sampling[o.subsampling]));
    check(tj3Set(encoder,TJPARAM_PROGRESSIVE,o.progressive));
    check(tj3SetICCProfile(encoder,reinterpret_cast<uchar *>(icc.data()),icc.size()));
    unsigned char *bytes=nullptr;
    size_t length=0;
    const int error=tj3Compress8(encoder,reinterpret_cast<const uchar *>(pixels.constData()),size.width(),0,
                                 size.height(),TJPF_RGB,&bytes,&length);
    std::unique_ptr<uchar,decltype(&tj3Free)> compressed(bytes,tj3Free);
    check(error);
    write(out,{reinterpret_cast<const char *>(bytes),qsizetype(length)});
}

#ifdef ORIGIN_HAS_AVIF
void avif(QSaveFile &out,QSize size,const QByteArray &pixels,int target,const ExportOptions &o) {
    using Image=std::unique_ptr<avifImage,decltype(&avifImageDestroy)>;
    using Encoder=std::unique_ptr<avifEncoder,decltype(&avifEncoderDestroy)>;
    auto check=[](avifResult status) {
        if(status!=AVIF_RESULT_OK)fail("AVIF encoder — "+QString::fromUtf8(avifResultToString(status)));
    };
    const bool pq=target==hdr::Target;
    const unsigned w=size.width(),h=size.height();
    Image image(avifImageCreate(w,h,10,o.avifSampling?AVIF_PIXEL_FORMAT_YUV420:AVIF_PIXEL_FORMAT_YUV444),avifImageDestroy);
    Encoder encoder(avifEncoderCreate(),avifEncoderDestroy);
    if(!image || !encoder)fail("Could not allocate the AVIF encoder.");
    image->colorPrimaries=pq?AVIF_COLOR_PRIMARIES_BT2020:target?AVIF_COLOR_PRIMARIES_SMPTE432:AVIF_COLOR_PRIMARIES_BT709;
    image->transferCharacteristics=pq?AVIF_TRANSFER_CHARACTERISTICS_PQ:AVIF_TRANSFER_CHARACTERISTICS_SRGB;
    image->matrixCoefficients=pq?AVIF_MATRIX_COEFFICIENTS_BT2020_NCL:AVIF_MATRIX_COEFFICIENTS_BT709;
    image->yuvRange=AVIF_RANGE_FULL;
    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb,image.get());
    rgb.format=AVIF_RGB_FORMAT_RGB;
    rgb.depth=10;
    rgb.rowBytes=w*6;
    // RGBToYUV accepts a const avifRGBImage. Its pixels member is mutable for decode.
    rgb.pixels=reinterpret_cast<uint8_t *>(const_cast<char *>(pixels.constData()));
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
    QByteArray native(pixels.size(),Qt::Uninitialized);
    qFromLittleEndian<quint16>(pixels.constData(),pixels.size()/2,native.data());
    rgb.pixels=reinterpret_cast<uint8_t *>(native.data());
#endif
    check(avifImageRGBToYUV(image.get(),&rgb));
    encoder->maxThreads=std::clamp(std::thread::hardware_concurrency(),1u,6u);
    encoder->speed=o.avifSpeed;
    encoder->quality=o.avifQuality;
    struct Bytes {
        avifRWData data=AVIF_DATA_EMPTY;
        ~Bytes(){avifRWDataFree(&data);}
    } bytes;
    // Fit larger photos in AVIF Advanced without resampling. Each grid cell
    // is a view on the same YUV planes. Only the final row/column can be short.
    if(quint64(w)*h>35651584 || w>16384 || h>8704) {
        constexpr unsigned step=4096;
        std::vector<Image> views;
        std::vector<const avifImage *> cells;
        for(unsigned y=0;y<h;y+=step)for(unsigned x=0;x<w;x+=step) {
            auto &cell=views.emplace_back(avifImageCreateEmpty(),avifImageDestroy);
            if(!cell)fail("Could not allocate an AVIF grid cell.");
            avifCropRect rect{x,y,std::min(step,w-x),std::min(step,h-y)};
            check(avifImageSetViewRect(cell.get(),image.get(),&rect));
            cells.push_back(cell.get());
        }
        check(avifEncoderAddImageGrid(encoder.get(),(w+step-1)/step,(h+step-1)/step,cells.data(),AVIF_ADD_IMAGE_FLAG_SINGLE));
        check(avifEncoderFinish(encoder.get(),&bytes.data));
    } else check(avifEncoderWrite(encoder.get(),image.get(),&bytes.data));
    write(out,{reinterpret_cast<const char *>(bytes.data.data),qsizetype(bytes.data.size)});
}
#endif

#ifdef ORIGIN_HAS_JXL
void jpegXL(QSaveFile &out,QSize size,const QByteArray &pixels,const QByteArray &icc,const ExportOptions &o,bool pq) {
    auto encoder=JxlEncoderMake(nullptr);
    auto runner=JxlThreadParallelRunnerMake(nullptr,std::clamp(std::thread::hardware_concurrency(),1u,8u));
    if(!encoder || !runner)fail("Could not allocate the JPEG XL encoder.");
    auto check=[&](JxlEncoderStatus status){
        if(status!=JXL_ENC_SUCCESS)fail(QString("JPEG XL encoder error %1.").arg(int(JxlEncoderGetError(encoder.get()))));
    };
    check(JxlEncoderSetParallelRunner(encoder.get(),JxlThreadParallelRunner,runner.get()));
    JxlBasicInfo info;
    JxlEncoderInitBasicInfo(&info);
    info.xsize=size.width();info.ysize=size.height();info.bits_per_sample=o.jxlBits;
    info.num_color_channels=3;
    info.uses_original_profile=o.lossless?JXL_TRUE:JXL_FALSE;
    check(JxlEncoderSetBasicInfo(encoder.get(),&info));
    if(pq) {
        JxlColorEncoding color;
        JxlColorEncodingSetToSRGB(&color,JXL_FALSE);
        color.white_point=JXL_WHITE_POINT_D65;
        color.primaries=JXL_PRIMARIES_2100;
        color.transfer_function=JXL_TRANSFER_FUNCTION_PQ;
        check(JxlEncoderSetColorEncoding(encoder.get(),&color));
    } else check(JxlEncoderSetICCProfile(encoder.get(),reinterpret_cast<const uint8_t *>(icc.constData()),icc.size()));
    auto *frame=JxlEncoderFrameSettingsCreate(encoder.get(),nullptr);
    if(!frame)fail("Could not create a JPEG XL frame.");
    check(JxlEncoderFrameSettingsSetOption(frame,JXL_ENC_FRAME_SETTING_EFFORT,o.effort));
    if(o.lossless)check(JxlEncoderSetFrameLossless(frame,JXL_TRUE));
    else check(JxlEncoderSetFrameDistance(frame,float(o.distance)));
    const JxlPixelFormat fmt{3,JXL_TYPE_UINT16,JXL_LITTLE_ENDIAN,0};
    // The renderers quantize once into the low bits of each 16-bit word.
    const JxlBitDepth depth{JXL_BIT_DEPTH_FROM_CODESTREAM,0,0};
    check(JxlEncoderSetFrameBitDepth(frame,&depth));
    check(JxlEncoderAddImageFrame(frame,&fmt,pixels.constData(),pixels.size()));
    JxlEncoderCloseInput(encoder.get());
    QByteArray buffer(256*1024,Qt::Uninitialized);
    for(;;) {
        auto *p=reinterpret_cast<uint8_t *>(buffer.data());
        size_t left=buffer.size();
        auto status=JxlEncoderProcessOutput(encoder.get(),&p,&left);
        write(out,QByteArrayView(buffer).first(buffer.size()-qsizetype(left)));
        if(status!=JXL_ENC_NEED_MORE_OUTPUT){check(status);break;}
    }
}
#endif

// Classic little-endian TIFF. The same directory writer emits RGB strips
// and the DNG thumbnail with its full-resolution LinearRaw subdirectory.
template<class T> QByteArray words(std::initializer_list<T> values) {
    QByteArray bytes(sizeof(T)*values.size(),Qt::Uninitialized);
    auto *p=bytes.data();
    for(T n:values){qToLittleEndian<T>(n,p);p+=sizeof(T);}
    return bytes;
}
struct Directory {
    struct Tag {quint16 type;quint32 count;QByteArray value;};
    QMap<int,Tag> tags;
    void shorts(int id,std::initializer_list<quint16> v){tags[id]={3,quint32(v.size()),words(v)};}
    void longs(int id,std::initializer_list<quint32> v){tags[id]={4,quint32(v.size()),words(v)};}
    void fractions(int id,std::initializer_list<quint32> v,bool sign=false) {
        tags[id]={quint16(sign?10:5),quint32(v.size()/2),words(v)};
    }
    void text(int id,QByteArray value){value.append('\0');tags[id]={2,quint32(value.size()),value};}
    Directory(QSize size,quint16 bits,quint32 bytes,quint16 photo=2,quint16 compression=1) {
        longs(256,{quint32(size.width())});longs(257,{quint32(size.height())});
        shorts(258,{bits,bits,bits});shorts(259,{compression});shorts(262,{photo});
        longs(273,{0});shorts(274,{1});shorts(277,{3});longs(278,{quint32(size.height())});
        longs(279,{bytes});shorts(284,{1});
    }
    QByteArray serialize(quint32 start) const {
        QByteArray bytes=words<quint16>({quint16(tags.size())});
        const quint32 base=start+2+tags.size()*12+4;
        QByteArray extra;
        for(auto it=tags.cbegin();it!=tags.cend();++it) {
            bytes+=words<quint16>({quint16(it.key()),it->type});
            bytes+=words<quint32>({it->count});
            if(it->value.size()<=4)bytes+=it->value.leftJustified(4,'\0');
            else {
                bytes+=words<quint32>({quint32(base+extra.size())});
                extra+=it->value;
                if(extra.size()%2)extra+='\0';
            }
        }
        bytes+=words<quint32>({0});
        bytes+=extra;
        while(bytes.size()%4)bytes+='\0';
        return bytes;
    }
};
const QByteArray tiffStart("II\x2a\0\x08\0\0\0",8);

void tiff(QSaveFile &out,QSize size,const QByteArray &pixels,const QByteArray &icc,const ExportOptions &o) {
    QByteArray data=pixels;
    if(o.zip) {
        uLongf count=compressBound(pixels.size());
        QByteArray zipped(count,Qt::Uninitialized);
        if(compress2(reinterpret_cast<Bytef *>(zipped.data()),&count,
                     reinterpret_cast<const Bytef *>(pixels.constData()),pixels.size(),Z_DEFAULT_COMPRESSION)!=Z_OK)
            fail("TIFF ZIP compression failed.");
        zipped.resize(count);data=std::move(zipped);
    }
    if(quint64(data.size())+icc.size()+1024>UINT32_MAX)fail("Image exceeds classic TIFF limits.");
    Directory dir(size,o.bits(),data.size(),2,o.zip?8:1);
    if(o.acesCct()) {
        // Scene codes have no display ICC. Write the ACES white and AP1 xy primaries.
        dir.text(270,"ACES AP1 / ACEScct, scene-referred, full range, 16-bit RGB");
        dir.fractions(318,{32168,100000,33767,100000});
        dir.fractions(319,{713,1000,293,1000,165,1000,830,1000,128,1000,44,1000});
    } else dir.tags[34675]={7,quint32(icc.size()),icc};
    dir.longs(273,{quint32(8+dir.serialize(8).size())});
    write(out,tiffStart);write(out,dir.serialize(8));write(out,data);
}
} // namespace

// Single-part OpenEXR scanlines. ZIP stores 16 rows at a time. Keep the
// camera's signed float samples, including negatives and scene highlights.
void encodeExr(const QString &file,QSize size,std::span<const ScenePixel> linear) {
    const int w=size.width(),h=size.height();
    if(size.isEmpty() || linear.size()!=size_t(w)*h || w>INT32_MAX/(16*12))
        fail("Invalid Open EXR image dimensions.");
    QSaveFile out(file);
    if(!out.open(QIODevice::WriteOnly))fail(out.errorString());
    auto floats=[](std::initializer_list<float> values) {
        QByteArray data;
        for(float v:values)data+=words<quint32>({std::bit_cast<quint32>(v)});
        return data;
    };
    QByteArray header=words<quint32>({20000630,2});
    auto attribute=[&](const char *key,const char *type,const QByteArray &value) {
        header.append(key).append('\0').append(type).append('\0');
        header+=words<quint32>({quint32(value.size())});
        header+=value;
    };
    QByteArray channels;
    for(char c:QByteArray("BGR")) {
        channels.append(c).append('\0');
        channels+=words<quint32>({2,0,1,1}); // FLOAT, reserved, full sampling
    }
    attribute("channels","chlist",channels.append('\0'));
    attribute("compression","compression",QByteArray(1,3));
    auto bounds=words<quint32>({0,0,quint32(w-1),quint32(h-1)});
    attribute("dataWindow","box2i",bounds);
    attribute("displayWindow","box2i",bounds);
    attribute("lineOrder","lineOrder",QByteArray(1,0));
    attribute("pixelAspectRatio","float",floats({1}));
    attribute("screenWindowCenter","v2f",floats({0,0}));
    attribute("screenWindowWidth","float",floats({1}));
    attribute("chromaticities","chromaticities",floats({.713f,.293f,.165f,.830f,.128f,.044f,.32168f,.33767f}));
    attribute("colorSpace","string","ACEScg");
    write(out,header.append('\0'));
    QByteArray offsets(((qint64(h)+15)/16)*8,0);
    write(out,offsets);
    QByteArray raw,predicted,zipped;
    for(int y=0;y<h;) {
        const int rows=std::min(h-y,16),bytes=rows*w*12;
        raw.resize(bytes);
        auto *p=raw.data();
        for(int j=0;j<rows;++j) {
            const auto *row=linear.data()+size_t(y+j)*w;
            for(auto channel:{&ScenePixel::b,&ScenePixel::g,&ScenePixel::r})
                for(int i=0;i<w;++i,p+=4)
                    qToLittleEndian<quint32>(std::bit_cast<quint32>(row[i].*channel),p);
        }
        // EXR ZIP shuffles even bytes before odd bytes, then differences
        // successive bytes with a bias of 128 before zlib compression.
        predicted.resize(bytes);
        auto *data=reinterpret_cast<Bytef *>(predicted.data());
        const auto *src=raw.constData();
        for(int i=0;i<bytes/2;++i) {
            data[i]=Bytef(src[2*i]);
            data[bytes/2+i]=Bytef(src[2*i+1]);
        }
        for(int i=bytes-1;i>0;--i)data[i]=Bytef(data[i]-data[i-1]+128);
        uLongf n=compressBound(bytes);
        zipped.resize(n);
        if(compress2(reinterpret_cast<Bytef *>(zipped.data()),&n,data,bytes,Z_DEFAULT_COMPRESSION)!=Z_OK)
            fail("Open EXR ZIP compression failed.");
        // Store the original block verbatim when ZIP cannot make it smaller.
        const QByteArrayView payload=n<uLong(bytes)?QByteArrayView(zipped).first(n):QByteArrayView(raw);
        qToLittleEndian<quint64>(out.pos(),offsets.data()+8*(y/16));
        write(out,words<quint32>({quint32(y),quint32(payload.size())}));
        write(out,payload);
        y+=rows;
    }
    if(!out.seek(header.size()))fail(out.errorString());
    write(out,offsets);
    if(!out.commit())fail(out.errorString());
}

void encodeRGB(const QString &file,const ExportOptions &options,QSize size,int target,
               const QByteArray &pixels,QJsonObject &record) {
    options.validate(target);
    QSaveFile out(file);
    if(!out.open(QIODevice::WriteOnly))fail(out.errorString());
    const bool pq=target==hdr::Target;
    const auto space=options.acesCct() || pq?QColorSpace():targetSpace(target);
    const auto icc=space.iccProfile();
    if(!options.acesCct() && !pq && icc.isEmpty())fail("Missing RGB profile.");
    if(pixels.size()!=qsizetype(size.width())*size.height()*3*options.channelBytes())fail("Incomplete RGB image.");
    switch(options.format) {
    case FileFormat::SceneTiff:
    case FileFormat::Tiff:
        record["compression"]=options.zip?"ZIP":"None";
        tiff(out,size,pixels,icc,options);break;
    case FileFormat::Jpeg:
        record["quality"]=options.quality;
        record["subsampling"]=QStringList{"4:4:4","4:2:2","4:2:0"}[options.subsampling];
        record["progressive"]=options.progressive;
        jpeg(out,size,pixels,icc,options);break;
#ifdef ORIGIN_HAS_JXL
    case FileFormat::Jxl:
        record["lossless"]=options.lossless;record["effort"]=options.effort;
        if(!options.lossless)record["distance"]=options.distance;
        jpegXL(out,size,pixels,icc,options,pq);break;
#endif
#ifdef ORIGIN_HAS_AVIF
    case FileFormat::Avif:
        record["quality"]=options.avifQuality;record["speed"]=options.avifSpeed;
        record["subsampling"]=options.avifSampling?"4:2:0":"4:4:4";
        avif(out,size,pixels,target,options);break;
#endif
    case FileFormat::Png: {
        QImage rgb(reinterpret_cast<const uchar *>(pixels.constData()),size.width(),size.height(),
                   size.width()*3,QImage::Format_RGB888);
        rgb.setColorSpace(space);
        if(!rgb.save(&out,"PNG"))fail("Could not write the PNG.");
        break;
    }
    default:fail("Unsupported RGB format.");
    }
    if(!out.commit())fail(out.errorString());
}

QSize dngThumbSize(QSize size) {
    return size.scaled(QSize(256,256).boundedTo(size),Qt::KeepAspectRatio).expandedTo({1,1});
}

DngScale DngScale::fromRange(double low,double high) {
    // Fit negative noise below BlackLevel and highlights above unity into
    // integer LinearRaw. A single scale for XYZ preserves chromaticities.
    const int ev=int(std::ceil(std::log2(high)));
    const double ceiling=std::exp2(ev);
    const int zero=int(std::ceil(-low*65535/(ceiling-low)));
    if(zero>=65535 || ev>30)fail("XYZ range exceeds 16-bit DNG capacity.");
    const double step=(65535-zero)/ceiling;
    return {ev,zero,step};
}

void encodeDng(const QString &file,QSize size,std::span<const ScenePixel> xyz,QJsonObject &record,
               const PackedDng *packed) {
    const quint32 w=size.width(),h=size.height();
    const size_t n=size_t(w)*h;
    const auto thumbSize=dngThumbSize(size);
    if(size.isEmpty() || n>(UINT32_MAX-1024*1024)/6 ||
       (packed?(packed->pixels.size()!=qsizetype(n*6) ||
                packed->thumbnail.size()!=size_t(thumbSize.width()*thumbSize.height())):xyz.size()!=n))
        fail("Invalid DNG dimensions.");
    DngScale scale{};
    if(packed)scale=packed->scale;
    else {
        double low=0,high=1;
        for(const auto &p:xyz) {
            if(!std::isfinite(p.r) || !std::isfinite(p.g) || !std::isfinite(p.b))fail("Invalid DNG sample.");
            low=std::min(low,double(std::min({p.r,p.g,p.b})));
            high=std::max(high,double(std::max({p.r,p.g,p.b})));
        }
        scale=DngScale::fromRange(low,high);
    }
    const auto [ev,zero,step]=scale;
    record["blackLevel"]=zero;
    record["baselineExposure"]=ev;
    record["whiteLevel"]=65535;

    // A separate sRGB thumbnail remains readable in basic TIFF browsers.
    const int tw=thumbSize.width(),th=thumbSize.height();
    QByteArray thumb(tw*th*3,Qt::Uninitialized);
    constexpr Matrix srgb{{3.1338561,-1.6168667,-.4906146},{-.9787684,1.9161415,.0334540},
                          {.0719453,-.2289914,1.4052427}};
    for(int y=0;y<th;++y)for(int x=0;x<tw;++x) {
        const auto &sample=packed?packed->thumbnail[y*tw+x]:xyz[(size_t(y)*h/th)*w+size_t(x)*w/tw];
        Vec rgb=srgb*sample.rgb();
        for(int c=0;c<3;++c) {
            const double v=std::clamp(rgb[c],0.,1.);
            thumb[3*(y*tw+x)+c]=char(qRound(255*(v<=.0031308?12.92*v:1.055*std::pow(v,1./2.4)-.055)));
        }
    }
    Directory main(thumbSize,8,thumb.size());
    main.longs(254,{1});main.longs(330,{0});
    main.text(271,"Origin");main.text(272,"XYZ D50");main.text(305,"Origin 2");
    main.tags[50706]={1,4,QByteArray("\1\4\0\0",4)};
    main.tags[50707]={1,4,QByteArray("\1\1\0\0",4)};
    main.text(50708,"Origin XYZ D50");
    main.shorts(50778,{23}); // calibration illuminant D50
    main.fractions(50721,{1,1,0,1,0,1, 0,1,1,1,0,1, 0,1,0,1,1,1},true);
    main.fractions(50728,{96422,100000,1,1,82521,100000});
    main.fractions(50730,{quint32(ev),1},true);
    main.longs(51089,{w,h});
    main.longs(51110,{1}); // No automatic black subtraction
    Directory raw(size,16,quint32(n*6),34892);
    raw.longs(254,{0});raw.shorts(50713,{1,1});
    const auto black=quint16(zero);
    raw.shorts(50714,{black,black,black});raw.longs(50717,{65535,65535,65535});
    raw.fractions(50718,{1,1,1,1});raw.longs(50719,{0,0});raw.longs(50720,{w,h});
    raw.longs(50829,{0,0,h,w});
    const quint32 sub=8+main.serialize(8).size();
    const quint32 image=sub+raw.serialize(sub).size();
    main.longs(330,{sub});main.longs(273,{image});
    while(thumb.size()%4)thumb+='\0';
    raw.longs(273,{quint32(image+thumb.size())});
    QSaveFile out(file);
    if(!out.open(QIODevice::WriteOnly))fail(out.errorString());
    write(out,tiffStart);write(out,main.serialize(8));write(out,raw.serialize(sub));write(out,thumb);
    if(packed)write(out,packed->pixels);
    else {
        constexpr int batch=65536;
        QByteArray block(batch*6,Qt::Uninitialized);
        for(size_t top=0;top<xyz.size();top+=batch) {
            const int count=int(std::min<size_t>(batch,xyz.size()-top));
            auto *dst=block.data();
            for(int j=0;j<count;++j) {
                const Vec value=xyz[top+j].rgb();
                for(int c=0;c<3;++c)
                    qToLittleEndian<quint16>(std::clamp(qRound(zero+step*value[c]),0,65535),dst+6*j+2*c);
            }
            write(out,QByteArrayView(block).first(count*6));
        }
    }
    if(!out.commit())fail(out.errorString());
}
} // namespace origin
