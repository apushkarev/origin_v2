#include "inspector.h"
#include <algorithm>

namespace origin {
namespace {
QScrollArea *scrollPane(QWidget *w) {
    auto *s=new QScrollArea;
    s->setFrameShape(QFrame::NoFrame);
    s->setWidgetResizable(true);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    s->setWidget(w);
    return s;
}
class Switch : public QPushButton {
public:
    Switch() {
        setObjectName("catOn");setCheckable(true);
        setAccessibleName("Enable post-conversion CAT");setToolTip(accessibleName());
        setFixedSize(28,18);setCursor(Qt::PointingHandCursor);
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);
        p.setBrush(QColor(isChecked()?"#f3be73":"#65686c"));p.drawRoundedRect(0,2,27,15,7.5,7.5);
        p.setBrush(QColor("#202124"));p.drawEllipse(isChecked()?14:2,4,11,11);
    }
};
}

Inspector::Inspector(const Catalog &data):catalog(data),defaults(data.defaults) {
    setObjectName("inspector");
    auto *root=column(this);
    scopes=new Scopes;
    root->addWidget(scopes);
    auto *tabs=panel("tabs");
    tabs->setFixedHeight(46);
    auto *h=row(tabs,15,12);
    auto *pages=new QStackedWidget;
    auto *group=new QButtonGroup(this);
    for (int i=0;i<2;++i) {
        auto *tab=button(i?"info":"adjust",i?"Info":"Adjust",i?"info":"sliders");
        tab->setProperty("tab",true);
        tab->setFixedHeight(44);tab->setCheckable(true);tab->setChecked(i==0);
        group->addButton(tab,i);h->addWidget(tab);
    }
    connect(group,&QButtonGroup::idClicked,pages,&QStackedWidget::setCurrentIndex);
    h->addStretch();
    auto *revert=button("revert",{},"reset","Reset all adjustments");
    connect(revert,&QPushButton::clicked,this,[this]{emit edited(defaults);});
    h->addWidget(revert);
    root->addWidget(tabs);root->addWidget(pages,1);
    auto *adjust=new QWidget;
    stack=column(adjust);
    auto *area=scrollPane(adjust);
    area->setObjectName("controls");
    pages->addWidget(area);
    info=paragraph({});
    info->setAlignment(Qt::AlignTop);
    info->setMargin(18);
    auto *metadata=new QWidget;
    auto *fields=column(metadata);
    pixel=paragraph({});pixel->setObjectName("pixel");pixel->setWordWrap(true);pixel->setMargin(15);
    fields->addWidget(pixel);fields->addWidget(info);fields->addStretch();
    pages->addWidget(scrollPane(metadata));
    auto *first=new QWidget;
    auto *p=column(first);
    p->setContentsMargins(18,17,18,17);
    camera=combo("profile",catalog.cameras);
    setting(p,"profile","Camera profile",camera);
    connect(camera,&QComboBox::textActivated,this,[this](QString id){
        auto e=current;e.camera=id;emit edited(e);
    });
    stack->addWidget(first);
    conversion();
    addSliders(section("adaptation"),"cat");
    addSliders(section("tone"),"tone");
    localTone();
    addSliders(section("saturation"),"saturation");
    addSliders(section("equalizer",false),"equalizer");
    curves();
    stack->addStretch();
    setEdit(catalog.defaults);
}

void Inspector::resizeEvent(QResizeEvent *) {scopes->setFixedHeight(width());}
void Inspector::describe(QString html) {info->setText(html);}
void Inspector::inspect(QString text) {pixel->setText(text);}
void Inspector::setPicking(bool active) {picker->setChecked(active);}
void Inspector::source(const Edit &base,bool sensor) {
    defaults=base;raw=sensor;
    camera->setEnabled(!raw);
    const bool embedded=base.matrixOnly();
    camera->clear();camera->addItems(embedded?QStringList{base.camera}:catalog.cameras);
    lock->setVisible(!embedded);spectrum->setVisible(!embedded);
    recovery->setToolTip(raw?"Estimate clipped channels before conversion. J shows the original clipping.":"");
    pixel->setVisible(raw);
    inspect(raw?"Move over the image to inspect a sensor pixel.":"");
    family->clear();family->addItems(embedded?QStringList{base.lamp}:catalog.families);
    controls["cct"]->setToolTip(raw?"Snaps to the nearest installed Planckian anchor.":"");
}
void Inspector::display(const Frame &f,int t) {
    if (t!=target) {target=t;setEdit(current);}
    auto codes=[](Vec v) {
        return QString("%1 %2 %3").arg(qRound(v.x*255)).arg(qRound(v.y*255)).arg(qRound(v.z*255));
    };
    endpoints->setText("Black  "+codes(f.levels.black)+"     White  "+codes(f.levels.white));
    if(frame.pixels.cacheKey()==f.pixels.cacheKey())return;
    frame=f;
    frame.detail={}; // scopes always use the whole photograph
    scopes->setFrame(frame);refreshCurve();
}

