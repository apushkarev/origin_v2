#include "raw.h"
#ifdef ORIGIN_D3D12
#include "preview.h"
#endif
#include "recovery_kernel.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QCache>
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
const QStringList extensions={"arw","cr2","cr3","dng","nef","orf","raf","rw2"};
int openRaw(LibRaw &decoder,const QString &path) {
#ifdef Q_OS_WIN
    return decoder.open_file(QDir::toNativeSeparators(path).toStdWString().c_str());
#else
    return decoder.open_file(QFile::encodeName(path).constData());
#endif
}
bool olympus(const libraw_iparams_t &id) {
    const auto make=QString::fromLatin1(id.make).simplified().toUpper();
    return make.startsWith("OLYMPUS") || make.startsWith("OM DIGITAL SOLUTIONS") || make=="OM SYSTEM";
}
QString cameraKey(const libraw_iparams_t &id) {
    const auto brand=QString::fromLatin1(id.make).trimmed().toUpper();
    const auto model=QString::fromLatin1(id.model).simplified().toUpper();
    if(brand=="CANON") {
        // CR3 and converted DNGs can carry the EXIF or LibRaw spelling.
        auto name=model;
        if(name.startsWith("CANON "))name.remove(0,6);
        // Regional names can survive in a DNG even without the Canon maker notes.
        if(name=="EOS R5M2")return "canon-eos-r5-mark-ii";
        if(name=="EOS R6M2")return "canon-eos-r6-mark-ii";
        if(name=="EOS DIGITAL REBEL XTI" || name=="EOS KISS DIGITAL X" || name=="EOS 400D")
            return "canon-digital-rebel-xti";
        if(name=="EOS REBEL SL1" || name=="EOS KISS X7")return "canon-eos-100d";
        if(name=="EOS REBEL SL2" || name=="EOS KISS X9")return "canon-eos-200d";
        if(name=="EOS REBEL SL3" || name=="EOS KISS X10" || name=="EOS 250D")
            return "canon-eos-200d-ii";
        if(name=="EOS REBEL T3I" || name=="EOS KISS X5")return "canon-eos-600d";
    }
    if(brand.startsWith("NIKON")) {
        auto name=model;
        if(name.startsWith("NIKON "))name.remove(0,6);
        if(name=="Z F" || name=="ZF")return "nikon-z-f";
        // Nikon uses Z 6_2 and Z5_2. DNG converters also use a space or Roman numerals.
        if(name.startsWith('Z')) {
            auto z=name;
            if(z.startsWith("Z "))z.remove(1,1);
            z.replace('_',' ');
            if(z=="Z6")return "nikon-z6";
            if(z=="Z6 2" || z=="Z6 II" || z=="Z6II")return "nikon-z6-ii";
            if(z=="Z5 2" || z=="Z5 II" || z=="Z5II")return "nikon-z5-ii";
        }
        if(brand=="NIKON CORPORATION" && !name.isEmpty())return measurementKey("Nikon "+name);
    }
    if(olympus(id)) {
        // ORF, Adobe and DxO can use different strings for the same camera.
        auto name=model;
        if(name.startsWith("OLYMPUS "))name.remove(0,8);
        name.remove(' ');
        if(name=="STYLUS1,1S" || name=="STYLUS1")return "olympus-stylus-1";
        if(name=="XZ-2")return "olympus-xz-2";
    }
    if(brand.startsWith("LEICA") && (model=="M9" || model=="LEICA M9" ||
       model=="M9 DIGITAL CAMERA" || model=="LEICA M9 DIGITAL CAMERA"))return "leica-m9";
    // LibRaw may append "-FFF" to these Hasselblad model names. Use the
    // original tag, which can also carry DJI as the camera make.
    if((brand=="DJI" || brand=="HASSELBLAD") && (model=="L1D-20C" || model=="L2D-20C"))
        return measurementKey("Hasselblad "+model);
    if((brand=="INSTA360" || brand.startsWith("ARASHI VISION")) &&
       (model=="X5" || model=="INSTA360 X5"))return "arashi-vision-insta360-x5";
    // Additional measurements can use the normalized LibRaw make and model.
    auto make=QString::fromUtf8(id.normalized_make).simplified();
    auto name=QString::fromUtf8(id.normalized_model).simplified();
    if(make.isEmpty())make=brand;
    if(name.isEmpty())name=model;
    if(make.isEmpty() || name.isEmpty())return {};
    auto key=measurementKey(name.startsWith(make+" ",Qt::CaseInsensitive)?name:make+" "+name);
    if(key=="canon-eos-400d")return "canon-digital-rebel-xti";
    if(key=="canon-eos-250d")return "canon-eos-200d-ii";
    if(key=="fujifilm-gfx100")return "fujifilm-gfx-100";
    if(key=="panasonic-dc-gx7mk3")return "panasonic-dc-gx9";
    return key;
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
            if(openRaw(*raw,candidate))continue;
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
            const auto key=cameraKey(d.idata);
            if(model=="NIKON D3500" || model=="D3500")original={6000,4000};
            else if(model=="NIKON Z F" || model=="Z F")original={6048,4032};
            else if(model=="DYNAX 5D")original={3008,2000};
            else if(key=="olympus-stylus-1" || key=="olympus-xz-2")original={3968,2976};
            else if(key=="canon-eos-r5-mark-ii")original={8192,5464};
            else if(key=="canon-eos-r6-mark-ii")original={6000,4000};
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
std::shared_ptr<const Profile> library(const QString &root,const libraw_data_t &d) {
    const auto key=cameraKey(d.idata);
    const auto &mul=d.color.cam_mul;
    const bool linear=linearDng(d.idata);
    const bool canUseMatrix=linear || olympus(d.idata);
    if(key.isEmpty() && canUseMatrix)return {};
    // Equal gains in a linear file can mean another converter baked in WB.
    if(linear && mul[1]>0 && std::abs(mul[0]/mul[1]-1)<1e-5 &&
       std::abs(mul[2]/mul[1]-1)<1e-5)return {};
    if(key.isEmpty())fail("No sensor mapping for "+QString::fromLatin1(d.idata.model));
    QFile index(root+"/cameras/index.json");
    if(!index.open(QIODevice::ReadOnly) || index.size()>1024*1024)fail("Cannot open camera library.");
    const auto bytes=index.readAll();
    const auto document=QJsonDocument::fromJson(bytes).object();
    if(document["schema"]!="ssf-works.measurements/1" || !document["cameras"].isObject())fail("Install an SSF Works measurement library for Origin 2.");
    if(canUseMatrix && !document["cameras"].toObject().contains(key))return {};
    // Keep a few recently used sensors alive between photos. A new revision
    // gets a fresh fit cache. Already open photos retain their original one.
    static QMutex lock;
    static QCache<QString,std::shared_ptr<const Profile>> cache(4);
    const auto id=root+"/"+key+"/"+sha256(bytes);
    QMutexLocker guard(&lock);
    if(auto active=cache.object(id))return *active;
    auto profile=std::make_shared<Profile>(Profile::installed(root,key));
    cache.insert(id,new std::shared_ptr<const Profile>(profile));
    return profile;
}

QString matrixName(const libraw_iparams_t &id) {
    if(id.dng_version)return QString::fromUtf8(id.model).simplified();
    auto model=QString::fromUtf8(id.normalized_model).simplified();
    if(model.isEmpty())model=QString::fromUtf8(id.model).simplified();
    return (QString::fromUtf8(id.make).simplified()+" "+model).simplified();
}
QString matrixLabel(const libraw_iparams_t &id) {
    return id.dng_version?"Embedded DNG":"LibRaw matrix";
}
Matrix fallbackMatrix(const libraw_data_t &d) {
    const auto &color=d.color;
    if(!d.idata.dng_version) {
        // LibRaw's per-model XYZ-to-camera coefficients operate on unbalanced
        // camera RGB, like a DNG ColorMatrix. There is no SSF LUT in this path.
        const auto &m=color.cam_xyz;
        auto row=[&](int i){return Vec{m[i][0],m[i][1],m[i][2]};};
        return Matrix{row(0),row(1),row(2)}.inverse();
    }
    // LibRaw can provide the matrix even without the parsedfields bit.
    auto present=[](const auto &m) {
        for(int i=0;i<3;++i)for(int j=0;j<3;++j)if(m[i][j]!=0)return true;
        return false;
    };
    const auto &dc=color.dng_color[present(color.dng_color[1].colormatrix)?1:0];
    if(!present(dc.colormatrix))fail("Missing embedded DNG color matrix.");
    const bool calibrated=present(dc.calibration);
    auto row=[&](int i) {
        Vec v;
        for(int j=0;j<3;++j) {
            double factor=calibrated?dc.calibration[i][j]:double(i==j);
            for(int k=0;k<3;++k)v[k]+=factor*dc.colormatrix[j][k];
        }
        double a=color.dng_levels.analogbalance[i];
        return v*(a>0?a:1);
    };
    return Matrix{row(0),row(1),row(2)}.inverse();
}

// A valid embedded preview alone does not make its parent RAW usable.
void checkHeader(const libraw_data_t &d,const QString &key) {
    const auto &id=d.idata;
    const auto &s=d.sizes;
    if(id.filters==9)fail("X-Trans mosaics require a demosaiced camera RGB Linear DNG.");
    if(!linearDng(id) && ((key.isEmpty() && !olympus(id)) || id.filters<=1000 || id.colors!=3)) {
        const auto name=QString::fromLatin1(id.make).trimmed()+" "+QString::fromLatin1(id.model).simplified();
        fail("Expected a supported Bayer camera or a three-channel Linear DNG. Detected "+name+".");
    }
    // A full GFX 100 Bayer frame is just over 102 MP before cropping.
    const quint64 maxPixels=key=="fujifilm-gfx-100"?110000000:80000000;
    if(s.width<16 || s.height<16 || quint64(s.raw_width)*s.raw_height>maxPixels ||
       s.width+s.left_margin>s.raw_width || s.height+s.top_margin>s.raw_height)
        fail("Invalid or oversized RAW image.");
    if(s.flip!=0 && s.flip!=3 && s.flip!=5 && s.flip!=6)fail("Unsupported camera orientation.");
}

bool checkOpcodes(const libraw_data_t &d,const QString &key) {
    bool warp=false;
    for(int list=0;list<3;++list) {
        const auto &op=d.color.dng_levels.rawopcodes[list];
        if(!op.len)continue;
        // These Olympus chart DNGs have a single post-demosaic WarpRectilinear. Keep
        // camera geometry as in its ORF. Never skip sensor corrections.
        if((key=="olympus-stylus-1" || key=="olympus-xz-2") && !linearDng(d.idata) &&
           list==2 && op.data && op.len>=20 &&
           qFromBigEndian<quint32>(op.data)==1 &&
           qFromBigEndian<quint32>(reinterpret_cast<const unsigned char *>(op.data)+4)==1 &&
           qFromBigEndian<quint32>(reinterpret_cast<const unsigned char *>(op.data)+16)==op.len-20)
            warp=true;
        else fail("This DNG requires unsupported RAW image opcodes.");
    }
    return warp;
}

void sourceDefaults(Edit &edit,const Profile &profile) {
    edit.camera=profile.camera;
    edit.lamp=profile.defaultLight();
    edit.wb="As shot";
    if(edit.lamp.startsWith("P") && profile.lights.contains(edit.lamp))
        edit.values["cct"]=profile.light(edit.lamp).cct;
}
}

