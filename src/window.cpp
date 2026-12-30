#include "window.h"
#include "publish.h"
#include "hdr_kernel.h"
#include "exportdialog.h"
#include "edits.h"
#include "scene.h"
#include <QFileOpenEvent>
#include <utility>

#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>
#include <QSemaphore>
#include <QThreadPool>
#include <vector>
#include <algorithm>
#include <atomic>

namespace origin {
namespace {
// Each independent photo needs a decoded sensor buffer and render scratch.
int photoWorkers() {
    const int cores=QThread::idealThreadCount();
    return cores<=2?1:std::clamp(cores/3,2,4);
}

// GUI-thread only. Qt can dispatch updater callbacks in the nested event
// loop even when input is excluded and the progress dialog is still hidden.
int activeFileJobs=0;

// The modal operation owns its captures until the worker is finished. Widget
// state changes only on the GUI thread, including error and cancellation paths.
QString fileJob(QWidget *parent,const QString &label,std::function<void()> task,
                std::atomic_int *completed=nullptr,int total=0) {
    QScopedValueRollback busy(activeFileJobs,activeFileJobs+1);
    QProgressDialog progress(label,QString(),0,0,parent);
    progress.setCancelButton(nullptr);
    // The nested loop already excludes user input. Starting an AppKit modal
    // session while the file sheet is dismissing can strand the next Open.
    if(qobject_cast<QMainWindow *>(parent)) {
        progress.setWindowFlag(Qt::WindowDoesNotAcceptFocus);
        progress.setAttribute(Qt::WA_ShowWithoutActivating);
    } else progress.setWindowModality(Qt::ApplicationModal);
    progress.setMinimumDuration(300);
    if(completed && total>1)progress.setRange(0,total);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    progress.setValue(0);
    QEventLoop loop;
    QFutureWatcher<QString> done;
    QObject::connect(&done,&QFutureWatcher<QString>::finished,&loop,&QEventLoop::quit);
    const auto result=QtConcurrent::run([task=std::move(task)]{
        try {task();return QString();}
        catch(const std::exception &ex) {return QString::fromUtf8(ex.what());}
    });
    done.setFuture(result);
    // Native dialog callbacks may defer posted events, including the watcher
    // notification. Timers still run, so also check the actual future.
    QTimer poll;
    int previous=-1;
    QObject::connect(&poll,&QTimer::timeout,&loop,[&]{
        if(result.isFinished()) {loop.quit();return;}
        if(!completed || total<=1)return;
        const int count=completed->load();
        if(count==previous)return;
        previous=count;
        progress.setLabelText(label+QString("   %1 of %2").arg(count).arg(total));
        progress.setValue(count);
    });
    poll.start(75);
    if(!result.isFinished())loop.exec(QEventLoop::ExcludeUserInputEvents);
    poll.stop();
    progress.hide();
    return result.result();
}
QWidget *divider() {
    auto *line=panel("divider");line->setFixedSize(1,16);return line;
}
QLabel *logo() {
    auto *w=new QLabel;
    QPixmap disk(90,90);disk.fill(Qt::transparent);
    QPainter p(&disk);
    p.scale(3,3);p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor("#f3be73"));p.setPen(Qt::NoPen);
    p.drawEllipse(2,2,26,26);
    p.setCompositionMode(QPainter::CompositionMode_Clear);
    p.drawEllipse(8,8,14,14);
    for(double y:{13.4,17.1,20.8,24.5})p.fillRect(QRectF(0,y,30,1.55),Qt::black);
    p.end();disk.setDevicePixelRatio(3);
    w->setPixmap(disk);return w;
}

// Elide capture details and notifications inside their allocations. In
// particular a transient message must never resize the RAW viewport.
class ElidedLabel : public QLabel {
public:
    explicit ElidedLabel(QString id,QWidget *parent=nullptr):QLabel(parent) {
        setObjectName(id);
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setPen(palette().windowText().color());
        painter.drawText(rect(),alignment(),fontMetrics().elidedText(text(),Qt::ElideMiddle,width()));
    }
};

QString exposureTime(double seconds) {
    if(seconds<=0)return {};
    if(seconds<=.5 && seconds>1.e-7) {
        const double denominator=1./seconds;
        const int rounded=qRound(denominator);
        if(std::abs(denominator-rounded)<.01*denominator)
            return QString("1/%1 s").arg(rounded);
    }
    return QString::number(seconds,'g',3)+" s";
}

QString captureText(const RawPhoto &raw) {
    QStringList values;
    if(!raw.profile->camera.isEmpty())values<<raw.profile->camera;
    if(raw.shutter>0)values<<exposureTime(raw.shutter);
    if(raw.aperture>0)values<<"f/"+QString::number(raw.aperture,'g',2);
    if(raw.iso>0)values<<QString("ISO %1").arg(raw.iso);
    return values.join(" · ");
}

} // namespace

class PhotoCaption : public QWidget {
public:
    PhotoCaption() {
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
        name->setObjectName("filename");
        name->setCursor(Qt::PointingHandCursor);
        name->setAutoDefault(false);
        count->setObjectName("count");
    }
    void showPhoto(const QString &file,const QString &position,const QString &metadata) {
        filename=file;
        name->setAccessibleName("Show photo info for "+file);
        name->setToolTip(Qt::convertFromPlainText(file+"\nShow photo info"));
        count->setText(position);
        details=metadata;
        capture->setToolTip(details);
        arrange();
    }
    QPushButton *name=new QPushButton(this);
protected:
    void resizeEvent(QResizeEvent *) override {arrange();}
private:
    QString filename;
    QLabel *count=new QLabel(this);
    ElidedLabel *capture=new ElidedLabel("capture",this);
    QString details;
    void arrange() {
        const auto natural=[](QLabel *label){return label->fontMetrics().horizontalAdvance(label->text())+2;};
        auto spaced=details;
        spaced.replace(" · ","   ·   ");
        capture->setText(capture->fontMetrics().horizontalAdvance(spaced)+2<=width()?spaced:details);
        const auto metrics=name->fontMetrics();
        int nameWidth=std::min(240,metrics.horizontalAdvance(filename)+2);
        int position=natural(count);
        const bool wrap=!capture->text().isEmpty() && nameWidth+position+natural(capture)+30>width();
        const int height1=wrap?height()/2+2:height();
        nameWidth=std::min(nameWidth,std::max(0,width()-position-9));
        name->setText(metrics.elidedText(filename,Qt::ElideMiddle,nameWidth).replace("&","&&"));
        name->setGeometry(0,0,nameWidth,height1);
        count->setGeometry(nameWidth+9,0,position,height1);
        const int x=wrap?0:nameWidth+position+29;
        capture->setGeometry(x,wrap?height()/2-2:0,std::max(0,width()-x),height1);
    }
};

// A modeless tool keeps the viewer available for live sensor sampling.
class PhotoInfo : public QDialog {
public:
    explicit PhotoInfo(QWidget *owner):QDialog(owner,Qt::Tool) {
        setObjectName("photoInfo");
        setWindowTitle("Photo info");
        auto *layout=column(this,0);
        auto *scroll=new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        metadata->setObjectName("photoMetadata");
        metadata->setMargin(18);
        metadata->setAlignment(Qt::AlignLeft|Qt::AlignTop);
        scroll->setWidget(metadata);
        layout->addWidget(scroll,1);
        pixel->setObjectName("pixel");
        pixel->setMargin(16);
        pixel->setMinimumHeight(3*pixel->fontMetrics().lineSpacing()+36);
        layout->addWidget(pixel);
        setMinimumSize(320,240);
    }
    void resetPixel(bool raw) {
        pixel->setVisible(raw);
        pixel->setText(raw?"Move over the image to inspect a sensor pixel.":"");
    }
    QLabel *metadata=paragraph({});
    QLabel *pixel=paragraph({});
};

class Thumbnail : public QPushButton {
public:
    explicit Thumbnail(const QImage &image) {
        setFixedSize(112,84);setCheckable(true);setCursor(Qt::PointingHandCursor);
        setPreview(prepare(image));
    }
    static QImage prepare(const QImage &image) {
        return forCanvas(image.scaled(212,156,Qt::KeepAspectRatio,Qt::SmoothTransformation));
    }
    void setPreview(const QImage &image) {
        thumb=QPixmap::fromImage(image);
        update();
    }
    Qt::KeyboardModifiers modifiers{};
protected:
    // Cocoa normally asks for a context menu on button-down. Don't switch
    // windows or start a RAW job until the original click has finished.
    bool event(QEvent *e) override {
        if(e->type()==QEvent::ContextMenu &&
           static_cast<QContextMenuEvent *>(e)->reason()==QContextMenuEvent::Mouse)
            return true;
        return QPushButton::event(e);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()==Qt::RightButton) {e->accept();return;}
        QPushButton::mousePressEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(e->button()==Qt::RightButton) {
            e->accept();
            if(rect().contains(e->pos()))QTimer::singleShot(0,this,[this,point=e->pos()]{
                if(isVisible())emit customContextMenuRequested(point);
            });
            return;
        }
        modifiers=e->modifiers();
        QPushButton::mouseReleaseEvent(e);
        modifiers={};
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        if (isChecked()) {
            p.setPen(QPen(QColor(property("active").toBool()?"#f3be73":"#b7c4d5"),2));p.drawRoundedRect(rect().adjusted(1,1,-1,-1),5,5);
        } else if(underMouse()) {
            p.setPen(QPen(QColor("#777b83"),1));
            p.drawRoundedRect(rect().adjusted(1,1,-1,-1),5,5);
        }
        QRectF image({},QSizeF(thumb.size())*.5);
        image.moveCenter(QRectF(rect()).center());
        p.drawPixmap(image,thumb,QRectF(thumb.rect()));
        if (property("edited").toBool()) {
            p.setOpacity(1);p.setPen(QColor("#18191c"));p.setBrush(QColor("#f3be73"));p.drawEllipse(98,70,6,6);
        }
    }
private:
    QPixmap thumb;
};

static QImage loadExample(const QString &path,int target) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QSize s=reader.size();
    if (std::max(s.width(),s.height())>1440) reader.setScaledSize(s.scaled(1440,1440,Qt::KeepAspectRatio));
    auto image=reader.read();
    if (image.isNull())return {};
    image.setColorSpace(targetSpace(target));
    return image.convertToFormat(QImage::Format_ARGB32);
}

