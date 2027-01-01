#include "film.h"
#include "film_kernel.h"
#include "display.h"
#include "hdr_kernel.h"
#include "raw.h"
#include "edits.h"
#include <QCoreApplication>
#include <cmath>
#include <cstdio>

using namespace origin;

static void check(bool ok,const char *message) {if(!ok)fail(message);}

static void checkLookSettings(const Catalog &catalog) {
    auto saved=catalog.defaults;
    check(saved.values["shaperStrength"]==.5,"Shaper default");
    check(saved.values["preTemp"]==6000 && saved.values["preTint"]==0,"New film CAT must be neutral");
    saved.film.enabled=true;
    saved.values["shaperStrength"]=.35; // a saved grade keeps its own strength
    saved.film.mode=2;
    saved.values["densityOffset"]=.4;
    saved.bypassed.insert("trims");
    auto legacy=saved.json();
    legacy.remove("preTemp");legacy.remove("preTint");legacy.remove("preCatOn");
    legacy["presentationGray"]=.6;
    legacy["presentationOn"]=true;
    legacy["symmetricEV"]=1.;
    legacy["filmEV"]=-.5;
    legacy["blackOut"]=.04;
    Edit loaded=catalog.defaults;
    loaded.values["preTemp"]=3800;loaded.values["preTint"]=19;
    restoreSettings({{"settings",legacy}},catalog,loaded,{});
    check(loaded==saved,"Retired sliders affected restoration");
    for(auto name:{"filmEV","symmetricEV","blackOut","presentationOn","presentationGray"})
        check(!catalog.sliders.contains(name) && !loaded.json().contains(name),"Retired setting still saved");

    auto reset=loaded;
    catalog.resetGrade(reset,"lookPreset");
    check(reset.values["shaperStrength"]==.5 && reset.values["densityOffset"]==0 &&
          reset.film.mode==0 && loaded.values["shaperStrength"]==.35,"Look reset should include Shaper");
    legacy["presentationOn"]=false;
    restoreSettings({{"settings",legacy}},catalog,reset,{});
    check(reset.values["shaperStrength"]==.5 && reset.values["densityOffset"]==.4,
          "An old disabled Presentation should use the default strength");
    legacy.remove("presentationOn");
    legacy["lookPresetOn"]=false;
    restoreSettings({{"settings",legacy}},catalog,reset,{});
    check(reset.bypassed.contains("lookPreset") && reset.values["shaperStrength"]==.35 &&
          catalog.effective(reset).values["shaperStrength"]==.5,"Legacy Shaper bypass");
    reset.bypassed.remove("lookPreset");
    check(catalog.effective(reset).values["shaperStrength"]==.35,"Restored Look lost Shaper");

    // Density changes normalized print luminance. Absolute mode ignores it.
    auto render=[&](int mode,double density) {
        loaded.film.mode=mode;
        loaded.values["densityOffset"]=density;
        return FilmPass(FilmKey(loaded)).apply({.18,.18,.18}).y;
    };
    check(render(1,1.)==render(1,-1.),"Absolute print affected by density");
    check(render(2,1.)>render(2,0.) && render(2,0.)>render(2,-1.),"Normalized density direction");
}

// Signed camera values for saturated blue lights, including both sides
// of zero D50 Y. The brightest channel can exceed the scene white.
static constexpr Vec blues[]={
    {-.069,-.451,4.46},{-.107,-.517,3.51},{-.005,-.066,.62},
    {-.023,-.023,.394},{0,-.06523,1},{0,-.06521,1}
};

// D50 Y, the second row of the AP1-to-film matrix.
static double luma(Vec v) {return .2845279994850491*v.x+.6716655209017762*v.y+.04380647961317462*v.z;}

static void checkFilmInput() {
    for(auto v:{Vec{},Vec{-.1,0,-.2},Vec{-1,-2,-3}}) {
        const auto black=filmInputAP1(v);
        check(black.x==0 && black.y==0 && black.z==0,"Lifted black");
    }
    for(int axis=0;axis<3;++axis) {
        double last=-1;
        for(int i=-1000;i<=1000;++i) {
            const double x=i*.001;
            Vec v{x,x,x};
            v[axis]=1;
            const auto mapped=filmInputAP1(v),bright=filmInputAP1(v*8);
            check(luma(mapped)>.04 && mapped[(axis+1)%3]>last,"Film input reversed or too dark");
            for(int c=0;c<3;++c) {
                if(v[c]>=0)check(mapped[c]==v[c],"Changed nonnegative AP1 channel");
                check(bright[c]==8*mapped[c],"Film input depends on exposure");
            }
            last=mapped[(axis+1)%3];
        }
    }
}