QVBoxLayout *Inspector::section(QString key,bool open) {
    const auto title=catalog.help[key].toObject()["title"].toString();
    auto *head=panel("section");
    head->setFixedHeight(45);
    auto *h=row(head,15,2);
    auto *body=new QWidget;
    body->setObjectName(key+"Body");
    auto *v=column(body,6);
    v->setContentsMargins(18,2,18,17);
    auto *expand=button(key,{}, {},title);
    expand->setProperty("sectionTitle",true);
    const auto caption=QString(title).replace("&","&&").toUpper();
    expand->setCheckable(true);
    expand->setAccessibleName(title);
    auto toggle=[=](bool on){
        body->setVisible(on);
        expand->setText((on?"⌄  ":"›  ")+caption);
    };
    connect(expand,&QPushButton::toggled,this,toggle);
    expand->setChecked(open);toggle(open);
    if (key=="curves" || key=="equalizer" || key=="localTone") connect(expand,&QPushButton::toggled,this,[this,head](bool expanded){
        if (!expanded) return;
        QTimer::singleShot(0,this,[this,head]{
            auto *area=findChild<QScrollArea *>("controls");
            area->verticalScrollBar()->setValue(head->y());
        });
    });
    auto *help=button("help-"+key,{},"help","About "+title);
    help->setFixedWidth(20);help->setIconSize({14,14});
    connect(help,&QPushButton::clicked,this,[this,key]{showHelp(key);});
    auto *clear=button("reset-"+key,{},"reset",key=="curves"?"Reset current curve":"Reset "+title);
    clear->setIconSize({14,14});
    connect(clear,&QPushButton::clicked,this,[this,key]{reset(key);});
    h->addWidget(expand);h->addWidget(help);h->addStretch();h->addWidget(clear);
    if (key=="conversion") {
        picker=button("sampler",{},"pipette","Sample white balance from a neutral patch (W)");
        picker->setFixedWidth(23);picker->setCheckable(true);
        connect(picker,&QPushButton::clicked,this,&Inspector::pickRequested);
        h->insertWidget(h->count()-1,picker);
    } else if (key=="adaptation") {
        bypass=new Switch;
        connect(bypass,&QPushButton::clicked,this,[this](bool on){auto e=current;e.cat=on;emit edited(e);});
        h->addWidget(bypass);
    }
    stack->addWidget(head);
    stack->addWidget(body);
    return v;
}

void Inspector::setting(QVBoxLayout *v,QString key,QString label,QWidget *widget) {
    auto *line=row(nullptr,0,6);
    auto *name=button("help-"+key,label,{},"About "+label);
    name->setProperty("label",true);name->setCursor(Qt::WhatsThisCursor);
    name->setFixedWidth(102);
    connect(name,&QPushButton::clicked,this,[this,key]{showHelp(key);});
    line->addWidget(name);line->addWidget(widget,1);v->addLayout(line);
}

void Inspector::addSliders(QVBoxLayout *v,QString section) {
    for (const auto &key:catalog.sections.value(section)) {
        const auto s=catalog.sliders.value(key);
        auto *w=new SliderRow(key,s);
        controls.insert(key,w);
        connect(w,&SliderRow::help,this,[this,key]{showHelp(key);});
        connect(w,&SliderRow::beginEdit,this,&Inspector::beginEdit);
        connect(w,&SliderRow::endEdit,this,&Inspector::endEdit);
        connect(w,&SliderRow::changed,this,[this,key,s](double n){
            auto e=current;
            e.values[key]=std::clamp(qRound(n/s.step)*s.step,s.low,s.high);
            if(raw && key=="cct") {
                const double requested=e.values[key];
                double best=1e9;
                for(const auto &id:catalog.groups.value("Planckian")) {
                    double k=catalog.lights.value(id).cct;
                    if(std::abs(k-requested)<best) {best=std::abs(k-requested);e.lamp=id;e.values[key]=k;}
                }
                if(e==current) {setEdit(e);return;}
            }
            emit edited(e);
        });
        v->addWidget(w);
    }
}

