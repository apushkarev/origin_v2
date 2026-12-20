// OpenDRT v1.1.0 Standard, by Jed Smith. GNU GPL v3.
// Derived from the Trichromate NumPy port of OpenDRT.dctl.
// https://github.com/jedypod/open-display-transform/tree/v1.1.0
// See licenses/OpenDRT-GPLv3.txt. Only the 100 nit SDR presets are implemented.
#include "display.h"
#include <cmath>
#include <numbers>
#include <algorithm>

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
struct RGB {float r,g,b;};
float norm(float x,float y) {return std::sqrt(x*x+y*y);}
float hueWeight(float hue,float offset,float width) {
    constexpr float pi=std::numbers::pi_v<float>;
    float x=std::fmod(hue-offset+pi,2*pi)-pi;
    return std::exp(-x*x/width);
}
float code(float x,float softness,float scale) {
    if (x<=10*softness)x=softness*std::log(1+std::exp(x/softness));
    float u=std::clamp(x*scale,0.f,1.f);
    // Request linear display light from the preset. Both tagged targets use sRGB transfer.
    return u<=.0031308f?12.92f*u:1.055f*std::pow(u,1/2.4f)-.055f;
}
}
Vec openDrt(Vec ap1,int target) {
    const auto p=toP3*(ap1To65*ap1);
    const float lift=float(p.dot({.25,.2,.55}))*.35f+.005f;
    auto [r,g,b]=RGB{float(p.x)*.65f+lift,float(p.y)*.65f+lift,float(p.z)*.65f+lift};
    float n=std::sqrt(r*r+g*g+b*b)/std::sqrt(3.f);
    if (n==0)return {};
    r/=n;g/=n;b/=n;
    const float ox=r-b,oy=g-(r+b)*.5f;
    float d=norm(ox,oy)*.5f;
    d=1.25f*d*d/(d+.25f);
    const float hue=std::fmod(std::atan2(ox,oy)+float(std::numbers::pi+1.10714931),2*std::numbers::pi_v<float>);
    const float red=hueWeight(hue,.1f,.66f),green=hueWeight(hue,4.3f,.66f),blue=hueWeight(hue,2.3f,.66f);
    const float wr=hueWeight(hue,-.4f,.66f),wb=hueWeight(hue,2.5f,.66f);
    const float wc=hueWeight(hue,3.3f,.5f);

    const float brilliance=(-2.5f*red-1.5f*green-1.5f*blue)*std::pow(d,1/.35f);
    n*=std::exp2(brilliance*std::sqrt(n/(1+n)));
    const float exponent=target?float(1.66/1.10):float(1.66/1.05);
    const float t=std::pow(n/(n+.5555960083320487f),exponent),u=1-t;
    n=std::pow(n/(n+.5472814274214447f),exponent);

    const float hc=(u*(1-d)+d*t)*d*red;
    const float factor=1+hc*(1-2*std::pow(u,1/.3f));
    g*=factor;b*=factor;
    const float hx=wr*d*std::pow(t,1/.6f)*.6f,hy=green*d*t*(-.35f),hz=wb*d*t*(-.66f);
    r+=hz-hy;g+=hx-hz;b+=hy-hx;
    const float cyan=wc*d*u*(-.25f);
    g+=cyan;b-=cyan;

    const float low=1+4*u*(.25f+.5f*wr+.1f*wb);
    const float high=(1-d*.5f*wr)*(1-.25f*d);
    float purity=std::pow(1-std::pow(t,low),high);
    purity*=1+.4f*std::exp(-4*d*d)*u*u*u*u;
    purity*=1-.8f*std::exp(-5*d*d)*std::pow(t,1/1.4f);
    r=r*purity+(1-purity);g=g*purity+(1-purity);b=b*purity+(1-purity);
    const float sat=(r*.25f+g*.2f+b*.55f)*.35f;
    r=(r-sat)/.65f;g=(g-sat)/.65f;b=(b-sat)/.65f;
    if(!target) {
        const Vec rec=to709*(fromP3*Vec{r,g,b});r=rec.x;g=rec.y;b=rec.z;
    }
    float distance=norm(r-b,g-(r+b)*.5f)*.25f;
    distance=1.1f*distance*distance/(distance+.1f);
    const float post=std::exp2((-.5f+(-1.25f*red-1.25f*green-.25f*blue)*d)*distance*n);
    r*=post;g*=post;b*=post;
    n*=1.0100415324384389f;
    n=n*n/(n+.003f);
    return {code(r,.06f,n),code(g,.08f,n),code(b,.06f,n)};
}
} // namespace origin
