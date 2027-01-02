#include "profiling.h"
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
    const auto available=[&](const QString &path) {
        if(!QFileInfo::exists(path))return false;
        // An automatic app upgrade leaves sibling data folders intact.
        // v4 has no print tables. Prefer the factory library until repacked.
        if(index=="trichromate/manifest.json") {
            QFile file(path);
            if(file.open(QIODevice::ReadOnly) && file.size()<=32*1024*1024 &&
               QJsonDocument::fromJson(file.readAll()).object()["version"]==4) {
                qWarning("Skipping legacy Trichromate v4 catalog at %s",qPrintable(path));
                return false;
            }
        }
        return true;
    };
    const QDir bin(QCoreApplication::applicationDirPath());
    QDir dir=bin;
#ifdef Q_OS_MACOS
    const bool bundle=bin.path().endsWith(".app/Contents/MacOS");
    if(bundle)dir=QDir(QDir::cleanPath(bin.absoluteFilePath("../../..")));
#endif
    const auto adjacent=dir.absoluteFilePath("config/data");
    if(available(adjacent+"/"+index))return adjacent;
    // build/Origin 2.app and build/dev/Origin 2.app share the SSF Works install path.
    for(int i=0;i<2 && dir.cdUp();++i) {
        if(dir.exists("CMakeLists.txt") && dir.exists("src/main.cpp") && available(dir.absoluteFilePath("config/data/"+index)))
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
} // namespace jz
namespace {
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
    double r=std::max(0.,x.x/gain),g=std::max(0.,x.y/gain),b=std::max(0.,x.z/gain);
    double bottom=std::min({r,g,b}),top=std::max({r,g,b});
    double w=smooth(bottom/.002)*smooth((top-.005)/.015)*smooth((top-bottom)/.002);
    if (extended)*extended=true;
    if (w==0)return linear*x;
    // Keep the signed and neutral weights in the original signal units.
    // Evaluate dark colors at a common RGB peak of .075 through .05,
    // then join the unscaled profile at .10 with matching slope.
    constexpr double end=.10, floor=1./84.97;
    double scale=1.,t=0.;
    if(top<end) {
        t=std::max(0.,top/end-.5);
        scale=end*(.75+t*t)/top;
        r*=scale;g*=scale;b*=scale;
    }
    const double basis[19]={r,g,b,r*(r-g),r*(r-b),g*(g-b),g*(g-r),b*(b-r),
        r*r*(r-g),r*r*(r-b),g*g*(g-r),g*g*(g-b),b*b*(b-r),b*b*(b-g),
        r*g*(r-b),r*b*(r-g),g*b*(g-r),std::log((r+.005)/(g+.005)),std::log((r+.005)/(b+.005))};
    Vec nn;
    for (int i=0;i<3;++i)
        for(int k=0;k<19;++k)nn[i]+=coefficients[i][k]*basis[k];
    if(top<end) {
        // Saturated shadows can still hit the training floor. Blend to
        // the signed matrix before the component clamp erases hue detail.
        const double confidence=smooth((std::min({nn.x,nn.y,nn.z})-floor)/(.5*floor));
        w*=confidence+(1-confidence)*smooth(2*t);
        if(w==0)return linear*x;
    }
    for(int i=0;i<3;++i)nn[i]=std::max(nn[i],floor);
    Vec q=jz::encode(to65*nn)-low;
    double edge=1;
    for(int i=0;i<3;++i) {
        q[i]=std::clamp(q[i]/span[i],0.,1.);
        edge=std::min({edge,q[i],1-q[i]});
    }
    w*=smooth(edge*32);
    if(extended)*extended=(w<1 || gain>1 || top<end);
    if(w==0)return linear*x;
    auto mapped=low+span*lookup(cube.data(),q);
    return (to50*jz::decode(mapped))*(gain*w/scale)+(linear*x)*(1-w);
}