bool RawPhoto::accepts(const QString &path) {
    return extensions.contains(QFileInfo(path).suffix().toLower());
}

QString RawPhoto::formatList() {
    return extensions.join("  ·  ").toUpper()+"  ·  Linear DNG";
}
QString RawPhoto::fileFilter() {
    QStringList patterns;
    for(const auto &ext:extensions)patterns<<"*."+ext<<"*."+ext.toUpper();
    return "RAW photographs ("+patterns.join(' ')+")";
}

QImage RawPhoto::thumbnail(const QString &path,Edit &base,QStringList &lights,QString &matrixCamera) {
    if(!accepts(path))return {};
    // Embedded previews are used only to populate the strip. The viewer,
    // sampler, scopes and export always use an unpacked RAW.
    auto decoder=std::make_unique<LibRaw>();
    const auto size=QFileInfo(path).size();
    if(size<=0 || size>512ll*1024*1024)fail("Cannot read RAW input or it exceeds 512 MB.");
    const auto code=openRaw(*decoder,path);
    if(code!=LIBRAW_SUCCESS)fail("LibRaw · "+QString::fromUtf8(libraw_strerror(code)));
    const auto &d=decoder->imgdata;
    const auto key=cameraKey(d.idata);
    checkHeader(d,key);
    checkOpcodes(d,key);
    // Let the full decoder check uncommon layouts and gains populated at unpack.
    if(decoder->is_floating_point() || d.color.cam_mul[0]<=0 || d.color.cam_mul[1]<=0 ||
       d.color.cam_mul[2]<=0)return {};
    matrixCamera=matrixName(d.idata);
    if(auto profile=library(dataRoot(),d)) {
        sourceDefaults(base,*profile);
        lights=profile->lights.keys();
    } else {
        fallbackMatrix(d); // Validate matrix-only files before adding them to the strip.
        base.camera=matrixCamera;
        base.lamp=matrixLabel(d.idata);base.wb="As shot";
        lights={base.lamp};
    }
    if(decoder->unpack_thumb())return {};
    const auto &t=d.thumbnail;
    if(!t.thumb || !t.tlength)return {};
    QImage thumb;
    if(t.tformat==LIBRAW_THUMBNAIL_JPEG) {
        QByteArray bytes=QByteArray::fromRawData(t.thumb,t.tlength);
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer,"jpeg");
        reader.setScaledSize(reader.size().scaled(320,320,Qt::KeepAspectRatio));
        thumb=reader.read();
    } else if(t.tformat==LIBRAW_THUMBNAIL_BITMAP && t.tcolors==3 && t.twidth && t.theight &&
              quint64(t.twidth)*t.theight*3==t.tlength) {
        // Leica M9 DNGs contain an uncompressed RGB thumbnail. Copy even at
        // native size because LibRaw owns the packed rows until decoder teardown.
        QImage rgb(reinterpret_cast<const uchar *>(t.thumb),t.twidth,t.theight,
                   t.twidth*3,QImage::Format_RGB888);
        thumb=rgb.width()>320 || rgb.height()>320
            ?rgb.scaled(320,320,Qt::KeepAspectRatio,Qt::SmoothTransformation):rgb.copy();
    }
    const int flip=d.sizes.flip;
    return thumb.transformed(QTransform().rotate(flip==6?90:flip==5?-90:flip==3?180:0));
}

