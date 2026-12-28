#include "sensor_cases.h"

// Include exact black and white boundaries, CFA phase, odd row lengths,
// pixels outside the active RGB crop and a partial final flag word.
static void checkSites(bool rgb) {
    RawPhoto raw;
    raw.sensorSize={701,417};
    raw.crop={5,3,689,405};
    raw.linear=rgb;
    raw.limit={3701,3684,3671,3741};
    raw.black={105,117,109,99};
    raw.channels={1,2,0,1};
    const int count=raw.sensorSize.width()*raw.sensorSize.height();
    raw.pixels.resize(count*(rgb?3:1));
    for(size_t i=0;i<raw.pixels.size();i++)raw.pixels[i]=quint16((i*1543)%4096);
    qputenv("ORIGIN_SENSOR_CPU","1");
    raw.classifySites();
    qunsetenv("ORIGIN_SENSOR_CPU");
    auto expected=raw.flags;
    const int under=raw.underBlack,clipped=raw.clipped;
    std::fill(raw.flags.begin(),raw.flags.end(),0);
    raw.clipped=raw.underBlack=0;
    std::shared_ptr<SensorSource> source;
    if(!classifyDirect(source,raw) || !source || raw.flags!=expected || raw.clipped!=clipped ||
       raw.underBlack!=under)fail("Direct3D site classification mismatch");
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    try {
        RawPhoto raw;
        raw.sensorSize={3,3};
        raw.crop=QRect({},raw.sensorSize);
        raw.normalizer=4095;
        raw.channels={0,1,1,2};
        raw.flags.resize(9);
        raw.pixels.resize(9,2000);
        std::shared_ptr<SensorSource> source;
        QImage mask;
        auto run=[&]{return sampleDirect(source,raw,raw.size(),raw.crop,Recovery::Guided,{1,1,1},mask);};
        if(!run())return qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_D3D12")?1:77;
        if(mask.size()!=raw.size())fail("Wrong mask size");
        auto previous=mask;
        source.reset();
        raw.highlightMap={3,2};
        if(run() || mask!=previous || source)fail("Invalid recovery map accepted");
        raw.highlightMap.clear();
        raw.flags.pop_back();
        if(run() || mask!=previous || source)fail("Short flags plane accepted");
        checkSites(false);
        checkSites(true);
        cameraCases::sensorCases();
    } catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
