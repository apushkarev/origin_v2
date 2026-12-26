#pragma once
#include "profile.h"

namespace origin::profiling {
constexpr int Bands=64, N=964;
using Sensor=std::array<Vec,Bands>;
struct Surfaces {
    int white;
    std::vector<int> neutrals;
    Matrix to65,to50,toAP1;
    std::array<std::array<double,Bands>,N> spectra;
    std::array<Vec,N> xyz,jab;
    Surfaces();
};
const QMap<QString,Illuminant> &standardLights();
std::shared_ptr<CameraFit> makeFit(const Sensor &sensor);
}
