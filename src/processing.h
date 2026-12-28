#pragma once

#include "geometry.h"
#include "localtone.h"
#include "autocurve.h"
#include <QImage>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QVector3D>
#include <array>
#include <optional>
#include <span>
#include <mutex>

namespace origin {

struct Light {
    QString id, group;
    double cct = 0, duv = 0;
    QVector3D xyz;
    std::array<QColor, 2> swatch;
    QVector<float> spectrum;
};

struct SliderSpec {
    QString name;
    double low, high, step, reset;
    QString track,unit;
};

using Curve = QList<QPointF>;
// These IDs also name the persisted switches. "catOn" predates section bypass.
inline const QStringList gradingSections{"cat","tone","localTone","saturation","equalizer","curves","autoCurve"};
struct FilmSettings {
    bool enabled=false;
    QString stock="kg200_2016", paper="kodak_portra_endura";
    int mode=0; // OFX tone mode. 0 profile, 1 absolute, 2 normalized.
    std::array<Curve,4> before;
    bool normalizedTone() const;
    bool operator==(const FilmSettings &) const = default;
};
inline const QStringList filmSections{"preCat","preCurve","printCurve","lookPreset","trims"};
inline const QStringList switchableSections=gradingSections+filmSections+QStringList{"publish"};
// Stable names in edit sidecars, in output selector order.
inline const QStringList outputSpaces{"sRGB","Display P3","HDR PQ"};
struct Edit {
    int outputSpace=0; // Saved intent, including HDR grades opened on another platform.
    int displayTarget() const;
    Geometry geometry;
    FilmSettings film;
    QMap<QString, double> values;
    QString camera = "Nikon Z f", lamp = "Sun-50", wb = "As shot", recovery = "Guided";
    std::optional<std::array<double,3>> sampled;
    bool matrixOnly() const {return lamp=="Embedded DNG" || lamp=="LibRaw matrix";}
    bool setNeutral(double r,double g,double b);
    AutoCurve autoCurve = AutoCurve::Off;
    ToneFilter toneFilter = ToneFilter::Guarded;
    bool locked = false;
    QSet<QString> bypassed;
    std::array<std::array<Curve, 4>, 2> curves;
    bool operator==(const Edit &) const = default;
    QJsonObject json() const;
};

struct Catalog {
    Catalog();
    QStringList families, cameras;
    QStringList stocks,stockNames,papers,paperNames;
    QMap<QString, Light> lights;
    QMap<QString, QStringList> groups, sections;
    QMap<QString, SliderSpec> sliders;
    QJsonObject help, color;
    Edit defaults;
    Light light(const Edit &edit) const;
    void resetGrade(Edit &edit,const QString &section) const;
    Edit effective(const Edit &stored) const;
};

QByteArray resource(const QString &name);
const QJsonObject &filmManifest();
QJsonDocument jsonResource(const QString &name);
std::array<double,2> curveSlopes(const Curve &curve,int interval);
double evaluate(const Curve &curve, double x);
QColorSpace targetSpace(int target);
QColorSpace canvasSpace();
QImage forCanvas(QImage image);

struct Sample {
    float x;
    std::array<float, 4> scene, display; // R, G, B and luminance in scope coordinates
};
struct MetalInput;
using ScopeBins=std::array<std::array<int,256>,8>;
struct ScopeStorage {
#ifdef ORIGIN_D3D12
    std::shared_ptr<struct DirectImage> direct;
#endif
    std::shared_ptr<MetalInput> buffer;
    std::span<const Sample> values;
    std::once_flag once;
    ScopeBins bins{};
    bool ready=false;
};
struct Viewport {
    QSize raster;  // scaled whole image, in device pixels, capped at native size
    QRect area;    // visible portion and a narrow pan margin in raster coordinates
    bool operator==(const Viewport &) const = default;
};
enum class SkinView { Off, Display, Scene };
struct Rendered {
    bool direct3d=false,direct3dCamera=false,direct3dSensor=false,direct3dSpatial=false,direct3dFilm=false;
    bool gpuCamera() const {return metalCamera || direct3dCamera;}
    bool gpuPreview() const {return metal || direct3d;}
    bool metal=false,metalCamera=false,metalSpatial=false,metalSensor=false,metalFilm=false;
    QImage edr; // HDR only. Linear P3 half floats, 1.0 = 203 nits. The raster copy is an SDR proof.
    QImage skin; // optional inspection overlay, separate from output and thumbnails
    QImage pixels,screen,sensorMask; // output codes, color-managed window pixels, clipping
};
struct Frame : Rendered {
    SkinView monitor=SkinView::Off;
    bool metalAuto=false,direct3dAuto=false;
    Rendered detail;
    Viewport viewport;
    int newPixels=0;
    AutoLevels levels;
    QVector<Sample> samples,preFilm;
    std::shared_ptr<ScopeStorage> scope;
    std::span<const Sample> scopeValues() const {
        if(scope && !scope->values.empty())return scope->values;
        return {samples.constData(),size_t(samples.size())};
    }
    int sampleColumns=0;
    double extensionFraction=0;
    QString error;
};
Frame render(const QImage &source, const Catalog &catalog, const Edit &edit, int target, bool original = false,SkinView monitor=SkinView::Off);
QImage clippingOverlay(const Rendered &frame);
bool pickNeutral(const QImage &image,QPoint position,Edit &edit);

} // namespace origin
