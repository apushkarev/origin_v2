#pragma once
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <array>
#include <memory>
#include <vector>

namespace origin {
struct Vec {
    double x=0,y=0,z=0;
    double operator[](int i) const {return i==0?x:i==1?y:z;}
    double &operator[](int i) {return i==0?x:i==1?y:z;}
    Vec operator*(double n) const {return {x*n,y*n,z*n};}
    Vec operator*(Vec v) const {return {x*v.x,y*v.y,z*v.z};}
    Vec operator+(Vec v) const {return {x+v.x,y+v.y,z+v.z};}
    Vec operator-(Vec v) const {return {x-v.x,y-v.y,z-v.z};}
    double dot(Vec v) const {return x*v.x+y*v.y+z*v.z;}
};
struct Matrix {
    Vec a,b,c;
    Vec operator*(Vec v) const {return {a.dot(v),b.dot(v),c.dot(v)};}
    Matrix inverse() const;
};
namespace jz {
Vec encode(Vec xyz65);
double pq(double v);
double unpq(double v);
inline constexpr Matrix lms{{.41478972,.579999,.014648},{-.20151,1.120649,.0531008},{-.0166008,.2648,.6684799}};
inline constexpr Matrix opponent{{.5,.5,0},{3.524,-4.066708,.542708},{.199076,1.096799,-1.295875}};
inline const Matrix inverseLms=lms.inverse(),inverseOpponent=opponent.inverse();
}
inline constexpr auto honeycombHash="01154e363b1e7ced098925cd640974bc92bb192f970b71923c5599babb9d69e5";
struct Illuminant {
    QString id;
    double cct=0,duv=0;
    std::array<double,81> power{};
};
int planckTemperature(const QString &id);
Illuminant planckian(int kelvin);
bool supportsLight(const QStringList &lights,const QString &id);

struct Anchor {
    QString id;
    Vec wb,low,span;
    Matrix linear,to65,to50,toAP1;
    std::array<std::array<double,19>,3> coefficients;
    std::vector<float> cube;
    bool direct3dFit=false;
    Vec xyz(Vec balanced,bool *extended=nullptr) const;
    Vec ap1(Vec balanced,bool *extended=nullptr) const {return toAP1*xyz(balanced,extended);}
};
struct CameraFit;
struct Profile {
    QString camera,id,revision,digest,ssfHash;
    QString testSource; // Donor camera for a temporary test profile, otherwise empty.
    QMap<QString,Illuminant> lights;
    static QString cameraName(const QString &key);
    static QStringList installedNames(const QString &root);
    static Profile read(const QString &cameraRoot,const QString &key="nikon-d3500");
    static Profile installed(const QString &root,const QString &key="nikon-d3500");
    QString defaultLight() const;
    Illuminant light(const QString &id) const;
    Vec whiteBalance(const QString &id) const;
    std::shared_ptr<const Anchor> resolve(const QString &id) const;
private:
    static Profile fromEntry(const QString &root,const QString &cameraKey,const QJsonObject &entry);
    std::shared_ptr<CameraFit> fit;
};
QString measurementKey(QString name);
QString dataRoot();
QString filmRoot();
QString sha256(const QByteArray &bytes);
[[noreturn]] void fail(const QString &message);
}
