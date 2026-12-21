#pragma once

#include "inspector.h"
#include "raw.h"
#include <optional>

namespace origin {
class Window : public QMainWindow {
    Q_OBJECT
public:
    explicit Window(bool gallery=false);
    ~Window() override;
    void restoreFolder();
    bool empty() const {return photos.isEmpty();}
    void openFolder(const QString &path);
    void openFiles(const QStringList &paths);
    bool ready() const {return !rendering && !viewportTimer.isActive() && !preview.pixels.isNull();}
    QString exportSelection(const QString &dest,const ExportOptions &,int space,QWidget *parent=nullptr) const;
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
        bool rawFile=false,protectedSidecar=false;
        QJsonObject lastSaved;
        std::shared_ptr<RawPhoto> raw;
        Frame initial;
        int initialTarget=-1;
        QPushButton *thumb=nullptr;
        bool sample() const {return paths.size()==2;}
        QImage load(int target) const;
    };
    const Catalog allLights;
    Catalog data=allLights;
    QVector<Photo> photos;
    QHash<QString,History> histories;
    QTimer autosave,openBatch;
    QStringList finderFiles;
    bool importing=false;
    QSet<int> pending;
    QWidget *workspace,*welcome;
    bool flushEdits();
    void queueEdits(int n);
    QString exportFiles(const QList<int> &,const QString &,const ExportOptions &,int,QWidget *) const;
    QSet<int> selected;
    std::optional<Edit> clipboard;
    bool clipboardRaw=false;
    int index=-1,target=0,anchor=-1;
    bool grouping=false,grouped=false,mouseHeld=false,keyHeld=false;
    QImage input;
    Frame original,preview;
    std::optional<Edit> previewEdit;
    void finishPreview();
    struct RenderResult {Frame edited,reference;};
    QFutureWatcher<RenderResult> watcher;
    bool rendering=false,dirty=false;
    bool displayClip=false;
    QTimer viewportTimer;
    Inspector *inspector;
    ImageView *view;
    QLabel *name,*count,*status;
    QScrollArea *strip;
    QHBoxLayout *thumbs;
    QWidget *film;
    QPushButton *prev,*next,*compare,*clip,*fit,*actual,*hand,*undo,*redo,*exportButton;
    QComboBox *output,*framing;
    QWidget *header();
    QWidget *viewer();
    QWidget *filmstrip();
    void addPhoto(Photo photo,const QImage &img);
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
    void describeRaw();
    void inspect(QPoint pos);
    void present();
    void pick(bool active);
    void chooseFiles();
#ifdef Q_OS_MACOS
    void chooseNativeFiles();
#endif
    void exportDialog();
};
}
