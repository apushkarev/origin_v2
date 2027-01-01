#include "inspector.h"
#include "output.h"
#include <algorithm>

namespace origin {
namespace {
bool requiresNormalization(const QString &key) {
    return key=="densityOffset" || key=="toneOffset";
}

QScrollArea *scrollPane(QWidget *w) {
    auto *s=new QScrollArea;
    s->setFrameShape(QFrame::NoFrame);
    s->setWidgetResizable(true);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    s->setWidget(w);
    return s;
}
// QPushButton uses a style-defined gap. Keep the glyph at its original
// size and give its icon slot a little extra room on the label side.
QPushButton *toolTab(const QString &id,const QString &label,const QString &icon) {
    auto *tab=button(id,label,icon);
    auto slot=tab->iconSize();
    slot.rwidth()+=3;
    QIcon padded;
    for(auto state:{QIcon::Off,QIcon::On}) {
        const auto image=tab->icon().pixmap({96,96},1.,QIcon::Normal,state).toImage();
        const int width=qRound(double(image.height())*slot.width()/slot.height());
        padded.addPixmap(QPixmap::fromImage(image.copy(0,0,width,image.height())),QIcon::Normal,state);
    }
    tab->setIcon(padded);
    tab->setIconSize(slot);
    tab->setProperty("tab",true);
    tab->setFixedHeight(44);
    tab->setCheckable(true);
    return tab;
}

class Switch : public QPushButton {
public:
    Switch(const QString &id,const QString &title) {
        setObjectName(id+"On");setCheckable(true);
        setAccessibleName("Enable "+title);
        setToolTip("Toggle "+title+" without losing its settings");
        setFixedSize(28,18);setCursor(Qt::PointingHandCursor);
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);
        if(!isEnabled())p.setOpacity(.4);
        p.setBrush(QColor(isChecked()?"#f3be73":"#65686c"));p.drawRoundedRect(0,2,27,15,7.5,7.5);
        p.setBrush(QColor("#202124"));p.drawEllipse(isChecked()?14:2,4,11,11);
    }
};
}