Window::Window(bool gallery) {
    setWindowTitle("Origin 2");
    setAcceptDrops(true);
    auto *base=new QWidget;
    auto *v=column(base);
    v->addWidget(header());
    workspace=new QWidget;
    auto *main=row(workspace,0,1);
    main->addWidget(viewer(),1);
    inspector=new Inspector(data);
    inspector->setFixedWidth(338);
    main->addWidget(inspector);
    v->addWidget(workspace,1);
    workspace->hide();
    welcome=new QWidget;
    auto *start=column(welcome,10);
    start->addStretch();
    auto *icon=new QLabel;
    icon->setPixmap(QPixmap(":/Origin.png").scaled(100,100,Qt::KeepAspectRatio,Qt::SmoothTransformation));
    start->addWidget(icon,0,Qt::AlignCenter);
    auto *title=new QLabel("Drop RAW photos or a folder here");
    title->setObjectName("brand");
    start->addWidget(title,0,Qt::AlignCenter);
    auto *types=new QLabel(RawPhoto::formatList());
    types->setObjectName("inputTypes");
    start->addWidget(types,0,Qt::AlignCenter);
    start->addSpacing(4);
    auto *browse=button("browse","Open","folder");
    connect(browse,&QPushButton::clicked,this,&Window::chooseFiles);
    start->addWidget(browse,0,Qt::AlignCenter);
    start->addStretch();
    v->addWidget(welcome,1);
    undo->setEnabled(false);redo->setEnabled(false);
    output->setEnabled(false);exportButton->setEnabled(false);
    setCentralWidget(base);
    setMinimumSize(940,630);
    resize(QSize(1440,950).boundedTo(screen()->availableGeometry().size()-QSize(20,50)));
    const int edge=ExportDialog::lastUsed(target).longEdge;
    inspector->setPublishEdge(edge?edge:2560);
    connect(inspector,&Inspector::publishChanged,this,[this](bool active){
        if(active==publishing)return;
        publishing=active;
        if(index<0)return;
        if(active) {
            editZoom=view->fit()?0:view->pixelScale();
            pendingFit=inspector->publishEdge();
            geometryTool=GeometryTool::None;
            geometryPreview->setChecked(false);
            pick(false);
        }
        syncGeometry();
        configureViewer();
        view->zoom(active?1:editZoom);
        requestRender();
    });
    connect(inspector,&Inspector::publishSizeChanged,this,[this](int edge){
        pendingFit=edge;
        if(!publishing || index<0)return;
        configureViewer();
        requestRender();
    });
    connect(inspector,&Inspector::edited,this,&Window::edit);
    connect(inspector,&Inspector::pickRequested,this,&Window::pick);
    connect(clip,&QPushButton::toggled,this,[this](bool on){
        if(on)inspector->stopSkinMonitor();
    });
    connect(inspector,&Inspector::skinChanged,this,[this](SkinView mode){
        if(mode==skinView)return;
        skinView=mode;
        if(mode!=SkinView::Off) {
            displayClip=false;
            clip->setChecked(false);
        } else {
            // The unmarked pixels are always available, even at 100% zoom.
            for(auto *f:{&original,&preview,&publishBefore}) {
                f->monitor=SkinView::Off;
                f->skin={};f->detail.skin={};
            }
        }
        if(index>=0) {present();requestRender();}
    });
    connect(inspector,&Inspector::beginEdit,this,[this]{++dragSerial;grouping=true;grouped=false;});
    connect(inspector,&Inspector::endEdit,this,[this]{grouping=grouped=false;});
    // Each job owns an unpacked RAW. Leave capacity for the active preview
    // and limit the number of large sensor buffers held at once.
    thumbPool.setMaxThreadCount(photoWorkers());
    thumbPool.setThreadPriority(QThread::LowPriority);
    thumbTimer.setSingleShot(true);
    thumbTimer.setInterval(65);
    connect(&thumbTimer,&QTimer::timeout,this,&Window::refreshThumbnails);
    connect(strip->horizontalScrollBar(),&QScrollBar::valueChanged,this,&Window::scheduleThumbnails);
    connect(strip->horizontalScrollBar(),&QScrollBar::rangeChanged,this,&Window::scheduleThumbnails);
    connect(&watcher,&QFutureWatcher<RenderResult>::finished,this,[this]{
        rendering=false;
        auto next=watcher.result();
        if(dirty) {
            // Pointer events can outpace the renderer for an entire drag.
            // Show completed work from this gesture without committing it as
            // the latest edit, thumbnail or reusable zoom tile.
            if(grouping && renderDrag==dragSerial && next.edited.error.isEmpty() &&
               !next.edited.screen.isNull() && matchesView(next.edited))
                present(next.edited);
            requestRender();
            return;
        }
        if(!next.edited.error.isEmpty()) {
            publishCache.reset();
            status->setText("Development failed");
            QMessageBox::warning(this,"Development failed",next.edited.error);return;
        }
        if(!next.thumbnail.isNull() && shownGeometry==photos[index].edit.geometry) {
            auto &p=photos[index];
            p.thumb->setPreview(next.thumbnail);
            p.thumbRequest=0;p.refreshOffscreen=false;
        }
        preview=std::move(next.edited);
        if(publishing)publishBefore=std::move(next.reference);
        else if(!next.reference.pixels.isNull())original=std::move(next.reference);
        finishPreview();
    });
    // Finder sends one QFileOpenEvent per file, including to a running app.
    openBatch.setSingleShot(true);
    openBatch.setInterval(80);
    connect(&openBatch,&QTimer::timeout,this,[this]{
        if(importing || choosingFiles || QApplication::activeModalWidget()) {openBatch.start();return;}
        const auto files=std::exchange(finderFiles,{});
        openFiles(files);
    });
    qApp->installEventFilter(this);
    autosave.setSingleShot(true);
    autosave.setInterval(350);
    connect(&autosave,&QTimer::timeout,this,&Window::flushEdits);
    if(!gallery)return;
    for (const auto &value:jsonResource("photos.json").array()) {
        const auto p=value.toObject();
        Photo photo;
        photo.name=p["name"].toString();photo.title=p["title"].toString();
        photo.size={p["w"].toInt(),p["h"].toInt()};
        for (const auto &src:p["src"].toArray()) photo.paths<<":/"+src.toString();
        photo.base=photo.edit=data.defaults;
        if(photos.isEmpty()) {
            photo.edit.values.insert({{"temp",6250},{"tint",3},{"ev",.3},{"contrast",8},{"highlightAmount",-.19},
                                      {"shadowAmount",.18},{"whites",5},{"blacks",-6}});
        }
        addPhoto(photo,loadExample(photo.paths[photo.edit.displayTarget()],photo.edit.displayTarget()),true);
    }
    select(0);
}

Window::~Window() {
    qApp->removeEventFilter(this);
    flushEdits();
}

bool Window::updateBusy() const {
    return activeFileJobs || importing || choosingFiles || openBatch.isActive() ||
           QApplication::activeModalWidget()!=nullptr;
}

bool Window::prepareForUpdate() {
    if(updateBusy()) {
        notifyUser("Finish the current operation before restarting Origin.");
        return false;
    }
    return flushEdits();
}

void Window::closeEvent(QCloseEvent *event) {
    if(activeFileJobs || importing) {
        event->ignore();
        return;
    }
    if(!flushEdits() && QMessageBox::warning(this,"Unsaved edits",
        "Some edits could not be saved alongside their sources. Close anyway?",
        QMessageBox::Close|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Close) {
        event->ignore();return;
    }
    QMainWindow::closeEvent(event);
}

void Window::queueEdits(int n) {
    queueThumbnail(n,true);
    if(photos[n].sample())return;
    pending.insert(n);
    autosave.start();
}

bool Window::flushEdits() {
    autosave.stop();
    QString message;
    QSet<int> unsaved;
    for(int n:std::as_const(pending)) {
        auto &p=photos[n];
        try {
            p.lastSaved=writeSidecar(p.paths.first(),p.edit,p.framing,p.lastSaved,p.rejectedSidecar);
            p.rejectedSidecar.reset();
        } catch(const std::exception &ex) {
            unsaved.insert(n);
            if(message.isEmpty())message=QString::fromUtf8(ex.what());
        }
    }
    pending=std::move(unsaved);
    if(!pending.isEmpty())notifyUser("Edits unsaved · "+message,12000);
    return pending.isEmpty();
}

void Window::notifyUser(const QString &message,int duration) {
    fade->stop();
    status->hide();
    notification->show();
    notification->setText(message);
    notification->setToolTip(message);
    fade->setDuration(duration);
    fade->start();
}

void Window::enableUpdates(const UpdateActions &actions) {
    auto *check=appMenu->addAction("Check for Updates…");
    check->setObjectName("checkUpdates");
    connect(check,&QAction::triggered,this,actions.check);
    auto *daily=appMenu->addAction("Check automatically each day");
    daily->setObjectName("dailyUpdates");
    daily->setCheckable(true);
    connect(appMenu,&QMenu::aboutToShow,this,[daily,read=actions.automatic]{
        daily->setChecked(read());
    });
    connect(daily,&QAction::triggered,this,actions.setAutomatic);
#ifdef Q_OS_MACOS
    if(QGuiApplication::platformName()=="cocoa" && menuBar()->isNativeMenuBar()) {
        check->setMenuRole(QAction::ApplicationSpecificRole);
        menuBar()->addMenu("Help")->addAction(check);
    }
#endif
}

QWidget *Window::header() {
    auto *top=panel("header");
    top->setFixedHeight(56);
    auto *h=row(top,16,6);
    auto *menuButton=new QPushButton;
    menuButton->setObjectName("originMenu");
    menuButton->setAccessibleName("Origin menu");
    menuButton->setToolTip("Origin version and updates");
    menuButton->setCursor(Qt::PointingHandCursor);
    auto *mark=row(menuButton,0,6);
    mark->addWidget(logo());
    auto *brand=new QLabel("Origin <span style='color:#a4a6ad'>2</span>");
    brand->setObjectName("brand");
    mark->addWidget(brand);
    auto *arrow=new QLabel("⌄");
    arrow->setObjectName("originArrow");
    mark->addWidget(arrow);
    for(auto *label:menuButton->findChildren<QLabel *>())label->setAttribute(Qt::WA_TransparentForMouseEvents);
    menuButton->ensurePolished();
    menuButton->setFixedSize(mark->sizeHint().expandedTo({0,34}));
    appMenu=new QMenu(menuButton);
    appMenu->setObjectName("updatesMenu");
    appMenu->addAction("Origin 2  ·  "+qApp->applicationVersion())->setEnabled(false);
    appMenu->addSeparator();
    auto *releases=appMenu->addAction("Releases on GitHub…");
    releases->setObjectName("githubReleases");
    connect(releases,&QAction::triggered,this,[]{
        QDesktopServices::openUrl(QUrl("https://github.com/apushkarev/origin_v2/releases/latest"));
    });
    connect(menuButton,&QPushButton::clicked,this,[this,menuButton]{
        appMenu->popup(menuButton->mapToGlobal(QPoint(0,menuButton->height()+4)));
    });
    h->addWidget(menuButton);h->addSpacing(9);h->addWidget(divider());
    auto *open=button("open","Open","folder","Open RAW photos or a folder");
    open->setShortcut(QKeySequence::Open);
    connect(open,&QPushButton::clicked,this,&Window::chooseFiles);
    auto *folderShortcut=new QShortcut(QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_O),this);
    connect(folderShortcut,&QShortcut::activated,this,&Window::chooseFiles);
    h->addWidget(open);h->addWidget(divider());
    undo=button("undo",{},"undo","Undo");
    redo=button("redo",{},"redo","Redo");
    undo->setShortcut(QKeySequence::Undo);redo->setShortcut(QKeySequence::Redo);
    connect(undo,&QPushButton::clicked,this,[this]{history(false);});
    connect(redo,&QPushButton::clicked,this,[this]{history(true);});
    h->addWidget(undo);h->addWidget(redo);
    // Share the free space in the top bar. Clipping and render status must
    // not push the photo name or exposure details around as the viewer changes.
    status=new ElidedLabel("rawStatus");
    status->setAlignment(Qt::AlignCenter);
    h->addWidget(status,1);
    notification=new ElidedLabel("notification");
    notification->hide();
    notification->setAlignment(Qt::AlignCenter);
    auto *opacity=new QGraphicsOpacityEffect(notification);
    notification->setGraphicsEffect(opacity);
    fade=new QPropertyAnimation(opacity,"opacity",notification);
    fade->setStartValue(1.);fade->setKeyValueAt(.9,1.);fade->setEndValue(0.);
    connect(fade,&QPropertyAnimation::finished,notification,[this]{
        notification->clear();notification->setToolTip({});
        notification->hide();status->show();
    });
    h->addWidget(notification,1);
    auto *monitor=new QLabel; monitor->setPixmap(glyph("monitor").pixmap(18,18));
    auto *caption=new QLabel("Out color space");
    caption->setObjectName("displayPath");
    caption->setToolTip("Saved with this photo for preview and rendered RGB exports");
    h->addWidget(monitor);h->addWidget(caption);
    output=combo("output",{"sRGB","Display P3"},true);
    if(hdrOutputEnabled) {
        output->addItem("HDR PQ · 1000 nits");
        output->setItemData(hdr::Target,"Rec.2100 PQ · BT.2020 with P3-D65 gamut · reference white 203 nits",Qt::ToolTipRole);
    }
    caption->setBuddy(output);
    output->setAccessibleName(caption->text());
    connect(output,&QComboBox::currentIndexChanged,this,&Window::chooseOutputSpace);
    // Reselecting the active sRGB fallback explicitly replaces a saved HDR target.
    if(!hdrOutputEnabled)connect(output,&QComboBox::activated,this,&Window::chooseOutputSpace);
    h->addWidget(output);h->addWidget(divider());h->addSpacing(6);
    exportButton=button("export","Export","export","Export selected photos");
    exportButton->setIcon(glyph("export",QColor("#201708")));
    exportButton->setFixedSize(99,32);
    connect(exportButton,&QPushButton::clicked,this,&Window::exportDialog);
    h->addWidget(exportButton);
    return top;
}

