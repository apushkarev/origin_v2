#include "raw.h"
#include "scene.h"
#include "edits.h"
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QtEndian>
#include "display.h"
#include <QCoreApplication>
#include <QFile>
#include <QDir>
#include <cstdio>
#include <cmath>

using namespace origin;
namespace {
void require(bool ok,const char *reason){if(!ok)fail(reason);}
// DxO's canvas depends on lens corrections and export options. Check the actual
// RGB stride and untrimmed preview, including the odd widths in the R6 II set.
void checkFullDng(const RawPhoto &cropped,const Catalog &catalog) {
    const auto full=RawPhoto::open(cropped.path,dataRoot(),Framing::Full);
    const auto sensor=cropped.sensorSize;
    require(full->crop==QRect(QPoint(),sensor),"Full DNG crop differs from the decoded raster");
    const auto size=full->size();
    const auto frame=full->render(full->defaults(catalog),catalog,0,false,RenderMode::Preview);
    require(frame.pixels.size()==QSize((size.width()+3)/4,(size.height()+3)/4),"Full DNG preview lost pixels");
    if(!full->orientation)for(int y=0;y<sensor.height();++y) {
        const auto last=3*(sensor.width()*(y+1)-1)+1;
        const auto green=double(full->pixels.at(last)-full->black[1])/(full->limit[1]-full->black[1]);
        require(full->camera(sensor.width()-1,y).y==green,"Full DNG RGB stride");
    }
}

void checkRecoveryRim() {
    // A warm ramp with a large two-channel shoulder and an entirely
    // clipped core. The intact border touches both top and bottom edges.
    RawPhoto raw;
    raw.linear=true;
    raw.sensorSize={512,240};raw.crop=QRect({},raw.sensorSize);
    raw.limit={10000,10000,10000,0};
    for(int y=0;y<240;++y)for(int x=0;x<512;++x) {
        double t=.85+3.5*std::pow((256-std::abs(x-256))/256.,2);
        quint8 mask=0;
        for(int c=0;c<3;++c) {
            auto s=int(std::lround((c==2?.25:1)*t*10000));
            if(s>=10000)mask|=1<<c;
            raw.pixels.push_back(std::min(s,10000));
        }
        raw.flags.push_back(mask);
        raw.clipped+=mask!=0;
    }
    raw.buildHighlightMap();
    require(!raw.highlightMap.empty(),"Warm highlight not detected");
    const auto flags=raw.flags;
    auto sample=[&](int x,Recovery mode=Recovery::Guided) {
        quint8 mask=0;
        auto s=raw.camera(x,120,nullptr,&mask);
        return raw.recover(x,120,s,mask,{2,1,1.4},mode);
    };
    for(int x=0;x<512;++x) {
        auto old=sample(x,Recovery::Off),v=sample(x);
        require(old.z==v.z && v.x>=old.x && v.y>=old.y,"Changed a survivor or reduced measured light");
        if(old.x<1)require(old.x==v.x && old.y==v.y,"Changed clean pixels");
    }
    auto pair=sample(190),core=sample(256);
    require(std::abs(pair.x-4*pair.z)<.002 && std::abs(pair.y-4*pair.z)<.002,"Incorrect two-channel estimate");
    require(std::abs(core.x-4)<.002 && std::abs(core.y-4)<.002 && core.z==1,"Changed hue at the core");
    require(raw.flags==flags && sample(256,Recovery::Conservative).y==2,"Changed overlay or fallback");
    // Two different rim colors cannot justify a single light estimate.
    for(int y=0;y<120;++y)for(int x=0;x<512;++x) {
        int i=y*512+x;
        if(!raw.flags[i])raw.pixels[3*i+2]*=2;
    }
    raw.buildHighlightMap();
    require(raw.highlightMap.empty() && sample(256).y==2,"Borrowed an inconsistent rim");
}

void checkRecoveryEdges() {
    RawPhoto raw;
    raw.linear=true;
    raw.sensorSize={73,73};raw.crop=QRect({},raw.sensorSize);
    raw.limit={1000,1000,1000,0};
    raw.flags.resize(73*73,2);
    for(int i=0;i<73*73;++i)raw.pixels.insert(raw.pixels.end(),{300,1000,500});
    const Vec wb{3,1,1.6};
    const auto recover=[&](Vec v,int mask,Recovery mode=Recovery::Guided) {
        return raw.recover(36,36,v,mask,wb,mode);
    };
    // A dark, intact line 32 pixels away must not paint a copy on the sky.
    for(int y=0;y<73;++y) {
        int i=y*73+4;
        raw.flags[i]=0;
        raw.pixels[3*i+1]=940;
    }
    Vec sky{.48,1,.8};
    const auto fallback=recover(sky,2,Recovery::Conservative);
    require(recover(sky,2).y==fallback.y,"Distant edge supplied highlight color");
    int adjacent=36*73+35;
    raw.flags[adjacent]=0;raw.pixels[3*adjacent+1]=940;
    require(recover(sky,2).y==fallback.y,"One neighbor supplied highlight color");
    // A saturated donor in a Bayer footprint does not make the entire
    // interpolated channel a white pixel on the dark side of an edge.
    RawPhoto edge;
    edge.sensorSize={5,5};edge.crop=QRect({},edge.sensorSize);
    edge.channels={0,1,1,2};edge.normalizer=1000;
    edge.pixels.resize(25,300);edge.flags.resize(25);
    edge.pixels[11]=1000;edge.flags[11]=2;
    quint8 mask=0;
    const auto sample=edge.camera(2,2,nullptr,&mask);
    require(mask==2 && std::abs(sample.y-.475)<1.e-9,"Lost clipped donor in Bayer footprint");
    for(auto mode:{Recovery::Conservative,Recovery::Guided})
        require(edge.recover(2,2,sample,mask,wb,mode).y==sample.y,"Brightened dark side of edge");
    // Blue hits its limit after green. Its measured lower bound still matters.
    raw.clipStart={.93,.93,.93};
    for(auto mode:{Recovery::Conservative,Recovery::Guided}) {
        const auto before=recover({.4,1,.92999},2,mode);
        const auto after=recover({.4,1,.93001},6,mode);
        require(std::abs(before.y-after.y)<.0001 && before.x==.4 && before.z==.92999,
                "Second clipped channel caused a color step");
        require(recover({.65,.93,.8},2,mode).y==.93,"Recovery jumped at linearity limit");
        const auto peak=recover({.90,1,1},6,mode)*wb;
        require(std::abs(peak.y-2.7)<1.e-9 && std::abs(peak.z-peak.x)<1.e-9,
                "Strong WB caused a magenta ring");
    }
}

void checkTone(const Catalog &data) {
    auto v=data.defaults.values;
    const double pivot=v["pivot"];
    for(int state=0;state<81;++state) {
        int trits=state;
        for(const QString key:{"blacks","shadowAmount","highlightAmount","whites"}) {
            v[key]=((trits%3)-1)*(key.endsWith("Amount")?.8:100.);
            trits/=3;
        }
        for(int contrast:{-100,0,100}) {
            v["contrast"]=contrast;
            SceneTone tone(v,ToneFilter::Legacy);
            require(tone.gain(pivot)==1,"Pivot changed");
            double last=0;
            for(int i=-1200;i<=1200;++i) {
                double input=pivot*std::exp2(i*.01);
                double result=input*tone.gain(input);
                require(result>last,"Tonal reversal");last=result;
            }
        }
    }
    for(auto [key,stop]:std::array<std::pair<QString,double>,4>{{
        {"blacks",-6},{"shadowAmount",-2.5},{"highlightAmount",2},{"whites",5.5}}}) {
        v=data.defaults.values;v[key]=key.endsWith("Amount")?.8:100.;
        SceneTone tone(v,ToneFilter::Legacy);
        double peak=std::log2(tone.gain(pivot*std::exp2(stop)));
        require(std::abs(peak-(key=="blacks"?-.8:.8))<1.e-10,"Zone peak incorrect");
        require(tone.gain(pivot*std::exp2(-stop))==1,"Zone crossed pivot");
    }
    const Vec y{.2722287168,.6740817658,.0536895174},vivid{.6,.35,.22},grey{.25,.25,.25};
    v=data.defaults.values;
    v["pivot"]=.26;
    const Vec anchor{.26,.26,.26};
    for(auto key:{"rgbContrast","contrast"}) {
        v[key]=65;
        SceneTone tone(v);
        auto fixed=tone.apply(anchor,y),greyResult=tone.apply(grey,y);
        require(std::abs(fixed.x-.26)<1.e-10 && fixed.y==fixed.x && fixed.z==fixed.x,"Contrast pivot moved");
        require(greyResult.x==greyResult.y && greyResult.y==greyResult.z && greyResult.x<.25,"Gray contrast");
        auto rgb=tone.apply(vivid,y);
        if(QString(key)=="contrast")require(std::abs(rgb.x/rgb.z-vivid.x/vivid.z)<1.e-10,"Y changed chromaticity");
        else require(rgb.x>vivid.x && rgb.z<vivid.z,"RGB not per channel");
        v[key]=0;
    }
    v["rgbContrast"]=60;v["contrast"]=40;v["ev"]=1;
    auto together=SceneTone(v).apply({.13,.13,.13},y);
    require(std::abs(together.x-.26)<1.e-10,"Exposure or pivot applied twice");
    auto signedRGB=SceneTone(v).apply({-.02,0,.3},y);
    require(std::isfinite(signedRGB.x) && signedRGB.x<0 && signedRGB.y==0,"Signed channel lost");
    Curve ends{{.2,0},{.7,1}};
    require(evaluate(ends,.1)==0 && evaluate(ends,.8)==1 && std::abs(evaluate(ends,.325)-.25)<1.e-12,
            "Horizontal endpoints did not remap the interval");
    v=data.defaults.values;v["addSat"]=65;
    auto added=SceneTone(v).saturate(vivid,y);
    require(added.x>vivid.x && std::abs(y.dot(added)-y.dot(vivid))<1.e-9,"Additive Y changed");
    v["addSat"]=0;v["subSat"]=65;
    auto sub=SceneTone(v).saturate(vivid,y);
    require(sub.x==vivid.x && sub.y<vivid.y && sub.z<vivid.z,"Subtractive density");
    v["addSat"]=-40;
    auto g=SceneTone(v).saturate(grey,y);
    require(g.x==grey.x && g.y==grey.y && g.z==grey.z,"Neutral changed");
    v=data.defaults.values;
    require(Equalizer(v).gains({},1,1).empty(),"Zero EQ must bypass");
    constexpr int w=3001,h=13;
    for(auto key:{"eq005","eq01","eq016","eq03","eq055","eq1"}) {
        v=data.defaults.values;v[key]=100;
        Equalizer eq(v);
        auto gains=eq.gains(std::vector<float>(w*h,.25f),w,h);
        for(float f:gains)require(f==1,"Flat field changed");
        std::vector<float> input;
        for(int j=0;j<w*h;++j)input.push_back(j%w<w/2?.18f:.36f);
        gains=eq.gains(std::move(input),w,h);
        auto [lo,hi]=std::minmax_element(gains.begin(),gains.end());
        require(*lo<.999 && *hi>1.001 && *lo>.35 && *hi<2.83,"Silent or excessive EQ band");
    }
    auto response=[&](QString key,int period){
        v=data.defaults.values;v[key]=100;
        std::vector<float> signal;
        for(int x=0;x<w;++x)signal.push_back(float(.18+.04*std::cos(6.283185307*x/period)));
        auto gains=Equalizer(v).gains(std::move(signal),w,1);
        double sum=0;
        for(float gain:gains)sum+=std::abs(gain-1);
        return sum;
    };
    require(response("eq005",5)>response("eq1",5)*5 && response("eq1",240)>response("eq005",240)*5,
            "Frequency controls fail to separate fine and coarse signals");
}

void checkBalance(RawPhoto &patch,const Profile &profile,const Catalog &data) {
    patch.profile=std::make_shared<Profile>(profile);
    patch.asShot={1.82,1,1.45};
    auto edit=patch.defaults(data);
    require(edit.wb=="As shot" && patch.gains(edit).x==1.82,"Camera WB default");
    edit.lamp="Shade-clear-111";
    edit.values["temp"]=4700;edit.values["tint"]=15;edit.values["place"]=2;
    require(patch.gains(edit).z==1.45 && patch.pickNeutral({5,5},edit),"Neutral sample rejected");
    const auto gains=patch.gains(edit);
    require(edit.wb=="Sampled" && edit.lamp=="Shade-clear-111" && edit.values["temp"]==4700 &&
        edit.values["tint"]==15 && std::abs(gains.x-1.5)<1.e-10 && gains.y==1 &&
        std::abs(gains.z-.5)<1.e-10,"Picker must use unbalanced linear camera RGB");
    for(auto &source:profile.lights) {
        auto lamp=profile.resolve(source.id);
        edit.lamp=lamp->id;
        auto balanced=patch.camera(5,5)*patch.gains(edit);
        require(std::abs(balanced.x-balanced.y)+std::abs(balanced.y-balanced.z)<1.e-10,"Lamp changed sample");
        // Check the profile's declared D50 neutral, before the shared AP1 adaptation.
        auto white=lamp->xyz(balanced);
        require(std::abs(white.x-.9642*.3)+std::abs(white.y-.3)+std::abs(white.z-.8249*.3)<1.e-10,
                "Profile shifted the sampled neutral");
    }
    auto saved=edit;
    patch.flags[60]=4;
    require(!patch.pickNeutral({4,5},edit) && edit==saved,"Clipped sample changed gains");
    patch.flags[60]=0;
    require(!edit.setNeutral(.001,.002,.005) && edit==saved,"Dark sample changed gains");
    auto restored=patch.defaults(data);
    edit.curves[0][0]={{.14,0},{.84,1}};
    edit.curves[1][2]={{.2,0},{.4,.6},{.91,1}};
    edit.values["rgbContrast"]=18;edit.values["contrast"]=-20;edit.values["eq055"]=44;
    auto record=edit.json();
    restoreSettings({{"settings",record}},data,restored,profile.lights.keys());
    require(restored==edit,"Sampled WB did not round-trip");
    record["sampledGains"]=QJsonArray{1,0,1};
    bool rejected=false;
    try {restoreSettings({{"settings",record}},data,restored,profile.lights.keys());}
    catch(const std::exception &) {rejected=true;}
    require(rejected && restored==edit,"Bad sampled WB accepted");
    auto old=data.defaults.json();
    old.remove("eqVersion");old.remove("rgbContrast");
    old["wbMode"]="source";old["contrast"]=30;old["eq005"]=12;old["eq01"]=22;
    old["eq1"]=8;old["eq2"]=43;old["eq4"]=-24;
    auto grade=data.defaults;
    restoreSettings({{"settings",old}},data,grade,{});
    require(grade.wb=="Follow source" && grade.values["contrast"]==30 &&
            grade.values["rgbContrast"]==0 && !Equalizer(grade.values).enabled,"Legacy grade import");
    old["previousEq"]=QJsonArray{1,2,3,4,5,6};
    restoreSettings({{"settings",old}},data,grade,{});
    require(!Equalizer(grade.values).enabled,"Reinterpreted previous EQ");
    auto back=data.defaults;
    restoreSettings({{"settings",grade.json()}},data,back,{});
    require(grade==back,"Earlier settings changed on save");
}

void checkSpatialExport(RawPhoto &patch,const Profile &p,const Catalog &data) {
    QTemporaryDir tmp;
    require(tmp.isValid(),"Temporary test directory");
    patch.profile=std::make_shared<Profile>(p);
    patch.scale=1;
    patch.path=tmp.filePath("source.dng");
    QFile source(patch.path);require(source.open(QIODevice::WriteOnly),"Test source");source.close();
    for(int j=0;j<121;++j)patch.pixels[j*3]+=j%11*40;
    auto edit=patch.defaults(data);
    edit.values["rgbContrast"]=15;edit.values["contrast"]=-14;
    edit.curves[0][0]={{.1,0},{.91,1}};
    edit.curves[1][1]={{.15,0},{.8,1}};
    edit.values["eq055"]=50;edit.values["subSat"]=25;edit.values["addSat"]=-10;
    auto check=[&](const QString &name) {
        auto result=patch.render(edit,data,0,true);
        auto dest=tmp.filePath(name+".tif");
        ExportOptions options;
        options.gpu=false;options.zip=false; // Inspect the uncompressed RGB strip.
        patch.exportImage(dest,edit,data,0,options);
        QFile record(dest+".edits.json");
        require(record.open(QIODevice::ReadOnly) &&
            QJsonDocument::fromJson(record.readAll()).object()["settings"].toObject()==edit.json(),"TIFF edit record");
        QFile tiff(dest);require(tiff.open(QIODevice::ReadOnly),"Spatial export");
        auto bytes=tiff.readAll().right(121*6);
        for(int j=0;j<121;++j) {
            auto rgb=result.pixels.pixelColor(j%11,j/11);
            int channels[]={rgb.red(),rgb.green(),rgb.blue()};
            for(int c=0;c<3;++c) {
                double sample=qFromLittleEndian<quint16>(bytes.constData()+6*j+2*c)/257.;
                require(std::abs(channels[c]-sample)<.51,"Spatial preview and TIFF differ");
            }
        }
        return result.pixels;
    };
    check("equalizer");
    edit.values["eq055"]=0;
    const auto off=patch.render(edit,data,0,true).pixels;
    edit.values["shadowAmount"]=.7;edit.values["highlightAmount"]=-.8;
    require(check("guarded")!=off,"Guarded Guided bypassed");
    edit.values["eq055"]=50;
    check("combined");
}
// DxO can stop below WhiteLevel. Use the plateau only for clipping.
void checkDxoCeiling() {
    RawPhoto dng;
    dng.sensorSize=QSize(64,32);dng.crop=QRect(QPoint(),dng.sensorSize);
    dng.linear=true;dng.white=65535;dng.limit.fill(65535);
    dng.pixels.resize(64*32*3,12000);
    for(int i=0;i<100;++i)dng.pixels[3*i+1]=65111;
    dng.classifySites(true);
    require(!dng.clipped,"Single-channel maxima are not sufficient");
    for(int i=0;i<96;++i)for(int c=0;c<3;++c)dng.pixels[3*i+c]=65111;
    dng.classifySites(true);
    require(!dng.clipped,"A flat patch alone is not sufficient");
    for(int i=100;i<200;++i)dng.pixels[3*i+1]=65111;
    dng.pixels[3*202]=65110;
    dng.classifySites();
    require(!dng.clipped,"Unknown DNG producer must keep declared limits");
    const Vec original=dng.camera(0,0);
    dng.classifySites(true);
    require(dng.clipped==200 && dng.fileCeiling==65111 && dng.flags[0]==7 &&
            dng.flags[100]==2 && dng.flags[202]==0,"Incorrect plateau mask");
    require(dng.camera(0,0).x==original.x && dng.limit[0]==65535,"Ceiling changed input scaling");
    const Vec almost{.7,65110./65535.,.64}, wb{2,1,1.8};
    for(auto mode:{Recovery::Conservative,Recovery::Guided}) {
        const auto repaired=dng.recover(8,3,almost,0,wb,mode);
        require(repaired.x==almost.x && repaired.z==almost.z && repaired.y>1.15,
                "Near-ceiling quantization hole");
        require(dng.recover(8,3,{.7,.91,.64},0,wb,mode).y==.91,
                "Repair outside the transition");
    }
    require(dng.recover(8,3,almost,0,wb,Recovery::Off).y==almost.y,"Off changed the shoulder");
    dng.pixels.back()=65535;
    dng.classifySites(true);
    require(!dng.fileCeiling && dng.clipped==1,"Declared white takes precedence");
    dng.pixels.back()=12000;
    dng.pixels[3*202]=12000;
    dng.black[0]=64;
    dng.classifySites(true);
    require(!dng.fileCeiling,"Black offset requires declared limits");
    dng.black[0]=0;
    for(auto &v:dng.pixels)if(v==65111)v=60000;
    dng.classifySites(true);
    require(!dng.clipped,"Do not promote a low maximum to white");
}

struct Error {
    double peak=0;
    void add(Vec actual,Vec expected) {
        for(int c=0;c<3;++c) {
            require(std::isfinite(actual[c]),"Non-finite color");
            peak=std::max(peak,std::abs(actual[c]-expected[c]));
        }
    }
};
void checkProfileShadows() {
    // Balanced camera RGB from shaded blue paint on an ILCE-7RM3.
    // Both X and Y used to stick to the training floor at this exposure.
    const auto lamp=Profile::installed(dataRoot(),"sony-ilce-7rm3").resolve("Sun-50");
    const Vec blue{.00630023,.0130784,.0229486};
    bool extended=false;
    auto xyz=lamp->xyz(blue,&extended);
    require(extended,"Shadow lookup missing from range extension");
    Error reference,placement;
    reference.add(xyz,{.006835817,.007925223,.020273036});
    const double gain=std::exp2(1.5);
    placement.add(xyz*gain,lamp->xyz(blue*gain));
    require(reference.peak<1e-6 && placement.peak<1e-4,"Blue shadow changed hue with placement");
    double previous=0;
    for(int i=-192;i<=192;++i) {
        auto value=lamp->xyz(blue*std::exp2(i/64.));
        require(value.y>previous,"Blue shadow reversed along the exposure ramp");
        previous=value.y;
    }
    Error fallback;
    for(Vec v:{Vec{},Vec{-.001,.01,.02},Vec{.02,.02,.02},Vec{.003,.003,.045}})
        fallback.add(lamp->xyz(v),lamp->linear*v);
    require(fallback.peak<1e-12,"Signed, neutral or saturated shadow lost its matrix fallback");
    for(double peak:{.05,.10}) {
        const Vec v{peak*.42,peak*.62,peak};
        auto center=lamp->xyz(v,&extended);
        require(extended==(peak<.10),"Unexpected extension at shadow transition");
        const Vec delta=v*1e-5;
        Error slopes;
        slopes.add((center-lamp->xyz(v-delta))*1e5,(lamp->xyz(v+delta)-center)*1e5);
        require(slopes.peak<1e-4,"Shadow transition is not smooth");
    }
}

template<class F>
int rows(QString file,F function) {
    QFile table(QString(TEST_DIR)+"/"+file+".csv");
    require(table.open(QIODevice::ReadOnly),"Missing reference CSV");
    int count=0;
    while(!table.atEnd()) {
        auto line=table.readLine().trimmed().split(',');
        auto vector=[&](int i)->Vec{return {line.at(i).toDouble(),line.at(i+1).toDouble(),line.at(i+2).toDouble()};};
        function(line,vector);++count;
    }
    return count;
}
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
        auto p=Profile::installed(dataRoot());
        auto capture=p.resolve("Honeycomb-4690");
        const auto &a=*capture;
        require(p.lights.size()==57,"Expected 56 camera anchors and one capture anchor");
        Error xyz,ap1,srgb,p3;
        int count=rows("patches",[&](auto,auto v){
            auto value=a.xyz(v(0));
            xyz.add(value,v(3));ap1.add(a.toAP1*value,v(6));
        });
        printf("%d patch and range vectors, max XYZ %.3g AP1 %.3g\n",count,xyz.peak,ap1.peak);
        require(count==1742 && xyz.peak<1.e-8 && ap1.peak<1.e-8,"Color transform mismatch");
        int n=rows("pixels",[&](auto,auto v){
            srgb.add(openDrt(v(5),0),v(8));p3.add(openDrt(v(5),1),v(11));
        });
        printf("%d OpenDRT vectors, max sRGB %.3g P3 %.3g\n",n,srgb.peak,p3.peak);
        require(n==864 && srgb.peak<2.e-5 && p3.peak<2.e-5,"Display transform mismatch");
        Catalog data;
        checkTone(data);
        checkProfileShadows();
        checkDxoCeiling();
        // A clipped blue patch surrounded by intact samples of the same hue.
        RawPhoto patch;
        patch.linear=true;patch.crop=QRect(0,0,11,11);patch.sensorSize=patch.crop.size();
        patch.limit={1000,1000,1000,0};
        patch.flags.resize(121);
        for(int i=0;i<121;++i)patch.pixels.insert(patch.pixels.end(),{200,300,600});
        Vec input{.5,.75,1},wb{1,1,.5};
        auto guided=patch.recover(5,5,input,4,wb,Recovery::Guided);
        require(guided.x==input.x && guided.y==input.y && std::abs(guided.z-1.5)<1.e-9,"Channel ratio recovery");
        require(patch.recover(5,5,input,4,wb,Recovery::Off).z==1 &&
                patch.recover(5,5,input,7,wb,Recovery::Off).z==1 &&
                patch.recover(5,5,input,4,wb,Recovery::Conservative).z==1.25,"Balanced channel mean");
        for(auto mode:{Recovery::Conservative,Recovery::Guided}) {
            auto neutral=patch.recover(5,5,input,7,wb,mode)*wb;
            require(neutral.x==.75 && neutral.x==neutral.y && neutral.x==neutral.z,"White cast in clipped core");
        }
        checkRecoveryEdges();
        checkRecoveryRim();
        checkBalance(patch,p,data);
        checkSpatialExport(patch,p,data);
        if(argc==3 && QString::fromUtf8(argv[1])=="--nikon-samples") {
            const QDir root(QString::fromUtf8(argv[2]));
            for(int body:{3400,5600}) {
                const auto expected=QString("Nikon D%1").arg(body);
                bool foundExpected=false;
                const QDir folder(root.filePath(QString("ND%1").arg(body)));
                const auto files=folder.entryList({"*.nef"},QDir::Files);
                require(!files.isEmpty(),"Missing Nikon sample");
                for(const auto &file:files) {
                    const auto path=folder.filePath(file);
                    auto raw=RawPhoto::open(path);
                    auto edit=raw->defaults(data);
                    // The ND5600 collection also contains D3500 shots, including
                    // the 168581 sunset. Check the profile against the file's model.
                    const bool d3500=raw->matrixCamera.endsWith("D3500",Qt::CaseInsensitive);
                    const auto name=d3500?p.camera:expected;
                    foundExpected|=name==expected;
                    require(raw->format=="NEF" && !raw->matrixOnly() && edit.camera==name &&
                            data.cameras.contains(name) && edit.wb=="As shot","Nikon profile selection");
                    if(d3500)
                        require(raw->profile->digest==p.digest,"Wrong D3500 profile for recovery sample");
                    else
                        require(!raw->calibrated && !raw->profile->lights.contains("Honeycomb-4690"),"Inherited chart calibration");
                    if(!raw->profile->testSource.isEmpty()) {
                        require(raw->metadata(edit)["testProfileSource"]==p.camera && raw->profile->ssfHash==p.ssfHash &&
                                raw->profile->digest!=p.digest,"Test profile provenance");
                    }
                    auto thumb=data.defaults;
                    QStringList lights;
                    QString matrix;
                    if(!RawPhoto::thumbnail(path,thumb,lights,matrix).isNull())
                        require(thumb==edit && lights==raw->profile->lights.keys(),"Nikon thumbnail profile");
                    for(auto mode:{"Off","Conservative","Guided"}) {
                        edit.recovery=mode;
                        auto frame=raw->render(edit,data,0,false,RenderMode::Preview);
                        require(!frame.pixels.isNull(),"Nikon recovery preview");
                        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_METAL"))
                            require(frame.metalCamera && frame.metalSensor,"Missing Nikon Metal conversion");
                    }
                    printf("%s %s limit %d, clipped %d\n",qPrintable(name),qPrintable(file),raw->limit[0],raw->clipped);
                }
                require(foundExpected,"Missing sample for the requested Nikon body");
            }
            return 0;
        }
        if(argc==3 && QString::fromUtf8(argv[1])=="--canon-pairs") {
            const QDir root(QString::fromUtf8(argv[2]));
            for(int body:{5,6}) {
                const auto name=QString("Canon EOS R%1 Mark II").arg(body);
                const auto sensor=body==5?QSize(8192,5464):QSize(6000,4000);
                const QDir folder(root.filePath(QString("CR%1II").arg(body)));
                const auto files=folder.entryList({"*.cr3"},QDir::Files);
                require(!files.isEmpty(),"Missing Canon CR3 samples");
                for(const auto &file:files) {
                    const auto original=RawPhoto::open(folder.filePath(file));
                    const auto path=folder.filePath("_ldng/"+QFileInfo(file).completeBaseName()+".dng");
                    const auto linear=RawPhoto::open(path);
                    require(original->format=="CR3" && !original->linear && linear->linear &&
                            original->profile->digest==linear->profile->digest,"Canon profile mismatch");
                    require(original->crop.size()==sensor && linear->crop.size()==sensor &&
                            original->size()==linear->size(),"Canon crop or orientation mismatch");
                    if(linear->sensorSize!=sensor)checkFullDng(*linear,data);
                    for(int i=0;i<3;++i)
                        require(std::abs(original->asShot[i]-linear->asShot[i])<.001,"Canon WB mismatch");
                    for(const auto &raw:{original,linear}) {
                        const auto edit=raw->defaults(data);
                        require(edit.camera==name && data.cameras.contains(name) && edit.wb=="As shot" &&
                                edit.lamp=="Sun-50" && raw->profile->lights.size()==56,"Canon defaults");
                        const auto frame=raw->render(edit,data,0,false,RenderMode::Preview);
                        require(!frame.pixels.isNull() && frame.pixels.size()==raw->size()/4,"Canon preview");
                        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_METAL"))
                            require(frame.metalCamera && frame.metalSensor,"Missing Canon Metal conversion");
                        printf("%s %s %s %dx%d  %s  sensor %d camera %d\n",
                            qPrintable(QFileInfo(raw->path).fileName()),qPrintable(name),qPrintable(raw->profile->revision),
                            raw->size().width(),raw->size().height(),qPrintable(raw->cropSource),
                            frame.metalSensor,frame.metalCamera);
                        fflush(stdout);
                    }
                }
            }
            return 0;
        }
        if(argc==3 && QString::fromUtf8(argv[1])=="--olympus-pairs") {
            QDir folder(QString::fromUtf8(argv[2]));
            const auto files=folder.entryList({"*.ORF"},QDir::Files);
            require(!files.isEmpty(),"Missing Stylus ORF files");
            int count=0,migrated=0;
            double delta=0;
            for(const auto &name:files) {
                auto orf=RawPhoto::open(folder.filePath(name));
                auto path=folder.filePath("_ldng/"+QFileInfo(name).completeBaseName()+".dng");
                auto dng=RawPhoto::open(path);
                require(orf->format=="ORF" && dng->linear && !orf->matrixOnly() && !dng->matrixOnly() &&
                    orf->profile->camera=="Olympus Stylus 1" && orf->profile->digest==dng->profile->digest,
                    "ORF and Linear DNG should use the same installed Stylus profile");
                require(orf->size()==dng->size() && orf->crop.size()==QSize(3968,2976) &&
                    dng->crop.x()==(dng->sensorSize.width()-3968)/2,"Paired geometry");
                for(int i=0;i<3;++i)delta=std::max(delta,std::abs(orf->asShot[i]-dng->asShot[i]));
                auto e=dng->defaults(data);
                auto old=readSidecar(path);
                migrated+=restoreSettings(old,data,e,dng->profile->lights.keys(),dng->matrixCamera);
                require(!e.matrixOnly() && e.camera==orf->profile->camera,"Matrix fallback persisted");
                if(!old.isEmpty()) {
                    auto prior=old["settings"].toObject();
                    for(auto key:{"contrast","ev","place","temp","tint","recovery","addSat","subSat"})
                        if(prior.contains(key))require(prior[key]==e.json()[key],"Lost a saved adjustment");
                }
                auto rawView=orf->render(orf->defaults(data),data,0,false);
                auto linearView=dng->render(e,data,0,false);
                require(!rawView.pixels.isNull() && rawView.pixels.size()==linearView.pixels.size(),"Paired previews");
                printf("%d %s %dx%d -> %dx%d %s\n",++count,qPrintable(name),dng->sensorSize.width(),dng->sensorSize.height(),
                    dng->size().width(),dng->size().height(),qPrintable(e.lamp));fflush(stdout);
            }
            printf("%d pairs, %d older matrix edits restored, maximum gain difference %.8g\n",count,migrated,delta);
            return 0;
        }
        if(argc==3 && QString::fromUtf8(argv[1])=="--xz2") {
            QDir folder(QString::fromUtf8(argv[2]));
            QTemporaryDir empty;
            require(empty.isValid() && QDir().mkpath(empty.filePath("cameras")),"Temporary library");
            QFile index(empty.filePath("cameras/index.json"));
            require(index.open(QIODevice::WriteOnly),"Temporary index");
            index.write(R"({"schema":"ssf-works.measurements/1","cameras":{}})");index.close();
            const auto orf=folder.filePath("orf/PC170023.ORF");
            auto fallback=RawPhoto::open(orf,empty.path());
            require(fallback->matrixOnly() && fallback->defaults(data).lamp=="LibRaw matrix","ORF fallback lost");
            for(auto file:{"orf/PC170023.ORF","dng/PC170023.dng"}) {
                auto raw=RawPhoto::open(folder.filePath(file));
                auto e=raw->defaults(data);
                printf("%s %s %s %dx%d %lld lights\n",file,qPrintable(e.camera),qPrintable(raw->profile->revision),
                    raw->size().width(),raw->size().height(),(long long)raw->profile->lights.size());
                require(e.camera=="Olympus XZ-2" && !raw->matrixOnly() && raw->profile->lights.size()==56 &&
                    e.lamp=="Sun-50" && e.wb=="As shot","XZ-2 profile or WB");
                require(raw->crop==QRect(8,10,3968,2976),"Unexpected XZ-2 framing");
                require(!raw->render(e,data,0,false).pixels.isNull(),"Missing XZ-2 preview");
            }
            return 0;
        }
        if(argc==3 && QString::fromUtf8(argv[1])=="--stylus") {
            QDir folder(QString::fromUtf8(argv[2]));
            for(auto file:{"can-1.ORF","_A290093.dng","can-1_ldng.dng"}) {
                auto raw=RawPhoto::open(folder.filePath(file));
                auto e=raw->defaults(data);
                printf("%s %s %s %dx%d %lld lights, gains %.5g 1 %.5g\n",file,qPrintable(e.camera),
                    qPrintable(raw->profile->revision),raw->size().width(),raw->size().height(),
                    (long long)raw->profile->lights.size(),raw->asShot.x,raw->asShot.z);
                require(e.camera=="Olympus Stylus 1" && !raw->matrixOnly() && raw->profile->lights.size()==56 &&
                    e.lamp=="Sun-50" && e.wb=="As shot","Stylus profile or WB");
                require(raw->size()==QSize(3968,2976),"Unexpected Stylus crop");
                require(!raw->render(e,data,0,false).pixels.isNull(),"Missing Stylus preview");
            }
            return 0;
        }
        if(argc==3 && QString::fromUtf8(argv[1])=="--linear") {
            QDir folder(QString::fromUtf8(argv[2]));
            auto files=folder.entryList({"*.dng"},QDir::Files);
            require(!files.isEmpty(),"No Linear DNGs");
            for(const auto &name:files) {
                auto r=RawPhoto::open(folder.filePath(name));
                auto e=r->defaults(data);
                require(e.recovery=="Guided","Linear DNG must default to Guided");
                require(r->linear && r->crop.size()==QSize(6000,4000) && e.lamp=="Sun-50","D3500 Linear DNG framing");
                const QSize upright=r->orientation>=5?QSize(4000,6000):QSize(6000,4000);
                auto frame=r->render(e,data,0,false);
                require(r->size()==upright && frame.pixels.size()==upright/4,"Linear preview size");
                printf("%s %dx%d -> %dx%d at %d,%d   %s   clip %d\n",qPrintable(name),
                    r->sensorSize.width(),r->sensorSize.height(),r->size().width(),r->size().height(),
                    r->crop.x(),r->crop.y(),qPrintable(r->sensorDigest),r->clipped);
                if(name=="DSC_5630.dng") {
                    int core=0;
                    for(int y=3220;y<3350;++y)for(int x=735;x<1050;++x) {
                        quint8 mask=0;
                        Vec v=r->camera(x,y,nullptr,&mask);
                        if(mask!=7)continue;
                        ++core;
                        auto white=r->recover(x,y,v,mask,r->gains(e),Recovery::Conservative)*r->gains(e);
                        require(std::abs(white.x-white.y)+std::abs(white.z-white.y)<1.e-9,"Handrail color cast");
                    }
                    require(core>0,"No clipped handrail pixels");
                    e.recovery="Conservative";
                    auto conservative=r->render(e,data,0,false);
                    require(conservative.sensorMask==frame.sensorMask && conservative.pixels!=frame.pixels,"Recovery and file mask");
                    for(int y=0;y<frame.pixels.height();++y)for(int x=0;x<frame.pixels.width();++x)
                        if(!frame.sensorMask.constScanLine(y)[x])
                            require(frame.pixels.pixel(x,y)==conservative.pixels.pixel(x,y),"Recovery changed a trusted RGB pixel");
                    checkFullDng(*r,data);
                }
            }
            return 0;
        }
        for(int i=1;i<argc;++i) {
            auto r=RawPhoto::open(QString::fromUtf8(argv[i]));
            auto e=r->defaults(data);
            require(r->calibrated && r->clipped==0 && r->underBlack>0 &&
                r->size()==QSize(6000,4000) && e.lamp=="Sun-50","DSC_9435 calibration failed");
            printf("%s %s  M13 %.10f, below black %d, clipped %d\n",qPrintable(r->format),qPrintable(r->decoder),r->scale,r->underBlack,r->clipped);
            // A background render must still identify the chart by its bytes
            // and verify the sensor samples before using the measured scale.
            const auto strip=RawPhoto::filmstripPreview(r->path,Framing::Camera,e,e,data,0);
            require(!strip.isNull() && strip==r->render(e,data,0,false,RenderMode::Preview).screen,
                    "Calibrated filmstrip preview differs from development");
            if(r->format=="DNG") {
                require(e.recovery=="Guided","Bayer DNG must default to Guided");
                auto guided=r->render(e,data,0,false);
                e.recovery="Off";
                auto clean=r->render(e,data,0,false);
                require(clean.pixels==guided.pixels && clean.sensorMask==guided.sensorMask,
                        "Recovery changed a trusted Bayer pixel");
                Error camera,linear;
                rows("pixels",[&](auto row,auto v) {
                    auto rgb=r->camera(row[0].toInt(),row[1].toInt());
                    camera.add(rgb,v(2));
                    linear.add(a.ap1(rgb*a.wb*r->scale),v(5));
                });
                printf("Sensor RGB %.3g, developed AP1 %.3g\n",camera.peak,linear.peak);
                require(camera.peak<1.e-9 && linear.peak<1.e-8,"Demosaicing or scaling mismatch");
            }
        }
    }catch(const std::exception &ex) {
        fprintf(stderr,"%s\n",ex.what());return 1;
    }
}