// A DxO Linear DNG can have an exact common RGB ceiling below its declared
// WhiteLevel. Do not turn the brightest sample of a normal image into white.
// Require a crowded, flat endpoint on all three planes, including partially
// clipped pixels. Declared levels still determine normalization everywhere.
static int dxoCeiling(const RawPhoto &r) {
    if(!r.linear || r.pixels.empty())return 0;
    for(int c=0;c<3;++c)if(r.limit[c]!=65535 || r.black[c]!=0)return 0;
    const int top=*std::max_element(r.pixels.begin(),r.pixels.end());
    if(top<.99*65535 || top>=65535)return 0;
    // At least one hit per 100,000 RGB pixels in each channel.
    const int required=std::max(64,int(r.pixels.size()/3/100000));
    int channels[3]={},partial=0,full=0;
    for(size_t i=0;i<r.pixels.size();i+=3) {
        const int n=(r.pixels[i]==top)+(r.pixels[i+1]==top)+(r.pixels[i+2]==top);
        if(!n)continue;
        for(int c=0;c<3;++c)channels[c]+=r.pixels[i+c]==top;
        partial+=n<3;
        full+=n==3;
        if(partial>=required && full>=32 && channels[0]>=required &&
           channels[1]>=required && channels[2]>=required)return top;
    }
    return 0;
}
std::array<int,4> RawPhoto::flagLevels() const {
    auto result=limit;
    if(linear && fileCeiling)result[0]=result[1]=result[2]=fileCeiling;
    return result;
}

