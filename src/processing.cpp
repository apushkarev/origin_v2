#include "processing.h"
#include "output.h"
#include "profile.h"
#include "hdr_kernel.h"
#include "film.h"
#include "display.h"
#include "skin_kernel.h"
#include "scene.h"

#include <QColorSpace>
#include <QSurfaceFormat>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMatrix4x4>
#include <QPainter>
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
    const auto &manifest=filmManifest();
    auto menu=[&](QString name,QStringList &keys,QStringList &labels) {
        for(const auto &item:manifest[name].toArray()) {
            const auto obj=item.toObject();
            keys<<obj["id"].toString();
            labels<<obj["label"].toString();
        }
    };
    menu("films",stocks,stockNames);
    menu("prints",papers,paperNames);
    defaults.film.stock=manifest["default_film"].toString();
    defaults.film.paper=manifest["default_print"].toString();
    families = {"Planckian", "Fluorescent", "Blue Bump LED", "Special LED", "D50", "Measured daylight"};
    cameras=Profile::installedNames(dataRoot());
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
                            v[5].toDouble(), v.at(6).toString(),v.at(7).toString()};
            defaults.values[key] = sliders[key].reset;
        }
    }
    for (auto &set : defaults.curves)
        for (auto &curve : set) curve = {{0, 0}, {1, 1}};
    defaults.film.before=defaults.curves[0];
}

void Catalog::resetGrade(Edit &edit,const QString &section) const {
    edit.bypassed.remove(section);
    auto resetSliders=[&](const QString &group) {
        for(const auto &key:sections.value(group))edit.values[key]=defaults.values[key];
    };
    if(section=="localTone") {
        edit.toneFilter=defaults.toneFilter;
        resetSliders("shadow");
        resetSliders("highlight");
    } else if(section=="autoCurve")edit.autoCurve=AutoCurve::Off;
    else if(section=="curves")edit.curves=defaults.curves;
    else if(section=="preCurve")edit.film.before=defaults.film.before;
    else {
        if(section=="lookPreset")edit.film.mode=0;
        resetSliders(section);
    }
}

// Resolve once before building CPU operators, Metal uniforms and analysis keys.
// History, sidecars and recipes always retain the original edit.
Edit Catalog::effective(const Edit &stored) const {
    Edit applied=stored;
    for(const auto &id:stored.bypassed)resetGrade(applied,id);
    if(!stored.film.enabled) {
        for(const auto &id:filmSections)resetGrade(applied,id);
        applied.film=defaults.film;
    }
    return applied;
}

Light Catalog::light(const Edit &edit) const {
    Light lamp = lights.value(edit.lamp);
    if (lamp.id.isEmpty() && planckTemperature(edit.lamp)) {
        auto spectrum=planckian(planckTemperature(edit.lamp));
        lamp.group="Planckian";lamp.id=spectrum.id;lamp.cct=spectrum.cct;
        for(double n:spectrum.power)lamp.spectrum<<float(n);
        return lamp;
    }
    if (lamp.group != "Planckian") return lamp;
    const double k = edit.values["cct"];
    Light lower = lights.value(groups.value("Planckian").value(0));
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

bool Edit::setNeutral(double r,double g,double b) {
    if(!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) || std::min({r,g,b})<.003)return false;
    sampled=std::array{g/r,1.,g/b};
    wb="Sampled";
    return true;
}

int Edit::displayTarget() const {
    // Editing an unrelated slider on an SDR build must not rewrite the Mac's HDR choice.
    return !hdrOutputEnabled && outputSpace==hdr::Target ? 0 : outputSpace;
}

QJsonObject Edit::json() const {
    QJsonObject result{{"profile", camera}, {"lamp", lamp}, {"recovery", recovery}, {"locked", locked},
                       {"wbMode", wb=="Follow source" ? "source" : wb=="Sampled" ? "sampled" : "shot"}};
    for(const auto &id:switchableSections)result[id+"On"]=!bypassed.contains(id);
    result["outputSpace"]=outputSpaces.at(outputSpace);
    if(geometry!=Geometry{})result["geometry"]=geometry.json();
    result["filmOn"]=film.enabled;
    result["filmStock"]=film.stock;
    result["filmPrint"]=film.paper;
    result["filmMode"]=film.mode;
    if(sampled)result["sampledGains"]=QJsonArray{(*sampled)[0],1.,(*sampled)[2]};
    result["eqVersion"]=3;
    result["autoCurve"]=autoCurve==AutoCurve::PerChannel?"per-channel":
                        autoCurve==AutoCurve::DarkLight?"dark-light":"off";
    result["toneFilter"]=toneFilter==ToneFilter::Guarded?"guarded":"legacy";
    for (auto i = values.begin(); i != values.end(); ++i) result[i.key()] = i.value();
    for (int i = 0; i < 3; ++i) {
        QJsonArray set;
        for (const Curve &curve : (i==2?film.before:curves[i])) {
            QJsonArray points;
            for (QPointF p : curve) points.append(QJsonArray{p.x(), p.y()});
            set.append(points);
        }
        result[i==2?"preScene":i?"display":"scene"] = set;
    }
    return result;
}