// A change in presentation must leave the color lookup fixed on a given
// input. Check shadow chromaticity, residual luminance and the zero endpoint.
static void checkPresentation(Edit grade) {
    grade.film.enabled=true;
    grade.film.mode=0;
    check(grade.film.normalizedTone(),"Shipped print should enable Density");
    const FilmPass stock{FilmKey(grade)};
    // Check the actual gain in D50 Y as well as the blue channel. The
    // calibrated Vericolor III / Endura Premier sample measures +2.00023
    // EV in B in both Trichromate and Origin, with a decrease in Y.
    for(auto v:blues) {
        const auto print=stock.apply(v);
        check(luma(print)>0 && luma(print)<4*luma(filmInputAP1(v)),"Invalid blue light luminance");
        check(print.z>std::max(print.x,print.y) && print.z<std::exp2(2.001)*v.z,
              "Saturated blue light lost or amplified excessively");
    }
    check(stock.renderer.shaperMapping().anchor==.18f,"Normalized anchor must remain 18% grey");
    const Vec dark{.012,.018,.035};
    auto render=[&](double strength,double density) {
        grade.values["shaperStrength"]=strength;
        grade.values["densityOffset"]=density;
        return FilmPass(FilmKey(grade)).apply(dark);
    };
    const Vec zero=render(0,0),normal=render(.35,0),full=render(1,0),bright=render(.35,1);
    // The complete normalized print luminance, including the LUT correction, must blend in stops.
    check(std::abs(luma(zero)-luma(dark))<1e-7,"Zero strength altered scene Y");
    check(std::abs(luma(normal)-std::pow(luma(dark),.65)*std::pow(luma(full),.35))<1e-7,
          "Partial strength retained full LUT luminance");
    check(normal.y>0 && std::abs(zero.y-full.y)>1e-6,"Flat print response");
    grade.values["printGamma"]=.3;
    grade.values["printShadows"]=.4;
    const Vec tuned=render(.35,0);
    const Vec black=FilmPass(FilmKey(grade)).apply({0,0,0});
    for(int c=0;c<3;++c) {
        for(auto test:{zero,full,tuned})
            check(std::abs(test[c]/test.y-normal[c]/normal.y)<1e-5,"Print contrast moved the LUT lookup");
        check(std::abs(bright[c]-2*normal[c])<1e-6,"Density should act after the color LUT");
        check(black[c]==0,"Print added a black floor");
    }
}

static void checkCombined(const FilmPass &pass) {
    auto base=pass.look;
    const size_t offset=size_t(base.size)*base.size*base.size;
    check(base.grid.size()==offset+1+33*33*33,"Missing paper table");
    // Move only the transition beyond the test range. Both paths retain
    // this pair's actual shaper, calibration and brightness presentation.
    base.grid[offset]={20,22,0};
    const trichromate::Renderer original(base,pass.controls);
    double change=0;
    for(int ev:{-6,0,1,2,3,4,6,9,10}) {
        const double gain=std::exp2(ev);
        const trichromate::WorkingRGB xyz{.16*gain,.18*gain,.32*gain};
        const auto a=original.linearXYZ(xyz),b=pass.renderer.linearXYZ(xyz);
        check(a.y==b.y,"Paper changed the print luminance");
        if(ev<=1)check(a.x==b.x && a.z==b.z,"Paper changed the low end of the print");
        change=std::max(change,std::abs(a.z-b.z));
    }
    check(change>1e-5,"No paper colour in highlights");
}

static void checkPrintDisplay() {
    for(int target:{0,1,int(hdr::Target)})for(double scale:{.01,1.,20.}) {
        const Vec scene=Vec{.12,.18,.32}*scale;
        auto ordinary=openDrt(scene,target),combined=openDrt(scene,target,1.f);
        const auto change=std::abs(ordinary.x-combined.x)+std::abs(ordinary.z-combined.z);
        if(target==hdr::Target || scale<=1.)check(change==0,"Unexpected print display adjustment");
        else check(change>1e-4,"Missing print display adjustment");
    }
}

