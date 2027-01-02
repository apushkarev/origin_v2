#include "window.h"
#include "edits.h"
#include "exportdialog.h"
#include "hdr_kernel.h"
#include <QtTest>

using namespace origin;

static bool stagePhoto(const QString &source,const QString &destination) {
#ifdef Q_OS_WIN
    // QFile::link creates a shell shortcut on Windows. LibRaw needs image bytes.
    return QFile::copy(source,destination);
#else
    return QFile::link(source,destination);
#endif
}

// Small uncompressed RGB LinearRaw input. No image assets or external decoder
// are required to exercise import, export and sidecar behavior in every build.
static bool makeDng(const QString &path,quint16 red=6500,bool rgbPreview=false,
                    int w=160,int h=100,QByteArray brand="Test",QByteArray name="Linear") {
    QFile file(path);
    if(!file.open(QIODevice::WriteOnly))return false;
    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);
    constexpr int tags=20;
    // Pad short names so TIFF stores all three ASCII values out of line.
    auto ascii=[](QByteArray s) {
        s.append(char(0));
        return s.leftJustified(std::max<qsizetype>(6,(s.size()+1)&~qsizetype(1)),char(0));
    };
    const auto manufacturer=ascii(brand),camera=ascii(name),full=ascii(brand+" "+name);
    const quint32 bits=8+2+12*tags+4,make=bits+6,model=make+manufacturer.size(),unique=model+camera.size();
    const quint32 matrix=unique+full.size(),neutral=matrix+72,strip=neutral+24;
    out<<quint16(0x4949)<<quint16(42)<<quint32(8)<<quint16(tags);
    auto tag=[&](quint16 id,quint16 type,quint32 n,quint32 value){out<<id<<type<<n<<value;};
    tag(256,4,1,w);tag(257,4,1,h);tag(258,3,3,bits);
    tag(259,3,1,1);tag(262,3,1,34892);tag(271,2,manufacturer.size(),make);tag(272,2,camera.size(),model);
    tag(273,4,1,strip);tag(274,3,1,1);tag(277,3,1,3);tag(278,4,1,h);
    tag(279,4,1,w*h*6);tag(284,3,1,1);tag(50706,1,4,0x401);tag(50707,1,4,0x101);
    tag(50708,2,full.size(),unique);tag(50717,4,1,65535);tag(50721,10,9,matrix);
    tag(50728,5,3,neutral);tag(50778,3,1,21);
    out<<quint32(0)<<quint16(16)<<quint16(16)<<quint16(16);
    for(const auto &s:{manufacturer,camera,full})out.writeRawData(s.constData(),s.size());
    for(int i=0;i<9;++i)out<<qint32(i%4==0)<<qint32(1);
    if(brand=="Test")for(int i=0;i<3;++i)out<<quint32(1)<<quint32(1);
    else out<<quint32(1)<<quint32(2)<<quint32(1)<<quint32(1)<<quint32(2)<<quint32(3);
    if(file.pos()!=strip)return false;
    for(int i=0;i<w*h;++i)out<<red<<quint16(5500)<<quint16(5000);
    if(rgbPreview) {
        // Append a reduced RGB IFD, as used for the M9's packed bitmap.
        const quint32 thumb=strip+w*h*6,entries=11,tw=64,th=40;
        const quint32 depth=thumb+2+entries*12+4,pixels=depth+6;
        if(!file.seek(bits-4))return false;
        out<<thumb;
        if(!file.seek(thumb))return false;
        out<<quint16(entries);
        tag(254,4,1,1);tag(256,4,1,tw);tag(257,4,1,th);tag(258,3,3,depth);
        tag(259,3,1,1);tag(262,3,1,2);tag(273,4,1,pixels);tag(277,3,1,3);
        tag(278,4,1,th);tag(279,4,1,tw*th*3);tag(284,3,1,1);
        out<<quint32(0)<<quint16(8)<<quint16(8)<<quint16(8);
        for(int i=0;i<tw*th;++i)out<<quint8(203)<<quint8(71)<<quint8(35);
    }
    return out.status()==QDataStream::Ok;
}

class BatchDialogs : public QObject {
public:
    int shown=0,maximum=0;
    bool eventFilter(QObject *obj,QEvent *event) override {
        if(event->type()==QEvent::Show)
            if(auto *dialog=qobject_cast<QProgressDialog *>(obj)) {
                ++shown;maximum=dialog->maximum();
            }
        return false;
    }
};

class WindowTest : public QObject {
    Q_OBJECT
    template<class T> T *item(QString name) {
        auto *o=w->findChild<T *>(name);
        if(!o)qFatal("Missing widget %s",qPrintable(name));
        return o;
    }
    QPushButton *btn(QString id) {return item<QPushButton>(id);}
    QDoubleSpinBox *num(QString id){return item<QDoubleSpinBox>("num-"+id);}
    QTemporaryDir scratch;
    std::unique_ptr<Window> w;
    // Locate a source landmark in the full, corrected guide editor. The
    // input coordinates stay in the original upright image across edits.
    static QPoint landmark(ImageView *view,const Geometry &edit,QSize source,QPointF at) {
        auto map=edit.map(source);
        map.frame=QRect({},source);
        auto p=map.toSource().inverted().map(QPointF(at.x()*source.width(),at.y()*source.height()));
        auto r=view->bounds();
        return (r.topLeft()+QPointF(std::clamp(p.x()/source.width(),0.,1.)*r.width(),
                                    std::clamp(p.y()/source.height(),0.,1.)*r.height())).toPoint();
    }
    void snapshot(QString name) {
        auto dir=qEnvironmentVariable("ORIGIN_TEST_SHOTS");
        if(!dir.isEmpty())QVERIFY(w->grab().save(dir+"/"+name+".png"));
    }
private slots:
    void initTestCase() {
        QVERIFY(scratch.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,scratch.path());
        QCoreApplication::setOrganizationName("OriginTests");
        styleApp(*qApp);
        w=std::make_unique<Window>(true);w->resize(1440,950);w->show();
        QTRY_VERIFY(w->ready());
    }

    void updateMenu() {
        auto *menu=item<QMenu>("updatesMenu");
        QVERIFY(item<QAction>("githubReleases"));
        QVERIFY(!menu->findChild<QAction *>("checkUpdates"));
        struct State { bool automatic=false; int checks=0; };
        auto state=std::make_shared<State>();
        w->enableUpdates({[state]{++state->checks;},[state]{return state->automatic;},
                          [state](bool on){state->automatic=on;}});
        btn("originMenu")->click();
        QTRY_VERIFY(menu->isVisible());
        auto *daily=item<QAction>("dailyUpdates");
        QVERIFY(!daily->isChecked());
        if(auto dir=qEnvironmentVariable("ORIGIN_TEST_SHOTS");!dir.isEmpty()) {
            QVERIFY(menu->grab().save(dir+"/update-menu.png"));
            QVERIFY(w->grab(QRect(0,0,480,60)).save(dir+"/update-header.png"));
        }
        menu->close();
        daily->trigger();
        QVERIFY(state->automatic);
        state->automatic=false; // Changed in the OS updater dialog.
        btn("originMenu")->click();
        QTRY_VERIFY(!daily->isChecked());
        menu->close();
        item<QAction>("checkUpdates")->trigger();
        QCOMPARE(state->checks,1);
        QDialog dialog(w.get());
        dialog.setModal(true);
        dialog.show();
        QVERIFY(!w->prepareForUpdate());
        dialog.close();
        QVERIFY(w->prepareForUpdate());
    }

    void loadingContrast() {
        QProgressDialog dialog("Loading photos",QString(),0,100,w.get());
        auto *bar=dialog.findChild<QProgressBar *>();
        QVERIFY(bar);
        bar->ensurePolished();
        const auto p=bar->palette();
        QVERIFY(p.color(QPalette::Highlight).lightness()>p.color(QPalette::HighlightedText).lightness());
        QVERIFY(p.color(QPalette::Base).lightness()<p.color(QPalette::Text).lightness());
        if(auto dir=qEnvironmentVariable("ORIGIN_TEST_SHOTS");!dir.isEmpty()) {
            bar->setFixedSize(280,24);
            for(int value:{20,50,80}) {
                bar->setValue(value);
                QVERIFY(bar->grab().save(dir+QString("/loading%1.png").arg(value)));
            }
        }
    }

    void stops() {
        Catalog data;
        auto e=data.defaults;
        QImage src(20,20,QImage::Format_ARGB32);src.fill(qRgb(64,64,64));
        auto code=[&]{return qRed(render(src,data,e,0).pixels.pixel(0,0));};
        QCOMPARE(code(),64);
        src.fill(qRgb(10,10,10));
        e.values["blacks"]=50;QVERIFY(code()<10);
        e.values["blacks"]=-50;QVERIFY(code()>10);
        src.fill(qRgb(64,64,64));
        e.values["blacks"]=0;
        e.values["place"]=1;
        QVERIFY(std::abs(code()-90)<=1);
        e.values["ev"]=1;
        QVERIFY(std::abs(code()-125)<=1);
        e.values["ev"]=-1;QCOMPARE(code(),64);
        src.fill(qRgb(165,165,165));
        e.recovery="Guided";e.values["ev"]=0;
        int early=code();e.values["ev"]=1;e.values["place"]=0;
        QVERIFY(early<code());
        QCOMPARE(render(src,data,e,0,true).pixels.pixel(0,0),src.pixel(0,0));
        QCOMPARE(data.lights.size(),56);
        QCOMPARE(data.groups["Fluorescent"].size(),27);
        QCOMPARE(data.groups["Measured daylight"].last(),QString("Blue-sky-D12000"));
        e.lamp="P5500";e.values["cct"]=5570;
        QCOMPARE(data.light(e).cct,5570);
        QCOMPARE(data.light(e).spectrum.size(),81);
        for(const auto &lamp:data.lights)QCOMPARE(lamp.spectrum.size(),81);
    }

    void legacyToneControls() {
        Catalog c;
        Inspector panel(c);
        auto e=c.defaults;
        e.toneFilter=ToneFilter::Legacy;
        e.values["shadowAmount"]=.248;
        connect(&panel,&Inspector::edited,&panel,[&](const Edit &next){e=next;panel.setEdit(e);});
        panel.setEdit(e);
        QVERIFY(!panel.findChild<Segments *>("toneFilter"));
        auto *label=panel.findChild<QPushButton *>("legacyTone");
        auto *radius=panel.findChild<QDoubleSpinBox *>("num-shadowRadius");
        QVERIFY(!label->isHidden() && !radius->isEnabled());
        label->click();
        QCOMPARE(e.toneFilter,ToneFilter::Guarded);
        QCOMPARE(e.values["shadowAmount"],.248);
        QVERIFY(label->isHidden() && radius->isEnabled());
    }

    void waveformWindow() {
        QVERIFY(btn("scope1")->isChecked());
        QVERIFY(btn("expandWaveform")->isVisible());
        snapshot("defaultScope");
        auto *expand=btn("expandWaveform");
        auto *plot=item<QLabel>("plot");
        QTest::mouseClick(expand,Qt::LeftButton);
        auto *large=item<QLabel>("waveformWindow");
        QTRY_VERIFY(large->isVisible() && !large->pixmap().isNull());
        QVERIFY(large->isWindow() && !large->isFullScreen() && !large->isMaximized());
        const auto available=large->screen()->availableGeometry();
        QVERIFY(large->width()<available.width() && large->height()<available.height());
        qInfo()<<"Waveform window"<<large->geometry()<<"available"<<available;
        auto dir=qEnvironmentVariable("ORIGIN_TEST_SHOTS");
        if(!dir.isEmpty())QVERIFY(large->grab().save(dir+"/waveWindow.png"));
        const auto initial=large->size();
        QTest::mouseDClick(plot,Qt::LeftButton);
        QCOMPARE(w->findChildren<QLabel *>("waveformWindow").size(),1);
        QCOMPARE(large->size(),initial);
        QTest::keyClick(large,Qt::Key_Escape);
        QTRY_VERIFY(!w->findChild<QLabel *>("waveformWindow"));
        QTest::mouseDClick(plot,Qt::LeftButton);
        large=item<QLabel>("waveformWindow");
        QVERIFY(large->isVisible() && !large->isFullScreen() && !large->isMaximized());
        large->close();
        btn("scope0")->click();
    }

    void layoutAndHelp() {
        // A focused run can follow a film test that closed its temporary photo.
        if(!w) {
            w=std::make_unique<Window>(true);
            w->resize(1440,950);w->show();
            QTRY_VERIFY(w->ready());
        }
        btn("scope0")->click();
        auto *scope=item<Scopes>("scopes");
        QCOMPARE(scope->height(),qRound(.85*scope->width()));
        QCOMPARE(scope->width(),item<QLabel>("plot")->width());
        QVERIFY(btn("conversion")->isChecked() && btn("adaptation")->isChecked());
        QVERIFY(btn("tone")->isChecked() && !btn("curves")->isChecked());
        QVERIFY(btn("saturation")->isChecked() && !btn("equalizer")->isChecked());
        QCOMPARE(btn("help-family")->text(),"Scene light");
        QVERIFY(!w->findChild<QWidget *>("freeze"));
        auto *resetAll=btn("revert");
        QCOMPARE(resetAll->text(),"Reset all adjustments");
        QVERIFY(!resetAll->isCheckable() && !resetAll->icon().isNull());
        QVERIFY(!item<QFrame>("tabs")->isAncestorOf(resetAll));
        QVERIFY(item<QScrollArea>("controls")->isAncestorOf(resetAll));
        // Film setting labels follow the master bypass, just like their sliders.
        QVERIFY(!btn("help-densityOffset")->isEnabled());
        btn("filmTab")->click();btn("filmOn")->click();
        QTRY_VERIFY(w->ready());
        for(const auto &key:Catalog().help.keys()+QStringList{"spectrum"}) {
            auto *label=btn(key=="spectrum"?key:"help-"+key);
            QVERIFY2(label->isEnabled(),qPrintable(key));
            label->click();
            auto *popup=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY2(popup,qPrintable(key));
            QCOMPARE(popup->layout()->contentsMargins().top(),popup->layout()->contentsMargins().right());
            if(key=="place") QVERIFY(popup->findChild<QLabel *>("paragraph")->text().contains("stays visible"));
            if(key=="densityOffset")QVERIFY(popup->findChild<QLabel *>("paragraph")->text().contains("after the color LUT"));
            popup->reject();
        }
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QVERIFY(!btn("filmOn")->isChecked());
        QVERIFY(!w->findChild<QPushButton *>("info"));
        QVERIFY(!w->findChild<QWidget *>("geometryTab"));
        QVERIFY(!w->findChild<QWidget *>("geometryPage"));
        QVERIFY(!w->findChild<QComboBox *>("framing"));
        for(auto *b:{btn("crop"),btn("perspective")}) {
            QVERIFY(!b->icon().isNull() && b->isCheckable());
            QCOMPARE(b->parentWidget(),btn("hand")->parentWidget());
            QVERIFY(b->x()>btn("plus")->x());
        }
        QTest::mouseClick(btn("filename"),Qt::LeftButton);
        auto *popup=item<QDialog>("photoInfo");
        QVERIFY(popup->isVisible() && !popup->isModal());
        QVERIFY(item<QLabel>("photoMetadata")->text().contains("Bundled examples"));
        QVERIFY(!item<QLabel>("pixel")->isVisible());
        QVERIFY(btn("filmTab")->isChecked());
        QTest::keyClick(popup,Qt::Key_Escape);
        QVERIFY(!popup->isVisible());
        btn("adjust")->click();
        w->resize(1000,700);
        QTest::qWait(40);
        QCOMPARE(scope->height(),qRound(.85*scope->width()));
        QVERIFY(btn("spectrum")->isVisible());
        snapshot("compact");
        int previousRight=-1;
        for(auto *tab:{btn("adjust"),btn("filmTab"),btn("publishTab")}) {
            QVERIFY(tab->x()>previousRight);
            previousRight=tab->geometry().right();
            QVERIFY(tab->parentWidget()->rect().contains(tab->geometry()));
            QVERIFY(tab->width()>=tab->sizeHint().width());
        }
        auto *wb=item<Segments>("wbMode");
        QCOMPARE(wb->index(),0);
        QCOMPARE(wb->option(0)->text(),"As shot");
        QCOMPARE(wb->option(1)->text(),"Follow source");
        QCOMPARE(wb->option(2),btn("sampler"));
        QVERIFY(!btn("sampler")->icon().isNull());
        for(int i=0;i<3;++i) {
            auto *b=wb->option(i);
            QVERIFY(b->isVisible() && b->isEnabled());
            QVERIFY(b->width()>=b->fontMetrics().horizontalAdvance(b->text())+8);
        }
        item<QScrollArea>("controls")->ensureWidgetVisible(wb);
        snapshot("wbCompact");
        wb->option(1)->click();QCOMPARE(wb->index(),1);
        wb->option(2)->click();QVERIFY(!btn("hand")->isChecked());
        QCOMPARE(btn("sampler")->text(),"Picking…");
        QTest::keyClick(w.get(),Qt::Key_Escape);
        QCOMPARE(wb->index(),1);QVERIFY(btn("hand")->isChecked());
        wb->option(2)->click();
        wb->option(0)->click();QVERIFY(btn("hand")->isChecked());
        QCOMPARE(wb->index(),0);
        btn("undo")->click();QCOMPARE(wb->index(),1);
        btn("undo")->click();QCOMPARE(wb->index(),0);
        item<QScrollArea>("controls")->verticalScrollBar()->setValue(0);
        QTRY_VERIFY(w->ready());
        auto *heading=btn("localTone");
        QVERIFY(!heading->icon().isNull());
        const auto sectionWidth=heading->sizeHint().width();
        heading->click();
        QVERIFY(!heading->isChecked());
        QCOMPARE(heading->sizeHint().width(),sectionWidth);
        heading->click();
        QVERIFY(heading->isChecked());
        auto *expand=btn("expandWaveform");
        auto *vectorFilter=btn("vectorLowPass");
        QVERIFY(!expand->isVisible() && !vectorFilter->isVisible());
        btn("scope1")->click();
        QVERIFY(expand->isVisible() && !expand->icon().isNull());
        QVERIFY(!vectorFilter->isVisible());
        auto labelsFit=[&](QComboBox *box) {
            QStyleOptionComboBox option;
            option.initFrom(box);
            const auto area=box->style()->subControlRect(QStyle::CC_ComboBox,&option,QStyle::SC_ComboBoxEditField,box);
            for(int i=0;i<box->count();++i)
                QVERIFY2(area.width()>=box->fontMetrics().horizontalAdvance(box->itemText(i)),qPrintable(box->itemText(i)));
        };
        auto *mode=item<QComboBox>("waveformMode");
        mode->setCurrentIndex(2);mode->activated(2);
        QTest::qWait(30);
        snapshot("waveCompact");
        labelsFit(mode);
        mode->setCurrentIndex(0);mode->activated(0);
        btn("scopeDomain0")->click();
        QCOMPARE(item<Segments>("scopeDomain")->index(),0);
        QCOMPARE(item<Segments>("curveDomain")->index(),0);
        btn("curveDomain1")->click();
        QCOMPARE(item<Segments>("scopeDomain")->index(),0);
        btn("scope2")->click();QVERIFY(btn("skin")->isVisible());
        QVERIFY(!expand->isVisible() && !btn("lowPass")->isVisible());
        auto *monitor=btn("skinMonitor");
        QVERIFY(monitor->isVisible() && !monitor->isChecked());
        QVERIFY(monitor->width()>=monitor->fontMetrics().horizontalAdvance(monitor->text())+6);
        QVERIFY(btn("scopeDomain1")->mapTo(scope,QPoint(0,0)).x()+btn("scopeDomain1")->width()<=scope->width());
        QVERIFY(vectorFilter->isVisible() && vectorFilter->isChecked());
        const auto *plot=item<QLabel>("plot");
        auto filtered=plot->pixmap().toImage();
        snapshot("vectorsCompact");
        auto *scroll=item<QScrollArea>("controls");
        QVERIFY(scroll->widget()->width()<=scroll->viewport()->width());
        auto *display=btn("scopeDomain1");
        QVERIFY(display->width()>=display->fontMetrics().horizontalAdvance(display->text())+8);
        labelsFit(item<QComboBox>("vectorGain"));
        vectorFilter->click();
        QVERIFY(plot->pixmap().toImage()!=filtered);
        QVERIFY(btn("lowPass")->isChecked());
        btn("scope1")->click();btn("scope2")->click();
        QVERIFY(!vectorFilter->isChecked());
        vectorFilter->click();
        QCOMPARE(plot->pixmap().toImage(),filtered);
        btn("skin")->click();QVERIFY(!btn("skin")->isChecked());
        btn("skin")->click();
        item<QScrollArea>("controls")->verticalScrollBar()->setValue(0);
        w->resize(1440,950);
        btn("scopeDomain1")->click();btn("curveDomain0")->click();
    }

