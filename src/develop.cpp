#include "raw.h"
#include "display.h"
#include <QColorSpace>
#include <QDataStream>
#include <QFileInfo>
#include <QJsonArray>
#include <QSaveFile>
#include <QtEndian>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

namespace origin {
namespace {
struct Pixel {
    float r,g,b;
    explicit Pixel(Vec v={}):r(v.x),g(v.y),b(v.z){}
    Vec rgb() const {return {r,g,b};}
};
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
    const Anchor *lamp=nullptr;
    Vec wb,multiplier;
    Matrix tint=identity;
    Recovery recovery=Recovery::Off;
    CameraTransform(const RawPhoto &r,const Edit &e,const Catalog &catalog)
        :raw(r),wb(r.gains(e)),multiplier(wb*(r.scale*std::exp2(e.values["place"]))) {
        if(e.camera!=raw.profile->camera)fail("Wrong camera profile for this RAW.");
        if(e.recovery=="Conservative")recovery=Recovery::Conservative;
        else if(e.recovery=="Guided")recovery=Recovery::Guided;
        else if(e.recovery!="Off")fail("Unknown highlight recovery mode.");
        if(r.embedded) {
            if(e.wb!="As shot" || e.lamp!="Embedded DNG")fail("Embedded DNG requires as-shot balance.");
            Vec source=r.cameraToXYZ*Vec{1/wb.x,1,1/wb.z};
            if(!(std::min({source.x,source.y,source.z})>0))fail("Invalid DNG white point.");
            Matrix cat=adapt(identity,source*(1/source.y),ap1xyz*Vec{1,1,1});
            Matrix toAP1=ap1xyz.inverse();
            auto column=[&](Vec v){return toAP1*(cat*(r.cameraToXYZ*v));};
            Vec a=column({1,0,0}),b=column({0,1,0}),c=column({0,0,1});
            tint={{a.x,b.x,c.x},{a.y,b.y,c.y},{a.z,b.z,c.z}};
            // Matrix is defined on unbalanced camera RGB, with WB folded into CAT.
            multiplier=Vec{1,1,1}*(multiplier.y/source.y);
            return;
        }
        lamp=&raw.profile->at(e.lamp);
        if(catalog.groups["Planckian"].contains(e.lamp) && e.values["rawTint"]!=0)
            tint=adapt(lamp->linear,white(catalog,5000,e.values["rawTint"]*.00025),white(catalog,5000,0));
    }
    Vec read(int x,int y,bool &hit) const {
        quint8 mask;
        Vec observed=raw.camera(x,y,nullptr,&mask);
        hit|=mask!=0;
        return mask?raw.recover(x,y,observed,mask,wb,recovery):observed;
    }
    Pixel operator()(Vec sensor,bool &extended) const {
        extended=false;
        Vec rgb=tint*(sensor*multiplier);
        return Pixel(lamp?lamp->ap1(rgb,&extended):rgb);
    }
};

// Monotonic Hermite interpolation of zone offsets, following develop.py.
struct Tone {
    static constexpr double x[]={-8,-3,0,2,5};
    double y[5],slope[5],exposure,pivot,contrast;
    bool neutral;
    explicit Tone(const QMap<QString,double> &v) {
        exposure=std::exp2(v["ev"]);pivot=v["pivot"];contrast=std::exp2(v["contrast"]/100);
        double offset[]={-v["blacks"]*.04,v["shadows"]*.04,0,v["highlights"]*.04,v["whites"]*.04};
        neutral=contrast==1 && offset[0]==0 && offset[1]==0 && offset[3]==0 && offset[4]==0;
        double scale=1,h[4],d[4];
        for(int i=0;i<4;++i) {
            h[i]=x[i+1]-x[i];scale=std::max(scale,(offset[i]-offset[i+1])/(.9*h[i]));
        }
        for(int i=0;i<5;++i)y[i]=x[i]+offset[i]/scale;
        for(int i=0;i<4;++i)d[i]=(y[i+1]-y[i])/h[i];
        auto end=[&](int i,int j){return std::max(0.,((2*h[i]+h[j])*d[i]-h[i]*d[j])/(h[i]+h[j]));};
        slope[0]=end(0,1);slope[4]=end(3,2);
        for(int i=1;i<4;++i)slope[i]=3*(h[i]+h[i-1])/((2*h[i]+h[i-1])/d[i-1]+(h[i]+2*h[i-1])/d[i]);
    }
    Vec operator()(Vec ap1) const {
        Vec v=ap1*exposure;
        if(neutral)return v;
        const double s=std::log2(std::max(ap1xyz.b.dot(v)/pivot,0x1p-24));
        double u=std::clamp(s,-8.,5.);
        int i=u< -3?0:u<0?1:u<2?2:3;
        double h=x[i+1]-x[i],t=(u-x[i])/h;
        double m=s-u+y[i]+(y[i+1]-y[i])*t*t*(3-2*t)
            +h*t*(1-t)*((1-t)*slope[i]-t*slope[i+1]);
        m+=4*(contrast-1)*std::tanh(m/4);
        return v*std::exp2(m-s);
    }
};
float stops(double value) {
    return std::clamp(float((std::log2(std::max(value,.000703125)/.18)+8)/12),0.f,1.f);
}

struct Output {
    const Edit &edit;
    Tone tone;
    int target;
    Matrix correction=identity;
    bool active[2][3]{};
    Output(const Edit &e,const Catalog &data,int t):edit(e),tone(e.values),target(t) {
        if(e.cat && (e.values["temp"]!=6000 || e.values["tint"]!=0)) {
            double duv=data.color["whiteDuv"].toDouble();
            correction=adapt(ap1xyz,white(data,e.values["temp"],duv+e.values["tint"]*.00025),white(data,6000,duv));
        }
        const auto &line=data.defaults.curves[0][0];
        for(int k=0;k<2;++k)for(int c=0;c<3;++c)
            active[k][c]=edit.curves[k][0]!=line || edit.curves[k][c+1]!=line;
    }
    Vec scene(Pixel clean) const {
        Vec v=tone(correction*clean.rgb());
        const auto &curves=edit.curves[0];
        for(int i=0;i<3;++i)if(active[0][i]) {
            double x=stops(v[i]);
            double y=evaluate(curves[i+1],evaluate(curves[0],x));
            v[i]*=std::exp2((y-x)*12);
        }
        return v;
    }
    Vec display(Vec ap1) const {
        auto out=openDrt(ap1,target);
        const auto &curves=edit.curves[1];
        for(int i=0;i<3;++i)if(active[1][i])out[i]=evaluate(curves[i+1],evaluate(curves[0],out[i]));
        return out;
    }
};
struct InputKey {
    QString lamp;
    Vec wb;
    double ev,tint;
    int step;
    Recovery recovery;
    bool operator==(const InputKey &b) const {
        return lamp==b.lamp && wb.x==b.wb.x && wb.y==b.wb.y && wb.z==b.wb.z &&
            ev==b.ev && tint==b.tint && step==b.step && recovery==b.recovery;
    }
};
} // namespace

