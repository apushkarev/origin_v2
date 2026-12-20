#pragma once

#include <QImage>
#include <QJsonObject>
#include <QMap>
#include <QVector3D>
#include <array>
#include <optional>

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
    QString track;
};

using Curve = QList<QPointF>;
struct Edit {
    QMap<QString, double> values;
    QString camera = "Nikon Z f", lamp = "Sun-50", wb = "As shot", recovery = "Off";
    std::optional<std::array<double,3>> sampled;
    bool matrixOnly() const {return lamp=="Embedded DNG" || lamp=="LibRaw matrix";}
    bool setNeutral(double r,double g,double b);
    bool locked = false, cat = true;
    std::array<std::array<Curve, 4>, 2> curves;
    bool operator==(const Edit &) const = default;
    QJsonObject json() const;
};

struct Catalog {
    Catalog();
    QStringList families, cameras;
    QMap<QString, Light> lights;
    QMap<QString, QStringList> groups, sections;
    QMap<QString, SliderSpec> sliders;
    QJsonObject help, color;
    Edit defaults;
    Light light(const Edit &edit) const;
};

QByteArray resource(const QString &name);
QJsonDocument jsonResource(const QString &name);
double evaluate(const Curve &curve, double x);
QColorSpace targetSpace(int target);

struct Sample {
    float x;
    std::array<float, 4> scene, display; // R, G, B and luminance in scope coordinates
};
struct Frame {
    QImage pixels;   // target-encoded export, no overlays
    QImage screen;   // sRGB for QWidget
    QVector<Sample> samples;
    int sampleColumns=0;
    QImage sensorMask;
    double extensionFraction=0;
    QString error;
};
Frame render(const QImage &source, const Catalog &catalog, const Edit &edit, int target, bool original = false);
QImage clippingOverlay(const Frame &frame);
bool pickNeutral(const QImage &image,QPoint position,Edit &edit);

} // namespace origin