// Keep the byte mask available to sample pickers and the connected-region
// pass. Counts include the active Linear DNG crop and all decoded Bayer sites.
void RawPhoto::classifySites(bool dxoLinear) {
    fileCeiling=dxoLinear?dxoCeiling(*this):0;
    // The existing sensor recovery fades in over the five percentage
    // points before its endpoint. Keep the diagnostic flags at the endpoint.
    if(linear) {
        const double onset=fileCeiling?fileCeiling/65535.-.05:1.;
        clipStart={onset,onset,onset};
    }
    const auto levels=flagLevels();
    const int w=sensorSize.width(),h=sensorSize.height();
    flags.resize(size_t(w)*h);
#ifdef ORIGIN_D3D12
    source.reset();
    if(!qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU") && !qEnvironmentVariableIsSet("ORIGIN_SENSOR_CPU") &&
       !qEnvironmentVariableIsSet("ORIGIN_PROFILE_CPU") && classifyDirect(source,*this))return;
#endif
    clipped=underBlack=0;
    for(int y=0;y<h;++y)for(int x=0;x<w;++x) {
        int i=y*w+x;
        if(linear) {
            unsigned mask=0;
            const bool inside=crop.contains(x,y);
            for(int c=0;c<3;++c) {
                const auto value=pixels[3*i+c];
                if(value>=levels[c])mask|=1<<c;
                underBlack+=inside && value<black[c];
            }
            flags[i]=quint8(mask);
            clipped+=inside && mask!=0;
        } else {
            int k=site(x,y);
            flags[i]=pixels[i]>=limit[k]?(1<<channels[k]):0;
            clipped+=flags[i]!=0;
            underBlack+=pixels[i]<black[k];
        }
    }
}

