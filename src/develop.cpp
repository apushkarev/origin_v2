#include "raw.h"
#ifdef ORIGIN_D3D12
#include "dng.h"
#endif
#include "skin_kernel.h"
#include "sensor_kernel.h"
#include "preview.h"
#include "preview_kernel.h"
#include "film.h"
#include "edits.h"
#include "display.h"
#include "fit.h"
#include "publish.h"
#include "hdr_kernel.h"
#include <QColorSpace>
#include <QJsonDocument>
#include <limits>
#include <QFileInfo>
#include <QDebug>
#include <QJsonArray>
#include <QSaveFile>
#include <QRegion>
#include <QPainter>
#include <QtEndian>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>

namespace origin {
namespace {
template<class Job> void rows(int height,Job job) {
    const int n=int(std::clamp(std::thread::hardware_concurrency(),1u,10u));
    std::atomic_int next=0;
    auto run=[&]{
        while(true) {
            int y=next.fetch_add(4,std::memory_order_relaxed);
            if(y>=height)return;
            for(int row=y;row<std::min(height,y+4);++row)job(row);
        }
    };
    std::vector<std::thread> threads;
    threads.reserve(n-1);
    for(int i=1;i<n;++i) {
        try {threads.emplace_back(run);}
        catch(const std::system_error &) {break;}
    }
    run();
    for(auto &thread:threads)thread.join();
}
constexpr Matrix identity{{1,0,0},{0,1,0},{0,0,1}};
constexpr Matrix bradford{{.8951,.2664,-.1614},{-.7502,1.7135,.0367},{.0389,-.0685,1.0296}};
constexpr Matrix ap1xyz{{.6624541811,.1340042065,.1561876870},{.2722287168,.6740817658,.0536895174},
                        {-.0055746495,.0040607335,1.0103391003}};
Vec white(const Catalog &data,double k,double delta) {
    auto uv=data.color["uv"].toArray();
    double t=(k-2000)/100;
    int i=int(t);
    auto a=uv.at(i).toArray(),b=uv.at(i+1).toArray();
    auto at=[&](int j){return std::lerp(a.at(j).toDouble(),b.at(j).toDouble(),t-i);};
    double u=at(0)+delta*at(2),v=at(1)+delta*at(3);
    return {1.5*u/v,1,(4-u-10*v)/(2*v)};
}
Matrix adapt(Matrix space,Vec source,Vec dest) {
    Vec a=bradford*source,b=bradford*dest;
    Vec ratios{b.x/a.x,b.y/a.y,b.z/a.z};
    Matrix inv=space.inverse(),back=bradford.inverse();
    auto transform=[&](Vec v){return inv*(back*((bradford*(space*v))*ratios));};
    Vec r=transform({1,0,0}),g=transform({0,1,0}),bl=transform({0,0,1});
    return {{r.x,g.x,bl.x},{r.y,g.y,bl.y},{r.z,g.z,bl.z}};
}
struct CameraTransform {
    const RawPhoto &raw;
    std::shared_ptr<const Anchor> lamp;
    Vec wb,multiplier;
    Matrix tint=identity;
    Recovery recovery=Recovery::Off;
    bool xyz;
    CameraTransform(const RawPhoto &r,const Edit &e,const Catalog &catalog,bool dng=false)
        :raw(r),wb(r.gains(e)),multiplier(wb*(r.scale*std::exp2(e.values["place"]))),xyz(dng) {
        if(e.camera!=raw.profile->camera)fail("Wrong camera profile for this RAW.");
        if(e.recovery=="Conservative")recovery=Recovery::Conservative;
        else if(e.recovery=="Guided")recovery=Recovery::Guided;
        else if(e.recovery!="Off")fail("Unknown highlight recovery mode.");
        if(r.matrixOnly()) {
            if(e.wb=="Follow source" || e.lamp!=r.profile->id)fail("Matrix conversion requires As shot or Sampled WB.");
            Vec source=r.cameraToXYZ*Vec{1/wb.x,1,1/wb.z};
            if(!(std::min({source.x,source.y,source.z})>0))fail("Invalid camera white point.");
            Matrix cat=adapt(identity,source*(1/source.y),xyz?Vec{.96422,1,.82521}:ap1xyz*Vec{1,1,1});
            Matrix toAP1=xyz?identity:ap1xyz.inverse();
            auto column=[&](Vec v){return toAP1*(cat*(r.cameraToXYZ*v));};
            Vec a=column({1,0,0}),b=column({0,1,0}),c=column({0,0,1});
            tint={{a.x,b.x,c.x},{a.y,b.y,c.y},{a.z,b.z,c.z}};
            // Matrix is defined on unbalanced camera RGB, with WB folded into CAT.
            multiplier=Vec{1,1,1}*(multiplier.y/source.y);
            return;
        }
        lamp=raw.profile->resolve(e.lamp);
        if(planckTemperature(e.lamp) && e.values["rawTint"]!=0)
            tint=adapt(lamp->linear,white(catalog,5000,e.values["rawTint"]*.00025),white(catalog,5000,0));
    }
    Vec read(int x,int y,bool &hit) const {
        quint8 mask;
        Vec observed=raw.camera(x,y,nullptr,&mask);
        hit|=mask!=0;
        return (mask || raw.fileCeiling)?raw.recover(x,y,observed,mask,wb,recovery):observed;
    }
    ScenePixel operator()(Vec sensor,bool &extended) const {
        extended=false;
        Vec rgb=tint*(sensor*multiplier);
        if(!lamp)return ScenePixel(rgb);
        return ScenePixel(xyz?lamp->xyz(rgb,&extended):lamp->ap1(rgb,&extended));
    }
};

float stops(double value) {
    return std::clamp(float((std::log2(std::max(value,.000703125)/.18)+8)/12),0.f,1.f);
}

QRgb monitorPixel(SkinView mode,Vec ap1,Vec rgb) {
    const auto y=skinY(rgb.x,rgb.y,rgb.z);
    if(mode==SkinView::Scene)return skinPixel(stops(ap1.x),stops(ap1.y),stops(ap1.z),y,true);
    return skinPixel(rgb.x,rgb.y,rgb.z,y,false);
}

Matrix creativeCat(const Catalog &data,double temp,double tint) {
    if(temp==6000 && tint==0)return identity;
    const double duv=data.color["whiteDuv"].toDouble();
    return adapt(ap1xyz,white(data,temp,duv+tint*.00025),white(data,6000,duv));
}

// Operates on camera AP1. Local masks and EQ are computed in this same
// domain even when the following film response is strongly nonlinear.
struct SceneGrade {
    SceneTone tone;
    Equalizer equalizer;
    LocalTone localTone;
    Matrix preCat;
    bool hasPreCat;
    bool spatial() const {return equalizer.enabled || localTone.enabled();}
    bool needed() const {
        return hasPreCat || spatial() || !tone.neutral || tone.exposure!=1 || tone.rgbContrast!=1 ||
               tone.add!=0 || tone.subtract!=0;
    }
    SceneGrade(const Edit &e,const Catalog &data)
        :tone(e.values,e.toneFilter),equalizer(e.values),localTone(e.values,e.toneFilter),
         preCat(creativeCat(data,e.values["preTemp"],e.values["preTint"])),
         hasPreCat(e.values["preTemp"]!=6000 || e.values["preTint"]!=0) {}
    Vec adjust(ScenePixel pixel,float local=1) const {
        const auto graded=tone.apply(pixel.rgb(),ap1xyz.b,local);
        return hasPreCat?preCat*graded:graded;
    }
    std::vector<float> detail(const SceneBuffer &scene) const;
#ifdef Q_OS_MACOS
    std::shared_ptr<MetalInput> spatialGains(const SceneBuffer &scene) const;
#elif defined(ORIGIN_D3D12)
    std::shared_ptr<DirectImage> directGains(const SceneBuffer &scene) const;
#endif
};

// Without film the final pass can fuse grading and curves. With film the
// grade and pre-CAT have already run. Post-CAT always follows the Scene curve.
struct Output : SceneGrade {
    const Edit &edit;
    Matrix postCat;
    int target;
    float printStrength;
    AutoLevels levels;
    bool active[2][3]{};
    Output(const Edit &e,const Catalog &data,int t)
        :SceneGrade(e.film.enabled?data.defaults:e,data),edit(e),
         postCat(creativeCat(data,e.values["temp"],e.values["tint"])),target(t),
         printStrength(printColorStrength(e)) {
        validateDisplayTarget(target);
        const auto &line=data.defaults.curves[0][0];
        for(int k=0;k<2;++k)for(int c=0;c<3;++c)
            active[k][c]=edit.curves[k][0]!=line || edit.curves[k][c+1]!=line;
    }
    bool preview(const RawPhoto &raw,const Catalog &catalog,const SceneBuffer &scene,bool &filtered,QRect area,
                 Rendered &image,SkinView monitor,QPoint dest,int sx=0,int sy=0,Frame *overview=nullptr) const;
    Vec scene(ScenePixel clean,float local=1) const {
        Vec v=edit.film.enabled?clean.rgb():adjust(clean,local);
        const auto &curves=edit.curves[0];
        for(int i=0;i<3;++i)if(active[0][i]) {
            double x=stops(v[i]);
            double y=evaluate(curves[i+1],evaluate(curves[0],x));
            v[i]*=std::exp2((y-x)*12);
        }
        return postCat*v;
    }
    // The histogram and the final stretch must see the same manual grade.
    Vec beforeAuto(Vec ap1) const {
        auto out=openDrt(ap1,target,printStrength);
        const auto &curves=edit.curves[1];
        for(int i=0;i<3;++i)if(active[1][i])out[i]=evaluate(curves[i+1],evaluate(curves[0],out[i]));
        return out;
    }
    Vec display(Vec ap1) const {
        Vec rgb=beforeAuto(ap1);
        if(edit.autoCurve!=AutoCurve::Off)rgb=levels.map(rgb);
        return target==hdr::Target?hdr::limit(rgb):rgb;
    }
};
struct InputKey {
    QString lamp;
    Vec wb;
    double ev,tint;
    QSize raster;
    QRect area;
    Recovery recovery;
    bool cameraPass;
    GeometryMap mapping;
    bool cpuSensor=false;
    bool sameGains(const InputKey &b) const {
        return wb.x==b.wb.x && wb.y==b.wb.y && wb.z==b.wb.z;
    }
    bool sameSamples(const InputKey &b) const {
        return mapping==b.mapping && raster==b.raster && area==b.area &&
               cpuSensor==b.cpuSensor && recovery==b.recovery &&
               (recovery==Recovery::Off || sameGains(b));
    }
    bool operator==(const InputKey &b) const {
        return lamp==b.lamp && sameGains(b) && ev==b.ev && tint==b.tint &&
               sameSamples(b) && cameraPass==b.cameraPass;
    }
};
} // namespace

bool RawPhoto::pickNeutral(QPoint pos,Edit &e) const {
    // Work on the original linear camera channels. Neither the illuminant,
    // the current WB, recovery, profile or CAT may feed back into the pick.
    if(!QRect(QPoint(),size()).contains(pos))return false;
    Vec sum;
    int count=0;
    for(int y=pos.y()-2;y<=pos.y()+2;++y)for(int x=pos.x()-2;x<=pos.x()+2;++x) {
        if(x<0 || y<0 || x>=size().width() || y>=size().height())continue;
        bool clipped;
        const auto sample=camera(x,y,&clipped);
        if(clipped)return false;
        sum=sum+sample;++count;
    }
    if(!count)return false;
    const auto mean=sum*(1./count);
    return e.setNeutral(mean.x,mean.y,mean.z);
}

namespace {
// Area-average bilinear camera samples in linear light, before the nonlinear
// camera transform. Compute boundaries from absolute pixel indices to keep
// identical footprints across independently rendered strips.
struct Footprint {
    int first,last;
    double left,right;
    Footprint(int i,int source,int dest) {
        const qint64 lo=qint64(i)*source,hi=lo+source;
        first=int(lo/dest);
        last=int((hi-1)/dest);
        left=1.-double(lo%dest)/dest;
        right=double((hi-1)%dest+1)/dest;
    }
    double weight(int p) const {return p==first?left:p==last?right:1.;}
};
}

struct SceneBuffer {
    InputKey key;
    int width,height;
    std::vector<ScenePixel> reference;
    std::span<const ScenePixel> clean; // owned by reference or by the Metal AP1 buffer
    bool metalCamera=false,metalSensor=false,direct3dCamera=false,direct3dSensor=false;
    bool gpuCamera() const {return metalCamera || direct3dCamera;}
    QImage mask;
    mutable ToneCache toneCache;
#ifdef ORIGIN_D3D12
    std::shared_ptr<DirectImage> directSensor;
    mutable std::shared_ptr<DirectImage> direct;
#endif
#ifdef Q_OS_MACOS
    MetalPixels sensor;
    mutable std::shared_ptr<MetalInput> metal;
#endif
    double extended=0;
    int firstRow,rowCount;
    bool metalFilm=false,metalSpatial=false,direct3dSpatial=false,direct3dFilm=false;
    mutable std::optional<FilmKey> filmKey;
    mutable std::shared_ptr<const SceneBuffer> simulation;
    QVector<Sample> preFilm;

