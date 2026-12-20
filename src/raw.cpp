#include "raw.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QImageReader>
#include <QBuffer>
#include <QtEndian>
#include <libraw/libraw.h>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace origin {
namespace {
bool d3500(const libraw_iparams_t &id) {
    auto brand=QString::fromLatin1(id.make).trimmed().toUpper();
    auto model=QString::fromLatin1(id.model).simplified().toUpper();
    return brand.startsWith("NIKON") && (model=="NIKON D3500" || model=="D3500");
}
bool linearDng(const libraw_iparams_t &id) {
    return id.dng_version && id.filters==0 && id.colors==3;
}
// LibRaw exposes DefaultCrop, but not the original final dimensions in IFD0.
// Read only the two size pairs. DNG supports either TIFF byte order.
QSize originalSize(QByteArrayView bytes) {
    if(bytes.size()<8)return {};
    bool le=bytes.first(2)=="II";
    if(!le && bytes.first(2)!="MM")return {};
    auto read=[&]<class T>(qsizetype offset,T) {
        auto *p=bytes.data()+offset;
        return le?qFromLittleEndian<T>(p):qFromBigEndian<T>(p);
    };
    if(read(2,quint16{})!=42)return {};
    qsizetype dir=read(4,quint32{});
    if(dir+2>bytes.size())return {};
    int count=read(dir,quint16{});
    if(dir+2+count*12>bytes.size())return {};
    QSize fallback;
    for(int i=0;i<count;++i) {
        auto entry=dir+2+12*i;
        auto tag=read(entry,quint16{}),type=read(entry+2,quint16{});
        if((tag!=51089 && tag!=51091) || read(entry+4,quint32{})!=2)continue;
        int stride=type==3?2:type==4?4:type==5?8:0;
        qsizetype at=stride==2?entry+8:read(entry+8,quint32{});
        if(!stride || at+2*stride>bytes.size())continue;
        auto value=[&](qsizetype p) {
            double n=stride==2?read(p,quint16{}):read(p,quint32{});
            if(stride==8) {
                auto divisor=read(p+4,quint32{});
                if(!divisor)return 0;
                n/=divisor;
            }
            return n>0 && n<=65535?qRound(n):0;
        };
        QSize size(value(at),value(at+stride));
        if(size.isEmpty())continue;
        if(tag==51089)return size;
        fallback=size;
    }
    return fallback;
}

QSize matchingCrop(const QString &path,const libraw_data_t &d) {
    // Only same-stem originals in the export directory or its parent.
    // Do not interpret a path supplied in DNG metadata.
    QFileInfo file(path);
    auto dir=file.absoluteDir();
    for(int depth=0;depth<2;++depth) {
        for(auto suffix:{".NEF",".MRW",".ORF",".ARW",".CR2",".CR3",".RAF",".RW2"}) {
            QString candidate=dir.filePath(file.completeBaseName()+suffix);
            if(!QFileInfo(candidate).isFile())continue;
            auto raw=std::make_unique<LibRaw>();
            if(raw->open_file(QFile::encodeName(candidate).constData()))continue;
            auto &other=raw->imgdata;
            if(qstricmp(d.idata.model,other.idata.model) || qstricmp(d.idata.make,other.idata.make))continue;
            if(d.other.timestamp && other.other.timestamp && d.other.timestamp!=other.other.timestamp)continue;
            const auto &rect=other.sizes.raw_inset_crops[0];
            if(rect.cwidth && rect.cheight && rect.cwidth<=other.sizes.width && rect.cheight<=other.sizes.height)
                return {rect.cwidth,rect.cheight};
        }
        dir.cdUp();
    }
    return {};
}

void frameLinear(RawPhoto &r,QSize original,const libraw_data_t &d,QString model,Framing mode) {
    r.framing=mode;
    r.cropSource="DNG default";
    auto extent=r.crop.size();
    if(mode==Framing::Full) {
        r.crop=QRect(QPoint(),r.sensorSize);r.cropSource="Full DNG";return;
    }
    if(mode==Framing::Camera) {
        bool declared=!original.isEmpty();
        if(!declared)original=matchingCrop(r.path,d);
        bool paired=!declared && !original.isEmpty();
        // DxO writes zero original-size tags in these files. Use the camera
        // output dimensions verified against the corresponding camera RAWs.
        if(original.isEmpty()) {
            if(model=="NIKON D3500" || model=="D3500")original={6000,4000};
            else if(model=="NIKON Z F" || model=="Z F")original={6048,4032};
            else if(model=="DYNAX 5D")original={3008,2000};
        }
        if(original.isEmpty())return;
        if((extent.width()<extent.height())!=(original.width()<original.height()))original.transpose();
        if(original.width()>extent.width() || original.height()>extent.height())return;
        // Never silently cut a much larger, differently scaled image.
        if(!declared && (extent.width()>original.width()*1.15 || extent.height()>original.height()*1.15))return;
        r.cropSource=declared?"Original DNG size":paired?"Matching RAW":"Camera dimensions";
    } else {
        QSize aspect=mode==Framing::ThreeTwo?QSize(3,2):QSize(4,3);
        r.cropSource=mode==Framing::ThreeTwo?"3∶2":"4∶3";
        if(extent.width()<extent.height())aspect.transpose();
        original=aspect*std::min(extent.width()/aspect.width(),extent.height()/aspect.height());
    }
    // Do not reuse sensor margins after a converter has remapped lens geometry.
    r.crop=QRect(r.crop.topLeft()+QPoint((extent.width()-original.width())/2,
                                        (extent.height()-original.height())/2),original);
}
int site(int x,int y) {return (y&1)*2+(x&1);}
QJsonArray triple(Vec v) {return {v.x,v.y,v.z};}
template<typename T> QJsonArray four(const T &v) {return {v[0],v[1],v[2],v[3]};}
std::shared_ptr<const Profile> library(const QString &root) {
    static QMutex lock;
    static std::weak_ptr<const Profile> current;
    static QString location;
    QMutexLocker guard(&lock);
    if(auto existing=current.lock();existing && location==root)return existing;
    auto p=std::make_shared<Profile>(Profile::installed(root));
    location=root;current=p;
    return p;
}
}