// Find broad, isolated areas where a single change in intensity explains
// the unclipped border. Coordinates are upright crop pixels, before edits.
void RawPhoto::buildHighlightMap() {
    highlightMap.clear();
    constexpr int step=highlight::pitch;
    if(clipped<128*step*step)return;
    const QSize bounds=size();
    const int cols=(bounds.width()+step-1)/step,rows=(bounds.height()+step-1)/step;
    const int n=cols*rows;
    auto sample=[&](int i,quint8 &mask) {
        return camera(std::min(i%cols*step+step/2,bounds.width()-1),
                      std::min(i/cols*step+step/2,bounds.height()-1),nullptr,&mask);
    };
    // Include a narrow unclipped shoulder, so the rim is available even
    // when the clipped region runs through the edge of the photograph.
    std::vector<quint8> hot(n);
    for(int i=0;i<n;++i) {
        quint8 mask=0;
        Vec s=sample(i,mask);
        for(int c=0;c<3;++c)if(s[c]>=.93*clipStart[c])hot[i]=1;
    }
    std::vector<int> region;
    struct Sample { int i; Vec rgb; };
    std::vector<Sample> rim;
    for(int seed=0;seed<n;++seed) {
        if(!hot[seed])continue;
        region.clear();
        auto add=[&](int i) {
            if(hot[i]) {hot[i]=0;region.push_back(i);}
        };
        add(seed);
        for(size_t j=0;j<region.size();++j) {
            int i=region[j];
            if(i%cols)add(i-1);
            if(i%cols+1<cols)add(i+1);
            if(i>=cols)add(i-cols);
            if(i+cols<n)add(i+cols);
        }
        if(region.size()<256)continue;
        rim.clear();
        int counts[8]={};
        for(int i:region) {
            quint8 mask=0;
            Vec v=sample(i,mask);
            ++counts[mask];
            if(!mask)rim.push_back({i,v});
        }
        // A broad two-channel gradient leading to a clipped core. Reject
        // thin edges, small speculars and regions with different survivors.
        int last=0;
        for(int c=1;c<3;++c)if(counts[7^(1<<c)]>counts[7^(1<<last)])last=c;
        int pair=7^(1<<last),support=counts[pair];
        if(support<128 || counts[7]<16 || support*5<int(region.size()) ||
           support*100<95*(counts[3]+counts[5]+counts[6]) || rim.size()<32)continue;
        int a=(last+1)%3,b=(last+2)%3;
        Vec sum{},squares{};
        bool invalid=false;
        for(const auto &point:rim) {
            Vec s=point.rgb;
            if(s[last]<.1) {invalid=true;break;}
            Vec ratio=s*(1/s[last]);
            sum=sum+ratio;
            squares=squares+ratio*ratio;
        }
        if(invalid)continue;
        Vec ratio=sum*(1./rim.size());
        Vec variance=squares*(1./rim.size())-ratio*ratio;
        // Both missing channels must be much brighter than the survivor,
        // near one another at onset, and consistent around the border.
        double lo=std::min(ratio[a],ratio[b]),hi=std::max(ratio[a],ratio[b]);
        constexpr double maxRelativeDeviation=.08;
        constexpr double maxRelativeVariance=maxRelativeDeviation*maxRelativeDeviation;
        if(lo<2.1 || hi>6 || lo<.8*hi ||
           variance[a]>maxRelativeVariance*ratio[a]*ratio[a] ||
           variance[b]>maxRelativeVariance*ratio[b]*ratio[b])continue;
        if(highlightMap.empty())highlightMap.resize(3*n);
        // Use nearby rim colors close to the boundary and the regional
        // color farther inside. Limit the work per tile on very large frames.
        struct Donor { int x,y; Vec rgb; };
        std::vector<Donor> donors;
        const size_t stride=(rim.size()+255)/256;
        for(size_t j=0;j<rim.size();j+=stride) {
            auto s=rim[j];
            donors.push_back({s.i%cols,s.i/cols,s.rgb*(1/s.rgb[last])});
        }
        for(int i:region) {
            const int x=i%cols,y=i/cols;
            double total=.000002*donors.size();
            Vec est=ratio*total;
            for(const auto &s:donors) {
                double dx=x-s.x,dy=y-s.y;
                double w=1/(1+(dx*dx+dy*dy)/25);
                w*=w;
                total+=w;
                est=est+s.rgb*w;
            }
            est=est*(1/total);
            for(int c=0;c<3;++c)highlightMap[3*i+c]=float(est[c]);
        }
    }
}

