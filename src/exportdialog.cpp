#include "exportdialog.h"
#include "hdr_kernel.h"

namespace origin {
// Use stable suffixes and sampling names. The menu can change when a
// codec is unavailable or when a selection contains example photos.
namespace {
const QList<int> depths{10,12,16};
QString depthKey(int target) {return target==hdr::Target?"jxl/pqBits":"jxl/bits";}
int savedDepth(int target) {
    const int n=QSettings().value("export/"+depthKey(target)).toInt();
    return depths.contains(n)?n:target==hdr::Target?12:16;
}
const QStringList samplingNames={"444","422","420"};
}

ExportOptions ExportDialog::lastUsed(int target) {
    ExportOptions o;
    QSettings s;
    s.beginGroup("export");
    const auto suffix=s.value("format").toString();
    for(auto f:{FileFormat::Tiff,FileFormat::Jpeg,FileFormat::Jxl,FileFormat::Avif,FileFormat::Dng,FileFormat::Png,FileFormat::Recipe,FileFormat::Exr}) {
        if(ExportOptions{.format=f}.suffix()==suffix && (f!=FileFormat::Jxl || ExportOptions::hasJxl()) &&
           (f!=FileFormat::Avif || ExportOptions::hasAvif()))
            o.format=f;
    }
    auto number=[&](QString key,int fallback,int min,int max) {
        bool ok=false;
        int n=s.value(key).toInt(&ok);
        return ok && n>=min && n<=max?n:fallback;
    };
    o.gpu=s.value("metal",o.gpu).toBool();
    const int edge=s.value("longEdge").toInt();
    if(edge==1920 || edge==2560 || edge==3840)o.longEdge=edge;
    if(s.value("tiff/bits").toInt()==8)o.tiffBits=8;
    // The old AP1 option used the same TIFF suffix as display exports.
    if(suffix=="scene-tiff" || (suffix==".tif" && s.value("tiff/acescct").toBool()))
        o.format=FileFormat::SceneTiff;
    o.zip=s.value("tiff/zip",o.zip).toBool();
    o.quality=number("jpeg/quality",o.quality,1,100);
    const auto index=samplingNames.indexOf(s.value("jpeg/sampling").toString());
    if(index>=0)o.subsampling=int(index);
    o.progressive=s.value("jpeg/progressive",o.progressive).toBool();
    o.avifQuality=number("avif/quality",o.avifQuality,1,100);
    o.avifSpeed=number("avif/speed",o.avifSpeed,0,10);
    o.avifSampling=number("avif/sampling",0,0,1);
    o.jxlBits=savedDepth(target);
    o.lossless=s.value("jxl/lossless",o.lossless).toBool();
    o.effort=number("jxl/effort",o.effort,1,9);
    o.distance=number("jxl/distanceTenths",qRound(o.distance*10),1,100)/10.;
    return o;
}

QString ExportDialog::lastFolder(const QString &fallback) {
    const QFileInfo dir(QSettings().value("exportFolder").toString());
    return dir.isAbsolute() && dir.isDir() && dir.isWritable()?dir.absoluteFilePath():fallback;
}

void ExportDialog::remember(const ExportOptions &o,const QString &folder,int target) {
    QSettings s;
    s.setValue("exportFolder",QDir(folder).absolutePath());
    s.beginGroup("export");
    s.setValue("format",o.acesCct()?QStringLiteral("scene-tiff"):o.suffix());
    s.setValue("metal",o.gpu);
    if(o.format!=FileFormat::Recipe)s.setValue("longEdge",o.longEdge);
    s.setValue("tiff/bits",o.tiffBits);
    s.remove("tiff/acescct");
    s.setValue("tiff/zip",o.zip);
    s.setValue("jpeg/quality",o.quality);
    s.setValue("jpeg/sampling",samplingNames.at(o.subsampling));
    s.setValue("jpeg/progressive",o.progressive);
    s.setValue("avif/quality",o.avifQuality);
    s.setValue("avif/speed",o.avifSpeed);
    s.setValue("avif/sampling",o.avifSampling);
    s.setValue(depthKey(target),o.jxlBits);
    s.setValue("jxl/lossless",o.lossless);
    s.setValue("jxl/effort",o.effort);
    s.setValue("jxl/distanceTenths",qRound(o.distance*10));
    s.sync();
}

QWidget *ExportDialog::line(QString title,QWidget *field) {
    auto *w=new QWidget;
    auto *h=row(w,0,12);
    auto *label=new QLabel(title);
    label->setFixedWidth(108);
    label->setBuddy(field);
    field->setAccessibleName(title);
    h->addWidget(label);h->addWidget(field,1);
    layout()->addWidget(w);
    return w;
}

QSlider *ExportDialog::slider(QString name,int low,int high,int value,int scale) {
    auto *w=new QWidget;
    auto *h=row(w,0,12);
    auto *s=new QSlider(Qt::Horizontal);
    s->setObjectName("export"+name);
    s->setAccessibleName(name);
    s->setRange(low,high);
    s->setValue(value);
    auto *number=new QDoubleSpinBox;
    number->setLocale(QLocale::c());
    number->setButtonSymbols(QAbstractSpinBox::NoButtons);
    number->setDecimals(scale==1?0:1);
    number->setSingleStep(1./scale);
    number->setRange(double(low)/scale,double(high)/scale);
    number->setValue(double(value)/scale);
    number->setAlignment(Qt::AlignCenter);
    number->setAccessibleName(name);
    number->setFixedSize(48,26);
    connect(number,&QDoubleSpinBox::valueChanged,s,[=](double x){s->setValue(qRound(x*scale));});
    connect(s,&QSlider::valueChanged,number,[=](int x){number->setValue(double(x)/scale);});
    h->addWidget(s,1);h->addWidget(number);
    line(name,w);
    return s;
}

ExportDialog::ExportDialog(QWidget *parent,int count,bool raw,int space,const ExportOptions &o,bool mixedSpaces)
    :QDialog(parent),displaySpace(space) {
    if(!hdrOutputEnabled && space==hdr::Target)space=displaySpace=0;
    setObjectName("exportDialog");
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle("Export");
    setFixedWidth(472);
    auto *v=column(this,11);
    v->setContentsMargins(20,18,20,20);
    auto *header=row(nullptr,0,10);
    auto *title=new QLabel("Export");
    title->setObjectName("dialogTitle");
    header->addWidget(title);header->addStretch();
    auto *close=button("close",{},"x","Close");
    connect(close,&QPushButton::clicked,this,&QDialog::reject);
    header->addWidget(close);v->addLayout(header);
    auto divider=[&]{
        auto *rule=panel("divider");
        rule->setFixedHeight(1);
        v->addWidget(rule);
    };
    divider();
    format=combo("exportType",{});
    auto add=[&](QString label,FileFormat type){format->addItem(label,int(type));};
    if(raw) {
        add("JPEG (display)",FileFormat::Jpeg);
        if(ExportOptions::hasJxl())add("JPEG XL (display)",FileFormat::Jxl);
        if(ExportOptions::hasAvif())add("AVIF (display)",FileFormat::Avif);
        add("TIFF (display)",FileFormat::Tiff);
    }
    add("PNG (display)",FileFormat::Png);
    if(raw) {
        add("TIFF (scene)",FileFormat::SceneTiff);
        add("Open EXR",FileFormat::Exr);
        add("Linear DNG",FileFormat::Dng);
    }
    add("Recipe JSON",FileFormat::Recipe);
    auto initial=o.format;
    if(raw && space==hdr::Target && (initial==FileFormat::Tiff || initial==FileFormat::Jpeg || initial==FileFormat::Png))
        initial=ExportOptions::hasJxl()?FileFormat::Jxl:FileFormat::Avif;
    format->setCurrentIndex(std::max(0,format->findData(int(initial))));
    line("Format",format);
    QStringList spaces{"sRGB","Display P3"};
    if(hdrOutputEnabled)spaces.append("HDR PQ");
    color=new Segments("exportColor",spaces,space);
    if(hdrOutputEnabled)color->option(hdr::Target)->setToolTip("Rec.2100 PQ · P3-D65 limited · 1,000 nits · 203-nit white guide");
    perPhoto=new QCheckBox("Use each photo’s saved color space");
    perPhoto->setObjectName("exportPerPhoto");
    perPhoto->setChecked(mixedSpaces);
    v->addWidget(perPhoto);
    auto *colorLine=line(count>1?"Batch space":"Color space",color);
    auto *xyzLine=line("Color space",new QLabel("XYZ D50  ·  16-bit linear"));
    auto *sceneSpace=line("Color space",new QLabel("ACES AP1 / ACEScct"));
    auto *exrSpace=line("Color space",new QLabel("ACES AP1 / Linear"));
    const QStringList processing{"Conversion only","With corrections"};
    sceneTiffMode=new Segments("exportSceneTiff",processing,o.acesCct() && o.withCorrections);
    exrMode=new Segments("exportExr",processing,o.format==FileFormat::Exr && o.withCorrections);
    auto *tiffProcessing=line("Processing",sceneTiffMode);
    auto *exrProcessing=line("Processing",exrMode);
    fit=combo("exportFit",{});
    fit->addItem("Original size",0);
    for(int edge:ExportOptions::fitEdges)
        fit->addItem(QString("%1 px · long edge").arg(edge),edge);
    fit->setCurrentIndex(std::max(0,fit->findData(o.longEdge)));
    fit->setToolTip("Fit applies Publish sharpening to display output. Original size, scene formats and DNG skip sharpening.");
    connect(fit,&QComboBox::currentIndexChanged,this,[this]{emit fitChanged(fit->currentData().toInt());});
    auto *fitLine=line("Fit image",fit);
    depth=new Segments("exportBits",{"8-bit","16-bit"},o.tiffBits==16);
    compression=new Segments("exportCompression",{"None","ZIP"},o.zip);
    auto *depthLine=line("Bit depth",depth);
    auto *fixedDepth=new QLabel("16-bit");
    fixedDepth->setFixedHeight(depth->height());
    auto *acesDepth=line("Bit depth",fixedDepth);
    auto *exrDepth=line("Bit depth",new QLabel("32-bit float"));
    auto *zipLine=line("Compression",compression);
    auto *exrZip=line("Compression",new QLabel("ZIP"));
    quality=slider("Quality",1,100,o.quality);
    sampling=new Segments("exportSubsampling",{"4:4:4","4:2:2","4:2:0"},o.subsampling);
    auto *samplingLine=line("Subsampling",sampling);
    progressive=new QCheckBox("Progressive");
    progressive->setObjectName("exportProgressive");
    progressive->setChecked(o.progressive);
    auto *progressiveLine=line("Encoding",progressive);
    jxlDepth=new Segments("jxlDepth",{"10-bit","12-bit","16-bit"},depths.indexOf(o.jxlBits));
    pendingDepth[0]=depths.indexOf(savedDepth(0));
    pendingDepth[1]=depths.indexOf(savedDepth(hdr::Target));
    auto selectSpace=[this](int next) {
        pendingDepth[displaySpace==hdr::Target]=jxlDepth->index();
        displaySpace=next;
        jxlDepth->select(pendingDepth[next==hdr::Target]);
        emit spaceChanged(displaySpace);
    };
    auto *jxlDepthLine=line("Bit depth",jxlDepth);
    auto *avifDepth=line("Bit depth",new QLabel("10-bit"));
    avifQuality=slider("Quality",1,100,o.avifQuality);
    avifQuality->setObjectName("avifQuality");
    avifSampling=new Segments("avifSampling",{"4:4:4","4:2:0"},o.avifSampling);
    auto *avifSampleLine=line("Subsampling",avifSampling);
    avifSpeed=slider("Speed",0,10,o.avifSpeed);
    mode=new Segments("jxlMode",{"Lossless","Lossy"},!o.lossless);
    auto *modeLine=line("Compression",mode);
    distance=slider("Distance",1,100,qRound(o.distance*10),10);
    effort=slider("Effort",1,9,o.effort);
#ifdef ORIGIN_D3D12
    processor=new Segments("exportRenderer",{"Direct3D · Auto","CPU"},!o.gpu);
#else
    processor=new Segments("exportRenderer",{"Metal · Auto","CPU"},!o.gpu);
#endif
    auto *backendLine=line("Renderer",processor);
    divider();
    auto *footer=row(nullptr,0,8);
    auto *cancel=button("cancel","Cancel");
    connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
    save=button("save",count>1?QString("Export %1 photos…").arg(count):"Export…");
    save->setIcon(glyph("export",QColor("#211708")));
    save->setFixedHeight(32);save->setMinimumWidth(124);
    save->setDefault(true);
    footer->addStretch();footer->addWidget(cancel);footer->addWidget(save);v->addLayout(footer);
    auto updateForm=[=,this] {
        const auto f=FileFormat(format->currentData().toInt());
        const bool jpeg=f==FileFormat::Jpeg,jxl=f==FileFormat::Jxl;
        const bool tiff=f==FileFormat::Tiff,avif=f==FileFormat::Avif;
        const bool sceneTiff=f==FileFormat::SceneTiff,exr=f==FileFormat::Exr;
        if(displaySpace==hdr::Target && (jpeg || f==FileFormat::Png || tiff)) {
            selectSpace(0);
        }
        if(hdrOutputEnabled)color->option(hdr::Target)->setVisible(jxl || avif);
        jxlDepthLine->setVisible(jxl);
        avifDepth->setVisible(avif);
        avifQuality->parentWidget()->parentWidget()->setVisible(avif);
        avifSpeed->parentWidget()->parentWidget()->setVisible(avif);
        avifSampleLine->setVisible(avif);
        color->select(displaySpace);
        const bool display=jpeg || jxl || avif || tiff || f==FileFormat::Png;
        const bool compatible=space!=hdr::Target || jxl || avif;
        const bool offerPerPhoto=mixedSpaces && display && compatible;
        usePhotoSpaces=offerPerPhoto && perPhoto->isChecked();
        perPhoto->setVisible(offerPerPhoto);
        colorLine->setVisible(display && !usePhotoSpaces);
        xyzLine->setVisible(f==FileFormat::Dng);
        fitLine->setVisible(f!=FileFormat::Recipe);
        sceneSpace->setVisible(sceneTiff);
        exrSpace->setVisible(exr);
        tiffProcessing->setVisible(sceneTiff);
        exrProcessing->setVisible(exr);
        depthLine->setVisible(tiff);
        acesDepth->setVisible(sceneTiff);
        exrDepth->setVisible(exr);
        zipLine->setVisible(tiff || sceneTiff);
        exrZip->setVisible(exr);
        quality->parentWidget()->parentWidget()->setVisible(jpeg);
        samplingLine->setVisible(jpeg);progressiveLine->setVisible(jpeg);
        modeLine->setVisible(jxl);
        distance->parentWidget()->parentWidget()->setVisible(jxl && mode->index()==1);
        effort->parentWidget()->parentWidget()->setVisible(jxl);
#if defined(Q_OS_MACOS) || defined(ORIGIN_D3D12)
        backendLine->setVisible(raw && f!=FileFormat::Recipe);
#else
        backendLine->hide();
#endif
        layout()->activate();
        setFixedHeight(layout()->sizeHint().height());
    };
    connect(color,&Segments::selected,this,[updateForm,selectSpace](int index){
        selectSpace(index);
        updateForm();
    });
    connect(perPhoto,&QCheckBox::toggled,this,updateForm);
    connect(format,&QComboBox::currentIndexChanged,this,updateForm);
    connect(mode,&Segments::selected,this,updateForm);
    updateForm();
}

std::optional<int> ExportDialog::exportSpace() const {
    const auto type=FileFormat(format->currentData().toInt());
    if(usePhotoSpaces || type==FileFormat::Recipe || type==FileFormat::Dng ||
       type==FileFormat::SceneTiff || type==FileFormat::Exr)return std::nullopt;
    return displaySpace;
}

ExportOptions ExportDialog::options() const {
    ExportOptions o;
    o.format=FileFormat(format->currentData().toInt());
    o.withCorrections=(o.acesCct() && sceneTiffMode->index()==1) ||
                      (o.format==FileFormat::Exr && exrMode->index()==1);
    o.gpu=processor->index()==0;
    o.longEdge=fit->currentData().toInt();
    o.tiffBits=depth->index()==1?16:8;o.zip=compression->index()==1;
    o.quality=quality->value();o.subsampling=sampling->index();o.progressive=progressive->isChecked();
    o.jxlBits=depths.at(jxlDepth->index());
    o.avifQuality=avifQuality->value();o.avifSampling=avifSampling->index();o.avifSpeed=avifSpeed->value();
    o.lossless=mode->index()==0;o.effort=effort->value();o.distance=distance->value()/10.;
    return o;
}
} // namespace origin
