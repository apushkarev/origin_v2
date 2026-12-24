#pragma once
#include <QImage>
#include <memory>

class QWidget;
namespace origin {
class EdrSurface {
public:
    virtual ~EdrSurface()=default;
    virtual float headroom() const=0;
    virtual bool draw(const QImage &fit,const QImage &detail,QRectF bounds,QRectF tile,bool grid)=0;
    static std::unique_ptr<EdrSurface> create(QWidget *owner);
};
}