namespace {
enum class DecodeFor { Photo, Filmstrip };

std::shared_ptr<RawPhoto> decodeRaw(const QString &file,const QString &root,Framing framing,DecodeFor purpose) {
    if(!RawPhoto::accepts(file))fail("Open a supported RAW photograph or Linear DNG.");
    auto result=std::make_shared<RawPhoto>();
    auto &r=*result;
    QFile src(file);
    if(!src.open(QIODevice::ReadOnly) || src.size()<=0 || src.size()>512ll*1024*1024)
        fail("Cannot read RAW input or it exceeds 512 MB.");
    r.path=QFileInfo(file).absoluteFilePath();
    auto bytes=src.readAll();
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
    const auto key=cameraKey(id);
    const bool stylus=key=="olympus-stylus-1";
    r.linear=linearDng(id);
    checkHeader(d,key);
    // Disposable strip renders never export metadata. The D3500 calibration
    // still needs the exact input hash, and a matched capture needs both hashes.
    const bool referenceCamera=key=="nikon-d3500";
    if(purpose==DecodeFor::Photo || referenceCamera)r.digest=sha256(bytes);
    r.format=r.linear?"Linear DNG":id.dng_version?"DNG":QFileInfo(file).suffix().toUpper();
    check(decoder.unpack()); // Unpack and linearize. Never run LibRaw's integer WB or RGB processing.
    const auto &color=d.color;
    if((!r.linear && !d.rawdata.raw_image) || s.raw_pitch<s.raw_width*2 || s.raw_pitch%2 || decoder.error_count())
        fail("Invalid or incomplete sensor data.");
    r.warpPending=checkOpcodes(d,key);
    r.decoder=QString::fromLatin1(LibRaw::version())+" · "+decoder.unpack_function_name();
    if(d.other.iso_speed>0 && d.other.iso_speed<1.e8f)r.iso=qRound(d.other.iso_speed);
    if(d.other.shutter>0 && std::isfinite(d.other.shutter))r.shutter=d.other.shutter;
    if(d.other.aperture>0 && std::isfinite(d.other.aperture))r.aperture=d.other.aperture;
    // LibRaw applies its Stylus mosaic trim even to the full-width RGB
    // in DxO files. Restore only this exact trim. The pitch is checked below.
    const bool dxoLinear=r.linear && QByteArray(id.software).startsWith("DxO");
    const bool dxoTrim=stylus && dxoLinear &&
        s.raw_width==s.width+16 && s.left_margin==0 && s.top_margin==0 && s.height==s.raw_height;
    const int width=dxoTrim?s.raw_width:s.width;
    r.sensorSize={width,s.height};r.orientation=s.flip;
    const auto &c=s.raw_inset_crops[0];
    r.crop={0,0,width,s.height};
    if(c.cwidth && c.cheight && c.cleft!=65535 && c.ctop!=65535) {
        const QRect rect(c.cleft-s.left_margin,c.ctop-s.top_margin,c.cwidth,c.cheight);
        if(!r.crop.contains(rect))fail("Invalid camera crop.");
        r.crop=rect;
    } else if(id.dng_version && !r.linear && key=="olympus-xz-2" && r.sensorSize==QSize(3984,2986)) {
        // LibRaw 0.22 drops DefaultCrop when it ends at the bottom of the
        // raster. Both the XZ-2 ORF and its Adobe DNG specify this offset.
        r.crop={8,10,3968,2976};
    }
    if(r.linear)frameLinear(r,originalSize(bytes),d,model,framing);
    else r.cropSource="Camera crop";
    auto positive=[](double n){return n>0 && std::isfinite(n);};
    if(!positive(color.cam_mul[0]) || !positive(color.cam_mul[1]) || !positive(color.cam_mul[2]))
        fail("Missing as-shot white balance.");
    r.asShot={color.cam_mul[0]/color.cam_mul[1],1,color.cam_mul[2]/color.cam_mul[1]};
    r.white=int(color.maximum);
    auto *b=color.cblack;
    const int count=width*s.height;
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
            auto *dest=r.pixels.data()+size_t(y)*width*3;
            if(stride==3)std::copy_n(line,width*3,dest);
            else for(int x=0;x<width;++x)std::copy_n(line+x*stride,3,dest+3*x);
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
        auto pattern=r.channels;
        std::sort(pattern.begin(),pattern.end());
        if(pattern!=std::array<int,4>{0,1,1,2} || (r.channels[0]==1)!=(r.channels[3]==1))
            fail("Expected a two-by-two RGB Bayer pattern.");
        r.normalizer=r.white-std::accumulate(r.black.begin(),r.black.end(),0.)/4;
        // Some Bayer files declare the linearity limit below encoded white.
        // Keep the original flags, but make that remaining range a soft onset.
        for(int k=0;k<4;++k) {
            auto &start=r.clipStart[r.channels[k]];
            start=std::min(start,(r.limit[k]-r.black[k])/r.normalizer);
        }
        r.pixels.resize(count);
        for(int y=0;y<s.height;++y) {
            const auto *line=d.rawdata.raw_image+(y+s.top_margin)*(s.raw_pitch/2)+s.left_margin;
            std::copy_n(line,width,r.pixels.data()+size_t(y)*width);
        }
    }
    r.classifySites(dxoLinear);
    r.buildHighlightMap();
    auto sensorHash=[&]{
        return sha256(QByteArray::fromRawData(reinterpret_cast<const char *>(r.pixels.data()),r.pixels.size()*2));
    };
    if(purpose==DecodeFor::Photo)r.sensorDigest=sensorHash();
    r.matrixCamera=matrixName(id);
    r.profile=library(root,d);
    if(!r.profile) {
        r.cameraToXYZ=fallbackMatrix(d);
        auto white=r.cameraToXYZ*Vec{1/r.asShot.x,1,1/r.asShot.z};
        if(!positive(white.x) || !positive(white.y) || !positive(white.z))
            fail("Invalid camera matrix or as-shot neutral.");
        auto fallback=std::make_shared<Profile>();
        fallback->camera=r.matrixCamera;fallback->id=matrixLabel(id);
        fallback->revision=id.dng_version?"ColorMatrix":QString::fromLatin1(LibRaw::version());
        r.profile=fallback;r.scale=2;
        // Origin LinearRaw already includes the conversion gain. Recover only
        // the power-of-two headroom reserved when encoding its XYZ samples.
        if(r.linear && brand=="ORIGIN" && model=="XYZ D50") {
            const double ev=color.dng_levels.baseline_exposure;
            if(ev>=0 && ev<=30)r.scale=std::exp2(ev);
        }
        return result;
    }
    r.scale=2;
    if(!referenceCamera || !r.profile->lights.contains("Honeycomb-4690"))return result;
    QFile calibration(root+"/d3500-reference.json");
    // Standalone measurement libraries can omit the two laboratory captures.
    if(!calibration.exists())return result;
    if(!calibration.open(QIODevice::ReadOnly))fail("Cannot read D3500 calibration.");
    auto ref=QJsonDocument::fromJson(calibration.readAll()).object();
    if(ref["anchor"]!="Honeycomb-4690" || ref["spd_sha256"]!=honeycombHash ||
       ref["ssf_sha256"]!=r.profile->ssfHash)return result;
    auto entry=ref["captures"].toObject()[r.digest].toObject();
    if(!entry.isEmpty()) {
        if(purpose==DecodeFor::Filmstrip)r.sensorDigest=sensorHash();
        if(entry["sensor_sha256"]!=r.sensorDigest || entry["black"].toArray()!=four(r.black)
           || entry["white"].toInt()!=r.white || entry["clipped"].toInt()!=r.clipped)
            fail("Decoder output differs from the calibrated reference. Check LibRaw and the input scale.");
        const auto wb=r.profile->whiteBalance("Honeycomb-4690");
        auto m=entry["m13"].toArray();
        if(m.size()!=3)fail("Missing M13 reference.");
        r.scale=3/wb.dot({m[0].toDouble(),m[1].toDouble(),m[2].toDouble()});
        r.calibrated=true;
    } else {
        // A conventional diffuse white at half the available range. Never infer
        // a chart measurement from a filename, shutter speed or image content.
        r.scale=2;
    }
    if (!std::isfinite(r.scale) || r.scale<=0 || r.scale>32)fail("Invalid M13 calibration.");
    return result;
}

} // namespace