namespace {
void check(bool ok,QString detail="Invalid measurement data") {
    if(!ok)fail("Camera measurements · "+detail);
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
void power(Illuminant &lamp,QJsonValue values) {
    auto a=list(values,81);
    double peak=0;
    for(int i=0;i<81;++i) {
        double v=number(a[i]);
        check(v>=0,"Negative light power");
        lamp.power[i]=v;
        peak=std::max(peak,v);
    }
    check(peak>0,"Empty light spectrum");
}
void appendDouble(QByteArray &bytes,double v) {
    auto value=qToLittleEndian(std::bit_cast<quint64>(v));
    bytes.append(reinterpret_cast<const char *>(&value),sizeof(value));
}
}
namespace profiling {
Surfaces::Surfaces() {
    const auto data=QJsonDocument::fromJson(readBytes(":/surfaces.json",65536)).object();
    auto bytes=readBytes(":/surfaces.f64",1024*1024);
    check(data["schema"]=="origin.surfaces/1" && data["sha256"]==sha256(bytes) &&
          bytes.size()==N*(Bands+3)*8,"Invalid spectral reference");
    white=data["white"].toInt(-1);
    check(white>=0 && white<864,"Missing white reference");
    for(auto n:data["neutrals"].toArray()) {
        int i=n.toInt(-1);
        check(i>=0 && i<864,"Bad neutral index");
        neutrals.push_back(i);
    }
    check(!neutrals.empty(),"Missing neutrals");
    to65=matrix(data["to65"]);to50=matrix(data["to50"]);toAP1=matrix(data["toAP1"]);
    auto ptr=bytes.constData();
    auto next=[&] {
        auto v=std::bit_cast<double>(qFromLittleEndian<quint64>(ptr));
        ptr+=8;
        check(std::isfinite(v),"Bad surface reference");
        return v;
    };
    for(auto &row:spectra)for(double &v:row)v=next();
    for(int i=0;i<N;++i) {
        xyz[i]={next(),next(),next()};
        jab[i]=jz::encode(to65*xyz[i]);
    }
}
const QMap<QString,Illuminant> &standardLights() {
    static const auto lights=[] {
        QMap<QString,Illuminant> result;
        auto data=QJsonDocument::fromJson(readBytes(":/lights.json",1024*1024)).object();
        for(auto row:data["lights"].toArray()) {
            const auto a=row.toObject();
            Illuminant light{a["id"].toString(),a["cct"].toDouble(),a["duv"].toDouble()};
            power(light,a["power"]);
            result.insert(light.id,light);
        }
        check(result.size()==56,"Incomplete illuminant library");
        return result;
    }();
    return lights;
}
} // namespace profiling

int planckTemperature(const QString &id) {
    if(!id.startsWith('P'))return 0;
    const int t=id.mid(1).toInt();
    return t>=2200 && t<=10000 && id=="P"+QString::number(t)?t:0;
}
Illuminant planckian(int kelvin) {
    check(kelvin>=2200 && kelvin<=10000,"Temperature outside 2200–10000 K");
    Illuminant light{"P"+QString::number(kelvin),double(kelvin)};
    // Planck's law, using the same second radiation constant as the named lamps.
    for(int i=0;i<81;++i) {
        const double nm=380.+5*i;
        light.power[i]=1./(std::pow(nm,5)*std::expm1(14387768.77/(nm*kelvin)));
    }
    const double peak=*std::max_element(light.power.begin(),light.power.end());
    for(auto &x:light.power)x/=peak;
    return light;
}
bool supportsLight(const QStringList &lights,const QString &id) {
    return lights.contains(id) || (planckTemperature(id) && lights.contains("P5500"));
}
Illuminant Profile::light(const QString &key) const {
    auto i=lights.constFind(key);
    if(i!=lights.cend())return i.value();
    if(int k=planckTemperature(key);k && lights.contains("P5500"))return planckian(k);
    fail(camera+" has no illuminant "+key);
}

QString Profile::cameraName(const QString &key) {
    static const QMap<QString,QString> names{
        {"canon-eos-r5-mark-ii","Canon EOS R5 Mark II"},{"canon-eos-r6-mark-ii","Canon EOS R6 Mark II"},
        {"nikon-d3400","Nikon D3400"},{"nikon-d3500","Nikon D3500"},{"nikon-d5600","Nikon D5600"},
        {"nikon-z-f","Nikon Z f"},{"nikon-z6","Nikon Z6"},
        {"nikon-z6-ii","Nikon Z6 II"},{"nikon-z5-ii","Nikon Z5 II"},{"leica-m9","Leica M9"},
        {"olympus-stylus-1","Olympus Stylus 1"},{"olympus-xz-2","Olympus XZ-2"}};
    return names.value(key);
}
QString Profile::defaultLight() const {
    for(auto light:{"Sun-50","D50","P5500"})if(lights.contains(light))return light;
    return lights.isEmpty()?id:lights.firstKey();
}

QString measurementKey(QString name) {
    static const QRegularExpression separators("[^a-z0-9]+");
    auto key=name.toLower().replace(separators,"-");
    if(key.startsWith('-'))key.remove(0,1);
    if(key.endsWith('-'))key.chop(1);
    return key;
}
static QJsonObject cameraEntries(const QString &root) {
    const auto index=QJsonDocument::fromJson(readBytes(root+"/index.json",1024*1024)).object();
    check(index["schema"]=="ssf-works.measurements/1" && index["cameras"].isObject(),
          "Install a measurement library from SSF Works.");
    return index["cameras"].toObject();
}
QStringList Profile::installedNames(const QString &root) {
    // Use the same validation as a RAW open, without solving any transforms.
    // A damaged entry should only block opening that particular camera.
    const auto folder=root+"/cameras";
    QStringList names;
    QJsonObject entries;
    try {entries=cameraEntries(folder);}
    catch(const std::runtime_error &){return names;}
    for(auto i=entries.constBegin();i!=entries.constEnd();++i) {
        try {names<<fromEntry(folder,i.key(),i.value().toObject()).camera;}
        catch(const std::runtime_error &){continue;}
    }
    return names;
}
Profile Profile::read(const QString &root,const QString &cameraKey) {
    return fromEntry(root,cameraKey,cameraEntries(root)[cameraKey].toObject());
}
Profile Profile::fromEntry(const QString &root,const QString &cameraKey,const QJsonObject &entry) {
    check(!cameraKey.isEmpty() && cameraKey.size()<=80 && measurementKey(cameraKey)==cameraKey,
          "Invalid camera identifier");
    check(!entry.isEmpty(),"No installed measurements for "+cameraKey);
    Profile p;
    p.revision=entry["revision"].toString();
    check(QRegularExpression("^[0-9a-f]{16}$").match(p.revision).hasMatch(),"Invalid revision");
    const auto relative=cameraKey+"/"+p.revision+".ssf-camera.json";
    check(entry["measurement"]==relative && !QFileInfo(root+"/"+cameraKey).isSymLink(),"Bad camera path");
    const auto raw=readBytes(root+"/"+relative,256*1024);
    p.digest=sha256(raw);
    check(p.digest==entry["sha256"] && p.digest.left(16)==p.revision,"Measurement checksum mismatch");
    const auto m=QJsonDocument::fromJson(raw).object();
    check(m["schema"]=="ssf-works.measurement/1" && m["lights"].isArray() &&
          m["lights"].toArray().size()<=2,"Unsupported camera measurements");
    for(const auto &key:m.keys())
        check(key=="camera" || key=="schema" || key=="ssf" || key=="lights" || key=="test_source",
              "Unknown measurement field "+key);
    const auto camera=m["camera"].toObject(),ssf=m["ssf"].toObject();
    p.camera=camera["name"].toString();p.id=cameraKey+".nnb-c2-phs-v1";
    const auto expected=cameraName(cameraKey);
    check(camera["id"]==cameraKey && camera["channels"]=="RGB" && p.camera.size()<=120 &&
          measurementKey(p.camera)==cameraKey && (expected.isEmpty() || expected==p.camera),"Camera mismatch");
    if(m.contains("test_source")) {
        p.testSource=m["test_source"].toString();
        static const QMap<QString,QString> sources{
            {"nikon-d3400","Nikon D3500"},{"nikon-d5600","Nikon D3500"},
            {"nikon-z5-ii","Nikon Z f"},{"nikon-z6-ii","Nikon Z f"}};
        check(!p.testSource.isEmpty() && p.testSource==sources.value(cameraKey),
              "Unexpected test camera");
    }
    auto coverage=list(ssf["original_nm"],2);
    check(ssf["grid_nm"].toArray()==QJsonArray{380,695,5} && number(coverage[0])>0 &&
          number(coverage[0])<=400 && number(coverage[1])>=695 && !ssf["source"].toString().isEmpty() &&
          QRegularExpression("^[0-9a-f]{64}$").match(ssf["sha256"].toString()).hasMatch(),"Invalid SSF metadata");
    profiling::Sensor sensor;
    auto rows=list(ssf["values"],profiling::Bands);
    QByteArray bytes;
    Vec peak;
    for(int i=0;i<profiling::Bands;++i) {
        sensor[i]=triple(rows[i]);
        for(int k=0;k<3;++k) {
            const auto v=sensor[i][k];
            check(v>=0 && v<=1,"Invalid SSF");
            peak[k]=std::max(peak[k],v);
            appendDouble(bytes,v);
        }
    }
    p.ssfHash=sha256(bytes);
    check(ssf["normalized_sha256"]==p.ssfHash && std::min({peak.x,peak.y,peak.z})>0 &&
          std::max({peak.x,peak.y,peak.z})==1,"Invalid SSF normalization or checksum");
    p.lights=profiling::standardLights();
    for(auto item:m["lights"].toArray()) {
        auto l=item.toObject();
        const auto key=l["id"].toString();
        check((key=="Custom" || key=="Honeycomb-4690") && !p.lights.contains(key) &&
              l["grid_nm"].toArray()==QJsonArray{380,780,5},"Invalid additional light");
        Illuminant extra{key,key=="Honeycomb-4690"?4690.:0.};
        power(extra,l["power"]);
        bytes.clear();
        for(double v:extra.power)appendDouble(bytes,v);
        check(*std::max_element(extra.power.begin(),extra.power.end())==1 &&
              l["sha256"]==sha256(bytes),"Invalid light normalization or checksum");
        check(key!="Honeycomb-4690" || l["sha256"]==honeycombHash,"Unknown studio light");
        p.lights.insert(key,extra);
    }
    p.fit=profiling::makeFit(sensor);
    for(const auto &extra:m["lights"].toArray())p.whiteBalance(extra.toObject()["id"].toString());
    return p;
}
Profile Profile::installed(const QString &root,const QString &key) {
    return read(root+"/cameras",key);
}
} // namespace origin