std::array<double,2> curveSlopes(const Curve &p,int i) {
    const int j=i+1;
    const double h=p[j].x()-p[i].x();
    auto slope = [&](int n) {
        if (!n || n == p.size()-1) return (p[j].y()-p[i].y())/h;
        const auto l=p[n]-p[n-1], r=p[n+1]-p[n];
        const double a=l.y()/l.x(), b=r.y()/r.x();
        if (a*b<=0) return 0.;
        return 3*(l.x()+r.x()) / ((2*r.x()+l.x())/a + (r.x()+2*l.x())/b);
    };
    return {slope(i),slope(j)};
}

double evaluate(const Curve &p, double x) {
    if (x <= p.front().x()) return p.front().y();
    if (x >= p.back().x()) return p.back().y();
    if (p.size()==2) {
        const double t=(x-p.front().x())/(p.back().x()-p.front().x());
        return std::lerp(p.front().y(),p.back().y(),t);
    }
    int j=1;
    while (p[j].x() < x) ++j;
    const int i=j-1;
    const double h=p[j].x()-p[i].x(), t=(x-p[i].x())/h;
    const auto slope=curveSlopes(p,i);
    return std::clamp(p[i].y()+(p[j].y()-p[i].y())*t*t*(3-2*t)
                      + h*t*(1-t)*((1-t)*slope[0]-t*slope[1]), 0., 1.);
}

static QMatrix4x4 diagonal(QVector3D v) {
    QMatrix4x4 m;
    m.scale(v);
    return m;
}

struct GalleryBalance {
    QMatrix4x4 camera,preCat,postCat;
};

static GalleryBalance balance(const Catalog &data, const Edit &edit, int target) {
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
    if(edit.wb=="Sampled" && edit.sampled)
        matrix=diagonal({float((*edit.sampled)[0]),1,float((*edit.sampled)[2])});
    if (edit.wb=="Follow source") matrix=adapt(lamp.xyz,data.lights["Sun-50"].xyz);
    const auto &v=edit.values;
    if (lamp.group=="Planckian" && v["rawTint"]!=0)
        matrix=adapt(white(5000,v["rawTint"]*.00025),white(5000,0))*matrix;
    const double duv=data.color["whiteDuv"].toDouble();
    auto creative=[&](double temp,double tint) {
        if(temp==6000 && tint==0)return QMatrix4x4{};
        return adapt(white(temp,duv+tint*.00025),white(6000,duv));
    };
    return {matrix,creative(v["preTemp"],v["preTint"]),creative(v["temp"],v["tint"])};
}

// Raster QWidget painting copies channel values without matching the source
// ICC to the backing store. Only the display copy belongs in window space.
QColorSpace canvasSpace() {
    const auto space=QSurfaceFormat::defaultFormat().colorSpace();
    return space.isValid()?space:targetSpace(0);
}

QImage forCanvas(QImage image) {
    if(image.isNull())return {};
    if(!image.colorSpace().isValid())image.setColorSpace(targetSpace(0));
    const auto destination=canvasSpace();
    if(image.colorSpace()!=destination)image.convertToColorSpace(destination);
    return image;
}

