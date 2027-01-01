#include "film.h"
#include "film_kernel.h"
#include "profile.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <map>
#include <sstream>

namespace origin {
namespace {
#include "film_matrices.inc"

// Validate and pin the complete catalog before exposing any menu items. An
// update on disk cannot splice new tables into an in-progress render or batch.
struct FilmLibrary {
    using Pair=std::pair<QString,QString>;
    QJsonObject manifest;
    std::map<Pair,trichromate::Look> looks;
    explicit FilmLibrary(const QDir &dir) {
        auto read=[&](const QString &name) {
            QFile f(dir.filePath(name));
            if(QFileInfo(f).isSymLink() || !f.open(QIODevice::ReadOnly) || f.size()>32*1024*1024)
                fail("Cannot read "+f.fileName());
            return f.readAll();
        };
        manifest=QJsonDocument::fromJson(read("manifest.json")).object();
        const bool supported=manifest["version"]==5 && manifest["paper_encoding"]=="EV-aL-bL-33-v1";
        if(!supported || manifest["encoding"]!="Oklab-D65-v1")
            fail("Unsupported Trichromate catalog in "+dir.path());
        auto menu=[&](QString name,QString initial) {
            QSet<QString> ids;
            for(const auto entry:manifest[name].toArray()) {
                const auto obj=entry.toObject();
                const auto id=obj["id"].toString();
                if(id.isEmpty() || ids.contains(id) || obj["label"].toString().isEmpty())
                    fail("Invalid "+name+" in "+dir.path());
                ids.insert(id);
            }
            if(!ids.contains(manifest[initial].toString()))fail("Missing "+initial+" in "+dir.path());
            return ids;
        };
        const auto stocks=menu("films","default_film"),papers=menu("prints","default_print");
        const QRegularExpression filename("^[A-Za-z0-9_.-]+[.]bin$");
        for(const auto entry:manifest["looks"].toArray()) {
            const auto r=entry.toObject();
            Pair pair{r["film"].toString(),r["media"].toString()};
            const auto name=r["resource"].toString();
            if(r["chain"]!="print" || !stocks.contains(pair.first) || !papers.contains(pair.second) || looks.contains(pair)
               || !filename.match(name).hasMatch())
                fail("Invalid Trichromate entry in "+dir.path());
            const auto bytes=read(name);
            if(sha256(bytes)!=r["resource_sha256"].toString())fail("Invalid film data in "+dir.filePath(name));
            std::istringstream file(bytes.toStdString(),std::ios::binary);
            auto look=trichromate::Look::read(file,name.toStdString());
            if(int(look.size)!=r["grid_size"].toInt())fail("Invalid grid in "+name);
            // The photo kernels read one header and 33³ chromaticities
            // immediately after the original grid. Keep its cubic stride.
            const auto table=read(name+".paper");
            constexpr size_t count=1+33*33*33;
            const size_t offset=look.grid.size();
            if(table.size()!=count*sizeof(trichromate::RGB) || sha256(table)!=r["paper_sha256"].toString())
                fail("Invalid print highlight data in "+name);
            look.grid.resize(offset+count);
            std::memcpy(look.grid.data()+offset,table.constData(),table.size());
            const auto gate=look.grid[offset];
            if(!(gate.x>=1 && gate.y>gate.x && gate.y<=9) ||
               !std::all_of(look.grid.begin()+offset,look.grid.end(),[](auto v){
                   return std::isfinite(v.x) && std::isfinite(v.y);
               }))fail("Invalid highlight response in "+name);
            looks.emplace(pair,std::move(look));
        }
        if(looks.size()!=size_t(stocks.size()*papers.size()))fail("Incomplete Trichromate catalog in "+dir.path());
    }
};

const FilmLibrary &library() {
    static const FilmLibrary data{QDir(filmRoot())};
    return data;
}

const trichromate::Look &loadLook(const FilmSettings &film) {
    const auto &looks=library().looks;
    auto it=looks.find({film.stock,film.paper});
    if(it==looks.end())fail("Missing film and print combination "+film.stock+" / "+film.paper);
    return it->second;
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

const QJsonObject &filmManifest() {return library().manifest;}

bool FilmSettings::normalizedTone() const {
    // Stock default follows the film/print pair's packed OFX tone flag.
    return mode==2 || (mode==0 && loadLook(*this).TONE[1]>.5f);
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
    const auto xyz=ap1ToFilm*filmInputAP1(rgb);
    const auto out=renderer.linearXYZ({xyz.x,xyz.y,xyz.z});
    return filmToAP1*Vec{out.x,out.y,out.z};
}
} // namespace origin
