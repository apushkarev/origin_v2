#pragma once
#include "profile.h"
namespace origin {
Matrix ap1ToDisplayP3();
Matrix displayP3To709();
// HDR returns BT.2020 PQ normalized to the 1,000-nit editing range.
Vec openDrt(Vec ap1,int target,float printStrength=0);
}
