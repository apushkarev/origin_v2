// OpenDRT v1.1.0 Standard, by Jed Smith. GNU GPL v3.
// Derived from the Trichromate NumPy port of OpenDRT.dctl.
// https://github.com/jedypod/open-display-transform/tree/v1.1.0
// See licenses/OpenDRT-GPLv3.txt. SDR and 1,000-nit Rec.2100 PQ.
#include "drt_kernel.h"

namespace origin {
namespace {
constexpr Matrix ap1To65{{.6522375418862887,.12823613599971256,.16998224916567053},
    {.2676721801253367,.6743399888015505,.05798783107311243},
    {-.005381815766387652,.0013690602090958215,1.0930705063171704}};
constexpr Matrix toP3{{2.4934969119414254,-.9313836179191238,-.40271078445071684},
    {-.8294889695615747,1.7626640603183465,.023624685841943594},
    {.03584583024378445,-.0761723892680418,.9568845240076873}};
constexpr Matrix to709{{3.2409699419045235,-1.5373831775700944,-.49861076029300355},
    {-.9692436362808795,1.87596750150772,.041555057407175584},
    {.055630079696993635,-.2039769588889765,1.0569715142428782}};
const Matrix fromP3=toP3.inverse();
Matrix compose(const Matrix &a,const Matrix &b) {
    const Vec x=a*(b*Vec{1,0,0}), y=a*(b*Vec{0,1,0}), z=a*(b*Vec{0,0,1});
    return {{x.x,y.x,z.x},{x.y,y.y,z.y},{x.z,y.z,z.z}};
}
}
Matrix ap1ToDisplayP3() {return compose(toP3,ap1To65);}
Matrix displayP3To709() {return compose(to709,fromP3);}
Vec openDrt(Vec ap1,int target,float printStrength) {
    return drt::standard(toP3*(ap1To65*ap1),target,to709,fromP3,
                         drt::printRelease(ap1,target,printStrength));
}
} // namespace origin