QImage RawPhoto::thumbnail(const QString &path,Edit &base) {
    // Embedded previews are used only to populate the strip. The viewer,
    // sampler, scopes and export always use an unpacked RAW.
    auto decoder=std::make_unique<LibRaw>();
    if(decoder->open_file(QFile::encodeName(path).constData()))return {};
    const auto &d=decoder->imgdata;
    // A unit as-shot neutral may indicate a prior WB or color-space conversion.
    if(linearDng(d.idata) && d3500(d.idata) && d.color.cam_mul[1]>0 &&
       std::abs(d.color.cam_mul[0]/d.color.cam_mul[1]-1)<1e-5 &&
       std::abs(d.color.cam_mul[2]/d.color.cam_mul[1]-1)<1e-5)return {};
    if(d3500(d.idata))base.camera="Nikon D3500";
    else if(linearDng(d.idata)) {
        base.camera=QString::fromUtf8(d.idata.model).simplified();
        base.lamp="Embedded DNG";base.wb="As shot";
    } else fail("Unsupported camera or sensor layout.");
    if(decoder->unpack_thumb())return {};
    const auto &t=d.thumbnail;
    if(t.tformat!=LIBRAW_THUMBNAIL_JPEG || !t.thumb || !t.tlength)return {};
    QByteArray bytes=QByteArray::fromRawData(t.thumb,t.tlength);
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer,"jpeg");
    reader.setScaledSize(reader.size().scaled(320,320,Qt::KeepAspectRatio));
    auto thumb=reader.read();
    const int flip=d.sizes.flip;
    return thumb.transformed(QTransform().rotate(flip==6?90:flip==5?-90:flip==3?180:0));
}

