#include "window.h"
#include "raw.h"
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
        if(!tiff) {
            const auto ext=QFileInfo(out).suffix().toLower();
            if(ext=="jpg" || ext=="jpeg")o.format=F::Jpeg;
            else if(ext=="jxl")o.format=F::Jxl;
            else if(ext=="dng")o.format=F::Dng;
            else if(ext=="png")o.format=F::Png;
            else if(ext!="tif" && ext!="tiff")origin::fail("Unknown output extension.");
        }
        o.gpu=!parser.isSet("cpu-export");
        o.tiffBits=parser.value("bits").toInt();
        o.tiffAces=parser.isSet("acescct");
        if(o.tiffAces && (o.format!=F::Tiff || o.tiffBits!=16 || parser.isSet("p3")))
            origin::fail("Use --acescct with 16-bit TIFF and without --p3.");
        if(parser.isSet("zip") && parser.isSet("no-zip"))origin::fail("Choose one TIFF compression mode.");
        o.zip=!parser.isSet("no-zip");
        o.quality=parser.value("quality").toInt();
        o.subsampling=QStringList{"444","422","420"}.indexOf(parser.value("subsampling"));
        o.progressive=parser.isSet("progressive");
        o.effort=parser.value("effort").toInt();
        o.lossless=!parser.isSet("distance");
        if(!o.lossless)o.distance=parser.value("distance").toDouble();
        o.validate();
        const QStringList crops={"camera","full","3:2","4:3"};
        int crop=crops.indexOf(parser.value("crop"));
        if(crop<0)origin::fail("Invalid crop.");
        auto raw=origin::RawPhoto::open(paths.first(),origin::dataRoot(),origin::Framing(crop));
        origin::Catalog catalog;
        auto e=raw->defaults(catalog);
        if(parser.isSet("lamp")) {
            e.lamp=parser.value("lamp");
            if(catalog.groups["Planckian"].contains(e.lamp))e.values["cct"]=raw->profile->at(e.lamp).cct;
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
        auto report=raw->exportImage(out,e,catalog,parser.isSet("p3"),o);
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
    parser.addOption({"recovery","Off, Conservative (default) or Guided for export.","mode"});
    parser.addOption({"tiff","Develop one RAW to TIFF and print JSON diagnostics.","file"});
    parser.addOption({"export","Export one RAW as TIFF, JPEG, JXL, PNG or conversion-only DNG.","file"});
    parser.addOption({"cpu-export","Force CPU export."});
    parser.addOption({"bits","TIFF depth, 8 or 16.","depth","16"});
    parser.addOption({"zip","Use TIFF ZIP compression (default)."});
    parser.addOption({"no-zip","Use uncompressed TIFF."});
    parser.addOption({"quality","JPEG quality, 1 to 100.","quality","95"});
    parser.addOption({"subsampling","JPEG subsampling, 444, 422 or 420.","sampling","444"});
    parser.addOption({"progressive","Use progressive JPEG."});
    parser.addOption({"effort","JPEG XL effort, 1 to 9.","effort","7"});
    parser.addOption({"distance","Enable lossy JPEG XL, distance 0.1 to 10.","distance"});
    parser.addOption({"wb","Camera white balance for export (shot or source).","mode","shot"});
    parser.addOption({"lamp","Use a discrete SSF Works illuminant for export.","id"});
    parser.addOption({"profile-ev","Pre-profile exposure for export.","stops","0"});
    parser.addOption({"exposure","Scene exposure for export.","stops","0"});
    parser.addOption({"p3","Use Display P3 for export."});
    parser.addOption({"acescct","Export a 16-bit AP1 / ACEScct TIFF before the display transform."});
    parser.addOption({"cpu-preview","Use CPU processing for the RAW preview, including zoomed regions."});
    parser.addOption({"gallery","Start in the rendered examples."});
    parser.addPositionalArgument("images","RAW folder, CR3, ORF, NEF, Bayer DNG or Linear DNG files.","[images…]");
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
    return app.exec();
}
