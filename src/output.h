#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QSize>
#include <QSet>
#include <span>

namespace origin {
// Only the macOS display and export paths are validated for HDR.
#if defined(Q_OS_MACOS) && defined(ORIGIN_HDR_OUTPUT)
inline constexpr bool hdrOutputEnabled=true;
#else
inline constexpr bool hdrOutputEnabled=false;
#endif
void validateDisplayTarget(int target);

struct ScenePixel;
enum class FileFormat { Tiff, Jpeg, Jxl, Dng, Png, Recipe, Avif, SceneTiff, Exr };

struct ExportOptions {
    FileFormat format=FileFormat::Tiff;
    bool gpu=true;
    static constexpr int fitEdges[]{1920,2560,3840};
    int longEdge=0; // zero keeps the original dimensions
    QSize fittedSize(QSize source) const;
    int tiffBits=16;
    bool withCorrections=false; // scene exports default to camera conversion alone
    bool zip=true;
    int quality=95,subsampling=0; // 444, 422, 420
    bool progressive=false;
    bool lossless=true;
    int effort=7;
    int jxlBits=16;
    int avifQuality=92,avifSpeed=7,avifSampling=0;
    double distance=1.;
    static bool hasJxl();
    static bool hasAvif();
    bool acesCct() const {return format==FileFormat::SceneTiff;}
    bool scene() const {return acesCct() || format==FileFormat::Exr;}
    // Shared shader convention: display, AP1/ACEScct, AP1/linear.
    int sceneEncoding() const {return acesCct()?1:format==FileFormat::Exr?2:0;}
    int bits() const;
    int channelBytes() const {return bits()==32?4:bits()>8?2:1;}
    QString suffix() const;
    QString filter() const;
    void validate(int target=0) const;
};

bool exportPathAvailable(const QString &path,const ExportOptions &options);
QString nextExportPath(const QString &folder,const QString &source,const ExportOptions &options,
                       QSet<QString> *reserved=nullptr);
void encodeExr(const QString &file,QSize size,std::span<const ScenePixel> linear);
void encodeRGB(const QString &file,const ExportOptions &options,QSize size,int target,
               const QByteArray &pixels,QJsonObject &record);
struct PackedDng;
void encodeDng(const QString &file,QSize size,std::span<const ScenePixel> xyz,QJsonObject &record,
               const PackedDng *packed=nullptr);
}