void Inspector::conversion() {
    auto *v=section("conversion");
    family=combo("family",catalog.families);
    setting(v,"family","Scene light",family);
    connect(family,&QComboBox::textActivated,this,[this](QString f){
        if (f==catalog.lights.value(current.lamp).group) return;
        static const QMap<QString,QString> defaults={{"Planckian","P5500"},{"Fluorescent","FL11"},
            {"Measured daylight","Sun-50"},{"Blue Bump LED","LED-B4"}};
        const auto ids=catalog.groups.value(f);
        if(ids.isEmpty())return;
        auto e=current;e.lamp=ids.contains(defaults.value(f))?defaults.value(f):ids.first();
        if(f=="Planckian")e.values["cct"]=catalog.lights.value(e.lamp).cct;
        emit edited(e);
    });
    v->addSpacing(3);
    swatches=new LightGrid(catalog);
    v->addWidget(swatches);
    connect(swatches,&LightGrid::selected,this,[this](QString id){
        auto e=current;e.lamp=id;emit edited(e);
    });
    addSliders(v,"planck");
    auto *h=row(nullptr,0,1);
    lock=button("lock",{},"unlock","Lock the scene light");
    lock->setCheckable(true);lock->setFixedWidth(18);lock->setIconSize({15,15});
    connect(lock,&QPushButton::clicked,this,[this](bool on){auto e=current;e.locked=on;emit edited(e);});
    mode=combo("wbMode",{"As shot","Follow source"},true);
    connect(mode,&QComboBox::textActivated,this,[this](QString id){
        auto e=current;e.wb=id;emit edited(e);
    });
    spectrum=button("spectrum"," ","spectrum","View spectral power distribution");
    spectrum->setIconSize({15,15});
    connect(spectrum,&QPushButton::clicked,this,[this]{
        auto lamp=catalog.light(current);
        showDialog(this,lamp.id+"  ·  "+spectrum->text(),spectrumPlot(lamp));
    });
    h->addWidget(lock);h->addWidget(mode);h->addStretch();h->addWidget(spectrum);
    v->addLayout(h);
    addSliders(v,"placement");
    recovery=combo("recovery",{"Off","Conservative","Guided"});
    setting(v,"recovery","Recovery",recovery);
    connect(recovery,&QComboBox::textActivated,this,[this](QString id){
        auto e=current;e.recovery=id;emit edited(e);
    });
}

void Inspector::localTone() {
    auto *v=section("localTone");
    toneFilter=new Segments("toneFilter",{"A   Surface Blur","B   Guarded Guided"});
    toneFilter->setAccessibleName("Shadows and highlights filter");
    toneFilter->setToolTip("Press A or B to switch filters. Set a nonzero Amount to see a difference.");
    connect(toneFilter,&Segments::selected,this,[this](int id){
        auto e=current;
        e.toneFilter=id==0?ToneFilter::Surface:ToneFilter::Guarded;
        if(e!=current)emit edited(e);
    });
    v->addWidget(toneFilter);
    legacyTone=new QLabel("Saved fixed zones active. Select A or B to use local masks with these amounts.");
    legacyTone->setObjectName("legacyTone");
    legacyTone->setWordWrap(true);
    legacyTone->hide();
    v->addWidget(legacyTone);
    for(const QString key:{"shadow","highlight"}) {
        auto *line=row(nullptr,0,9);
        const QString title=key=="shadow"?"Shadows":"Highlights";
        auto *label=new QLabel(title);
        label->setObjectName("zoneHeading");
        auto *divider=panel("divider");
        divider->setFixedHeight(1);
        auto *clear=button("reset-"+key,{},"reset","Reset "+title);
        clear->setFixedSize(22,22);
        clear->setIconSize({13,13});
        connect(clear,&QPushButton::clicked,this,[this,key]{reset(key);});
        line->addWidget(label);
        line->addWidget(divider,1);
        line->addWidget(clear);
        v->addSpacing(3);
        v->addLayout(line);
        addSliders(v,key);
    }
}

