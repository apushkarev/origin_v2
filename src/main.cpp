#include "window.h"
#include "raw.h"
#include <cstdio>

namespace {
int develop(const QCommandLineParser &parser) {
    try {
        const auto paths=parser.positionalArguments();
        const QString out=parser.value("tiff");
        if(paths.size()!=1 || QFileInfo::exists(out) || QFileInfo(out).isSymLink())
            origin::fail("Supply one RAW input and a new TIFF output path.");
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
        e.recovery=parser.value("recovery");
        for(auto opt:{"profile-ev","exposure"}) {
            const QString key=QString(opt)=="exposure"?"ev":"place";
            auto s=catalog.sliders[key];
            bool ok=false;
            double value=parser.value(opt).toDouble(&ok);
            if(!ok || !std::isfinite(value) || value<s.low || value>s.high)origin::fail("Invalid exposure setting.");
            e.values[key]=value;
        }
        auto report=raw->exportTiff(out,e,catalog,parser.isSet("p3"));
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
    parser.addOption({"crop","Linear DNG framing for TIFF output (camera, full, 3:2, 4:3).","mode","camera"});
    parser.addOption({"recovery","Off, Conservative or Guided for TIFF output.","mode","Off"});
    parser.addOption({"tiff","Develop one supported RAW into a new 16-bit TIFF and print JSON diagnostics.","file"});
    parser.addOption({"wb","Camera white balance for TIFF output (shot or source).","mode","shot"});
    parser.addOption({"lamp","Use a discrete SSF Works illuminant for TIFF output.","id"});
    parser.addOption({"profile-ev","Pre-profile exposure for TIFF output.","stops","0"});
    parser.addOption({"exposure","Scene exposure for TIFF output.","stops","0"});
    parser.addOption({"p3","Use Display P3 for TIFF output."});
    parser.addOption({"cpu-preview","Use CPU processing for the RAW preview, including zoomed regions."});
    parser.addOption({"gallery","Start in the rendered examples."});
    parser.addPositionalArgument("images","RAW folder, ORF, NEF, Bayer DNG or Linear DNG files.","[images…]");
    parser.process(app);
    if(parser.isSet("cpu-preview"))qputenv("ORIGIN_PREVIEW_CPU","1");
    if(parser.isSet("tiff"))return develop(parser);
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
            if(window.empty() || window.ready())
                app.exit(window.grab().save(parser.value("snapshot"),"PNG")?0:1);
        });
        capture->start();
    }
    window.show();
    return app.exec();
}