QWidget *Window::viewer() {
    auto *w=new QWidget;
    auto *v=column(w);
    auto *bar=panel("imageBar");bar->setFixedHeight(45);
    auto *h=row(bar,10,1);
    prev=button("prev",{},"back","Previous photo");
    next=button("next",{},"next","Next photo");
    connect(prev,&QPushButton::clicked,this,[this]{select((index-1+photos.size())%photos.size());});
    connect(next,&QPushButton::clicked,this,[this]{select((index+1)%photos.size());});
    caption=new PhotoCaption;
    connect(caption->name,&QPushButton::clicked,this,&Window::showPhotoInfo);
    h->addWidget(prev);h->addWidget(next);h->addSpacing(7);h->addWidget(caption,1);h->addSpacing(8);
    compare=button("compare","Compare","compare","Hold to see the original (Y)");
    compare->setFixedWidth(100);
    connect(compare,&QPushButton::pressed,this,[this]{mouseHeld=true;present();});
    connect(compare,&QPushButton::released,this,[this]{mouseHeld=false;present();});
    clip=button("clip",{},"clip","Preview clipping (J)");
    clip->setCheckable(true);
    connect(clip,&QPushButton::clicked,this,[this]{displayClip=false;present();});
    auto *grid=button("grid",{},"grid","Thirds grid (G)");
    grid->setCheckable(true);
    h->addWidget(compare);h->addSpacing(6);h->addWidget(divider());h->addSpacing(6);
    h->addWidget(clip);h->addWidget(grid);
    v->addWidget(bar);
    view=new ImageView;
    connect(view,&ImageView::hovered,this,&Window::inspect);
    connect(grid,&QPushButton::toggled,view,&ImageView::setGrid);
    v->addWidget(view,1);
    auto *tools=panel("tools"); tools->setFixedHeight(43);
    auto *line=row(tools,11,4);
    auto *toggle=button("film",{},"film","Show filmstrip (F)");
    toggle->setCheckable(true);toggle->setChecked(true);
    hand=button("hand",{},"hand","Pan (H)");hand->setCheckable(true);hand->setChecked(true);
    connect(hand,&QPushButton::clicked,this,[this]{
        if(geometryTool!=GeometryTool::None)setGeometryTool(GeometryTool::None);
        else pick(false);
    });
    connect(view,&ImageView::sample,this,[this](QPoint pos){
        const auto &p=photos[index];
        Edit e=p.edit;
        pos=shownGeometry.map(sourceSize()).sourcePixel(pos,shownGeometry.pixels(sourceSize()).size());
        if(!(p.raw?p.raw->pickNeutral(pos,e):pickNeutral(input,pos,e))) {
            QToolTip::showText(QCursor::pos(),"Choose an unclipped midtone");return;
        }
        pick(false);edit(e);
    });
    line->addWidget(toggle);line->addSpacing(4);line->addWidget(divider());line->addSpacing(4);
    line->addWidget(hand);
    line->addStretch();
    auto *minus=button("minus",{},"minus","Zoom out");
    auto *plus=button("plus",{},"plus","Zoom in");
    fit=button("fit","Fit");fit->setCheckable(true);
    actual=button("actual","100%");actual->setCheckable(true);
    connect(minus,&QPushButton::clicked,this,[this]{view->zoom(view->pixelScale()/1.25);});
    connect(plus,&QPushButton::clicked,this,[this]{view->zoom(view->pixelScale()*1.25);});
    connect(fit,&QPushButton::clicked,this,[this]{view->zoom(0);});
    connect(actual,&QPushButton::clicked,this,[this]{view->zoom(1);});
    connect(view,&ImageView::zoomChanged,this,[this]{
        fit->setChecked(view->fit());
        actual->setChecked(!view->fit() && qFuzzyCompare(view->pixelScale(),1.));
        if(!publishing && index>=0 && photos[index].raw && !preview.pixels.isNull())requestRender();
    });
    viewportTimer.setSingleShot(true);
    viewportTimer.setInterval(24);
    connect(view,&ImageView::viewportChanged,this,[this]{
        if(!publishing && index>=0 && photos[index].raw && !original.pixels.isNull() && !viewportTimer.isActive())
            viewportTimer.start();
    });
    connect(&viewportTimer,&QTimer::timeout,this,[this]{
        if(publishing || index<0 || !photos[index].raw)return;
        // Let an in-flight strip land during a long drag. The next request
        // will reuse its overlap and read the latest pointer position.
        if(rendering) {viewportTimer.start();return;}
        if(preview.pixels.size()!=view->fitPixels() || preview.viewport!=view->visiblePixels())requestRender();
    });
    line->addWidget(minus);line->addWidget(fit);line->addWidget(actual);line->addWidget(plus);
    line->addStretch();
    if(hdrOutputEnabled) {
        auto *edrLabel=new QLabel;
        edrLabel->setObjectName("edrStatus");
        edrLabel->setFixedWidth(86);
        edrLabel->hide();
        connect(view,&ImageView::monitorChanged,edrLabel,[edrLabel](const QString &s){
            edrLabel->setVisible(!s.isEmpty());
        },Qt::QueuedConnection);
        edrLabel->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
        edrLabel->setToolTip("Available screen headroom relative to white. The waveform and export always use the full HDR master.");
        connect(view,&ImageView::monitorChanged,edrLabel,&QLabel::setText,Qt::QueuedConnection);
        line->addWidget(edrLabel);
    }
    geometryControls(v,line);
    v->addWidget(tools);
    film=filmstrip();
    v->addWidget(film);
    connect(toggle,&QPushButton::toggled,film,&QWidget::setVisible);
    connect(toggle,&QPushButton::toggled,this,&Window::scheduleThumbnails);
    return w;
}

QWidget *Window::filmstrip() {
    auto *w=panel("stripPanel");w->setFixedHeight(106);
    auto *h=row(w,5,1);
    strip=new QScrollArea;
    strip->setFrameShape(QFrame::NoFrame);
    strip->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    strip->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    strip->setAlignment(Qt::AlignVCenter);
    auto *items=new QWidget;
    thumbs=row(items,1,7);
    thumbs->setSizeConstraint(QLayout::SetFixedSize);
    strip->setWidget(items);
    auto *left=button("stripBack",{},"back","Scroll left"),*right=button("stripNext",{},"next","Scroll right");
    auto *scroll=strip->horizontalScrollBar();
    connect(left,&QPushButton::clicked,this,[scroll]{scroll->triggerAction(QAbstractSlider::SliderPageStepSub);});
    connect(right,&QPushButton::clicked,this,[scroll]{scroll->triggerAction(QAbstractSlider::SliderPageStepAdd);});
    h->addWidget(left);h->addWidget(strip,1);h->addWidget(right);
    return w;
}

void Window::queueThumbnail(int n,bool edited) {
    auto &p=photos[n];
    p.thumbRequest=++thumbSerial;
    p.refreshOffscreen|=edited;
    scheduleThumbnails();
}

void Window::scheduleThumbnails() {
    if(runningThumbs.size()<thumbPool.maxThreadCount() && !thumbTimer.isActive())thumbTimer.start();
}

void Window::refreshThumbnails() {
    if(index<0 || !film->isVisible() || rendering)return;
    // Leave pending requests on the photos. Recheck visibility and use the
    // latest edit when a worker frees up, even during a long multi-photo paste.
    const QRect visible=strip->viewport()->rect().translated(-strip->widget()->pos());
    while(runningThumbs.size()<thumbPool.maxThreadCount()) {
        int best=-1,priority=0;
        for(int n=0;n<photos.size();++n) {
            const auto &p=photos.at(n);
            if(n==index || !p.thumbRequest || runningThumbs.contains(n))continue;
            const int score=(visible.intersects(p.thumb->geometry())?2:0)+int(p.refreshOffscreen);
            if(score>priority) {priority=score;best=n;}
            if(score==3)break;
        }
        if(best<0)return;
        if(importing || QApplication::activeModalWidget()) {scheduleThumbnails();return;}
        startThumbnail(best);
    }
}

