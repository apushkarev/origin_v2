#include "processing.h"

#include <QColorSpace>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMatrix4x4>
#include <algorithm>
#include <cmath>

namespace origin {

QByteArray resource(const QString &name) {
    QFile file(":/" + name);
    if (!file.open(QFile::ReadOnly)) qFatal("Missing resource %s", qPrintable(name));
    return file.readAll();
}

QJsonDocument jsonResource(const QString &name) {
    auto doc = QJsonDocument::fromJson(resource(name));
    if (doc.isNull()) qFatal("Invalid resource %s", qPrintable(name));
    return doc;
}

static QVector3D triple(const QJsonArray &a) {
    return QVector3D(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
}

Catalog::Catalog() {
    families = {"Planckian", "Fluorescent", "Blue Bump LED", "Special LED", "D50", "Measured daylight"};
    cameras = {"Nikon Z f", "Nikon D3500", "Leica M9", "Olympus Stylus 1", "Olympus XZ-2"};
    color = jsonResource("lights.json").object();
    for (const auto &value : color["lights"].toArray()) {
        const auto l = value.toObject();
        Light lamp;
        lamp.id = l["id"].toString();
        lamp.group = l["group"].toString();
        lamp.cct = l["cct"].toDouble();
        lamp.duv = l["duv"].toDouble();
        lamp.xyz = triple(l["xyz"].toArray());
        for (int i = 0; i < 2; ++i) {
            const auto rgb = triple(l["colors"].toArray()[i].toArray());
            lamp.swatch[i] = QColor::fromRgbF(rgb.x(), rgb.y(), rgb.z());
        }
        for (const auto &power : l["power"].toArray()) lamp.spectrum << power.toDouble();
        groups[lamp.group] << lamp.id;
        lights.insert(lamp.id, lamp);
    }
    groups["Measured daylight"] = {"Zenith-04", "Sun-50", "Shade-clear-111", "Shade-cloud-285", "Blue-sky-D12000"};
    const auto settings = jsonResource("settings.json").object();
    help = settings["help"].toObject();
    const auto specs = settings["sliders"].toObject();
    for (auto section = specs.begin(); section != specs.end(); ++section) {
        for (const auto &row : section.value().toArray()) {
            const auto v = row.toArray();
            const auto key = v[0].toString();
            sections[section.key()] << key;
            sliders[key] = {v[1].toString(), v[2].toDouble(), v[3].toDouble(), v[4].toDouble(),
                            v[5].toDouble(), v.at(6).toString()};
            defaults.values[key] = sliders[key].reset;
        }
    }
    for (auto &set : defaults.curves)
        for (auto &curve : set) curve = {{0, 0}, {1, 1}};
}

Light Catalog::light(const Edit &edit) const {
    Light lamp = lights.value(edit.lamp);
    if (lamp.group != "Planckian") return lamp;
    const double k = edit.values["cct"];
    Light lower = lights.value("P2200");
    for (const auto &id : groups.value("Planckian")) {
        Light upper = lights.value(id);
        if (upper.cct == k) return upper;
        if (upper.cct > k) {
            if (lower.cct == upper.cct) return lower;
            const float w = (1/k - 1/lower.cct) / (1/upper.cct - 1/lower.cct);
            lamp.id = "P" + QString::number(k);
            lamp.cct = k;
            lamp.xyz = (1-w)*lower.xyz + w*upper.xyz;
            for (int i=0; i<lamp.spectrum.size(); ++i)
                lamp.spectrum[i] = (1-w)*lower.spectrum[i] + w*upper.spectrum[i];
            return lamp;
        }
        lower = upper;
    }
    return lower;
}

QJsonObject Edit::json() const {
    QJsonObject result{{"profile", camera}, {"lamp", lamp}, {"recovery", recovery}, {"locked", locked},
                       {"wbMode", wb=="Follow source" ? "source" : "shot"}, {"catOn", cat}};
    for (auto i = values.begin(); i != values.end(); ++i) result[i.key()] = i.value();
    for (int i = 0; i < 2; ++i) {
        QJsonArray set;
        for (const Curve &curve : curves[i]) {
            QJsonArray points;
            for (QPointF p : curve) points.append(QJsonArray{p.x(), p.y()});
            set.append(points);
        }
        result[i ? "display" : "scene"] = set;
    }
    return result;
}

double evaluate(const Curve &p, double x) {
    if (x <= p.front().x()) return p.front().y();
    if (x >= p.back().x()) return p.back().y();
    if (p.size() == 2 && p.front().y()==0 && p.back().y()==1) return x;
    int j=1;
    while (p[j].x() < x) ++j;
    const int i=j-1;
    const double h=p[j].x()-p[i].x(), t=(x-p[i].x())/h;
    auto slope = [&](int n) {
        if (!n || n == p.size()-1) return (p[j].y()-p[i].y())/h;
        const auto l=p[n]-p[n-1], r=p[n+1]-p[n];
        const double a=l.y()/l.x(), b=r.y()/r.x();
        if (a*b<=0) return 0.;
        return 3*(l.x()+r.x()) / ((2*r.x()+l.x())/a + (r.x()+2*l.x())/b);
    };
    return std::clamp(p[i].y()+(p[j].y()-p[i].y())*t*t*(3-2*t)
                      + h*t*(1-t)*((1-t)*slope(i)-t*slope(j)), 0., 1.);
}

static QMatrix4x4 diagonal(QVector3D v) {
    QMatrix4x4 m;
    m.scale(v);
    return m;
}

static QMatrix4x4 balance(const Catalog &data, const Edit &edit, int target) {
    const auto lamp=data.light(edit);
    const auto coords=data.color["matrices"].toArray()[target].toArray();
    QMatrix4x4 primaries;
    for (int i=0; i<3; ++i) primaries.setRow(i,QVector4D(triple(coords[i].toArray()),0));
    const QMatrix4x4 bradford(.8951,.2664,-.1614,0, -.7502,1.7135,.0367,0,
                               .0389,-.0685,1.0296,0, 0,0,0,1);
    auto adapt=[&](QVector3D src, QVector3D dst) {
        const auto cone=bradford*primaries;
        return cone.inverted()*diagonal(bradford.mapVector(dst)/bradford.mapVector(src))*cone;
    };
    const auto uv=data.color["uv"].toArray();
    auto white=[&](double temp, double delta) {
        const double t=(temp-2000)/100;
        const int i=int(t);
        const auto a=uv[i].toArray(), b=uv[i+1].toArray();
        auto at=[&](int n) {return std::lerp(a[n].toDouble(), b[n].toDouble(), t-i);};
        const double u=at(0)+at(2)*delta, v=at(1)+at(3)*delta;
        return QVector3D(1.5*u/v, 1, (4-u-10*v)/(2*v));
    };
    QMatrix4x4 matrix;
    if (edit.wb=="Follow source") matrix=adapt(lamp.xyz,data.lights["Sun-50"].xyz);
    const auto &v=edit.values;
    if (lamp.group=="Planckian" && v["rawTint"]!=0)
        matrix=adapt(white(5000,v["rawTint"]*.00025),white(5000,0))*matrix;
    if (edit.cat && (v["temp"]!=6000 || v["tint"]!=0)) {
        const double duv=data.color["whiteDuv"].toDouble();
        matrix=adapt(white(v["temp"],duv+v["tint"]*.00025),white(6000,duv))*matrix;
    }
    return matrix;
}

QColorSpace targetSpace(int target) {
    return QColorSpace(target ? QColorSpace::DisplayP3 : QColorSpace::SRgb);
}

static const auto linear=[] {
    std::array<float,256> table;
    for (int i=0; i<256; ++i) {
        double v=i/255.;
        table[i]=v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4);
    }
    return table;
}();

// Fit the closest available CCT and tint on the same u,v locus as the
// forward CAT. Divide out the working-space white in Bradford cone space
// so a neutral RGB pick stays at the 6000 K reset in AP1 and display RGB.
bool presetCat(const Catalog &data,Edit &edit,QVector3D xyz,QVector3D reference) {
    const QMatrix4x4 bradford(.8951,.2664,-.1614,0, -.7502,1.7135,.0367,0,
                               .0389,-.0685,1.0296,0, 0,0,0,1);
    const auto uv=data.color["uv"].toArray();
    const double duv=data.color["whiteDuv"].toDouble();
    const auto base=uv[40].toArray();
    double u=base[0].toDouble()+duv*base[2].toDouble(),v=base[1].toDouble()+duv*base[3].toDouble();
    QVector3D dest(1.5*u/v,1,(4-u-10*v)/(2*v));
    auto white=bradford.inverted().mapVector(bradford.mapVector(xyz)*bradford.mapVector(dest)/bradford.mapVector(reference));
    if(!(std::min({white.x(),white.y(),white.z()})>0))return false;
    double den=white.x()+15*white.y()+3*white.z();
    u=4*white.x()/den;v=6*white.y()/den;
    const auto temp=data.sliders["temp"],tint=data.sliders["tint"];
    double best=1e6;
    for(double k=temp.low;k<=temp.high;k+=temp.step) {
        double t=(k-2000)/100;
        int i=int(t);
        auto a=uv.at(i).toArray(),b=uv.at(i+1).toArray();
        auto at=[&](int n){return std::lerp(a[n].toDouble(),b[n].toDouble(),t-i);};
        double nu=at(2),nv=at(3),x=u-at(0)-duv*nu,y=v-at(1)-duv*nv;
        double d=(x*nu+y*nv)/(nu*nu+nv*nv);
        double value=std::clamp(std::round(d/.00025),tint.low,tint.high);
        double error=std::hypot(x-value*.00025*nu,y-value*.00025*nv);
        if(error<best) {best=error;edit.values["temp"]=k;edit.values["tint"]=value;}
    }
    edit.cat=true;
    return true;
}

bool pickNeutral(const QImage &image,QPoint pos,const Catalog &data,Edit &edit,int target) {
    QVector3D mean;
    for (int dy=-2; dy<=2; ++dy)
        for (int dx=-2; dx<=2; ++dx) {
            auto p=image.pixel(qBound(0,pos.x()+dx,image.width()-1),qBound(0,pos.y()+dy,image.height()-1));
            if(std::max({qRed(p),qGreen(p),qBlue(p)})==255)return false;
            mean+=QVector3D(linear[qRed(p)],linear[qGreen(p)],linear[qBlue(p)])/25;
        }
    for (int i=0;i<3;++i) if (mean[i]<.007 || mean[i]>.985) return {};
    Edit pre=edit;pre.cat=false;
    auto coords=data.color["matrices"].toArray()[target].toArray();
    QMatrix4x4 primaries;
    for(int i=0;i<3;++i)primaries.setRow(i,QVector4D(triple(coords[i].toArray()),0));
    return presetCat(data,edit,primaries.mapVector(balance(data,pre,target).mapVector(mean)),
                     primaries.mapVector({1,1,1}));
}

static float stops(float x) {
    return std::clamp((std::log2(std::max(x,.000703125f)/.18f)+8)/12,0.f,1.f);
}

static float luminance(QVector3D x) {
    return .2126f*x.x()+.7152f*x.y()+.0722f*x.z();
}

// Match the reference interaction on already rendered pixels. Profile EV
// precedes the simulated shoulder. Scene Exposure applies afterward.
static QVector<float> toneTable(const Edit &edit) {
    const auto &v=edit.values;
    const double profile=std::exp2(v["place"]), exposure=std::exp2(v["ev"]);
    const double shoulder=edit.recovery=="Off" ? 0 : edit.recovery=="Guided" ? .22 : .11;
    const double power=std::exp2(v["contrast"]/165.), pivot=v["pivot"];
    const double blacks=v["blacks"], shadows=v["shadows"], highlights=v["highlights"], whites=v["whites"];
    QVector<float> gain(16385);
    for (int i=1;i<gain.size();++i) {
        const double input=i/4096., placed=input*profile;
        const double y=placed/(1+shoulder*std::max(placed-.65,0.))*exposure;
        const double t=std::pow((y+.0003)/pivot,power)*pivot;
        const double ev=-blacks*.011*std::exp(-y*24)+shadows*.010*std::exp(-y*6)
                       +highlights*.007*std::clamp((y-.13)/.75,0.,1.)
                       +whites*.006*std::clamp((y-.5)/.6,0.,1.);
        gain[i]=(t-.0003)*std::exp2(ev)/input;
    }
    return gain;
}

Frame render(const QImage &source, const Catalog &catalog, const Edit &edit, int target, bool original) {
    if (source.isNull()) return {};
    const auto input=source.convertToFormat(QImage::Format_ARGB32);
    Frame result;
    result.pixels=QImage(input.size(),QImage::Format_ARGB32);
    result.pixels.setColorSpace(targetSpace(target));
    const auto gain=toneTable(edit);
    const auto matrix=balance(catalog,edit,target);
    using Lut=std::array<float,3>;
    QVector<Lut> scene(8193), display(8193);
    for (int c=0; c<3; ++c) {
        const auto &a=edit.curves[0], &b=edit.curves[1];
        const bool straight=a[0]==catalog.defaults.curves[0][0] && a[c+1]==a[0];
        for (int j=0; j<=8192; ++j) {
            const double x=j/8192.;
            const double z=evaluate(a[c+1],evaluate(a[0],stops(3*x)));
            scene[j][c]=straight ? 3*x : z<=0 ? 0 : .18*std::exp2(z*12-8);
            const double code=x<=.0031308 ? 12.92*x : 1.055*std::pow(x,1/2.4)-.055;
            display[j][c]=255*evaluate(b[c+1],evaluate(b[0],code));
        }
    }
    result.sampleColumns=input.width();
    result.samples.reserve(input.width()*input.height());
    for (int y=0; y<input.height(); ++y) {
        const auto *src=reinterpret_cast<const QRgb *>(input.constScanLine(y));
        auto *dst=reinterpret_cast<QRgb *>(result.pixels.scanLine(y));
        for (int x=0; x<input.width(); ++x) {
            QRgb p=src[x];
            QVector3D v(linear[qRed(p)],linear[qGreen(p)],linear[qBlue(p)]);
            if (!original) {
                v=matrix.mapVector(v);
                v*=gain[std::clamp(qRound(luminance(v)*4096),1,16384)];
                int rgb[3];
                for (int c=0;c<3;++c) {
                    v[c]=scene[std::clamp(qRound(v[c]*8192/3),0,8192)][c];
                    rgb[c]=qRound(display[std::clamp(qRound(v[c]*8192),0,8192)][c]);
                }
                p=qRgba(rgb[0],rgb[1],rgb[2],qAlpha(p));
            }
            dst[x]=p;
            {
                const QVector3D d=QVector3D(qRed(p),qGreen(p),qBlue(p))/255;
                result.samples.append(Sample{(x+.5f)/input.width(),
                    {stops(v.x()),stops(v.y()),stops(v.z()),stops(luminance(v))},
                    {d.x(),d.y(),d.z(),luminance(d)}});
            }
        }
    }
    result.screen=target ? result.pixels.convertedToColorSpace(targetSpace(0)) : result.pixels;
    return result;
}

QImage clippingOverlay(const Frame &frame) {
    QImage shown=frame.screen.convertToFormat(QImage::Format_ARGB32);
    for (int y=0;y<shown.height();++y) {
        auto *dst=reinterpret_cast<QRgb *>(shown.scanLine(y));
        const auto *src=reinterpret_cast<const QRgb *>(frame.pixels.constScanLine(y));
        for (int x=0;x<shown.width();++x) {
            const int v=std::max({qRed(src[x]),qGreen(src[x]),qBlue(src[x])});
            if (v>=254) dst[x]=qRgb(255,51,69);
            else if (v<=3) dst[x]=qRgb(47,100,255);
        }
    }
    return shown;
}

} // namespace origin