bool RawPhoto::pickNeutral(QPoint pos,Edit &e,const Catalog &data) const {
    CameraTransform convert(*this,e,data);
    Vec mean;
    int count=0;
    for(int y=pos.y()-2;y<=pos.y()+2;++y)for(int x=pos.x()-2;x<=pos.x()+2;++x) {
        if(x<0 || y<0 || x>=size().width() || y>=size().height())continue;
        bool clipped,extended;
        Vec observed=camera(x,y,&clipped);
        if(clipped)return false;
        mean=mean+convert(observed,extended).rgb();++count;
    }
    if(!count || std::min({mean.x,mean.y,mean.z})<.003*count)return false;
    Vec xyz=ap1xyz*mean,reference=ap1xyz*Vec{1,1,1};
    return presetCat(data,e,{float(xyz.x),float(xyz.y),float(xyz.z)},
                    {float(reference.x),float(reference.y),float(reference.z)});
}

struct SceneBuffer {
    InputKey key;
    int width,height;
    std::vector<Pixel> clean;
    QImage mask;
    double extended=0;
    SceneBuffer(const RawPhoto &raw,const CameraTransform &convert,InputKey k)
        :key(k),width((raw.size().width()+k.step-1)/k.step),height((raw.size().height()+k.step-1)/k.step),
         clean(width*height),mask(width,height,QImage::Format_Grayscale8) {
        if(mask.isNull())fail("Could not allocate sensor mask.");
        auto *start=mask.bits();
        const auto pitch=mask.bytesPerLine();
        std::atomic_int count=0;
        rows(height,[&](int y){
            int tally=0;
            auto *line=start+y*pitch;
            for(int x=0;x<width;++x) {
                bool hit=false,extended;
                Vec sensor;
                if(k.step==1)sensor=convert.read(x,y,hit);
                else if(raw.linear) {
                    const int right=std::min(4*x+4,raw.size().width());
                    const int bottom=std::min(4*y+4,raw.size().height());
                    for(int v=4*y;v<bottom;++v)for(int u=4*x;u<right;++u)
                        sensor=sensor+convert.read(u,v,hit);
                    sensor=sensor*(1./((right-4*x)*(bottom-4*y)));
                } else {
                    // Average one R, two greens and one B per CFA cell, in linear light.
                    // Sensor flag union stays independent of either gain.
                    for(int dy=0;dy<4;++dy)for(int dx=0;dx<4;++dx) {
                        int u=4*x+dx,v=4*y+dy;
                        if(raw.orientation>=5)std::swap(u,v);
                        if(raw.orientation&1)u=raw.crop.width()-1-u;
                        if(raw.orientation&2)v=raw.crop.height()-1-v;
                        u+=raw.crop.x();v+=raw.crop.y();
                        const int i=v*raw.sensorSize.width()+u,site=2*(v&1)+(u&1);
                        const int c=raw.channels[site];
                        if(raw.flags[i] && k.recovery!=Recovery::Off) {
                            // Keep the same CFA footprint and trusted sites as Off.
                            sensor[c]+=convert.read(4*x+dx,4*y+dy,hit)[c]*raw.normalizer;
                        } else {
                            hit|=raw.flags[i]!=0;
                            sensor[c]+=double(raw.pixels[i])-raw.black[site];
                        }
                    }
                    sensor=sensor*Vec{.25,.125,.25}*(1/raw.normalizer);
                }
                clean[y*width+x]=convert(sensor,extended);
                tally+=extended;
                line[x]=hit?255:0;
            }
            count+=tally;
        });
        extended=double(count)/(width*height);
    }
};
void RawPhoto::clearCache() const {QMutexLocker guard(&cacheLock);cache.reset();}