void Window::startThumbnail(int n) {
    const auto &p=photos.at(n);
    runningThumbs.insert(n);
    auto *job=new QFutureWatcher<QImage>(this);
    connect(job,&QFutureWatcher<QImage>::finished,this,[this,n,job,ticket=p.thumbRequest]{
        runningThumbs.remove(n);
        job->deleteLater();
        // A replacement folder can reuse the same index. Edits, undo and
        // output-space changes also replace the ticket. The viewer owns its row.
        if(n<photos.size() && n!=index && photos.at(n).thumbRequest==ticket) {
            auto &photo=photos[n];
            const auto image=job->result();
            if(!image.isNull()) {
                photo.thumb->setPreview(image);
                photo.thumb->setToolTip(photo.title+"\n"+photo.name);
            } else photo.thumb->setToolTip(photo.name+"\nCould not refresh preview. Reopen the source.");
            photo.thumbRequest=0;
            photo.refreshOffscreen=false;
        }
        refreshThumbnails();
    });
    // Workers only see snapshots. In particular, WB and Auto Curves are
    // resolved independently from each destination's own sensor samples.
    job->setFuture(QtConcurrent::run(&thumbPool,[path=p.paths[p.sample()?p.edit.displayTarget():0],example=p.sample(),
            crop=p.framing,grade=p.edit,base=p.base,catalog=allLights,space=p.edit.displayTarget()]() -> QImage {
        try {
            if(example)
                return Thumbnail::prepare(origin::render(loadExample(path,space),catalog,grade,space).screen);
            return Thumbnail::prepare(RawPhoto::filmstripPreview(path,crop,base,grade,catalog,space));
        } catch(const std::exception &e) {
            qWarning()<<"Filmstrip preview failed for"<<path<<e.what();
            return {};
        }
    }));
}

void Window::addPhoto(Photo photo,const QImage &image,bool placeholder) {
    int n=photos.size();
    auto *thumb=new Thumbnail(image);
    photo.thumb=thumb;
    photo.thumb->setObjectName("thumb"+QString::number(n));
    photo.thumb->setToolTip(photo.title+"\n"+photo.name);photo.thumb->setAccessibleName(photo.name);
    photo.thumb->setProperty("edited",photo.edit!=photo.base);
    photo.thumb->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(photo.thumb,&QWidget::customContextMenuRequested,this,[this,n](QPoint pos){editMenu(n,pos);});
    connect(photo.thumb,&QPushButton::clicked,this,[this,n,thumb]{clickThumb(n,thumb->modifiers);});
    thumbs->addWidget(photo.thumb);
    photos.append(std::move(photo));
    if(placeholder)queueThumbnail(n,false);
}

void Window::updateSelection() {
    for(int n=0;n<photos.size();++n) {
        auto *thumb=photos[n].thumb;
        thumb->setProperty("active",index==n);
        thumb->setChecked(selected.contains(n));thumb->update();
    }
    const auto &photo=photos[index];
    auto counter=QString("%1 / %2").arg(index+1,2,10,QChar('0')).arg(photos.size());
    if(selected.size()>1)counter+=QString("   ·   %1 selected").arg(selected.size());
    caption->showPhoto(photo.name,counter,photo.raw?captureText(*photo.raw):QString());
}

void Window::clickThumb(int n,Qt::KeyboardModifiers modifiers) {
    if(modifiers.testFlag(Qt::ShiftModifier) && anchor>=0) {
        if(!modifiers.testFlag(Qt::ControlModifier))selected.clear();
        for(int i=std::min(n,anchor);i<=std::max(n,anchor);++i)selected.insert(i);
        if(!selected.contains(index))select(n,true);
    } else if(modifiers.testFlag(Qt::ControlModifier)) {
        if(!selected.contains(n))selected.insert(n);
        else if(selected.size()>1) {
            selected.remove(n);
            if(n==index)select(*std::min_element(selected.begin(),selected.end()),true);
        }
        anchor=n;
    } else select(n);
    updateSelection();
}

void Window::editMenu(int n,QPoint pos) {
    auto *thumb=photos[n].thumb;
    const auto count=selected.contains(n)?selected.size():1;
    auto *menu=new QMenu(thumb);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction("Copy Edits",this,[this,n]{clipboard=photos[n].edit;clipboardRaw=photos[n].rawFile;});
    const auto label=count==1?QString("Paste Edits"):QString("Paste Edits to %1 Photos").arg(count);
    auto *apply=menu->addAction(label);
    apply->setEnabled(clipboard.has_value());
    // Closing the popup releases its mouse grab. A deferred action can now
    // load a new photo without a progress dialog nested inside menu input.
    connect(apply,&QAction::triggered,thumb,[this,n,thumb]{
        if(n>=photos.size() || photos[n].thumb!=thumb)return;
        if(!selected.contains(n))select(n);
        if(selected.contains(n))paste();
    },Qt::QueuedConnection);
    menu->popup(thumb->mapToGlobal(pos));
}

void Window::paste() {
    if(!clipboard || index<0)return;
    grouping=grouped=false;
    for(int n:std::as_const(selected)) {
        auto &p=photos[n];
        Edit next=*clipboard;
        // A copied grade should not move another photo's subject or horizon.
        next.geometry=p.edit.geometry;
        if((p.sample() || !hdrOutputEnabled) && next.outputSpace==hdr::Target)next.outputSpace=p.edit.outputSpace;
        // Keep the destination camera, calibration and any incompatible source.
        if(clipboardRaw!=p.rawFile || next.camera!=p.edit.camera ||
           next.matrixOnly()!=p.base.matrixOnly()) {
            next.sampled=p.edit.sampled;
            if(next.wb=="Sampled")next.wb=p.edit.wb;
        }
        next.camera=p.edit.camera;
        if(p.rawFile?!supportsLight(p.lights,next.lamp):!allLights.lights.contains(next.lamp)) {
            next.lamp=p.edit.lamp;next.locked=p.edit.locked;
            if(next.wb=="Follow source") {next.wb=p.edit.wb;next.sampled=p.edit.sampled;}
            for(const auto &k:data.sections["planck"])next.values[k]=p.edit.values[k];
        }
        if(next==p.edit)continue;
        p.undo.append(p.edit);
        if(p.undo.size()>100)p.undo.removeFirst();
        p.redo.clear();p.edit=next;queueEdits(n);
        p.thumb->setProperty("edited",p.edit!=p.base);p.thumb->update();
    }
    sync();
}

void Window::select(int n,bool preserve) {
    if(n<0 || n>=photos.size())return;
    auto &p=photos[n];
    const int space=p.edit.displayTarget();
    const bool reframed=p.raw && p.raw->framing!=p.framing;
    if(p.rawFile && (!p.raw || p.initialTarget!=space || reframed)) {
        auto raw=p.raw;
        Frame fresh;
        auto error=fileJob(this,"Developing "+p.name+"…",[&,space,catalog=allLights]{
            if(!raw || reframed)raw=RawPhoto::open(p.paths.front(),dataRoot(),p.framing);
            if(raw->defaults(catalog)!=p.base || (!raw->matrixOnly() && raw->profile->lights.keys()!=p.lights))
                fail("The camera or profile changed. Reopen the folder.");
            fresh=raw->render(p.base,catalog,space,false,RenderMode::Preview);
        });
        if(!error.isEmpty()) {
            selected={index};updateSelection();
            QMessageBox::warning(this,"RAW preview",error);return;
        }
        p.size=raw->size();p.raw=std::move(raw);p.initial=std::move(fresh);p.initialTarget=space;
    }
    QImage source=p.raw?p.initial.pixels:loadExample(p.paths[space],space);
    if(source.isNull()) {
        p.thumb->setChecked(n==index);
        QMessageBox::warning(this,"Open photo","Could not read "+p.name+". Check that the file is still available.");
        return;
    }
    bool jump=n!=index;
    if(jump && index>=0) {
        // Keep only the active full-resolution input. In-flight renders own
        // their immutable copy until the watcher drops a superseded frame.
        auto &old=photos[index];
        old.raw.reset();old.initial={};old.initialTarget=-1;
    }
    viewportTimer.stop();displayClip=false;
    if(!preserve) {selected={n};anchor=n;}
    index=n;input=source;
    if(hdrOutputEnabled)static_cast<QStandardItemModel *>(output->model())->item(hdr::Target)->setEnabled(!p.sample());
    setOutputSpace(space);
    welcome->hide();workspace->show();output->setEnabled(true);exportButton->setEnabled(true);
    data=allLights;
    if(p.raw && !p.raw->matrixOnly()) {
        const auto &profile=*p.raw->profile;
        for(auto &ids:data.groups)
            ids.removeIf([&](const QString &id){return !profile.lights.contains(id);});
        data.families.removeIf([&](const QString &group){return data.groups.value(group).isEmpty();});
        for(const auto &a:profile.lights) {
            if(data.lights.contains(a.id))continue;
            Light lamp;
            lamp.id=a.id;lamp.group=a.id=="Honeycomb-4690"?"Honeycomb 4690 K":a.id;
            lamp.cct=a.cct;lamp.duv=a.duv;
            for(auto n:a.power)lamp.spectrum<<n;
            data.lights[lamp.id]=lamp;data.groups[lamp.group]={lamp.id};
            data.families<<lamp.group;
        }
    }
    inspector->source(p.raw?p.raw->defaults(data):data.defaults,bool(p.raw));
    if(jump || !preserve) {
        geometryTool=GeometryTool::None;
        geometryPreview->setChecked(false);
    }
    configureViewer();
    setWindowTitle(p.raw?"Origin 2  ·  "+p.name+"  ·  "+p.edit.camera:"Origin 2  ·  Preview");
    updateSelection();
    QTimer::singleShot(0,this,[this]{strip->ensureWidgetVisible(photos[index].thumb,5,0);});
    pick(false);
    mouseHeld=keyHeld=grouping=grouped=false;
    if(shownGeometry==Geometry{})original=p.raw?p.initial:origin::render(input,data,data.defaults,target,true);
    else original={};
    if(jump || reframed) {
        editZoom=0;
        view->zoom(publishing?1:0);
    }
    present();
    sync();
}

void Window::edit(const Edit &e) {
    auto &p=photos[index];
    if(e==p.edit)return;
    if(!grouping || !grouped) {
        p.undo.append(p.edit);
        if (p.undo.size()>100)p.undo.removeFirst();
    }
    grouped=grouping;
    p.redo.clear();p.edit=e;queueEdits(index);sync();
}

void Window::history(bool forward) {
    auto &p=photos[index];
    auto &from=forward?p.redo:p.undo;
    auto &to=forward?p.undo:p.redo;
    if(from.isEmpty())return;
    to.append(p.edit);p.edit=from.takeLast();queueEdits(index);sync();
}

void Window::chooseOutputSpace(int space) {
    if(index<0 || space<0 || space>=output->count() || space==photos[index].edit.outputSpace)return;
    if(space==hdr::Target && photos[index].sample()) {
        setOutputSpace(target);
        return;
    }
    auto next=photos[index].edit;
    next.outputSpace=space;
    edit(next);
}

