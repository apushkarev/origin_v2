#pragma once
#include "camera_cases.h"
#include "recovery_kernel.h"

namespace cameraCases {
inline std::vector<ScenePixel> sensorRead(std::shared_ptr<SensorSource> &source,const RawPhoto &raw,
        QSize size,QRect area,Recovery recovery,Vec wb,QImage &mask,const GeometryMap *mapping=nullptr) {
    const auto n=size_t(area.width())*area.height();
#ifdef ORIGIN_D3D12
    std::vector<ScenePixel> dest(n);
    if(!sampleDirect(source,raw,size,area,recovery,wb,mask,mapping,dest))fail("No Direct3D reconstruction");
    return dest;
#else
    auto dest=cameraInput(n);
    if(!sampleMetal(source,raw,size,area,recovery,wb,dest,mask,mapping))fail("No Metal reconstruction");
    return {dest.pixels.begin(),dest.pixels.end()};
#endif
}

// One isolated, clipped red site with valid 9x9 donors and one broad
// two-channel plateau with a clipped core and an unclipped colored rim.
// Odd dimensions exercise the last packed word and mask scanline padding.
inline void guidedCases() {
    RawPhoto raw;
    constexpr int w=209,h=177;
    raw.linear=true;
    raw.sensorSize={w,h};
    raw.crop=QRect({},raw.sensorSize);
    raw.limit={10000,10000,10000,0};
    for(int y=0;y<h;++y)for(int x=0;x<w;++x) {
        const bool core=x>=80 && x<128 && y>=64 && y<112;
        const bool isolated=x==7 && y==88;
        const bool rim=x<32 || y<8 || y>=168 || x>=200;
        const quint8 bits=x<16?(isolated?1:0):rim?0:core?7:3;
        if(isolated)raw.pixels.insert(raw.pixels.end(),{10000,3600,3000});
        else if(x<16)raw.pixels.insert(raw.pixels.end(),{8500,1800,1500});
        else if(rim)raw.pixels.insert(raw.pixels.end(),{9600,9400,3200});
        else if(core)raw.pixels.insert(raw.pixels.end(),{10000,10000,10000});
        else raw.pixels.insert(raw.pixels.end(),{10000,10000,5700});
        raw.flags.push_back(bits);
        raw.clipped+=bits!=0;
    }
    raw.buildHighlightMap();
    if(raw.highlightMap.empty())fail("No highlight rim for the test plateau");
    std::shared_ptr<SensorSource> source;
    QImage original;
    double worst=0;
    const Vec wb{1.9,1,1.38};
    for(auto mode:{Recovery::Off,Recovery::Conservative,Recovery::Guided}) {
        QImage mask;
        const auto result=sensorRead(source,raw,raw.size(),raw.crop,mode,wb,mask);
        if(original.isNull())original=mask;
        if(original!=mask)fail("Recovery changed the original clipping mask");
        for(int y=0;y<h;++y)for(int x=0;x<w;++x) {
            const int i=y*w+x;
            if(mask.constScanLine(y)[x]!=(raw.flags[i]?255:0))fail("Wrong sensor clipping bit");
            auto expected=raw.recover(x,y,raw.camera(x,y),raw.flags[i],wb,mode);
            worst=std::max(worst,peak(result[i].rgb()-expected));
        }
        if(mode==Recovery::Guided && (result[88*w+7].r<1.6 || result[80*w+70].r<1.6 || result[80*w+81].r<2.9))
            fail("Missing local or regional highlight recovery");
    }
    std::printf("%d recovery samples, max absolute error %.9g\n",3*w*h,worst);
    if(worst>2.e-6)fail("Guided reconstruction differs");
}

// Keep the overlay at the actual plateau while filling near-white gaps.
// The four bands are fully clipped, green clipped, one step down and safe.
inline void dxoCases() {
    RawPhoto raw;
    raw.linear=true;
    raw.sensorSize={16,16};
    raw.crop=QRect({},raw.sensorSize);
    raw.white=65535;
    raw.limit.fill(raw.white);
    for(int i=0;i<64;++i)raw.pixels.insert(raw.pixels.end(),{65360,65360,65360});
    for(quint16 green:{65360,65338,60800})
        for(int i=0;i<64;++i)raw.pixels.insert(raw.pixels.end(),{45000,green,40000});
    raw.classifySites(true);
    if(raw.fileCeiling!=65360 || raw.clipped!=128)fail("DxO plateau classification");
    std::shared_ptr<SensorSource> source;
    const Vec wb{2,1,1.8};
    for(auto mode:{Recovery::Off,Recovery::Conservative,Recovery::Guided}) {
        QImage mask;
        const auto result=sensorRead(source,raw,raw.size(),raw.crop,mode,wb,mask);
        for(int y=0;y<16;++y)for(int x=0;x<16;++x) {
            const int i=y*16+x;
            if(bool(mask.constScanLine(y)[x])!=(i<128))fail("DxO transition changed the clipping mask");
            const auto expected=raw.recover(x,y,raw.camera(x,y),raw.flags[i],wb,mode);
            if(peak(result[i].rgb()-expected)>2.e-6)fail("DxO reconstruction differs");
        }
    }
}

inline void sensorCases() {
    guidedCases();
    dxoCases();
    const Vec wb{1.9,1,1.38};
    double largest=0;
    int count=0;
    for(bool linear:{true,false})for(int orientation:{0,3,5,6}) {
        RawPhoto raw;
        raw.orientation=orientation;raw.linear=linear;
        raw.sensorSize={68,52};raw.crop=QRect(1,3,64,48);
        raw.limit={15500,14900,16000,15200};raw.black={310,456,510,392};
        raw.normalizer=15083;
        raw.channels={1,2,0,1};
        if(!linear)raw.clipStart={.93,.93,.93};
        for(int y=0;y<52;y++)for(int x=0;x<68;x++) {
            quint8 mask=0;
            for(int c=0;c<(linear?3:1);c++) {
                const int k=linear?c:2*(y&1)+(x&1);
                const int channel=linear?c:raw.channels[k];
                bool clip=(x+3*y+channel)%17==0 || (y>18 && y<27 && x>=23 && x<=32);
                mask|=clip?(1<<channel):0;
                raw.pixels.push_back(clip?raw.limit[k]:(x*123+y*31+17*channel)%5700);
            }
            raw.flags.push_back(mask);
        }
        // Exercise spatial recovery in upright coordinates after every edit
        // rotation and crop. Vary the color to catch an incorrectly read tile.
        if(orientation>=5) {
            constexpr int step=highlight::pitch;
            int tiles=((raw.size().width()+step-1)/step)*((raw.size().height()+step-1)/step);
            for(int i=0;i<tiles;++i)
                raw.highlightMap.insert(raw.highlightMap.end(),{3.f+.01f*i,3.25f,1.f});
        }
        std::shared_ptr<SensorSource> source;
        for(auto mode:{Recovery::Off,Recovery::Conservative,Recovery::Guided}) {
            for(int turn=0;turn<4;++turn)for(bool cropped:{false,true}) {
                Geometry edit;
                edit.turns=turn;
                if(cropped)edit.crop={.125,.125,.75,.75};
                const auto mapping=edit.map(raw.size());
                const auto native=mapping.frame.size();
                for(auto size:{native,native/4,QSize(31,23)}) {
                    QImage mask,detail;
                    auto dest=sensorRead(source,raw,size,QRect({},size),mode,wb,mask,&mapping);
                    auto part=QRect(2,3,size.width()-5,size.height()-7);
                    auto region=sensorRead(source,raw,size,part,mode,wb,detail,&mapping);
                    if(detail!=mask.copy(part))
                        fail("Sensor tile overlay disagreement");
                    for(int y=0;y<size.height();y++)for(int x=0;x<size.width();x++) {
                        auto actual=dest[y*size.width()+x].rgb();
                        if(part.contains(x,y)) {
                            auto sub=region[(y-3)*part.width()+x-2].rgb();
                            if(peak(actual-sub)>0)fail("Inconsistent sensor tile");
                        }
                        if(size!=native)continue;
                        quint8 bits=0;
                        auto point=mapping.unrotate(x+mapping.frame.x(),y+mapping.frame.y());
                        const int sx=point.x(),sy=point.y();
                        auto v=raw.camera(sx,sy,nullptr,&bits);
                        auto expected=raw.recover(sx,sy,v,bits,wb,mode);
                        if(bool(mask.constScanLine(y)[x])!=bool(bits))fail("Clipping flag changed");
                        largest=std::max(largest,peak(actual-expected));count++;
                    }
                }
            }
        }
    }
    std::printf("%d oriented sensor samples, max absolute error %.9g\n",count,largest);
    if(largest>2.e-6)fail("GPU recovery or demosaic differs");
}
} // namespace cameraCases