Frame RawPhoto::render(const Edit &edit,const Catalog &catalog,int target,bool full) const {
    const CameraTransform convert(*this,edit,catalog);
    const Output output(edit,catalog,target);
    const int step=(full || (!linear && (size().width()%4 || size().height()%4)))?1:4;
    const InputKey key{edit.lamp,gains(edit),edit.values["place"],edit.values["rawTint"],step,convert.recovery};
    std::shared_ptr<const SceneBuffer> clean;
    {
        QMutexLocker guard(&cacheLock);
        if(!cache || !(cache->key==key)) {
            cache.reset();
            cache=std::make_shared<SceneBuffer>(*this,convert,key);
        }
        clean=cache;
    }
    const int w=clean->width,h=clean->height;
    Frame frame;
    frame.extensionFraction=clean->extended;frame.sensorMask=clean->mask;
    frame.pixels=QImage(w,h,QImage::Format_ARGB32);
    if(frame.pixels.isNull())fail("Could not allocate RAW preview.");
    frame.pixels.setColorSpace(targetSpace(target));
    const int sx=std::max(1,(w+1799)/1800),sy=std::max(1,(h+749)/750);
    const int cols=(w+sx-1)/sx;
    frame.sampleColumns=cols;
    frame.samples.resize(cols*((h+sy-1)/sy));
    auto *trace=frame.samples.data();
    auto *start=frame.pixels.bits();const auto pitch=frame.pixels.bytesPerLine();
    rows(h,[&](int y){
        auto *line=reinterpret_cast<QRgb *>(start+y*pitch);
        for(int x=0;x<w;++x) {
            const auto ap1=output.scene(clean->clean[y*w+x]);
            const auto rgb=output.display(ap1);
            line[x]=qRgb(qRound(255*rgb.x),qRound(255*rgb.y),qRound(255*rgb.z));
            if(y%sy==0 && x%sx==0) {
                const auto luma=target?Vec{.22897,.69174,.07929}:Vec{.2126,.7152,.0722};
                trace[(y/sy)*cols+x/sx]={(x+.5f)/w,
                    {stops(ap1.x),stops(ap1.y),stops(ap1.z),stops(ap1xyz.b.dot(ap1))},
                    {float(rgb.x),float(rgb.y),float(rgb.z),float(luma.dot(rgb))}};
            }
        }
    });
    frame.screen=target?frame.pixels.convertedToColorSpace(targetSpace(0)):frame.pixels;
    return frame;
}