void Window::setOutputSpace(int space) {
    target=space;
    const QSignalBlocker block(output);
    output->setCurrentIndex(space);
}

void Window::sync() {
    const auto &p=photos[index];
    const bool spaceChanged=target!=p.edit.displayTarget();
    output->setToolTip(p.edit.outputSpace!=p.edit.displayTarget()
        ? "Using sRGB for this HDR photo. Choose a color space to replace the saved HDR setting." : QString());
    if(spaceChanged) {
        setOutputSpace(p.edit.displayTarget());
        if(p.sample())input=loadExample(p.paths[target],target);
        original={};
    }
    undo->setEnabled(!p.undo.isEmpty());redo->setEnabled(!p.redo.isEmpty());
    p.thumb->setProperty("edited",p.edit!=p.base);p.thumb->update();
    inspector->setEdit(p.edit);
    syncGeometry();
    if(spaceChanged || shownGeometry!=viewerGeometry())configureViewer();
    updatePhotoInfo();
    requestRender();
}

void Window::showPhotoInfo() {
    if(index<0)return;
    if(!photoInfo) {
        photoInfo=new PhotoInfo(this);
        const auto screenArea=screen()->availableGeometry();
        const int height=photos[index].raw?590:340;
        photoInfo->resize(392,std::min(height,screenArea.height()-72));
        // Leave the center of the photograph clear. Remember moves on reopen.
        const QPoint corner=mapToGlobal(QPoint(width()-photoInfo->width()-16,105));
        const QPoint limit=screenArea.bottomRight()-QPoint(photoInfo->width()-1,photoInfo->height()-1);
        photoInfo->move(std::max(screenArea.left(),std::min(corner.x(),limit.x())),
                        std::max(screenArea.top()+32,std::min(corner.y(),limit.y())));
    }
    if(!photoInfo->isVisible()) {
        photoInfo->resetPixel(bool(photos[index].raw));
        photoInfo->show();
        updatePhotoInfo();
    }
    photoInfo->raise();
    photoInfo->activateWindow();
}

void Window::updatePhotoInfo() {
    if(!photoInfo || !photoInfo->isVisible() || index<0)return;
    const auto &p=photos[index];
    if(p.raw) {describeRaw();return;}
    const auto edit=data.effective(p.edit);
    const auto &v=edit.values;
    photoInfo->metadata->setText(QString("<b>%1</b><p>%2<br>%3 × %4 &nbsp;·&nbsp; %5<br>%6 × %7 preview</p>"
        "<p><b>Conversion Settings</b><br>%8 &nbsp;·&nbsp; %9<br>Profile EV &nbsp;%10<br>Exposure &nbsp;%11 EV</p>"
        "<p><b>%12</b><br>%13</p><p style='color:#babdc5'>Bundled examples use rendered pixels. "
        "Scene scopes, recovery and clipping are preview estimates.</p>")
        .arg(p.title.toHtmlEscaped(),p.name.toHtmlEscaped()).arg(p.size.width()).arg(p.size.height())
        .arg("Reference").arg(input.width()).arg(input.height())
        .arg(data.light(p.edit).id,p.edit.wb)
        .arg(v["place"],0,'f',2).arg(v["ev"],0,'f',2).arg(output->currentText(),
             "OpenDRT 1.1.0 reference image"));
}

void Window::describeRaw() {
    const auto &p=photos[index];
    const auto &r=*p.raw;
    const auto edit=data.effective(p.edit);
    auto gains=r.gains(edit);
    const auto &f=preview.pixels.isNull()?original:preview;
    const bool zoomed=!f.viewport.area.isEmpty();
    const bool metal=f.metal && (!zoomed || f.detail.metal);
    const bool camera=f.metalCamera && (!zoomed || f.detail.metalCamera);
    QString renderer="CPU";
    if(f.direct3d && (!zoomed || f.detail.direct3d)) {
        if(f.direct3dCamera && (!zoomed || f.detail.direct3dCamera)) {
            renderer="Direct3D 12 · camera, scene and display";
            renderer+=f.direct3dSensor && (!zoomed || f.detail.direct3dSensor)?
                "<br>Reconstruction · Direct3D 12":"<br>Reconstruction · CPU";
        } else renderer="Direct3D 12 · scene and display<br>Reconstruction and camera · CPU";
        if(LocalTone(edit.values,edit.toneFilter).enabled() || Equalizer(edit.values).enabled)
            renderer+=f.direct3dSpatial && (!zoomed || f.detail.direct3dSpatial)?
                "<br>Spatial filters · Direct3D 12":"<br>Spatial filters · CPU";
        if(edit.autoCurve!=AutoCurve::Off)
            renderer+=f.direct3dAuto?"<br>Auto Curves · Direct3D 12 + CPU":"<br>Auto Curves · CPU";
    }
    if(metal) {
        renderer=camera?"Metal · camera, scene and display":"Metal · scene and display";
        const auto &visible=zoomed?f.detail:f;
        renderer+=visible.metalSensor?"<br>Reconstruction · Metal":"<br>Reconstruction · CPU";
        LocalTone local(edit.values,edit.toneFilter);
        if(local.enabled() || Equalizer(edit.values).enabled) {
            renderer+=visible.metalSpatial?"<br>Spatial filters · Metal":"<br>Spatial filters · CPU";
        }
        if(edit.autoCurve!=AutoCurve::Off)
            renderer+=f.metalAuto?"<br>Auto Curves · Metal + CPU":"<br>Auto Curves · CPU";
    }
    if(edit.film.enabled) {
        if(f.direct3dFilm && (!zoomed || f.detail.direct3dFilm))renderer+="<br>Trichromate · Direct3D 12";
        else if(f.metalFilm && (!zoomed || f.detail.metalFilm))renderer+="<br>Trichromate · Metal";
        else renderer+="<br>Trichromate · CPU";
    }
    QString profileLabel=r.matrixOnly()?r.profile->id:"SSF Works · NN-B + C² PHS";
    if(!r.profile->testSource.isEmpty())
        profileLabel+="<br>Test SSF from "+r.profile->testSource.toHtmlEscaped();
    photoInfo->metadata->setText(QString("<b>%27 &nbsp; · &nbsp; %1</b><p>%2<br>%3 &nbsp; · &nbsp; %4<br>"
        "%5 × %6 %28 → %7 × %8<br>Black %9 &nbsp; · &nbsp; White %10<br>%11 &nbsp; · &nbsp; %12 clipped<br>%13 sites below black</p>"
        "<p><b>Preview renderer</b><br>%31<br>%24 × %25 preview</p>"
        "<p><b>%29</b><br>Revision %14<br>%15 &nbsp; · &nbsp; %16"
        "<br>Gains %17 &nbsp; 1 &nbsp; %18<br>Input scale %19<br>%20</p>"
        "<p>Profile EV &nbsp;%21<br>Scene Exposure &nbsp;%22 EV<br>Profile range extension &nbsp;%23%</p>"
        "<p><b>OpenDRT 1.1.0</b><br>Standard &nbsp; · &nbsp; %26</p>"
        "<p style='color:#bfc1c8'>%30 Shift+J shows display clipping.</p>")
        .arg(r.format,p.name.toHtmlEscaped())
        .arg(r.iso>0?QString("ISO %1").arg(r.iso):QString("ISO —"),
             (r.shutter>0?exposureTime(r.shutter):QString("—"))+
             (r.aperture>0?" &nbsp; · &nbsp; f/"+QString::number(r.aperture,'g',2):QString()))
        .arg(r.sensorSize.width()).arg(r.sensorSize.height()).arg(r.outputSize(edit).width()).arg(r.outputSize(edit).height())
        .arg(r.black[0]).arg(r.white)
        .arg(r.fileCeiling?QString("Detected clipping level %1").arg(r.fileCeiling):QString("Input limit %1").arg(r.limit[0]))
        .arg(r.clipped).arg(r.underBlack)
        .arg(r.profile->revision,p.edit.lamp,p.edit.wb).arg(gains.x,0,'f',4).arg(gains.z,0,'f',4)
        .arg(r.scale,0,'f',6).arg(r.calibrated?"M13 measured · DSC_9435":"Provisional scale · no chart measurement")
        .arg(edit.values["place"],0,'f',2).arg(edit.values["ev"],0,'f',2)
        .arg(f.extensionFraction*100,0,'f',2).arg(f.pixels.width()).arg(f.pixels.height())
        .arg(target==hdr::Target?"Rec.2100 PQ · 1,000 nits · P3-D65 limited · white 203 nits":"100 nits · "+output->currentText())
        .arg(p.edit.camera.toHtmlEscaped(),r.linear?"RGB · "+r.cropSource:r.cfa(),profileLabel,
             r.linear?"J shows clipping in the exported RGB data. The original sensor mask is unavailable.":
                      r.warpPending?"J shows sensor clipping. Sensor geometry retained. DNG lens warp unapplied.":
                      "J shows sensor clipping. Full resolution uses bilinear demosaicing.")
        .arg(renderer));
}
void Window::inspect(QPoint pos) {
    if(!photoInfo || !photoInfo->isVisible() || index<0 || !photos[index].raw)return;
    const auto &r=*photos[index].raw;
    const auto raster=view->nativePixels();
    if(!QRect(QPoint(),raster).contains(pos))return;
    pos=shownGeometry.map(r.size()).sourcePixel(pos,raster);
    bool clipped=false;
    auto rgb=r.camera(pos.x(),pos.y(),&clipped);
    photoInfo->pixel->setText(QString("<b>Camera RGB · %1, %2</b><br>%3 &nbsp; %4 &nbsp; %5<br>%6")
        .arg(pos.x()).arg(pos.y()).arg(rgb.x,0,'f',5).arg(rgb.y,0,'f',5).arg(rgb.z,0,'f',5)
        .arg(clipped?(r.linear?"Clipped input channel":"Clipped sensor contributor"):"Before WB and exposure"));
}

// Publish owns a complete output raster. The standard view instead requests
// visible sensor tiles when the user pans or zooms.
void Window::configureViewer() {
    viewportTimer.stop();
    renderDrag=0;
    publishCache.reset();
    publishBefore={};
    preview={};
    previewEdit.reset();
    const auto &p=photos[index];
    const auto next=viewerGeometry();
    const int turns=next.turns-shownGeometry.turns;
    if(next!=shownGeometry) {
        shownGeometry=next;
        original={};
        view->showFrame({});
    }
    const auto outputSize=shownGeometry.pixels(sourceSize()).size();
    QSize size=p.raw?outputSize:QSize();
    if(publishing) {
        ExportOptions o;
        o.longEdge=inspector->publishEdge();
        size=o.fittedSize(outputSize);
        inspector->setPublishDimensions(size);
    }
    view->setNativeSize(size,turns);
    if(photoInfo)photoInfo->resetPixel(bool(p.raw));
    compare->setToolTip(publishing?"Hold to see the unsharpened resize (Y)":"Hold to see the original (Y)");
    clip->setToolTip(publishing || !p.raw?"Display clipping (J)":p.raw->linear?
        "J · File clipping    Shift+J · Display clipping":"J · Sensor clipping    Shift+J · Display clipping");
}

