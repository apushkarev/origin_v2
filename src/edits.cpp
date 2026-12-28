#include "edits.h"
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <cmath>

namespace origin {
namespace {
const QString suffix=".origin.json";
const QString version="origin-edits-1";
std::optional<QByteArray> readBytes(const QString &path) {
    const QFileInfo info(path);
    QFile file(path);
    if(info.isSymLink() || !info.isFile() || !file.open(QIODevice::ReadOnly) || file.size()>1024*1024)
        return std::nullopt;
    auto bytes=file.readAll();
    if(file.error()!=QFileDevice::NoError || bytes.size()!=file.size())return std::nullopt;
    return bytes;
}
void store(const QString &path,const QJsonObject &record) {
    QSaveFile file(path);
    const auto data=QJsonDocument(record).toJson();
    if(!file.open(QIODevice::WriteOnly) || file.write(data)!=data.size() || !file.commit())
        fail("Could not save "+path+" · "+file.errorString());
}
bool matches(const QJsonObject &record,const QFileInfo &file) {
    return record["format"]==version && record["source"]==file.fileName() &&
        record["bytes"].toInteger()==file.size() &&
        record["modified"].toInteger()==file.lastModified().toMSecsSinceEpoch();
}
void check(bool condition) {if(!condition)fail("Invalid or incompatible Origin edits.");}
}
QJsonObject readSidecar(const QString &source,std::optional<QByteArray> *snapshot) {
    const QString path=source+suffix;
    if(snapshot)snapshot->reset();
    if(!QFileInfo::exists(path) && !QFileInfo(path).isSymLink())return {};
    const auto bytes=readBytes(path);
    if(!bytes)fail("Could not safely read "+path);
    if(snapshot)*snapshot=bytes;
    auto record=QJsonDocument::fromJson(*bytes).object();
    check(matches(record,QFileInfo(source)));
    int crop=record["framing"].toInt(-1);
    check(crop>=0 && crop<=int(Framing::FourThree) && record["settings"].isObject());
    return record;
}

bool restoreSettings(const QJsonObject &record,const Catalog &catalog,Edit &edit,
                     const QStringList &lights,const QString &matrixCamera) {
    if(record.isEmpty())return false;
    Edit next=edit;
    auto obj=record["settings"].toObject();
    next.camera=obj["profile"].toString();
    const auto mode=obj.value("autoCurve");
    check(mode.isUndefined() || mode=="off" || mode=="per-channel" || mode=="dark-light");
    next.autoCurve=mode=="per-channel"?AutoCurve::PerChannel:mode=="dark-light"?AutoCurve::DarkLight:AutoCurve::Off;
    const bool raw=!lights.isEmpty();
    next.lamp=obj["lamp"].toString();
    // readSidecar already checked the filename, size and mtime. Require the
    // exact camera string a fallback would write for this RAW as well.
    const bool upgraded=raw && next.matrixOnly() && !edit.matrixOnly() &&
                        !matrixCamera.isEmpty() && next.camera==matrixCamera;
    if(upgraded) {
        next.camera=edit.camera;
        next.lamp=edit.lamp;
    }
    check(raw?next.camera==edit.camera:catalog.cameras.contains(next.camera));
    auto wb=obj["wbMode"].toString();
    check(wb=="shot" || wb=="source" || wb=="sampled");
    next.wb=wb=="shot"?"As shot":wb=="sampled"?"Sampled":"Follow source";
    if(obj.contains("sampledGains") || wb=="sampled") {
        const auto gains=obj.value("sampledGains").toArray();
        check(gains.size()==3 && gains[1].toDouble()==1.);
        for(const auto &v:gains)check(v.isDouble() && v.toDouble()>0 && v.toDouble()<=1024.);
        next.sampled=std::array{gains[0].toDouble(),1.,gains[2].toDouble()};
    }
    if(raw)check(supportsLight(lights,next.lamp) && (!(next.matrixOnly() || upgraded) || wb!="source"));
    else check(catalog.lights.contains(next.lamp) && next.lamp!="Honeycomb-4690");
    next.recovery=obj["recovery"].toString();
    check(next.recovery=="Off" || next.recovery=="Conservative" || next.recovery=="Guided");
    check(obj["catOn"].isBool() && obj["locked"].isBool());
    next.locked=obj["locked"].toBool();
    next.bypassed.clear();
    if(obj.contains("filmOn")) {
        auto &film=next.film;
        check(obj["filmOn"].isBool());
        film.enabled=obj["filmOn"].toBool();
        film.stock=obj["filmStock"].toString();film.paper=obj["filmPrint"].toString();
        film.mode=obj["filmMode"].toInt(-1);
        check(catalog.stocks.contains(film.stock) && catalog.papers.contains(film.paper) &&
              film.mode>=0 && film.mode<=2);
    }
    for(const auto &id:switchableSections) {
        const auto on=obj.value(id+"On");
        check(on.isUndefined() || on.isBool());
        if(!on.toBool(true))next.bypassed.insert(id);
    }
    // Earlier edits have only the shared CAT. Keep its values there and
    // start the new film-only stage neutral, even when reusing an edit.
    for(const auto &key:catalog.sections.value("preCat")+catalog.sections.value("publish"))
        next.values[key]=catalog.defaults.values[key];
    // 0.15–0.16 had a separate Presentation switch. A disabled section
    // used the stock Shaper strength, independent of Look preset.
    if(obj.value("presentationOn")==false)
        obj["shaperStrength"]=catalog.defaults.values["shaperStrength"];
    // The six finer bands have a new definition. Don't reinterpret any
    // earlier coefficients, including keys shared across scale changes.
    const bool currentEq=obj["eqVersion"].toInt()==3;
    for(auto i=catalog.sliders.cbegin();i!=catalog.sliders.cend();++i) {
        if(!currentEq && catalog.sections.value("equalizer").contains(i.key())) {
            next.values[i.key()]=i->reset;
            continue;
        }
        auto value=obj.value(i.key());
        if(value.isUndefined())continue;
        double n=value.toDouble();
        check(value.isDouble() && std::isfinite(n) && n>=i->low && n<=i->high);
        next.values[i.key()]=n;
    }
    if(raw && !next.matrixOnly()) {
        if(int t=planckTemperature(next.lamp))next.values["cct"]=t;
    }
    if(obj.contains("toneFilter")) {
        const auto filter=obj.value("toneFilter").toString();
        check(filter=="surface" || filter=="guarded" || filter=="legacy");
        // Reuse saved local zone amounts, widths and radii from either 0.8 preset.
        next.toneFilter=filter=="legacy"?ToneFilter::Legacy:ToneFilter::Guarded;
    } else {
        // Older grades used fixed zones and a -100..100 scale. Preserve their
        // exact gain until the photographer explicitly selects a local filter.
        next.toneFilter=ToneFilter::Guarded;
        for(const auto &key:{QString("shadow"),QString("highlight")}) {
            auto old=obj.value(key+"s");
            if(old.isUndefined())continue;
            check(old.isDouble() && std::abs(old.toDouble())<=100);
            next.values[key+"Amount"]=old.toDouble()*.008;
            if(old.toDouble()!=0)next.toneFilter=ToneFilter::Legacy;
        }
    }
    const int domains=obj.contains("filmOn")?3:2;
    for(int d=0;d<domains;++d) {
        auto channels=obj[d==2?"preScene":d?"display":"scene"].toArray();
        check(channels.size()==4);
        for(int c=0;c<4;++c) {
            auto points=channels[c].toArray();
            check(points.size()>=2 && points.size()<=256);
            Curve curve;
            for(auto pair:points) {
                auto p=pair.toArray();
                check(p.size()==2 && p[0].isDouble() && p[1].isDouble());
                double x=p[0].toDouble(),y=p[1].toDouble();
                check(x>=0 && x<=1 && y>=0 && y<=1 && (curve.isEmpty() || x-curve.last().x()>=.00499));
                curve.append({x,y});
            }
            check((curve.front().x()==0 || curve.front().y()==0) &&
                  (curve.back().x()==1 || curve.back().y()==1));
            (d==2?next.film.before:next.curves[d])[c]=curve;
        }
    }
    const auto space=obj.value("outputSpace");
    next.outputSpace=space.isUndefined()?0:outputSpaces.indexOf(space.toString());
    check(next.outputSpace>=0);
    const auto geometry=Geometry::read(obj.value("geometry"));
    check(geometry.has_value());
    next.geometry=*geometry;
    edit=std::move(next);
    return upgraded;
}

QJsonObject writeSidecar(const QString &source,const Edit &edit,Framing crop,const QJsonObject &expected,
                         const std::optional<QByteArray> &rejected) {
    QFileInfo file(source);
    if(!file.isFile())fail("The source image is missing.");
    const auto path=source+suffix;
    const auto changed="The edits for "+file.fileName()+" changed on disk. Reopen the folder to load them.";
    if(rejected) {
        // Never rename or replace anything on import. On the first actual edit,
        // preserve the exact file we rejected before committing its replacement.
        if(readBytes(path)!=rejected)fail(changed);
        auto backup=path+".bak";
        for(int i=1;QFileInfo::exists(backup) || QFileInfo(backup).isSymLink();++i)
            backup=path+".bak."+QString::number(i);
        if(!QFile::copy(path,backup) || readBytes(backup)!=rejected)
            fail("Could not back up "+path);
        if(readBytes(path)!=rejected)fail(changed);
    } else if(readSidecar(source)!=expected)fail(changed);
    QJsonObject record{{"format",version},{"source",file.fileName()},
        {"bytes",file.size()},{"modified",file.lastModified().toMSecsSinceEpoch()},
        {"framing",int(crop)},{"settings",edit.json()}};
    if(rejected || expected!=record)store(path,record);
    return record;
}

void checkExportRecord(const QString &output) {
    auto path=output+".edits.json";
    auto filename=QFileInfo(output).fileName();
    if(QFileInfo::exists(path) || QFileInfo(path).isSymLink()) {
        auto previous=QJsonDocument::fromJson(readBytes(path).value_or(QByteArray{})).object();
        if(previous["exportedImage"]!=filename || previous["exportRecord"]!="origin-export-1")
            fail("An unrelated JSON file already exists at "+path);
    }
}

void writeExportRecord(const QString &output,QJsonObject record) {
    checkExportRecord(output);
    auto path=output+".edits.json";
    auto filename=QFileInfo(output).fileName();
    record["exportedImage"]=filename;record["exportRecord"]="origin-export-1";
    store(path,record);
}
} // namespace origin
