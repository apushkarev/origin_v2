#include "film.h"
#include "display.h"
#include "raw.h"
#include "scopes.h"
#include "wave_kernel.h"
#include "skin_kernel.h"
#include "edits.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <algorithm>
#include <QtEndian>
#include <QTemporaryDir>
#include <QFile>
#include <cstdio>
#include <cmath>

using namespace origin;
namespace {
void check(bool value,const char *message){if(!value)fail(message);}

void endpoints(const Catalog &catalog) {
    for(auto mode:{AutoCurve::PerChannel,AutoCurve::DarkLight}) {
        AutoHistogram stats(mode,0);
        for(int i=0;i<999;++i)stats.add({.46,.49,.51});
        stats.add({.06,.12,.08});
        stats.add({.10,.08,.04});
        stats.add({.94,.91,.95});
        stats.add({.90,.95,.91});
        for(int i=0;i<997;++i)stats.add({.25,.6,.79});
        const auto levels=stats.levels();
        if(mode==AutoCurve::PerChannel) {
            check(std::abs(levels.black.x-.25)<.001 && std::abs(levels.white.y-.60)<.001,
                  "Per-channel clipping thresholds");
        } else {
            check(std::abs(levels.black.x-.08)<.001 && std::abs(levels.white.y-.93)<.001,
                  "Averaged dark and light RGB endpoints");
        }
        check(levels.map(-.1,0)==0 && levels.map(1.1,0)==1,"Clamping");
        AutoHistogram uniform(mode,1);
        uniform.add({.8,.4,.02});
        check(uniform.levels().map(.37,0)==.37,"Constant field amplified");
        auto e=catalog.defaults;
        e.autoCurve=mode;
        auto back=catalog.defaults;
        restoreSettings({{"settings",e.json()}},catalog,back,{});
        check(e==back,"Auto curve sidecar round trip");
    }
    auto e=catalog.defaults;
    auto record=e.json();
    record.remove("autoCurve");
    restoreSettings({{"settings",record}},catalog,e,{});
    check(e.autoCurve==AutoCurve::Off,"Missing auto mode changed old edit");
    record["autoCurve"]="invalid";
    bool caught=false;
    try {restoreSettings({{"settings",record}},catalog,e,{});}catch(const std::exception &){caught=true;}
    check(caught,"Invalid auto mode accepted");
}

int difference(const QImage &x,const QImage &y) {
    check(x.size()==y.size() && !x.isNull(),"Image geometry");
    int peak=0;
    for(int row=0;row<x.height();++row)for(int col=0;col<x.width();++col) {
        const auto a=x.pixel(col,row),b=y.pixel(col,row);
        for(int shift:{0,8,16})peak=std::max(peak,std::abs(int((a>>shift)&255)-int((b>>shift)&255)));
    }
    return peak;
}

// Ordinary CI also exercises CPU fallback. For a hardware check, set
// ORIGIN_REQUIRE_D3D12=1 on Windows or ORIGIN_REQUIRE_METAL=1 on macOS.
void compare(const Frame &cpu,const Frame &gpu,bool signedStress=false) {
    check(!cpu.gpuPreview(),"Reference used the preview renderer");
    check(gpu.direct3d || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_D3D12"),"Expected a Direct3D 12 preview");
    check(gpu.metal || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"),"Expected a Metal preview");
    check(gpu.metalCamera || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_METAL"),"Expected Metal camera conversion");
    check(gpu.metalSensor || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_METAL"),"Expected Metal sensor reconstruction");
    check(gpu.direct3dCamera || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_D3D12"),"Missing Direct3D camera conversion");
    check(gpu.direct3dSensor || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_D3D12"),"Missing Direct3D sensor reconstruction");
    if(qEnvironmentVariableIsSet("ORIGIN_SENSOR_CPU"))
        check(!gpu.direct3dSensor && !gpu.metalSensor,"CPU sensor override ignored");
    check(!cpu.gpuCamera() && !cpu.direct3dSensor && !cpu.metalSensor,"Camera cache leaked into CPU reference");
    check(cpu.sensorMask==gpu.sensorMask && cpu.levels.json()==gpu.levels.json(),"Preview metadata mismatch");
    check(std::abs(cpu.extensionFraction-gpu.extensionFraction)<.0001,"Profile extension count");
    const auto reference=cpu.scopeValues(),preview=gpu.scopeValues();
    check(!reference.empty() && cpu.sampleColumns==gpu.sampleColumns && reference.size()==preview.size(),"Preview sample shape");
    double scene=0,display=0,nearZero=0;
    for(size_t j=0;j<reference.size();++j) {
        const auto &a=reference[j],&b=preview[j];
        check(std::abs(a.x-b.x)<1e-6,"Incorrect scope column");
        for(int c=0;c<4;++c) {
            check(std::isfinite(b.scene[c]) && std::isfinite(b.display[c]),"Non-finite scope sample");
            const auto delta=std::abs(double(a.scene[c])-b.scene[c]);
            // A signed-channel CAT sum near zero can amplify float camera
            // rounding in log coordinates. For the synthetic HDR stress ramp
            // only, bound both linear and log error if two channels overflow.
            if(signedStress && gpu.metalCamera && c<3 &&
               a.scene[(c+1)%3]==1 && a.scene[(c+2)%3]==1 && delta>=.001) {
                auto linear=[](double x){return .18*std::exp2(x*12-8);};
                nearZero=std::max(nearZero,std::abs(linear(a.scene[c])-linear(b.scene[c])));
                check(nearZero<1e-4 && delta<.004,"Excessive near-zero AP1 error");
            } else if(delta>=.001) {
                std::fprintf(stderr,"Scope sample %zu channel %d, delta %.8g, CPU (%g %g %g %g), preview (%g %g %g %g)\n",
                             j,c,delta,a.scene[0],a.scene[1],a.scene[2],a.scene[3],
                             b.scene[0],b.scene[1],b.scene[2],b.scene[3]);
                fail("Preview and CPU scene scopes differ");
            }
            scene=std::max(scene,delta);
            display=std::max(display,std::abs(double(a.display[c])-b.display[c]));
        }
    }
    const int peak=difference(cpu.pixels,gpu.pixels);
    std::printf("%s %dx%d   max RGB %d   scene %.8g   display %.8g\n",
                gpu.direct3d?"D3D12":gpu.metal?"Metal":"CPU",cpu.pixels.width(),cpu.pixels.height(),peak,scene,display);
    if(nearZero>0)std::printf("HDR stress ramp, near-zero channel max linear error %.8g\n",nearZero);
    check(peak<=1 && display<.001,"Preview and CPU output differ");
}

void signedInputs(const Catalog &catalog) {
    RawPhoto raw;
    raw.profile=std::make_shared<Profile>(Profile::installed(dataRoot()));
    raw.asShot={1,1,1};
    raw.linear=true;
    raw.crop=QRect(0,0,513,173);
    raw.sensorSize=raw.size();
    raw.black={512,512,512,0};
    raw.limit={16383,16383,16383,0};
    raw.scale=2;
    for(int y=0;y<raw.size().height();y++)for(int x=0;x<raw.size().width();x++) {
        int v=y<4?512+y-2:x*32;
        for(int c=0;c<3;c++) {
            int sample=y<40?v:y<88?(c==y%3?v:512):(v*(c+1)+y*13)%16384;
            raw.pixels.push_back(quint16(sample));
        }
        raw.flags.push_back(x==512?7:0);
    }
    auto e=raw.defaults(catalog);
    auto render=[&](int target){
        const auto ref=raw.renderFit(e,catalog,target,raw.size());
        const auto frame=raw.renderFit(e,catalog,target,raw.size(),RenderMode::Preview);
        compare(ref,frame,true);
        // Isolate the grading passes on exactly the same linear camera input.
        // Enforce the original log tolerance for every sample, including HDR.
        if(frame.gpuCamera()) {
            qputenv("ORIGIN_PROFILE_CPU","1");
            const auto graded=raw.renderFit(e,catalog,target,raw.size(),RenderMode::Preview);
            qunsetenv("ORIGIN_PROFILE_CPU");
            check(graded.gpuPreview() && !graded.gpuCamera(),"Missing shared-input GPU grade");
            const auto a=ref.scopeValues(),b=graded.scopeValues();
            check(a.size()==b.size(),"Missing shared-input samples");
            for(size_t j=0;j<a.size();++j)for(int c=0;c<4;++c)
                check(std::abs(a[j].scene[c]-b[j].scene[c])<.001,"Shared-input CAT parity");
        }
    };
    render(0);
    e.values["ev"]=2.7;e.values["place"]=.35;
    e.values["temp"]=4800;e.values["tint"]=-15;
    e.values["rgbContrast"]=23;e.values["contrast"]=-12;e.values["pivot"]=.27;
    e.values["blacks"]=-41;e.values["whites"]=23;
    e.values["subSat"]=45;e.values["addSat"]=14;
    e.curves[0][0]={{0,.01},{.24,.27},{.54,.67},{.9,.78},{1,1}};
    e.curves[0][2]={{.02,0},{.3,.26},{.66,.79},{.95,1}};
    e.curves[1][1]={{0,.05},{.5,.54},{.67,.46},{1,.97}};
    e.curves[1][3]={{.02,0},{.94,1}};
    render(0);render(1);
    e.values["ev"]=-1.35;e.values["subSat"]=-24;e.values["addSat"]=-16;
    e.toneFilter=ToneFilter::Legacy;
    e.values["shadowAmount"]=.4;e.values["highlightAmount"]=-.6;
    e.bypassed.insert("cat");
    render(1);
    if(!qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU")) {
        qputenv("ORIGIN_PREVIEW_CPU","1");
        auto forced=raw.renderFit(e,catalog,1,raw.size(),RenderMode::Preview);
        qunsetenv("ORIGIN_PREVIEW_CPU");
        check(!forced.gpuPreview() && !forced.gpuCamera() && forced.pixels==raw.renderFit(e,catalog,1,raw.size()).pixels,"CPU override");
    }
}

// Alternate preview settings while rendering the CPU reference in between.
// Fully clipped samples are reconstructed using WB and must be resampled
// after a WB change while recovery is enabled.
void cameraChanges(const Catalog &catalog) {
    RawPhoto raw;
    raw.profile=std::make_shared<Profile>(Profile::installed(dataRoot()));
    raw.asShot={1.2,1,1.5};
    raw.linear=true;
    raw.crop=QRect(0,0,107,79);
    raw.sensorSize=raw.size();
    raw.limit={12000,12000,12000,0};
    raw.scale=1;
    for(int y=0;y<raw.size().height();y++)for(int x=0;x<raw.size().width();x++) {
        bool clip=x<5;
        raw.pixels.push_back(clip?12000:1400+10*x);
        raw.pixels.push_back(clip?12000:2200+8*y);
        raw.pixels.push_back(clip?12000:1200+5*x);
        raw.flags.push_back(clip?7:0);
    }
    auto e=raw.defaults(catalog);
    auto run=[&] {
        auto gpu=raw.renderFit(e,catalog,0,raw.size(),RenderMode::Preview);
        compare(raw.renderFit(e,catalog,0,raw.size()),gpu);
        return gpu.pixels;
    };
    auto initial=run();
    e.values["place"]=.25;run();
    e.lamp="P5000";run();
    e.values["rawTint"]=12;run();
    e.wb="Follow source";run();
    for(auto mode:{"Off","Conservative","Guided"}) {
        e.recovery=mode;e.wb="As shot";run();
        e.wb="Sampled";e.sampled={{1.5,1,1.15}};run();
        e.wb="Follow source";run();
    }
    e=raw.defaults(catalog);
    check(run()==initial,"Changing camera inputs left stale pixels");
}

// The first row touches the sensor edge. The crop ends one site before
// the right and bottom edges, so both mirrored and real donors contribute.
void bayerPreviews(const Catalog &catalog) {
    const auto profile=std::make_shared<Profile>(Profile::installed(dataRoot()));
    constexpr int width=129,height=105;
    for(const auto &phase:std::array<std::array<int,4>,4>{{{0,1,1,2},{2,1,1,0},{1,0,2,1},{1,2,0,1}}}) {
        RawPhoto raw;
        raw.profile=profile;
        raw.sensorSize={width,height};
        raw.crop=QRect(0,0,width-1,height-1);
        raw.scale=.85;
        raw.asShot={1.65,1,1.28};
        raw.channels=phase;
        raw.black={490,512,530,506};
        raw.limit={15800,15800,15800,15800};
        raw.normalizer=15873.5;
        raw.clipStart={.96,.96,.96};
        for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
            const int k=2*(y&1)+(x&1),c=phase[k];
            bool clipped=(x<7 && y<9) || (c==0 && x>49 && x<60 && y>39 && y<57) ||
                         (x==width-1 && y==height-1);
            raw.pixels.push_back(clipped?16383:400+(x*83+y*127+533*c)%10300);
            raw.flags.push_back(clipped?1<<c:0);
        }
        auto e=raw.defaults(catalog);
        for(auto mode:{"Off","Conservative","Guided"}) {
            e.recovery=mode;
            for(auto raster:{raw.size(),raw.size()/4,QSize(53,47)}) {
                const auto cpu=raw.renderFit(e,catalog,0,raster);
                auto frame=raw.renderFit(e,catalog,0,raster,RenderMode::Preview);
                compare(cpu,frame);
                if(raster!=raw.size())continue;
                for(QRect region:{QRect(0,0,73,59),QRect(40,32,73,59),QRect(55,45,73,59)}) {
                    raw.refine(frame,e,catalog,0,{raster,region});
                    check(frame.detail.direct3dSensor==frame.direct3dSensor &&
                          frame.detail.metalSensor==frame.metalSensor,"Sensor renderer changed during pan");
                    check(frame.detail.pixels==frame.pixels.copy(region) &&
                          frame.detail.sensorMask==frame.sensorMask.copy(region),"Bayer pan seam");
                }
            }
        }
    }
}

void skinAngles() {
    // Walk the positive guide, towards both primary targets and its inverse.
    for(bool scene:{true,false})for(int offset:{-60,-13,0,13,60,180}) {
        const double angle=(120-offset)*std::acos(-1.)/180;
        const float u=.095*std::cos(angle),v=.095*std::sin(angle);
        const float r=.5f+1.5748f*v,b=.5f+1.8556f*u,g=(.5f-.2126f*r-.0722f*b)/.7152f;
        const auto pixel=skinPixel(r,g,b,.5f,scene);
        if(std::abs(offset)>21)check(qRed(pixel)==qBlue(pixel) && qGreen(pixel)==qRed(pixel),"Unrelated hue marked");
        else if(offset==0)check(qRed(pixel)>150 && qGreen(pixel)>150 && qBlue(pixel)<20,"Guide is not yellow");
        else if(offset>0)check(qRed(pixel)>150 && qGreen(pixel)<25,"Red shift reversed");
        else check(qGreen(pixel)>150 && qRed(pixel)<25,"Green shift reversed");
        Frame frame;
        frame.sampleColumns=1;
        frame.samples.append({.5f,{r,g,b,.5f},{r,g,b,.5f}});
        for(int gain:{1,2,4}) {
            auto cloud=vectorImage(frame,101,scene,gain,false,nullptr,true);
            int x=int((.5f+u*gain)*101),y=int((.5f-v*gain)*101);
            const auto dot=cloud.pixel(x,y);
            check(bool(qAlpha(dot))==(std::abs(offset)<=21),"Monitor moved or lost a sample");
            if(qAlpha(dot))check(std::abs(qRed(pixel)-.68*qRed(dot))<1 &&
                                  std::abs(qGreen(pixel)-.68*qGreen(dot))<1,"Scope and viewer disagree");
        }
    }
    check(skinPixel(.2f,.2f,.2f,.2f,false)==qRgb(51,51,51),"Neutral changed");
    check(skinInk(-.003f,.005f,true).weight==0,"Neutral noise detected as skin");
}

void waveformColors() {
    WaveSpec spec{1,1,1,1,0,0,0,1};
    const unsigned expected[]={0xff4a2b,0x57f56f,0x267aff};
    for(int k=0;k<3;++k) {
        Bin hits[3]{};
        hits[k]=4096*32;
        check((wavePixel(hits,spec,0)&0xffffff)==expected[k],"Unexpected waveform channel color");
    }
    Bin coincident[]={1300,1300,1300};
    const auto gray=wavePixel(coincident,spec,0);
    spec.mode=1;
    check(qRed(gray)==qGreen(gray) && qGreen(gray)==qBlue(gray) && gray==wavePixel(coincident,spec,0),
          "Tinted luma or neutral overlap");
}

void scopes(const Frame &gpu) {
    if(!gpu.gpuPreview() || qEnvironmentVariableIsSet("ORIGIN_SCOPES_CPU"))return;
    const bool required=qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SCOPES_METAL") || qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SCOPES_D3D12");
    bool accelerated=false;
    const auto bins=histogramBins(gpu,&accelerated);
    check(accelerated || !required,"Missing histogram shader");
    qputenv("ORIGIN_SCOPES_CPU","1");
    auto reference=histogramBins(gpu);
    qunsetenv("ORIGIN_SCOPES_CPU");
    check(bins==reference,"Scope histogram disagreement");
    if(!qEnvironmentVariableIsSet("ORIGIN_WAVEFORM_CPU")) {
        auto wave=waveImage(gpu,{245,156},false,0,true,&accelerated);
        check(accelerated || !required,"Missing mapped waveform");
        qputenv("ORIGIN_WAVEFORM_CPU","1");
        auto referenceWave=waveImage(gpu,{245,156},false,0,true);
        qunsetenv("ORIGIN_WAVEFORM_CPU");
        check(difference(wave,referenceWave)<=1,"Mapped waveform disagreement");
    }
    for(bool scene:{false,true})for(int gain:{1,2,4})for(bool filtered:{false,true}) {
        auto isolated=vectorImage(gpu,281,scene,gain,filtered,&accelerated,true);
        check(accelerated || !required,"Missing skin vectorscope");
        qputenv("ORIGIN_SCOPES_CPU","1");
        auto referenceSkin=vectorImage(gpu,281,scene,gain,filtered,nullptr,true);
        qunsetenv("ORIGIN_SCOPES_CPU");
        check(difference(isolated,referenceSkin)<=1,"Skin vectorscope color disagreement");
        for(int y=0;y<isolated.height();++y)for(int x=0;x<isolated.width();++x)
            check(qAlpha(isolated.pixel(x,y))==qAlpha(referenceSkin.pixel(x,y)),"Skin trace coverage disagreement");
        auto cloud=vectorImage(gpu,281,scene,gain,filtered,&accelerated);
        check(accelerated || !required,"Missing vectorscope shader");
        qputenv("ORIGIN_SCOPES_CPU","1");
        const auto expected=vectorImage(gpu,281,scene,gain,filtered);
        qunsetenv("ORIGIN_SCOPES_CPU");
        if(difference(cloud,expected)>1) {
            for(int y=0;y<cloud.height();++y)for(int x=0;x<cloud.width();++x) {
                auto a=cloud.pixel(x,y),b=expected.pixel(x,y);
                if(qAlpha(a)!=qAlpha(b) || std::abs(qRed(a)-qRed(b))>1 ||
                   std::abs(qGreen(a)-qGreen(b))>1 || std::abs(qBlue(a)-qBlue(b))>1) {
                    std::fprintf(stderr,"Vector scene %d gain %d filtered %d at %d,%d GPU %08x CPU %08x\n",
                                 scene,gain,filtered,x,y,a,b);
                    check(false,"Vectorscope disagreement");
                }
            }
        }
        for(int y=0;y<cloud.height();++y)for(int x=0;x<cloud.width();++x)
            check(qAlpha(cloud.pixel(x,y))==qAlpha(expected.pixel(x,y)),"Vectorscope density disagreement");
    }
}

void verify(const RawPhoto &raw,Edit e,const Catalog &catalog,QSize raster,int target) {
    auto proof=raw.renderFit(e,catalog,target,raster);
    auto gpu=raw.renderFit(e,catalog,target,raster,RenderMode::Preview);
    compare(proof,gpu);
    scopes(gpu);
    check(gpu.direct3dAuto || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_AUTO_D3D12"),"Missing Direct3D Auto Curves");
    if(qEnvironmentVariableIsSet("ORIGIN_AUTO_CPU"))check(!gpu.direct3dAuto && !gpu.metalAuto,"CPU Auto override ignored");
    check(gpu.metalAuto || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_AUTO_METAL"),"Missing Auto Curves shader");
    check(gpu.metalSpatial || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SPATIAL_METAL"),"Missing Metal filter");
    check(gpu.direct3dSpatial || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SPATIAL_D3D12"),"Missing Direct3D filter");
    auto view=raw.renderFit(e,catalog,target,{301,207},RenderMode::Preview);
    check(view.levels.json()==proof.levels.json(),"Resize changed automatic endpoints");
    const auto whole=view.pixels.cacheKey();
    auto move=[&](QRect part){
        auto overlap=view.viewport.area.intersected(part);
        int count=part.width()*part.height()-overlap.width()*overlap.height();
        raw.refine(view,e,catalog,target,{raster,part});
        check(view.detail.metalSensor==gpu.metalSensor && view.detail.direct3dSensor==gpu.direct3dSensor,
              "Unexpected detail sensor backend");
        check(view.detail.metalCamera==gpu.metalCamera && view.detail.direct3dCamera==gpu.direct3dCamera,
              "Unexpected detail camera backend");
        check(view.detail.metal==gpu.metal && view.detail.direct3d==gpu.direct3d,"Unexpected detail backend");
        check(view.newPixels==count,"Regenerated unchanged pixels");
        check(view.pixels.cacheKey()==whole && view.levels.json()==proof.levels.json(),"Pan changed Fit preview");
        check(difference(view.detail.pixels,proof.pixels.copy(part))<=1,"Tile edge mismatch");
        check(view.detail.sensorMask==proof.sensorMask.copy(part),"Wrong crop for sensor overlay");
        if(target==hdr::Target) {
            check(view.detail.edr.size()==part.size(),"Missing HDR zoom tile");
            for(int y=0;y<part.height();y+=7) {
                auto a=reinterpret_cast<const qfloat16 *>(view.detail.edr.constScanLine(y));
                auto b=reinterpret_cast<const qfloat16 *>(gpu.edr.constScanLine(y+part.top()))+4*part.left();
                for(int x=0;x<part.width()*4;x++)check(std::abs(float(a[x])-float(b[x]))<.01,"HDR pan overlap");
            }
        }
    };
    move({53,27,251,143});
    move({101,79,251,143});
    move({101,79,251,143});
    move({0,0,241,167});
    move({raster.width()-193,raster.height()-130,193,130});
    raw.refine(view,e,catalog,target,{});
    check(view.detail.pixels.isNull(),"Stale zoom on Fit");
}

void bypass(const RawPhoto &raw,const Catalog &c,Edit grade) {
    // Keep a non-default conversion throughout, then add every grading stage.
    grade.values["place"]=.4;
    grade.values["subSat"]=25;grade.values["addSat"]=-9;
    grade.curves[1][0]={{0,0},{.57,.69},{1,1}};
    grade.autoCurve=AutoCurve::DarkLight;
    auto base=raw.defaults(c);
    base.values["place"]=.4;
    const auto saved=grade;
    for(const auto &id:gradingSections)grade.bypassed.insert(id);
    check(c.effective(grade)==base,"Bypass leaked into conversion");
    auto restored=base;
    restoreSettings({{"settings",grade.json()}},c,restored,{});
    check(grade==restored,"Lost bypass or disabled values");
    auto legacy=grade.json();
    for(const auto &id:gradingSections)if(id!="cat")legacy.remove(id+"On");
    restoreSettings({{"settings",legacy}},c,restored,{});
    check(restored.bypassed==QSet<QString>{"cat"},"Old sidecar muted new sections");
    legacy["toneOn"]=0;
    bool rejected=false;
    try {restoreSettings({{"settings",legacy}},c,restored,{});}catch(const std::exception &){rejected=true;}
    check(rejected,"Malformed section flag accepted");

    const auto reference=raw.render(base,c,0,true);
    for(auto mode:{RenderMode::Reference,RenderMode::Preview}) {
        auto expected=raw.render(base,c,0,true,mode);
        auto actual=raw.render(grade,c,0,true,mode);
        check(actual.pixels==expected.pixels && actual.levels.json()==expected.levels.json(),
              "Bypassed preview differs from conversion");
        check(!actual.metalAuto && !actual.direct3dAuto && !actual.metalSpatial && !actual.direct3dSpatial,"Bypassed filter still ran");
        const QRect part(11,27,145,167);
        raw.refine(actual,grade,c,0,{raw.size(),part});
        check(difference(actual.detail.pixels,reference.pixels.copy(part))<=1,"Zoom applied disabled grade");
    }
    const auto demo=reference.pixels.scaled(128,80);
    const auto plain=render(demo,c,base,0).pixels;
    check(render(demo,c,grade,0).pixels==plain,"Gallery applied disabled grade");
    for(const auto &id:gradingSections) {
        auto one=grade;
        one.bypassed.remove(id);
        check(render(demo,c,one,0).pixels!=plain,"Re-enabling a single section had no effect");
        auto active=c.effective(one);
        check((active.autoCurve!=AutoCurve::Off)==(id=="autoCurve"),"Coupled Auto Curves");
        check((active.curves!=base.curves)==(id=="curves"),"Coupled manual curves");
        check((active.values["ev"]!=0)==(id=="tone"),"Coupled Scene Tone");
        check((active.values["shadowAmount"]!=0)==(id=="localTone"),"Coupled local tone");
    }
    grade.bypassed.clear();
    check(grade==saved,"Bypass changed stored settings");
}

void skinPreview(const RawPhoto &raw,Edit e,const Catalog &c) {
    e.autoCurve=AutoCurve::PerChannel;
    e.curves[1][2]={{0,0},{.4,.47},{1,1}};
    for(int target:{0,1}) {
        const auto clean=raw.render(e,c,target,true,RenderMode::Preview);
        check(clean.skin.isNull(),"Unexpected skin buffer");
        for(auto mode:{SkinView::Scene,SkinView::Display}) {
            auto gpu=raw.renderFit(e,c,target,raw.size(),RenderMode::Preview,mode);
            const auto cpu=raw.renderFit(e,c,target,raw.size(),RenderMode::Reference,mode);
            check(gpu.metal || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"),"Skin view fell back to CPU");
            check(gpu.direct3d || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_D3D12"),"Skin view fell back to CPU");
            check(clean.pixels==gpu.pixels && clean.screen==gpu.screen &&
                  clean.levels.json()==gpu.levels.json(),"Skin monitoring changed the grade");
            check(gpu.skin!=gpu.pixels && gpu.skin.size()==gpu.pixels.size(),"Missing skin view");
            check(difference(cpu.skin,gpu.skin)<=4,"CPU and GPU skin view mismatch");
            for(QRect part:{QRect(58,12,255,132),QRect(79,18,255,132)}) {
                raw.refine(gpu,e,c,target,{raw.size(),part});
                check(gpu.detail.direct3d==gpu.direct3d,"Skin zoom backend changed");
                check(difference(gpu.detail.skin,gpu.skin.copy(part))<=1,"Skin monitor changed across zoom or pan");
            }
        }
    }
}

// Test the order independently of the preview and export implementations.
// This raster has one scene scope sample per pixel. Decode unclipped traces
// with film off and pass them directly through the reference film renderer.
void filmOrder(const RawPhoto &raw,const Catalog &catalog,Edit e) {
    e.curves=catalog.defaults.curves;
    e.values["temp"]=6000;e.values["tint"]=0;
    e.values["preTemp"]=6000;e.values["preTint"]=0;
    QImage last;
    const FilmPass pass{FilmKey(e)};
    auto test=[&] {
        auto bypass=e;
        bypass.film.enabled=false;
        // With a straight Scene curve the shared CAT on the unprinted
        // grade must equal the input of the film's pre-simulation curve.
        bypass.values["temp"]=e.values["preTemp"];
        bypass.values["tint"]=e.values["preTint"];
        const auto graded=raw.renderFit(bypass,catalog,0,raw.size());
        const auto printed=raw.renderFit(e,catalog,0,raw.size(),RenderMode::Preview);
        const auto input=graded.scopeValues(),output=printed.scopeValues();
        check(input.size()==output.size() && !input.empty(),"Film order sample shape");
        const size_t step=(input.size()+32767)/32768;
        check(size_t(printed.preFilm.size())==(input.size()+step-1)/step,"Film histogram size");
        int checked=0;
        for(size_t i=0;i<input.size();i+=step*11) {
            const auto &sample=input[i].scene;
            for(int c=0;c<4;++c)
                check(std::abs(printed.preFilm[i/step].scene[c]-sample[c])<.001,"Incorrect pre-film histogram");
            if(std::min({sample[0],sample[1],sample[2]})<=0 ||
               std::max({sample[0],sample[1],sample[2]})>=1)continue;
            Vec v;
            for(int c=0;c<3;++c)v[c]=.18*std::exp2(double(sample[c])*12-8);
            auto expected=pass.apply(v);
            for(int c=0;c<3;++c) {
                double stops=std::clamp((std::log2(std::max(.000703125,expected[c])/.18)+8)/12,0.,1.);
                check(std::abs(output[i].scene[c]-stops)<.001,"Expected scene grade before film");
            }
            ++checked;
        }
        check(checked>200 && printed.pixels!=last,"Stale film result after changing a scene control");
        last=printed.pixels;
    };
    test();
    e.values["preTemp"]=8350;e.values["preTint"]=33;test();
    e.values["ev"]=-.4;test();
    e.values["rgbContrast"]=15;e.values["contrast"]=-25;test();
    e.values["subSat"]=41;e.values["addSat"]=22;test();
    e.values["shadowAmount"]=-.35;e.values["highlightAmount"]=.7;test();
    e.values["eq055"]=-38;test();

    const auto printed=raw.renderFit(e,catalog,0,raw.size(),RenderMode::Preview);
    e.curves[0][1]={{0,0},{.5,.62},{1,1}};
    const auto scene=raw.renderFit(e,catalog,0,raw.size(),RenderMode::Preview);
    auto post=e;
    post.values["temp"]=8350;post.values["tint"]=33;
    check(FilmKey(post)==FilmKey(e),"Post-CAT should reuse the print");
    const auto result=raw.renderFit(post,catalog,0,raw.size(),RenderMode::Preview);
    compare(raw.renderFit(post,catalog,0,raw.size()),result);
    check(result.pixels!=scene.pixels && result.preFilm.size()==scene.preFilm.size(),"Missing post-CAT");
    for(int i=0;i<scene.preFilm.size();++i)
        check(scene.preFilm[i].scene==result.preFilm[i].scene,"Post-CAT changed the film input");
    // Independently computed linear AP1 Bradford matrix at 8350 K and +33.
    const Matrix cat{{1.09456039,.0618619407,-.00464856012},{.00401314921,.958591272,.00159204202},
                     {-.000243932185,.00538027894,.803812041}};
    const auto unadapted=scene.scopeValues(),adapted=result.scopeValues();
    int matched=0;
    for(size_t i=0;i<unadapted.size();i+=37) {
        const auto &s=unadapted[i].scene;
        if(std::min({s[0],s[1],s[2]})<=0 || std::max({s[0],s[1],s[2]})>=1)continue;
        Vec v;
        for(int c=0;c<3;++c)v[c]=.18*std::exp2(double(s[c])*12-8);
        const Vec expected=cat*v;
        for(int c=0;c<3;++c) {
            const double x=std::clamp((std::log2(std::max(.000703125,expected[c])/.18)+8)/12,0.,1.);
            if(std::abs(adapted[i].scene[c]-x)>=.001) {
                std::fprintf(stderr,"Post-CAT sample %zu (%g %g %g), channel %d expected %.8g, got %.8g\n",
                             i,s[0],s[1],s[2],c,x,adapted[i].scene[c]);
                fail("Post-CAT must follow the manual Scene curve");
            }
        }
        ++matched;
    }
    check(matched>200,"Insufficient post-CAT samples");
    post.bypassed.insert("cat");
    check(raw.renderFit(post,catalog,0,raw.size(),RenderMode::Preview).pixels==scene.pixels,
          "Post-CAT bypass disabled the film CAT");
    post.bypassed.insert("preCat");
    check(raw.renderFit(post,catalog,0,raw.size(),RenderMode::Preview).pixels!=scene.pixels,
          "Film CAT bypass left the cached print active");
    e.autoCurve=AutoCurve::PerChannel;
    e.curves[1][0]={{0,0},{.5,.42},{1,1}};
    const auto display=raw.renderFit(e,catalog,0,raw.size(),RenderMode::Preview);
    check(scene.pixels!=printed.pixels && display.pixels!=scene.pixels,"Missing final curve");
    auto a=printed.scopeValues(),b=scene.scopeValues(),d=display.scopeValues();
    for(size_t i=0;i<a.size();i+=197)for(int c=0;c<3;++c) {
        double expected=c==0?evaluate(e.curves[0][1],a[i].scene[0]):a[i].scene[c];
        check(std::abs(expected-b[i].scene[c])<.001,"Manual Scene curve belongs after film");
        check(std::abs(b[i].scene[c]-d[i].scene[c])<1e-6,"Display curves affected scene");
    }
}

// A white point moved left along the top edge stretches this ramp, but
// the manual output still has headroom. Auto must not stretch it twice.
void galleryOrder(const Catalog &catalog) {
    QImage ramp(180,10,QImage::Format_RGB32);
    for(int x=0;x<ramp.width();++x)for(int y=0;y<ramp.height();++y)
        ramp.setPixel(x,y,qRgb(x+20,x+20,x+20));
    auto edit=catalog.defaults;
    edit.curves[1][0]={{0,0},{.9,1}};
    const auto manual=render(ramp,catalog,edit,0);
    const int top=qRed(manual.pixels.pixel(ramp.width()-1,0));
    check(top<245,"Test ramp needs headroom");
    for(auto mode:{AutoCurve::PerChannel,AutoCurve::DarkLight}) {
        edit.autoCurve=mode;
        const auto final=render(ramp,catalog,edit,0);
        check(std::abs(final.levels.white.x*255-top)<1,"Gallery ignored manual white point");
        int clipped=0;
        for(int x=0;x<ramp.width();++x)
            clipped+=qRed(final.pixels.pixel(x,0))==255;
        check(clipped==1,"Auto Curves clipped the gallery ramp twice");
    }
}

// For this small native raster the whole-photo grid and scope samples
// coincide. Derive the expected endpoints from the actual manual-only pass.
void manualFirst(const RawPhoto &raw,const Catalog &c,const Edit &edit,const Frame &result) {
    auto manual=edit;
    manual.autoCurve=AutoCurve::Off;
    const auto before=raw.render(manual,c,0,true);
    AutoHistogram reference(edit.autoCurve,0);
    for(const auto &p:before.scopeValues())reference.add({p.display[0],p.display[1],p.display[2]});
    const auto levels=reference.levels();
    check(levels.json()==result.levels.json(),"Automatic endpoints must include manual Display curves");
    const auto a=before.scopeValues(),b=result.scopeValues();
    check(a.size()==b.size() && !a.empty(),"Missing display samples");
    for(size_t i=0;i<a.size();i+=37)for(int k=0;k<3;++k) {
        check(std::abs(levels.map(a[i].display[k],k)-b[i].display[k])<1e-5,"Auto must be last");
        check(a[i].scene[k]==b[i].scene[k],"Auto changed the scene master");
    }
}

void hdrReferences() {
    for(auto [light,code]:{std::pair{0.f,0.f},{100.f,.50807842f},{203.f,.58068888f},{1000.f,.75182710f}}) {
        check(std::abs(hdr::pq(light)-code)<.00001,"ST 2084 encoding");
        check(std::abs(hdr::nits(code)-light)<.05,"ST 2084 EOTF");
    }
    for(auto [val,nits]:{std::pair{.18,14.31851},{1.,147.73858},{4.,488.19561}}) {
        const auto rgb=hdr::linear2020(openDrt({val,val,val},hdr::Target));
        for(int c=0;c<3;c++)check(std::abs(rgb[c]-nits)<.05,"HDR OpenDRT neutral");
    }
    for(float room:{1.f,1.25f,2.66f,5.f}) {
        double prior=0;
        for(int i=0;i<=1000;i++) {
            const auto p=hdr::monitor(Vec{1,.25,.5}*(i/hdr::white()),room);
            check(p.x>=prior && p.x<=room+.0001 && p.y==p.x*.25,"EDR rolloff");
            prior=p.x;
        }
    }
    check(hdr::height(0)==0 && hdr::height(1000)==1,"HDR waveform endpoints");
    check(std::abs(hdr::height(100)-hdr::height(10)*2+hdr::height(1))<.00001,"HDR log ticks");
    // A fully red 100-nit BT.2020 component contributes 26.27 nits Y.
    const float red=hdr::signal(100),y=hdr::signal(26.27f);
    const Sample sample{.5f,{},{red,0,0,y}};
    WaveSpec spec{1,1,1,1,0,0,0,1,1};
    check(std::abs(waveNits(&sample,spec,0).v[0]-100)<.03,"RGB nit scale");
    spec.mode=1;
    check(std::abs(waveNits(&sample,spec,0).v[2]-26.27)<.01,"Y nit scale");
}

// Measure complete synchronous RAW renders, including scope data, readback
// and Qt canvas conversion. The optional input is read without its sidecar.
void benchmark(const Catalog &catalog,const QString &path) {
    QElapsedTimer clock;
    clock.start();
    const auto raw=RawPhoto::open(path);
    const auto decode=clock.nsecsElapsed()/1e6;
    auto e=raw->defaults(catalog);
    const QSize raster=raw->size().scaled(1728,1152,Qt::KeepAspectRatio);
    auto render=[&](RenderMode mode){return raw->renderFit(e,catalog,0,raster,mode);};
    clock.restart();
    auto gpu=render(RenderMode::Preview);
    check(gpu.gpuPreview(),"Benchmark needs a hardware preview");
    std::printf("RAW decode %.2f ms, first preview %.2f ms, scope bytes %zu\n",
                decode,clock.nsecsElapsed()/1e6,gpu.scopeValues().size_bytes());
    compare(render(RenderMode::Reference),gpu);
    auto measure=[&](RenderMode mode,const char *key,const char *backend,bool camera) {
        const bool wb=key==QStringLiteral("wb");
        const bool filters=key==QStringLiteral("shadowAmount");
        const bool film=key==QStringLiteral("densityOffset");
        // A CPU reference must never evict the live GPU image in the app.
        // Give each timed path its own warmed cache for a fair comparison.
        raw->clearCache();
        e=raw->defaults(catalog);
        if(filters) {
            e.values["shadowAmount"]=.4;e.values["highlightAmount"]=-.65;
            e.values["shadowRadius"]=3;e.values["highlightRadius"]=1.5;
            for(auto band:{"eq005","eq01","eq016","eq03","eq055","eq1"})
                e.values[band]=17;
        }
        if(film) {
            e.film.enabled=true;
            e.film.before[0]={{0,0},{.45,.51},{1,1}};
            e.values["preTemp"]=7200;
        }
        auto next=render(mode);
        std::array<double,24> times;
        for(size_t i=0;i<times.size();++i) {
            if(wb) {
                // Guided repair depends on white balance. Changing a sampled
                // gain forces fresh reconstruction from the same source.
                e.wb="Sampled";
                e.recovery="Guided";
                e.sampled={{raw->asShot.x*(.88+.01*i),raw->asShot.y,raw->asShot.z}};
            } else if(filters)e.values[key]=.1+.03*i;
            else if(film)e.values[key]=(double(i)-12)*.01;
            else e.values[key]=(double(i)-12)*.05;
            clock.restart();
            next=render(mode);
            times[i]=clock.nsecsElapsed()/1e6;
            check(next.gpuPreview()==(mode==RenderMode::Preview) && next.gpuCamera()==camera,
                  "Benchmark backend changed");
            if(filters)check(next.direct3dSpatial!=qEnvironmentVariableIsSet("ORIGIN_SPATIAL_CPU"),
                             "Unexpected spatial renderer");
            if(film)check(next.direct3dFilm!=qEnvironmentVariableIsSet("ORIGIN_FILM_CPU"),
                          "Unexpected film renderer");
            if(wb)check(next.direct3dSensor!=qEnvironmentVariableIsSet("ORIGIN_SENSOR_CPU"),
                        "Unexpected sensor renderer");
        }
        std::sort(times.begin(),times.end());
        std::printf("%s %s, %zu frames, median %.2f ms, p95 %.2f ms\n",
                    backend,wb?"Guided WB":filters?"Shadows + six EQ bands":film?"Film density":
                    key==QStringLiteral("ev")?"Scene Exposure":"Profile EV",times.size(),
                    .5*(times[11]+times[12]),times[22]);
        return next;
    };
    const auto preview=gpu.direct3d?"D3D12":"Metal";
    if(gpu.direct3dSensor) {
        gpu=measure(RenderMode::Preview,"wb",preview,true);
        compare(render(RenderMode::Reference),gpu);
        qputenv("ORIGIN_SENSOR_CPU","1");
        auto previous=measure(RenderMode::Preview,"wb","CPU sensor + GPU camera and display",true);
        qunsetenv("ORIGIN_SENSOR_CPU");
        check(difference(previous.pixels,gpu.pixels)<=1 && previous.sensorMask==gpu.sensorMask,
              "Guided white balance comparison failed");
    }
    gpu=measure(RenderMode::Preview,"ev",preview,gpu.gpuCamera());
    compare(measure(RenderMode::Reference,"ev","CPU",false),gpu);
    if(gpu.gpuCamera()) {
        gpu=measure(RenderMode::Preview,"place",preview,true);
        compare(render(RenderMode::Reference),gpu);
        qputenv("ORIGIN_PROFILE_CPU","1");
        auto previous=measure(RenderMode::Preview,"place","CPU camera + GPU display",false);
        qunsetenv("ORIGIN_PROFILE_CPU");
        check(difference(previous.pixels,gpu.pixels)<=1,"Profile EV comparison failed");
    }
    if(gpu.direct3dCamera) {
        // Include dispatch and readback for the same warmed sample grid.
        for(bool useGpu:{true,false}) {
            if(!useGpu) {
                qputenv("ORIGIN_WAVEFORM_CPU","1");
                qputenv("ORIGIN_SCOPES_CPU","1");
                qputenv("ORIGIN_AUTO_CPU","1");
            }
            raw->clearCache();
            e=raw->defaults(catalog);
            e.autoCurve=AutoCurve::DarkLight;
            auto sample=render(RenderMode::Preview);
            auto timed=[&](const char *name,auto run) {
                std::array<double,9> times;
                for(int i=-1;i<int(times.size());i++) {
                    bool onGpu=false;
                    clock.restart();
                    run(i,onGpu);
                    if(i>=0)times[i]=clock.nsecsElapsed()/1e6;
                    check(onGpu==useGpu,"Analysis benchmark renderer changed");
                }
                std::sort(times.begin(),times.end());
                std::printf("%s %s, %zu frames, median %.2f ms\n",useGpu?"D3D12":"CPU",name,times.size(),times[4]);
            };
            timed("RGB waveform 640x360",[&](int,bool &onGpu) {
                waveImage(sample,{640,360},false,0,true,&onGpu);
            });
            timed("Vectorscope 360",[&](int,bool &onGpu) {
                vectorImage(sample,360,false,2,true,&onGpu);
            });
            timed("Dark/light + preview",[&](int i,bool &onGpu) {
                e.values["ev"]=.05*i;
                auto next=render(RenderMode::Preview);
                onGpu=next.direct3dAuto;
                check(next.direct3d,"Display changed in Auto benchmark");
            });
            if(!useGpu) {
                qunsetenv("ORIGIN_WAVEFORM_CPU");
                qunsetenv("ORIGIN_SCOPES_CPU");
                qunsetenv("ORIGIN_AUTO_CPU");
            }
        }
        // Isolate the cost of the stage under test. Both runs keep the same
        // camera and display path and vary one slider over 24 warmed frames.
        for(bool film:{false,true}) {
            const char *key=film?"densityOffset":"shadowAmount";
            const char *option=film?"ORIGIN_FILM_CPU":"ORIGIN_SPATIAL_CPU";
            gpu=measure(RenderMode::Preview,key,preview,true);
            qputenv(option,"1");
            const auto previous=measure(RenderMode::Preview,key,film?"CPU film":"CPU spatial",true);
            qunsetenv(option);
            check(difference(previous.pixels,gpu.pixels)<=1,"Grade comparison failed");
            compare(render(RenderMode::Reference),gpu);
        }
    }
}

void integration(const Catalog &c) {
    hdrReferences();
    QTemporaryDir temp;
    RawPhoto raw;
    raw.profile=std::make_shared<Profile>(Profile::installed(dataRoot()));
    raw.asShot={1.3,1,1.75};
    raw.linear=true;
    raw.crop=QRect(0,0,689,437);
    raw.sensorSize=raw.size();
    raw.limit={12000,12000,12000,0};
    raw.scale=1;
    raw.path=temp.filePath("photo.dng");
    QFile placeholder(raw.path);
    check(placeholder.open(QIODevice::WriteOnly),"Temporary source");
    placeholder.close();
    const auto native=raw.size();
    for(int y=0;y<native.height();++y)for(int x=0;x<native.width();++x) {
        raw.pixels.push_back(130+x*10+400*std::sin(.1*x)*std::sin(.3*y)+400);
        raw.pixels.push_back(70+y*10+(x>275?2400:0));
        raw.pixels.push_back(200+(x*81+y*171)%3800);
        raw.flags.push_back(x%47==0?1:0);
    }
    auto e=raw.defaults(c);
    e.values["eq055"]=42;e.values["eq1"]=-27;
    e.values["shadowAmount"]=.6;e.values["highlightAmount"]=-.8;
    e.values["shadowRadius"]=3;e.values["highlightRadius"]=1.5;
    e.values["temp"]=5850;e.values["ev"]=.3;
    e.curves[0][1]={{0,0},{.5,.58},{1,1}};
    auto film=e;
    film.film.enabled=true;
    film.film.before[0]={{0,0},{.45,.51},{1,1}};
    film.values["preTemp"]=7600;film.values["preTint"]=-13;
    film.values["printGamma"]=.22;
    film.values["trimGammaB"]=.2;
    const auto before=raw.renderFit(e,c,0,native,RenderMode::Preview);
    auto printed=raw.renderFit(film,c,0,native,RenderMode::Preview);
    check(!before.preFilm.isEmpty() && before.preFilm.size()==printed.preFilm.size(),"Missing film input histogram");
    check(printed.pixels!=before.pixels,"Missing simulation");
    check(printed.metalFilm || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"),"Film fell back to CPU");
    if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_FILM_D3D12")) {
        check(printed.direct3dFilm,"Film fell back to CPU");
        check(printed.direct3dSpatial,"Missing spatial filters before film");
    }
    compare(raw.renderFit(film,c,0,native),printed);
    raw.refine(printed,film,c,0,{native,{31,27,303,200}});
    check(difference(printed.pixels.copy(31,27,303,200),printed.detail.pixels)<=1,"Film tile mismatch");
    check(printed.detail.metalFilm==printed.metalFilm && printed.detail.direct3dFilm==printed.direct3dFilm,"Film zoom renderer");
    filmOrder(raw,c,film);
    if(hdrOutputEnabled) {
        auto hdrFilm=film;
        hdrFilm.values["ev"]=2;
        auto hdrFrame=raw.renderFit(hdrFilm,c,hdr::Target,native,RenderMode::Preview);
        check(hdrFrame.edr.size()==native,"Missing half-float fit buffer");
        check(hdrFrame.metal || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"),"HDR preview fallback");
        const auto samples=hdrFrame.scopeValues();
        check(samples.size()==size_t(native.width()*native.height()),"Wrong HDR grid");
        for(size_t i=0;i<samples.size();i+=71) {
            const auto &s=samples[i].display;
            const auto linear=hdr::linear2020({s[0],s[1],s[2]});
            check(std::abs(hdr::y2020(linear)-hdr::nits(s[3]*hdr::peakCode()))<.15,"HDR Y is not linear");
            const auto p3=hdr::p3(linear);
            const auto *px=reinterpret_cast<const qfloat16 *>(hdrFrame.edr.constBits())+4*i;
            for(int k=0;k<3;k++)check(std::abs(px[k]*hdr::white()-p3[k])<.65,"EDR preview differs from scope");
        }
        for(int mode:{0,1,2})for(bool filtered:{false,true}) {
            bool gpu=false;
            const auto metal=waveImage(hdrFrame,{257,165},false,mode,filtered,&gpu);
            if(gpu) {
                qputenv("ORIGIN_WAVEFORM_CPU","1");
                auto cpu=waveImage(hdrFrame,{257,165},false,mode,filtered);
                qunsetenv("ORIGIN_WAVEFORM_CPU");
                check(difference(metal,cpu)<=2,"HDR waveform CPU and Metal differ");
            } else check(!qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SCOPES_METAL"),"HDR waveform fallback");
        }
    } else {
        bool rejected=false;
        try {raw.renderFit(film,c,hdr::Target,native,RenderMode::Preview);}
        catch(const std::exception &ex) {rejected=QString::fromUtf8(ex.what()).contains("HDR PQ");}
        check(rejected,"Explicit HDR preview accepted on an SDR-only build");
    }
    film.film.enabled=false;
    check(raw.renderFit(film,c,0,native,RenderMode::Preview).pixels==before.pixels,"Film bypass");
    bypass(raw,c,e);
    skinPreview(raw,e,c);
    // Reuse the same AP1 raster as amount, width and the guide change.
    // Each reference is independently calculated from the original sensor.
    auto filter=e;
    filter.toneFilter=ToneFilter::Guarded;
    auto trial=[&] {
        const auto gpu=raw.renderFit(filter,c,0,native,RenderMode::Preview);
        compare(raw.renderFit(filter,c,0,native),gpu);
        check(gpu.metalSpatial || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SPATIAL_METAL"),"Spatial fallback");
        check(gpu.direct3dSpatial || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SPATIAL_D3D12"),"Spatial fallback");
    };
    trial();
    filter.values["shadowAmount"]=.93;filter.values["highlightWidth"]=2.4;trial();
    filter.values["ev"]=.3;filter.values["contrast"]=11;filter.values["rgbContrast"]=-6;trial();
    filter.values["highlightRadius"]=filter.values["shadowRadius"];trial();
    filter.values["shadowRadius"]=filter.values["highlightRadius"]=.5;
    trial();
    filter.values["eq005"]=16;filter.values["eq01"]=-9;
    filter.values["eq016"]=21;filter.values["eq03"]=-5;trial();
    filter=e;filter.toneFilter=ToneFilter::Guarded;trial();
    const auto initial=raw.render(e,c,0,true);
    for(auto mode:{AutoCurve::PerChannel,AutoCurve::DarkLight}) {
        e.autoCurve=mode;
        auto automatic=raw.render(e,c,0,true);
        check(automatic.pixels!=initial.pixels,"Auto mode ineffective");
        e.curves[1][0]={{0,0},{.9,1}};
        const auto stretched=raw.render(e,c,0,true);
        check(stretched.levels.json()!=automatic.levels.json(),"Stale levels after moving the white point");
        manualFirst(raw,c,e,stretched);
        // Move one channel without changing the master. This can change
        // which pixels supply the darkest and lightest colors.
        e.curves[1][2]={{0,.04},{.51,.6},{1,.95}};
        const auto result=raw.render(e,c,0,true);
        check(result.levels.json()!=stretched.levels.json(),"Stale levels after editing one channel");
        manualFirst(raw,c,e,result);
        check(result.pixels!=automatic.pixels,"Lost manual Display curve");
        verify(raw,e,c,native,0);
        verify(raw,e,c,{389,247},1);
        if(hdrOutputEnabled)verify(raw,e,c,{389,247},hdr::Target);
        auto path=temp.filePath(mode==AutoCurve::PerChannel?"A.tif":"B.tif");
        ExportOptions options;
        options.gpu=false;options.zip=false;
        auto record=raw.exportImage(path,e,c,0,options);
        check(record["autoLevels"].toObject()==result.levels.json(),"TIFF endpoint mismatch");
        QFile f(path);
        check(f.open(QIODevice::ReadOnly),"Read exported TIFF");
        const auto rgb=f.readAll().right(native.width()*native.height()*6);
        for(int y=0;y<native.height();y+=7)for(int x=0;x<native.width();x+=5) {
            auto p=result.pixels.pixel(x,y);
            int values[]={qRed(p),qGreen(p),qBlue(p)};
            for(int k=0;k<3;++k) {
                const auto sample=qFromLittleEndian<quint16>(rgb.constData()+6*(y*native.width()+x)+k*2);
                check(std::abs(values[k]-sample/257.)<.51,"Auto Curve TIFF and preview differ");
            }
        }
        e.curves[1]=c.defaults.curves[1];
    }
}
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
        Catalog c;
        const auto path=qEnvironmentVariable("ORIGIN_PREVIEW_BENCHMARK");
        if(!path.isEmpty())benchmark(c,path);
        skinAngles();waveformColors();endpoints(c);galleryOrder(c);signedInputs(c);cameraChanges(c);bayerPreviews(c);integration(c);
    }
    catch(const std::exception &e) {fprintf(stderr,"%s\n",e.what());return 1;}
}