Inspector::Inspector(const Catalog &data):catalog(data),defaults(data.defaults) {
    setObjectName("inspector");
    auto *root=column(this);
    scopes=new Scopes;
    connect(scopes,&Scopes::skinChanged,this,&Inspector::skinChanged);
    root->addWidget(scopes);
    auto *tabs=panel("tabs");
    tabs->setFixedHeight(46);
    auto *h=row(tabs,8,2);
    auto *pages=new QStackedWidget;
    auto *group=new QButtonGroup(this);
    auto addTab=[&](const QString &id,const QString &label,const QString &icon) {
        auto *tab=toolTab(id,label,icon);
        group->addButton(tab,h->count());h->addWidget(tab);
    };
    addTab("adjust","Adjust","sliders");
    addTab("filmTab","Film","film");
    addTab("publishTab","Publish","export");
    editTab=group->button(0);
    editTab->setChecked(true);
    h->addStretch();
    root->addWidget(tabs);root->addWidget(pages,1);
    auto *adjust=new QWidget;
    auto *common=column(adjust);
    auto *area=scrollPane(adjust);
    area->setObjectName("controls");
    pages->addWidget(area);
    auto *publishPage=new QWidget;
    auto *publishArea=scrollPane(publishPage);
    pages->addWidget(publishArea);
    connect(pages,&QStackedWidget::currentChanged,this,[this,pages,publishArea]{
        emit publishChanged(pages->currentWidget()==publishArea);
    });
    auto *resetAll=panel("resetAll");
    resetAll->setFixedHeight(42);
    auto *revert=button("revert","Reset all adjustments","reset","Reset adjustments and keep crop, rotation and perspective");
    connect(revert,&QPushButton::clicked,this,[this]{
        if(picking)emit pickRequested(false);
        auto reset=defaults;
        reset.geometry=current.geometry;
        emit edited(reset);
    });
    row(resetAll,15,2)->addWidget(revert);
    common->addWidget(resetAll);

    auto *cameraBlock=new QWidget;
    auto *filmBlock=new QWidget;
    auto *toneBlock=new QWidget;
    common->addWidget(cameraBlock);
    // Share one switch and one CAT section. Only their display order changes.
    auto *filmAndCat=column(nullptr);
    common->addLayout(filmAndCat);
    filmAndCat->addWidget(filmMaster());
    auto *catBlock=new QWidget;
    filmAndCat->addWidget(catBlock);
    filmBlock->hide();
    connect(group,&QButtonGroup::idClicked,this,[=,this,scroll=std::array<int,2>{},active=0](int i) mutable {
        pages->setCurrentIndex(i<2?0:i-1);
        if(i>=2 || i==active)return;
        scroll[active]=area->verticalScrollBar()->value();
        active=i;
        editTab=group->button(i);
        filmAndCat->setDirection(i==0?QBoxLayout::TopToBottom:QBoxLayout::BottomToTop);
        cameraBlock->setVisible(i==0);
        toneBlock->setVisible(i==0);
        filmBlock->setVisible(i==1);
        common->activate();
        QTimer::singleShot(0,area,[area,value=scroll[i]]{area->verticalScrollBar()->setValue(value);});
    });

    stack=column(cameraBlock);
    conversion();
    stack=column(catBlock);
    addSliders(section("adaptation"),"cat");
    common->addWidget(filmBlock);
    stack=column(filmBlock);
    simulation();
    common->addWidget(toneBlock);
    stack=column(toneBlock);
    addSliders(section("tone"),"tone");
    localTone();
    addSliders(section("saturation"),"saturation");
    addSliders(section("equalizer",false),"equalizer");
    stack=common;
    curves();
    autoCurves();
    stack->addStretch();
    stack=column(publishPage);
    auto *sizeControls=column(nullptr,5);
    sizeControls->setContentsMargins(18,16,18,13);
    publishSize=combo("publishSize",{});
    for(int edge:ExportOptions::fitEdges)publishSize->addItem(QString("%1 px").arg(edge),edge);
    publishSize->setAccessibleName("Fit image by long edge");
    setting(sizeControls,"publishSize","Long edge",publishSize);
    publishPixels=new QLabel;
    publishPixels->setObjectName("publishPixels");
    publishPixels->setAlignment(Qt::AlignRight);
    sizeControls->addWidget(publishPixels);
    stack->addLayout(sizeControls);
    connect(publishSize,&QComboBox::currentIndexChanged,this,[this]{emit publishSizeChanged(publishEdge());});
    addSliders(section("publish"),"publish");
    stack->addStretch();
    setEdit(catalog.defaults);
}

int Inspector::publishEdge() const {return publishSize->currentData().toInt();}
void Inspector::setPublishEdge(int edge) {
    const int i=publishSize->findData(edge);
    if(i>=0)publishSize->setCurrentIndex(i);
}
void Inspector::setPublishDimensions(QSize size) {
    publishPixels->setText(QString("%1 × %2 px").arg(size.width()).arg(size.height()));
}