void Inspector::curves() {
    auto *v=section("curves",false);
    auto *autoTitle=button("help-autoCurve","Auto curves · after OpenDRT",{},"About Auto Curves");
    autoTitle->setProperty("label",true);
    autoTitle->setCursor(Qt::WhatsThisCursor);
    connect(autoTitle,&QPushButton::clicked,this,[this]{showHelp("autoCurve");});
    v->addWidget(autoTitle);
    auto *options=row(nullptr,0,5);
    auto option=[&](QString id,QString text,QString tip,AutoCurve mode) {
        auto *b=button(id,text,{},tip+" Click again to switch off.");
        b->setCheckable(true);
        b->setProperty("autoCurve",true);
        b->setFixedHeight(28);
        b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        connect(b,&QPushButton::clicked,this,[this,mode](bool on){
            auto e=current;
            e.autoCurve=on?mode:AutoCurve::Off;
            emit edited(e);
        });
        options->addWidget(b,1);
        return b;
    };
    perChannel=option("autoPerChannel","Per Channel Contrast","Stretch each RGB channel independently.",AutoCurve::PerChannel);
    darkLight=option("autoDarkLight","Find Dark/Light Colors","Use the average colors of the darkest and brightest regions.",AutoCurve::DarkLight);
    v->addLayout(options);
    endpoints=new QLabel;
    endpoints->setObjectName("autoEndpoints");
    endpoints->setAlignment(Qt::AlignCenter);
    endpoints->setToolTip("Input black and white points in display RGB, from 0 to 255.");
    v->addWidget(endpoints);
    auto *divider=panel("divider");
    divider->setFixedHeight(1);
    v->addSpacing(3);v->addWidget(divider);v->addSpacing(3);
    space=new Segments("curveDomain",{"Scene","Display"});
    channel=new Segments("channel",{"RGB","Red","Green","Blue"});
    v->addWidget(space);v->addWidget(channel);
    curve=new CurveEditor;
    v->addWidget(curve);
    connect(space,&Segments::selected,this,&Inspector::refreshCurve);
    connect(channel,&Segments::selected,this,&Inspector::refreshCurve);
    connect(curve,&CurveEditor::beginEdit,this,&Inspector::beginEdit);
    connect(curve,&CurveEditor::endEdit,this,&Inspector::endEdit);
    connect(curve,&CurveEditor::edited,this,[this](Curve points){
        auto e=current;e.curves[space->index()][channel->index()]=points;emit edited(e);
    });
}

void Inspector::refreshCurve() {
    int i=space->index(),j=channel->index();
    curve->refresh(frame,current.curves[i][j],i,j);
}

void Inspector::setEdit(const Edit &e) {
    if(e.autoCurve!=current.autoCurve)endpoints->setText("Analyzing…");
    current=e;
    perChannel->setChecked(e.autoCurve==AutoCurve::PerChannel);
    darkLight->setChecked(e.autoCurve==AutoCurve::DarkLight);
    endpoints->setVisible(e.autoCurve!=AutoCurve::Off);
    camera->setCurrentText(e.camera);
    const auto lamp=catalog.light(e);
    family->setCurrentText(lamp.group);family->setEnabled(!e.locked && !e.matrixOnly());
    swatches->refresh(lamp.group,lamp.id,target,e.locked);
    const bool embedded=e.matrixOnly();
    if((mode->findText("Sampled")>=0)!=e.sampled.has_value() ||
       (mode->findText("Follow source")>=0)==embedded) {
        mode->clear();mode->addItem("As shot");
        if(e.sampled)mode->addItem("Sampled");
        if(!embedded)mode->addItem("Follow source");
    }
    mode->setCurrentText(e.wb);
    mode->setToolTip(e.wb=="Sampled" && e.sampled ?
        QString("Sampled RGB gains  %1 · 1 · %2").arg((*e.sampled)[0],0,'f',4).arg((*e.sampled)[2],0,'f',4):
        "White balance · Press W to sample a neutral patch");
    lock->setChecked(e.locked);lock->setIcon(glyph(e.locked?"lock":"unlock"));
    spectrum->setText(lamp.id=="Honeycomb-4690"?"4690 K  ·  SPD":
        QString("%1 K  ·  %2%3").arg(qRound(lamp.cct)).arg(lamp.duv>=0?"+":"").arg(lamp.duv,0,'f',4));
    recovery->setCurrentText(e.recovery);bypass->setChecked(e.cat);
    const bool legacy=e.toneFilter==ToneFilter::Legacy;
    toneFilter->select(legacy?-1:e.toneFilter==ToneFilter::Surface?0:1);
    legacyTone->setVisible(legacy);
    for (const auto &key:catalog.sections.value("planck")) controls[key]->setVisible(lamp.group=="Planckian");
    for (auto it=controls.cbegin();it!=controls.cend();++it) {
        const bool enabled=(!legacy || (!it.key().endsWith("Width") && !it.key().endsWith("Radius"))) &&
            (it.key()!="cct" || !e.locked) &&
            (e.cat || (it.key()!="temp" && it.key()!="tint"));
        it.value()->updateValue(e.values[it.key()],enabled);
    }
    refreshCurve();
}

