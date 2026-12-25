#include "profile.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QtEndian>
#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace origin {
[[noreturn]] void fail(const QString &msg) {throw std::runtime_error(msg.toStdString());}
QString sha256(const QByteArray &data) {
    return QString::fromLatin1(QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex());
}
// Resolve each library independently, so installing a new set of looks never
// hides the camera library (or vice versa). Never depend on the launch cwd.
static QString libraryRoot(const QString &index) {
    const QDir bin(QCoreApplication::applicationDirPath());
    QDir dir=bin;
#ifdef Q_OS_MACOS
    const bool bundle=bin.path().endsWith(".app/Contents/MacOS");
    if(bundle)dir=QDir(QDir::cleanPath(bin.absoluteFilePath("../../..")));
#endif
    const auto adjacent=dir.absoluteFilePath("config/data");
    if(QFileInfo::exists(adjacent+"/"+index))return adjacent;
    // build/Origin 2.app and build/dev/Origin 2.app share the SSF Works install path.
    for(int i=0;i<2 && dir.cdUp();++i) {
        if(dir.exists("CMakeLists.txt") && dir.exists("src/main.cpp") && dir.exists("config/data/"+index))
            return dir.absoluteFilePath("config/data");
    }
#ifdef Q_OS_MACOS
    if(bundle)return QDir::cleanPath(bin.absoluteFilePath("../Resources/config/data"));
#endif
    return bin.absoluteFilePath("resources/config/data");
}
QString dataRoot() {
    const auto path=qEnvironmentVariable("ORIGIN_DATA");
    return path.isEmpty()?libraryRoot("cameras/index.json"):QDir(path).absolutePath();
}
QString filmRoot() {
    const auto path=qEnvironmentVariable("ORIGIN_TRICHROMATE");
    if(!path.isEmpty())return QDir(path).absolutePath();
    const auto root=qEnvironmentVariable("ORIGIN_DATA");
    if(!root.isEmpty() && QDir(root).exists("trichromate/manifest.json"))
        return QDir(root).absoluteFilePath("trichromate");
    return libraryRoot("trichromate/manifest.json")+"/trichromate";
}
Matrix Matrix::inverse() const {
    auto cross=[](Vec u,Vec v)->Vec{return {u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};};
    const double det=a.dot(cross(b,c));
    if(std::abs(det)<1e-13)fail("Invalid singular camera matrix.");
    Vec p=cross(b,c)*(1/det),q=cross(c,a)*(1/det),r=cross(a,b)*(1/det);
    return {{p.x,q.x,r.x},{p.y,q.y,r.y},{p.z,q.z,r.z}};
}
namespace jz {
constexpr double d0=1.6295499532821565e-11,m1=.1593017578125,m2=134.034375;
constexpr double c1=.8359375,c2=18.8515625,c3=18.6875;
double spow(double x,double p) {return std::copysign(std::pow(std::abs(x),p),x);}
double pq(double v) {
    double a=spow(v*.1,m1); // 1000 cd/m² reference divided by 10000
    return spow((c1+c2*a)/(1+c3*a),m2);
}
double unpq(double v) {
    double a=spow(v,1/m2);
    return 10*spow(std::max(0.,a-c1)/(c2-c3*a),1/m1);
}
} // namespace jz
namespace {
using namespace jz;
Vec encode(Vec xyz65) {
    auto [x,y,z]=xyz65;
    auto [l,m,s]=lms*Vec{1.15*x-.15*z,.66*y+.34*x,z};
    auto [i,a,b]=opponent*Vec{pq(l),pq(m),pq(s)};
    return {.44*i/(1-.56*i)-d0,a,b};
}
Vec decode(Vec jab) {
    double j=jab.x+d0;
    auto [l,m,s]=inverseOpponent*Vec{j/(.44+.56*j),jab.y,jab.z};
    auto p=inverseLms*Vec{unpq(l),unpq(m),unpq(s)};
    double x=(p.x+.15*p.z)/1.15;
    return {x,(p.y-.34*x)/.66,p.z};
}
struct Taps {
    int index[4];
    double weight[4];
    explicit Taps(double x) {
        double p=x*32;
        int i=int(p);
        double t=p-i,u=t*t,v=u*t;
        for(int n=0;n<4;++n)index[n]=std::clamp(i+n-1,0,32);
        weight[0]=.5*(-v+2*u-t);weight[1]=.5*(3*v-5*u+2);
        weight[2]=.5*(-3*v+4*u+t);weight[3]=.5*(v-u);
    }
};
Vec lookup(const float *cube,Vec normalized) {
    const Taps x(normalized.x),y(normalized.y),z(normalized.z);
    Vec result;
    for (int i=0;i<4;++i)for(int j=0;j<4;++j) {
        const auto *line=cube+(x.index[i]*33+y.index[j])*33*3;
        Vec sum;
        for(int k=0;k<4;++k) {
            const auto *c=line+z.index[k]*3;
            sum=sum+Vec{c[0],c[1],c[2]}*z.weight[k];
        }
        result=result+sum*(x.weight[i]*y.weight[j]);
    }
    for(int i=0;i<3;++i)result[i]=std::clamp(result[i],0.,1.);
    return result;
}
double smooth(double x) {x=std::clamp(x,0.,1.);return x*x*(3-2*x);}
}