void Inspector::resizeEvent(QResizeEvent *) {scopes->setFixedHeight(qRound(.85*width()));}
void Inspector::setPicking(bool active) {
    picking=active;
    refreshWhiteBalance();
}
void Inspector::refreshWhiteBalance() {
    // Arming the picker is temporary. Cancel restores the committed selection.
    wbMode->select(picking || current.wb=="Sampled" ? 2 : current.wb=="Follow source" ? 1 : 0);
    auto *follow=wbMode->option(1);
    follow->setEnabled(!current.matrixOnly());
    follow->setToolTip(current.matrixOnly() ? "Follow source requires a scene light profile" :
                                           "Link white balance to the selected scene light");
    picker->setText(picking ? "Picking…" : current.sampled ? "Sampled" : "Pick");
    picker->setAccessibleName(picking ? "Cancel white balance picker" :
                              current.sampled ? "Sampled white balance" : "Pick white balance");
    if(picking)picker->setToolTip("Click a neutral patch in the photo. Press Esc to cancel.");
    else if(current.sampled)
        picker->setToolTip(QString("Sampled RGB gains  %1 · 1 · %2\nPress W to sample again.")
            .arg((*current.sampled)[0],0,'f',4).arg((*current.sampled)[2],0,'f',4));
    else picker->setToolTip("Sample white balance from a neutral patch (W)");
}
void Inspector::source(const Edit &base,bool sensor) {
    defaults=base;raw=sensor;
    const bool embedded=base.matrixOnly();
    lock->setVisible(!embedded);spectrum->setVisible(!embedded);
    recovery->setToolTip(raw?"Estimate clipped channels before conversion. J shows the original clipping.":"");
    family->clear();family->addItems(embedded?QStringList{base.lamp}:catalog.families);
    controls["cct"]->setToolTip(raw?"Fit camera color at the selected Planckian temperature.":"");
}
void Inspector::display(const Frame &f,int t) {
    if (t!=target) {target=t;setEdit(current);}
    if(frame.pixels.cacheKey()==f.pixels.cacheKey())return;
    frame=f;
    frame.skin={};frame.detail={}; // scopes always use the underlying whole photograph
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
    const auto caption=QString(title).replace("&","&&").toUpper();
    auto *expand=button(key,caption,"disclosure",title);
    expand->setIconSize({12,12});
    expand->setProperty("sectionTitle",true);
    expand->setCheckable(true);
    expand->setAccessibleName(title);
    connect(expand,&QPushButton::toggled,body,&QWidget::setVisible);
    expand->setChecked(open);
    body->setVisible(open);
    if (key=="autoCurve" || key=="curves" || key=="equalizer" || key=="localTone" || filmSections.contains(key)) connect(expand,&QPushButton::toggled,this,[this,head](bool expanded){
        if (!expanded) return;
        QTimer::singleShot(0,this,[this,head]{
            auto *area=findChild<QScrollArea *>("controls");
            area->verticalScrollBar()->setValue(head->mapTo(area->widget(),QPoint()).y());
        });
    });
    auto *help=button("help-"+key,{},"help","About "+title);
    help->setFixedWidth(20);help->setIconSize({14,14});
    connect(help,&QPushButton::clicked,this,[this,key]{showHelp(key);});
    auto *clear=button("reset-"+key,{},"reset",key=="curves"?"Reset current curve":"Reset "+title);
    clear->setIconSize({14,14});
    connect(clear,&QPushButton::clicked,this,[this,key]{reset(key);});
    h->addWidget(expand);h->addWidget(help);h->addStretch();h->addWidget(clear);
    if (key!="conversion") {
        const auto id=key=="adaptation"?QString("cat"):key;
        Q_ASSERT(switchableSections.contains(id));
        auto *toggle=new Switch(id,title);
        switches.insert(id,toggle);
        bodies.insert(id,body);
        connect(toggle,&QPushButton::clicked,this,[this,id](bool on){
            auto e=current;
            if(on)e.bypassed.remove(id);
            else e.bypassed.insert(id);
            emit edited(e);
        });
        h->addWidget(toggle);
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
            if(raw && key=="cct")e.lamp="P"+QString::number(qRound(e.values[key]));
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
        if (f==catalog.light(current).group) return;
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
    lock=button("lock","Lock source","unlock","Lock the scene light");
    lock->setCheckable(true);lock->setIconSize({15,15});
    connect(lock,&QPushButton::clicked,this,[this](bool on){auto e=current;e.locked=on;emit edited(e);});
    spectrum=button("spectrum"," ","spectrum","View spectral power distribution");
    spectrum->setIconSize({15,15});
    connect(spectrum,&QPushButton::clicked,this,[this]{
        auto lamp=catalog.light(current);
        showDialog(this,lamp.id+"  ·  "+spectrum->text(),spectrumPlot(lamp));
    });
    h->addWidget(lock);h->addStretch();h->addWidget(spectrum);
    v->addLayout(h);

    wbMode=new Segments("wbMode",{"As shot","Follow source","Pick"});
    wbMode->setAccessibleName("White balance");
    wbMode->option(0)->setToolTip("Use the white balance recorded by the camera");
    picker=wbMode->option(2);
    picker->setObjectName("sampler");
    picker->setIcon(glyph("pipette"));
    picker->setIconSize({14,14});
    connect(wbMode,&Segments::selected,this,[this](int index){
        // Recall a saved sample from another mode. A second click starts a fresh pick.
        if(index==2 && (picking || !current.sampled || current.wb=="Sampled")) {
            emit pickRequested(!picking);
            return;
        }
        if(picking)emit pickRequested(false);
        auto e=current;
        e.wb=index==0 ? "As shot" : index==1 ? "Follow source" : "Sampled";
        emit edited(e);
    });
    v->addWidget(wbMode);
    addSliders(v,"placement");
    recovery=combo("recovery",{"Off","Conservative","Guided"});
    setting(v,"recovery","Recovery",recovery);
    connect(recovery,&QComboBox::textActivated,this,[this](QString id){
        auto e=current;e.recovery=id;emit edited(e);
    });
}

QWidget *Inspector::filmMaster() {
    auto *master=panel("filmMaster");
    master->setFixedHeight(42);
    auto *header=row(master,15,2);
    filmOn=new Switch("film","film simulation and all film controls");
    auto *label=button("toggleFilm","Enable film","film",filmOn->toolTip());
    label->setFocusPolicy(Qt::NoFocus);
    connect(label,&QPushButton::clicked,filmOn,&QPushButton::click);
    header->addWidget(label,1);
    auto *resetFilm=button("reset-film",{},"reset","Reset film settings");
    resetFilm->setIconSize({14,14});
    connect(resetFilm,&QPushButton::clicked,this,[this]{
        auto e=current;
        for(const auto &id:filmSections)catalog.resetGrade(e,id);
        e.film=defaults.film;
        emit edited(e);
    });
    connect(filmOn,&QPushButton::clicked,this,[this](bool on){
        auto e=current;e.film.enabled=on;emit edited(e);
    });
    header->addWidget(resetFilm);header->addWidget(filmOn);
    return master;
}

void Inspector::simulation() {
    // The master is independent of each section switch and the shared grade.
    filmControls=new QWidget;
    stack->addWidget(filmControls);
    stack=column(filmControls);
    auto *selection=new QWidget;
    auto *v=column(selection,7);
    v->setContentsMargins(18,9,16,14);
    auto *title=button("help-film","FILM SIMULATION","help","About film simulation");
    title->setProperty("sectionTitle",true);
    title->setIconSize({14,14});
    connect(title,&QPushButton::clicked,this,[this]{showHelp("film");});
    v->addWidget(title,0,Qt::AlignLeft);
    stock=combo("filmStock",catalog.stockNames);
    paper=combo("filmPaper",catalog.paperNames);
    for(auto *box:{stock,paper}) {
        box->setFocusPolicy(Qt::StrongFocus);
        box->installEventFilter(this);
    }
    setting(v,"filmStock","Film stock",stock);
    setting(v,"filmPaper","Print medium",paper);
    stack->addWidget(selection);

    addSliders(section("preCat"),"preCat");
    auto *pre=section("preCurve",false);
    beforeChannel=new Segments("preChannel",{"RGB","Red","Green","Blue"});
    beforeCurve=new CurveEditor;
    beforeCurve->setObjectName("beforeCurve");
    beforeCurve->setAccessibleName("Pre-simulation scene curve");
    pre->addWidget(beforeChannel);pre->addWidget(beforeCurve);
    connect(beforeChannel,&Segments::selected,this,&Inspector::refreshCurve);
    connect(beforeCurve,&CurveEditor::beginEdit,this,&Inspector::beginEdit);
    connect(beforeCurve,&CurveEditor::endEdit,this,&Inspector::endEdit);
    connect(beforeCurve,&CurveEditor::edited,this,[this](Curve points){
        auto e=current;
        e.film.before[beforeChannel->index()]=points;
        emit edited(e);
    });
    addSliders(section("printCurve"),"printCurve");
    auto *look=section("lookPreset");
    filmMode=combo("filmMode",{"Stock default","Print absolute","Normalized"});
    setting(look,"filmMode","Tone mode",filmMode);
    for(auto *box:{stock,paper,filmMode})connect(box,&QComboBox::activated,this,[this,box]{
        if(box!=filmMode)box->setFocus(Qt::OtherFocusReason);
        selectFilm();
    });
    addSliders(look,"lookPreset");
    addSliders(section("trims",false),"trims");
}

void Inspector::selectFilm() {
    auto e=current;
    e.film.stock=catalog.stocks.at(stock->currentIndex());
    e.film.paper=catalog.papers.at(paper->currentIndex());
    e.film.mode=filmMode->currentIndex();
    emit edited(e);
}

bool Inspector::eventFilter(QObject *watched,QEvent *event) {
    if((watched==stock || watched==paper) && event->type()==QEvent::KeyPress) {
        auto *box=static_cast<QComboBox *>(watched);
        auto *key=static_cast<QKeyEvent *>(event);
        const int step=key->key()==Qt::Key_Down?1:key->key()==Qt::Key_Up?-1:0;
        // Leave open popup navigation and modified shortcuts to Qt.
        if(step && !(key->modifiers() & ~Qt::KeypadModifier) && box->hasFocus() &&
           box->isEnabled() && !box->view()->isVisible()) {
            const int next=box->currentIndex()+step;
            if(next>=0 && next<box->count()) {
                box->setCurrentIndex(next);
                selectFilm();
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched,event);
}

void Inspector::localTone() {
    auto *v=section("localTone");
    legacyTone=button("legacyTone","Convert fixed zones to local masks");
    connect(legacyTone,&QPushButton::clicked,this,[this]{
        auto e=current;
        e.toneFilter=ToneFilter::Guarded;
        emit edited(e);
    });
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

void Inspector::autoCurves() {
    auto *v=section("autoCurve");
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
}

void Inspector::curves() {
    auto *v=section("curves",false);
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
    const int c=beforeChannel->index();
    Frame inputs;
    inputs.samples=frame.preFilm;
    beforeCurve->refresh(inputs,current.film.before[c],0,c);
}

void Inspector::setEdit(const Edit &e) {
    current=e;
    perChannel->setChecked(e.autoCurve==AutoCurve::PerChannel);
    darkLight->setChecked(e.autoCurve==AutoCurve::DarkLight);
    const auto lamp=catalog.light(e);
    family->setCurrentText(lamp.group);family->setEnabled(!e.locked && !e.matrixOnly());
    swatches->refresh(lamp.group,lamp.id,target,e.locked);
    refreshWhiteBalance();
    lock->setChecked(e.locked);lock->setIcon(glyph(e.locked?"lock":"unlock"));
    spectrum->setText(lamp.id=="Custom"?"Measured SPD":lamp.id=="Honeycomb-4690"?"4690 K  ·  SPD":
        QString("%1 K  ·  %2%3").arg(qRound(lamp.cct)).arg(lamp.duv>=0?"+":"").arg(lamp.duv,0,'f',4));
    recovery->setCurrentText(e.recovery);
    filmOn->setChecked(e.film.enabled);
    filmControls->setEnabled(e.film.enabled);
    stock->setCurrentIndex(catalog.stocks.indexOf(e.film.stock));
    paper->setCurrentIndex(catalog.papers.indexOf(e.film.paper));
    filmMode->setCurrentIndex(e.film.mode);
    for(auto *box:{stock,paper})box->setToolTip(box->currentText());
    for(const auto &id:switchableSections) {
        const bool on=!e.bypassed.contains(id);
        switches[id]->setChecked(on);
        bodies[id]->setEnabled(on);
    }
    const bool normalized=e.film.enabled && e.film.normalizedTone();
    const bool legacy=e.toneFilter==ToneFilter::Legacy;
    legacyTone->setVisible(legacy);
    for (const auto &key:catalog.sections.value("planck")) controls[key]->setVisible(lamp.group=="Planckian");
    for (auto it=controls.cbegin();it!=controls.cend();++it) {
        const bool enabled=(!legacy || (!it.key().endsWith("Width") && !it.key().endsWith("Radius"))) &&
            (it.key()!="cct" || !e.locked) &&
            (normalized || !requiresNormalization(it.key()));
        it.value()->updateValue(e.values[it.key()],enabled);
    }
    refreshCurve();
}

void Inspector::reset(QString key) {
    const auto &base=defaults;
    auto e=current;
    if(key=="preCurve") {
        e.film.before[beforeChannel->index()]=base.curves[0][0];
    } else if (key=="curves") {
        e.curves[space->index()][channel->index()]=base.curves[0][0];
    } else if(key=="conversion") {
        if(picking)emit pickRequested(false);
        e.locked=false;e.lamp=base.lamp;e.recovery=base.recovery;e.wb=base.wb;e.sampled.reset();
        for(const auto &section:{"planck","placement"})
            for(const auto &id:catalog.sections.value(section)) e.values[id]=base.values[id];
    } else catalog.resetGrade(e,key=="adaptation"?"cat":key);
    emit edited(e);
}

void Inspector::showHelp(QString key) {
    auto content=catalog.help[key].toObject();
    if(requiresNormalization(key)) {
        const auto film=catalog.effective(current).film;
        if(!film.normalizedTone()) {
            const auto reason=film.mode==0 ?
                "This film and print pair defaults to Print absolute." : "Print absolute is selected.";
            content["detail"]=QString("<b>%1</b> Choose Normalized under Look preset → Tone mode to enable this control.").arg(reason);
        }
    }
    if(raw) {
        if(key=="place")content["note"]="The gain is applied directly to balanced camera RGB before NN-B and the JzAzBz LUT. The original sensor clip mask stays fixed.";
        if(key=="family") {
            auto options=content["options"].toObject();
            options["Honeycomb 4690 K"]="Capture spectrum assumed for the DSC_9435 chart session.";
            options["Planckian"]="Origin fits camera color to the spectrum at the selected temperature. Tint acts before the profile.";
            for(const auto &group:catalog.families)if(!options.contains(group))
                options[group]="Use the "+group+" profile transform.";
            content["options"]=options;
        }
        if(key=="cct")content["note"]="The selected temperature determines the Planckian spectrum used for camera profiling.";
        if(key=="conversion") {
            auto options=content["options"].toObject();
            options["As shot"]="Use the green-normalized camera metadata gains.";
            content["options"]=options;
        }
        if(key=="recovery") {
            content["text"]="Estimate saturated channels before camera conversion. Press J to check the original clip mask.";
            content["options"]=QJsonObject{
                {"Off","Use the recorded values."},
                {"Conservative","Estimate clipped channels from the measured levels and conversion white balance. The transition starts at the sensor’s linearity limit."},
                {"Guided","The default. Use intact neighbors to estimate a clipped channel. For a broad highlight with a consistent color around its edge, use the last surviving channel to carry that color inward. Otherwise fall back to Conservative."}};
            content["note"]="Where all channels clip, Guided can hold the estimated edge color. Otherwise the center is neutral. Its original brightness and detail are unknown.";
        }
        if(defaults.matrixOnly() && (key=="family" || key=="conversion")) {
            const auto reason=defaults.lamp=="Embedded DNG"?
                "Origin uses the DNG color matrix when no matching sensor measurements are installed or the file indicates that WB may already be applied.":
                "No SSF measurements are installed for this Olympus camera. Origin is using LibRaw’s camera matrix.";
            content={{"title",content["title"]},{"text",reason},
                     {"note","Scene light choices require matching camera measurements and unbalanced RGB. As shot uses the recorded neutral. Press W to sample a new one. Creative CAT stays independent."}};
        }
    }
    const QMap<QString,QString> names={{"family","Scene light"},{"recovery","Recovery"}};
    const auto s=catalog.sliders.value(key);
    const auto title=content["title"].toString(names.value(key,s.name));
    QString html=content["text"].toString();
    auto add=[&](QString text){if(!text.isEmpty())html+="<p>"+text+"</p>";};
    add(content["detail"].toString());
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
