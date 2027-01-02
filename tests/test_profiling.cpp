#include "profile.h"
#include "edits.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <future>

using namespace origin;
namespace {
void verify(bool ok,const QString &message) {if(!ok)fail(message);}
template<class Fn> void rejects(Fn fn) {
    try {fn();}
    catch(const std::runtime_error &) {return;}
    fail("Expected the invalid measurement or light to be rejected.");
}
QByteArray read(const QString &file) {
    QFile f(file);
    verify(f.open(QIODevice::ReadOnly),"Missing "+file);
    return f.readAll();
}
void write(const QString &path,const QByteArray &value) {
    QFile f(path);
    verify(f.open(QIODevice::WriteOnly) && f.write(value)==value.size(),"Unable to stage test file");
}
void validation() {
    const auto root=dataRoot()+"/cameras/";
    auto doc=QJsonDocument::fromJson(read(root+"index.json")).object();
    auto entry=doc["cameras"].toObject()["nikon-d3500"].toObject();
    auto bytes=read(root+entry["measurement"].toString());
    QTemporaryDir dir;
    verify(dir.isValid() && dir.autoRemove() && QDir(dir.path()).mkdir("nikon-d3500"),"Missing temp folder");
    auto stage=[&](const QByteArray &payload) {
        const auto hash=sha256(payload);
        const auto revision=hash.left(16);
        const auto name="nikon-d3500/"+revision+".ssf-camera.json";
        entry["sha256"]=hash;entry["revision"]=revision;entry["measurement"]=name;
        doc["cameras"]=QJsonObject{{"nikon-d3500",entry}};
        write(dir.filePath("index.json"),QJsonDocument(doc).toJson());
        write(dir.filePath(name),payload);
        return dir.filePath(name);
    };
    auto path=stage(bytes);
    auto original=Profile::read(dir.path());
    write(path,bytes+" ");
    rejects([&]{Profile::read(dir.path());});
    auto measurement=QJsonDocument::fromJson(bytes).object();
    auto ssf=measurement["ssf"].toObject();
    auto rows=ssf["values"].toArray();
    rows[12]=QJsonArray{1.,1.,1.};
    ssf["values"]=rows;
    measurement["ssf"]=ssf;
    stage(QJsonDocument(measurement).toJson());
    rejects([&]{Profile::read(dir.path());});
    measurement=QJsonDocument::fromJson(bytes).object();
    auto extra=measurement["lights"].toArray()[0].toObject();
    extra["id"]="Custom";
    measurement["lights"]=QJsonArray{extra};
    stage(QJsonDocument(measurement).toJson());
    auto custom=Profile::read(dir.path());
    verify(custom.digest!=original.digest && custom.resolve("Custom")->cube==
           original.resolve("Honeycomb-4690")->cube,"Custom SPD changed the fit");
    rejects([&]{custom.resolve("Honeycomb-4690");});
    extra["power"]=QJsonArray{};
    measurement["lights"]=QJsonArray{extra};
    stage(QJsonDocument(measurement).toJson());
    rejects([&]{Profile::read(dir.path());});
}

void caching() {
    auto p=Profile::installed(dataRoot());
    rejects([&]{p.resolve("P2199");});
    rejects([&]{p.resolve("P10001");});
    rejects([&]{p.resolve("P4570.0");});
    std::vector<std::future<std::shared_ptr<const Anchor>>> requests;
    for(int i=0;i<6;++i)
        requests.emplace_back(std::async(std::launch::async,[&]{return p.resolve("P4570");}));
    auto first=requests.front().get();
    for(size_t i=1;i<requests.size();++i)verify(requests[i].get()==first,"Duplicate concurrent fit");
    if(first->direct3dFit) {
        auto reference=Profile::installed(dataRoot());
        double peak=0;
        for(auto id:{"P4570","Sun-50","D50"}) {
            auto gpu=p.resolve(id);
            qputenv("ORIGIN_FIT_CPU","1");
            auto cpu=reference.resolve(id);
            qunsetenv("ORIGIN_FIT_CPU");
            verify(!cpu->direct3dFit && gpu->direct3dFit,"Unable to compare spline evaluation backends");
            for(size_t j=0;j<gpu->cube.size();j++)
                peak=std::max(peak,std::abs(double(gpu->cube[j])-cpu->cube[j]));
        }
        std::printf("Direct3D vs CPU cube peak %.8g across three illuminants\n",peak);
        verify(peak<=1.2e-7,"Direct3D spline differs from CPU");
    }
    auto warm=p.resolve("P4570");
    verify(warm==first,"Expected a shared fit");
    for(int i=0;i<16;++i)p.resolve("P"+QString::number(4571+i));
    auto fresh=p.resolve("P4570");
    verify(fresh!=first && fresh->cube==first->cube,"Eviction corrupted a render or changed its result");
    verify(first->cube!=p.resolve("P4500")->cube,"Snapped intermediate temperature");
    auto wb=p.whiteBalance("P4570");
    verify(first->wb.x==wb.x && first->wb.z==wb.z,"WB disagrees with fit");
    Catalog catalog;
    RawPhoto photo;photo.profile=std::make_shared<Profile>(p);
    auto edit=photo.defaults(catalog),restored=edit;
    edit.lamp="P4570";edit.values["cct"]=4570;edit.wb="Follow source";
    restoreSettings({{"settings",edit.json()}},catalog,restored,p.lights.keys());
    verify(restored==edit && catalog.light(restored).group=="Planckian","Intermediate CCT sidecar");
    verify(photo.gains(restored).x==wb.x && photo.metadata(restored)["spd380to780step5"].toArray().size()==81,
           "Report or gains lost the selected SPD");
    for(auto key:{"nikon-d3400","nikon-d5600"}) {
        auto test=Profile::installed(dataRoot(),key);
        verify(test.testSource==p.camera && test.ssfHash==p.ssfHash && test.lights.size()==56,
               "Test sensor provenance or calibration lost");
    }
    const auto a6300=Profile::installed(dataRoot(),"sony-ilce-6300");
    const auto a6400=Profile::installed(dataRoot(),"sony-ilce-6400");
    verify(a6300.testSource.isEmpty() && a6300.ssfHash!=a6400.ssfHash,
           "Sony ILCE-6300 needs its own measured sensitivities");
    const auto z6=Profile::installed(dataRoot(),"nikon-z6");
    const auto zf=Profile::installed(dataRoot(),"nikon-z-f");
    verify(z6.testSource.isEmpty() && z6.ssfHash!=zf.ssfHash,"Z6 needs its own measured sensitivities");
    for(auto key:{"nikon-z5-ii","nikon-z6-ii"}) {
        const auto proxy=Profile::installed(dataRoot(),key);
        verify(proxy.testSource==zf.camera && proxy.ssfHash==zf.ssfHash && proxy.digest!=zf.digest,
               "Nikon proxy lost its identity or the studio Z f sensitivities");
    }
}

int installedCameras() {
    int measured=0;
    const auto root=dataRoot();
    const auto entries=QJsonDocument::fromJson(read(root+"/cameras/index.json")).object()["cameras"].toObject();
    const auto names=Profile::installedNames(root);
    verify(entries.size()>=62 && entries.size()==names.size(),"Incomplete installed camera library");
    for(const auto &key:entries.keys()) {
        const auto p=Profile::installed(root,key);
        if(p.testSource.isEmpty())++measured;
        verify(names.contains(p.camera) && p.defaultLight()=="Sun-50",key+" is missing from the catalog");
        const auto a=p.resolve(p.defaultLight());
        const auto rgb=a->ap1({.18,.18,.18});
        verify(a->cube.size()==3*33*33*33 && a->wb.y==1 && a->wb.x>0 && a->wb.z>0 &&
               std::isfinite(rgb.x+rgb.y+rgb.z) && rgb.y>0,key+" produced an invalid daylight transform");
    }
    std::printf("%lld installed camera transforms verified\n",static_cast<long long>(names.size()));
    return measured;
}
void reference(int measured) {
    const Vec probes[]={{.5,.23,.08},{.85,.96,.76},{.04,.05,.7},{.03,.85,.18}};
    QMap<QString,QSet<QString>> covered;
    // Rows are grouped by camera. Release its LUT cache when the next one starts.
    Profile p;
    QString current;
    double peak=0;
    std::vector<double> times;
    for(const auto &row:read(TEST_DIR "/spectral.csv").split('\n')) {
        if(row.isEmpty())continue;
        const auto fields=row.split(',');
        verify(fields.size()==17,"Invalid reference row");
        const QString camera=QString::fromUtf8(fields[0]),id=QString::fromUtf8(fields[1]);
        if(camera!=current) {
            p=Profile::installed(dataRoot(),camera);
            verify(p.testSource.isEmpty(),"Unexpected proxy in the spectral reference");
            current=camera;
        }
        verify(!covered[camera].contains(id),"Duplicate spectral reference for "+camera+" "+id);
        covered[camera].insert(id);
        QElapsedTimer elapsed;elapsed.start();
        auto anchor=p.resolve(id);
        times.push_back(elapsed.nsecsElapsed()/1e6);
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_FIT_D3D12"))verify(anchor->direct3dFit,"Missing Direct3D camera fit");
        int i=2;
        auto check=[&](Vec v,double tolerance) {
            for(int k=0;k<3;++k) {
                bool ok=false;
                double error=std::abs(v[k]-fields[i++].toDouble(&ok));
                verify(ok && error<tolerance,QString("%1 %2 channel %3 differs by %4").arg(camera,id).arg(i).arg(error));
                peak=std::max(peak,error);
            }
        };
        check(anchor->wb,1e-9);
        for(auto rgb:probes)check(anchor->xyz(rgb),1e-5);
    }
    verify(covered.size()==measured,"Rebuild tests/spectral.csv after changing the camera library");
    for(auto it=covered.cbegin();it!=covered.cend();++it)
        verify(it.value().size()==57 && it.value().contains("P4570"),"Incomplete reference for "+it.key());
    std::sort(times.begin(),times.end());
    std::printf("%zu independent SciPy comparisons, peak %.4g, median %.3f ms, p95 %.3f ms\n",
                times.size(),peak,times[times.size()/2],times[times.size()*95/100]);
}
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {validation();caching();reference(installedCameras());}
    catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