    void sampleFilmInput(std::span<const ScenePixel> pixels) {
        const size_t step=std::max<size_t>(1,(pixels.size()+32767)/32768);
        preFilm.reserve((pixels.size()+step-1)/step);
        for(size_t i=0;i<pixels.size();i+=step) {
            auto v=pixels[i].rgb();
            preFilm.append(Sample{0,{stops(v.x),stops(v.y),stops(v.z),stops(ap1xyz.b.dot(v))},{}});
        }
    }

    // Keep camera data immutable. The pre-curve histogram is sampled after
    // every upstream adjustment, before the film's own RGB and channel curves.
    SceneBuffer(const SceneBuffer &source,const SceneGrade &grade,const FilmPass &film,bool gpu)
        :key(source.key),width(source.width),height(source.height),metalCamera(source.metalCamera),
         metalSensor(source.metalSensor),direct3dCamera(source.direct3dCamera),direct3dSensor(source.direct3dSensor),
         mask(source.mask),extended(source.extended),
         firstRow(source.firstRow),rowCount(source.rowCount) {
        auto input=source.clean;
        bool needGrade=grade.needed();
#ifdef Q_OS_MACOS
        auto buffer=source.metal;
        if(gpu && buffer && needGrade) {
            auto gains=grade.spatialGains(source);
            if(!grade.spatial() || gains) {
                auto graded=gradeFilmInput(buffer,input.size(),grade.tone,grade.preCat,gains);
                if(graded.buffer) {
                    buffer=std::move(graded.buffer);
                    input=graded.pixels;
                    needGrade=false;
                    metalSpatial=bool(gains);
                }
            }
        }
#elif defined(ORIGIN_D3D12)
        if(gpu && source.direct && !qEnvironmentVariableIsSet("ORIGIN_FILM_CPU")) {
            auto gains=grade.directGains(source);
            if(!grade.spatial() || gains) {
                // Only the overview needs a copy of the pre-film histogram input.
                std::vector<ScenePixel> graded(needGrade && !source.preFilm.isEmpty()?input.size():0);
                reference.resize(input.size());
                direct=film.runDirect(source.direct,input,reference,needGrade?&grade.tone:nullptr,
                                      grade.preCat,gains,graded);
                if(direct) {
                    if(!source.preFilm.isEmpty())sampleFilmInput(needGrade?std::span<const ScenePixel>(graded):input);
                    direct3dFilm=true;
                    direct3dSpatial=bool(gains);
                    clean=reference;
                    return;
                }
            }
        }
        // A device-only strip has no CPU mirror. Signal failure to the
        // strip loop so it restarts the entire image on the CPU.
        if(input.empty())return;
#endif
        if(needGrade) {
            const auto gains=grade.detail(source);
            reference.resize(input.size());
            rows(height,[&](int y){
                for(int i=y*width;i<(y+1)*width;++i)
                    reference[i]=ScenePixel(grade.adjust(input[i],gains.empty()?1:gains[i]));
            });
            input=reference;
#ifdef Q_OS_MACOS
            buffer.reset();
#endif
        }
        if(!source.preFilm.isEmpty())sampleFilmInput(input);
#ifdef Q_OS_MACOS
        if(gpu && buffer) {
            auto result=film.run(buffer,input);
            if(result.buffer) {
                metal=std::move(result.buffer);
                clean=result.pixels;
                metalFilm=true;
                return;
            }
        }
#endif
        if(reference.empty())reference.resize(input.size());
        rows(height,[&](int y){
            for(int i=y*width;i<(y+1)*width;++i)
                reference[i]=ScenePixel(film.apply(input[i].rgb()));
        });
        clean=reference;
    }
    SceneBuffer(const RawPhoto &raw,const CameraTransform &convert,InputKey k,const SceneBuffer *previous,
                int first=0,int count=0)
        :key(k),width(k.area.width()),height(k.area.height()),firstRow(first),rowCount(count?count:height) {
        const size_t n=size_t(width)*height;
#ifdef Q_OS_MACOS
        if(k.cameraPass) {
            // Same raw photo, crop, sampling footprint and recovery inputs.
            // A lamp, exposure or tint change does not require demosaicing.
            const bool reuse=previous && previous->metalCamera && key.sameSamples(previous->key);
            if(reuse) {
                sensor=previous->sensor;
                metalSensor=previous->metalSensor;
                mask=previous->mask;
            } else {
                sensor=cameraInput(n);
                if(sensor.buffer) {
                    if(!k.cpuSensor)
                        metalSensor=sampleMetal(raw.source,raw,k.raster,k.area,k.recovery,convert.wb,sensor,mask,&k.mapping);
                    if(!metalSensor)sample(raw,convert,sensor.pixels,true);
                }
            }
            if(sensor.buffer) {
                auto ap1=cameraToLinear(sensor,convert.lamp,convert.multiplier,convert.tint,extended,
                                         convert.xyz,firstRow*width,rowCount*width);
                if(ap1.buffer) {
                    if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_TRACE"))
                        qInfo()<<"Metal camera"<<k.lamp<<k.area.size()<<(reuse?"cached RGB":"sampled RGB");
                    metalCamera=true;
                    metal=std::move(ap1.buffer);
                    clean=ap1.pixels;
                    return;
                }
                sensor={};metalSensor=false;
            }
        }
#elif defined(ORIGIN_D3D12)
        // Keep unbalanced camera samples for Profile EV, lamp and tint
        // changes. Recovery can depend on WB, accounted for by sameSamples.
        if(k.cameraPass && n<=directPixelLimit) {
            // Only the export loop supplies a row count. RGB strips need
            // just the extension count on the host until final packing.
            const bool strip=count>0;
            if(!strip || (convert.xyz && !directDoublePrecision()))reference.resize(n);
            if(previous && previous->directSensor && key.sameSamples(previous->key)) {
                directSensor=previous->directSensor;
                direct3dSensor=previous->direct3dSensor;
                mask=previous->mask;
            } else {
                if(!k.cpuSensor)
                    directSensor=sampleDirect(raw.source,raw,k.raster,k.area,k.recovery,convert.wb,
                                              mask,&k.mapping,{},!strip);
                if(strip && !directSensor)return;
                direct3dSensor=bool(directSensor);
                if(!directSensor)sample(raw,convert,reference,true);
            }
            direct=cameraDirect(directSensor,reference,convert.lamp,convert.multiplier,convert.tint,extended,{},
                                convert.xyz,firstRow*width,rowCount*width);
            if(direct) {
                direct3dCamera=true;
                clean=reference;
                return;
            }
            directSensor.reset();direct3dSensor=false;
            if(strip)return;
        }
#endif
        // Fallback uses the original double-precision sensor and profile path.
        reference.resize(n);
        sample(raw,convert,reference,false);
        clean=reference;
    }
    struct Sampler {
        const RawPhoto &raw;
        const CameraTransform &convert;
        const InputKey &k;
        bool direct,quarter;
        Projection projection{};
        double norm;
        std::vector<Footprint> columns;
        Sampler(const RawPhoto &r,const CameraTransform &c,const InputKey &key):raw(r),convert(c),k(key) {
            const auto native=k.mapping.frame.size();
            direct=k.raster==native;
            quarter=4*k.raster==native;
            if(k.mapping.warped())projection=Projection::make(k.mapping,k.raster);
            else if(!direct && !quarter) {
                columns.reserve(k.area.width());
                for(int x=k.area.left();x<=k.area.right();x++)columns.emplace_back(x,native.width(),k.raster.width());
            }
            norm=(double(k.raster.width())/native.width())*(double(k.raster.height())/native.height());
        }
        Vec read(int x,int y,bool &hit) const {
            const auto point=k.mapping.unrotate(x,y);
            return convert.read(point.x(),point.y(),hit);
        }
        Vec at(int x,int gy,const Footprint &vertical,bool &hit) const {
            const int gx=x+k.area.x();
            Vec sensor;
            const int ox=k.mapping.frame.x(),oy=k.mapping.frame.y();
            if(k.mapping.warped()) {
                const auto &m=projection;
                for(int j=0;j<m.ny;j++)for(int i=0;i<m.nx;i++) {
                    const auto u=projected(gx,gy,i,j,m,true),v=projected(gx,gy,i,j,m,false);
                    for(int dy=0;dy<v.n;dy++)for(int dx=0;dx<u.n;dx++) {
                        const double weight=u.weights[dx]*v.weights[dy];
                        if(weight==0)continue;
                        const int sx=std::clamp(u.from+dx,0,k.mapping.source.width()-1);
                        const int sy=std::clamp(v.from+dy,0,k.mapping.source.height()-1);
                        sensor=sensor+read(sx,sy,hit)*weight;
                    }
                }
                return sensor*(1./(m.nx*m.ny));
            }
            if(direct)sensor=read(ox+gx,oy+gy,hit);
            else if(!quarter) {
                const auto &horizontal=columns[x];
                for(int v=vertical.first;v<=vertical.last;++v) {
                    Vec row;
                    for(int u=horizontal.first;u<=horizontal.last;++u)
                        row=row+read(ox+u,oy+v,hit)*horizontal.weight(u);
                    sensor=sensor+row*vertical.weight(v);
                }
                sensor=sensor*norm;
            } else if(raw.linear) {
                for(int v=4*gy;v<4*gy+4;++v)for(int u=4*gx;u<4*gx+4;++u)
                    sensor=sensor+read(ox+u,oy+v,hit);
                sensor=sensor*(1./16);
            } else {
                // Average one R, two greens and one B per CFA cell, in linear light.
                // Sensor flag union stays independent of either gain.
                for(int dy=0;dy<4;++dy)for(int dx=0;dx<4;++dx) {
                    const auto point=k.mapping.unrotate(ox+4*gx+dx,oy+4*gy+dy);
                    int u=point.x(),v=point.y();
                    if(raw.orientation>=5)std::swap(u,v);
                    if(raw.orientation&1)u=raw.crop.width()-1-u;
                    if(raw.orientation&2)v=raw.crop.height()-1-v;
                    u+=raw.crop.x();v+=raw.crop.y();
                    const int i=v*raw.sensorSize.width()+u,site=2*(v&1)+(u&1);
                    const int c=raw.channels[site];
                    if(raw.flags[i] && k.recovery!=Recovery::Off) {
                        // Keep the same CFA footprint and trusted sites as Off.
                        sensor[c]+=convert.read(point.x(),point.y(),hit)[c]*raw.normalizer;
                    } else {
                        hit|=raw.flags[i]!=0;
                        sensor[c]+=double(raw.pixels[i])-raw.black[site];
                    }
                }
                sensor=sensor*Vec{.25,.125,.25}*(1/raw.normalizer);
            }
            return sensor;
        }
    };
    void sample(const RawPhoto &raw,const CameraTransform &convert,std::span<ScenePixel> dest,bool sensorOnly) {
        const auto &k=key;
        mask=QImage(width,height,QImage::Format_Grayscale8);
        if(mask.isNull())fail("Could not allocate sensor mask.");
        auto *start=mask.bits();
        const auto pitch=mask.bytesPerLine();
        const Sampler sampler(raw,convert,key);
        std::atomic_int count=0;
        rows(height,[&](int y){
            int tally=0;
            auto *line=start+y*pitch;
            const int gy=y+k.area.y();
            const Footprint vertical(gy,k.mapping.frame.height(),k.raster.height());
            for(int x=0;x<width;++x) {
                bool hit=false,extended;
                Vec sensor=sampler.at(x,gy,vertical,hit);
                if(sensorOnly)dest[y*width+x]=ScenePixel(sensor);
                else {
                    dest[y*width+x]=convert(sensor,extended);
                    tally+=extended;
                }
                line[x]=hit?255:0;
            }
            if(y>=firstRow && y<firstRow+rowCount)count+=tally;
        });
        extended=double(count)/(width*rowCount);
    }
};
#ifdef Q_OS_MACOS
std::shared_ptr<MetalInput> SceneGrade::spatialGains(const SceneBuffer &scene) const {
    if(!spatial() || !scene.metalCamera || !scene.metal || qEnvironmentVariableIsSet("ORIGIN_SPATIAL_CPU"))return {};
    const int length=std::max(scene.key.raster.width(),scene.key.raster.height());
    return spatialMetal(scene.metal,scene.width,scene.height,length,tone,localTone,equalizer);
}
#elif defined(ORIGIN_D3D12)
std::shared_ptr<DirectImage> SceneGrade::directGains(const SceneBuffer &scene) const {
    if(!spatial() || !scene.direct3dCamera || !scene.direct || qEnvironmentVariableIsSet("ORIGIN_SPATIAL_CPU"))return {};
    const int length=std::max(scene.key.raster.width(),scene.key.raster.height());
    return spatialDirect(scene.direct,scene.width,scene.height,length,tone,localTone,equalizer);
}
#endif

bool Output::preview(const RawPhoto &raw,const Catalog &catalog,const SceneBuffer &scene,bool &filtered,QRect area,
                     Rendered &image,SkinView monitor,QPoint dest,int sx,int sy,Frame *overview) const {
#ifdef Q_OS_MACOS
    std::vector<float> gains;
    auto gpuGains=spatialGains(scene);
    if(spatial() && !gpuGains)gains=detail(scene);
    filtered=scene.metalSpatial || bool(gpuGains);
    const PreviewPass pass{scene.clean,gains,gpuGains,scene.width,area,edit,tone,postCat,levels,
                           target,sx,sy,overview,monitor,&image.skin,&image.edr};
    return renderMetal(scene.metal,pass,image.pixels,dest);
#elif defined(ORIGIN_D3D12)
    if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU"))return false;
    auto spatialPlane=directGains(scene);
    auto gains=spatialPlane?std::vector<float>{}:detail(scene);
    filtered=scene.direct3dSpatial || bool(spatialPlane);
    PreviewPass pass{scene.clean,gains,{},scene.width,area,edit,tone,postCat,levels,
                     target,sx,sy,overview,monitor,&image.skin};
    pass.directGains=spatialPlane;
    std::vector<int> recheck;
    if(!renderDirect(scene.direct,pass,image.pixels,dest,recheck))return false;
    if(!overview || recheck.empty())return true;
    // Recheck only ill-conditioned log scope samples. Include the camera
    // transform when its rounding could be amplified by a signed CAT sum.
    // A film print is already in AP1 and must retain the simulation.
    std::optional<CameraTransform> camera;
    std::optional<SceneBuffer::Sampler> sampler;
    if(scene.direct3dCamera && !edit.film.enabled) {
        camera.emplace(raw,edit,catalog);
        sampler.emplace(raw,*camera,scene.key);
    }
    if(spatialPlane)gains=detail(scene);
    for(int j:recheck) {
        const int x=area.x()+j%overview->sampleColumns*sx;
        const int y=area.y()+j/overview->sampleColumns*sy;
        const int i=y*scene.width+x;
        auto input=scene.clean[i];
        if(sampler) {
            bool hit=false,extended;
            const Footprint row(y,scene.key.mapping.frame.height(),scene.key.raster.height());
            input=(*camera)(sampler->at(x,y,row,hit),extended);
        }
        const auto v=this->scene(input,gains.empty()?1:gains[i]);
        overview->samples[j].scene={stops(v.x),stops(v.y),stops(v.z),stops(ap1xyz.b.dot(v))};
    }
    return true;
#else
    return false;
#endif
}

std::vector<float> SceneGrade::detail(const SceneBuffer &scene) const {
    if(!spatial())return {};
    std::vector<float> y(equalizer.enabled?scene.clean.size():0);
    std::vector<float> stops(localTone.enabled()?scene.clean.size():0);
    rows(scene.height,[&](int row){
        for(int x=0;x<scene.width;++x) {
            int i=row*scene.width+x;
            const auto rgb=scene.clean[i].rgb();
            if(!y.empty())y[i]=float(ap1xyz.b.dot(rgb));
            if(localTone.enabled())stops[i]=tone.maskStops(rgb,ap1xyz.b);
        }
    });
    int length=std::max(scene.key.raster.width(),scene.key.raster.height());
    auto gains=y.empty()?std::vector<float>{}:equalizer.gains(std::move(y),scene.width,scene.height,length);
    localTone.apply(stops,scene.width,scene.height,gains,&scene.toneCache,length);
    return gains;
}
void RawPhoto::clearCache() const {
    QMutexLocker guard(&cacheLock);
    cache.reset();regionCache.reset();analysisCache.reset();analyzed.reset();
#if defined(Q_OS_MACOS) || defined(ORIGIN_D3D12)
    source.reset();
#endif
}

std::shared_ptr<const SceneBuffer> RawPhoto::sceneBuffer(const Edit &edit,const Catalog &catalog,
                                                        QSize raster,QRect area,RenderMode mode,bool analysis) const {
    const CameraTransform convert(*this,edit,catalog);
    const bool partial=!area.isEmpty();
    const QRect all(QPoint(),raster);
    if(!partial)area=all;
    const auto mapping=edit.geometry.map(size());
    if(raster.isEmpty() || raster.width()>mapping.frame.width() || raster.height()>mapping.frame.height() || !all.contains(area))
        fail("Invalid preview dimensions.");
    bool cameraPass=false;
#if defined(Q_OS_MACOS) || defined(ORIGIN_D3D12)
    cameraPass=mode==RenderMode::Preview && !qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU")
               && !qEnvironmentVariableIsSet("ORIGIN_PROFILE_CPU");
#endif
    const InputKey key{edit.lamp,convert.wb,edit.values["place"],edit.values["rawTint"],
                       raster,area,convert.recovery,cameraPass,mapping,
                       cameraPass && qEnvironmentVariableIsSet("ORIGIN_SENSOR_CPU")};
    QMutexLocker guard(&cacheLock);
    auto &slot=analysis?analysisCache:partial?regionCache:cache;
    if(!slot || !(slot->key==key)) {
        auto camera=[&](const SceneBuffer *previous) {
            auto frame=std::make_shared<SceneBuffer>(*this,convert,key,previous);
            if(!analysis && !partial)frame->sampleFilmInput(frame->clean);
            return frame;
        };
        // Exports can read a CPU reference without evicting the interactive buffers.
        if(!cameraPass && slot && slot->gpuCamera()) {
            auto cpu=camera(nullptr);
            if(!edit.film.enabled)return cpu;
            return std::make_shared<SceneBuffer>(*cpu,SceneGrade(edit,catalog),FilmPass(FilmKey(edit)),false);
        }
        if(slot && (!cameraPass || !key.sameSamples(slot->key)))slot.reset();
        slot=camera(slot.get());
    }
    if(!edit.film.enabled)return slot;
    const FilmKey film(edit);
    if(!slot->simulation || slot->filmKey!=film) {
        slot->simulation=std::make_shared<SceneBuffer>(*slot,SceneGrade(edit,catalog),FilmPass(film),cameraPass);
        slot->filmKey=film;
    }
    return slot->simulation;
}

AutoLevels RawPhoto::autoLevels(const Edit &edit,const Catalog &catalog,int target,bool *accelerated) const {
    if(edit.autoCurve==AutoCurve::Off)return {};
    // All effective curves affect endpoint selection, including Display.
    bool preview=false;
#if defined(Q_OS_MACOS) || defined(ORIGIN_D3D12)
    preview=accelerated && !qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU") &&
            !qEnvironmentVariableIsSet("ORIGIN_AUTO_CPU");
#endif
    {
        QMutexLocker guard(&cacheLock);
        if(analyzed && *analyzed==edit && analyzedTarget==target && preview==analysisPreview) {
            if(accelerated)*accelerated=analysisGpu;
            return endpoints;
        }
    }
    // Analyze one fixed whole-photo grid. With film, the cached print already
    // includes its spatial grade. Otherwise spatial corrections still need
    // the reference neighborhood before we can rank the display samples.
    auto grid=outputSize(edit);
    if(std::max(grid.width(),grid.height())>2048)grid=(grid/4).expandedTo({1,1});
    const Output output(edit,catalog,target);
    auto mode=preview && !output.spatial()?RenderMode::Preview:RenderMode::Reference;
    auto clean=sceneBuffer(edit,catalog,grid,{},mode,true);
    auto gains=output.detail(*clean);
    const int population=int(clean->clean.size());
    std::vector<unsigned> selected;
    bool tails=false;
#if defined(Q_OS_MACOS) || defined(ORIGIN_D3D12)
    if(preview) {
        const PreviewPass pass{clean->clean,gains,{},clean->width,QRect(QPoint(),grid),edit,
                               output.tone,output.postCat,output.levels,target,0,0,nullptr};
#ifdef ORIGIN_D3D12
        tails=autoCandidatesDirect(clean->direct,pass,selected);
#else
        tails=autoCandidates(clean->metal,pass,selected);
#endif
        if(!tails && clean->gpuCamera()) {
            clean=sceneBuffer(edit,catalog,grid,{},RenderMode::Reference,true);
            gains=output.detail(*clean);
        }
    }
#endif
    // The rank pass returns both tails plus a guard band. Evaluate those
    // samples in original raster order for exact fractional luma ties.
    const CameraTransform convert(*this,edit,catalog);
    const SceneBuffer::Sampler sampler(*this,convert,clean->key);
    const int count=tails?int(selected.size()):population;
    std::vector<ScenePixel> codes(count);
    rows((count+255)/256,[&](int block){
        for(int j=block*256;j<std::min(count,(block+1)*256);j++) {
            const int i=tails?int(selected[j]):j;
            auto rgb=clean->clean[i];
            // Film candidates are already in post-simulation AP1. Replacing
            // them with a camera-only resample would drop the look.
            if(clean->gpuCamera() && !edit.film.enabled) {
                bool hit=false,extended;
                const int y=i/grid.width();
                const Footprint row(y,clean->key.mapping.frame.height(),grid.height());
                rgb=convert(sampler.at(i%grid.width(),y,row,hit),extended);
            }
            auto ap1=output.scene(rgb,gains.empty()?1:gains[i]);
            codes[j]=ScenePixel(output.beforeAuto(ap1));
        }
    });
    AutoHistogram histogram(edit.autoCurve,target);
    for(const auto &p:codes)histogram.add(p.rgb());
    QMutexLocker guard(&cacheLock);
    analyzed=edit;analyzedTarget=target;
    analysisPreview=preview;analysisGpu=tails;
    if(accelerated)*accelerated=tails;
    endpoints=histogram.levels(population);
    return endpoints;
}

// The inexpensive import thumbnail stays independent of the viewer's size.
Frame RawPhoto::render(const Edit &edit,const Catalog &catalog,int target,bool full,RenderMode mode) const {
    const auto native=outputSize(edit);
    return renderFit(edit,catalog,target,full?native:QSize((native.width()+3)/4,(native.height()+3)/4),mode);
}

namespace {
void allocateEDR(Rendered &image,int target) {
    if(target!=hdr::Target)return;
    image.edr=QImage(image.pixels.size(),QImage::Format_RGBA16FPx4);
    if(image.edr.isNull())fail("Could not allocate the HDR preview.");
}

// The float image feeds Metal presentation. Qt uses the SDR proof for
// thumbnails, overlays and systems without an extended-range surface.
Vec writeEDR(qfloat16 *dst,Vec code,float *luma=nullptr) {
    const auto linear=hdr::linear2020(code);
    if(luma)*luma=hdr::signal(hdr::y2020(linear));
    Vec relative=hdr::p3(linear);
    for(int c=0;c<3;c++) {
        relative[c]=std::clamp(relative[c],0.,double(hdr::peak()))/hdr::white();
        dst[c]=qfloat16(float(relative[c]));
    }
    dst[3]=qfloat16(1.f);
    return hdr::proof(relative);
}
}

Frame RawPhoto::renderFit(const Edit &stored,const Catalog &catalog,int target,QSize raster,RenderMode mode,SkinView monitor) const {
    const auto edit=catalog.effective(stored);
    Output output(edit,catalog,target);
    Frame frame;
#ifdef ORIGIN_D3D12
    auto &gpuAuto=frame.direct3dAuto;
#else
    auto &gpuAuto=frame.metalAuto;
#endif
    output.levels=autoLevels(edit,catalog,target,mode==RenderMode::Preview?&gpuAuto:nullptr);
    const auto clean=sceneBuffer(edit,catalog,raster,{},mode);
    const int w=clean->width,h=clean->height;
    frame.levels=output.levels;
    frame.extensionFraction=clean->extended;frame.sensorMask=clean->mask;
    frame.monitor=monitor;
    if(monitor!=SkinView::Off) {
        frame.skin=QImage(w,h,QImage::Format_RGB32);
        if(frame.skin.isNull())fail("Could not allocate skin monitor preview.");
    }
    frame.pixels=QImage(w,h,QImage::Format_ARGB32);
    if(frame.pixels.isNull())fail("Could not allocate RAW preview.");
    allocateEDR(frame,target);
    frame.pixels.setColorSpace(targetSpace(target));
    const int sx=std::max(1,(w+1799)/1800),sy=std::max(1,(h+749)/750);
    const int cols=(w+sx-1)/sx;
    frame.sampleColumns=cols;
    if(mode==RenderMode::Preview) {
        bool filtered=false;
        const bool accelerated=output.preview(*this,catalog,*clean,filtered,frame.pixels.rect(),frame,monitor,{},sx,sy,&frame);
#ifdef ORIGIN_D3D12
        frame.direct3d=accelerated;
        frame.direct3dSpatial=accelerated && filtered;
#else
        frame.metal=accelerated;
        frame.metalSpatial=accelerated && filtered;
#endif
    }
    if(clean->gpuCamera() && !frame.gpuPreview())
        return renderFit(edit,catalog,target,raster,RenderMode::Reference,monitor);
    frame.direct3dCamera=clean->direct3dCamera;
    frame.direct3dSensor=clean->direct3dSensor;
    frame.metalCamera=clean->metalCamera;
    frame.metalSensor=clean->metalSensor;
    frame.metalFilm=clean->metalFilm;
    frame.direct3dFilm=clean->direct3dFilm;
    frame.preFilm=clean->preFilm;
    const auto gains=frame.gpuPreview()?std::vector<float>{}:output.detail(*clean);
    if(!frame.gpuPreview())frame.samples.resize(cols*((h+sy-1)/sy));
    auto *trace=frame.samples.data();
    auto *overlay=reinterpret_cast<QRgb *>(frame.skin.bits());
    auto *edr=reinterpret_cast<qfloat16 *>(frame.edr.bits());
    auto *start=frame.pixels.bits();const auto pitch=frame.pixels.bytesPerLine();
    if(!frame.gpuPreview())rows(h,[&](int y){
        auto *line=reinterpret_cast<QRgb *>(start+y*pitch);
        for(int x=0;x<w;++x) {
            const auto ap1=output.scene(clean->clean[y*w+x],gains.empty()?1:gains[y*w+x]);
            const auto rgb=output.display(ap1);
            float luminance=0;
            const auto proof=edr?writeEDR(edr+4*(y*w+x),rgb,&luminance):rgb;
            line[x]=qRgb(qRound(255*proof.x),qRound(255*proof.y),qRound(255*proof.z));
            if(overlay)overlay[y*w+x]=monitorPixel(monitor,ap1,rgb);
            if(y%sy==0 && x%sx==0) {
                const auto luma=target?Vec{.22897,.69174,.07929}:Vec{.2126,.7152,.0722};
                trace[(y/sy)*cols+x/sx]={(x+.5f)/w,
                    {stops(ap1.x),stops(ap1.y),stops(ap1.z),stops(ap1xyz.b.dot(ap1))},
                    {float(rgb.x),float(rgb.y),float(rgb.z),edr?luminance:float(luma.dot(rgb))}};
            }
        }
    });
    frame.screen=forCanvas(frame.pixels);
    return frame;
}

// Reuse overlap in output coordinates. Only the missing strips and their
// filter support need camera conversion. Neither a clip overlay nor a scope
// is ever baked into these pixels.
void RawPhoto::refine(Frame &frame,const Edit &stored,const Catalog &catalog,int target,Viewport view) const {
    const auto edit=catalog.effective(stored);
    frame.newPixels=0;
    if(view==frame.viewport)return;
    if(view.area.isEmpty()) {frame.detail={};frame.viewport={};return;}
    const QRect all(QPoint(),view.raster);
    if(!all.contains(view.area) || view.raster.expandedTo(outputSize(edit))!=outputSize(edit))fail("Invalid zoom region.");
    Output output(edit,catalog,target);
    output.levels=frame.levels;
    const int length=std::max(view.raster.width(),view.raster.height());
    const SceneGrade grade(edit,catalog);
    const int stride=grade.equalizer.alignment(length);
    // Two samples per reduction and one per expansion in pyramid coordinates.
    const int pad=std::max(grade.localTone.padding(length),3*(stride-1));
    Rendered tile;
    tile.pixels=QImage(view.area.size(),QImage::Format_ARGB32);
    if(frame.monitor!=SkinView::Off) {
        tile.skin=QImage(view.area.size(),QImage::Format_RGB32);
        if(tile.skin.isNull())fail("Could not allocate skin monitor tile.");
    }
    tile.sensorMask=QImage(view.area.size(),QImage::Format_Grayscale8);
    if(tile.pixels.isNull() || tile.sensorMask.isNull())fail("Could not allocate zoom tile.");
    allocateEDR(tile,target);
    tile.pixels.setColorSpace(targetSpace(target));
    tile.direct3d=frame.direct3d;
    tile.direct3dCamera=frame.direct3dCamera;
    tile.direct3dSensor=frame.direct3dSensor;
    tile.metal=frame.metal;
    tile.metalCamera=frame.metalCamera;
    tile.metalSensor=frame.metalSensor;
    tile.direct3dSpatial=grade.spatial() && frame.direct3d;
    tile.metalSpatial=grade.spatial() && frame.metal;
    tile.metalFilm=frame.metalFilm;
    tile.direct3dFilm=frame.direct3dFilm;
    QRegion missing(view.area);
    const auto old=frame.viewport;
    if(old.raster==view.raster && old.area.intersects(view.area)) {
        const auto overlap=view.area.intersected(old.area);
        const auto offset=old.area.topLeft()-view.area.topLeft();
        QPainter(&tile.pixels).drawImage(offset,frame.detail.pixels);
        if(!tile.edr.isNull()) {
            const auto dest=overlap.topLeft()-view.area.topLeft(),src=overlap.topLeft()-old.area.topLeft();
            for(int y=0;y<overlap.height();y++)
                std::memcpy(tile.edr.scanLine(y+dest.y())+8*dest.x(),
                            frame.detail.edr.constScanLine(y+src.y())+8*src.x(),8*overlap.width());
        }
        QPainter(&tile.sensorMask).drawImage(offset,frame.detail.sensorMask);
        if(!tile.skin.isNull())QPainter(&tile.skin).drawImage(offset,frame.detail.skin);
        missing-=overlap;
        tile.direct3d=tile.direct3d && frame.detail.direct3d;
        tile.direct3dCamera=tile.direct3dCamera && frame.detail.direct3dCamera;
        tile.direct3dSensor=tile.direct3dSensor && frame.detail.direct3dSensor;
        tile.metal=tile.metal && frame.detail.metal;
        tile.metalCamera=tile.metalCamera && frame.detail.metalCamera;
        tile.metalSensor=tile.metalSensor && frame.detail.metalSensor;
        tile.metalFilm=tile.metalFilm && frame.detail.metalFilm;
        tile.direct3dFilm=tile.direct3dFilm && frame.detail.direct3dFilm;
        tile.direct3dSpatial=tile.direct3dSpatial && frame.detail.direct3dSpatial;
        tile.metalSpatial=tile.metalSpatial && frame.detail.metalSpatial;
    }
    auto *overlay=reinterpret_cast<QRgb *>(tile.skin.bits());
    auto *edr=reinterpret_cast<qfloat16 *>(tile.edr.bits());
    auto *dst=tile.pixels.bits(),*mask=tile.sensorMask.bits();
    const auto pitch=tile.pixels.bytesPerLine(),maskPitch=tile.sensorMask.bytesPerLine();
    for(const QRect &part:missing) {
        auto halo=part.adjusted(-pad,-pad,pad,pad).intersected(all);
        halo.setLeft(halo.left()/stride*stride);
        halo.setTop(halo.top()/stride*stride);
        auto clean=sceneBuffer(edit,catalog,view.raster,halo,
                               tile.gpuCamera()?RenderMode::Preview:RenderMode::Reference);
        tile.direct3dCamera=tile.direct3dCamera && clean->direct3dCamera;
        tile.direct3dSensor=tile.direct3dSensor && clean->direct3dSensor;
        tile.metalCamera=tile.metalCamera && clean->metalCamera;
        tile.metalSensor=tile.metalSensor && clean->metalSensor;
        tile.metalFilm=tile.metalFilm && clean->metalFilm;
        tile.direct3dFilm=tile.direct3dFilm && clean->direct3dFilm;
        frame.newPixels+=part.width()*part.height();
        const auto src=part.translated(-halo.topLeft());
        const auto dest=part.topLeft()-view.area.topLeft();
        bool filtered=false;
        if(tile.gpuPreview() && output.preview(*this,catalog,*clean,filtered,src,tile,frame.monitor,dest)) {
            tile.direct3dSpatial=tile.direct3dSpatial && filtered;
            tile.metalSpatial=tile.metalSpatial && filtered;
            for(int y=0;y<part.height();++y)
                std::memcpy(tile.sensorMask.scanLine(dest.y()+y)+dest.x(),
                            clean->mask.constScanLine(src.y()+y)+src.x(),part.width());
            continue;
        }
        if(clean->gpuCamera()) {
            clean=sceneBuffer(edit,catalog,view.raster,halo);
        }
        auto gains=output.detail(*clean);
        tile.direct3d=tile.direct3dCamera=tile.direct3dSensor=tile.direct3dSpatial=tile.direct3dFilm=false;
        tile.metal=tile.metalCamera=tile.metalSpatial=tile.metalFilm=tile.metalSensor=false;
        rows(part.height(),[&](int dy){
            const int y=part.y()+dy,row=y-view.area.y();
            auto *line=reinterpret_cast<QRgb *>(dst+row*pitch);
            auto *bits=mask+row*maskPitch;
            const auto *sourceMask=clean->mask.constScanLine(y-halo.y());
            for(int x=part.left();x<=part.right();++x) {
                const int i=(y-halo.y())*clean->width+x-halo.x(),j=x-view.area.x();
                auto ap1=output.scene(clean->clean[i],gains.empty()?1:gains[i]);
                auto rgb=output.display(ap1);
                const auto proof=edr?writeEDR(edr+4*(row*view.area.width()+j),rgb):rgb;
                line[j]=qRgb(qRound(proof.x*255),qRound(proof.y*255),qRound(proof.z*255));
                if(overlay)overlay[row*view.area.width()+j]=monitorPixel(frame.monitor,ap1,rgb);
                bits[j]=sourceMask[x-halo.x()];
            }
        });
    }
    tile.screen=forCanvas(tile.pixels);
    frame.detail=std::move(tile);
    frame.viewport=view;
}

void PublishSource::allocate(QSize extent,int space,bool useGpu) {
    size=extent;
    target=space;
    const size_t count=size_t(size.width())*size.height();
    gpu.reset();
#ifdef ORIGIN_D3D12
    direct.reset();
#elif defined(Q_OS_MACOS)
    if(useGpu) {
        auto shared=cameraInput(count);
        if(shared.buffer) {
            gpu=shared.buffer;
            signal=shared.pixels;
            return;
        }
    }
#endif
    storage.resize(count);
    signal=storage;
}

void PublishSource::fromGallery(const Frame &frame,int space,bool useGpu) {
    // Gallery examples are already smaller than the smallest Fit preset.
    allocate(frame.pixels.size(),space,useGpu);
#ifdef ORIGIN_D3D12
    accelerated=useGpu;
#else
    accelerated=bool(gpu);
#endif
    scene=frame;
    auto samples=frame.scopeValues();
    if(samples.size()!=signal.size())fail("Missing image samples for Publish.");
    for(size_t i=0;i<signal.size();++i) {
        const auto &v=samples[i].display;
        signal[i]=ScenePixel({v[0],v[1],v[2]});
    }
}

PublishParams PublishSource::params(const Edit &edit) const {
    auto strength=[&](const char *id,int initial=100) {
        return float(std::clamp(edit.values.value(id,initial),0.,100.)*.01);
    };
    PublishParams p{size.width(),size.height(),target,0,step,0,strength("pubHigh"),strength("pubLight"),
                    strength("pubDark"),strength("pubTexture"),strength("pubGlobal",50)};
    if(edit.bypassed.contains("publish") || !(p.high || p.light || p.dark || p.textureStrength))p.amount=0;
    return p;
}

namespace {
template<class Write> void publishCpu(const ScenePixel *src,PublishParams p,Write write) {
    std::vector<float> mask;
    if(p.amount) {
        mask.resize(size_t(p.width)*p.height);
        rows(p.height,[&](int y){
            for(int x=0;x<p.width;++x)mask[y*p.width+x]=pubEdge(src,p,x,y);
        });
    }
    rows(p.height,[&](int y){
        for(int x=0;x<p.width;++x)write(x,y,pubSharpen(src,mask.data(),p,x,y));
    });
}
}

bool PublishSource::pack(const Edit &edit,int bits,QByteArray &dest) const {
    auto p=params(edit);
    p.bits=bits;
#ifdef Q_OS_MACOS
    if(accelerated)return publishMetal(*this,p,nullptr,&dest);
#elif defined(ORIGIN_D3D12)
    if(accelerated)return publishDirect(*this,p,nullptr,&dest);
#endif
    auto *out=reinterpret_cast<uchar *>(dest.data());
    publishCpu(signal.data(),p,[&](int x,int y,Vec rgb){
        if(target==hdr::Target)rgb=rgb*hdr::peakCode();
        for(int c=0;c<3;++c) {
            int k=3*(y*p.width+x)+c;
            auto value=qRound(std::clamp(rgb[c],0.,1.)*((1<<bits)-1));
            if(bits>8)qToLittleEndian<quint16>(value,out+2*k);
            else out[k]=uchar(value);
        }
    });
    return true;
}

Frame PublishSource::preview(const Edit &edit,SkinView monitor,bool before) const {
    auto p=params(edit);
    if(before)p.amount=0;
    p.monitor=int(monitor);
    Frame frame;
    frame.sampleColumns=(p.width+step-1)/step;
    frame.monitor=monitor;
    frame.levels=scene.levels;
    frame.extensionFraction=scene.extensionFraction;
    auto trace=scene.scopeValues();
    if(trace.size()!=size_t(frame.sampleColumns)*((p.height+step-1)/step))fail("Invalid Publish scope dimensions.");
    frame.pixels=QImage(size,QImage::Format_ARGB32);
    if(frame.pixels.isNull())fail("Could not allocate the Publish preview.");
    frame.pixels.setColorSpace(targetSpace(target));
    allocateEDR(frame,target);
    if(monitor!=SkinView::Off) {
        frame.skin=QImage(size,QImage::Format_RGB32);
        if(frame.skin.isNull())fail("Could not allocate the skin preview.");
    }
#ifdef Q_OS_MACOS
    frame.metal=accelerated && publishMetal(*this,p,&frame,nullptr);
#endif
    if(!frame.metal) {
        frame.samples=QVector<Sample>(trace.begin(),trace.end());
        auto *samples=frame.samples.data();
        auto *pixels=reinterpret_cast<QRgb *>(frame.pixels.bits());
        auto *edr=reinterpret_cast<qfloat16 *>(frame.edr.bits());
        auto *skin=reinterpret_cast<QRgb *>(frame.skin.bits());
        const auto weights=target?Vec{.22897,.69174,.07929}:Vec{.2126,.7152,.0722};
        auto write=[&](int x,int y,Vec rgb){
            const int i=y*p.width+x,j=(y/step)*frame.sampleColumns+x/step;
            float luma=weights.dot(rgb);
            const auto proof=edr?writeEDR(edr+4*i,rgb,&luma):rgb;
            pixels[i]=qRgb(qRound(255*proof.x),qRound(255*proof.y),qRound(255*proof.z));
            if(skin) {
                const auto &s=trace[j].scene;
                const auto v=monitor==SkinView::Scene?Vec{s[0],s[1],s[2]}:rgb;
                skin[i]=skinPixel(v.x,v.y,v.z,skinY(rgb.x,rgb.y,rgb.z),monitor==SkinView::Scene);
            }
            if(x%step==0 && y%step==0) {
                samples[j].x=(x+.5f)/p.width;
                samples[j].display={float(rgb.x),float(rgb.y),float(rgb.z),luma};
            }
        };
#ifdef ORIGIN_D3D12
        std::vector<ScenePixel> result(accelerated?signal.size():0);
        if(accelerated && publishDirect(*this,p,result.data(),nullptr)) {
            frame.direct3d=true;
            rows(p.height,[&](int y) {
                for(int x=0;x<p.width;++x)write(x,y,result[y*p.width+x].rgb());
            });
        } else
#endif
        publishCpu(signal.data(),p,write);
    }
    frame.screen=forCanvas(frame.pixels);
    return frame;
}

void RawPhoto::preparePublish(PublishSource &base,const Catalog &catalog,int target,int edge) const {
    ExportOptions o;
    o.longEdge=edge;
    o.gpu=!qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU");
    developOutput({},base.grade,catalog,target,o,&base);
    // Scene scopes describe the grade upstream of output sharpening. Keep
    // their regular low-resolution sample grid, independent of zoom.
    int w=base.size.width(),h=base.size.height();
    base.step=std::max({1,(w+1799)/1800,(h+749)/750});
    QSize grid((w+base.step-1)/base.step,(h+base.step-1)/base.step);
    base.scene=renderFit(base.grade,catalog,target,grid,base.accelerated?RenderMode::Preview:RenderMode::Reference);
}

QJsonObject RawPhoto::exportImage(const QString &dest,const Edit &stored,const Catalog &catalog,
                                  int target,const ExportOptions &options) const {
    return developOutput(dest,stored,catalog,target,options,nullptr);
}

// Use full-width strips in native coordinates. Both processors use the same
// border support and EQ phase as a 100% view, independent of its position.
QJsonObject RawPhoto::developOutput(const QString &dest,const Edit &stored,const Catalog &catalog,
                                    int target,const ExportOptions &options,PublishSource *preview) const {
    // A floating preview doesn't need an encoder, even on HDR displays.
    options.validate(preview?0:target);
    const auto edit=catalog.effective(stored);
    if(!preview && (QFileInfo(dest)==QFileInfo(path) || QFileInfo(dest).isSymLink()))
        fail("Choose a different path to protect the source.");
    const bool xyz=options.format==FileFormat::Dng;
    const bool sceneOutput=options.scene(),exr=options.format==FileFormat::Exr;
    // Keep the selected camera transform, recovery and framing. Only the
    // downstream grade is neutralized, identically on CPU, Metal and D3D.
    const bool conversionOnly=sceneOutput && !options.withCorrections;
    const Edit &gradeEdit=conversionOnly?catalog.defaults:edit;
    const bool recipe=options.format==FileFormat::Recipe;
    if(xyz && QFileInfo::exists(dest))fail("Choose a new DNG filename to protect existing RAW files.");
    if(!preview && !recipe && !xyz)checkExportRecord(dest);
    const auto mapping=edit.geometry.map(size());
    const auto native=mapping.frame.size();
    const int w=native.width(),h=native.height(),bits=options.bits();
    if(w<=0 || h<=0 || qint64(w)*h>std::numeric_limits<int>::max())fail("Image dimensions exceed the export limit.");
    const QSize destSize=options.fittedSize(native);
    const int dw=destSize.width(),dh=destSize.height();
    const qsizetype n=qsizetype(dw)*dh;
    std::optional<FitPlan> fit;
    if(destSize!=native)fit.emplace(native,destSize);
    auto report=metadata(edit);
    report["width"]=dw;report["height"]=dh;
    if(fit) {
        report["nativeWidth"]=w;report["nativeHeight"]=h;
        report["longEdge"]=options.longEdge;report["resampling"]="Bicubic Smoother";
    }
    report["source"]=QFileInfo(path).fileName();
    report["framing"]=int(framing);
    const bool pq=target==hdr::Target && !xyz && !sceneOutput;
    report["target"]=xyz?"XYZ D50":exr?"ACES AP1 / Linear":sceneOutput?"ACES AP1 / ACEScct":pq?"Rec.2100 PQ":target?"Display P3":"sRGB";
    if(pq) {
        report["primaries"]="BT.2020";
        report["gamut"]="P3-D65";
        report["transfer"]="ST 2084";
        report["peakNits"]=hdr::peak();
        report["referenceWhiteNits"]=hdr::white();
    }
    const CameraTransform convert(*this,edit,catalog,xyz);
    Output output(gradeEdit,catalog,target);
    bool gpu=options.gpu && (preview || !qEnvironmentVariableIsSet("ORIGIN_EXPORT_CPU"));
#if !defined(Q_OS_MACOS) && !defined(ORIGIN_D3D12)
    gpu=false;
#endif
    bool gpuAnalysis=false;
    if(!xyz && !sceneOutput && edit.autoCurve!=AutoCurve::Off) {
        output.levels=autoLevels(edit,catalog,target,gpu && !recipe?&gpuAnalysis:nullptr);
        report["autoLevels"]=output.levels.json();
    }
    if(recipe) {
        QJsonObject settings{{"format","origin-raw-1"},{"source",report["source"]},{"target",report["target"]},
          {"raw",metadata(edit)},{"illuminant",edit.lamp},{"profileEvMode","visible-pre-profile"},
          {"settings",stored.json()},{"display",pq?"OpenDRT-1.1.0-Standard-1000-PQ":"OpenDRT-1.1.0-Standard-100"},{"framing",int(framing)}};
        if(edit.autoCurve!=AutoCurve::Off)settings["autoLevels"]=output.levels.json();
        const auto bytes=QJsonDocument(settings).toJson();
        QSaveFile out(dest);
        if(!out.open(QIODevice::WriteOnly) || out.write(bytes)!=bytes.size() || !out.commit())fail(out.errorString());
        return settings;
    }
    std::vector<ScenePixel> linear;
    const PackedDng *packed=nullptr;
#ifdef ORIGIN_D3D12
    std::optional<DirectDng> dng;
#endif
    PublishSource forFile;
    PublishSource *publish=preview;
    if(options.longEdge && !xyz && !sceneOutput) {
        report["longEdge"]=options.longEdge;
        bool enabled=forFile.params(stored).amount>0;
        report["publishApplied"]=enabled;
        if(!preview && enabled)publish=&forFile;
    }
    if(publish)publish->allocate(destSize,target,gpu);
    if(exr)linear.resize(n);
    QByteArray pixels(xyz || exr || preview?0:n*3*options.channelBytes(),Qt::Uninitialized);
    const int length=std::max(w,h);
    std::optional<FilmPass> film;
    if(!xyz && gradeEdit.film.enabled)film.emplace(FilmKey(gradeEdit));
    const SceneGrade grade(gradeEdit,catalog);
    const bool spatial=!xyz && grade.spatial();
    const int stride=spatial?grade.equalizer.alignment(length):1;
    const int pad=spatial?std::max(grade.localTone.padding(length),3*(stride-1)):0;
    const int batch=std::max(1,int(qint64(std::max(512,2*pad))*dh/h));
    auto bandFor=[&](int start,int count) {
        return fit?fit->band(start,count,xyz):FitBand{start,count,start,count,dw,xyz};
    };
    double extended=0;
    qint64 outOfRange=0;
    auto renderStrips=[&](bool useGpu) {
        extended=0;
        outOfRange=0;
        if(xyz) {
#ifdef ORIGIN_D3D12
            dng.reset();
            if(useGpu && directDoublePrecision())dng.emplace(destSize);
            else
#endif
            linear.resize(n);
        }
        int count;
        for(int destTop=0;destTop<dh;destTop+=count) {
            count=std::min(batch,dh-destTop);
            auto band=bandFor(destTop,count);
            const int y0=std::max(0,band.sourceTop-pad)/stride*stride;
#ifdef ORIGIN_D3D12
            if(useGpu) {
                // A middle strip can be much taller than the first one.
                // Keep the entire filter halo, bicubic support and EQ phase.
                // Only shrink the number of output rows. The start is fixed.
                const int last=y0+int(directPixelLimit/w);
                if(last<h && band.sourceTop+band.sourceRows+pad>last) {
                    int lo=0,hi=count;
                    while(lo+1<hi) {
                        const int mid=(lo+hi)/2;
                        auto test=bandFor(destTop,mid);
                        if(test.sourceTop+test.sourceRows+pad<=last)lo=mid;
                        else hi=mid;
                    }
                    if(!lo)return false;
                    count=lo;
                    band=bandFor(destTop,count);
                }
            }
#endif
            // Filter support may cross a strip boundary. Include those rows
            // before adding spatial padding, but count each sensor row once.
            const int top=int(qint64(destTop)*h/dh);
            const int rowsOut=int(qint64(destTop+count)*h/dh)-top;
            const QRect area(0,y0,w,std::min(h,band.sourceTop+band.sourceRows+pad)-y0);
            const QRect part(0,band.sourceTop-y0,w,band.sourceRows);
            const InputKey key{edit.lamp,convert.wb,edit.values["place"],edit.values["rawTint"],
                               native,area,convert.recovery,useGpu,mapping,qEnvironmentVariableIsSet("ORIGIN_SENSOR_CPU")};
            // Export strips do not evict the active preview. Protect the one
            // shared sensor upload against concurrent preview work.
            auto camera=[&]{
                QMutexLocker guard(&cacheLock);
                return SceneBuffer(*this,convert,key,nullptr,top-y0,rowsOut);
            }();
            if(useGpu && (!camera.gpuCamera() || !(camera.metalSensor || camera.direct3dSensor)))return false;
            extended+=camera.extended*rowsOut;
#ifdef ORIGIN_D3D12
            if(dng) {
                if(!dng->add(camera.direct,fit?&*fit:nullptr,band,w))return false;
                continue;
            }
#endif
            if(xyz && !fit) {
                std::copy(camera.clean.begin(),camera.clean.end(),linear.begin()+qsizetype(top)*w);
                continue;
            }
            std::optional<SceneBuffer> printed;
            if(film)printed.emplace(camera,grade,*film,useGpu);
            const auto &strip=printed?*printed:camera;
            if(useGpu && film && (!(strip.metalFilm || strip.direct3dFilm) ||
                    (spatial && !(strip.metalSpatial || strip.direct3dSpatial))))return false;
            auto *dst=publish?reinterpret_cast<uchar *>(publish->signal.data()+qsizetype(destTop)*dw):
                (xyz || exr)?reinterpret_cast<uchar *>(linear.data()+qsizetype(destTop)*dw):
                reinterpret_cast<uchar *>(pixels.data())+qsizetype(destTop)*dw*3*options.channelBytes();
#ifdef Q_OS_MACOS
            if(useGpu) {
                auto gains=xyz?nullptr:output.spatialGains(strip);
                if(!xyz && output.spatial() && !gains)return false;
                PreviewPass pass{strip.clean,{},gains,w,part,gradeEdit,output.tone,output.postCat,
                                 output.levels,target,0,0,nullptr};
                if(!exportMetal(strip.metal,pass,options,dst,outOfRange,fit?&*fit:nullptr,band,publish!=nullptr))return false;
                continue;
            }
#elif defined(ORIGIN_D3D12)
            if(useGpu) {
                auto gains=xyz?nullptr:output.directGains(strip);
                if(!xyz && output.spatial() && !gains)return false;
                PreviewPass pass{strip.clean,{},{},w,part,gradeEdit,output.tone,output.postCat,
                                 output.levels,target,0,0,nullptr};
                pass.directGains=gains;
                if(!exportDirect(strip.direct,pass,options,dst,outOfRange,fit?&*fit:nullptr,band,publish!=nullptr))return false;
                continue;
            }
#endif
            const auto gains=xyz?std::vector<float>{}:output.detail(strip);
            auto scene=[&](int x,int y) {
                const int i=(part.top()+y)*w+x;
                return output.scene(strip.clean[i],gains.empty()?1:gains[i]);
            };
            std::vector<ScenePixel> middle;
            if(fit) {
                middle.resize(size_t(band.sourceRows)*dw);
                rows(band.sourceRows,[&](int y){
                    std::vector<ScenePixel> light;
                    const auto *input=strip.clean.data()+(part.top()+y)*w;
                    if(!xyz) {
                        light.resize(w);
                        for(int x=0;x<w;++x) {
                            const Vec v=scene(x,y);
                            light[x]=ScenePixel(sceneOutput?v:linearLight(output.display(v),target));
                        }
                        input=light.data();
                    }
                    fit->horizontal(input,middle.data()+y*dw);
                });
            }
            std::atomic<int> clipped{0};
            rows(count,[&](int y){
                if(xyz) {
                    fit->vertical(middle.data(),linear.data()+(destTop+y)*dw,destTop+y,band.sourceTop);
                    return;
                }
                std::vector<ScenePixel> reduced;
                if(fit) {
                    reduced.resize(dw);
                    fit->vertical(middle.data(),reduced.data(),destTop+y,band.sourceTop);
                }
                int outside=0;
                for(int x=0;x<dw;++x) {
                    Vec rgb=fit?reduced[x].rgb():scene(x,y);
                    if(exr) {
                        linear[(destTop+y)*dw+x]=ScenePixel(rgb);
                        continue;
                    }
                    if(sceneOutput) {
                        rgb={acesCctEncode(rgb.x),acesCctEncode(rgb.y),acesCctEncode(rgb.z)};
                        if(rgb.x<0 || rgb.y<0 || rgb.z<0 || rgb.x>1 || rgb.y>1 || rgb.z>1)++outside;
                    } else if(fit)rgb=displaySignal(rgb,target,!publish);
                    else rgb=output.display(rgb)*(pq && !publish?hdr::peakCode():1.f);
                    if(publish) {
                        publish->signal[(destTop+y)*dw+x]=ScenePixel(rgb);
                        continue;
                    }
                    for(int c=0;c<3;++c) {
                        const qsizetype k=3*(qsizetype(y)*dw+x)+c;
                        const double value=std::clamp(rgb[c],0.,1.);
                        if(bits>8)qToLittleEndian<quint16>(qRound(value*((1<<bits)-1)),dst+2*k);
                        else dst[k]=uchar(qRound(value*255));
                    }
                }
                if(outside)clipped.fetch_add(outside,std::memory_order_relaxed);
            });
            outOfRange+=clipped.load();
        }
#ifdef ORIGIN_D3D12
        if(dng) {
            if(!dng->finish())return false;
            packed=&dng->packed();
        }
#endif
        // All strips are ready before any neighborhood reads across them.
        if(publish) {
            publish->accelerated=useGpu;
            if(!preview)return publish->pack(stored,bits,pixels);
        }
        return true;
    };
    if(!renderStrips(gpu)) {
        // Restart the whole frame. Never splice different renderers together.
        gpu=false;
        if(gpuAnalysis) {
            output.levels=autoLevels(edit,catalog,target);
            report["autoLevels"]=output.levels.json();
        }
        renderStrips(false);
    }
    if(preview)return report;
#ifdef ORIGIN_D3D12
    report["renderer"]=gpu?"Direct3D 12":"CPU";
#else
    report["renderer"]=gpu?"Metal":"CPU";
#endif
    report["bits"]=bits;
    report["outputFormat"]=options.suffix().mid(1);
    report["rangeExtensionFraction"]=extended/h;
    if(sceneOutput) {
        report["primaries"]="AP1";
        report["transfer"]=exr?"Linear":"ACEScct";
        report["sceneReferred"]=true;
        report["conversionOnly"]=conversionOnly;
        if(exr)report["compression"]="ZIP";
        else report["outOfRangePixels"]=outOfRange;
    }
    if(xyz) {
        report["conversionOnly"]=true;
        if(packed)report["packing"]="Direct3D 12";
        encodeDng(dest,destSize,linear,report,packed);
    } else {
        report["settings"]=stored.json();
        if(exr)encodeExr(dest,destSize,linear);
        else encodeRGB(dest,options,destSize,target,pixels,report);
        writeExportRecord(dest,report);
    }
    return report;
}

} // namespace origin