std::shared_ptr<RawPhoto> RawPhoto::open(const QString &file,const QString &root,Framing framing) {
    auto result=std::make_shared<RawPhoto>();
    auto &r=*result;
    QFile src(file);
    if(!src.open(QIODevice::ReadOnly) || src.size()<=0 || src.size()>512ll*1024*1024)
        fail("Cannot read RAW input or it exceeds 512 MB.");
    r.path=QFileInfo(file).absoluteFilePath();
    // Decode the exact bytes that identify the calibration, independent of filename.
    auto bytes=src.readAll();
    r.digest=sha256(bytes);
    // LibRaw's large embedded tables exceed the default macOS Qt worker stack.
    auto decoderOwner=std::make_unique<LibRaw>();
    auto &decoder=*decoderOwner;
    auto check=[](int code) {
        if(code!=LIBRAW_SUCCESS)fail("LibRaw · "+QString::fromUtf8(libraw_strerror(code)));
    };
    check(decoder.open_buffer(bytes.data(),size_t(bytes.size())));
    const auto &d=decoder.imgdata;
    const auto &s=d.sizes;
    const auto &id=d.idata;
    const auto brand=QString::fromLatin1(id.make).trimmed().toUpper();
    const auto model=QString::fromLatin1(id.model).simplified().toUpper();
    const bool nikon=d3500(id);
    r.linear=linearDng(id);
    if(!r.linear && (!nikon || id.filters<=1000 || id.colors!=3))
        fail("Expected Nikon D3500 Bayer or a three-channel Linear DNG. Detected "+brand+" "+model+".");
    if(s.width<16 || s.height<16 || quint64(s.raw_width)*s.raw_height>80000000 ||
       s.width+s.left_margin>s.raw_width || s.height+s.top_margin>s.raw_height)
        fail("Invalid or oversized RAW image.");
    r.format=r.linear?"Linear DNG":id.dng_version?"DNG":"NEF";
    check(decoder.unpack()); // Unpack and linearize. Never run LibRaw's integer WB or RGB processing.
    const auto &color=d.color;
    if((!r.linear && !d.rawdata.raw_image) || s.raw_pitch<s.raw_width*2 || s.raw_pitch%2 || decoder.error_count())
        fail("Invalid or incomplete sensor data.");
    for (auto &opcode:color.dng_levels.rawopcodes)
        if(opcode.len)fail("This DNG requires unsupported RAW image opcodes.");
    r.decoder=QString::fromLatin1(LibRaw::version())+" · "+decoder.unpack_function_name();
    r.iso=qRound(d.other.iso_speed);r.shutter=d.other.shutter;
    r.sensorSize={s.width,s.height};r.orientation=s.flip;
    if(s.flip!=0 && s.flip!=3 && s.flip!=5 && s.flip!=6)fail("Unsupported camera orientation.");
    const auto &c=s.raw_inset_crops[0];
    r.crop={0,0,s.width,s.height};
    if(c.cwidth && c.cheight && c.cleft!=65535 && c.ctop!=65535) {
        const QRect rect(c.cleft-s.left_margin,c.ctop-s.top_margin,c.cwidth,c.cheight);
        if(!r.crop.contains(rect))fail("Invalid camera crop.");
        r.crop=rect;
    }
    if(r.linear)frameLinear(r,originalSize(bytes),d,model,framing);
    else r.cropSource="Camera crop";
    auto positive=[](double n){return n>0 && std::isfinite(n);};
    if(!positive(color.cam_mul[0]) || !positive(color.cam_mul[1]) || !positive(color.cam_mul[2]))
        fail("Missing as-shot white balance.");
    r.asShot={color.cam_mul[0]/color.cam_mul[1],1,color.cam_mul[2]/color.cam_mul[1]};
    r.white=int(color.maximum);
    auto *b=color.cblack;
    const int count=s.width*s.height;
    r.flags.resize(count);
    if(r.linear) {
        // LibRaw may pad an RGB sample with a fourth word. Rows also have their
        // own byte pitch. Neither the padding nor an even CFA extent is image data.
        const int stride=d.rawdata.color3_image?3:4;
        const auto *base=stride==3?reinterpret_cast<const quint16 *>(d.rawdata.color3_image)
                                  :reinterpret_cast<const quint16 *>(d.rawdata.color4_image);
        if(!base || s.raw_pitch<s.raw_width*stride*2 || b[4]>1 || b[5]>1 || ((b[4]==0)!=(b[5]==0)))
            fail("Expected an integer RGB Linear DNG with constant black levels.");
        for(int c=0;c<3;++c) {
            r.black[c]=int(color.black+b[c]+(b[4] && b[5]?b[6]:0));
            const auto level=color.dng_levels.dng_whitelevel[c];
            r.limit[c]=level?int(level):r.white;
            if(r.black[c]<0 || r.limit[c]<=r.black[c] || r.limit[c]>65535)
                fail("Invalid Linear DNG black or white level.");
        }
        r.white=r.limit[0];
        r.pixels.resize(count*3);
        for(int y=0;y<s.height;++y) {
            const auto *line=base+size_t(y+s.top_margin)*(s.raw_pitch/2)+s.left_margin*stride;
            for(int x=0;x<s.width;++x) {
                int i=y*s.width+x;
                for(int c=0;c<3;++c) {
                    const auto value=line[x*stride+c];
                    r.pixels[3*i+c]=value;
                    if(value>=r.limit[c])r.flags[i]|=1<<c;
                    r.underBlack+=value<r.black[c] && r.crop.contains(x,y);
                }
                r.clipped+=r.flags[i]!=0 && r.crop.contains(x,y);
            }
        }
    } else {
        if (b[4]>2 || b[5]>2 || ((b[4]==0)!=(b[5]==0)))fail("Unsupported camera black pattern.");
        for(int k=0;k<4;++k) {
            int y=k/2,x=k%2;
            int channel=decoder.COLOR(y,x);
            if(channel<0 || channel>3)fail("Invalid CFA channel.");
            const int ch=QByteArray("RGB").indexOf(id.cdesc[channel]);
            if(ch<0)fail("Unsupported CFA.");
            r.channels[k]=ch;
            r.black[k]=int(color.black+b[channel]+(b[4]?b[6+(y%b[4])*b[5]+x%b[5]]:0));
            const int linear=int(color.linear_max[channel]);
            r.limit[k]=linear>r.black[k]?std::min(linear,r.white):r.white;
            if(r.black[k]<0 || r.limit[k]<=r.black[k] || r.white>65535)fail("Invalid sensor levels.");
        }
        if(r.channels!=std::array<int,4>{0,1,1,2})fail("Expected the D3500 RGGB sensor layout.");
        r.normalizer=r.white-std::accumulate(r.black.begin(),r.black.end(),0.)/4;
        r.pixels.resize(count);
        for(int y=0;y<s.height;++y) {
            const auto *line=d.rawdata.raw_image+(y+s.top_margin)*(s.raw_pitch/2)+s.left_margin;
            for(int x=0;x<s.width;++x) {
                int i=y*s.width+x,k=site(x,y);
                r.pixels[i]=line[x];
                r.flags[i]=line[x]>=r.limit[k]?(1<<r.channels[k]):0;
                r.clipped+=r.flags[i]!=0;r.underBlack+=line[x]<r.black[k];
            }
        }
    }
    r.sensorDigest=sha256(QByteArray::fromRawData(reinterpret_cast<const char *>(r.pixels.data()),r.pixels.size()*2));
    // For other cameras or a possibly pre-balanced Linear DNG use the embedded
    // daylight ColorMatrix with the recorded neutral, never a different SSF.
    if(!nikon || (r.linear && std::abs(r.asShot.x-1)<1e-5 && std::abs(r.asShot.z-1)<1e-5)) {
        // LibRaw can copy matrices from the main IFD without propagating
        // parsedfields. Use the data and validate invertibility directly.
        auto present=[](const auto &m) {
            for(int i=0;i<3;++i)for(int j=0;j<3;++j)if(m[i][j]!=0)return true;
            return false;
        };
        const auto &dc=color.dng_color[present(color.dng_color[1].colormatrix)?1:0];
        if(!present(dc.colormatrix))fail("Missing embedded DNG color matrix.");
        bool calibrated=present(dc.calibration);
        auto row=[&](int i) {
            Vec v;
            for(int j=0;j<3;++j) {
                double factor=calibrated?dc.calibration[i][j]:double(i==j);
                for(int k=0;k<3;++k)v[k]+=factor*dc.colormatrix[j][k];
            }
            double a=color.dng_levels.analogbalance[i];
            return v*(a>0?a:1);
        };
        r.cameraToXYZ=Matrix{row(0),row(1),row(2)}.inverse();
        auto white=r.cameraToXYZ*Vec{1/r.asShot.x,1,1/r.asShot.z};
        if(!positive(white.x) || !positive(white.y) || !positive(white.z))
            fail("Invalid DNG matrix or as-shot neutral.");
        auto fallback=std::make_shared<Profile>();
        fallback->camera=QString::fromUtf8(id.model).simplified();
        fallback->id="Embedded DNG";fallback->revision="ColorMatrix";
        r.profile=fallback;r.embedded=true;r.scale=2;
        return result;
    }
    r.profile=library(root);
    QFile calibration(root+"/d3500-reference.json");
    if(!calibration.open(QIODevice::ReadOnly))fail("Missing D3500 calibration.");
    auto ref=QJsonDocument::fromJson(calibration.readAll()).object();
    auto entry=ref["captures"].toObject()[r.digest].toObject();
    if(!entry.isEmpty()) {
        if(entry["sensor_sha256"]!=r.sensorDigest || entry["black"].toArray()!=four(r.black)
           || entry["white"].toInt()!=r.white || entry["clipped"].toInt()!=r.clipped)
            fail("Decoder output differs from the calibrated reference. Check LibRaw and the input scale.");
        const auto &capture=r.profile->at("Honeycomb-4690");
        auto m=entry["m13"].toArray();
        if(m.size()!=3)fail("Missing M13 reference.");
        r.scale=3/capture.wb.dot({m[0].toDouble(),m[1].toDouble(),m[2].toDouble()});
        r.calibrated=true;
    } else {
        // A conventional diffuse white at half the available range. Never infer
        // a chart measurement from a filename, shutter speed or image content.
        r.scale=2;
    }
    if (!std::isfinite(r.scale) || r.scale<=0 || r.scale>32)fail("Invalid M13 calibration.");
    return result;
}