    void gradingSwitches() {
        auto *inspector=w->findChild<Inspector *>();
        auto *scroll=item<QScrollArea>("controls")->verticalScrollBar();
        QVERIFY(!w->findChild<QPushButton *>("conversionOn"));
        QVERIFY(btn("autoCurve")->isChecked() && !btn("curves")->isChecked());
        QVERIFY(btn("curves")->mapTo(inspector,QPoint()).y()<btn("autoCurve")->mapTo(inspector,QPoint()).y());
        for(const auto &id:gradingSections) {
            auto *toggle=btn(id+"On");
            const auto panel=id=="cat"?QString("adaptation"):id;
            auto *body=item<QWidget>(panel+"Body");
            QVERIFY(toggle->isChecked() && body->isEnabled());
            const bool open=btn(panel)->isChecked();
            toggle->click();
            QVERIFY(!toggle->isChecked() && !body->isEnabled());
            QCOMPARE(btn(panel)->isChecked(),open);
            btn("undo")->click();QVERIFY(body->isEnabled());
            btn("redo")->click();QVERIFY(!body->isEnabled());
            toggle->click();QVERIFY(body->isEnabled());
        }
        btn("curves")->click();
        btn("autoDarkLight")->click();
        QTRY_VERIFY(w->ready());
        const auto graded=inspector->displayedFrame().pixels;
        btn("autoCurveOn")->click();QTRY_VERIFY(w->ready());
        QVERIFY(!btn("autoDarkLight")->isEnabled() && btn("autoDarkLight")->isChecked());
        QVERIFY(item<CurveEditor>("curve")->isEnabled());
        QVERIFY(inspector->displayedFrame().pixels!=graded);
        scroll->setValue(scroll->maximum());
        snapshot("gradingSections");
        btn("autoCurveOn")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(inspector->displayedFrame().pixels,graded);
        btn("curvesOn")->click();
        QVERIFY(btn("autoDarkLight")->isEnabled() && !item<CurveEditor>("curve")->isEnabled());
        btn("curvesOn")->click();btn("curves")->click();
        btn("reset-autoCurve")->click();QVERIFY(!btn("autoDarkLight")->isChecked());
        scroll->setValue(0);QTRY_VERIFY(w->ready());
    }

    void adjustments() {
        auto *family=item<QComboBox>("family");
        auto *grid=item<LightGrid>("swatches");
        auto activate=[&](QString text){family->textActivated(text);QVERIFY(family->currentText()==text);};
        activate("Fluorescent");
        QTRY_VERIFY(w->ready());
        QVERIFY(grid->height()>150);snapshot("fluorescent");
        QTest::mouseClick(grid,Qt::LeftButton,{},QPoint(14,16));
        QVERIFY(grid->accessibleName().contains("FL1"));
        activate("Planckian");
        num("cct")->setValue(5780);
        QVERIFY(btn("spectrum")->text().contains("5780"));
        btn("lock")->click();QVERIFY(!family->isEnabled()&&!num("cct")->isEnabled());
        btn("lock")->click();btn("catOn")->click();QVERIFY(!num("temp")->isEnabled());
        btn("reset-adaptation")->click();QVERIFY(num("temp")->isEnabled());
        btn("reset-conversion")->click();
        QCOMPARE(family->currentText(),"Measured daylight");
        auto *bar=item<QScrollArea>("controls")->verticalScrollBar();
        btn("curves")->click();
        QTest::qWait(30);
        bar->setValue(bar->maximum());
        auto *curve=item<CurveEditor>("curve");
        QVERIFY(curve->isVisible());
        QTest::mouseClick(curve,Qt::LeftButton,{},QPoint(100,70));
        QVERIFY(!w->findChild<QPushButton *>("deletePoint"));
        QTRY_VERIFY(w->ready());snapshot("curves");
        QSignalSpy points(curve,&CurveEditor::edited);
        QTest::mouseClick(curve,Qt::RightButton,{},QPoint(11,curve->height()-11));
        QTest::mouseClick(curve,Qt::RightButton,{},QPoint(180,180));
        QCOMPARE(points.size(),0);
        QTest::mouseClick(curve,Qt::RightButton,{},QPoint(100,70));
        QCOMPARE(points.size(),1);
        QCOMPARE(points.at(0).first().value<Curve>().size(),2);
        btn("curves")->click();bar->setValue(0);
        btn("scope0")->click();btn("revert")->click();
        QCOMPARE(num("ev")->value(),0.);
    }

    void curveEdges() {
        btn("curves")->click();QTest::qWait(25);
        auto *bar=item<QScrollArea>("controls")->verticalScrollBar();
        bar->setValue(bar->maximum());
        auto *curve=item<CurveEditor>("curve");
        QSignalSpy points(curve,&CurveEditor::edited);
        auto drag=[&](QPoint from,QPoint to){
            QTest::mousePress(curve,Qt::LeftButton,{},from);
            QTest::mouseMove(curve,to,10);
            QTest::mouseRelease(curve,Qt::LeftButton,{},to);
        };
        const int r=curve->width()-11,b=curve->height()-11;
        drag({11,b},{54,b-1});
        drag({r-2,11},{r-38,12});
        QVERIFY(points.size()>=2);
        auto ends=points.last().first().value<Curve>();
        QCOMPARE(ends.size(),2);
        QVERIFY(ends.front().x()>.1 && ends.front().y()==0);
        QVERIFY(ends.back().x()<.9 && ends.back().y()==1);
        QTRY_VERIFY(w->ready());snapshot("movedEndpoints");
        drag({54,b},{11,b-32});
        drag({r-38,11},{r,45});
        ends=points.last().first().value<Curve>();
        QVERIFY(ends.front().x()==0 && ends.front().y()>.1);
        QVERIFY(ends.back().x()==1 && ends.back().y()<.9);
        btn("reset-curves")->click();btn("curves")->click();bar->setValue(0);
    }

    void historyAndCompare() {
        num("place")->setValue(1);
        num("ev")->setValue(.5);
        btn("undo")->click();QCOMPARE(num("ev")->value(),0.);
        btn("redo")->click();QCOMPARE(num("ev")->value(),.5);
        btn("next")->click();QCOMPARE(num("place")->value(),0.);
        btn("prev")->click();QCOMPARE(num("place")->value(),1.);
        QTRY_VERIFY(w->ready());
        auto *view=item<ImageView>("viewer");
        const auto before=view->grab().toImage();
        auto *compare=btn("compare");
        QTest::mousePress(compare,Qt::LeftButton);
        QCOMPARE(compare->text(),"Original");
        QVERIFY(view->grab().toImage()!=before);
        QTest::mouseRelease(compare,Qt::LeftButton);
        QCOMPARE(compare->text(),"Compare");
        QCOMPARE(view->grab().toImage(),before);
        QTest::mousePress(compare,Qt::LeftButton);
        QTest::mouseMove(compare,QPoint(-25,-8));
        QCOMPARE(compare->text(),"Original");
        QTest::mouseRelease(compare,Qt::LeftButton,{},QPoint(-25,-8));
        QCOMPARE(compare->text(),"Compare");
        QTest::keyPress(w.get(),Qt::Key_Y);QCOMPARE(compare->text(),"Original");
        QTest::keyRelease(w.get(),Qt::Key_Y);QCOMPARE(compare->text(),"Compare");
        QTest::keyPress(w.get(),Qt::Key_Y);
        QEvent lost(QEvent::WindowDeactivate);
        QApplication::sendEvent(w.get(),&lost);QCOMPARE(compare->text(),"Compare");
        btn("plus")->click();QVERIFY(!view->fit());
        btn("fit")->click();QVERIFY(view->fit());
        QTest::keyClick(w.get(),Qt::Key_1,Qt::ControlModifier);QCOMPARE(view->pixelScale(),1.);
        QTest::keyClick(w.get(),Qt::Key_2,Qt::ControlModifier);QCOMPARE(view->pixelScale(),.5);
        QTest::keyClick(w.get(),Qt::Key_0,Qt::ControlModifier);QVERIFY(view->fit());
        btn("film")->click();QVERIFY(!btn("thumb0")->isVisible());
        btn("film")->click();QVERIFY(btn("thumb0")->isVisible());
    }

    void photoInfoWindow() {
        QTemporaryDir dir;
        const QString first=dir.filePath("First.dng");
        const QString name="A very long name with & and spaces in the middle of the filename.dng";
        QVERIFY(makeDng(first));
        QVERIFY(makeDng(dir.filePath(name)));
        w=std::make_unique<Window>();
        w->resize(960,680);w->show();
        w->openFiles({first,dir.filePath(name)});
        QTRY_VERIFY(w->ready());
        btn("filmTab")->click();
        auto *filename=btn("filename");
        QCOMPARE(filename->text(),"First.dng");
        QTest::mouseClick(filename,Qt::LeftButton);
        auto *info=item<QDialog>("photoInfo");
        auto *metadata=item<QLabel>("photoMetadata"),*pixel=item<QLabel>("pixel");
        QVERIFY(info->isVisible() && info->isWindow() && !info->isModal());
        QVERIFY(metadata->text().contains("First.dng") && pixel->isVisible());
        QVERIFY(btn("filmTab")->isChecked());
        QTest::mouseClick(filename,Qt::LeftButton);
        QCOMPARE(w->findChildren<QDialog *>("photoInfo").size(),1);
        item<ImageView>("viewer")->hovered({35,12});
        QVERIFY(pixel->text().contains("Camera RGB · 35, 12"));
        btn("next")->click();
        QTRY_VERIFY(w->ready());
        QVERIFY(info->isVisible() && btn("filmTab")->isChecked());
        QVERIFY(filename->accessibleName().contains(name));
        QVERIFY(metadata->text().contains(name.toHtmlEscaped()));
        QVERIFY(!pixel->text().contains("35, 12"));
        QVERIFY(!btn("undo")->isEnabled());
        btn("adjust")->click();
        num("ev")->setValue(.5);
        QTRY_VERIFY(w->ready());
        QVERIFY(metadata->text().contains("Scene Exposure &nbsp;0.50 EV"));
        info->close();
        item<ImageView>("viewer")->hovered({89,17});
        QVERIFY(!pixel->text().contains("89, 17"));
        QTest::keyClick(filename,Qt::Key_Space);
        QVERIFY(info->isVisible() && metadata->text().contains(name.toHtmlEscaped()));
        info->close();
        w.reset();
    }

    void cameraIdentification() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto file=dir.filePath("camera.dng");
        auto check=[&](QByteArray make,QByteArray model,QString expected) {
            QVERIFY(makeDng(file,6500,false,160,100,make,model));
            auto raw=RawPhoto::open(file);
            QVERIFY(raw->linear);
            QCOMPARE(raw->matrixOnly(),expected.isEmpty());
            if(!expected.isEmpty())QCOMPARE(raw->profile->camera,expected);
        };
        for(const auto &name:Profile::installedNames(dataRoot())) {
            auto split=name.indexOf(' ',name.startsWith("Arashi Vision ")?7:0);
            QVERIFY(split>0);
            check(name.left(split).toLatin1(),name.mid(split+1).toLatin1(),name);
        }
        check("Canon","Canon EOS 400D","Canon Digital Rebel XTi");
        check("Canon","Canon EOS DIGITAL REBEL XTi","Canon Digital Rebel XTi");
        check("Canon","EOS Rebel SL3","Canon EOS 200D II");
        check("Canon","Canon EOS 250D","Canon EOS 200D II");
        check("Canon","Canon EOS R5m2","Canon EOS R5 Mark II");
        check("NIKON CORPORATION","NIKON D850","Nikon D850");
        check("NIKON CORPORATION","NIKON Z 6","Nikon Z6");
        check("NIKON CORPORATION","NIKON Z 6_2","Nikon Z6 II");
        check("NIKON CORPORATION","NIKON Z5_2","Nikon Z5 II");
        check("Nikon","Z 6 2","Nikon Z6 II");
        check("Nikon","Z 5 2","Nikon Z5 II");
        check("Nikon","Z 6II","Nikon Z6 II");
        check("Nikon","Z 5II","Nikon Z5 II");
        check("NIKON CORPORATION","NIKON Z 6_3",{});
        check("NIKON CORPORATION","NIKON Z62",{});
        check("NIKON CORPORATION","NIKON Z 5",{});
        check("SONY","SONY ILCE-6300","Sony ILCE-6300");
        check("DJI","L1D-20c","Hasselblad L1D-20c");
        check("FUJIFILM","GFX100","Fujifilm GFX 100");
        check("Insta360","X5","Arashi Vision Insta360 X5");
        check("FUJIFILM","GFX100 II",{});
        check("Canon","EOS 5DS R",{});
        check("NIKON CORPORATION","NIKON D800",{});
    }

    void localFileAndExport() {
        QTemporaryDir dir;
        auto source=dir.filePath("Фото 東京.DnG"), png=dir.filePath("out.png"),json=dir.filePath("out.json");
        QVERIFY(makeDng(source));
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        QImage still(40,40,QImage::Format_RGB32);still.fill(Qt::gray);
        QVERIFY(still.save(png));
        auto jpg=dir.filePath("Фото 東京.JPG");
        QVERIFY(still.save(jpg));
        for(const auto &suffix:{"jpg","JPEG","png","tif","TIFF","heic","webp","json"})
            QVERIFY(!RawPhoto::accepts("photo."+QString(suffix)));
        for(const auto &suffix:{"ARW","cr2","CR3","Cr3","ORF","OrF","nef","NEF","dng","DNG","raf","Rw2"})
            QVERIFY(RawPhoto::accepts("photo."+QString(suffix)));
        w->openFiles({png,jpg});
        QVERIFY(w->empty());
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(png)});
#if QT_VERSION >= QT_VERSION_CHECK(6,12,0)
        const QPointF dropPoint(1,1);
#else
        const QPoint dropPoint(1,1);
