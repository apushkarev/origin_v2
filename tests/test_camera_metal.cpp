#include "camera_cases.h"
#include "sensor_cases.h"

using namespace cameraCases;
namespace {
void compareMetal(Errors &errors,const std::shared_ptr<const Anchor> &lamp,
                  const MetalPixels &input,Vec gains,Matrix tint) {
    double fraction=-1;
    auto ap1=cameraToLinear(input,lamp,gains,tint,fraction);
    if(!ap1.buffer)fail("Missing Metal camera output");
    errors.compare(lamp,input.pixels,gains,tint,ap1.pixels,fraction);
}
void runMetal(Errors &errors,const std::shared_ptr<const Anchor> &anchor,const std::vector<Vec> &rgb) {
    auto input=cameraInput(rgb.size());
    if(!input.buffer)fail("Metal buffer allocation failed");
    for(size_t i=0;i<rgb.size();++i)input.pixels[i]=ScenePixel(rgb[i]);
    compareMetal(errors,anchor,input,one,identity);
    compareMetal(errors,anchor,input,{1.53,1.1,2.02},shift);
}

}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
        auto input=cameraInput(17);
        if(!input.buffer)return qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_METAL")?1:77;
        for(auto &pixel:input.pixels)pixel=ScenePixel({-.05,.7,1.2});
        sensorCases();
        Errors matrix;
        compareMetal(matrix,{},input,{2,1,3},shift);
        if(matrix.worst>1e-6 || matrix.flagErrors)fail("Wrong matrix-only DNG path");
        double fraction=0;
        input.pixels[1].r=std::numeric_limits<float>::infinity();
        if(cameraToLinear(input,{},one,identity,fraction).buffer)fail("Published invalid AP1");
        const auto cameras=Profile::installedNames(dataRoot());
        if(cameras.isEmpty())fail("Missing camera library");
        for(const auto &name:cameras)verify(measurementKey(name),runMetal);
    } catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