namespace {
// Classic little-endian TIFF, one uncompressed RGB strip. Generate the strip in
// bounded row groups so exporting does not allocate a second full scene buffer.
QByteArray tiffHeader(int width,int height,int target) {
    const auto icc=targetSpace(target).iccProfile();
    if (icc.isEmpty())fail("The target ICC profile is unavailable.");
    QByteArray bytes;
    QDataStream out(&bytes,QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    constexpr int tags=12;
    constexpr quint32 bits=8+2+12*tags+4,profile=bits+6;
    quint32 start=(profile+icc.size()+3)&~3u;
    out<<quint16(0x4949)<<quint16(42)<<quint32(8)<<quint16(tags);
    auto tag=[&](quint16 id,quint16 type,quint32 count,quint32 value){out<<id<<type<<count<<value;};
    tag(256,4,1,width);tag(257,4,1,height);tag(258,3,3,bits);
    tag(259,3,1,1);tag(262,3,1,2);tag(273,4,1,start);tag(274,3,1,1);
    tag(277,3,1,3);tag(278,4,1,height);tag(279,4,1,width*height*6);tag(284,3,1,1);
    tag(34675,7,icc.size(),profile);
    out<<quint32(0)<<quint16(16)<<quint16(16)<<quint16(16);
    bytes+=icc;
    while (bytes.size()<start)bytes+='\0';
    return bytes;
}
}
QJsonObject RawPhoto::exportTiff(const QString &dest,const Edit &edit,const Catalog &catalog,int target) const {
    if(QFileInfo(dest)==QFileInfo(path))fail("Choose a different path to protect the RAW file.");
    const CameraTransform convert(*this,edit,catalog);
    const Output output(edit,catalog,target);
    const int w=size().width(),h=size().height();
    QSaveFile file(dest);
    if(!file.open(QIODevice::WriteOnly))fail(file.errorString());
    const auto header=tiffHeader(w,h,target);
    if(file.write(header)!=header.size())fail(file.errorString());
    constexpr int batch=256;
    QByteArray block(qsizetype(w)*6*batch,Qt::Uninitialized);
    std::atomic_int extended=0;
    for(int top=0;top<h;top+=batch) {
        const int lines=std::min(batch,h-top);
        auto *start=block.data();
        rows(lines,[&](int dy){
            auto *dst=start+w*6*dy;
            int tally=0;
            for(int x=0;x<w;++x) {
                bool used,hit=false;
                Pixel clean=convert(convert.read(x,top+dy,hit),used);
                tally+=used;
                auto rgb=output.display(output.scene(clean));
                for(int c=0;c<3;++c)qToLittleEndian<quint16>(qRound(rgb[c]*65535),dst+6*x+2*c);
            }
            extended+=tally;
        });
        if(file.write(start,w*6*lines)!=w*6*lines)fail(file.errorString());
    }
    if(!file.commit())fail(file.errorString());
    auto report=metadata(edit);
    report["width"]=w;report["height"]=h;report["bits"]=16;
    report["rangeExtensionFraction"]=double(extended)/(w*h);
    report["target"]=target?"Display P3":"sRGB";report["settings"]=edit.json();
    return report;
}
} // namespace origin
