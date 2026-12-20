#include "window.h"
#include <QtTest>

using namespace origin;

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
    std::unique_ptr<Window> w;
    void snapshot(QString name) {
        auto dir=qEnvironmentVariable("ORIGIN_TEST_SHOTS");
        if(!dir.isEmpty())QVERIFY(w->grab().save(dir+"/"+name+".png"));
    }
private slots:
    void initTestCase() {
        styleApp(*qApp);
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        QTRY_VERIFY(w->ready());
    }

    void stops() {
        Catalog data;
        auto e=data.defaults;
        QImage src(20,20,QImage::Format_ARGB32);src.fill(qRgb(64,64,64));
        auto code=[&]{return qRed(render(src,data,e,0).pixels.pixel(0,0));};
        QCOMPARE(code(),64);
        e.values["blacks"]=50;QVERIFY(code()<64);
        e.values["blacks"]=-50;QVERIFY(code()>64);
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

    void layoutAndHelp() {
        auto *scope=item<Scopes>("scopes");
        QCOMPARE(scope->width(),scope->height());
        QCOMPARE(scope->width(),item<QLabel>("plot")->width());
        QVERIFY(btn("conversion")->isChecked() && btn("adaptation")->isChecked());
        QVERIFY(btn("tone")->isChecked() && !btn("curves")->isChecked());
        QCOMPARE(btn("help-family")->text(),"Scene light");
        QVERIFY(!w->findChild<QWidget *>("freeze"));
        for(const auto &key:Catalog().help.keys()+QStringList{"spectrum"}) {
            btn(key=="spectrum"?key:"help-"+key)->click();
            auto *popup=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY2(popup,qPrintable(key));
            QCOMPARE(popup->layout()->contentsMargins().top(),popup->layout()->contentsMargins().right());
            if(key=="place") QVERIFY(popup->findChild<QLabel *>("paragraph")->text().contains("stays visible"));
            popup->reject();
        }
        btn("info")->click();
        QVERIFY(!btn("conversion")->isVisible());
        btn("adjust")->click();
        w->resize(1000,700);
        QTest::qWait(40);
        QCOMPARE(scope->width(),scope->height());
        QVERIFY(btn("spectrum")->isVisible());
        snapshot("compact");
        btn("scope1")->click();
        btn("scopeDomain0")->click();
        QCOMPARE(item<Segments>("scopeDomain")->index(),0);
        QCOMPARE(item<Segments>("curveDomain")->index(),0);
        btn("curveDomain1")->click();
        QCOMPARE(item<Segments>("scopeDomain")->index(),0);
        btn("scope2")->click();QVERIFY(btn("skin")->isVisible());
        btn("skin")->click();QVERIFY(!btn("skin")->isChecked());
        btn("skin")->click();
        w->resize(1440,950);
        btn("scopeDomain1")->click();btn("curveDomain0")->click();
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
        QTest::keyClick(w.get(),Qt::Key_1,Qt::ControlModifier);QCOMPARE(view->ratio(),1.);
        QTest::keyClick(w.get(),Qt::Key_2,Qt::ControlModifier);QCOMPARE(view->ratio(),.5);
        QTest::keyClick(w.get(),Qt::Key_0,Qt::ControlModifier);QVERIFY(view->fit());
        btn("film")->click();QVERIFY(!btn("thumb0")->isVisible());
        btn("film")->click();QVERIFY(btn("thumb0")->isVisible());
    }

    void localFileAndExport() {
        QTemporaryDir dir;
        auto source=dir.filePath("source.png"), png=dir.filePath("out.png"),json=dir.filePath("out.json");
        QImage in(64,50,QImage::Format_RGB32);in.fill(qRgb(64,64,64));
        QVERIFY(in.save(source));
        w->openFiles({source});
        QCOMPARE(item<QLabel>("filename")->text(),"source.png");
        QCOMPARE(item<QLabel>("displayPath")->text(),"Rendered input");
        num("temp")->setValue(4100);btn("catOn")->click();
        auto *view=item<ImageView>("viewer");btn("sampler")->click();
        QTest::mouseClick(view,Qt::LeftButton,{},view->rect().center());
        QCOMPARE(item<QComboBox>("wbMode")->currentText(),"Follow source");
        QVERIFY(btn("catOn")->isChecked());QCOMPARE(num("temp")->value(),6000.);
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
        QCOMPARE(image.size(),in.size());
        QVERIFY(std::abs(image.pixelColor(32,25).red()-125)<=1);
        QCOMPARE(image.colorSpace(),targetSpace(1));
        QVERIFY(w->save(json,true,&error));
        QFile f(json);QVERIFY(f.open(QIODevice::ReadOnly));
        auto obj=QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(obj["profileEvMode"].toString(),"visible-pre-profile");
        QCOMPARE(obj["settings"].toObject()["place"].toDouble(),1.);
        QCOMPARE(obj["settings"].toObject()["ev"].toDouble(),1.);
    }

    void folderAndEdits() {
        QTemporaryDir dir;
        QImage img(160,100,QImage::Format_RGB32);
        img.fill(qRgb(130,110,100));
        for(int i=0;i<4;++i)QVERIFY(img.save(dir.filePath(QString::number(i)+".png")));
        QVERIFY(QDir(dir.path()).mkdir("sub"));
        QVERIFY(img.save(dir.filePath("sub/out.png")));
        w->openFolder(dir.path());QTRY_VERIFY(w->ready());
        QCOMPARE(item<QLabel>("count")->text(),"01 / 4");
        QVERIFY(!w->findChild<QPushButton *>("thumb4"));
        btn("sampler")->click();
        auto *v=item<ImageView>("viewer");
        QTest::mouseClick(v,Qt::LeftButton,{},v->rect().center());
        QVERIFY(num("temp")->value()!=6000);
        QCOMPARE(item<QComboBox>("wbMode")->currentText(),"Follow source");
        num("ev")->setValue(1.25);
        auto menu=[&](int n) {
            btn("thumb"+QString::number(n))->customContextMenuRequested({30,12});
            return qobject_cast<QMenu *>(QApplication::activePopupWidget());
        };
        auto *copy=menu(0);QVERIFY(copy);
        QVERIFY(!copy->actions().last()->isEnabled());
        copy->actions().first()->trigger();copy->close();
        btn("thumb1")->click();
        QTest::mouseClick(btn("thumb3"),Qt::LeftButton,Qt::ControlModifier);
        QVERIFY(btn("thumb1")->isChecked() && btn("thumb3")->isChecked() && !btn("thumb2")->isChecked());
        auto *paste=menu(3);QVERIFY(paste);
        QVERIFY(paste->actions().last()->text().contains("2 Photos"));
        paste->actions().last()->trigger();paste->close();
        QCOMPARE(num("ev")->value(),1.25);
        btn("undo")->click();QCOMPARE(num("ev")->value(),0.);
        btn("thumb3")->click();QCOMPARE(num("ev")->value(),1.25);
        QTest::mouseClick(btn("thumb1"),Qt::LeftButton,Qt::ShiftModifier);
        QVERIFY(btn("thumb2")->isChecked() && !btn("thumb0")->isChecked());
        w->openFiles({dir.filePath("sub")});
        QCOMPARE(item<QLabel>("count")->text(),"01 / 1");
        w->openFiles({dir.path()});QTRY_VERIFY(w->ready());
        QCOMPARE(num("ev")->value(),1.25);
    }

    void waveParity() {
        Frame f;
        f.sampleColumns=200;
        for(int y=0;y<80;++y)for(int x=0;x<200;++x)
            f.samples.append({(x+.5f)/200,{.5f,x/200.f,1.f,0.f},{x/200.f,y/80.f,.6f,.2f}});
        for(int mode=0;mode<3;++mode) {
            bool accelerated=false;
            auto actual=waveImage(f,{212,128},mode==2,mode,true,&accelerated);
            if(!mode)qInfo()<<"Waveform renderer"<<(accelerated?"Metal":"CPU");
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

    void batchRaw() {
        QString folder=qEnvironmentVariable("ORIGIN_TEST_FOLDER");
        if(folder.isEmpty())QSKIP("Set ORIGIN_TEST_FOLDER for the DSC_5630 test.");
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        BatchDialogs dialogs;
        qApp->installEventFilter(&dialogs);
        w->openFolder(folder);
        qApp->removeEventFilter(&dialogs);
        QVERIFY(dialogs.shown<=1);
        if(dialogs.shown)QCOMPARE(dialogs.maximum,item<QLabel>("count")->text().section('/',1).trimmed().toInt());
        qInfo()<<"Batch progress dialogs"<<dialogs.shown<<"for"<<dialogs.maximum<<"files";
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(item<QLabel>("filename")->text(),"DSC_5630.NEF");
        btn("scope1")->click();QVERIFY(btn("lowPass")->isChecked());
        QTest::qWait(100);snapshot("wave");
        auto *plot=item<QLabel>("plot");
        QTest::mouseDClick(plot,Qt::LeftButton);
        auto *large=item<QLabel>("waveformWindow");
        QTRY_VERIFY(large->isVisible());
        large->resize(1230,880);QTest::qWait(80);
        auto dir=qEnvironmentVariable("ORIGIN_TEST_SHOTS");
        if(!dir.isEmpty())QVERIFY(large->grab().save(dir+"/large.png"));
        auto filtered=plot->pixmap().toImage();
        btn("lowPass")->click();
        QVERIFY(plot->pixmap().toImage()!=filtered);
        if(!dir.isEmpty())QVERIFY(large->grab().save(dir+"/unfiltered.png"));
        large->close();
        btn("scope0")->click();
        auto *viewer=item<ImageView>("viewer");
        QTest::keyClick(w.get(),Qt::Key_W);
        QVERIFY(btn("sampler")->isChecked());
        QTest::mouseClick(viewer,Qt::LeftButton,{},viewer->rect().center());
        QVERIFY(!btn("sampler")->isChecked());
        QCOMPARE(item<LightGrid>("swatches")->accessibleName(),"Light presets, Sun-50");
        QCOMPARE(item<QComboBox>("wbMode")->currentText(),"Follow source");
        QVERIFY(num("temp")->value()!=6000 || num("tint")->value()!=0);
        btn("reset-adaptation")->click();
        auto *recovery=item<QComboBox>("recovery");
        recovery->textActivated("Guided");
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(recovery->currentText(),"Guided");
        w->openFolder(folder+"/_ldng");QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        snapshot("linear");
        auto *view=item<ImageView>("viewer");
        QVERIFY(std::abs(view->bounds().width()/view->bounds().height()-1.5)<.0001);
        auto *crop=item<QComboBox>("framing");
        crop->setCurrentIndex(1);crop->activated(1);
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QVERIFY(std::abs(view->bounds().width()/view->bounds().height()-6143./4000)<.0001);
        btn("next")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(item<QLabel>("filename")->text(),"DSC_5776.dng");
        btn("prev")->click();QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        QCOMPARE(crop->currentIndex(),1);
    }

    void rawWindow() {
        const QString path=qEnvironmentVariable("ORIGIN_D3500_TEST");
        if(path.isEmpty())QSKIP("Set ORIGIN_D3500_DIR to exercise the RAW window");
        w=std::make_unique<Window>();w->resize(1440,950);w->show();
        w->openFiles({path});
        QTRY_VERIFY_WITH_TIMEOUT(w->ready(),15000);
        auto *family=item<QComboBox>("family");
        QCOMPARE(family->currentText(),"Measured daylight");
        QCOMPARE(item<LightGrid>("swatches")->accessibleName(),"Light presets, Sun-50");
        QCOMPARE(item<QComboBox>("profile")->currentText(),"Nikon D3500");
        QVERIFY(item<QComboBox>("recovery")->isEnabled());
        auto *view=item<ImageView>("viewer");
        auto initial=view->grab().toImage();
        snapshot("rawWindow");
        btn("info")->click();
        QTest::mouseMove(view,view->rect().center());QTest::qWait(50);
        snapshot("metadata");
        btn("adjust")->click();
        family->textActivated("Planckian");
        num("cct")->setValue(4600);
        QCOMPARE(num("cct")->value(),4500.);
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
        QCOMPARE(view->bounds().width(),6000.);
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
        QVERIFY(item<QComboBox>("profile")->isEnabled());
        QCOMPARE(family->count(),6);
    }
};
QTEST_MAIN(WindowTest)
#include "test_window.moc"
