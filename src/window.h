#pragma once

#include "inspector.h"
#include "raw.h"
#include <QThreadPool>
#include <optional>
#include <functional>

namespace origin {
class PhotoCaption;
class PhotoInfo;
class Thumbnail;
// Installed release builds supply native callbacks. Tests and development
// builds keep the release link without starting a network client.
struct UpdateActions {
    std::function<void()> check;
    std::function<bool()> automatic;
    std::function<void(bool)> setAutomatic;
};
class Window : public QMainWindow {
    Q_OBJECT
public:
    explicit Window(bool gallery=false);
    ~Window() override;
    void enableUpdates(const UpdateActions &actions);
    bool updateBusy() const;
    bool prepareForUpdate();
    void restoreFolder();
    bool empty() const {return photos.isEmpty();}
    void openFolder(const QString &path);
    void openFiles(const QStringList &paths);
    bool ready() const {return !rendering && !viewportTimer.isActive() && !preview.pixels.isNull();}
    QString exportSelection(const QString &dest,const ExportOptions &,std::optional<int> space=std::nullopt,QWidget *parent=nullptr) const;
    bool save(const QString &path, bool recipe, QString *error) const;
signals:
    void rendered();
protected:
    void closeEvent(QCloseEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    bool eventFilter(QObject *watched,QEvent *e) override;
private:
    struct History {
        Framing framing=Framing::Camera;
        Edit edit;
        QList<Edit> undo,redo;
    };
    struct Photo : History {
        QString name, title;
        QStringList paths,lights;
        QSize size;
        Edit base;
        bool rawFile=false;
        std::optional<QByteArray> rejectedSidecar;
        QJsonObject lastSaved;
        std::shared_ptr<RawPhoto> raw;
        Frame initial;
        int initialTarget=-1;
        Thumbnail *thumb=nullptr;
        bool sample() const {return paths.size()==2;}
        quint64 thumbRequest=0;
        bool refreshOffscreen=false;
    };
    const Catalog allLights;
    Catalog data=allLights;
    QVector<Photo> photos;
    QHash<QString,History> histories;
    QTimer autosave,openBatch;
    QStringList finderFiles;
    bool importing=false,choosingFiles=false;
    QSet<int> pending;
    QWidget *workspace,*welcome;
    QMenu *appMenu;
    bool flushEdits();
    void queueEdits(int n);
    QString exportFiles(const QList<int> &,const QString &,const ExportOptions &,std::optional<int>,QWidget *) const;
    QSet<int> selected;
    std::optional<Edit> clipboard;
    bool clipboardRaw=false;
    int index=-1,target=0,anchor=-1;
    bool grouping=false,grouped=false,mouseHeld=false,keyHeld=false;
    QImage input;
    Frame original,preview;
    bool publishing=false;
    double editZoom=0;
    int pendingFit=-1;
    std::shared_ptr<PublishSource> publishCache;
    Frame publishBefore;
    void setOutputSpace(int space);
    void chooseOutputSpace(int space);
    void configureViewer();
    void renderPublish();
    std::optional<Edit> previewEdit;
    void finishPreview();
    bool matchesView(const Frame &frame) const;
    struct RenderResult {Frame edited,reference;QImage thumbnail;};
    QFutureWatcher<RenderResult> watcher;
    bool rendering=false,dirty=false;
    quint64 dragSerial=0,renderDrag=0;
    bool displayClip=false;
    SkinView skinView=SkinView::Off;
    QTimer viewportTimer;
    Inspector *inspector;
    ImageView *view;
    PhotoCaption *caption;
    PhotoInfo *photoInfo=nullptr;
    QLabel *status,*notification;
    QPropertyAnimation *fade;
    void notifyUser(const QString &message,int duration=3600);
    QScrollArea *strip;
    QHBoxLayout *thumbs;
    QWidget *film;
    QPushButton *prev,*next,*compare,*clip,*fit,*actual,*hand,*undo,*redo,*exportButton;
    QComboBox *output,*cropAspect;
    QPushButton *cropButton,*perspectiveButton,*resetCrop,*resetPerspective,*geometryPreview;
    QLabel *cropLabel,*geometryStatus;
    QWidget *geometryBar;
    GeometryTool geometryTool=GeometryTool::None;
    Geometry shownGeometry;
    void geometryControls(QVBoxLayout *viewer,QHBoxLayout *tools);
    void applyGeometry(const Geometry &geometry);
    void setGeometryTool(GeometryTool mode);
    void showCropSize(QSize size);
    void showGuideStatus(const Geometry &guides);
    void syncGeometry();
    Geometry viewerGeometry() const;
    QSize sourceSize() const;
    QWidget *header();
    QWidget *viewer();
    QWidget *filmstrip();
    QTimer thumbTimer;
    QThreadPool thumbPool;
    QSet<int> runningThumbs;
    quint64 thumbSerial=0;
    void queueThumbnail(int n,bool edited);
    void scheduleThumbnails();
    void refreshThumbnails();
    void startThumbnail(int n);
    void addPhoto(Photo photo,const QImage &img,bool placeholder);
    void importPhotos(const QStringList &paths,bool replace,bool silent=false);
    void loadDirectory(const QString &path,bool silent);
    void select(int n,bool preserve=false);
    void clickThumb(int n,Qt::KeyboardModifiers modifiers);
    void updateSelection();
    void editMenu(int n,QPoint pos);
    void paste();
    void edit(const Edit &value);
    void sync();
    void history(bool forward);
    void requestRender();
    void showPhotoInfo();
    void updatePhotoInfo();
    void describeRaw();
    void inspect(QPoint pos);
    void present() {present(preview);}
    void present(const Frame &edited);
    void pick(bool active);
    void chooseFiles();
#ifdef Q_OS_MACOS
    void chooseNativeFiles();
#endif
    void exportDialog();
};
}