std::shared_ptr<RawPhoto> RawPhoto::open(const QString &file,const QString &root,Framing framing) {
    return decodeRaw(file,root,framing,DecodeFor::Photo);
}

QImage RawPhoto::filmstripPreview(const QString &path,Framing framing,const Edit &base,
                                  const Edit &grade,const Catalog &catalog,int target) {
    auto raw=decodeRaw(path,dataRoot(),framing,DecodeFor::Filmstrip);
    if(raw->defaults(catalog)!=base)fail("Camera or profile changed.");
    return raw->render(grade,catalog,target,false,RenderMode::Preview).screen;
}

QSize RawPhoto::size() const {return orientation>=5?crop.size().transposed():crop.size();}
Edit RawPhoto::defaults(const Catalog &catalog) const {
    Edit e=catalog.defaults;
    sourceDefaults(e,*profile);
    return e;
}
QString RawPhoto::cfa() const {
    if(linear)return "RGB";
    QString text;
    for(auto c:channels)text+=QLatin1Char("RGB"[c]);
    return text;
}
Vec RawPhoto::gains(const Edit &e) const {
    if(e.wb=="Sampled") {
        if(!e.sampled)fail("Sample a neutral patch before using sampled white balance.");
        const auto &g=*e.sampled;
        return {g[0],g[1],g[2]};
    }
    if(e.wb=="As shot")return asShot;
    return profile->whiteBalance(e.lamp);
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
    const int channel=channels[site(x,y)];
    if(channel==1)value=channels[site(x^1,y)]==0?Vec{lr,center,ud}:Vec{ud,center,lr};
    else {
        double opposite=.25*(at(-1,-1)+at(-1,1)+at(1,-1)+at(1,1)),green=.5*(lr+ud);
        value=channel==2?Vec{opposite,green,center}:Vec{center,green,opposite};
    }
    if(mask)*mask=hit;
    if(clamped)*clamped=hit!=0;
    return value*(1/normalizer);
}
// For DxO plateaus the blend can start just below the flagged sample.
// J, the inspector and neutral picking keep the hard clipping flags.
Vec RawPhoto::recover(int x,int y,Vec sensor,quint8 mask,Vec wb,Recovery mode) const {
    if(mode==Recovery::Off)return sensor;
    if(fileCeiling)mask=highlight::shoulderMask(sensor,clipStart);
    if(!mask)return sensor;
    const auto bounds=size();
    if(mode==Recovery::Guided && !highlightMap.empty()) {
        const int step=highlight::pitch,cols=(bounds.width()+step-1)/step;
        const int rows=(bounds.height()+step-1)/step;
        Vec k=highlight::rimColor(highlightMap.data(),cols,rows,x,y);
        if(k.x>0)return highlight::fromRim(sensor,mask,clipStart,k);
    }
    auto neighbor=[&](int dx,int dy){
        const int u=x+dx,v=y+dy;
        if(u<0 || v<0 || u>=bounds.width() || v>=bounds.height())return Vec{};
        bool bad;
        auto ref=camera(u,v,&bad);
        return bad?Vec{}:ref;
    };
    return highlight::recover(sensor,mask,wb,clipStart,mode==Recovery::Guided,neighbor);
}
QJsonObject RawPhoto::metadata(const Edit &e) const {
    QJsonObject report{{"camera",profile->camera},{"profile",profile->id},{"revision",profile->revision},
        {"measurementSha256",profile->digest},{"ssfSha256",profile->ssfHash},{"sourceSha256",digest},{"format",format},
        {"sensorSha256",sensorDigest},{"sensorSize",QJsonArray{sensorSize.width(),sensorSize.height()}},
        {"cropSource",cropSource},{"crop",QJsonArray{crop.x(),crop.y(),crop.width(),crop.height()}},{"orientation",orientation},
        {"cfa",cfa()},{"geometryWarpPending",warpPending},{"clippingSource",linear?"file":"sensor"},{"black",four(black)},{"white",white},{"saturationLimits",four(limit)},
        {"asShot",triple(asShot)},{"gains",triple(gains(e))},{"illuminant",e.lamp},
        {"profileEvMode","visible-pre-profile"},{"scale",scale},{"m13Calibrated",calibrated},
        {linear?"fileClipped":"sensorClipped",clipped},{"belowBlack",underBlack},{"libraw",decoder},{"iso",iso},{"shutter",shutter},{"aperture",aperture}};
    if(fileCeiling)report["inferredFileCeiling"]=fileCeiling;
    if(!matrixOnly()) {
        report["profiling"]="NN-B + C² PHS v1";
        report["profileRangeExtension"]="shadow-scale-v1";
        QJsonArray spectrum;
        for(double v:profile->light(e.lamp).power)spectrum.append(v);
        report["spd380to780step5"]=spectrum;
    }
    if(!profile->testSource.isEmpty())report["testProfileSource"]=profile->testSource;
    return report;
}
} // namespace origin
