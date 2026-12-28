#include "geometry.h"
#include <QJsonArray>
#include <algorithm>
#include <cmath>

namespace origin {

const QStringList &Geometry::aspects() {
    static const QStringList ratios{"free","1:1","3:2","4:3","8:5","16:9","64:25","2:3","3:4","5:8","9:16","25:64"};
    return ratios;
}

double Geometry::aspectRatio() const {
    if(aspect=="free")return 0;
    return aspect.section(':',0,0).toDouble()/aspect.section(':',1,1).toDouble();
}

void Geometry::rotateClockwise(QSize size) {
    // Work from the actual crop edges so an odd-sized frame never shifts by
    // a pixel when its far edge becomes its near edge.
    alignCrop(size);
    crop={1-crop.bottom(),crop.left(),crop.height(),crop.width()};
    if(aspect!="free")aspect=aspect.section(':',1,1)+":"+aspect.section(':',0,0);
    for(auto &line:guides) {
        line.a={1-line.a.y(),line.a.x()};
        line.b={1-line.b.y(),line.b.x()};
        line.vertical=!line.vertical;
    }
    turns=(turns+1)%4;
    alignCrop(size);
}

void Geometry::setAspect(const QString &name,QSize original) {
    const auto size=orientedSize(original);
    const bool fitted=aspect=="free"?crop==QRectF(0,0,1,1):
        (crop.width()*size.width()+aspect.section(':',0,0).toInt()>size.width() ||
         crop.height()*size.height()+aspect.section(':',1,1).toInt()>size.height());
    aspect=name;
    if(aspect=="free" || size.isEmpty())return;
    const auto centre=crop.center();
    const double ratio=aspectRatio()*size.height()/size.width();
    // Preserve the longer dimension when switching presets, up to the image bounds.
    const double longest=std::max(crop.width()*size.width(),crop.height()*size.height());
    const double w=std::min({1.,ratio,fitted?1.:longest/size.width()*std::min(1.,aspectRatio())});
    const double h=std::min(1.,w/ratio);
    crop={std::clamp(centre.x()-w/2,0.,1.-w),std::clamp(centre.y()-h/2,0.,1.-h),w,h};
    alignCrop(original);
}

// Use the exported pixel edges for the handles, including wide ratios such
// as 64:25 where rounding the number of exact units can move a visible edge.
void Geometry::alignCrop(QSize size) {
    if(size.isEmpty())return;
    const auto box=pixels(size);
    size=orientedSize(size);
    const double w=size.width(),h=size.height();
    crop={box.x()/w,box.y()/h,box.width()/w,box.height()/h};
}

QRect Geometry::pixels(QSize size) const {
    size=orientedSize(size);
    if(size.isEmpty())return {};
    int w=std::clamp(qRound(crop.width()*size.width()),1,size.width());
    int h=std::clamp(qRound(crop.height()*size.height()),1,size.height());
    if(aspect!="free") {
        const int a=aspect.section(':',0,0).toInt(),b=aspect.section(':',1,1).toInt();
        const int maximum=std::min(size.width()/a,size.height()/b);
        if(maximum>0) {
            const int units=std::clamp(qRound(std::min(double(w)/a,double(h)/b)),1,maximum);
            w=units*a;h=units*b;
        }
    }
    return {std::clamp(qRound(crop.center().x()*size.width()-w*.5),0,size.width()-w),
            std::clamp(qRound(crop.center().y()*size.height()-h*.5),0,size.height()-h),w,h};
}

int Geometry::count(bool vertical) const {
    return int(std::count_if(guides.begin(),guides.end(),[=](const Guide &g){return g.vertical==vertical;}));
}

bool Geometry::active(bool vertical) const {
    if(count(vertical)==2)return true;
    return std::any_of(guides.cbegin(),guides.cend(),[=](const Guide &g){return g.vertical==vertical && g.level;});
}

namespace {
struct Triple {double x,y,z;};
Triple cross(Triple a,Triple b) {
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
}

GeometryMap Geometry::map(QSize size) const {
    GeometryMap result{orientedSize(size),pixels(size)};
    result.turns=turns;
    size=result.source;
    if(size.isEmpty() || guides.isEmpty())return result;
    const double w=size.width()*.5,h=size.height()*.5;
    const double radius=std::max(w,h);
    auto point=[&](QPointF a)->Triple {return {(2*a.x()-1)*w/radius,(2*a.y()-1)*h/radius,1};};
    // Each desired axis maps to its pencil of source lines. Their intersection
    // can be at infinity (parallel guides), so keep homogeneous coordinates.
    auto axis=[&](bool vertical,Triple &direction) {
        Triple lines[2];
        int n=0;
        for(const auto &g:guides)if(g.vertical==vertical && n<2) {
            auto line=cross(point(g.a),point(g.b));
            const auto length=std::hypot(line.x,line.y);
            if(length<1e-9)return false;
            lines[n++]={line.x/length,line.y/length,line.z/length};
        }
        direction=n==2?cross(lines[0],lines[1]):Triple{lines[0].y,-lines[0].x,0};
        auto [x,y,z]=direction;
        const double length=std::hypot(x,y);
        if(length<1e-7 || (std::abs(x)<=w/radius*std::abs(z) && std::abs(y)<=h/radius*std::abs(z)))return false;
        const double s=std::copysign(1./length,vertical?y:x);
        direction={std::abs(x*s)<1e-12?0:x*s,std::abs(y*s)<1e-12?0:y*s,
                   std::abs(z*s)<1e-12?0:z*s/radius};
        return true;
    };
    Triple a{1,0,0},b{0,1,0};
    const bool vertical=active(true),horizontal=active(false);
    if(!vertical && !horizontal)return result;
    if((vertical && !axis(true,b)) || (horizontal && !axis(false,a))) {
        result.valid=false;
        return result;
    }
    if(!vertical)b={-a.y,a.x,0};
    if(!horizontal)a={b.y,-b.x,0};
    if(a.x*b.y-a.y*b.x<.15) {
        result.valid=false;
        return result;
    }
    result.ax=a.x;result.ay=a.y;result.p=a.z;
    result.bx=b.x;result.by=b.y;result.q=b.z;
    // Smallest uniform zoom that keeps all four corrected corners inside
    // the source. The denominator is then positive over the entire frame.
    for(double x:{-w,w})for(double y:{-h,h}) {
        const double edge=std::max(std::abs(a.x*x+b.x*y)/w,std::abs(a.y*x+b.y*y)/h);
        result.scale=std::max(result.scale,edge-a.z*x-b.z*y);
    }
    return result;
}

QTransform GeometryMap::toSource() const {
    const double w=source.width()*.5,h=source.height()*.5;
    return QTransform::fromTranslate(frame.x()-w,frame.y()-h)*
           QTransform(ax,ay,p,bx,by,q,0,0,scale)*QTransform::fromTranslate(w,h);
}

QTransform GeometryMap::correction() const {
    if(!warped() || source.isEmpty())return {};
    const double w=source.width(),h=source.height();
    return QTransform::fromScale(w,h)*toSource().inverted()*
           QTransform::fromTranslate(frame.x(),frame.y())*QTransform::fromScale(1/w,1/h);
}

QPoint GeometryMap::sourcePixel(QPoint pixel,QSize raster) const {
    if(raster.isEmpty() || source.isEmpty())return {};
    auto at=toSource().map(QPointF((pixel.x()+.5)*frame.width()/raster.width(),
                                   (pixel.y()+.5)*frame.height()/raster.height()));
    return unrotate(std::clamp(int(at.x()),0,source.width()-1),std::clamp(int(at.y()),0,source.height()-1));
}

QJsonObject Geometry::json() const {
    // Edges calculated by adding normalized offsets can overshoot by one ulp.
    auto edge=[](double n){return std::abs(n-1)<1e-14?1.:std::abs(n)<1e-14?0.:n;};
    QJsonArray lines;
    for(const auto &g:guides) {
        QJsonArray line{edge(g.a.x()),edge(g.a.y()),edge(g.b.x()),edge(g.b.y()),g.vertical};
        // Five-field records default to leveling only horizontal guides.
        if(g.level!=(!g.vertical))line.append(g.level);
        lines.append(line);
    }
    return {{"crop",QJsonArray{edge(crop.left()),edge(crop.top()),edge(crop.right()),edge(crop.bottom())}},
            {"aspect",aspect},{"guides",lines},{"turns",turns}};
}

std::optional<Geometry> Geometry::read(const QJsonValue &value) {
    Geometry result;
    if(value.isUndefined())return result;
    const auto object=value.toObject();
    if(object.contains("turns"))result.turns=object["turns"].toInt(-1);
    if(result.turns<0 || result.turns>3)return {};
    result.aspect=object["aspect"].toString();
    if(!aspects().contains(result.aspect) || !object["guides"].isArray())return {};
    auto coordinates=[](const QJsonArray &values,QPointF &a,QPointF &b) {
        for(int i=0;i<4;++i) {
            const auto v=values.at(i).toDouble(-1);
            if(!(v>=0 && v<=1))return false;
        }
        a={values[0].toDouble(),values[1].toDouble()};
        b={values[2].toDouble(),values[3].toDouble()};
        return a!=b;
    };
    const auto frame=object["crop"].toArray();
    QPointF a,b;
    if(frame.size()!=4 || !coordinates(frame,a,b) || a.x()>=b.x() || a.y()>=b.y())return {};
    result.crop=QRectF(a,b);
    for(auto item:object["guides"].toArray()) {
        const auto line=item.toArray();
        if((line.size()!=5 && line.size()!=6) || !coordinates(line,a,b) || !line[4].isBool())return {};
        if(line.size()==6 && !line[5].isBool())return {};
        const bool vertical=line[4].toBool();
        if(result.count(vertical)>=2)return {};
        result.guides.append({a,b,vertical,line.size()==6?line[5].toBool():!vertical});
    }
    return result;
}

} // namespace origin