Vec Anchor::xyz(Vec x,bool *extended) const {
    const double gain=std::max(1.,std::max({x.x,x.y,x.z})/1.05);
    const auto r=std::max(0.,x.x/gain),g=std::max(0.,x.y/gain),b=std::max(0.,x.z/gain);
    double bottom=std::min({r,g,b}),top=std::max({r,g,b});
    double w=smooth(bottom/.002)*smooth((top-.005)/.015)*smooth((top-bottom)/.002);
    if (extended)*extended=true;
    if (w==0)return linear*x;
    const double basis[19]={r,g,b,r*(r-g),r*(r-b),g*(g-b),g*(g-r),b*(b-r),
        r*r*(r-g),r*r*(r-b),g*g*(g-r),g*g*(g-b),b*b*(b-r),b*b*(b-g),
        r*g*(r-b),r*b*(r-g),g*b*(g-r),std::log((r+.005)/(g+.005)),std::log((r+.005)/(b+.005))};
    Vec nn;
    for (int i=0;i<3;++i) {
        for(int k=0;k<19;++k)nn[i]+=coefficients[i][k]*basis[k];
        nn[i]=std::max(nn[i],1/84.97);
    }
    Vec q=encode(to65*nn)-low;
    double edge=1;
    for(int i=0;i<3;++i) {
        q[i]=std::clamp(q[i]/span[i],0.,1.);
        edge=std::min({edge,q[i],1-q[i]});
    }
    w*=smooth(edge*32);
    if(extended)*extended=(w<1 || gain>1);
    if(w==0)return linear*x;
    auto mapped=low+span*lookup(cube.data(),q);
    return (to50*decode(mapped))*(gain*w)+(linear*x)*(1-w);
}

namespace {
void check(bool ok,QString detail="Invalid profile data") {
    if(!ok)fail("Camera profile · "+detail);
}
QByteArray readBytes(QString fileName,qint64 max) {
    QFile file(fileName);
    check(!QFileInfo(fileName).isSymLink() && file.open(QIODevice::ReadOnly) && file.size()<=max,
          "Missing, oversized or linked file "+fileName);
    return file.readAll();
}
QJsonArray list(QJsonValue v,int n) {
    check(v.isArray() && v.toArray().size()==n,"Array size mismatch");
    return v.toArray();
}
double number(QJsonValue x) {
    check(x.isDouble() && std::isfinite(x.toDouble()),"Expected a finite number");
    return x.toDouble();
}
Vec triple(QJsonValue v) {
    auto a=list(v,3);
    return {number(a[0]),number(a[1]),number(a[2])};
}
Matrix matrix(QJsonValue v) {
    auto a=list(v,3);
    return {triple(a[0]),triple(a[1]),triple(a[2])};
}
bool close(Vec a,Vec b,double epsilon=1e-8) {
    const auto d=a-b;
    return std::max({std::abs(d.x),std::abs(d.y),std::abs(d.z)})<=epsilon;
}
}
const Anchor &Profile::at(const QString &light) const {
    if(!anchors.contains(light))fail(camera+" has no transform for "+light);
    return *anchors.value(light);
}