#endif
        QDragEnterEvent drag(dropPoint,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(w.get(),&drag);QVERIFY(!drag.isAccepted());
        w->openFiles({jpg,source,png});QTRY_VERIFY(w->ready());
        QCOMPARE(btn("filename")->text(),QFileInfo(source).fileName());
        QCOMPARE(item<QLabel>("count")->text(),"01 / 1");
        QCOMPARE(item<QComboBox>("family")->currentText(),"Embedded DNG");
        QVERIFY(!item<QComboBox>("family")->isEnabled());
        auto *wb=item<Segments>("wbMode");
        QCOMPARE(wb->index(),0);
        QVERIFY(!wb->option(1)->isEnabled());
        QVERIFY(wb->option(2)->isEnabled());
        num("temp")->setValue(4100);btn("catOn")->click();
        auto *view=item<ImageView>("viewer");btn("sampler")->click();
        QTest::mouseClick(view,Qt::LeftButton,{},view->rect().center());
        QCOMPARE(item<Segments>("wbMode")->index(),2);
        QVERIFY(!btn("catOn")->isChecked());QCOMPARE(num("temp")->value(),4100.);
        QCOMPARE(num("tint")->value(),0.);
        btn("revert")->click();btn("grid")->click();btn("clip")->click();
        item<QComboBox>("output")->setCurrentIndex(1);
        num("place")->setValue(1);
        num("ev")->setValue(1);
        QTRY_VERIFY(w->ready());
        QString error;
        QVERIFY(!w->save(source,false,&error));
        QVERIFY2(w->save(png,false,&error),qPrintable(error));
        QImage image(png);
        QCOMPARE(image.size(),QSize(160,100));
        QVERIFY(image.pixelColor(20,12).red()>0);
        QCOMPARE(image.colorSpace(),targetSpace(1));
        QVERIFY(w->save(json,true,&error));
        QFile f(json);QVERIFY(f.open(QIODevice::ReadOnly));
        auto obj=QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(obj["profileEvMode"].toString(),"visible-pre-profile");
        QCOMPARE(obj["settings"].toObject()["place"].toDouble(),1.);
        QCOMPARE(obj["settings"].toObject()["ev"].toDouble(),1.);
        QVERIFY(!QFile::exists(png+".edits.json"));
        QTRY_VERIFY(QFileInfo::exists(source+".origin.json"));
        auto record=readSidecar(source);
        QCOMPARE(record["settings"].toObject(),obj["settings"].toObject());
        w->openFiles({png});QTRY_VERIFY(w->ready());
        QCOMPARE(num("ev")->value(),1.);
        QCOMPARE(item<QLabel>("count")->text(),"01 / 1");
        auto second=dir.filePath("second.dng");
        QVERIFY(makeDng(second));
        QFileOpenEvent finder(second);
        QApplication::sendEvent(qApp,&finder);
        QTRY_COMPARE(btn("filename")->text(),"second.dng");
        QCOMPARE(num("ev")->value(),0.);
        QVERIFY(!QFileInfo::exists(png+".origin.json"));
    }

    void folderAndEdits() {
        QTemporaryDir dir;
        QImage img(160,100,QImage::Format_RGB32);
        img.fill(qRgb(130,110,100));
        for(int i=0;i<4;++i)QVERIFY(makeDng(dir.filePath(QString::number(i)+".dng")));
        QVERIFY(img.save(dir.filePath("0.JPG")));
        QVERIFY(img.save(dir.filePath("export.png")));
        QVERIFY(QDir(dir.path()).mkdir("sub"));
        QVERIFY(makeDng(dir.filePath("sub/out.dng")));
        w->openFolder(dir.path());QTRY_VERIFY(w->ready());
        QCOMPARE(item<QLabel>("count")->text(),"01 / 4");
        QVERIFY(!w->findChild<QPushButton *>("thumb4"));
        btn("sampler")->click();
        auto *v=item<ImageView>("viewer");
        QTest::mouseClick(v,Qt::LeftButton,{},v->rect().center());
        QCOMPARE(num("temp")->value(),6000.);
        QCOMPARE(item<Segments>("wbMode")->index(),2);
        num("ev")->setValue(1.25);
        btn("equalizer")->click();
        num("eq005")->setValue(17);
        num("eq016")->setValue(-27);
        num("eq03")->setValue(23);num("eq055")->setValue(-15);
        num("rgbContrast")->setValue(19);num("contrast")->setValue(-12);
        num("pivot")->setValue(.21);
        num("shadowAmount")->setValue(.47);num("shadowRadius")->setValue(1.35);
        num("shadowWidth")->setValue(3.2);
        num("highlightAmount")->setValue(-.62);num("highlightRadius")->setValue(.6);
        num("highlightWidth")->setValue(4.8);
        QCOMPARE(num("shadowAmount")->value(),.47);
        QCOMPARE(num("highlightWidth")->value(),4.8);
        btn("undo")->click();QCOMPARE(num("highlightWidth")->value(),4.);
        btn("redo")->click();QCOMPARE(num("highlightWidth")->value(),4.8);
        num("addSat")->setValue(-10);
        num("subSat")->setValue(15);
        btn("reset-saturation")->click();
        QCOMPARE(num("subSat")->value(),0.);
        QCOMPARE(num("eq016")->value(),-27.);
        num("subSat")->setValue(12);num("addSat")->setValue(-5);
        btn("saturationOn")->click();QVERIFY(!num("subSat")->isEnabled());
        auto menu=[&](int n) {
            btn("thumb"+QString::number(n))->customContextMenuRequested({30,12});
            return qobject_cast<QMenu *>(QApplication::activePopupWidget());
        };
        auto *copy=menu(0);QVERIFY(copy);
        QVERIFY(!copy->actions().last()->isEnabled());
        copy->setActiveAction(copy->actions().first());
        if(auto dir=qEnvironmentVariable("ORIGIN_TEST_SHOTS");!dir.isEmpty())
            QVERIFY(copy->grab().save(dir+"/editsMenu.png"));
        copy->actions().first()->trigger();copy->close();
        btn("thumb1")->click();
        QTest::mouseClick(btn("thumb3"),Qt::LeftButton,Qt::ControlModifier);
        QVERIFY(btn("thumb1")->isChecked() && btn("thumb3")->isChecked() && !btn("thumb2")->isChecked());
        auto *paste=menu(3);QVERIFY(paste);
        QVERIFY(paste->actions().last()->text().contains("2 Photos"));
        paste->actions().last()->trigger();paste->close();
        QTRY_COMPARE(num("ev")->value(),1.25);
        QVERIFY(!btn("saturationOn")->isChecked() && !num("subSat")->isEnabled());
        btn("undo")->click();QCOMPARE(num("ev")->value(),0.);
        QVERIFY(btn("saturationOn")->isChecked());
        btn("thumb3")->click();QCOMPARE(num("ev")->value(),1.25);
        QTest::mouseClick(btn("thumb1"),Qt::LeftButton,Qt::ShiftModifier);
        QVERIFY(btn("thumb2")->isChecked() && !btn("thumb0")->isChecked());
        w->openFiles({dir.filePath("sub")});
        QCOMPARE(item<QLabel>("count")->text(),"01 / 1");
        w->openFiles({dir.path()});QTRY_VERIFY(w->ready());
        QCOMPARE(num("ev")->value(),1.25);
        w.reset();
        QVERIFY(!QFileInfo::exists(dir.filePath("2.dng.origin.json")));
        QVERIFY(QFileInfo::exists(dir.filePath("3.dng.origin.json")));
        w=std::make_unique<Window>();w->show();
        QVERIFY(w->empty() && !btn("export")->isEnabled());
        QTest::keyClick(w.get(),Qt::Key_Left);
        w->restoreFolder();QTRY_VERIFY(w->ready());
        QCOMPARE(item<QLabel>("count")->text(),"01 / 4");
        QCOMPARE(num("subSat")->value(),12.);
        QCOMPARE(num("addSat")->value(),-5.);
        QVERIFY(!btn("saturationOn")->isChecked() && !num("addSat")->isEnabled());
        btn("thumb1")->click();QCOMPARE(num("ev")->value(),0.);
        btn("thumb3")->click();QCOMPARE(num("ev")->value(),1.25);
        QVERIFY(!btn("saturationOn")->isChecked());
        QCOMPARE(num("eq005")->value(),17.);
        QCOMPARE(num("eq016")->value(),-27.);QCOMPARE(num("eq03")->value(),23.);
        QCOMPARE(num("eq055")->value(),-15.);
        QCOMPARE(num("rgbContrast")->value(),19.);QCOMPARE(num("contrast")->value(),-12.);
        QCOMPARE(num("pivot")->value(),.21);
        QCOMPARE(num("shadowAmount")->value(),.47);QCOMPARE(num("shadowWidth")->value(),3.2);
        QCOMPARE(num("shadowRadius")->value(),1.35);QCOMPARE(num("highlightAmount")->value(),-.62);
        QCOMPARE(num("highlightWidth")->value(),4.8);QCOMPARE(num("highlightRadius")->value(),.6);
        btn("reset-shadow")->click();
        QCOMPARE(num("shadowAmount")->value(),0.);QCOMPARE(num("shadowWidth")->value(),4.);
        QCOMPARE(num("shadowRadius")->value(),1.);QCOMPARE(num("highlightAmount")->value(),-.62);
        btn("reset-localTone")->click();
        QCOMPARE(num("highlightAmount")->value(),0.);QCOMPARE(num("highlightRadius")->value(),1.);
        QCOMPARE(num("contrast")->value(),-12.);
        btn("reset-equalizer")->click();
        QCOMPARE(num("eq016")->value(),0.);
        QCOMPARE(num("subSat")->value(),12.);
        w.reset();
        QVERIFY(readSidecar(dir.filePath("3.dng"))["settings"].toObject()["eq005"]==0.);
    }

    void mixedImport() {
        QTemporaryDir dir,bad;
        QVERIFY(dir.isValid() && bad.isValid());
        // First, middle and last failures, including a nonempty corrupt RAW.
        for(auto name:{"00.NEF","03.orf","06.cr3"}) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            if(f.fileName().endsWith(".orf"))f.write("broken");
        }
        QVERIFY(QFile::copy(dir.filePath("03.orf"),bad.filePath("broken.orf")));
        QVERIFY(makeDng(dir.filePath("05.dng")));
        QVERIFY(makeDng(dir.filePath("01.DNG")));
        const auto saved=dir.filePath("02.dng");
        QVERIFY(makeDng(saved,4500,true));
        Catalog catalog;
        auto base=catalog.defaults;
        QStringList lights;
        QString matrix;
        const auto preview=RawPhoto::thumbnail(saved,base,lights,matrix);
        QCOMPARE(preview.size(),QSize(64,40));
        QCOMPARE(preview.pixelColor(30,20),QColor(203,71,35));
        QCOMPARE(base,RawPhoto::open(saved)->defaults(catalog));
        base.values["ev"]=.75;
        const auto record=writeSidecar(saved,base,Framing::Camera,{});

        // Close unexpected dialogs so a regression reports a failure instead of hanging.
        QTimer dismiss;
        int warnings=0;
        connect(&dismiss,&QTimer::timeout,&dismiss,[&]{
            if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                ++warnings;box->accept();
            }
        });
        dismiss.start(20);
        w=std::make_unique<Window>();w->show();w->openFolder(dir.path());
        QTRY_VERIFY(w->ready());
        QCOMPARE(warnings,0);
        QCOMPARE(item<QLabel>("count")->text(),"01 / 3");
        QCOMPARE(btn("filename")->text(),"01.DNG");
        QCOMPARE(btn("thumb1")->accessibleName(),"02.dng");
        QCOMPARE(btn("thumb2")->accessibleName(),"05.dng");
        QVERIFY(!w->findChild<QPushButton *>("thumb3"));
        auto *notice=item<QLabel>("notification");
        QCOMPARE(notice->text(),"Opened 3 · Skipped 3");
        for(auto name:{"00.NEF","03.orf","06.cr3"})QVERIFY(notice->toolTip().contains(name));
        btn("thumb1")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(num("ev")->value(),.75);
        w->openFolder(bad.path());
        QCOMPARE(warnings,1);
        QCOMPARE(btn("filename")->text(),"02.dng");
        QCOMPARE(QSettings().value("lastFolder").toString(),dir.path());
        w.reset();

        w=std::make_unique<Window>();w->show();w->restoreFolder();
        QTRY_VERIFY(w->ready());
        QCOMPARE(item<QLabel>("count")->text(),"01 / 3");
        QCOMPARE(warnings,1);
        QVERIFY(item<QLabel>("notification")->text().isEmpty());
        QCOMPARE(readSidecar(saved),record);
        w.reset();
    }

    void editedFilmstrip() {
        QTemporaryDir dir;
        for(int i=0;i<10;++i)
            QVERIFY(makeDng(dir.filePath(QString::number(i)+".dng"),i==9?3300:6500));
        w=std::make_unique<Window>();w->resize(1000,710);w->show();
        w->openFolder(dir.path());QTRY_VERIFY(w->ready());
        QVERIFY(!item<QLabel>("capture")->text().contains("ISO"));
        auto center=[&](int n){
            const auto image=btn("thumb"+QString::number(n))->grab().toImage();
            return image.pixel(image.width()/2,image.height()/2);
        };
        auto matchesViewer=[&](QRgb pixel){
            const auto current=w->findChild<Inspector *>()->displayedFrame().screen.pixel(2,2);
            return std::abs(qRed(pixel)-qRed(current))<=2 && std::abs(qGreen(pixel)-qGreen(current))<=2 &&
                   std::abs(qBlue(pixel)-qBlue(current))<=2;
        };
        const auto first=center(0),untouched=center(2),last=center(9);
        QVERIFY(matchesViewer(first));
        QCOMPARE(item<QComboBox>("recovery")->currentText(),"Guided");
        item<QComboBox>("recovery")->textActivated("Off");
        num("ev")->setValue(1.25);QTRY_VERIFY(w->ready());
        const auto edited=center(0);
        QVERIFY(edited!=first && matchesViewer(edited));
        btn("toneOn")->click();QTRY_VERIFY(w->ready());
        QVERIFY(matchesViewer(first));QCOMPARE(center(0),first);
        QCOMPARE(num("ev")->value(),1.25);
        btn("toneOn")->click();QTRY_VERIFY(w->ready());QCOMPARE(center(0),edited);
        QTest::mousePress(btn("compare"),Qt::LeftButton);
        QCOMPARE(center(0),edited);
        QTest::mouseRelease(btn("compare"),Qt::LeftButton);

        // One visible and one offscreen destination. The latter has different
        // source pixels. Its thumbnail must be ready before we ever select it.
        QTest::keyClick(w.get(),Qt::Key_C,Qt::ControlModifier);
        btn("thumb1")->click();QTRY_VERIFY(w->ready());
        QTest::mouseClick(btn("thumb9"),Qt::LeftButton,Qt::ControlModifier);
        QVERIFY(btn("thumb1")->isChecked() && btn("thumb9")->isChecked());
        QTest::keyClick(w.get(),Qt::Key_V,Qt::ControlModifier);
        QTRY_VERIFY(w->ready());
        QCOMPARE(center(1),edited);
        QTRY_VERIFY(center(9)!=last);
        const auto pasted=center(9);
        QVERIFY(pasted!=edited);
        QCOMPARE(center(2),untouched);
        btn("thumb9")->click();QTRY_VERIFY(w->ready());
        QVERIFY(matchesViewer(pasted));
        QCOMPARE(item<QComboBox>("recovery")->currentText(),"Off");
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QVERIFY(matchesViewer(last));QCOMPARE(center(9),last);
        btn("redo")->click();QTRY_VERIFY(w->ready());
        QVERIFY(matchesViewer(pasted));
        w.reset();

        w=std::make_unique<Window>();w->show();w->openFolder(dir.path());
        QTRY_VERIFY(w->ready());
        QCOMPARE(item<QComboBox>("recovery")->currentText(),"Off");
        QCOMPARE(center(9),pasted);
        btn("reset-conversion")->click();
        QCOMPARE(item<QComboBox>("recovery")->currentText(),"Guided");
        w.reset();
    }

    void pasteAcrossFilmstrip() {
        QTemporaryDir dir;
        constexpr int count=16;
        auto source=[&](int n){return dir.filePath(QString("%1.dng").arg(n,2,10,QChar('0')));};
        for(int i=0;i<count;++i)QVERIFY(makeDng(source(i),6500,true));
        w=std::make_unique<Window>();w->resize(1000,710);w->show();
        w->openFolder(dir.path());QTRY_VERIFY(w->ready());
        auto center=[&](int n){
            auto image=btn("thumb"+QString::number(n))->grab().toImage();
            return image.pixel(image.width()/2,image.height()/2);
        };
        const auto original=center(0);
        QTRY_COMPARE(center(2),original);
        QVERIFY(center(count-1)!=original); // still the offscreen embedded RGB preview

        // Coalesce two pastes while hidden, then exhaust several batches,
        // with one failed source in the middle and a changed output space.
        btn("film")->click();
        QTest::keyClick(w.get(),Qt::Key_A,Qt::ControlModifier);
        auto paste=[&](double ev){
            num("ev")->setValue(ev);
            QTest::keyClick(w.get(),Qt::Key_C,Qt::ControlModifier);
            QTest::keyClick(w.get(),Qt::Key_V,Qt::ControlModifier);
        };
        paste(1.5);
        auto *output=item<QComboBox>("output");
        const int previous=output->currentIndex();
        output->setCurrentIndex(1-previous);
        paste(-1.);
        QTRY_VERIFY(w->ready());
        const auto latest=center(0);
        QVERIFY(latest!=original);
        QCOMPARE(center(2),original);
        QTRY_VERIFY(QFileInfo::exists(source(7)+".origin.json"));
        QVERIFY(QFile::rename(source(7),source(7)+".moved"));
        btn("film")->click();
        for(int i=1;i<count;++i) {
            if(i==7)QTRY_VERIFY(btn("thumb7")->toolTip().contains("Could not refresh"));
            else QTRY_COMPARE(center(i),latest);
        }
        QVERIFY(QFile::rename(source(7)+".moved",source(7)));
        output->setCurrentIndex(previous);
        QTRY_VERIFY(w->ready());
        btn("thumb15")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(output->currentIndex(),1-previous);
        QCOMPARE(num("ev")->value(),-1.);
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(num("ev")->value(),1.5);
        QVERIFY(center(15)!=latest);
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(num("ev")->value(),0.);
        QCOMPARE(center(15),original);
        w.reset();
    }

    void pasteThenDragAndNavigate() {
        QTemporaryDir dir;
        for(int i=0;i<3;++i)QVERIFY(makeDng(dir.filePath(QString::number(i)+".dng")));
        w=std::make_unique<Window>();w->resize(1210,820);w->show();
        QVERIFY(!w->findChild<QPushButton *>("openFolder"));
        QCOMPARE(btn("open")->text(),"Open");
        QCOMPARE(item<QLabel>("displayPath")->text(),"Out color space");
        w->openFiles({dir.path()});QTRY_VERIFY(w->ready());
        num("ev")->setValue(.8);
        auto context=[&](QString id,int action) {
            auto *thumb=btn(id);
            QTest::mousePress(thumb,Qt::RightButton);
            QVERIFY(!QApplication::activePopupWidget());
            QTest::mouseRelease(thumb,Qt::RightButton);
            QTRY_VERIFY(QApplication::activePopupWidget());
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QVERIFY(menu->actions()[action]->isEnabled());
            QTest::mouseClick(menu,Qt::LeftButton,{},menu->actionGeometry(menu->actions()[action]).center());
            QTRY_VERIFY(!QApplication::activePopupWidget());
        };
        context("thumb0",0);
        context("thumb1",1);
        QTRY_VERIFY(btn("thumb1")->isChecked());
        QTRY_COMPARE(num("ev")->value(),.8);
        auto *slider=item<QSlider>("ev");
        item<QScrollArea>("controls")->ensureWidgetVisible(slider);
        const auto center=slider->rect().center();
        QTest::mousePress(slider,Qt::LeftButton,{},center);
        const auto atStart=num("ev")->value();
        QTest::mouseMove(slider,center+QPoint(26,0));
        QVERIFY(num("ev")->value()>atStart);
        QTest::mouseRelease(slider,Qt::LeftButton,{},center+QPoint(26,0));
        QVERIFY(!slider->isSliderDown());
        btn("undo")->click();QCOMPARE(num("ev")->value(),.8);
        QTest::mouseClick(btn("thumb2"),Qt::LeftButton);
        QTRY_VERIFY(btn("thumb2")->isChecked());
        QCOMPARE(num("ev")->value(),0.);
        QTest::keyClick(w.get(),Qt::Key_V,Qt::ControlModifier);
        QCOMPARE(num("ev")->value(),.8);
        QTest::mouseClick(btn("thumb0"),Qt::LeftButton);
        QTRY_VERIFY(w->ready() && btn("thumb0")->isChecked());
        QVERIFY(!QApplication::activePopupWidget() && !QApplication::activeModalWidget());
        // A mixed native selection is a single flat batch. Exclude duplicates.
        w->openFiles({dir.path(),dir.filePath("1.dng"),dir.filePath("skip.jpg")});
        QTRY_VERIFY(w->ready());
        QCOMPARE(item<QLabel>("count")->text(),"01 / 3");
        w.reset();
    }

    void repeatedOpenAndBatchFit() {
        if(QGuiApplication::platformName()=="cocoa")QSKIP("Uses the Qt file dialog");
        QTemporaryDir a,b,out;
        QVERIFY(makeDng(a.filePath("first.dng")));
        QVERIFY(makeDng(b.filePath("large.dng"),6500,false,256,2048));
        QVERIFY(makeDng(b.filePath("small.dng")));
        w=std::make_unique<Window>();w->show();
        auto choose=[&](QString path) {
            bool handled=false,overlap=false;
            QTimer closePicker;
            closePicker.setSingleShot(true);
            connect(&closePicker,&QTimer::timeout,[&]{
                auto *picker=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                if(!picker)return;
                // Try to re-enter Open. Close any extra picker so a regression
                // fails this assertion instead of hanging the test runner.
                QTimer::singleShot(0,picker,[&,picker]{
                    auto *extra=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                    if(extra && extra!=picker) {overlap=true;extra->reject();}
                });
                btn("open")->click();
                if(path.isEmpty()) {handled=true;picker->reject();return;}
                picker->setDirectory(path);
                for(auto *button:picker->findChildren<QPushButton *>())
                    if(button->text()=="Open current folder") {
                        handled=true;button->click();return;
                    }
                picker->reject();
            });
            closePicker.start(0);
            btn("open")->click();
            QVERIFY(handled && !overlap);
        };
        choose(a.path());QTRY_VERIFY(w->ready());
        QCOMPARE(btn("filename")->text(),"first.dng");
        choose({});QVERIFY(btn("open")->isEnabled());
        choose(b.path());QTRY_VERIFY(w->ready());
        QCOMPARE(btn("filename")->text(),"large.dng");
        QCOMPARE(item<QLabel>("count")->text(),"01 / 2");
        QTest::mouseClick(btn("thumb1"),Qt::LeftButton,Qt::ControlModifier);
        QTRY_VERIFY(w->ready());
        ExportOptions options;
        options.format=FileFormat::Png;options.longEdge=1920;
        QCOMPARE(w->exportSelection(out.path(),options,0),QString());
        QCOMPARE(QImage(out.filePath("large-origin.png")).size(),QSize(240,1920));
        QCOMPARE(QImage(out.filePath("small-origin.png")).size(),QSize(160,100));
        w.reset();
    }

    void publishControls() {
        QSettings prefs;
        prefs.remove("export");prefs.remove("outputSpace");
        w=std::make_unique<Window>(true);
        w->resize(1440,950);w->show();
        QTRY_VERIFY(w->ready());
        auto *view=w->findChild<ImageView *>();
        auto *inspector=w->findChild<Inspector *>();
        auto current=[&]() -> const Frame & {return inspector->displayedFrame();};
        auto *size=item<QComboBox>("publishSize");
        auto regular=current().pixels;
        btn("publishTab")->click();
        QTRY_VERIFY(w->ready());
        QVERIFY(btn("publishOn")->isChecked() && size->isVisible());
        QCOMPARE(size->count(),3);
        QCOMPARE(size->currentData().toInt(),2560);
        QCOMPARE(view->pixelScale(),1.);
        QCOMPARE(current().pixels.size(),regular.size()); // never enlarge
        for(auto key:{"pubHigh","pubLight","pubDark","pubTexture","pubGlobal"}) {
            QVERIFY(num(key)->isVisible() && num(key)->isEnabled());
            QCOMPARE(num(key)->value(),QString(key)=="pubGlobal"?50.:100.);
        }
        snapshot("publish");
        auto sharpened=current().pixels;
        QTest::mousePress(btn("compare"),Qt::LeftButton);
        auto plain=current().pixels;
        QVERIFY(sharpened!=plain);
        QTest::mouseRelease(btn("compare"),Qt::LeftButton);
        QCOMPARE(current().pixels,sharpened);
        btn("fit")->click();QVERIFY(view->fit());
        num("pubTexture")->setValue(12);
        btn("publishOn")->click();
        QTRY_VERIFY(w->ready());
        QCOMPARE(current().pixels,plain);
        QCOMPARE(num("pubTexture")->value(),12.);
        QVERIFY(view->fit() && size->isEnabled());
        btn("reset-publish")->click();
        QTRY_VERIFY(w->ready());
        QCOMPARE(current().pixels,sharpened);
        btn("filmTab")->click();
        QTRY_VERIFY(w->ready());
        QCOMPARE(current().pixels,regular);
        QVERIFY(view->fit());
        btn("adjust")->click();
        QCOMPARE(current().pixels,regular);

        QTemporaryDir dir;
        const auto file=dir.filePath("vertical.dng");
        QVERIFY(makeDng(file,6500,false,256,3072));
        w=std::make_unique<Window>();w->resize(1000,700);w->show();w->openFiles({file});
        QTRY_VERIFY(w->ready());
        inspector=w->findChild<Inspector *>();
        view=w->findChild<ImageView *>();
        size=item<QComboBox>("publishSize");
        btn("publishTab")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(current().pixels.size(),QSize(213,2560));
        QCOMPARE(view->pixelScale(),1.);
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"))QVERIFY(current().metal);
        snapshot("publishCompact");
        view->zoom(.5);
        for(int edge:{3840,1920})size->setCurrentIndex(size->findData(edge));
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(current().pixels.size(),QSize(160,1920));
        QCOMPARE(view->pixelScale(),.5);
        QCOMPARE(item<QLabel>("publishPixels")->text(),"160 × 1920 px");
        btn("export")->click();
        auto *dialog=item<ExportDialog>("exportDialog");
        QCOMPARE(dialog->options().longEdge,1920);
        auto *exportSize=item<QComboBox>("exportFit");
        exportSize->setCurrentIndex(exportSize->findData(3840));
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(current().pixels.size(),QSize(256,3072));
        dialog->reject();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(current().pixels.size(),QSize(160,1920));
        num("pubTexture")->setValue(29);
        btn("publishOn")->click();
        btn("filmTab")->click();
        QTRY_VERIFY(w->ready());
        QVERIFY(view->fit());
        w.reset();
        const auto saved=readSidecar(file)["settings"].toObject();
        QCOMPARE(saved["pubTexture"].toInt(),29);
        QCOMPARE(saved["publishOn"].toBool(true),false);
        w=std::make_unique<Window>();w->show();w->openFiles({file});
        QTRY_VERIFY(w->ready());
        QCOMPARE(num("pubTexture")->value(),29.);
        QVERIFY(!btn("publishOn")->isChecked());
        w.reset();
    }

    void publishPhoto() {
        auto folder=qEnvironmentVariable("ORIGIN_TEST_FOLDER");
        if(folder.isEmpty())QSKIP("Set ORIGIN_TEST_FOLDER for the Publish photo test.");
        QTemporaryDir dir;
        const auto file=dir.filePath("DSC_5630.NEF");
        QVERIFY(stagePhoto(folder+"/DSC_5630.NEF",file));
        QSettings prefs;
        prefs.remove("export");prefs.remove("outputSpace");
        w=std::make_unique<Window>();w->resize(1440,950);w->show();w->openFiles({file});
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),30000);
        auto *inspector=w->findChild<Inspector *>();
        auto *view=w->findChild<ImageView *>();
        btn("publishTab")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),30000);
        QCOMPARE(view->pixelScale(),1.);
        QCOMPARE(inspector->displayedFrame().pixels.size(),QSize(2560,1707));
        snapshot("publishNikon");
        // The popup must leave Publish active and report sensor coordinates.
        btn("filename")->click();
        view->hovered({1280,853});
        QVERIFY(item<QLabel>("pixel")->text().contains("Camera RGB · 3001, 2000"));
        QVERIFY(btn("publishTab")->isChecked());
        item<QDialog>("photoInfo")->close();
        auto initial=inspector->displayedFrame().pixels;
        num("pubTexture")->setValue(30);
        num("pubGlobal")->setValue(70);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),10000);
        auto preview=inspector->displayedFrame().pixels;
        QVERIFY(initial!=preview);
        auto path=dir.filePath("output.png");
        ExportOptions options;
        options.longEdge=inspector->publishEdge();options.format=FileFormat::Png;
        auto error=w->exportSelection(path,options,0);
        QVERIFY2(error.isEmpty(),qPrintable(error));
        auto disk=QImage(path).convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(disk.size(),preview.size());
        int peak=0;
        auto *a=preview.constBits(),*b=disk.constBits();
        for(qsizetype i=0;i<preview.sizeInBytes();++i)peak=std::max(peak,std::abs(a[i]-b[i]));
        qInfo()<<"Publish preview vs PNG peak"<<peak;
        QVERIFY(peak<=1);
        if(hdrOutputEnabled)item<QComboBox>("output")->setCurrentIndex(hdr::Target);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),30000);
        QCOMPARE(inspector->displayedFrame().edr.size(),hdrOutputEnabled?preview.size():QSize(0,0));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"))QVERIFY(inspector->displayedFrame().metal);
        btn("adjust")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(view->fit());
        QCOMPARE(inspector->displayedFrame().edr.size(),hdrOutputEnabled?view->fitPixels():QSize(0,0));
        w.reset();
        prefs.remove("outputSpace");
    }

    void sdrOnlyOutput() {
        if(hdrOutputEnabled)QSKIP("Run with ORIGIN_HDR_OUTPUT=OFF or on an SDR-only platform");
        QTemporaryDir dir;
        const auto source=dir.filePath("from-mac.dng");
        QVERIFY(makeDng(source));
        Catalog c;
        auto grade=RawPhoto::open(source)->defaults(c);
        grade.outputSpace=hdr::Target;
        grade.values["ev"]=.75;
        writeSidecar(source,grade,Framing::Camera,{});
        const auto p3=dir.filePath("p3.dng");
        QVERIFY(makeDng(p3));
        grade.outputSpace=1;
        writeSidecar(p3,grade,Framing::Camera,{});
        auto open=[&] {
            w=std::make_unique<Window>();w->show();w->openFiles({source,p3});
        };
        open();QTRY_VERIFY(w->ready());
        auto *output=item<QComboBox>("output");
        QCOMPARE(output->count(),2);
        QCOMPARE(output->currentText(),"sRGB");
        QCOMPARE(num("ev")->value(),.75);
        QVERIFY(w->findChild<Inspector *>()->displayedFrame().edr.isNull());
        QVERIFY(!w->findChild<QLabel *>("edrStatus"));
        btn("export")->click();
        auto *dialog=item<ExportDialog>("exportDialog");
        auto *type=item<QComboBox>("exportType");
        for(int i=0;i<type->count();++i) {
            type->setCurrentIndex(i);
            QVERIFY(!dialog->findChild<QPushButton *>("exportColor2"));
            QCOMPARE(dialog->displayTarget(),0);
        }
        type->setCurrentText("TIFF (scene)");
        QVERIFY(dialog->options().acesCct());
        btn("cancel")->click();
        ExportOptions png;
        png.format=FileFormat::Png;
        const auto file=dir.filePath("sdr.png");
        QVERIFY(w->exportSelection(file,png,hdr::Target).contains("HDR PQ"));
        QVERIFY(!QFile::exists(file));
        QCOMPARE(w->exportSelection(file,png,std::nullopt),QString());
        QCOMPARE(QImage(file).colorSpace(),targetSpace(0));
        QTest::keyClick(w.get(),Qt::Key_A,Qt::ControlModifier);
        btn("export")->click();
        auto *batch=item<ExportDialog>("exportDialog");
        item<QComboBox>("exportType")->setCurrentText("PNG (display)");
        QVERIFY(!batch->exportSpace());
        QCOMPARE(w->exportSelection(dir.path(),png,batch->exportSpace()),QString());
        QCOMPARE(QImage(dir.filePath("from-mac-origin.png")).colorSpace(),targetSpace(0));
        QCOMPARE(QImage(dir.filePath("p3-origin.png")).colorSpace(),targetSpace(1));
        btn("cancel")->click();
        num("ev")->setValue(.5);
        QTRY_VERIFY(w->ready());w.reset();
        const auto saved=readSidecar(source)["settings"].toObject();
        QCOMPARE(saved["outputSpace"].toString(),"HDR PQ");
        QCOMPARE(saved["ev"].toDouble(),.5);
        open();QTRY_VERIFY(w->ready());
        item<QComboBox>("output")->activated(0);
        QTRY_VERIFY(w->ready());w.reset();
        QCOMPARE(readSidecar(source)["settings"].toObject()["outputSpace"].toString(),"sRGB");
    }

    void hdrOutput() {
        if(!hdrOutputEnabled)QSKIP("HDR output disabled");
        if(!ExportOptions::hasJxl())QSKIP("JPEG XL unavailable");
        QSettings prefs;
        prefs.remove("export");prefs.remove("outputSpace");
        QTemporaryDir dir;
        const auto source=dir.filePath("hdr.dng");
        QVERIFY(makeDng(source));
        w=std::make_unique<Window>();w->resize(1440,950);w->show();w->openFiles({source});
        QTRY_VERIFY(w->ready());
        auto *output=item<QComboBox>("output");
        output->setCurrentIndex(2);
        QTRY_VERIFY(w->ready());
        auto current=[&]() -> const Frame & {return w->findChild<Inspector *>()->displayedFrame();};
        QVERIFY(!current().edr.isNull());
        QCOMPARE(current().edr.format(),QImage::Format_RGBA16FPx4);
        QTRY_VERIFY(!item<QLabel>("edrStatus")->text().isEmpty());
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_EDR"))
            QTRY_VERIFY(item<QLabel>("edrStatus")->text().startsWith("EDR"));
        snapshot("hdr");
        btn("grid")->click();
        QTest::mousePress(btn("compare"),Qt::LeftButton);
        QTest::qWait(50);
        QTest::mouseRelease(btn("compare"),Qt::LeftButton);
        btn("grid")->click();
        btn("clip")->click();
        QTRY_VERIFY(item<QLabel>("edrStatus")->text().isEmpty());
        btn("clip")->click();
        QTRY_VERIFY(!item<QLabel>("edrStatus")->text().isEmpty());
        btn("export")->click();
        auto *dialog=item<ExportDialog>("exportDialog");
        auto *type=item<QComboBox>("exportType");
        QCOMPARE(type->currentText(),"JPEG XL (display)");
        QCOMPARE(dialog->options().bits(),12);
        auto *fit=item<QComboBox>("exportFit");
        QCOMPARE(fit->count(),4);
        QCOMPARE(dialog->options().longEdge,0);
        fit->setCurrentIndex(fit->findData(2560));
        QCOMPARE(dialog->options().longEdge,2560);
        QVERIFY(btn("exportColor2")->isChecked());
        QCOMPARE(dialog->target(),2);
        btn("jxlDepth0")->click();
        btn("exportColor0")->click();
        QCOMPARE(dialog->options().bits(),16);
        btn("exportColor2")->click();
        QCOMPARE(dialog->options().bits(),10);
        type->setCurrentText("Open EXR");
        QVERIFY(!dialog->exportSpace());
        QCOMPARE(output->currentIndex(),2);
        QCOMPARE(dialog->options().bits(),32);
        type->setCurrentText("JPEG XL (display)");
        for(int i=0;i<3;i++) {
            btn("jxlDepth"+QString::number(i))->click();
            QCOMPARE(dialog->options().bits(),QList<int>({10,12,16})[i]);
        }
        if(ExportOptions::hasAvif()) {
            type->setCurrentText("AVIF (display)");
            QCOMPARE(dialog->options().bits(),10);
            btn("avifSampling1")->click();
            QCOMPARE(dialog->options().avifSampling,1);
            type->setCurrentText("JPEG XL (display)");
        }
        btn("jxlDepth0")->click();
        ExportDialog::remember(dialog->options(),dir.path(),2);
        QCOMPARE(ExportDialog::lastUsed(2).jxlBits,10);
        QCOMPARE(ExportDialog::lastUsed(0).longEdge,2560);
        QCOMPARE(ExportDialog::lastUsed(0).jxlBits,16);
        const auto shots=qEnvironmentVariable("ORIGIN_TEST_SHOTS");
        if(!shots.isEmpty())QVERIFY(dialog->grab().save(shots+"/hdr-jxl.png"));
        type->setCurrentText("JPEG (display)");
        QCOMPARE(output->currentIndex(),0);
        QVERIFY(!btn("exportColor2")->isVisible());
        type->setCurrentText("JPEG XL (display)");
        btn("exportColor2")->click();
        QCOMPARE(output->currentIndex(),2);
        QCOMPARE(dialog->options().bits(),10);
        btn("cancel")->click();
        QTRY_VERIFY(w->ready());
        w.reset();
        w=std::make_unique<Window>();w->show();w->openFiles({source});
        QTRY_VERIFY(w->ready());
        QCOMPARE(item<QComboBox>("output")->currentIndex(),2);
        QVERIFY(!current().edr.isNull());
        item<QComboBox>("output")->setCurrentIndex(1);
        QTRY_VERIFY(w->ready());
        QVERIFY(current().edr.isNull());
        w.reset();
        prefs.remove("export");prefs.remove("outputSpace");
    }

    void hdrPhotograph() {
        if(!hdrOutputEnabled)QSKIP("HDR output disabled");
        const auto path=qEnvironmentVariable("ORIGIN_D3500_TEST");
        if(path.isEmpty())QSKIP("Set ORIGIN_D3500_DIR to exercise HDR zoom");
        QTemporaryDir dir;
        const auto file=dir.filePath(QFileInfo(path).fileName());
        QVERIFY(QFile::copy(path,file));
        QSettings prefs;
        prefs.setValue("outputSpace","HDR PQ · 1000 nits");
        w=std::make_unique<Window>();w->resize(1440,950);w->show();w->openFiles({file});
        QCOMPARE(item<QComboBox>("output")->currentIndex(),0);
        item<QComboBox>("output")->setCurrentIndex(2);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto current=[&]() -> const Frame & {return w->findChild<Inspector *>()->displayedFrame();};
        QVERIFY(!current().edr.isNull());
        btn("scope1")->click();btn("scopeDomain1")->click();btn("expandWaveform")->click();
        auto *large=item<QLabel>("waveformWindow");
        QTRY_VERIFY(large->isVisible() && !large->pixmap().isNull());
        auto *mode=item<QComboBox>("waveformMode");
        for(int i:{1,2,0}) {
            mode->setCurrentIndex(i);mode->activated(i);QTest::qWait(80);
            QVERIFY(!large->pixmap().isNull());
        }
        auto shots=qEnvironmentVariable("ORIGIN_TEST_SHOTS");
        if(!shots.isEmpty())QVERIFY(large->grab().save(shots+"/hdr-wave.png"));
        large->close();
        snapshot("hdr-photo");
        btn("actual")->click();
        auto *view=item<ImageView>("viewer");
        QTRY_VERIFY_WITH_TIMEOUT(w->ready() && !view->hdrTile().area.isEmpty(),15000);
        auto previous=view->hdrTile().area;
        auto center=view->rect().center();
        QTest::mousePress(view,Qt::LeftButton,{},center);
        QTest::mouseMove(view,center+QPoint(201,135));
        QTest::mouseRelease(view,Qt::LeftButton,{},center+QPoint(201,135));
        QTRY_VERIFY_WITH_TIMEOUT(w->ready() && view->hdrTile().area!=previous,15000);
        QCOMPARE(view->hdrTile().area,view->visiblePixels().area);
        QTest::qWait(100);
        btn("fit")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready() && view->hdrTile().area.isEmpty(),15000);
        w.reset();
        prefs.remove("outputSpace");
    }

    void exportPreferencesAndLiveChanges() {
        QSettings s;
        s.remove("export");s.remove("exportFolder");s.remove("outputSpace");
        QTemporaryDir dir,out;
        const auto source=dir.filePath("draft.dng");
        QVERIFY(makeDng(source));
        w=std::make_unique<Window>();w->show();w->openFiles({source});
        QTRY_VERIFY(w->ready());
        auto *action=btn("export");
        QVERIFY(action->isEnabled());
        for(double v:{.2,.3,.4,.6,1.2}) {
            num("ev")->setValue(v);
            QVERIFY(action->isEnabled());
        }
        QVERIFY(!w->ready());
        action->click();
        auto *dialog=item<ExportDialog>("exportDialog");
        auto *type=item<QComboBox>("exportType");
        auto *output=item<QComboBox>("output");
        QCOMPARE(dialog->target(),0);
        btn("exportBits0")->click();btn("exportCompression0")->click();
        type->setCurrentText("TIFF (scene)");
        QCOMPARE(output->currentIndex(),0);
        QVERIFY(dialog->options().acesCct());
        QCOMPARE(dialog->options().bits(),16);
        QVERIFY(!btn("exportBits0")->isVisible());
        QVERIFY(!dialog->exportSpace());
        QVERIFY(!dialog->options().withCorrections);
        btn("exportSceneTiff1")->click();
        QVERIFY(dialog->options().withCorrections);
        type->setCurrentText("Open EXR");
        QCOMPARE(dialog->options().bits(),32);
        QVERIFY(!dialog->options().withCorrections);
        btn("exportExr1")->click();
        QVERIFY(dialog->options().withCorrections);
        type->setCurrentText("PNG (display)");
        QVERIFY(!dialog->options().scene());
        QCOMPARE(dialog->target(),0);
        type->setCurrentText("TIFF (display)");
        QCOMPARE(dialog->options().bits(),8);
        type->setCurrentText("JPEG (display)");
        item<QSlider>("exportQuality")->setValue(87);
        btn("exportSubsampling2")->click();
        item<QCheckBox>("exportProgressive")->click();
        if(ExportOptions::hasJxl()) {
            type->setCurrentText("JPEG XL (display)");
            btn("jxlMode1")->click();
            item<QSlider>("exportDistance")->setValue(23);
            item<QSlider>("exportEffort")->setValue(3);
        }
        type->setCurrentText("JPEG (display)");
        btn("exportColor1")->click();
        QCOMPARE(output->currentText(),"Display P3");
        QVERIFY(!w->ready());
        const auto file=out.filePath("snapshot.png");
        QString error;
        QVERIFY2(w->save(file,false,&error),qPrintable(error));
        QCOMPARE(QImage(file).colorSpace(),targetSpace(1));
        QVERIFY(!QFile::exists(file+".edits.json"));
        QTRY_VERIFY(w->ready());
        auto current=[&]() -> const Frame & {return w->findChild<Inspector *>()->displayedFrame();};
        QCOMPARE(current().pixels.colorSpace(),targetSpace(1));
        QCOMPARE(QImage(file).pixel(0,0),current().pixels.pixel(0,0));
        QCOMPARE(current().screen.colorSpace(),canvasSpace());
        // The fixture is a uniform patch, so comparing to the full render
        // does not depend on the current Fit sampling footprint.
        for(int space:{0,1}) {
            btn("exportColor"+QString::number(space))->click();
            QTRY_VERIFY(w->ready());
            QCOMPARE(current().pixels.colorSpace(),targetSpace(space));
            const auto rendered=out.filePath(QString("match-%1.png").arg(space));
            QVERIFY2(w->save(rendered,false,&error),qPrintable(error));
            QImage image(rendered);
            QCOMPARE(image.colorSpace(),targetSpace(space));
            QCOMPARE(current().pixels.pixel(0,0),image.pixel(0,0));
            QCOMPARE(current().screen.pixel(0,0),image.convertedToColorSpace(canvasSpace()).pixel(0,0));
        }
        const auto viewerRect=item<ImageView>("viewer")->geometry();
        // Exercise the real save dialog, including the first export location.
        bool sawDialog=false;
        QTimer::singleShot(0,dialog,[&]{
            auto *picker=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            if(!picker)return;
            sawDialog=true;
            picker->setDirectory(out.path());
            picker->selectFile("one.jpg");
            QMetaObject::invokeMethod(picker,"accept");
        });
        dialog->save->click();
        QVERIFY(sawDialog);
        QVERIFY(QFileInfo::exists(out.filePath("one.jpg")));
        auto *notice=item<QLabel>("notification");
        QCOMPARE(notice->text(),"Exported one.jpg");
        QVERIFY(!w->findChild<QStatusBar *>());
        QTest::qWait(100);
        QCOMPARE(item<ImageView>("viewer")->geometry(),viewerRect);
        snapshot("exportNotice");
        QTRY_VERIFY_WITH_TIMEOUT(notice->text().isEmpty(),4800);
        QCOMPARE(item<ImageView>("viewer")->geometry(),viewerRect);
        w.reset();
        QCOMPARE(ExportDialog::lastFolder(dir.path()),out.path());
        w=std::make_unique<Window>();w->show();w->openFiles({source});
        QTRY_VERIFY(w->ready());
        QCOMPARE(item<QComboBox>("output")->currentIndex(),1);
        btn("export")->click();
        auto *reopened=item<ExportDialog>("exportDialog");
        const auto options=reopened->options();
        QCOMPARE(options.format,FileFormat::Jpeg);
        QCOMPARE(options.tiffBits,8);QVERIFY(!options.zip);
        QCOMPARE(options.quality,87);QCOMPARE(options.subsampling,2);QVERIFY(options.progressive);
        if(ExportOptions::hasJxl()) {
            QVERIFY(!options.lossless);QCOMPARE(options.distance,2.3);QCOMPARE(options.effort,3);
        }
        item<QComboBox>("exportType")->setCurrentText("TIFF (scene)");
        QVERIFY(reopened->options().acesCct());
        QCOMPARE(reopened->options().bits(),16);
        QCOMPARE(item<QComboBox>("output")->currentIndex(),1);
        btn("cancel")->click();
        QCOMPARE(ExportDialog::lastUsed().format,FileFormat::Jpeg);
        w.reset();
        s.setValue("exportFolder",dir.filePath("missing"));
        QCOMPARE(ExportDialog::lastFolder(out.path()),out.path());
        s.setValue("export/jpeg/quality",-3);
        s.setValue("export/format","bad");
        QCOMPARE(ExportDialog::lastUsed().format,FileFormat::Tiff);
        QCOMPARE(ExportDialog::lastUsed().quality,95);
        s.setValue("export/format",".tif");
        s.setValue("export/tiff/acescct",true);
        QCOMPARE(ExportDialog::lastUsed().format,FileFormat::SceneTiff);
        for(auto f:{FileFormat::SceneTiff,FileFormat::Tiff,FileFormat::Exr}) {
            ExportOptions picked;
            picked.format=f;
            picked.withCorrections=true;
            ExportDialog::remember(picked,out.path());
            QCOMPARE(ExportDialog::lastUsed().format,f);
            QVERIFY(!ExportDialog::lastUsed().withCorrections);
        }
        s.remove("export");s.remove("exportFolder");s.remove("outputSpace");
    }

    void exportOptionsAndSelection() {
        QTemporaryDir src,out;
        QDir d(src.path());
        QVERIFY(d.mkdir("second"));
        QVERIFY(makeDng(d.filePath("take.dng")));
        QVERIFY(makeDng(d.filePath("second/take.dng")));
        QVERIFY(makeDng(d.filePath("skip.dng")));
        Window editor;
        editor.resize(1200,870);editor.show();
        editor.openFiles({d.filePath("take.dng"),d.filePath("skip.dng"),d.filePath("second/take.dng")});
        QTRY_VERIFY(editor.ready());
        auto *ev=editor.findChild<QDoubleSpinBox *>("num-ev");
        ev->setValue(1.);
        QTRY_VERIFY(editor.ready());
        auto *other=editor.findChild<QPushButton *>("thumb2");
        QVERIFY(other);
        QTest::mouseClick(other,Qt::LeftButton,Qt::ControlModifier);
        QTRY_VERIFY(editor.ready());
        editor.findChild<QPushButton *>("export")->click();
        auto *dialog=editor.findChild<QDialog *>("exportDialog");QVERIFY(dialog);
        QTRY_VERIFY(dialog->isVisible());
        auto *type=dialog->findChild<QComboBox *>("exportType");
        auto button=[&](QString key){return dialog->findChild<QPushButton *>(key);};
        QVERIFY(button("save")->text().contains("2 photos"));
        QVERIFY(!dialog->findChild<QLabel *>("paragraph"));
#ifdef ORIGIN_D3D12
        auto *automatic=button("exportRenderer0"),*cpu=button("exportRenderer1");
        QVERIFY(automatic && cpu && automatic->isVisible() && cpu->isVisible());
        QVERIFY(automatic->text().contains("Direct3D"));
        cpu->click();
        QVERIFY(!editor.findChild<ExportDialog *>()->options().gpu);
        automatic->click();
        QVERIFY(editor.findChild<ExportDialog *>()->options().gpu);
#endif
        auto shot=[&](QString name) {
            QCoreApplication::processEvents();
            auto path=qEnvironmentVariable("ORIGIN_TEST_SHOTS");
            if(!path.isEmpty())QVERIFY(dialog->grab().save(path+"/export-"+name+".png"));
            for(auto *control:dialog->findChildren<QPushButton *>())if(control->isVisible())
                QVERIFY(dialog->rect().contains(control->mapTo(dialog,control->rect().bottomRight())));
        };
        QStringList expected{"JPEG (display)"};
        if(ExportOptions::hasJxl())expected<<"JPEG XL (display)";
        if(ExportOptions::hasAvif())expected<<"AVIF (display)";
        expected<<"TIFF (display)"<<"PNG (display)"<<"TIFF (scene)"<<"Open EXR"<<"Linear DNG"<<"Recipe JSON";
        QCOMPARE(type->count(),expected.size());
        for(int i=0;i<type->count();++i)QCOMPARE(type->itemText(i),expected[i]);
        QCOMPARE(type->currentText(),"TIFF (display)");
        QVERIFY(button("exportBits1")->isChecked());QVERIFY(button("exportCompression1")->isChecked());
        QVERIFY(!dialog->findChild<QLabel *>("exportSize"));
        shot("tiff");
        type->setCurrentText("TIFF (scene)");
        shot("acescct");
        auto master=editor.findChild<ExportDialog *>()->options();
        QCOMPARE(editor.exportSelection(out.path(),master,0),QString());
        auto rendered=[&](const QString &name) {
            QFile f(out.filePath(name));
            return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};
        };
        QVERIFY(!rendered("take-origin.tif").isEmpty());
        QCOMPARE(rendered("take-origin.tif"),rendered("take-origin-2.tif")); // Conversion only.
        QVERIFY(QDir(out.path()).entryList({"*.json"},QDir::Files).isEmpty());
        type->setCurrentText("Open EXR");
        QVERIFY(button("exportExr0")->isChecked());
        QVERIFY(!button("exportColor0")->isVisible());
        QVERIFY(!button("exportCompression0")->isVisible());
        shot("exr");
        button("exportExr1")->click();
        auto exr=editor.findChild<ExportDialog *>()->options();
        QCOMPARE(editor.exportSelection(out.path(),exr,std::nullopt),QString());
        QVERIFY(rendered("take-origin.exr").startsWith(QByteArray::fromHex("762f3101")));
        QVERIFY(rendered("take-origin-2.exr").startsWith(QByteArray::fromHex("762f3101")));
        QVERIFY(rendered("take-origin.exr")!=rendered("take-origin-2.exr")); // First photo has +1 EV.
        QVERIFY(QDir(out.path()).entryList({"*.json"},QDir::Files).isEmpty());
        type->setCurrentText("JPEG (display)");
        QVERIFY(!button("exportSceneTiff0")->isVisible());
        QVERIFY(!button("exportBits1")->isVisible() && button("exportSubsampling0")->isChecked());
        QVERIFY(dialog->findChild<QSlider *>("exportQuality")->isVisible());
        dialog->findChild<QCheckBox *>("exportProgressive")->click();
        shot("jpeg");
        if(ExportOptions::hasJxl()) {
            type->setCurrentText("JPEG XL (display)");
            QVERIFY(button("jxlMode0")->isChecked());
            auto *distance=dialog->findChild<QSlider *>("exportDistance");
            QVERIFY(!distance->isVisible());shot("jxl");
            button("jxlMode1")->click();QVERIFY(distance->isVisible());
            shot("jxl-lossy");
        }
        type->setCurrentText("Linear DNG");
        QVERIFY(!button("exportColor0")->isVisible());
        shot("dng");button("cancel")->click();
        ExportOptions options;
        options.format=FileFormat::Jpeg;
        options.progressive=true;
        const auto keep=out.filePath("take-origin.jpg");
        QFile sentinel(keep);QVERIFY(sentinel.open(QIODevice::WriteOnly));
        sentinel.write("keep");sentinel.close();
        QCOMPARE(editor.exportSelection(out.path(),options,1),QString());
        QVERIFY(sentinel.open(QIODevice::ReadOnly));QCOMPARE(sentinel.readAll(),QByteArray("keep"));
        int i=2;
        int firstRed=0;
        for(auto gain:{1.,0.}) {
            auto path=out.filePath(QString("take-origin-%1.jpg").arg(i++));
            QImage image(path);
            QCOMPARE(image.size(),QSize(160,100));
            QCOMPARE(image.colorSpace(),targetSpace(1));
            QVERIFY(!QFile::exists(path+".edits.json"));
            if(gain>0)firstRed=image.pixelColor(0,0).red();
            else QVERIFY(firstRed>image.pixelColor(0,0).red());
        }
        QVERIFY(!QFileInfo::exists(out.filePath("skip-origin.jpg")));
        options.format=FileFormat::Dng;
        QFile unrelated(out.filePath("take-origin.dng.edits.json"));
        QVERIFY(unrelated.open(QIODevice::WriteOnly));unrelated.write("keep");unrelated.close();
        QCOMPARE(editor.exportSelection(out.path(),options,0),QString());
        auto read=[](const QString &path){QFile f(path);if(!f.open(QIODevice::ReadOnly))return QByteArray{};return f.readAll();};
        const auto one=out.filePath("take-origin.dng"),two=out.filePath("take-origin-2.dng");
        QVERIFY(!read(one).isEmpty());QCOMPARE(read(one),read(two));
        QCOMPARE(read(unrelated.fileName()),QByteArray("keep"));
        QVERIFY(!QFile::exists(two+".edits.json") && !QFile::exists(two+".origin.json"));
        auto decoded=RawPhoto::open(one);
        QVERIFY(decoded->matrixOnly() && decoded->linear);
        QCOMPARE(decoded->size(),QSize(160,100));
    }

    void batchExportFailuresAndNames() {
        QTemporaryDir src,out;
        QStringList paths;
        // Equal basenames, distinct pixels and two sources lost after import.
        for(int i=0;i<8;++i) {
            auto folder=src.filePath(QString::number(i));
            QVERIFY(QDir().mkdir(folder));
            const auto name=i==1?"lost-b.dng":i==5?"lost-a.dng":"take.dng";
            paths<<QDir(folder).filePath(name);
            QVERIFY(makeDng(paths.back(),6000+1000*i,true));
        }
        Window editor;
        editor.show();
        editor.openFiles(paths);
        QTRY_VERIFY(editor.ready());
        editor.findChild<QPushButton *>("film")->click();
        QTest::keyClick(&editor,Qt::Key_A,Qt::ControlModifier);
        for(int i:{1,5})QVERIFY(QFile::rename(paths[i],paths[i]+".moved"));

        const QStringList protectedFiles={"take-origin.jpg.origin.json","take-origin-2.jpg.edits.json"};
        for(const auto &name:protectedFiles) {
            QFile file(out.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("keep"),4);
        }
        ExportOptions options;
        options.format=FileFormat::Jpeg;
        const auto error=editor.exportSelection(out.path(),options,0);
        QVERIFY2(error.startsWith("6 of 8 exported."),qPrintable(error));
        QVERIFY(error.contains("lost-b.dng") && error.indexOf("lost-b.dng")<error.indexOf("lost-a.dng"));
        auto read=[](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};
        };
        for(const auto &name:protectedFiles)QCOMPARE(read(out.filePath(name)),QByteArray("keep"));
        QCOMPARE(QDir(out.path()).entryList(QDir::Files).size(),8);
        int number=2; // A legacy .edits.json is neither written nor reserved.
        int previous=-1;
        for(int i:{0,2,3,4,6,7}) {
            const auto name=QString("take-origin-%1.jpg").arg(number++);
            const auto photo=out.filePath(name);
            const QImage image(photo);
            QCOMPARE(image.size(),QSize(160,100));
            // The red sample in each source increases in filmstrip order.
            const int red=image.pixelColor(0,0).red();
            QVERIFY2(red>previous,qPrintable(paths[i]));
            previous=red;
        }

        // Reservations include case and Unicode aliases, even on a case-sensitive volume.
        QSet<QString> reserved;
        QCOMPARE(nextExportPath(out.path(),"Café.dng",options,&reserved),out.filePath("Café-origin.jpg"));
        QCOMPARE(nextExportPath(out.path(),"CAFE\u0301.dng",options,&reserved),out.filePath("CAFE\u0301-origin-2.jpg"));

        // A second batch can use the same folder and a different renderer.
        for(int i:{1,5})QVERIFY(QFile::rename(paths[i]+".moved",paths[i]));
        options.gpu=false;
        QCOMPARE(editor.exportSelection(out.path(),options,0),QString());
        QCOMPARE(QDir(out.path()).entryList(QDir::Files).size(),16);
        for(const auto &name:protectedFiles)QCOMPARE(read(out.filePath(name)),QByteArray("keep"));
        QVERIFY(QFile::exists(out.filePath("lost-a-origin.jpg")));
        QVERIFY(QFile::exists(out.filePath("lost-b-origin.jpg")));
        const auto last=QImage(out.filePath("take-origin-13.jpg"));
        QCOMPARE(last.size(),QSize(160,100));
        QVERIFY(qAbs(last.pixelColor(0,0).red()-previous)<=2);
    }

    void invalidSidecar_data() {
        QTest::addColumn<bool>("malformed");
        QTest::newRow("malformed JSON")<<true;
        QTest::newRow("incompatible profile")<<false;
    }

    void invalidSidecar() {
        QFETCH(bool,malformed);
        QTemporaryDir dir;
        const auto file=dir.filePath("photo.dng");
        QVERIFY(makeDng(file));
        QFile f(file+".origin.json");
        if(malformed) {
            QVERIFY(f.open(QIODevice::WriteOnly));f.write("{bad");f.close();
        } else {
            Catalog c;
            auto other=c.defaults;other.camera="Different camera";other.values["ev"]=2.;
            writeSidecar(file,other,Framing::Camera,{});
        }
        QVERIFY(f.open(QIODevice::ReadOnly));const auto original=f.readAll();f.close();
        QFile first(f.fileName()+".bak"),backup(f.fileName()+".bak.1");
        QVERIFY(first.open(QIODevice::WriteOnly));first.write("older");first.close();

        w=std::make_unique<Window>();w->openFolder(dir.path());QTRY_VERIFY(w->ready());
        QCOMPARE(num("ev")->value(),0.);
        auto *notice=item<QLabel>("notification");
        QVERIFY(notice->text().isEmpty());
        QVERIFY(f.open(QIODevice::ReadOnly));QCOMPARE(f.readAll(),original);f.close();
        QVERIFY(!backup.exists());
        num("ev")->setValue(1.);
        QTRY_VERIFY(backup.exists());
        QVERIFY(notice->text().isEmpty());
        QVERIFY(first.open(QIODevice::ReadOnly));QCOMPARE(first.readAll(),QByteArray("older"));
        QVERIFY(backup.open(QIODevice::ReadOnly));QCOMPARE(backup.readAll(),original);
        QCOMPARE(readSidecar(file)["settings"].toObject()["ev"].toDouble(),1.);
        num("ev")->setValue(.5);
        w.reset();
        QVERIFY(!QFile::exists(f.fileName()+".bak.2"));
        w=std::make_unique<Window>();w->restoreFolder();QTRY_VERIFY(w->ready());
        QCOMPARE(num("ev")->value(),.5);
        QVERIFY(item<QLabel>("notification")->text().isEmpty());
        QSettings().setValue("lastFolder",dir.filePath("gone"));
        w=std::make_unique<Window>();w->restoreFolder();QVERIFY(w->empty());
    }

    void updateProtectsEdits() {
        QTemporaryDir dir;
        const auto path=dir.filePath("test.dng");
        QVERIFY(makeDng(path));
        Window guest;
        guest.openFolder(dir.path());
        QTRY_VERIFY(guest.ready());
        auto *gain=guest.findChild<QDoubleSpinBox *>("num-ev");
        QVERIFY(gain);
        gain->setValue(.75);
        QVERIFY(guest.prepareForUpdate()); // Save now, before the autosave timer fires.
        const auto previous=readSidecar(path);
        QCOMPARE(previous["settings"].toObject()["ev"].toDouble(),.75);
        gain->setValue(1.25);
        Catalog c;
        auto other=c.defaults;
        other.values["ev"]=-1.;
        const auto external=writeSidecar(path,other,Framing::Camera,previous);
        QVERIFY(!guest.prepareForUpdate());
        QCOMPARE(readSidecar(path),external);
        QCOMPARE(gain->value(),1.25);
    }

    void changedSidecar() {
        QTemporaryDir dir;
        const auto file=dir.filePath("source.dng");
        QVERIFY(makeDng(file));
        QFile f(file+".origin.json");
        QVERIFY(f.open(QIODevice::WriteOnly));f.write("old");f.close();
        std::optional<QByteArray> rejected;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,readSidecar(file,&rejected));
        QVERIFY(rejected.has_value());
        QVERIFY(f.open(QIODevice::WriteOnly));f.write("new");f.close();
        Catalog c;
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,writeSidecar(file,c.defaults,Framing::Camera,{},rejected));
        QVERIFY(f.open(QIODevice::ReadOnly));QCOMPARE(f.readAll(),QByteArray("new"));
        QVERIFY(!QFile::exists(f.fileName()+".bak"));
    }

    void densityPreview() {
        QTemporaryDir dir;
        const auto capture=qEnvironmentVariable("ORIGIN_DENSITY_DNG");
        const auto file=dir.filePath(capture.isEmpty()?"density.dng":QFileInfo(capture).fileName());
        if(capture.isEmpty()) {
            QVERIFY(makeDng(file));
        } else {
            QVERIFY(stagePhoto(capture,file));
            if(QFile::exists(capture+".origin.json"))QVERIFY(QFile::copy(capture+".origin.json",file+".origin.json"));
        }
        w=std::make_unique<Window>();w->resize(1440,950);w->show();w->openFiles({file});
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        btn("filmTab")->click();
        if(!btn("filmOn")->isChecked())btn("filmOn")->click();
        QVERIFY(btn("lookPreset")->isChecked());
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto *slider=item<QSlider>("densityOffset");
        auto *value=num("densityOffset");
        const auto &frame=w->findChild<Inspector *>()->displayedFrame();
        qInfo()<<"Density input"<<QFileInfo(file).fileName()<<item<QComboBox>("filmStock")->currentText()
               <<item<QComboBox>("filmPaper")->currentText()<<item<QComboBox>("filmMode")->currentText()<<value->value();
        QVERIFY(slider->isEnabled());
        value->setValue(-1.);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        const QImage low=frame.pixels;
        value->setValue(1.);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        const QImage high=frame.pixels;
        QVERIFY(high!=low);
        QVERIFY(frame.metalFilm || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"));
        QVERIFY(frame.direct3dFilm || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_FILM_D3D12"));

        // Keep a newer edit pending as each worker completes. A drag must
        // show intermediate frames, then settle on the last requested value.
        slider->setSliderDown(true);
        slider->setValue(100);
        int frames=0,events=0;
        auto prior=frame.pixels.cacheKey();
        QElapsedTimer timer;timer.start();
        while(timer.elapsed()<800) {
            slider->setValue(101+events++%180);
            QCoreApplication::processEvents();
            if(auto key=frame.pixels.cacheKey();key!=prior) {prior=key;++frames;}
            QThread::msleep(4);
        }
        slider->setValue(100);
        slider->setSliderDown(false);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        qInfo()<<"Density drag"<<events<<"changes,"<<frames<<"intermediate frames";
        QCOMPARE(value->value(),-1.);
        QCOMPARE(frame.pixels,low);
        btn("undo")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(value->value(),1.);
        QCOMPARE(frame.pixels,high);
        QVERIFY2(frames>0,"Density preview starved while edits were arriving");

        auto *mode=item<QComboBox>("filmMode");
        auto choose=[](QComboBox *box,int i){box->setCurrentIndex(i);box->activated(i);};
        auto verifyControls=[&](bool enabled){
            QCOMPARE(slider->isEnabled(),enabled);
            QCOMPARE(value->isEnabled(),enabled);
            QCOMPARE(num("toneOffset")->isEnabled(),enabled);
            QVERIFY(num("shaperStrength")->isEnabled());
            QVERIFY(btn("help-densityOffset")->isEnabled());
            QVERIFY(num("colorStrength")->isEnabled());
            QCOMPARE(value->value(),1.);
        };
        choose(mode,1);
        verifyControls(false);
        btn("lookPresetOn")->click();
        QVERIFY(!num("shaperStrength")->isEnabled());
        btn("lookPresetOn")->click();
        verifyControls(false);
        btn("help-densityOffset")->click();
        auto *popup=qobject_cast<QDialog *>(QApplication::activeModalWidget());
        QVERIFY(popup);
        QVERIFY(popup->findChild<QLabel *>("paragraph")->text().contains("Choose Normalized"));
        popup->reject();
        choose(mode,2);
        verifyControls(true);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(frame.pixels,high);
        const Catalog catalog;
        auto *stock=item<QComboBox>("filmStock"),*paper=item<QComboBox>("filmPaper");
        choose(mode,0);
        choose(stock,catalog.stocks.indexOf("kp400_2016"));
        choose(paper,catalog.papers.indexOf("kodak_portra_endura"));
        verifyControls(true);
        choose(paper,catalog.papers.indexOf("kodak_2383"));
        verifyControls(true);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        w.reset();
    }

    void filmWorkspace() {
        QTemporaryDir dir;
        const auto file=dir.filePath("film-test.dng");
        const auto capture=qEnvironmentVariable("ORIGIN_FILM_DNG");
        QVERIFY(capture.isEmpty()?makeDng(file):stagePhoto(capture,file));
        w=std::make_unique<Window>();w->resize(1440,950);w->show();w->openFiles({file});
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto *inspector=w->findChild<Inspector *>();
        const auto &frame=inspector->displayedFrame();
        const QImage initial=frame.pixels;
        auto *temp=num("temp");
        auto *editor=item<CurveEditor>("curve");
        auto *master=btn("filmOn");
        auto *resetAll=btn("revert");
        auto y=[&](QWidget *control){return control->mapTo(inspector,QPoint()).y();};
        QVERIFY(!w->findChild<QComboBox *>("profile"));
        QVERIFY(resetAll->isVisible() && y(resetAll)<y(btn("conversion")));
        QVERIFY(master->isVisible() && y(item<QComboBox>("recovery"))<y(master));
        QVERIFY(y(master)<y(btn("adaptation")));
        snapshot("adjustFilmSwitch");
        master->click();
        btn("filmTab")->click();QTest::qWait(100);
        QVERIFY(resetAll->isVisible() && y(resetAll)<y(btn("adaptation")));
        QVERIFY(master->isVisible() && master->isChecked());
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QVERIFY(!btn("filmOn")->isChecked() && btn("printCurve")->isChecked());
        QVERIFY(!w->findChild<QPushButton *>("presentation"));
        QVERIFY(!w->findChild<QSlider *>("presentationGray"));
        QVERIFY(btn("lookPreset")->isChecked() && btn("preCat")->isChecked());
        QCOMPARE(num("preTemp")->value(),6000.);
        QCOMPARE(num("preTint")->value(),0.);
        QVERIFY(y(btn("preCat"))<y(btn("preCurve")));
        QVERIFY(item<QWidget>("lookPresetBody")->isAncestorOf(num("shaperStrength")));
        QCOMPARE(num("shaperStrength")->value(),.50);
        for(auto key:{"preCurve","trims"})QVERIFY(!btn(key)->isChecked());
        QVERIFY(!btn("conversion")->isVisible() && !btn("tone")->isVisible());
        QVERIFY(btn("adaptation")->isVisible() && btn("autoCurve")->isVisible() && btn("curves")->isVisible());
        auto *stock=item<QComboBox>("filmStock"),*paper=item<QComboBox>("filmPaper");
        QCOMPARE(stock->count(),17);QCOMPARE(paper->count(),4);
        QVERIFY(btn("adaptation")->mapTo(inspector,QPoint()).y() < btn("filmOn")->mapTo(inspector,QPoint()).y());
        QVERIFY(temp->mapTo(inspector,QPoint()).y() < btn("filmOn")->mapTo(inspector,QPoint()).y());
        QVERIFY(btn("filmOn")->mapTo(inspector,QPoint()).y() < btn("help-film")->mapTo(inspector,QPoint()).y());
        QVERIFY(btn("help-film")->mapTo(inspector,QPoint()).y() < stock->mapTo(inspector,QPoint()).y());
        for(auto key:{"filmEV","symmetricEV","blackOut"})QVERIFY(!w->findChild<QSlider *>(key));
        auto checkMaster=[&](bool on) {
            QCOMPARE(btn("filmOn")->isChecked(),on);
            QCOMPARE(stock->isEnabled(),on);QCOMPARE(paper->isEnabled(),on);
            QCOMPARE(num("printGamma")->isEnabled(),on);
            QCOMPARE(num("densityOffset")->isEnabled(),on);
            QCOMPARE(num("preTemp")->isEnabled(),on);
            QCOMPARE(num("preTint")->isEnabled(),on);
            QCOMPARE(num("shaperStrength")->isEnabled(),on);
            for(auto id:{"preCatOn","preCurveOn","printCurveOn","lookPresetOn","trimsOn"})
                QCOMPARE(btn(id)->isEnabled(),on);
            QVERIFY(temp->isEnabled() && editor->isEnabled() && btn("autoPerChannel")->isEnabled());
        };
        checkMaster(false);
        snapshot("filmDefault");
        QCOMPARE(initial,frame.pixels);
        btn("toggleFilm")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        checkMaster(true);
        QVERIFY(frame.pixels!=initial);
        QVERIFY(frame.metalFilm || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"));
        QVERIFY(frame.direct3dFilm || !qEnvironmentVariableIsSet("ORIGIN_REQUIRE_FILM_D3D12"));
        snapshot("filmActive");
        const auto printed=frame.pixels;
        for(auto *box:{stock,paper}) {
            box->setFocus(Qt::TabFocusReason);
            QTRY_VERIFY(box->hasFocus());
            const int start=box->currentIndex();
            const bool first=start==0;
            QSignalSpy changed(inspector,&Inspector::edited);
            QTest::keyClick(box,first?Qt::Key_Down:Qt::Key_Up);
            QCOMPARE(box->currentIndex(),start+(first?1:-1));
            QCOMPARE(changed.count(),1);
            QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
            QVERIFY(box->hasFocus());
            QVERIFY(frame.pixels!=printed);
            QTest::keyClick(box,first?Qt::Key_Up:Qt::Key_Down);
            QCOMPARE(box->currentIndex(),start);
            if(first)QTest::keyClick(box,Qt::Key_Up);
            QCOMPARE(changed.count(),2);
            QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
            QCOMPARE(frame.pixels,printed);
        }
        num("preTemp")->setValue(8350);num("preTint")->setValue(33);
        QTRY_VERIFY(w->ready());
        const auto adapted=frame.pixels;
        QVERIFY(adapted!=printed);
        QCOMPARE(temp->value(),6000.);
        btn("preCatOn")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame.pixels,printed);
        QVERIFY(!num("preTemp")->isEnabled() && temp->isEnabled());
        temp->setValue(8350);num("tint")->setValue(33);QTRY_VERIFY(w->ready());
        QVERIFY(frame.pixels!=adapted && frame.pixels!=printed);
        btn("reset-adaptation")->click();btn("preCatOn")->click();
        QTRY_VERIFY(w->ready());QCOMPARE(frame.pixels,adapted);
        btn("reset-preCat")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame.pixels,printed);
        num("shaperStrength")->setValue(.87);QTRY_VERIFY(w->ready());
        const auto shaped=frame.pixels;
        QVERIFY(shaped!=printed);
        btn("lookPresetOn")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame.pixels,printed);
        QVERIFY(!num("shaperStrength")->isEnabled() && num("preTemp")->isEnabled());
        btn("lookPresetOn")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame.pixels,shaped);
        btn("reset-lookPreset")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame.pixels,printed);
        num("printGamma")->setValue(.25);QTRY_VERIFY(w->ready());
        QVERIFY(frame.pixels!=printed);
        btn("printCurveOn")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame.pixels,printed);
        btn("printCurveOn")->click();
        btn("preCurve")->click();QTest::qWait(60);
        auto *pre=item<CurveEditor>("beforeCurve");
        pre->edited({{0,0},{.55,.61},{1,1}});
        QTRY_VERIFY(w->ready());
        snapshot("filmBefore");
        btn("preCurve")->click();
        btn("lookPreset")->click();btn("lookPreset")->click();
        auto choose=[](QComboBox *box,int i){box->setCurrentIndex(i);box->activated(i);};
        choose(stock,11);choose(paper,1);choose(item<QComboBox>("filmMode"),2);
        num("densityOffset")->setValue(.16);
        num("preTemp")->setValue(4850);num("preTint")->setValue(-14);
        num("shaperStrength")->setValue(.62);
        QTRY_VERIFY(w->ready());QTest::qWait(60);
        snapshot("filmLook");
        num("trimBlackR")->setValue(.123);
        btn("trimsOn")->click();
        QTRY_VERIFY(w->ready());
        const auto tuned=frame.pixels;
        btn("adjust")->click();
        QTRY_VERIFY(y(master)<y(btn("adaptation")));
        QVERIFY(master->isChecked());
        btn("toggleFilm")->click();
        btn("filmTab")->click();
        QTRY_VERIFY(w->ready());QCOMPARE(frame.pixels,initial);
        checkMaster(false);
        QVERIFY(!frame.metalFilm && !frame.direct3dFilm && !btn("trimsOn")->isChecked());
        btn("filmOn")->click();
        QTRY_VERIFY(w->ready());QCOMPARE(frame.pixels,tuned);
        checkMaster(true);
        QVERIFY(!btn("trimsOn")->isChecked() && !num("trimBlackR")->isEnabled());
        QCOMPARE(num("trimBlackR")->value(),.123);
        btn("trimsOn")->click();
        temp->setValue(6700);
        btn("autoPerChannel")->click();
        editor->edited({{0,0},{.47,.51},{1,1}});
        btn("adjust")->click();
        QCOMPARE(num("temp"),temp);QCOMPARE(temp->value(),6700.);
        QVERIFY(btn("autoPerChannel")->isChecked());QCOMPARE(item<CurveEditor>("curve"),editor);
        num("temp")->setValue(6600.);
        btn("filmTab")->click();QCOMPARE(temp->value(),6600.);
        QTRY_VERIFY(w->ready());
        const QImage expected=frame.pixels;
        w.reset();
        auto data=readSidecar(file)["settings"].toObject();
        QCOMPARE(data["filmStock"].toString(),"fp400h");
        QCOMPARE(data["filmPrint"].toString(),"kodak_2383");
        QCOMPARE(data["filmMode"].toInt(),2);
        QVERIFY(!data.contains("presentationOn") && !data.contains("presentationGray"));
        QVERIFY(data["preCatOn"].toBool());
        QCOMPARE(data["preTemp"].toDouble(),4850.);
        QCOMPARE(data["preTint"].toDouble(),-14.);
        QCOMPARE(data["temp"].toDouble(),6600.);
        QCOMPARE(data["shaperStrength"].toDouble(),.62);
        QCOMPARE(data["trimBlackR"].toDouble(),.123);
        QCOMPARE(data["preScene"].toArray()[0].toArray().size(),3);
        QCOMPARE(data["scene"].toArray()[0].toArray().size(),3);
        w=std::make_unique<Window>();w->resize(1440,950);w->show();w->openFiles({file});
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(btn("filmOn")->isVisible() && btn("filmOn")->isChecked());
        btn("filmTab")->click();QVERIFY(btn("filmOn")->isChecked());
        const auto &restored=w->findChild<Inspector *>()->displayedFrame();
        QCOMPARE(restored.pixels,expected);
        btn("revert")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(restored.pixels,initial);
        QVERIFY(!btn("filmOn")->isChecked() && !btn("autoPerChannel")->isChecked());
        btn("adjust")->click();
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QVERIFY(btn("filmOn")->isChecked());
        QCOMPARE(restored.pixels,expected);
        btn("filmTab")->click();
        btn("reset-film")->click();QVERIFY(!btn("filmOn")->isChecked());
        QCOMPARE(num("preTemp")->value(),6000.);
        QCOMPARE(num("preTint")->value(),0.);
        QCOMPARE(num("temp")->value(),6600.);
        QVERIFY(btn("autoPerChannel")->isChecked());
        btn("undo")->click();QVERIFY(btn("filmOn")->isChecked());
        QTRY_VERIFY(w->ready());
    }

    void skinMonitor() {
        w=std::make_unique<Window>(true);w->resize(1160,800);w->show();
        QTRY_VERIFY(w->ready());
        auto *viewer=item<ImageView>("viewer");
        auto *plot=item<QLabel>("plot");
        auto *monitor=btn("skinMonitor");
        QVERIFY(!monitor->isVisible() && !monitor->isChecked());
        btn("scope2")->click();QTest::qWait(40);
        QVERIFY(monitor->isVisible());
        const auto before=viewer->grab().toImage(),plain=plot->pixmap().toImage();
        auto png=scratch.filePath("skin-normal.png");
        auto other=scratch.filePath("skin-monitored.png");
        QString message;
        QVERIFY(w->save(png,false,&message));
        monitor->click();QTRY_VERIFY(w->ready());
        const auto tinted=viewer->grab().toImage();
        QVERIFY(tinted!=before && plot->pixmap().toImage()!=plain);
        QVERIFY(btn("skin")->isChecked() && !btn("undo")->isEnabled());
        QVERIFY(w->save(other,false,&message));
        QCOMPARE(QImage(png),QImage(other));
        QVERIFY(!QFile::exists(png+".edits.json") && !QFile::exists(other+".edits.json"));
        btn("skin")->click();QVERIFY(monitor->isChecked());
        QCOMPARE(viewer->grab().toImage(),tinted);
        btn("scopeDomain0")->click();QTRY_VERIFY(w->ready());
        QVERIFY(viewer->grab().toImage()!=tinted);
        btn("scopeDomain1")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(viewer->grab().toImage(),tinted);
        QTest::keyClick(w.get(),Qt::Key_Escape);
        QVERIFY(!monitor->isChecked());QCOMPARE(viewer->grab().toImage(),before);
        btn("clip")->click();monitor->click();QTRY_VERIFY(w->ready());
        QVERIFY(!btn("clip")->isChecked());
        btn("clip")->click();QVERIFY(!monitor->isChecked());
        btn("clip")->click();monitor->click();btn("scope0")->click();
        QTRY_VERIFY(w->ready());
        QVERIFY(!monitor->isChecked() && !monitor->isVisible());
        QCOMPARE(viewer->grab().toImage(),before);
    }

    void vectorFilter() {
        // Alternating chroma has a neutral local mean. Filtering the source
        // grid creates that neutral bin. Blurring the trace would not.
        Frame frame;
        frame.sampleColumns=16;
        for(int y=0;y<16;++y)for(int x=0;x<16;++x) {
            const float r=(x+y)%2?.8f:.2f;
            frame.samples.append({(x+.5f)/16,{.5f,.5f,r,0.f},{r,.5f,.5f,0.f}});
        }
        for(bool scene:{false,true}) {
            const auto unfiltered=vectorImage(frame,101,scene,1,false);
            const auto filtered=vectorImage(frame,101,scene,1,true);
            QCOMPARE(qAlpha(unfiltered.pixel(50,50)),0);
            QCOMPARE(qAlpha(filtered.pixel(50,50)),255);
            QCOMPARE(vectorImage(frame,101,scene,1,false),unfiltered);
        }
        frame.samples.resize(1);frame.sampleColumns=1;
        QCOMPARE(vectorImage(frame,101,false,1,true),vectorImage(frame,101,false,1,false));
    }

    void waveParity() {
        Frame f;
        f.sampleColumns=200;
        for(int y=0;y<80;++y)for(int x=0;x<200;++x)
            f.samples.append({(x+.5f)/200,{.5f,x/200.f,1.f,0.f},{x/200.f,y/80.f,.6f,.2f}});
        for(int mode=0;mode<3;++mode) {
            bool accelerated=false;
            auto actual=waveImage(f,{212,128},mode==2,mode,true,&accelerated);
            if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SCOPES_D3D12"))QVERIFY(accelerated);
            if(!mode)qInfo()<<"Waveform renderer"<<(accelerated?"GPU":"CPU");
            qputenv("ORIGIN_WAVEFORM_CPU","1");
            auto expected=waveImage(f,{212,128},mode==2,mode,true);
            qunsetenv("ORIGIN_WAVEFORM_CPU");
            int maxError=0;
            for(int y=0;y<128;++y)for(int x=0;x<212;++x) {
                auto a=actual.pixelColor(x,y),b=expected.pixelColor(x,y);
                maxError=std::max({maxError,std::abs(a.red()-b.red()),std::abs(a.green()-b.green()),std::abs(a.blue()-b.blue())});
            }
            QVERIFY2(maxError<4,qPrintable(QString::number(maxError)));
        }
    }

    void pastedRawThumbnails() {
        const auto source=qEnvironmentVariable("ORIGIN_TEST_FOLDER");
        if(source.isEmpty())QSKIP("Set ORIGIN_TEST_FOLDER for the DSC_5630 test.");
        QTemporaryDir folder;
        for(int i=0;i<3;++i)
            QVERIFY(stagePhoto(source+"/DSC_5630.NEF",folder.filePath(QString::number(i)+".NEF")));
        w=std::make_unique<Window>();w->show();w->openFolder(folder.path());
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        // Sample a broad region inside the image to tolerate different Fit
        // and thumbnail rasters while excluding the outline and edit dot.
        auto brightness=[&](int n){
            const auto im=btn("thumb"+QString::number(n))->grab().toImage();
            const auto patch=im.copy(im.width()/4,im.height()/4,im.width()/2,im.height()/2);
            return qGray(patch.scaled(1,1,Qt::IgnoreAspectRatio,Qt::SmoothTransformation).pixel(0,0));
        };
        const auto baseline=brightness(0);
        QTest::keyClick(w.get(),Qt::Key_A,Qt::ControlModifier);
        auto paste=[&](double ev){
            num("ev")->setValue(ev);
            QTest::keyClick(w.get(),Qt::Key_C,Qt::ControlModifier);
            QTest::keyClick(w.get(),Qt::Key_V,Qt::ControlModifier);
        };
        auto aligned=[&]{
            return std::abs(brightness(0)-brightness(1))<5 && std::abs(brightness(0)-brightness(2))<5;
        };
        paste(1.8);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(brightness(0)>baseline+10);
        QTRY_VERIFY_WITH_TIMEOUT(aligned(),15000);
        // Supersede a live batch, with both destinations in flight on multicore hosts.
        auto running=[&]{
            int count=0;
            for(auto *job:w->findChildren<QFutureWatcherBase *>(Qt::FindDirectChildrenOnly))
                count+=job->isRunning();
            return count;
        };
        const int expected=QThread::idealThreadCount()>2?2:1;
        paste(.6);
        QVERIFY(QTest::qWaitFor([&]{return running()>=expected;},5000));
        paste(-1.8);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(brightness(0)<baseline-10);
        QTRY_VERIFY_WITH_TIMEOUT(aligned(),15000);
        snapshot("pastedRaw");
        w.reset();
        w=std::make_unique<Window>();w->show();w->openFolder(folder.path());
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(num("ev")->value(),-1.8);
        QTRY_VERIFY_WITH_TIMEOUT(aligned(),15000);

        // Replace the folder while the same row numbers are rendering.
        QTemporaryDir other;
        for(int i=0;i<3;++i)QVERIFY(makeDng(other.filePath(QString::number(i)+".dng")));
        QTest::keyClick(w.get(),Qt::Key_A,Qt::ControlModifier);
        paste(2.);
        QVERIFY(QTest::qWaitFor([&]{return running()>=expected;},5000));
        w->openFolder(other.path());
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QTRY_VERIFY_WITH_TIMEOUT(w->findChildren<QFutureWatcherBase *>(Qt::FindDirectChildrenOnly).isEmpty(),15000);
        QVERIFY(aligned());
        QCOMPARE(num("ev")->value(),0.);
        w.reset();
    }

    void batchRaw() {
        QString folder=qEnvironmentVariable("ORIGIN_TEST_FOLDER");
        if(folder.isEmpty())QSKIP("Set ORIGIN_TEST_FOLDER for the DSC_5630 test.");
        auto source=folder;
        folder=scratch.filePath("batch");
        QVERIFY(QDir().mkpath(folder+"/_ldng"));
        // The exposure, WB sample and navigation below refer to this specific pair.
        // Keep the order stable as other shots are added to the source folder.
        for(const auto &file:{"DSC_5630.NEF","DSC_5776.NEF","_ldng/DSC_5630.dng","_ldng/DSC_5776.dng"})
            QVERIFY(stagePhoto(source+"/"+file,folder+"/"+file));
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        BatchDialogs dialogs;
        qApp->installEventFilter(&dialogs);
        w->openFolder(folder);
        qApp->removeEventFilter(&dialogs);
        QVERIFY(dialogs.shown<=1);
        if(dialogs.shown)QCOMPARE(dialogs.maximum,item<QLabel>("count")->text().section('/',1).trimmed().toInt());
        qInfo()<<"Batch progress dialogs"<<dialogs.shown<<"for"<<dialogs.maximum<<"files";
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(btn("filename")->text(),"DSC_5630.NEF");
        auto *capture=item<QLabel>("capture");
        const QString expected="Nikon D3500 · 1/320 s · f/9 · ISO 100";
        QCOMPARE(capture->text().simplified(),expected);
        btn("scope1")->click();QVERIFY(btn("lowPass")->isChecked());
        QTest::qWait(100);snapshot("wave");
        auto *plot=item<QLabel>("plot");
        btn("expandWaveform")->click();
        auto *large=item<QLabel>("waveformWindow");
        QTRY_VERIFY(large->isVisible());
        large->resize(1230,880);QTest::qWait(80);
        auto dir=qEnvironmentVariable("ORIGIN_TEST_SHOTS");
        if(!dir.isEmpty())QVERIFY(large->grab().save(dir+"/large.png"));
        auto filtered=plot->pixmap().toImage();
        btn("lowPass")->click();
        QVERIFY(plot->pixmap().toImage()!=filtered);
        if(!dir.isEmpty())QVERIFY(large->grab().save(dir+"/unfiltered.png"));
        const auto separate=large->pixmap().toImage();
        btn("scope2")->click();
        QVERIFY(btn("vectorLowPass")->isChecked());
        snapshot("vectors");
        const auto smooth=plot->pixmap().toImage();
        auto *monitor=btn("skinMonitor");
        auto *photo=item<ImageView>("viewer");
        const auto normal=photo->grab().toImage();
        const auto thumb=btn("thumb0")->grab().toImage();
        monitor->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        const auto monitored=photo->grab().toImage();
        QVERIFY(monitored!=normal && plot->pixmap().toImage()!=smooth);
        QVERIFY(!btn("undo")->isEnabled());
        QCOMPARE(btn("thumb0")->grab().toImage(),thumb);
        QCOMPARE(large->pixmap().toImage(),separate);
        snapshot("skinDisplay");
        btn("scopeDomain0")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(photo->grab().toImage()!=monitored);
        snapshot("skinScene");
        btn("scopeDomain1")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(photo->grab().toImage(),monitored);
        monitor->click();QTRY_VERIFY(w->ready());
        QCOMPARE(photo->grab().toImage(),normal);
        QCOMPARE(plot->pixmap().toImage(),smooth);
        QVERIFY(!QFileInfo::exists(folder+"/DSC_5630.NEF.origin.json"));
        btn("vectorLowPass")->click();
        QVERIFY(smooth!=plot->pixmap().toImage());
        snapshot("vectorsUnfiltered");
        QCOMPARE(large->pixmap().toImage(),separate);
        btn("vectorLowPass")->click();
        btn("scope1")->click();QVERIFY(!btn("lowPass")->isChecked());
        large->close();
        btn("scope0")->click();
        auto *viewer=item<ImageView>("viewer");
        auto *wb=item<Segments>("wbMode");
        QCOMPARE(wb->index(),0);
        QCOMPARE(btn("sampler")->text(),"Pick");
        num("temp")->setValue(6300);num("tint")->setValue(-4);
        QTest::keyClick(w.get(),Qt::Key_W);
        QVERIFY(btn("sampler")->isChecked());
        QTest::mouseClick(viewer,Qt::LeftButton,{},viewer->rect().center());
        QVERIFY(btn("hand")->isChecked());
        QCOMPARE(btn("sampler")->text(),"Sampled");
        QCOMPARE(item<LightGrid>("swatches")->accessibleName(),"Light presets, Sun-50");
        QCOMPARE(item<Segments>("wbMode")->index(),2);
        QCOMPARE(num("temp")->value(),6300.);QCOMPARE(num("tint")->value(),-4.);
        const auto gains=btn("sampler")->toolTip();
        QVERIFY(gains.startsWith("Sampled RGB gains"));
        auto *grid=item<LightGrid>("swatches");
        QTest::mouseClick(grid,Qt::LeftButton,{},QPoint(grid->width()/2,15));
        QCOMPARE(grid->accessibleName(),"Light presets, Shade-clear-111");
        QCOMPARE(wb->index(),2);QCOMPARE(btn("sampler")->toolTip(),gains);
        wb->option(0)->click();QCOMPARE(wb->index(),0);
        QTest::keyClick(w.get(),Qt::Key_W);
        QCOMPARE(btn("sampler")->text(),"Picking…");
        QTest::keyClick(w.get(),Qt::Key_Escape);
        QCOMPARE(wb->index(),0);
        wb->option(2)->click();
        QVERIFY(btn("hand")->isChecked());
        QCOMPARE(wb->index(),2);QCOMPARE(btn("sampler")->toolTip(),gains);
        wb->option(2)->click();QVERIFY(!btn("hand")->isChecked());
        wb->option(2)->click();QVERIFY(btn("hand")->isChecked());
        QCOMPARE(wb->index(),2);QCOMPARE(btn("sampler")->toolTip(),gains);
        btn("reset-conversion")->click();
        QCOMPARE(wb->index(),0);QCOMPARE(btn("sampler")->text(),"Pick");
        QCOMPARE(num("temp")->value(),6300.);
        btn("undo")->click();QCOMPARE(btn("sampler")->toolTip(),gains);
        QTest::mouseClick(grid,Qt::LeftButton,{},QPoint(grid->width()*3/10,15));
        btn("reset-adaptation")->click();
        auto *recovery=item<QComboBox>("recovery");
        QCOMPARE(recovery->currentText(),"Guided");
        recovery->textActivated("Conservative");
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(recovery->currentText(),"Conservative");
        w->openFolder(folder+"/_ldng");QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        snapshot("linear");
        QCOMPARE(capture->text().simplified(),expected);
        w->resize(940,700);QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        snapshot("captureCompact");
        QCOMPARE(capture->text().simplified(),expected);
        QVERIFY(capture->width()>=capture->fontMetrics().horizontalAdvance(capture->text()));
        w->resize(1440,950);QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto *view=item<ImageView>("viewer");
        QVERIFY(std::abs(view->bounds().width()/view->bounds().height()-1.5)<.0001);
        QVERIFY(!w->findChild<QComboBox *>("framing"));
        btn("crop")->click();
        auto *crop=item<QComboBox>("cropAspect");
        crop->setCurrentText("1:1");
        btn("geometryDone")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(view->nativePixels().width(),view->nativePixels().height());
        btn("next")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(btn("filename")->text(),"DSC_5776.dng");
        btn("prev")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(crop->currentText(),"1:1");
        btn("equalizer")->click();
        num("subSat")->setValue(22);num("addSat")->setValue(-8);
        num("eq005")->setValue(28);num("eq1")->setValue(15);num("eq055")->setValue(-5);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        snapshot("equalizer");
        w.reset();
        w=std::make_unique<Window>();w->show();
        w->restoreFolder();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(item<ImageView>("viewer")->nativePixels().width(),item<ImageView>("viewer")->nativePixels().height());
        QCOMPARE(num("subSat")->value(),22.);
        QCOMPARE(num("eq1")->value(),15.);
        w->openFolder(folder);QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(item<QComboBox>("recovery")->currentText(),"Conservative");
        QCOMPARE(btn("sampler")->toolTip(),gains);
    }

    void olympusFolders() {
        const QString source=qEnvironmentVariable("ORIGIN_OLYMPUS_FOLDER");
        if(source.isEmpty())QSKIP("Supply an Olympus capture folder and its _ldng exports");
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath("_ldng")));
        const auto originals=QDir(source).entryList({"*.ORF"},QDir::Files);
        QVERIFY(!originals.isEmpty());
        QString example;
        for(const auto &name:originals) {
            const auto base=QFileInfo(name).completeBaseName();
            const auto dng="_ldng/"+base+".dng";
            QVERIFY(stagePhoto(source+"/"+name,dir.filePath(name)));
            QVERIFY(stagePhoto(source+"/"+dng,dir.filePath(dng)));
            for(const auto &suffix:{".JPG",".tif",".png",".HEIC"})
                QVERIFY(QFile(dir.filePath(base+suffix)).open(QIODevice::WriteOnly));
            auto edits=dng+".origin.json";
            if(QFileInfo::exists(source+"/"+edits))example=dng;
        }
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        const auto count=QString("01 / %1").arg(originals.size());
        auto *light=item<QComboBox>("family");
        for(auto folder:{dir.path(),dir.filePath("_ldng")}) {
            w->openFolder(folder);
            QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
            QCOMPARE(item<QLabel>("count")->text(),count);
            QVERIFY(item<QLabel>("capture")->text().startsWith("Olympus Stylus 1"));
            QCOMPARE(light->currentText(),"Measured daylight");
            QVERIFY(light->isEnabled());
            QCOMPARE(light->count(),6);
            QCOMPARE(item<Segments>("wbMode")->index(),0);
            snapshot(folder==dir.path()?"kldORF":"kldDng");
        }
        if(!example.isEmpty()) {
            // The first file in the real folder may already have a sampled
            // WB. Check fresh defaults above, then restore a separate edit.
            w.reset();
            auto file=dir.filePath(example);
            QVERIFY(QFile::copy(source+"/"+example+".origin.json",file+".origin.json"));
            w=std::make_unique<Window>();w->resize(1440,950);w->show();
            light=item<QComboBox>("family");
            auto record=readSidecar(file);
            auto saved=record["settings"].toObject();
            w->openFiles({file});QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
            QCOMPARE(btn("filename")->text(),QFileInfo(file).fileName());
            QVERIFY(item<QLabel>("capture")->text().startsWith("Olympus Stylus 1"));
            QVERIFY(light->isEnabled());
            if(saved["wbMode"]=="sampled")QCOMPARE(item<Segments>("wbMode")->index(),2);
            QCOMPARE(num("temp")->value(),saved["temp"].toDouble());
            QCOMPARE(num("place")->value(),saved["place"].toDouble());
            QCOMPARE(item<QComboBox>("recovery")->currentText(),saved["recovery"].toString());
            snapshot("kldEdit");
            w.reset();
            QCOMPARE(readSidecar(file),record);
        }
    }

    void profiledXz2() {
        const auto path=qEnvironmentVariable("ORIGIN_XZ2_TEST");
        if(path.isEmpty())QSKIP("Supply an XZ-2 ORF");
        QTemporaryDir dir;
        auto alias=dir.filePath("test.orf");
        QVERIFY(stagePhoto(path,alias));
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        QFileOpenEvent finder(alias);
        QApplication::sendEvent(qApp,&finder);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(item<QLabel>("capture")->text().startsWith("Olympus XZ-2"));
        QCOMPARE(item<QComboBox>("family")->currentText(),"Measured daylight");
        QCOMPARE(item<Segments>("wbMode")->index(),0);
        QVERIFY(item<QComboBox>("family")->isEnabled());
        if(QFileInfo(path).fileName()=="P8221257.ORF")
            QCOMPARE(item<QLabel>("capture")->text().simplified(),"Olympus XZ-2 · 1/800 s · f/2.8 · ISO 100");
        snapshot("xz2");
        auto *scroll=item<QScrollArea>("controls");
        scroll->verticalScrollBar()->setValue(item<QWidget>("localToneBody")->y()-45);
        num("shadowAmount")->setValue(.8);
        num("highlightAmount")->setValue(-.8);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        snapshot("localTone");
        auto view=[&]{return item<ImageView>("viewer")->grab().toImage();};
        const auto b=view();
        QCOMPARE(num("highlightAmount")->value(),-.8);
        num("shadowWidth")->setValue(6.5);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(view()!=b);
        QTest::keyClick(w.get(),Qt::Key_1,Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(!view().isNull());
        QTest::keyClick(w.get(),Qt::Key_0,Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        btn("reset-highlight")->click();
        QCOMPARE(num("shadowAmount")->value(),.8);
        w.reset();
    }

    void autoCurvesAndPan() {
        const auto path=qEnvironmentVariable("ORIGIN_D3500_TEST");
        if(path.isEmpty())QSKIP("Supply the D3500 chart");
        QTemporaryDir dir;
        auto file=dir.filePath(QFileInfo(path).fileName());
        QVERIFY(stagePhoto(path,file));
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        w->openFiles({file});
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto *view=item<ImageView>("viewer");
        btn("filename")->click();
        auto backend=[&]{return item<QLabel>("photoMetadata")->text();};
        QVERIFY(backend().contains("Preview renderer") && !backend().contains("%31"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"))QVERIFY(backend().contains("Metal"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_D3D12"))QVERIFY(backend().contains("Direct3D 12"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_D3D12"))QVERIFY(backend().contains("Direct3D 12 · camera"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_D3D12"))QVERIFY(backend().contains("Reconstruction · Direct3D 12"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_METAL"))QVERIFY(backend().contains("Metal · camera"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_METAL"))QVERIFY(backend().contains("Reconstruction · Metal"));
        if(qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU"))QVERIFY(backend().contains("CPU"));
        const double dpr=view->devicePixelRatioF();
        QCOMPARE(view->fitPixels(),QSize(qCeil(view->bounds().width()*dpr),qCeil(view->bounds().height()*dpr)));
        auto png=dir.filePath("whole.png");
        QString message;
        QVERIFY(w->save(png,false,&message));
        QCOMPARE(QImageReader(png).size(),QSize(6000,4000));
        btn("curves")->click();
        btn("curveDomain1")->click();
        const auto original=view->grab().toImage();
        auto *stretch=btn("autoPerChannel"),*colors=btn("autoDarkLight");
        QVERIFY(!stretch->isChecked() && !colors->isChecked());
        stretch->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        const auto first=view->grab().toImage();
        QVERIFY(stretch->isChecked() && !colors->isChecked() && original!=first);
        colors->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(!stretch->isChecked() && colors->isChecked() && first!=view->grab().toImage());
        QVERIFY(!w->findChild<QLabel *>("autoEndpoints"));
        auto measured=[&]{return w->findChild<Inspector *>()->displayedFrame().levels.json();};
        const auto levels=measured();
        QVERIFY(!levels.isEmpty());
        snapshot("autoCurves");
        btn("autoCurveOn")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(colors->isChecked() && !colors->isEnabled());
        QVERIFY(!backend().contains("Auto Curves"));
        QCOMPARE(view->grab().toImage(),original);
        btn("autoCurveOn")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(measured(),levels);
        // Switch away and back before the worker commits the first edit.
        stretch->click();colors->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(measured(),levels);
        colors->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(view->grab().toImage(),original);
        btn("undo")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(colors->isChecked() && !stretch->isChecked());
        btn("actual")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto before=view->visiblePixels();
        QCOMPARE(before.raster,QSize(6000,4000));
        QVERIFY(before.area.width()<6000 && before.area.height()<4000);
        auto center=view->rect().center();
        QTest::mousePress(view,Qt::LeftButton,{},center);
        QTest::mouseMove(view,center+QPoint(201,135));
        QTest::mouseRelease(view,Qt::LeftButton,{},center+QPoint(201,135));
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(before.area!=view->visiblePixels().area);
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_METAL"))QVERIFY(backend().contains("Metal"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_D3D12"))QVERIFY(backend().contains("Direct3D 12"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_D3D12"))QVERIFY(backend().contains("Direct3D 12 · camera"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_D3D12"))QVERIFY(backend().contains("Reconstruction · Direct3D 12"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_CAMERA_METAL"))QVERIFY(backend().contains("Metal · camera"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_METAL"))QVERIFY(backend().contains("Reconstruction · Metal"));
        QCOMPARE(measured(),levels);
        QTest::keyClick(w.get(),Qt::Key_2,Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(view->visiblePixels().raster,QSize(3000,2000));
        auto half=dir.filePath("half.png");
        QVERIFY2(w->save(half,false,&message),qPrintable(message));
        QCOMPARE(QImageReader(half).size(),QSize(6000,4000));
        QCOMPARE(measured(),levels);
        btn("fit")->click();w->resize(1080,735);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(measured(),levels);
        auto small=dir.filePath("small.png");
        QVERIFY(w->save(small,false,&message));
        QCOMPARE(QImageReader(small).size(),QSize(6000,4000));
        snapshot("autoCompact");
        w.reset();
        QCOMPARE(readSidecar(file)["settings"].toObject()["autoCurve"].toString(),"dark-light");
    }

    void mixedCameras() {
        const QString folder=qEnvironmentVariable("ORIGIN_OS1_TEST");
        const QString nikon=qEnvironmentVariable("ORIGIN_D3500_TEST");
        if(folder.isEmpty() || nikon.isEmpty())QSKIP("Supply D3500 and Stylus fixtures");
        QTemporaryDir dir;
        QVERIFY(stagePhoto(nikon,dir.filePath("1.dng")));
        QVERIFY(stagePhoto(folder+"/can-1.ORF",dir.filePath("2.ORF")));
        QVERIFY(stagePhoto(folder+"/can-1_ldng.dng",dir.filePath("3.dng")));
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        w->openFolder(dir.path());QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(item<QLabel>("count")->text(),"01 / 3");
        auto *wb=item<Segments>("wbMode");
        auto *family=item<QComboBox>("family");
        auto *viewer=item<ImageView>("viewer");
        auto pick=[&]{
            btn("sampler")->click();
            QTest::mouseClick(viewer,Qt::LeftButton,{},viewer->rect().center());
        };
        pick();QCOMPARE(wb->index(),2);
        family->textActivated("Honeycomb 4690 K");
        num("ev")->setValue(.75);
        QTest::keyClick(w.get(),Qt::Key_C,Qt::ControlModifier);
        btn("next")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(item<QLabel>("capture")->text().startsWith("Olympus Stylus 1"));
        QCOMPARE(family->findText("Honeycomb 4690 K"),-1);
        QTest::keyClick(w.get(),Qt::Key_V,Qt::ControlModifier);
        QCOMPARE(num("ev")->value(),.75);
        QCOMPARE(wb->index(),0);QCOMPARE(btn("sampler")->text(),"Pick");
        QCOMPARE(family->currentText(),"Measured daylight");
        pick();QCOMPARE(wb->index(),2);
        const auto sample=btn("sampler")->toolTip();
        QTest::keyClick(w.get(),Qt::Key_C,Qt::ControlModifier);
        btn("next")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QTest::keyClick(w.get(),Qt::Key_V,Qt::ControlModifier);
        QCOMPARE(wb->index(),2);QCOMPARE(btn("sampler")->toolTip(),sample);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        snapshot("stylusSample");
        w.reset();
    }

    void rawWindow() {
        const QString path=qEnvironmentVariable("ORIGIN_D3500_TEST");
        if(path.isEmpty())QSKIP("Set ORIGIN_D3500_DIR to exercise the RAW window");
        w=std::make_unique<Window>(true);w->resize(1440,950);w->show();
        auto alias=scratch.filePath("DSC_9435.dng");
        QVERIFY(stagePhoto(path,alias));
        w->openFiles({alias});
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto *family=item<QComboBox>("family");
        QCOMPARE(family->currentText(),"Measured daylight");
        QCOMPARE(item<LightGrid>("swatches")->accessibleName(),"Light presets, Sun-50");
        QVERIFY(!w->findChild<QComboBox *>("profile"));
        QVERIFY(item<QComboBox>("recovery")->isEnabled());
        auto *view=item<ImageView>("viewer");
        auto initial=view->grab().toImage();
        QCOMPARE(item<QComboBox>("recovery")->currentText(),"Guided");
        QCOMPARE(item<QLabel>("capture")->text().simplified(),"Nikon D3500 · 1.6 s · f/8 · ISO 100");
        snapshot("rawWindow");
        QTest::mouseClick(btn("filename"),Qt::LeftButton);
        auto *metadataDialog=item<QDialog>("photoInfo");
        QVERIFY(item<QLabel>("photoMetadata")->text().contains("DSC_9435.dng"));
        QTest::mouseMove(view,view->rect().center());
        QTRY_VERIFY(item<QLabel>("pixel")->text().contains("Camera RGB"));
        if(auto dir=qEnvironmentVariable("ORIGIN_TEST_SHOTS");!dir.isEmpty())
            QVERIFY(metadataDialog->grab().save(dir+"/metadata.png"));
        metadataDialog->close();
        family->textActivated("Planckian");
        num("cct")->setValue(4600);
        QCOMPARE(num("cct")->value(),4600.);
        num("rawTint")->setValue(5);
        family->textActivated("Fluorescent");
        family->textActivated("D50");
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(view->grab().toImage()!=initial);
        btn("revert")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(view->grab().toImage(),initial);
        num("place")->setValue(1.);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(view->grab().toImage()!=initial);
        QTest::mousePress(btn("compare"),Qt::LeftButton);
        QCOMPARE(view->grab().toImage(),initial);
        QTest::mouseRelease(btn("compare"),Qt::LeftButton);
        btn("revert")->click();btn("actual")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),20000);
        QCOMPARE(view->bounds().width()*view->devicePixelRatioF(),6000.);
        QTemporaryDir tmp;
        QString error;
        QVERIFY(w->save(tmp.filePath("recipe.json"),true,&error));
        QFile file(tmp.filePath("recipe.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto info=QJsonDocument::fromJson(file.readAll()).object()["raw"].toObject();
        QCOMPARE(info["illuminant"].toString(),"Sun-50");
        QVERIFY(info["m13Calibrated"].toBool());
        QCOMPARE(info["sensorClipped"].toInt(),0);
        btn("fit")->click();btn("prev")->click();
        QTRY_VERIFY(w->ready());
        QVERIFY(!w->findChild<QComboBox *>("profile"));
        QCOMPARE(family->count(),6);
    }
    void geometryCursor() {
        w=std::make_unique<Window>(true);
        w->resize(1000,720);w->show();
        QTRY_VERIFY(w->ready());
        auto *view=item<ImageView>("viewer");
        btn("perspective")->click();
        QTRY_VERIFY(w->ready());
        QTRY_VERIFY(w->windowHandle()->isExposed());
        QSignalSpy edits(view,&ImageView::geometryEdited);
        const auto source=w->findChild<Inspector *>()->displayedFrame().pixels.size();
        const auto bounds=view->bounds();
        auto at=[&](double x,double y) {
            return view->mapTo(w.get(),(bounds.topLeft()+QPointF(bounds.width()*x,bounds.height()*y)).toPoint());
        };
        auto *win=w->windowHandle();
        auto drag=[&](QPoint a,QPoint b) {
            QTest::mouseMove(win,a);
            QTest::mousePress(win,Qt::LeftButton,{},a);
            QTest::mouseMove(win,(a+b)/2);
            QTest::mouseMove(win,b);
            QTest::mouseRelease(win,Qt::LeftButton,{},b);
        };
        // Send moves through the window, including hover events between drags.
        // Press/release alone misses Cocoa's conversion of a bitmap cursor.
        auto hover=[&](QPoint p) {
            QTest::mouseMove(win,p);
            QCoreApplication::processEvents();
        };
        for(bool secondVertical:{true,false}) {
            qInfo()<<"Drawing first vertical";
            drag(at(.28,.15),at(.22,.85));
            qInfo()<<"Crossing first vertical";
            hover(at(.25,.50));
            QCOMPARE(view->cursor().shape(),Qt::OpenHandCursor);
            hover(at(.22,.85));
            hover(at(.48,.37));
            QCOMPARE(view->cursor().shape(),Qt::CrossCursor);
            qInfo()<<"Drawing second guide"<<secondVertical;
            if(secondVertical)drag(at(.72,.15),at(.78,.85));
            else drag(at(.12,.50),at(.88,.50));
            QCOMPARE(item<QLabel>("geometryStatus")->text(),secondVertical?"Vertical":"Horizon  +  1 vertical pending");
            const auto saved=edits.last().first().value<Geometry>();
            auto over=[&](QPointF position){
                return view->mapTo(w.get(),landmark(view,saved,source,position));
            };
            for(int i=0;i<12;i++) {
                hover(at(.48,.37));
                hover(over({.25,.50}));
                hover(over({.75,.50}));
                QCOMPARE(view->cursor().shape(),Qt::OpenHandCursor);
                hover(over({.28,.15}));
            }
            btn("geometryPreview")->click();QTRY_VERIFY(w->ready());
            btn("geometryPreview")->click();QTRY_VERIFY(w->ready());
            btn("resetPerspective")->click();
        }
        btn("crop")->click();
        QTRY_VERIFY(w->ready());
        drag(at(.14,.16),at(.86,.84));
        hover(at(.5,.5));
        QCOMPARE(view->cursor().shape(),Qt::OpenHandCursor);
        for(double x:{.14,.5,.86})for(double y:{.16,.5,.84}) {
            qInfo()<<"Crop cursor"<<x<<y;
            hover(at(x,y));
        }
        w.reset();
    }

    void perspectiveOnRelease() {
        w=std::make_unique<Window>(true);
        w->resize(1200,820);w->show();
        QTRY_VERIFY(w->ready());
        auto *view=item<ImageView>("viewer");
        btn("perspective")->click();
        QTRY_VERIFY(w->ready());
        QTRY_VERIFY(w->windowHandle()->isExposed());
        QCoreApplication::processEvents();
        auto *win=w->windowHandle();
        QSignalSpy edits(view,&ImageView::geometryEdited);
        const auto source=w->findChild<Inspector *>()->displayedFrame().pixels.size();
        auto at=[&](QPointF pt){return view->mapTo(w.get(),landmark(view,{},source,pt));};
        auto start=[&](QPoint p){QTest::mousePress(win,Qt::LeftButton,{},p);};
        auto move=[&](QPoint p){QTest::mouseMove(win,p);};
        auto stop=[&](QPoint p){QTest::mouseRelease(win,Qt::LeftButton,{},p);};
        // Check a patch clear of the overlay separately from the whole
        // viewer. The guide must move immediately and the photo only on release.
        const auto patch=QRect(landmark(view,{},source,{.44,.60}),QSize(58,45));
        auto pixels=[&]{return view->grab(patch).toImage();};
        const auto original=pixels();
        start(at({.11,.22}));
        move(at({.84,.30}));
        const auto withGuide=view->grab().toImage();
        QCOMPARE(pixels(),original);
        QCOMPARE(item<QLabel>("geometryStatus")->text(),"Horizon");
        move(at({.84,.38}));
        QVERIFY(view->grab().toImage()!=withGuide);
        QCOMPARE(pixels(),original);
        QCOMPARE(edits.count(),0);
        QTest::keyClick(w.get(),Qt::Key_Escape);
        stop(at({.84,.38}));
        QCOMPARE(edits.count(),0);
        QCOMPARE(pixels(),original);
        QVERIFY(btn("perspective")->isChecked());

        start(at({.11,.22}));move(at({.84,.30}));
        QCOMPARE(pixels(),original);
        stop(at({.84,.30}));
        QVERIFY(pixels()!=original);
        QCOMPARE(edits.count(),1);
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(pixels(),original);
        edits.clear();

        start(at({.31,.19}));stop(at({.21,.81}));
        QCOMPARE(pixels(),original);
        start(at({.70,.19}));move(at({.76,.81}));
        QCOMPARE(pixels(),original);
        QCOMPARE(edits.count(),1);
        QCOMPARE(item<QLabel>("geometryStatus")->text(),"Vertical");
        QVERIFY(!btn("geometryPreview")->isChecked());
        snapshot("verticalDragging");
        stop(at({.76,.81}));
        const auto aligned=pixels();
        QVERIFY(aligned!=original);
        snapshot("verticalReleased");
        QCOMPARE(edits.count(),2);
        auto saved=edits.last().first().value<Geometry>();
        const auto target=[&](QPointF pt){return view->mapTo(w.get(),landmark(view,saved,source,pt));};
        auto end=target(saved.guides[1].b);
        auto next=end-QPoint(22,6);
        start(end);move(next);
        QCOMPARE(pixels(),aligned);
        QCOMPARE(edits.count(),2);
        QTest::keyClick(w.get(),Qt::Key_Escape);
        stop(next);
        QCOMPARE(pixels(),aligned);
        QCOMPARE(edits.count(),2);
        start(end);move(next);
        QCOMPARE(pixels(),aligned);
        stop(next);
        QCOMPARE(edits.count(),3);
        const auto adjusted=pixels();
        QVERIFY(adjusted!=aligned);
        saved=edits.last().first().value<Geometry>();
        QCOMPARE(saved.guides.size(),2);
        auto mid=target((saved.guides[1].a+saved.guides[1].b)*.5);
        start(mid);move(mid-QPoint(38,0));
        QCOMPARE(pixels(),adjusted);
        QCOMPARE(edits.count(),3);
        stop(mid-QPoint(38,0));
        QCOMPARE(edits.count(),4);
        QVERIFY(pixels()!=adjusted);
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(pixels(),adjusted);
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(pixels(),aligned);
        btn("resetPerspective")->click();
        QCOMPARE(pixels(),original);
        w.reset();
    }

    void geometryTools() {
        w=std::make_unique<Window>(true);
        w->resize(940,630);w->show();
        QTRY_VERIFY(w->ready());
        auto *view=item<ImageView>("viewer");
        auto *ratio=item<QComboBox>("cropAspect");
        auto *preview=btn("geometryPreview");
        auto *status=item<QLabel>("geometryStatus");
        auto frame=[&]{return w->findChild<Inspector *>()->displayedFrame().pixels;};
        auto point=[&](double x,double y) {
            auto r=view->bounds();
            return (r.topLeft()+QPointF(x*r.width(),y*r.height())).toPoint();
        };
        auto drag=[&](QPoint a,QPoint b) {
            QTest::mousePress(view,Qt::LeftButton,{},a);
            QTest::mouseMove(view,b);
            QTest::mouseRelease(view,Qt::LeftButton,{},b);
        };
        auto image=frame();
        btn("crop")->click();
        QTRY_VERIFY(ratio->isVisible() && w->ready());
        QCOMPARE(ratio->count(),12);
        for(int i=0;i<ratio->count();++i)QCOMPARE(ratio->itemText(i),Geometry::aspects().at(i));
        QVERIFY(!btn("hand")->isChecked());
        QSignalSpy edits(view,&ImageView::geometryEdited);
        drag(point(.15,.17),point(.75,.85));
        QCOMPARE(edits.count(),1);
        auto crop=edits.last().first().value<Geometry>().crop;
        QVERIFY(std::abs(crop.width()-.6)<.01);
        drag(point(.5,.5),point(.6,.5));
        QCOMPARE(edits.count(),2);
        QVERIFY(edits.last().first().value<Geometry>().crop.x()>crop.x()+.09);
        ratio->setCurrentText("3:2");
        QTest::qWait(40);
        snapshot("cropCompact");
        QVERIFY(status->x()>ratio->geometry().right());
        QVERIFY(status->width()>status->fontMetrics().horizontalAdvance(status->text()));
        preview->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame().width()*2,frame().height()*3);
        preview->click();QTRY_VERIFY(w->ready());
        btn("resetCrop")->click();
        QCOMPARE(ratio->currentText(),"free");
        QCOMPARE(frame(),image);
        ratio->setCurrentText("1:1");
        drag(point(.5+.5*image.height()/image.width(),.5),point(.67,.5));
        auto square=edits.last().first().value<Geometry>().pixels(image.size());
        QCOMPARE(square.width(),square.height());
        btn("crop")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame().size(),square.size());
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QVERIFY(frame().width()>square.width());
        btn("redo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame().size(),square.size());

        btn("perspective")->click();QTRY_VERIFY(w->ready());
        QVERIFY(!ratio->isVisible());
        QCOMPARE(frame(),image);
        QTest::mouseMove(view,point(.45,.45));
        QCOMPARE(view->cursor().shape(),Qt::CrossCursor);
        drag(point(.12,.26),point(.83,.32));
        QCOMPARE(status->text(),"Horizon");
        preview->click();QTRY_VERIFY(w->ready());
        QCOMPARE(frame().size(),square.size());
        QVERIFY(frame()!=image.copy(square));
        preview->click();QTRY_VERIFY(w->ready());
        auto onPhoto=[&](QPointF position) {
            return landmark(view,edits.last().first().value<Geometry>(),image.size(),position);
        };
        drag(onPhoto({.12,.26}),onPhoto({.14,.2}));
        QVERIFY(edits.last().first().value<Geometry>().guides[0].a.y()<.21);
        drag(onPhoto({.485,.26}),onPhoto({.485,.36}));
        auto g=edits.last().first().value<Geometry>();
        QVERIFY(g.guides[0].a.y()>.29 && g.guides[0].b.y()>.41);
        auto menu=[&](QPoint pos,QString text){
            QTest::mouseClick(view,Qt::RightButton,{},pos);
            auto *popup=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(popup);
            for(auto *action:popup->actions())if(action->text()==text) {
                QVERIFY(action->isEnabled());action->trigger();popup->close();return;
            }
            QFAIL("Guide action missing");
        };
        menu(onPhoto({.485,.36}),"Vertical");
        QCOMPARE(status->text(),"Draw a second vertical guide");
        menu(onPhoto({.485,.36}),"Horizontal");
        QCOMPARE(status->text(),"Horizon");
        menu(onPhoto({.485,.36}),"Delete");
        QVERIFY(!preview->isEnabled());
        drag(point(.26,.08),point(.18,.9));
        QVERIFY(!preview->isEnabled());
        drag(point(.72,.08),point(.79,.9));
        QCOMPARE(status->text(),"Vertical");
        drag(onPhoto({.12,.2}),onPhoto({.86,.26}));
        QCOMPARE(status->text(),"Vertical  +  Horizon");
        drag(onPhoto({.07,.77}),onPhoto({.92,.74}));
        QCOMPARE(status->text(),"Vertical  +  Horizontal");
        QTest::qWait(40);
        snapshot("guidesCompact");
        btn("geometryDone")->click();QTRY_VERIFY(w->ready());
        QVERIFY(!btn("perspective")->isChecked() && btn("hand")->isChecked());
        QCOMPARE(frame().size(),square.size());
        w->resize(1440,950);
        btn("perspective")->click();QTRY_VERIFY(w->ready());
        snapshot("perspective");
        btn("resetPerspective")->click();
        QVERIFY(!preview->isEnabled());
        btn("crop")->click();QTRY_VERIFY(w->ready());
        QVERIFY(!btn("perspective")->isChecked());
        QCOMPARE(ratio->currentText(),"1:1");
        snapshot("crop");
        btn("resetCrop")->click();
        QTest::keyClick(w.get(),Qt::Key_Escape);
        QTRY_VERIFY(w->ready());
        QCOMPARE(frame(),image);
        w.reset();
    }

    void photoOutputAndRotation() {
        QTemporaryDir dir,out;
        const auto a=dir.filePath("first.dng"),b=dir.filePath("second.dng");
        QVERIFY(makeDng(a) && makeDng(b,7500,true));
        QSettings prefs;
        prefs.setValue("outputSpace","Display P3"); // Obsolete app-wide preference.
        auto open=[&]{
            w=std::make_unique<Window>();w->resize(940,630);w->show();
            w->openFiles({a,b});
        };
        auto output=[&]{return item<QComboBox>("output");};
        auto size=[&]{return item<ImageView>("viewer")->nativePixels();};
        auto color=[&]{return w->findChild<Inspector *>()->displayedFrame().pixels.colorSpace();};
        open();QTRY_VERIFY(w->ready());
        QCOMPARE(output()->currentIndex(),0);
        const auto native=size();
        QVERIFY(native.width()>native.height());
        output()->setCurrentIndex(1);QTRY_VERIFY(w->ready());
        QCOMPARE(color(),targetSpace(1));
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(output()->currentIndex(),0);
        btn("redo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(output()->currentIndex(),1);
        auto *rotate=btn("rotateClockwise");
        QVERIFY(rotate->isVisible() && !rotate->isCheckable() && !rotate->icon().isNull());
        QTest::mouseClick(rotate,Qt::LeftButton);
        QTRY_VERIFY(w->ready());
        QCOMPARE(size(),native.transposed());
        snapshot("clockwise");
        btn("undo")->click();QTRY_VERIFY(w->ready());QCOMPARE(size(),native);
        btn("redo")->click();QTRY_VERIFY(w->ready());QCOMPARE(size(),native.transposed());
        btn("thumb1")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(output()->currentIndex(),0);QCOMPARE(color(),targetSpace(0));
        QCOMPARE(size(),native);
        btn("thumb0")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(output()->currentIndex(),1);QCOMPARE(color(),targetSpace(1));
        QCOMPARE(size(),native.transposed());
        w.reset();
        QVERIFY(!QFileInfo::exists(b+".origin.json"));
        auto settings=readSidecar(a)["settings"].toObject();
        QCOMPARE(settings["outputSpace"].toString(),"Display P3");
        QCOMPARE(settings["geometry"].toObject()["turns"].toInt(),1);

        // Older sidecars with no output space ignore the last open photo.
        settings.remove("outputSpace");
        Catalog catalog;
        auto edit=RawPhoto::open(a)->defaults(catalog);
        edit.outputSpace=1;
        restoreSettings({{"settings",settings}},catalog,edit,{edit.lamp});
        QCOMPARE(edit.outputSpace,0);
        QCOMPARE(edit.geometry.turns,1);

        open();QTRY_VERIFY(w->ready());
        QCOMPARE(output()->currentIndex(),1);QCOMPARE(color(),targetSpace(1));
        QCOMPARE(size(),native.transposed());
        QTest::keyClick(w.get(),Qt::Key_A,Qt::ControlModifier);
        btn("export")->click();
        auto *dialog=item<ExportDialog>("exportDialog");
        auto *type=item<QComboBox>("exportType");
        type->setCurrentText("PNG (display)");
        auto *perPhoto=item<QCheckBox>("exportPerPhoto");
        QTRY_VERIFY(perPhoto->isVisible() && perPhoto->isChecked());
        QVERIFY(!dialog->exportSpace());
        QCOMPARE(w->exportSelection(out.path(),dialog->options(),dialog->exportSpace()),QString());
        const QImage first(out.filePath("first-origin.png")),second(out.filePath("second-origin.png"));
        QCOMPARE(first.size(),native.transposed());QCOMPARE(first.colorSpace(),targetSpace(1));
        QCOMPARE(second.size(),native);QCOMPARE(second.colorSpace(),targetSpace(0));
        perPhoto->click();btn("exportColor0")->click();
        QVERIFY(dialog->exportSpace()==0);QCOMPARE(output()->currentIndex(),1);
        btn("cancel")->click();
        for(int i=0;i<3;++i)btn("rotateClockwise")->click();
        QTRY_VERIFY(w->ready());QCOMPARE(size(),native);
        btn("revert")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(output()->currentIndex(),0);
        w.reset();
        QVERIFY(!readSidecar(a)["settings"].toObject().contains("geometry"));
        prefs.remove("outputSpace");
    }

    void geometrySidecar() {
        QTemporaryDir dir;
        const auto source=dir.filePath("geometry.dng");
        QVERIFY(makeDng(source));
        w=std::make_unique<Window>();w->show();w->openFiles({source});
        QTRY_VERIFY(w->ready());
        auto *view=item<ImageView>("viewer");
        const auto original=view->nativePixels();
        btn("perspective")->click();QTRY_VERIFY(w->ready());
        auto r=view->bounds();
        for(double y:{.24,.71}) {
            auto a=r.topLeft()+QPointF(r.width()*.2,r.height()*y);
            auto b=r.topLeft()+QPointF(r.width()*.8,r.height()*(y+.04));
            QTest::mousePress(view,Qt::LeftButton,{},a.toPoint());
            QTest::mouseRelease(view,Qt::LeftButton,{},b.toPoint());
        }
        QCOMPARE(item<QLabel>("geometryStatus")->text(),"Horizontal");
        btn("crop")->click();QTRY_VERIFY(w->ready());
        item<QComboBox>("cropAspect")->setCurrentText("1:1");
        const QSize square(original.height(),original.height());
        QString error;
        const auto file=dir.filePath("crop.png");
        QVERIFY2(w->save(file,false,&error),qPrintable(error));
        QCOMPARE(QImage(file).size(),square);
        btn("publishTab")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(view->nativePixels(),square);
        QVERIFY(!btn("crop")->isChecked());
        btn("adjust")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(view->nativePixels(),square);
        num("temp")->setValue(7300);
        btn("revert")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(num("temp")->value(),6000.);
        QCOMPARE(view->nativePixels(),square);
        btn("undo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(num("temp")->value(),7300.);
        btn("redo")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(num("temp")->value(),6000.);
        QCOMPARE(view->nativePixels(),square);
        w.reset();
        auto record=readSidecar(source);
        QCOMPARE(record["framing"].toInt(-1),int(Framing::Camera));
        const auto geometry=Geometry::read(record["settings"].toObject()["geometry"]);
        QVERIFY(geometry && geometry->aspect=="1:1" && geometry->count(false)==2);
        w=std::make_unique<Window>();w->show();w->openFiles({source});
        QTRY_VERIFY(w->ready());
        QCOMPARE(item<ImageView>("viewer")->nativePixels(),square);
        btn("perspective")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(item<QLabel>("geometryStatus")->text(),"Horizontal");
        btn("resetPerspective")->click();
        btn("geometryDone")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(item<ImageView>("viewer")->nativePixels(),square);
        btn("revert")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(item<ImageView>("viewer")->nativePixels(),square);
        btn("crop")->click();btn("resetCrop")->click();
        btn("geometryDone")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(item<ImageView>("viewer")->nativePixels(),original);
        w.reset();

        // Preserve the decoder framing of pre-overlay DNG edits, even on reset.
        auto legacy=readSidecar(source);
        QVERIFY(!legacy["settings"].toObject().contains("geometry"));
        Catalog catalog;
        auto base=RawPhoto::open(source)->defaults(catalog);
        writeSidecar(source,base,Framing::ThreeTwo,legacy);
        w=std::make_unique<Window>();w->show();w->openFiles({source});
        QTRY_VERIFY(w->ready());
        auto old=RawPhoto::open(source,dataRoot(),Framing::ThreeTwo)->size();
        QCOMPARE(item<ImageView>("viewer")->nativePixels(),old);
        btn("crop")->click();
        item<QComboBox>("cropAspect")->setCurrentText("1:1");
        btn("resetCrop")->click();
        btn("geometryDone")->click();QTRY_VERIFY(w->ready());
        QCOMPARE(item<ImageView>("viewer")->nativePixels(),old);
        w.reset();
        QCOMPARE(readSidecar(source)["framing"].toInt(),int(Framing::ThreeTwo));
    }

    void geometryPhotograph() {
        const auto path=qEnvironmentVariable("ORIGIN_D3500_TEST");
        if(path.isEmpty())QSKIP("Set ORIGIN_D3500_DIR to exercise guided RAW edits");
        QTemporaryDir copy;
        const auto file=copy.filePath("guided.dng");
        QVERIFY(QFile::copy(path,file));
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        w->openFiles({file});QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto *view=item<ImageView>("viewer");
        QCOMPARE(view->nativePixels(),QSize(6000,4000));
        btn("perspective")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QSignalSpy edits(view,&ImageView::geometryEdited);
        auto at=[&](double x,double y) {
            auto g=edits.isEmpty()?Geometry{}:edits.last().first().value<Geometry>();
            return landmark(view,g,view->nativePixels(),{x,y});
        };
        auto guide=[&](QPoint a,QPoint b) {
            QTest::mousePress(view,Qt::LeftButton,{},a);
            QTest::mouseMove(view,b);
            if(edits.count()==1)snapshot("drawingVertical");
            QTest::mouseRelease(view,Qt::LeftButton,{},b);
        };
        // Follow the four outer edges of the tilted target in DSC_9435.
        guide(at(.180,.370),at(.110,.722));
        guide(at(.851,.353),at(.887,.709));
        guide(at(.243,.327),at(.800,.312));
        guide(at(.167,.764),at(.818,.754));
        QCOMPARE(edits.count(),4);
        QCOMPARE(item<QLabel>("geometryStatus")->text(),"Vertical  +  Horizontal");
        snapshot("rawGuides");
        btn("geometryPreview")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto &frame=w->findChild<Inspector *>()->displayedFrame();
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_METAL"))QVERIFY(frame.metalSensor);
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_D3D12"))QVERIFY(frame.direct3dSensor);
        snapshot("rawCorrected");
        btn("crop")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        item<QComboBox>("cropAspect")->setCurrentText("64:25");
        btn("geometryDone")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(view->nativePixels(),QSize(5952,2325));
        btn("actual")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(view->visiblePixels().raster,view->nativePixels());
        QVERIFY(!view->visiblePixels().area.isEmpty());
        // The inspector's scope frame intentionally omits the zoom tile.
        btn("filename")->click();
        auto *metadata=item<QLabel>("photoMetadata");
        QVERIFY(metadata->text().contains("5952 × 2325"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_METAL"))
            QVERIFY(metadata->text().contains("Reconstruction · Metal"));
        if(qEnvironmentVariableIsSet("ORIGIN_REQUIRE_SENSOR_D3D12"))
            QVERIFY(metadata->text().contains("Reconstruction · Direct3D 12"));
        item<QDialog>("photoInfo")->close();
        btn("publishTab")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),30000);
        auto *size=item<QComboBox>("publishSize");
        size->setCurrentIndex(size->findData(1920));QTRY_VERIFY_WITH_TIMEOUT(w->ready(),30000);
        QCOMPARE(view->nativePixels(),QSize(1920,750));
        ExportOptions options;
        options.format=FileFormat::Png;
        options.longEdge=1920;
        const auto dest=copy.filePath("framed.png");
        const auto error=w->exportSelection(dest,options,item<QComboBox>("output")->currentIndex());
        QVERIFY2(error.isEmpty(),qPrintable(error));
        QCOMPARE(QImage(dest).size(),view->nativePixels());
        btn("rotateClockwise")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),30000);
        QCOMPARE(view->nativePixels(),QSize(750,1920));
        QCOMPARE(item<QComboBox>("cropAspect")->currentText(),"25:64");
        const auto turned=copy.filePath("rotated.png");
        QCOMPARE(w->exportSelection(turned,options),QString());
        QCOMPARE(QImage(turned).size(),view->nativePixels());
        btn("undo")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),30000);
        QCOMPARE(view->nativePixels(),QSize(1920,750));
        btn("perspective")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(btn("adjust")->isChecked() && btn("perspective")->isChecked());
        QCOMPARE(view->nativePixels(),QSize(6000,4000));
        btn("geometryDone")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(view->nativePixels(),QSize(5952,2325));
        w.reset();
    }
};
QTEST_MAIN(WindowTest)
#include "test_window.moc"
