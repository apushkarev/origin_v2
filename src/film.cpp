#include "film.h"
#include "profile.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <map>
#include <sstream>

namespace origin {
namespace {
#include "film_matrices.inc"

const trichromate::Look &loadLook(const FilmSettings &film) {
    static const auto catalog=jsonResource("film/manifest.json").object();
    static std::mutex lock;
    static std::map<QString,trichromate::Look> cache;
    std::lock_guard guard(lock);
    const QString key=film.stock+"__"+film.paper;
    if(auto it=cache.find(key);it!=cache.end())return it->second;
    if(catalog["encoding"]!="Oklab-D65-v1" || catalog["version"]!=3)fail("Unknown film catalog.");
    for(const auto &entry:catalog["looks"].toArray()) {
        const auto r=entry.toObject();
        if(r["film"]!=film.stock || r["media"]!=film.paper)continue;
        const auto name=r["resource"].toString();
        const auto bytes=resource("film/"+name);
        if(sha256(bytes)!=r["resource_sha256"].toString())fail("Invalid film data for "+key);
        std::istringstream file(bytes.toStdString(),std::ios::binary);
        return cache.emplace(key,trichromate::Look::read(file,name.toStdString())).first->second;
    }
    fail("Missing film and print combination "+key);
}

trichromate::Controls parameters(const FilmKey &key) {
    trichromate::Controls c;
    const auto &v=key.values;
    c.tone_mode=key.settings.mode;
    c.shaper_strength=v["shaperStrength"];
    c.lut_strength=v["colorStrength"];
    c.tone_scale_d=v["toneOffset"];
    c.density_d=v["densityOffset"];
    c.chroma_taper_d=v["chromaTaper"];
    c.trim_black=v["trimBlack"]/100;
    c.trim_white=v["trimWhite"]/10;
    c.trim_gamma=v["trimGamma"]/10;
    c.trim_black_r=v["trimBlackR"];c.trim_black_b=v["trimBlackB"];
    c.trim_white_r=v["trimWhiteR"];c.trim_white_b=v["trimWhiteB"];
    c.trim_gamma_r=v["trimGammaR"];c.trim_gamma_b=v["trimGammaB"];
    return c;
}
} // namespace

bool FilmSettings::normalizedTone() const {
    // Stock default follows the film/print pair's packed OFX tone flag.
    return mode==2 || (mode==0 && loadLook(*this).TONE[1]>.5f);
}

FilmKey::FilmKey(const Edit &edit,const Catalog &catalog):settings(edit.film) {
    for(const auto &id:filmSections)
        for(const auto &key:catalog.sections.value(id))values.insert(key,edit.values.value(key));
}

FilmPass::FilmPass(const FilmKey &key)
    :look(loadLook(key.settings)),controls(parameters(key)),
     renderer(look,controls,{key.values["printGamma"],key.values["printShadows"],key.values["printHighlights"]}),
     before(key.settings.before) {
    for(auto &curve:before)if(curve==Curve{{0,0},{1,1}})curve.clear();
}

Vec FilmPass::apply(Vec rgb) const {
    for(int i=0;i<3;++i) {
        if(before[0].isEmpty() && before[i+1].isEmpty())continue;
        const double x=std::clamp((std::log2(std::max(rgb[i],.000703125)/.18)+8)/12,0.,1.);
        double y=before[0].isEmpty()?x:evaluate(before[0],x);
        if(!before[i+1].isEmpty())y=evaluate(before[i+1],y);
        rgb[i]*=std::exp2((y-x)*12);
    }
    const auto xyz=ap1ToFilm*rgb;
    const auto out=renderer.linearXYZ({xyz.x,xyz.y,xyz.z});
    return filmToAP1*Vec{out.x,out.y,out.z};
}
} // namespace origin