QString Profile::cameraName(const QString &key) {
    static const QMap<QString,QString> names{
        {"canon-eos-r5-mark-ii","Canon EOS R5 Mark II"},{"canon-eos-r6-mark-ii","Canon EOS R6 Mark II"},
        {"nikon-d3400","Nikon D3400"},{"nikon-d3500","Nikon D3500"},{"nikon-d5600","Nikon D5600"},
        {"nikon-z-f","Nikon Z f"},{"leica-m9","Leica M9"},
        {"olympus-stylus-1","Olympus Stylus 1"},{"olympus-xz-2","Olympus XZ-2"}};
    return names.value(key);
}
QString Profile::defaultLight() const {
    for(auto light:{"Sun-50","D50","P5500"})if(anchors.contains(light))return light;
    return anchors.isEmpty()?id:anchors.firstKey();
}

Profile Profile::read(const QString &root,const QString &cameraKey) {
    const auto name=cameraName(cameraKey);
    check(!name.isEmpty(),"Unsupported camera identifier");
    const auto index=QJsonDocument::fromJson(readBytes(root+"/index.json",1024*1024)).object();
    check(index["schema"]=="ssf-works.library/1","Unknown camera index");
    const auto entry=index["cameras"].toObject()[cameraKey].toObject();
    check(!entry.isEmpty(),"No installed profile for "+name);
    Profile p;
    p.revision=entry["revision"].toString();
    check(QRegularExpression("^[0-9a-f]{16}$").match(p.revision).hasMatch(),"Invalid revision");
    const QString package=cameraKey+"/"+p.revision+"/";
    check(entry["manifest"]==package+"manifest.json","Bad manifest path");
    const QString folder=root+"/"+package;
    check(!QFileInfo(root+"/"+cameraKey).isSymLink() &&
          !QFileInfo(root+"/"+package.chopped(1)).isSymLink() && !QFileInfo(folder+"cubes").isSymLink(),
          "Linked camera folders are unsupported");
    auto raw=readBytes(folder+"manifest.json",4*1024*1024);
    p.digest=sha256(raw);
    check(p.digest==entry["sha256"].toString(),"Manifest checksum mismatch");
    const auto m=QJsonDocument::fromJson(raw).object();
    // SSF Works 0.1 writes sorted, indented UTF-8. Preserve the writer's float spelling.
    const auto line=QString("  \"revision\": \"%1\",\n").arg(p.revision).toUtf8();
    check(m["revision"]==p.revision && raw.count(line)==1 && sha256(raw.replace(line,"")).left(16)==p.revision,
          "Manifest revision mismatch");
    check(m["schema"]=="ssf-works.camera/0.1" && m["required_features"].toArray().isEmpty(),
          "Unsupported schema or required features");
    const auto camera=m["camera"].toObject(),cal=m["calibration"].toObject(),t=m["transform"].toObject();
    p.camera=camera["name"].toString();p.id=m["profile_id"].toString();
    p.testSource=m["test_profile"].toObject()["source_camera"].toString();
    p.ssfHash=m["ssf"].toObject()["normalized_sha256"].toString();
    check(camera["id"]==cameraKey && p.camera==name && camera["channels"]=="RGB" &&
          p.id==cameraKey+".nnb-jz33" && p.ssfHash.size()==64,"Camera mismatch");
    check(cal["reference_patch"]=="M13" && cal["wb_reference"]=="green" && cal["sensor_scale"].isNull()
          && cal["clipping"]=="sensor-before-WB","Unsupported sensor calibration");
    check(t["id"]=="nn-b-19-v1" && t["input"]=="balanced-M13-RGB" && t["coordinates"]=="JzAzBz" &&
          t["reference_nits"].toDouble()==1000 && t["xyz_floor"].toDouble()==1/84.97 &&
          t["log_offset"].toDouble()==.005 && t["interpolation"]=="catmull-rom-clamped" &&
          t["intent"]=="surface-D50" && t["range_policy"]=="scaled-linear-preview-1" &&
          t["mapping"]=="absolute-normalized" && t["layout"]=="Jz,Az,Bz,channel" &&
          t["dtype"]=="<f4" && t["shape"].toArray()==QJsonArray{33,33,33,3},"Unsupported transform");
    auto wavelengths=list(m["wavelengths_nm"],81);
    for(int i=0;i<81;++i)check(wavelengths[i].toInt()==380+5*i,"Unexpected spectral grid");
    const QRegularExpression validId("^[A-Za-z0-9_.-]{1,80}$");
    for(auto item:m["anchors"].toArray()) {
        const auto a=item.toObject(),info=a["cube"].toObject();
        auto lamp=std::make_shared<Anchor>();
        lamp->id=a["id"].toString();
        const auto key=lamp->id;
        check(validId.match(key).hasMatch() && !p.anchors.contains(key) &&
              a["selection"]=="discrete" && info["path"]=="cubes/"+key+".f32","Invalid illuminant "+key);
        lamp->wb=triple(a["wb"]);lamp->low=triple(list(a["bounds"],2)[0]);
        lamp->span=triple(a["bounds"].toArray()[1])-lamp->low;
        lamp->linear=matrix(a["linear"]);
        lamp->to65=matrix(t["d50_to_d65"]);lamp->to50=matrix(t["d65_to_d50"]);
        lamp->toAP1=matrix(t["d50_to_ap1"]);
        lamp->cct=a["cct"].toDouble();lamp->measuredDuv=a["duv"].isDouble();
        lamp->duv=a["duv"].toDouble();
        for(auto n:list(a["spd"],81)){double v=number(n);check(v>=0);lamp->spd.push_back(float(v));}
        check(*std::max_element(lamp->spd.begin(),lamp->spd.end())>0 &&
              close(lamp->wb*triple(a["neutral"]),{1,1,1}) && lamp->wb.y==1,"Invalid spectrum or gains");
        auto nn=list(a["matrix"],3);
        for(int i=0;i<3;++i) {
            check(lamp->span[i]>0 && lamp->wb[i]>0);
            auto row=list(nn[i],19);
            for(int k=0;k<19;++k)lamp->coefficients[i][k]=number(row[k]);
        }
        constexpr int count=33*33*33*3;
        auto cube=readBytes(folder+info["path"].toString(),count*4);
        check(info["bytes"].toInt()==count*4 && cube.size()==count*4 && sha256(cube)==info["sha256"].toString(),
              key+" cube checksum or size mismatch");
        lamp->cube.resize(count);
        for(int i=0;i<count;++i) {
            float v=std::bit_cast<float>(qFromLittleEndian<quint32>(cube.constData()+4*i));
            if(!(v>=0 && v<=1))fail("Invalid cube values for "+key);
            lamp->cube[i]=v;
        }
        const auto probes=a["probes"].toObject();
        auto input=probes["balanced_rgb"].toArray();
        check(!input.empty(),"No reference probes for "+key);
        auto expected=list(probes["xyz_d50"],input.size()),ap1=list(probes["ap1"],input.size());
        for(int i=0;i<input.size();++i) {
            const Vec xyz=lamp->xyz(triple(input[i]));
            check(close(xyz,triple(expected[i])) && close(lamp->toAP1*xyz,triple(ap1[i])),
                  "Reference values disagree for "+key);
        }
        p.anchors[key]=lamp;
    }
    check(!p.anchors.empty(),"No lights");
    return p;
}

Profile Profile::installed(const QString &root,const QString &cameraKey) {
    auto p=read(root+"/cameras",cameraKey);
    if(cameraKey=="nikon-d3500" && !p.anchors.contains("Honeycomb-4690") && QFileInfo::exists(root+"/capture/index.json")) {
        auto extra=read(root+"/capture");
        if(p.ssfHash==extra.ssfHash && extra.anchors.contains("Honeycomb-4690")) {
            p.captureDigest=extra.digest;p.captureRevision=extra.revision;
            p.anchors.insert("Honeycomb-4690",extra.anchors["Honeycomb-4690"]);
        }
    }
    return p;
}
} // namespace origin