void Window::finishPreview() {
    auto &p=photos[index];
    previewEdit=p.edit;
    previewEdit->geometry=shownGeometry;
    if(p.raw && !publishing) {
        if(p.initialTarget!=target && shownGeometry==Geometry{}) {
            p.initial=original;
            p.initial.monitor=SkinView::Off;p.initial.skin={};
            p.initial.detail={};p.initial.viewport={};
            p.initialTarget=target;
            input=original.pixels;
        }
    }
    updatePhotoInfo();
    present();
    scheduleThumbnails();
    emit rendered();
}

bool Window::matchesView(const Frame &f) const {
    if(publishing)return f.monitor==skinView && !f.pixels.isNull();
    return f.monitor==skinView && (!photos[index].raw ||
        (f.pixels.size()==view->fitPixels() && f.viewport==view->visiblePixels()));
}

void Window::renderPublish() {
    const auto &photo=photos[index];
    auto grade=photo.edit;
    data.resetGrade(grade,"publish");
    // Source, crop, output space and size changes invalidate the cache in
    // configureViewer. Only upstream edits matter here.
    if(!publishCache || publishCache->grade!=grade) {
        publishCache=std::make_shared<PublishSource>();
        publishCache->grade=grade;
        publishBefore={};
        status->setText("Preparing Publish preview…");
    }
    watcher.setFuture(QtConcurrent::run([base=publishCache,raw=photo.raw,catalog=data,source=input,
                                        settings=photo.edit,space=target,edge=inspector->publishEdge(),
                                        monitor=skinView,before=publishBefore]{
        RenderResult result;
        try {
            if(base->signal.empty()) {
                if(raw)raw->preparePublish(*base,catalog,space,edge);
                else base->fromGallery(origin::render(source,catalog,base->grade,space),space,
                                       !qEnvironmentVariableIsSet("ORIGIN_PREVIEW_CPU"));
            }
            result.reference=before.pixels.isNull() || before.monitor!=monitor?
                base->preview(settings,monitor,true):before;
            result.edited=base->params(settings).amount?base->preview(settings,monitor):result.reference;
            if(before.pixels.isNull())result.thumbnail=Thumbnail::prepare(result.reference.screen);
        } catch(const std::exception &ex) {result.edited.error=QString::fromUtf8(ex.what());}
        return result;
    }));
}

void Window::requestRender() {
    viewportTimer.stop();
    if (rendering) {dirty=true;return;}
    dirty=false;
    const auto &p=photos[index];
    auto settings=p.edit;
    settings.geometry=shownGeometry;
    const bool same=previewEdit && settings==*previewEdit;
    if(same && matchesView(preview)) {finishPreview();return;}
    rendering=true;
    renderDrag=grouping?dragSerial:0;
    if(publishing) {renderPublish();return;}
    const auto fitSize=view->fitPixels();
    const auto visible=view->visiblePixels();
    // Each worker owns an immutable snapshot of its inputs.
    if(p.raw) {
        if(!visible.area.isEmpty() && visible.raster!=preview.viewport.raster)status->setText("Developing visible area…");
        watcher.setFuture(QtConcurrent::run([raw=p.raw,catalog=data,settings,space=target,
                                            fitSize,visible,monitor=skinView,base=original,reuse=same?preview:Frame{}]{
            RenderResult result;
            try {
                auto update=[&](Frame f,const Edit &grade){
                    if(f.pixels.size()!=fitSize || f.monitor!=monitor)
                        f=raw->renderFit(grade,catalog,space,fitSize,RenderMode::Preview,monitor);
                    raw->refine(f,grade,catalog,space,visible);
                    return f;
                };
                auto defaults=raw->defaults(catalog);
                defaults.geometry=settings.geometry;
                defaults.outputSpace=space;
                result.reference=update(base,defaults);
                result.edited=settings==defaults?result.reference:update(reuse,settings);
                if(result.edited.screen.cacheKey()!=reuse.screen.cacheKey())
                    result.thumbnail=Thumbnail::prepare(result.edited.screen);
            } catch(const std::exception &ex) {result.edited.error=QString::fromUtf8(ex.what());}
            return result;
        }));
        return;
    }
    watcher.setFuture(QtConcurrent::run([source=input,catalog=data,settings,space=target,
                                         monitor=skinView,updateBase=original.pixels.isNull() || original.monitor!=skinView]{
        RenderResult result;
        if(updateBase) {
            auto base=catalog.defaults;
            base.geometry=settings.geometry;
            result.reference=origin::render(source,catalog,base,space,true,monitor);
        }
        result.edited=origin::render(source,catalog,settings,space,false,monitor);
        result.thumbnail=Thumbnail::prepare(result.edited.screen);
        return result;
    }));
}

void Window::present(const Frame &edited) {
    bool held=mouseHeld||keyHeld;
    compare->setText(held?(publishing?"Before":"Original"):"Compare");
    const auto &reference=publishing && !publishBefore.pixels.isNull()?publishBefore:original;
    const auto &frame=held || edited.pixels.isNull()?reference:edited;
    status->clear();
    if(clip->isChecked())status->setText(displayClip || frame.sensorMask.isNull()?"Display clipping":
        QString(photos[index].raw->linear?"File · %1 clipped":"Sensor · %1 clipped").arg(photos[index].raw->clipped));
    if(skinView!=SkinView::Off)status->setText("Skin hues  ·  Yellow on guide  ·  Red or green shift");
    auto overlay=[this,&frame](const Rendered &image){
        if(skinView!=SkinView::Off && frame.monitor==skinView && !image.skin.isNull())return image.skin;
        if(!clip->isChecked() || image.screen.isNull())return image.screen;
        if(displayClip || image.sensorMask.isNull())return clippingOverlay(image);
        if(!photos[index].raw->clipped)return image.screen;
        auto shown=image.screen.convertToFormat(QImage::Format_ARGB32);
        for(int y=0;y<shown.height();++y) {
            auto *line=reinterpret_cast<QRgb *>(shown.scanLine(y));
            auto *mask=image.sensorMask.constScanLine(y);
            for(int x=0;x<shown.width();++x)if(mask[x])line[x]=qRgb(255,51,69);
        }
        return shown;
    };
    const bool inspect=skinView!=SkinView::Off || clip->isChecked() ||
                       (geometryTool!=GeometryTool::None && !geometryPreview->isChecked());
    view->showFrame(overlay(frame),overlay(frame.detail),frame.viewport,
                    inspect?QImage():frame.edr,inspect?QImage():frame.detail.edr);
    inspector->display(frame,target);
}

void Window::pick(bool active) {
    if(publishing && active)return;
    if(active && geometryTool!=GeometryTool::None)setGeometryTool(GeometryTool::None);
    view->setPicking(active);
    hand->setChecked(!active && geometryTool==GeometryTool::None);inspector->setPicking(active);
}

void Window::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    inspector->setFixedWidth(std::clamp(qRound(width()*.235),310,380));
}

bool Window::eventFilter(QObject *watched,QEvent *e) {
    if(watched==qApp && e->type()==QEvent::FileOpen) {
        const auto path=static_cast<QFileOpenEvent *>(e)->file();
        if(RawPhoto::accepts(path) || QFileInfo(path).isDir()) {
            finderFiles<<path;openBatch.start();
            return true;
        }
    }
    if(index<0)return QMainWindow::eventFilter(watched,e);
    if(e->type()==QEvent::KeyPress && qobject_cast<QWidget *>(watched) &&
       static_cast<QWidget *>(watched)->window()==this) {
        auto *key=static_cast<QKeyEvent *>(e);
        if(key->modifiers()==Qt::ControlModifier && key->key()>=Qt::Key_0 && key->key()<=Qt::Key_2) {
            const double zoom[]={0,1,.5};
            view->zoom(zoom[key->key()-Qt::Key_0]);return true;
        }
    }
    // Keep Compare active until release, even outside the button.
    if(watched==compare && mouseHeld) {
        if (e->type()==QEvent::MouseMove) return true;
        if (e->type()==QEvent::MouseButtonRelease) {
            auto *mouse=static_cast<QMouseEvent *>(e);
            if(mouse->button()==Qt::LeftButton && !compare->rect().contains(mouse->pos())) {
                mouseHeld=false;compare->setDown(false);present();return true;
            }
        }
    }
    if (keyHeld && e->type()==QEvent::KeyRelease) {
        auto *key=static_cast<QKeyEvent *>(e);
        if(key->key()==Qt::Key_Y && !key->isAutoRepeat()) {
            keyHeld=false;present();
        }
    }
    if ((keyHeld || mouseHeld) && ((watched==this && e->type()==QEvent::WindowDeactivate)
        || (watched==compare && e->type()==QEvent::UngrabMouse))) {
        keyHeld=mouseHeld=false;compare->setDown(false);present();
    }
    return QMainWindow::eventFilter(watched,e);
}

