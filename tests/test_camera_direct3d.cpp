#include "camera_cases.h"

using namespace cameraCases;
namespace {
void runDirect(Errors &errors,const std::shared_ptr<const Anchor> &anchor,const std::vector<Vec> &rgb) {
    std::vector<ScenePixel> input;
    for(auto v:rgb)input.emplace_back(v);
    auto pixels=input;
    std::shared_ptr<DirectImage> sensor;
    std::vector<unsigned> flags((pixels.size()+31)/32);
    auto compare=[&](Vec gains,Matrix tint){
        double fraction=-1;
        auto output=cameraDirect(sensor,pixels,anchor,gains,tint,fraction,flags);
        if(!output || !sensor)fail("Missing Direct3D camera buffer");
        errors.compare(anchor,input,gains,tint,pixels,fraction,flags);
    };
    compare(one,identity);
    auto retained=sensor;
    // pixels now contains AP1. Only the cached sensor contains the original RGB.
    compare({1.53,1.1,2.02},shift);
    if(sensor!=retained)fail("Lost camera RGB during gain change");
}
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
        std::vector<ScenePixel> pixels(17,ScenePixel({-.05,.7,1.2}));
        const auto initial=pixels;
        std::shared_ptr<DirectImage> sensor;
        double fraction=-1;
        if(!cameraDirect(sensor,pixels,{},{2,1,3},shift,fraction))
            return qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_D3D12")?1:77;
        Errors matrix;
        matrix.compare({},initial,{2,1,3},shift,pixels,fraction);
        if(matrix.worst>1e-6 || matrix.flagErrors)fail("Wrong matrix-only DNG path");
        pixels[1].r=std::numeric_limits<float>::infinity();
        sensor.reset();
        if(cameraDirect(sensor,pixels,{},one,identity,fraction))fail("Published invalid AP1");
        const auto cameras=Profile::installedNames(dataRoot());
        if(cameras.isEmpty())fail("Missing camera library");
        for(const auto &name:cameras)verify(measurementKey(name),runDirect);
    } catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
