#pragma once

#include <QJsonObject>
#include <QRectF>
#include <QTransform>
#include <optional>

namespace origin {

enum class GeometryTool { None, Crop, Perspective };

struct Guide {
    QPointF a,b; // Normalized upright source, before correction
    bool vertical=false;
    bool level=!vertical; // A horizon can correct on its own, even after a quarter turn.
    bool operator==(const Guide &) const = default;
};

// Inverse homography in pixels, relative to the centre of the upright image.
// Using the same origin for every strip and tile avoids seams at their edges.
struct GeometryMap {
    QSize source; // After the user's rotation, before correction and crop
    QRect frame;
    double ax=1,ay=0,p=0,bx=0,by=1,q=0,scale=1;
    bool valid=true;
    int turns=0;
    // Map a pixel back to the camera-upright image before sensor sampling.
    QPoint unrotate(int x,int y) const {
        switch(turns) {
        case 1:return {y,source.width()-1-x};
        case 2:return {source.width()-1-x,source.height()-1-y};
        case 3:return {source.height()-1-y,x};
        default:return {x,y};
        }
    }
    bool warped() const {return scale!=1 || p!=0 || q!=0 || ay!=0 || bx!=0;}
    bool operator==(const GeometryMap &) const = default;
    QTransform toSource() const;
    // Normalized upright source to the corrected canvas before cropping.
    QTransform correction() const;
    QPoint sourcePixel(QPoint pixel,QSize raster) const;
};

struct Geometry {
    QRectF crop{0,0,1,1}; // Normalized frame after perspective correction
    QString aspect="free";
    QList<Guide> guides;
    int turns=0; // Clockwise quarter turns relative to the camera orientation
    QSize orientedSize(QSize size) const {return turns%2?size.transposed():size;}
    void rotateClockwise(QSize size);
    bool operator==(const Geometry &) const = default;
    static const QStringList &aspects();
    double aspectRatio() const;
    void setAspect(const QString &name,QSize size);
    QRect pixels(QSize size) const;
    void alignCrop(QSize size);
    int count(bool vertical) const;
    bool active(bool vertical) const;
    GeometryMap map(QSize size) const;
    QJsonObject json() const;
    static std::optional<Geometry> read(const QJsonValue &value);
};

} // namespace origin