void Window::keyPressEvent(QKeyEvent *e) {
    if(index<0)return QMainWindow::keyPressEvent(e);
    if(!qobject_cast<QLineEdit *>(focusWidget()) && !qobject_cast<QAbstractSpinBox *>(focusWidget())) {
        if(e->matches(QKeySequence::Copy)) {clipboard=photos[index].edit;clipboardRaw=photos[index].rawFile;return;}
        if(e->matches(QKeySequence::Paste)) {paste();return;}
        if(e->matches(QKeySequence::SelectAll)) {
            for(int i=0;i<photos.size();++i)selected.insert(i);
            updateSelection();return;
        }
    }
    if(e->modifiers() & (Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier)
        || qobject_cast<QAbstractSpinBox *>(focusWidget()) || qobject_cast<QLineEdit *>(focusWidget())) {
        QMainWindow::keyPressEvent(e);return;
    }
    if(e->key()==Qt::Key_J && e->modifiers().testFlag(Qt::ShiftModifier) && photos[index].raw) {
        displayClip=!displayClip;
        clip->setChecked(displayClip);present();return;
    }
    if(geometryTool!=GeometryTool::None &&
       (e->key()==Qt::Key_Escape || e->key()==Qt::Key_Enter || e->key()==Qt::Key_Return)) {
        if(!view->cancelGesture())setGeometryTool(GeometryTool::None);
        return;
    }
    if(e->key()==Qt::Key_Escape) {
        inspector->stopSkinMonitor();
        keyHeld=mouseHeld=false;compare->setDown(false);pick(false);present();return;
    }
    if(e->key()==Qt::Key_W) {
        if(!e->isAutoRepeat())pick(hand->isChecked() || geometryTool!=GeometryTool::None);
        return;
    }
    if(e->key()==Qt::Key_Y) {
        if (!e->isAutoRepeat()) {keyHeld=true;present();}
        return;
    }
    static const QMap<int,QString> shortcuts={{Qt::Key_F,"film"},{Qt::Key_H,"hand"},
        {Qt::Key_J,"clip"},{Qt::Key_G,"grid"},{Qt::Key_Left,"prev"},{Qt::Key_Right,"next"},
        {Qt::Key_Minus,"minus"},{Qt::Key_Plus,"plus"},{Qt::Key_Equal,"plus"},{Qt::Key_0,"fit"}};
    if (shortcuts.contains(e->key())) {
        findChild<QPushButton *>(shortcuts.value(e->key()))->click();return;
    }
    if(e->key()==Qt::Key_Question) {
        showDialog(this,"Origin 2  ·  "+qApp->applicationVersion(),paragraph(
            "<p>Click the Origin logo for version and update options.</p>"
            "<b>Y</b> &nbsp; Hold to compare &nbsp; · &nbsp; <b>F</b> &nbsp; Filmstrip &nbsp; · &nbsp; <b>← →</b> &nbsp; Photos"
            "<p><b>W</b> &nbsp; White balance picker &nbsp; · &nbsp; <b>H</b> &nbsp; Pan &nbsp; · &nbsp; <b>Esc</b> &nbsp; Cancel</p>"
            "<p><b>"+QKeySequence(Qt::CTRL|Qt::Key_0).toString(QKeySequence::NativeText)+"</b> &nbsp; Fit &nbsp; · &nbsp; "
            "<b>"+QKeySequence(Qt::CTRL|Qt::Key_1).toString(QKeySequence::NativeText)+"</b> &nbsp; 100% &nbsp; · &nbsp; "
            "<b>"+QKeySequence(Qt::CTRL|Qt::Key_2).toString(QKeySequence::NativeText)+"</b> &nbsp; 50%</p>"
            "<p>Click the filename for photo info. Right-click a thumbnail to copy or paste edits. Click the expand arrows or double-click the waveform for a separate live window.</p>"
            "<p><b>G</b> &nbsp; Grid &nbsp; · &nbsp; <b>J</b> &nbsp; Clipping &nbsp; · &nbsp; <b>0</b> &nbsp; Fit &nbsp; · &nbsp; <b>− +</b> &nbsp; Zoom</p>"
            "<p>Drag crop handles or Shift-drag a new frame. Draw guides across straight edges. "
            "Right-click a guide to change its orientation or delete it. Use the middle mouse button to pan.</p>"
            "Click a setting name for help. Drag a slider label to adjust it. Double-click a slider to reset it."));
        return;
    }
    QMainWindow::keyPressEvent(e);
}

void Window::chooseFiles() {
    if(importing || choosingFiles)return;
#ifdef Q_OS_MACOS
    if(QGuiApplication::platformName()=="cocoa") {chooseNativeFiles();return;}
#endif
    QScopedValueRollback guard(choosingFiles,true);
    QFileDialog dialog(this,"Open RAW photos or a folder");
    dialog.setOption(QFileDialog::DontUseNativeDialog);
    dialog.setFileMode(QFileDialog::ExistingFiles);
    dialog.setNameFilter(RawPhoto::fileFilter());
    if(auto *buttons=dialog.findChild<QDialogButtonBox *>()) {
        auto *folder=buttons->addButton("Open current folder",QDialogButtonBox::ActionRole);
        connect(folder,&QPushButton::clicked,&dialog,[&dialog]{static_cast<QDialog &>(dialog).done(2);});
    }
    const auto result=dialog.exec();
    if(result==2)openFolder(dialog.directory().absolutePath());
    else if(result==QDialog::Accepted)openFiles(dialog.selectedFiles());
}

void Window::dragEnterEvent(QDragEnterEvent *event) {
    for(const auto &url:event->mimeData()->urls()) {
        if(url.isLocalFile() && (RawPhoto::accepts(url.toLocalFile()) || QFileInfo(url.toLocalFile()).isDir())) {
            event->acceptProposedAction();return;
        }
    }
}
void Window::dropEvent(QDropEvent *event) {
    QStringList paths;
    for (const auto &url:event->mimeData()->urls()) if(url.isLocalFile())paths<<url.toLocalFile();
    if(!paths.isEmpty()) {
        openFiles(paths);
        event->acceptProposedAction();
    }
}
void Window::restoreFolder() {
    if(importing || choosingFiles || !finderFiles.isEmpty())return;
    auto last=QSettings().value("lastFolder").toString();
    if(!last.isEmpty() && QFileInfo(last).isDir())loadDirectory(last,true);
}
void Window::openFolder(const QString &path) {loadDirectory(path,false);}

static QStringList folderPhotos(const QString &path) {
    QStringList files;
    QDir dir(path);
    for(const auto &entry:dir.entryInfoList(QDir::Files|QDir::Readable,QDir::Name|QDir::IgnoreCase)) {
        if(RawPhoto::accepts(entry.fileName()))files<<entry.absoluteFilePath();
    }
    return files;
}

void Window::loadDirectory(const QString &path,bool silent) {
    if(path.isEmpty())return;
    const auto files=folderPhotos(path);
    if(files.isEmpty()) {
        if(!silent)QMessageBox::information(this,"Open","This folder contains no supported RAW files.");
        return;
    }
    importPhotos(files,true,silent);
}

void Window::openFiles(const QStringList &paths) {
    if(paths.isEmpty())return;
    if(paths.size()==1 && QFileInfo(paths.first()).isDir()) {openFolder(paths.first());return;}
    // The native picker also permits mixed selections. Expand directories
    // once and import the union as one batch with no duplicate paths.
    if(std::any_of(paths.cbegin(),paths.cend(),[](const auto &p){return QFileInfo(p).isDir();})) {
        QStringList batch;
        for(const auto &path:paths) {
            if(QFileInfo(path).isDir())batch.append(folderPhotos(path));
            else if(RawPhoto::accepts(path))batch<<QFileInfo(path).absoluteFilePath();
        }
        batch.removeDuplicates();
        if(batch.isEmpty())notifyUser("No supported RAW files in this selection.",5500);
        else importPhotos(batch,true);
        return;
    }
    QStringList fresh;
    QString first;
    QSet<QString> known;
    for(const auto &p:std::as_const(photos))known.insert(p.paths.first());
    for(const auto &path:paths) {
        if(!RawPhoto::accepts(path))continue;
        const auto absolute=QFileInfo(path).absoluteFilePath();
        if(first.isEmpty())first=absolute;
        if(!known.contains(absolute)) {fresh<<absolute;known.insert(absolute);}
    }
    if(first.isEmpty()) {
        notifyUser("Open a supported RAW photograph or Linear DNG.",5500);
        return;
    }
    if(!fresh.isEmpty())importPhotos(fresh,false);
    else for(int i=0;i<photos.size();++i)
        if(photos[i].paths.first()==first) {select(i);break;}
}

