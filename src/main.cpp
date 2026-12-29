#include "window.h"
#ifdef ORIGIN_UPDATES
#include "updates.h"
#endif
#include "raw.h"
#include "hdr_kernel.h"
#include <cstdio>

namespace {
int develop(const QCommandLineParser &parser) {
    try {
        const auto paths=parser.positionalArguments();
        const bool tiff=parser.isSet("tiff");
        const QString out=parser.value(tiff?"tiff":"export");
        if(paths.size()!=1 || (tiff && parser.isSet("export")) ||
           QFileInfo::exists(out) || QFileInfo(out).isSymLink())
            origin::fail("Supply one RAW input and a new output path.");
        origin::ExportOptions o;
        using F=origin::FileFormat;
        const auto ext=QFileInfo(out).suffix().toLower();
        if(tiff && ext!="tif" && ext!="tiff")origin::fail("Use --tiff with a .tif or .tiff path.");
        if(!tiff) {
            if(ext=="jpg" || ext=="jpeg")o.format=F::Jpeg;
            else if(ext=="jxl")o.format=F::Jxl;
            else if(ext=="avif")o.format=F::Avif;
            else if(ext=="exr")o.format=F::Exr;
            else if(ext=="dng")o.format=F::Dng;
            else if(ext=="png")o.format=F::Png;
            else if(ext!="tif" && ext!="tiff")origin::fail("Unknown output extension.");
        }
        o.gpu=!parser.isSet("cpu-export");
        if(!o.gpu) {
            qputenv("ORIGIN_FIT_CPU","1");
            qputenv("ORIGIN_SENSOR_CPU","1");
        }
        if(parser.isSet("fit")) {
            bool ok=false;
            o.longEdge=parser.value("fit").toInt(&ok);
            if(!ok || o.longEdge==0)origin::fail("Use --fit with 1920, 2560 or 3840.");
        }
        o.tiffBits=parser.value("bits").toInt();
        const bool pq=origin::hdrOutputEnabled && parser.isSet("hdr");
        if(pq && (parser.isSet("p3") || (o.format!=F::Avif && o.format!=F::Jxl)))
            origin::fail("Use --hdr with JPEG XL or AVIF and without --p3.");
        const int target=pq?origin::hdr::Target:int(parser.isSet("p3"));
        o.jxlBits=parser.isSet("bits")?o.tiffBits:pq?12:16;
        if(parser.isSet("acescct")) {
            if(o.format!=F::Tiff || o.tiffBits!=16)origin::fail("Use --acescct with 16-bit TIFF.");
            o.format=F::SceneTiff;
        }
        if(o.format==F::Exr && ((parser.isSet("bits") && o.tiffBits!=32) || parser.isSet("no-zip")))
            origin::fail("Open EXR uses 32-bit float and ZIP compression.");
        if(o.scene() && parser.isSet("p3"))origin::fail("Scene exports use AP1.");
        o.withCorrections=parser.isSet("with-corrections");
        if(o.withCorrections && !o.scene())origin::fail("Use --with-corrections with --acescct or .exr.");
        if(parser.isSet("zip") && parser.isSet("no-zip"))origin::fail("Choose one TIFF compression mode.");
        o.zip=!parser.isSet("no-zip");
        o.quality=parser.value("quality").toInt();
        o.subsampling=QStringList{"444","422","420"}.indexOf(parser.value("subsampling"));
        o.progressive=parser.isSet("progressive");
        o.effort=parser.value("effort").toInt();
        o.lossless=!parser.isSet("distance");
        if(!o.lossless)o.distance=parser.value("distance").toDouble();
        if(o.format==F::Avif) {
            if(parser.isSet("bits") && o.tiffBits!=10)origin::fail("AVIF uses 10 bits.");
            if(parser.isSet("quality"))o.avifQuality=o.quality;
            o.avifSampling=QStringList{"444","420"}.indexOf(parser.value("subsampling"));
            bool ok=false;
            o.avifSpeed=parser.value("speed").toInt(&ok);
            if(!ok)origin::fail("AVIF speed must be between 0 and 10.");
        }
        o.validate(target);
        const QStringList crops={"camera","full","3:2","4:3"};
        int crop=crops.indexOf(parser.value("crop"));
        if(crop<0)origin::fail("Invalid crop.");
        auto raw=origin::RawPhoto::open(paths.first(),origin::dataRoot(),origin::Framing(crop));
        origin::Catalog catalog;
        auto e=raw->defaults(catalog);
        if(parser.isSet("lamp")) {
            e.lamp=parser.value("lamp");
            if(int t=origin::planckTemperature(e.lamp))e.values["cct"]=t;
        }
        const auto wb=parser.value("wb");
        if(wb!="shot" && wb!="source")origin::fail("Choose shot or source for --wb.");
        e.wb=wb=="source"?"Follow source":"As shot";
        if(parser.isSet("recovery"))e.recovery=parser.value("recovery");
        for(auto opt:{"profile-ev","exposure"}) {
            const QString key=QString(opt)=="exposure"?"ev":"place";
            auto s=catalog.sliders[key];
            bool ok=false;
            double value=parser.value(opt).toDouble(&ok);
            if(!ok || !std::isfinite(value) || value<s.low || value>s.high)origin::fail("Invalid exposure setting.");
            e.values[key]=value;
        }
        e.outputSpace=target;
        auto report=raw->exportImage(out,e,catalog,target,o);
        puts(QJsonDocument(report).toJson().constData());return 0;
    } catch(const std::exception &ex) {
        fprintf(stderr,"%s\n",ex.what());return 1;
    }
}
}
int main(int argc,char **argv) {
    QApplication app(argc,argv);
    app.setApplicationName("Origin 2");
    app.setApplicationVersion(ORIGIN_VERSION);
    app.setOrganizationName("Origin");
    origin::styleApp(app);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({"snapshot","Save a window capture and exit.","png"});
    parser.addOption({"crop","Linear DNG framing for export (camera, full, 3:2, 4:3).","mode","camera"});
    parser.addOption({"recovery","Off, Conservative or Guided (default) for export.","mode"});
    parser.addOption({"tiff","Develop one RAW to TIFF and print JSON diagnostics.","file"});
    parser.addOption({"export","Export one RAW as TIFF, JPEG, JXL, AVIF, PNG, Open EXR or conversion-only DNG.","file"});
    parser.addOption({"cpu-export","Force CPU export."});
    parser.addOption({"fit","Limit the long edge to 1920, 2560 or 3840 px with Bicubic Smoother.","pixels"});
    parser.addOption({"bits","Depth for TIFF (8 or 16), JPEG XL (10, 12 or 16), AVIF (10), Open EXR (32).","depth","16"});
    parser.addOption({"zip","Use TIFF ZIP compression (default)."});
    parser.addOption({"no-zip","Use uncompressed TIFF."});
    parser.addOption({"quality","JPEG or AVIF quality, 1 to 100.","quality","95"});
    parser.addOption({"subsampling","JPEG sampling 444, 422, 420 or AVIF sampling 444, 420.","sampling","444"});
    parser.addOption({"progressive","Use progressive JPEG."});
    parser.addOption({"effort","JPEG XL effort, 1 to 9.","effort","7"});
    parser.addOption({"distance","Enable lossy JPEG XL, distance 0.1 to 10.","distance"});
    parser.addOption({"wb","Camera white balance for export (shot or source).","mode","shot"});
    parser.addOption({"lamp","Select a scene light for export, e.g. D50, Sun-50, P4570 or Custom.","id"});
    parser.addOption({"profile-ev","Pre-profile exposure for export.","stops","0"});
    parser.addOption({"exposure","Scene exposure for export.","stops","0"});
    if(origin::hdrOutputEnabled)parser.addOption({"hdr","Rec.2100 PQ, 1000 nits, P3-D65 limited. JPEG XL defaults to 12-bit."});
    parser.addOption({"speed","AVIF speed, 0 to 10.","speed","7"});
    parser.addOption({"p3","Use Display P3 for export."});
    parser.addOption({"with-corrections","Include scene grading in AP1 TIFF or Open EXR (default conversion only)."});
    parser.addOption({"acescct","Export a 16-bit AP1 / ACEScct TIFF before the display transform."});
    parser.addOption({"cpu-preview","Use CPU processing for the RAW preview, including zoomed regions."});
    parser.addOption({"gallery","Start in the rendered examples."});
    parser.addPositionalArgument("images","RAW folder or files ("+origin::RawPhoto::formatList()+").","[images…]");
    parser.process(app);
    if(parser.isSet("cpu-preview"))qputenv("ORIGIN_PREVIEW_CPU","1");
    if(parser.isSet("tiff") || parser.isSet("export"))return develop(parser);
    try {
        origin::filmManifest();
    } catch(const std::exception &ex) {
        const auto message=QString::fromUtf8(ex.what())+"\n\nRestore the Trichromate folder or move the incomplete update aside.";
        if(parser.isSet("snapshot"))qCritical().noquote()<<message;
        else QMessageBox::critical(nullptr,"Could not load film simulations",message);
        return 1;
    }
    origin::Window window(parser.isSet("gallery"));
    QStringList paths=parser.positionalArguments();
    if(paths.isEmpty() && !parser.isSet("gallery")) {
        const auto path=qEnvironmentVariable("ORIGIN_REFERENCE_RAW");
        if(QFileInfo(path).isFile())paths<<path;
        else if(parser.isSet("snapshot"))window.restoreFolder();
        else QTimer::singleShot(150,&window,[&window]{if(window.empty())window.restoreFolder();});
    }
    window.openFiles(paths);
    if(parser.isSet("snapshot")) {
        window.resize(1440,950);
        // Showing the window can change the device scale after the first
        // preview. Wait for the final Fit render before capturing either path.
        auto *capture=new QTimer(&window);
        capture->setInterval(150);
        QObject::connect(&window,&origin::Window::rendered,capture,[capture]{capture->start();});
        QObject::connect(capture,&QTimer::timeout,&window,[&]{
            if(window.empty() || window.ready()) {
                auto pixels=window.grab().toImage();
                pixels.setColorSpace(origin::canvasSpace());
                app.exit(pixels.save(parser.value("snapshot"),"PNG")?0:1);
            }
        });
        capture->start();
    }
    window.show();
#ifdef ORIGIN_UPDATES
    if(!parser.isSet("snapshot"))origin::startUpdates(window);
#endif
    return app.exec();
}