QSize RawPhoto::size() const {return orientation>=5?crop.size().transposed():crop.size();}
Edit RawPhoto::defaults(const Catalog &catalog) const {
    Edit e=catalog.defaults;
    e.camera=profile->camera;
    if(embedded) {e.lamp="Embedded DNG";e.wb="As shot";}
    else profile->at(e.lamp);
    return e;
}
Vec RawPhoto::gains(const Edit &e) const {
    if(e.wb=="As shot")return asShot;
    return profile->at(e.lamp).wb;
}

Vec RawPhoto::camera(int x,int y,bool *clamped,quint8 *mask) const {
    // Coordinates are in the displayed, upright crop. Interpolate using the
    // uncropped halo and keep signed noise and the union of donor clip flags.
    if(orientation>=5)std::swap(x,y);
    if(orientation&1)x=crop.width()-1-x;
    if(orientation&2)y=crop.height()-1-y;
    x+=crop.x();y+=crop.y();
    const int width=sensorSize.width(),height=sensorSize.height();
    if(linear) {
        const int i=y*width+x;
        if(clamped)*clamped=flags[i]!=0;
        if(mask)*mask=flags[i];
        Vec result;
        for(int c=0;c<3;++c)
            result[c]=(double(pixels[i*3+c])-black[c])/(limit[c]-black[c]);
        return result;
    }
    quint8 hit=0;
    auto at=[&](int dx,int dy) {
        int u=x+dx,v=y+dy;
        if(u<0 || u>=width)u=x-dx;
        if(v<0 || v>=height)v=y-dy;
        const auto i=v*width+u;
        hit|=flags[i];
        return double(pixels[i])-black[site(u,v)];
    };
    const double center=at(0,0),lr=.5*(at(-1,0)+at(1,0)),ud=.5*(at(0,-1)+at(0,1));
    Vec value;
    if((x^y)&1)value=(y&1)?Vec{ud,center,lr}:Vec{lr,center,ud};
    else {
        double opposite=.25*(at(-1,-1)+at(-1,1)+at(1,-1)+at(1,1)),green=.5*(lr+ud);
        value=(y&1)?Vec{opposite,green,center}:Vec{center,green,opposite};
    }
    if(mask)*mask=hit;
    if(clamped)*clamped=hit!=0;
    return value*(1/normalizer);
}
// Recover only lost channels. The original observations and their clipping
// flags remain available for J, the inspector, and neutral picking.
Vec RawPhoto::recover(int x,int y,Vec sensor,quint8 mask,Vec wb,Recovery mode) const {
    if(mode==Recovery::Off || mask==0 || mask==7)return sensor;
    int guide=-1;
    for(int c=0;c<3;++c)
        if(!(mask&(1<<c)) && (guide<0 || sensor[c]>sensor[guide]))guide=c;
    if(guide<0 || sensor[guide]<.01)return sensor;
    Vec estimate=Vec{1/wb.x,1/wb.y,1/wb.z}*(sensor[guide]*wb[guide]);
    if(mode==Recovery::Guided) {
        // Estimate local channel ratios from nearby intact, similarly lit
        // pixels. Reject near-black denominators and weight the nearest ring.
        Vec sum;
        double weight=0;
        for(int radius=1;radius<=32 && weight<2;radius*=2) {
            for(int dy:{-radius,0,radius})for(int dx:{-radius,0,radius}) {
                int u=x+dx,v=y+dy;
                if((!dx && !dy) || u<0 || v<0 || u>=size().width() || v>=size().height())continue;
                bool bad;
                auto ref=camera(u,v,&bad);
                if(bad || ref[guide]<.1*sensor[guide])continue;
                const double delta=ref[guide]/sensor[guide]-1;
                double w=1/(1+8*delta*delta);
                sum=sum+ref*(w*sensor[guide]/ref[guide]);weight+=w;
            }
        }
        if(weight>0)estimate=sum*(1/weight);
    }
    for(int c=0;c<3;++c)if(mask&(1<<c))
        sensor[c]=std::max(sensor[c],std::min(estimate[c],mode==Recovery::Guided?4.:2.));
    return sensor;
}
QJsonObject RawPhoto::metadata(const Edit &e) const {
    return {{"camera",profile->camera},{"profile",profile->id},{"revision",profile->revision},
        {"profileSha256",profile->digest},{"captureRevision",profile->captureRevision},
        {"captureSha256",profile->captureDigest},{"sourceSha256",digest},{"format",format},
        {"sensorSha256",sensorDigest},{"sensorSize",QJsonArray{sensorSize.width(),sensorSize.height()}},
        {"cropSource",cropSource},{"crop",QJsonArray{crop.x(),crop.y(),crop.width(),crop.height()}},{"orientation",orientation},
        {"cfa",linear?"RGB":"RGGB"},{"clippingSource",linear?"file":"sensor"},{"black",four(black)},{"white",white},{"saturationLimits",four(limit)},
        {"asShot",triple(asShot)},{"gains",triple(gains(e))},{"illuminant",e.lamp},
        {"profileEvMode","visible-pre-profile"},{"scale",scale},{"m13Calibrated",calibrated},
        {linear?"fileClipped":"sensorClipped",clipped},{"belowBlack",underBlack},{"libraw",decoder},{"iso",iso},{"shutter",shutter}};
}
} // namespace origin