void Inspector::reset(QString key) {
    const auto &base=defaults;
    auto e=current;
    if (key=="curves") e.curves[space->index()][channel->index()]=base.curves[0][0];
    else {
        QStringList sections;
        if (key=="conversion") {
            e.locked=false;e.lamp=base.lamp;e.recovery=base.recovery;e.wb=base.wb;e.sampled.reset();
            sections={"planck","placement"};
        } else if (key=="adaptation") {e.cat=true;sections={"cat"};}
        else if (key=="localTone") {
            e.toneFilter=base.toneFilter;
            sections={"shadow","highlight"};
        } else sections={key};
        for(const auto &section:sections)
            for(const auto &id:catalog.sections.value(section)) e.values[id]=base.values[id];
    }
    emit edited(e);
}

void Inspector::showHelp(QString key) {
    auto content=catalog.help[key].toObject();
    if(raw) {
        if(key=="profile")content["note"]="Matched to this camera’s RAW metadata. The Info panel lists the installed SSF Works revision.";
        if(key=="place")content["note"]="The gain is applied directly to balanced camera RGB before NN-B and the JzAzBz LUT. The original sensor clip mask stays fixed.";
        if(key=="family") {
            auto options=content["options"].toObject();
            options["Honeycomb 4690 K"]="Capture spectrum assumed for the DSC_9435 chart session.";
            options["Planckian"]="CCT snaps to the closest installed camera transform. Tint acts before the profile.";
            for(const auto &group:catalog.families)if(!options.contains(group))
                options[group]="Use the "+group+" profile transform.";
            content["options"]=options;
        }
        if(key=="cct")content["note"]="This profile is discrete. The CCT slider snaps to the nearest installed anchor.";
        if(key=="conversion") {
            auto options=content["options"].toObject();
            options["As shot"]="Use the green-normalized camera metadata gains.";
            content["options"]=options;
        }
        if(key=="recovery") {
            content["text"]="Estimate saturated channels before camera conversion. Press J to check the original clip mask.";
            content["options"]=QJsonObject{
                {"Off","Use the recorded values."},
                {"Conservative","Use surviving channels and the conversion white balance to lift missing channels toward neutral."},
                {"Guided","Use color ratios from nearby unclipped pixels. Fall back to a neutral estimate when no usable neighbors remain."}};
            content["note"]="Both modes treat fully clipped pixels as neutral reflections. The original brightness, color and texture there are unknown. J still shows the recorded clipping.";
        }
        if(defaults.matrixOnly() && (key=="profile" || key=="family" || key=="conversion")) {
            const auto reason=defaults.lamp=="Embedded DNG"?
                "Origin uses the DNG color matrix when no matching profile is installed or the file indicates that WB may already be applied.":
                "No SSF Works profile is installed for this Olympus camera. Origin is using LibRaw’s camera matrix.";
            content={{"title",content["title"]},{"text",reason},
                     {"note","Scene light choices require a matching camera profile and unbalanced RGB. As shot uses the recorded neutral. Press W to sample a new one. Creative CAT stays independent."}};
        }
    }
    const QMap<QString,QString> names={{"family","Scene light"},{"profile","Camera profile"},{"recovery","Recovery"}};
    const auto s=catalog.sliders.value(key);
    const auto title=content["title"].toString(names.value(key,s.name));
    QString html=content["text"].toString();
    auto add=[&](QString text){if(!text.isEmpty())html+="<p>"+text+"</p>";};
    add(content["detail"].toString());
    if (key=="profile" && !raw) add("<b>Available cameras</b><br>"+catalog.cameras.join(" · "));
    auto options=content["options"].toObject();
    if (content.contains("select")) {
        auto *box=findChild<QComboBox *>(content["select"].toString());
        for (int i=0;box && i<box->count();++i) {
            const auto choice=box->itemText(i);
            const QString start=i==box->currentIndex()?"<b style='color:#f3be73'>":"<b>";
            add(start+choice+"</b> &nbsp;"+options[choice].toString());
        }
    } else {
        for (auto i=options.begin();i!=options.end();++i)
            add("<b>"+i.key()+"</b> &nbsp;"+i.value().toString());
    }
    if(catalog.sliders.contains(key)) {
        const QString unit=s.track=="heat"?" K":key=="place" || key=="ev"?" EV":s.unit;
        add(QString("<b>%1 to %2%5</b> &nbsp;·&nbsp; Step %3%5 &nbsp;·&nbsp; Default %4%5")
            .arg(s.low).arg(s.high).arg(s.step).arg(s.reset).arg(unit));
    }
    if(content.contains("note"))add("<span style='color:#bec1ca'>"+content["note"].toString()+"</span>");
    showDialog(this,title,paragraph(html));
}
} // namespace origin
