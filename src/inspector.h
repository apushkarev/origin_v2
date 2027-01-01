#pragma once
#include "scopes.h"

namespace origin {
class Inspector : public QWidget {
    Q_OBJECT
public:
    explicit Inspector(const Catalog &catalog);
    void setEdit(const Edit &edit);
    void source(const Edit &defaults,bool raw);
    void setPicking(bool active);
    void leavePublish() {editTab->click();}
    int publishEdge() const;
    void setPublishEdge(int edge);
    void setPublishDimensions(QSize size);
    void stopSkinMonitor() {scopes->stopSkinMonitor();}
    void display(const Frame &frame, int target);
    const Frame &displayedFrame() const {return frame;}
signals:
    void publishChanged(bool active);
    void publishSizeChanged(int edge);
    void edited(Edit value);
    void pickRequested(bool enabled);
    void skinChanged(SkinView mode);
    void beginEdit();
    void endEdit();
protected:
    bool eventFilter(QObject *watched,QEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
private:
    void selectFilm();
    const Catalog &catalog;
    Edit current,defaults;
    bool raw=false;
    int target=0;
    Frame frame;
    QVBoxLayout *stack;
    QComboBox *stock,*paper,*filmMode;
    QAbstractButton *editTab;
    QPushButton *filmOn;
    QWidget *filmControls;
    Segments *beforeChannel;
    CurveEditor *beforeCurve;
    QWidget *filmMaster();
    void simulation();
    Scopes *scopes;
    QComboBox *family,*recovery,*publishSize;
    QLabel *publishPixels;
    Segments *wbMode;
    bool picking=false;
    void refreshWhiteBalance();
    LightGrid *swatches;
    QPushButton *lock,*spectrum,*picker;
    QMap<QString,QPushButton *> switches;
    QMap<QString,QWidget *> bodies;
    QMap<QString, SliderRow *> controls;
    Segments *space,*channel;
    QPushButton *legacyTone;
    CurveEditor *curve;
    QPushButton *perChannel,*darkLight;
    QVBoxLayout *section(QString key,bool open=true);
    void setting(QVBoxLayout *v,QString key,QString label,QWidget *widget);
    void addSliders(QVBoxLayout *v,QString section);
    void conversion();
    void localTone();
    void autoCurves();
    void curves();
    void refreshCurve();
    void showHelp(QString key);
    void reset(QString key);
};
}