QColorSpace targetSpace(int target) {
    // Raster and filmstrip copies of HDR are display-referred P3 proofs.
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

// A rendered preview has no camera samples. Balance its linearized RGB.
bool pickNeutral(const QImage &image,QPoint pos,Edit &edit) {
    QVector3D mean;
    for (int dy=-2; dy<=2; ++dy)
        for (int dx=-2; dx<=2; ++dx) {
            auto p=image.pixel(qBound(0,pos.x()+dx,image.width()-1),qBound(0,pos.y()+dy,image.height()-1));
            if(std::max({qRed(p),qGreen(p),qBlue(p)})==255)return false;
            mean+=QVector3D(linear[qRed(p)],linear[qGreen(p)],linear[qBlue(p)])/25;
        }
    for (int i=0;i<3;++i) if (mean[i]<.007 || mean[i]>.985) return {};
    return edit.setNeutral(mean.x(),mean.y(),mean.z());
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
    const double profile=std::exp2(v["place"]);
    const double shoulder=edit.recovery=="Off" ? 0 : edit.recovery=="Guided" ? .22 : .11;
    QVector<float> gain(16385);
    for (int i=1;i<gain.size();++i) {
        const double input=i/4096., placed=input*profile;
        const double y=placed/(1+shoulder*std::max(placed-.65,0.));
        gain[i]=y/input;
    }
    return gain;
}

Frame render(const QImage &source, const Catalog &catalog, const Edit &stored, int target, bool original,SkinView monitor) {
    if(target==hdr::Target)target=1; // Only two SDR sources exist for the example gallery.
    const auto edit=catalog.effective(stored);
    if (source.isNull()) return {};
    auto input=source.convertToFormat(QImage::Format_ARGB32);
    const auto mapping=edit.geometry.map(source.size());
    if(mapping.turns)input=input.transformed(QTransform().rotate(90*mapping.turns));
    if(mapping.warped()) {
        QImage projected(mapping.frame.size(),input.format());
        projected.fill(Qt::black);
        QPainter painter(&projected);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setTransform(mapping.toSource().inverted());
        painter.drawImage(0,0,input);
        painter.end();
        input=std::move(projected);
    } else if(mapping.frame!=input.rect())input=input.copy(mapping.frame);
    Frame result;
    result.pixels=QImage(input.size(),QImage::Format_ARGB32);
    result.pixels.setColorSpace(targetSpace(target));
    const auto gain=toneTable(edit);
    const bool simulation=edit.film.enabled && !original;
    const auto matrix=balance(catalog,edit,target);
    const SceneTone tone(edit.values,edit.toneFilter);
    const LocalTone localTone(edit.values,edit.toneFilter);
    const Equalizer eq(edit.values);
    const auto weights=target?Vec{.22897,.69174,.07929}:Vec{.2126,.7152,.0722};
    std::vector<float> detail;
    auto place=[&](QVector3D v) {
        return v*gain[std::clamp(qRound(weights.dot({v.x(),v.y(),v.z()})*4096),1,16384)];
    };
    if(!original && (eq.enabled || localTone.enabled())) {
        const int count=input.width()*input.height();
        std::vector<float> y(eq.enabled?count:0),guide(localTone.enabled()?count:0);
        for(int row=0;row<input.height();++row) {
            const auto *line=reinterpret_cast<const QRgb *>(input.constScanLine(row));
            for(int x=0;x<input.width();++x) {
                QRgb p=line[x];
                int i=row*input.width()+x;
                auto v=matrix.camera.mapVector({linear[qRed(p)],linear[qGreen(p)],linear[qBlue(p)]});
                if(eq.enabled)y[i]=float(weights.dot({v.x(),v.y(),v.z()}));
                if(localTone.enabled()) {
                    auto rgb=place(v);
                    guide[i]=tone.maskStops({rgb.x(),rgb.y(),rgb.z()},weights);
                }
            }
        }
        detail=eq.gains(std::move(y),input.width(),input.height());
        localTone.apply(guide,input.width(),input.height(),detail);
    }
    auto adjusted=[&](QVector3D rgb,int i) {
        auto v=place(matrix.camera.mapVector(rgb));
        auto result=tone.apply({v.x(),v.y(),v.z()},weights,detail.empty()?1.:detail[i]);
        return QVector3D(float(result.x),float(result.y),float(result.z));
    };
    // The example gallery has rendered RGB assets. Transform the linearized
    // examples to the same AP1 film input used by real camera frames.
    std::vector<QVector3D> printed;
    if(simulation) {
        const auto p3=ap1ToDisplayP3(),srgb=displayP3To709();
        const auto toAP1=p3.inverse(),toP3=srgb.inverse();
        const int count=input.width()*input.height();
        std::vector<ScenePixel> scene(count);
        printed.resize(count);
        for(int y=0;y<input.height();++y) {
            const auto *line=reinterpret_cast<const QRgb *>(input.constScanLine(y));
            for(int x=0;x<input.width();++x) {
                auto pixel=line[x];
                auto v=adjusted({linear[qRed(pixel)],linear[qGreen(pixel)],linear[qBlue(pixel)]},y*input.width()+x);
                v=matrix.preCat.mapVector(v);
                Vec rgb{v.x(),v.y(),v.z()};
                Vec ap1=toAP1*(target?rgb:toP3*rgb);
                const int at=y*input.width()+x;
                scene[at]=ScenePixel(ap1);
                if(at%16==0)result.preFilm.append(Sample{0,{stops(ap1.x),stops(ap1.y),stops(ap1.z),
                    stops(Vec{.2722287168,.6740817658,.0536895174}.dot(ap1))},{}});
            }
        }
        const FilmPass film{FilmKey(edit)};
        std::span<const ScenePixel> mapped;
#ifdef Q_OS_MACOS
        MetalPixels gpu;
        if(!qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU"))gpu=film.run({},scene);
        mapped=gpu.pixels;
        result.metalFilm=bool(gpu.buffer);
#endif
        for(int i=0;i<count;++i) {
            Vec v=p3*(mapped.empty()?film.apply(scene[i].rgb()):mapped[i].rgb());
            if(!target)v=srgb*v;
            printed[i]={float(v.x),float(v.y),float(v.z)};
        }
    }
    using Lut=std::array<float,3>;
    QVector<Lut> scene(8193), display(8193);
    const bool automatic=!original && edit.autoCurve!=AutoCurve::Off;
    AutoHistogram histogram(original?AutoCurve::Off:edit.autoCurve,target);
    std::vector<Lut> encoded(automatic?input.width()*input.height():0);
    for (int c=0; c<3; ++c) {
        const auto &a=edit.curves[0], &b=edit.curves[1];
        const bool straight=a[0]==catalog.defaults.curves[0][0] && a[c+1]==a[0];
        for (int j=0; j<=8192; ++j) {
            const double x=j/8192.;
            const double z=evaluate(a[c+1],evaluate(a[0],stops(3*x)));
            scene[j][c]=straight ? 3*x : z<=0 ? 0 : .18*std::exp2(z*12-8);
            const double code=x<=.0031308 ? 12.92*x : 1.055*std::pow(x,1/2.4)-.055;
            const double manual=evaluate(b[c+1],evaluate(b[0],code));
            display[j][c]=automatic?manual:255*manual;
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
                const int i=y*input.width()+x;
                v=simulation?printed[i]:adjusted(v,i);
                for (int c=0;c<3;++c)
                    v[c]=scene[std::clamp(qRound(v[c]*8192/3),0,8192)][c];
                v=matrix.postCat.mapVector(v);
                int rgb[3];
                for (int c=0;c<3;++c) {
                    const auto out=display[std::clamp(qRound(v[c]*8192),0,8192)][c];
                    if(automatic)encoded[y*input.width()+x][c]=out;
                    else rgb[c]=qRound(out);
                }
                if(automatic) {
                    const auto &q=encoded[y*input.width()+x];
                    histogram.add({q[0],q[1],q[2]});
                } else p=qRgba(rgb[0],rgb[1],rgb[2],qAlpha(p));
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
    if(automatic) {
        result.levels=histogram.levels();
        for(int y=0;y<input.height();++y) {
            auto *row=reinterpret_cast<QRgb *>(result.pixels.scanLine(y));
            for(int x=0;x<input.width();++x) {
                int i=y*input.width()+x;
                const auto &q=encoded[i];
                const Vec out=result.levels.map({q[0],q[1],q[2]});
                row[x]=qRgba(qRound(out.x*255),qRound(out.y*255),qRound(out.z*255),qAlpha(row[x]));
                result.samples[i].display={float(out.x),float(out.y),float(out.z),float(weights.dot(out))};
            }
        }
    }
    // Gallery frames have one scope sample per pixel, including Compare.
    result.monitor=monitor;
    if(monitor!=SkinView::Off) {
        result.skin=QImage(input.size(),QImage::Format_RGB32);
        auto *dst=reinterpret_cast<QRgb *>(result.skin.bits());
        if(dst)for(const auto &sample:std::as_const(result.samples)) {
            const auto &v=monitor==SkinView::Scene?sample.scene:sample.display;
            const auto &d=sample.display;
            *dst++=skinPixel(v[0],v[1],v[2],skinY(d[0],d[1],d[2]),monitor==SkinView::Scene);
        }
    }
    result.screen=forCanvas(result.pixels);
    return result;
}

QImage clippingOverlay(const Rendered &frame) {
    QImage shown=frame.screen.convertToFormat(QImage::Format_ARGB32);
    for (int y=0;y<shown.height();++y) {
        auto *dst=reinterpret_cast<QRgb *>(shown.scanLine(y));
        const auto *src=reinterpret_cast<const QRgb *>(frame.pixels.constScanLine(y));
        for (int x=0;x<shown.width();++x) {
            const int v=std::max({qRed(src[x]),qGreen(src[x]),qBlue(src[x])});
            if(!frame.edr.isNull()) {
                const auto *c=reinterpret_cast<const qfloat16 *>(frame.edr.constScanLine(y))+4*x;
                const float peak=std::max({float(c[0]),float(c[1]),float(c[2])})*hdr::white();
                if(peak>=hdr::peak()-.5f)dst[x]=qRgb(255,51,69);
                else if(peak<.005f)dst[x]=qRgb(47,100,255);
            } else if (v>=254) dst[x]=qRgb(255,51,69);
            else if (v<=3) dst[x]=qRgb(47,100,255);
        }
    }
    return shown;
}

} // namespace origin