void Window::importPhotos(const QStringList &paths,bool replace,bool silent) {
    QScopedValueRollback guard(importing,true);
    if(replace && !flushEdits()) {
        if(QMessageBox::warning(this,"Unsaved edits","Some edits could not be saved. Switch folders and discard them?",
             QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Discard)return;
        pending.clear();
    }
    struct Imported {
        QString path;
        Photo photo;
        QImage image;
        QString error;
        bool placeholder=false,upgraded=false;
    };
    // Each job owns one stable slot. Publish results in input order only after
    // every job has finished, regardless of decode times or individual failures.
    std::vector<Imported> imported;
    std::atomic_int completed=0;
    auto error=fileJob(this,replace?"Opening folder…":"Opening photographs…",[&,catalog=allLights]{
        imported.reserve(paths.size());
        for(const auto &path:paths)imported.push_back({path});
        // Missing embedded previews require a full unpack and render. Bound
        // those separately so a folder of large Linear DNGs cannot exhaust RAM.
        QSemaphore decodes(2);
        auto load=[&](Imported &entry,bool first) {
            const auto &path=entry.path;
            auto &p=entry.photo;
            try {
                QFileInfo file(path);
                p.name=file.fileName();p.paths={file.absoluteFilePath()};p.rawFile=true;
                p.base=catalog.defaults;
                std::optional<QByteArray> snapshot;
                try {
                    p.lastSaved=readSidecar(p.paths.first(),&snapshot);
                    p.framing=Framing(p.lastSaved.value("framing").toInt());
                } catch(const std::exception &) {p.rejectedSidecar=snapshot;}
                QString matrixCamera;
                if(!first)entry.image=RawPhoto::thumbnail(path,p.base,p.lights,matrixCamera);
                entry.placeholder=!entry.image.isNull();
                QSemaphoreReleaser permit;
                std::shared_ptr<RawPhoto> raw;
                if(!entry.placeholder) {
                    decodes.acquire();
                    permit=QSemaphoreReleaser(decodes);
                    raw=RawPhoto::open(path,dataRoot(),p.framing);
                    p.size=raw->size();p.base=raw->defaults(catalog);
                    matrixCamera=raw->matrixCamera;
                    p.lights=raw->matrixOnly()?QStringList{p.base.lamp}:raw->profile->lights.keys();
                }
                p.title=p.base.camera;
                p.edit=p.base;
                try {entry.upgraded=restoreSettings(p.lastSaved,catalog,p.edit,p.lights,matrixCamera);}
                catch(const std::exception &) {p.rejectedSidecar=snapshot;}
                if(raw) {
                    const int t=p.edit.displayTarget();
                    auto frame=raw->render(first?p.base:p.edit,catalog,t,false,RenderMode::Preview);
                    entry.image=frame.screen.scaled(320,320,Qt::KeepAspectRatio,Qt::SmoothTransformation);
                    if(first) {
                        p.raw=std::move(raw);p.initial=std::move(frame);p.initialTarget=t;
                    }
                }
            } catch(const std::exception &ex) {
                entry.error=QFileInfo(path).fileName()+" — "+QString::fromUtf8(ex.what());
            }
            ++completed;
        };

        // Keep the first decodable RAW for the viewer and its profile alive
        // for the rest of the batch. A failed first file never wins selection.
        auto next=imported.begin();
        while(next!=imported.end()) {
            auto &entry=*next++;
            load(entry,true);
            if(entry.error.isEmpty())break;
        }
        if(next==imported.end())return;
        QThreadPool pool;
        pool.setMaxThreadCount(std::clamp(QThread::idealThreadCount(),1,6));
        QtConcurrent::blockingMap(&pool,next,imported.end(),[&](Imported &entry){load(entry,false);});
    },&completed,paths.size());
    if(!error.isEmpty()) {if(!silent)QMessageBox::warning(this,"Open photographs",error);return;}
    QStringList bad;
    int upgraded=0;
    for(const auto &entry:imported) {
        if(!entry.error.isEmpty())bad<<entry.error;
        else upgraded+=entry.upgraded;
    }
    const auto opened=paths.size()-bad.size();
    if(opened) {
        if(replace) {
            for(auto &photo:photos) {
                if(!photo.sample())histories[photo.paths.first()]=static_cast<const History &>(photo);
                thumbs->removeWidget(photo.thumb);
                photo.thumb->hide();photo.thumb->setParent(nullptr);photo.thumb->deleteLater();
            }
            photos.clear();index=anchor=-1;selected.clear();
            strip->horizontalScrollBar()->setValue(0);
        }
        int first=photos.size();
        for(auto &entry:imported) {
            if(!entry.error.isEmpty())continue;
            auto &p=entry.photo;
            auto saved=histories.constFind(p.paths.front());
            if(saved!=histories.cend() && saved->edit==p.edit) {
                p.undo=saved->undo;p.redo=saved->redo;
            }
            addPhoto(std::move(p),entry.image,entry.placeholder);
        }
        select(first);
        if(replace && index>=0)QSettings().setValue("lastFolder",QFileInfo(photos[index].paths.first()).absolutePath());
    }
    QStringList messages;
    if(upgraded)messages<<QString("Restored earlier edits with the installed SSF profile. Color may differ on %1 %2.")
        .arg(upgraded).arg(upgraded==1?"photo":"photos");
    if(!bad.isEmpty() && !silent) {
        const auto details=bad.mid(0,8).join("\n");
        if(!opened) {
            QMessageBox::warning(this,"Open photographs","No supported photos could be opened.\n\n"+details);
            return;
        }
        messages.prepend(QString("Opened %1 · Skipped %2").arg(opened).arg(bad.size()));
        notifyUser(messages.join(" · "),12000);
        notification->setToolTip(details);
    } else if(upgraded)notifyUser(messages.first(),12000);
}

namespace {
// Demo gallery items only have pre-rendered assets. Read all available pixels
// from the chosen asset instead of the scaled viewer copy.
void saveExample(const QString &source,const QString &name,const Edit &edit,const Catalog &catalog,
                 int target,const QString &file,const ExportOptions &options) {
    QJsonObject record{{"format","origin-preview-1"},{"source",name},{"target",target?"Display P3":"sRGB"},
        {"illuminant",catalog.light(edit).id},{"settings",edit.json()},{"profileEvMode","visible-pre-profile"}};
    if(options.format==FileFormat::Recipe) {
        const auto bytes=QJsonDocument(record).toJson();
        QSaveFile out(file);
        if(!out.open(QIODevice::WriteOnly) || out.write(bytes)!=bytes.size() || !out.commit())fail(out.errorString());
        return;
    }
    if(options.format!=FileFormat::Png)fail("The gallery supports PNG and edit recipes.");
    checkExportRecord(file);
    QImageReader reader(source);reader.setAutoTransform(true);
    auto image=reader.read().convertToFormat(QImage::Format_ARGB32);
    if(image.isNull())fail(reader.errorString());
    image.setColorSpace(targetSpace(target));
    auto result=render(image,catalog,edit,target);
    if(options.longEdge) {
        PublishSource base;
        base.fromGallery(result,target,options.gpu && !qEnvironmentVariableIsSet("ORIGIN_EXPORT_CPU"));
        record["publishApplied"]=base.params(edit).amount>0;
        record["longEdge"]=options.longEdge;
        result=base.preview(edit,SkinView::Off);
    }
    if(catalog.effective(edit).autoCurve!=AutoCurve::Off)record["autoLevels"]=result.levels.json();
    QSaveFile out(file);
    if(!out.open(QIODevice::WriteOnly) || !result.pixels.save(&out,"PNG") || !out.commit())
        fail("Could not write PNG output.");
    writeExportRecord(file,record);
}
}

bool Window::save(const QString &path,bool recipe,QString *error) const {
    ExportOptions options;
    options.format=recipe?FileFormat::Recipe:FileFormat::Png;
    *error=exportFiles({index},path,options,target,exportButton);
    return error->isEmpty();
}

QString Window::exportSelection(const QString &dest,const ExportOptions &options,std::optional<int> space,QWidget *parent) const {
    auto ordered=selected.values();
    std::sort(ordered.begin(),ordered.end());
    return exportFiles(ordered,dest,options,space,parent?parent:exportButton);
}

QString Window::exportFiles(const QList<int> &order,const QString &dest,const ExportOptions &options,
                            std::optional<int> space,QWidget *parent) const {
    // A full-resolution job snapshots the edits directly, even when the
    // preview worker is still showing the previous drag position.
    if(order.isEmpty() || index<0)return "Select a photo to export.";
    const bool batch=order.size()>1;
    if(batch && !QFileInfo(dest).isDir())return "Choose a destination folder.";
    if(!batch) {
        if(QFileInfo(dest).isSymLink())return "Choose a different output path.";
        for(const auto &p:photos)if(!p.sample() && QFileInfo(p.paths.first())==QFileInfo(dest))
            return "Choose another filename to preserve your source.";
    }
    struct Item {
        QString name,path;
        Edit edit,base;
        Framing framing;
        bool example;
        std::shared_ptr<RawPhoto> loaded;
        QString file,error;
    };
    std::vector<Item> jobs;
    jobs.reserve(order.size());
    for(int n:order) {
        const auto &p=photos[n];
        const int output=space.value_or(p.edit.displayTarget());
        try {validateDisplayTarget(output);}
        catch(const std::exception &ex) {return QString::fromUtf8(ex.what());}
        if(output==hdr::Target && p.sample())return "HDR needs a RAW source.";
        jobs.push_back({p.name,p.paths[p.sample()?output:0],p.edit,p.base,p.framing,p.sample(),p.raw});
        jobs.back().edit.outputSpace=output;
    }
    std::atomic_int done=0;
    return fileJob(parent,"Exporting",[&jobs,options,batch,dest,catalog=allLights,&done]{
        // Assign suffixes in filmstrip order, even if the second photo with
        // the same basename finishes first. No worker mutates this name set.
        QSet<QString> reserved;
        for(auto &job:jobs) {
            try {job.file=batch?nextExportPath(dest,job.name,options,&reserved):dest;}
            catch(const std::exception &ex) {job.error=QString::fromUtf8(ex.what());}
        }
        auto saveOne=[&](Item &job) {
            try {
                if(job.error.isEmpty()) {
                    if(batch && !exportPathAvailable(job.file,options))
                        fail("The destination is now in use.");
                    const int space=job.edit.outputSpace;
                    if(job.example)saveExample(job.path,job.name,job.edit,catalog,space,job.file,options);
                    else {
                        const auto raw=job.loaded?job.loaded:RawPhoto::open(job.path,dataRoot(),job.framing);
                        if(raw->framing!=job.framing || raw->defaults(catalog)!=job.base)
                            fail("Source or camera profile changed. Reopen the folder.");
                        raw->exportImage(job.file,job.edit,catalog,space,options);
                    }
                }
            } catch(const std::exception &ex) {job.error=QString::fromUtf8(ex.what());}
            ++done;
        };
        if(!batch)saveOne(jobs.front());
        else {
            // CPU development and JPEG XL already parallelize within each photo.
            int limit=std::min(2,photoWorkers());
#ifdef Q_OS_MACOS
            if(options.gpu && !qEnvironmentVariableIsSet("ORIGIN_EXPORT_CPU") && options.format!=FileFormat::Jxl &&
               options.format!=FileFormat::Avif && options.format!=FileFormat::Exr)
                limit=photoWorkers();
#endif
            QThreadPool pool;
            pool.setMaxThreadCount(limit);
            QtConcurrent::blockingMap(&pool,jobs.begin(),jobs.end(),saveOne);
        }
        QStringList failures;
        for(const auto &job:jobs)
            if(!job.error.isEmpty())failures<<job.name+" — "+job.error;
        if(!failures.isEmpty()) {
            auto count=QString("%1 of %2 exported.\n\n").arg(qsizetype(jobs.size())-failures.size()).arg(jobs.size());
            fail((batch?count:QString())+failures.mid(0,8).join("\n"));
        }
    },&done,jobs.size());
}

void Window::exportDialog() {
    if(index<0 || selected.isEmpty())return;
    const bool batch=selected.size()>1;
    const bool raw=std::all_of(selected.cbegin(),selected.cend(),[&](int n){return photos[n].rawFile;});
    const bool mixed=std::any_of(selected.cbegin(),selected.cend(),[&](int n){return photos[n].edit.displayTarget()!=target;});
    const bool hdrSelection=std::any_of(selected.cbegin(),selected.cend(),[&](int n){return photos[n].edit.displayTarget()==hdr::Target;});
    const int space=hdrSelection?hdr::Target:target;
    auto options=ExportDialog::lastUsed(space);
    if(publishing)options.longEdge=inspector->publishEdge();
    else if(pendingFit>=0)options.longEdge=pendingFit;
    auto *dialog=new ExportDialog(this,selected.size(),raw,space,options,mixed);
    const int previousEdge=inspector->publishEdge(),previousFit=pendingFit;
    connect(dialog,&ExportDialog::fitChanged,this,[this](int edge){
        if(edge)inspector->setPublishEdge(edge);
    });
    connect(dialog,&QDialog::rejected,this,[this,previousEdge,previousFit]{
        inspector->setPublishEdge(previousEdge);
        pendingFit=previousFit;
    });
    // A batch override belongs to the export only. A single-photo choice
    // also updates the live preview and that photo's edit.
    if(!batch)connect(dialog,&ExportDialog::spaceChanged,this,&Window::chooseOutputSpace);
    connect(dialog->save,&QPushButton::clicked,dialog,[this,dialog,batch]{
        const auto o=dialog->options();
        const auto &photo=photos[index];
        const auto start=ExportDialog::lastFolder(photo.sample()?QDir::homePath():QFileInfo(photo.paths.first()).absolutePath());
        QString dest;
        if(batch)dest=QFileDialog::getExistingDirectory(dialog,"Export to folder",start);
        else {
            const auto suggested=nextExportPath(start,photo.name,o);
            dest=QFileDialog::getSaveFileName(dialog,"Export",suggested,o.filter());
            if(dest.isEmpty())return;
            const auto ext=QFileInfo(dest).suffix().toLower();
            if("."+ext!=o.suffix() && !(o.suffix()==".tif" && ext=="tiff") &&
               !(o.format==FileFormat::Jpeg && ext=="jpeg")) {
                dest+=o.suffix();
                if(QFileInfo::exists(dest)) {
                    QMessageBox::warning(dialog,"Export","This filename is already in use.");return;
                }
            }
        }
        if(dest.isEmpty())return;
        const auto error=exportSelection(dest,o,dialog->exportSpace(),dialog);
        if(!error.isEmpty())QMessageBox::warning(dialog,"Export failed",error);
        else {
            if(o.format!=FileFormat::Recipe)pendingFit=-1;
            ExportDialog::remember(o,batch?dest:QFileInfo(dest).absolutePath(),dialog->displayTarget());
            notifyUser(batch?QString("Exported %1 photos to %2").arg(selected.size()).arg(QDir(dest).dirName()):
                             "Exported "+QFileInfo(dest).fileName());
            dialog->accept();
        }
    });
    dialog->open();
}
} // namespace origin