static void checkLooks(const Catalog &catalog) {
    checkPrintDisplay();
    auto e=catalog.defaults;
    check(!e.film.enabled && catalog.stocks.size()>=17 && catalog.papers.size()>=4 &&
          catalog.stocks.contains(e.film.stock) && catalog.papers.contains(e.film.paper),
          "Default catalog");
    e.film.enabled=true;
    e.film.before[0]={{0,0},{.34,.43},{.65,.58},{1,1}};
    e.film.before[2]={{0,0},{.2,.24},{1,1}};
    e.values["printGamma"]=.26;e.values["printShadows"]=.19;e.values["printHighlights"]=-.21;
    e.values["shaperStrength"]=.25;e.values["colorStrength"]=.88;e.values["toneOffset"]=-.11;
    e.values["chromaTaper"]=.23;e.values["densityOffset"]=.22;
    e.values["trimGamma"]=.4;e.values["trimBlack"]=.2;e.values["trimWhite"]=-.45;
    e.values["trimGammaB"]=.23;e.values["trimWhiteR"]=-.2;e.values["trimBlackB"]=.04;

    std::vector<ScenePixel> chart;
    for(int i=0;i<2049;++i) {
        double y=.18*std::exp2((i%97)/8.-8.);
        chart.emplace_back(Vec{y*(.83+.63*std::sin(.021*i)),y,y*(.91+.96*std::cos(.057*i))});
    }
    chart.emplace_back();
    for(auto v:blues)chart.emplace_back(v);
    int count=0,accelerated=0;
    double peak=0,mean=0;
    for(auto &stock:catalog.stocks)for(auto &paper:catalog.papers) {
        e.film.stock=stock;e.film.paper=paper;e.film.mode=count++%3;
        e.values["preTemp"]=4200;
        e.values["preTint"]=17;
        if(count%2)e.bypassed.insert("preCat");
        else e.bypassed.remove("preCat");
        auto defaults=catalog.defaults;
        defaults.film.stock=stock;defaults.film.paper=paper;
        checkPresentation(defaults);
        defaults.film.enabled=true;
        checkCombined(FilmPass{FilmKey(defaults)});
        auto original=e.film;
        for(int mode:{0,1,2}) {
            original.mode=mode;
            const auto response=[&](double d) {
                auto grade=catalog.defaults;
                grade.film.enabled=true;
                grade.film.stock=stock;grade.film.paper=paper;grade.film.mode=mode;
                grade.values["densityOffset"]=d;
                return FilmPass(FilmKey(grade)).apply({.18,.18,.18}).y;
            };
            check(original.normalizedTone()==(response(1.)>response(-1.)),"Density availability and film response disagree");
        }
        auto copy=catalog.defaults;
        restoreSettings({{"settings",e.json()}},catalog,copy,{});
        check(copy==e,"Film settings did not round-trip");
        FilmPass pass{FilmKey(e)};
        std::span<const ScenePixel> result;
#ifdef Q_OS_MACOS
        auto gpu=pass.run({},chart);
        result=gpu.pixels;
        if(gpu.buffer)++accelerated;
#elif defined(ORIGIN_D3D12)
        std::vector<ScenePixel> direct(chart.size());
        if(pass.runDirect({},chart,direct)) {
            result=direct;
            ++accelerated;
        }
#endif
        for(size_t i=0;i<chart.size();++i) {
            auto ref=pass.apply(chart[i].rgb());
            for(int c=0;c<3;++c) {
                check(std::isfinite(ref[c]),"Non-finite reference");
                if(result.empty())continue;
                double x=result[i].rgb()[c];
                check(std::isfinite(x),"Non-finite GPU output");
                double diff=std::abs(x-ref[c])/(1+std::abs(ref[c]));
                peak=std::max(peak,diff);mean+=diff;
            }
        }
    }
    mean/=3*chart.size()*count;
    printf("%d/%d looks on GPU, AP1 error / (1 + abs(reference)) max %.8g mean %.8g\n",
        accelerated,count,peak,mean);
    check(!qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL") || accelerated==count,"Film Metal unavailable");
    check(!qEnvironmentVariableIsSet("ORIGIN_REQUIRE_FILM_D3D12") || accelerated==count,"Film Direct3D unavailable");
    check(peak<.0001 && mean<.000003,"Film GPU parity");
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {Catalog c;checkFilmInput();checkLookSettings(c);checkLooks(c);}
    catch(const std::exception &e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
}
