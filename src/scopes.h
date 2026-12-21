#pragma once
#include "widgets.h"

namespace origin {
ScopeBins histogramBins(const Frame &frame,bool *accelerated=nullptr);
QImage vectorImage(const Frame &frame,int side,bool scene,int gain,bool lowPass,bool *accelerated=nullptr,bool isolate=false);
QImage waveImage(const Frame &frame,QSize size,bool scene,int mode,bool lowPass,bool *accelerated=nullptr);
class Scopes : public QWidget {
    Q_OBJECT
public:
    Scopes();
    void setFrame(const Frame &frame);
    void stopSkinMonitor();
signals:
    void skinChanged(SkinView mode);
protected:
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *,QEvent *) override;
private:
    Frame frame;
    Segments *types, *domain;
    QComboBox *histogram,*wave,*magnify;
    QPushButton *skin,*monitor,*lowPass,*vectorLowPass,*expand;
    QPointer<QLabel> large;
    void enlarge();
    QLabel *plot;
    void redraw();
};

class CurveEditor : public QWidget {
    Q_OBJECT
public:
    CurveEditor();
    void refresh(const Frame &frame, const Curve &curve, int space, int channel);
    void selectPoint(int index);
signals:
    void edited(Curve curve);
    void beginEdit();
    void endEdit();
protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
private:
    int space=0,channel=0,selected=-1;
    Frame frame;
    Curve curve;
    QPointF fromWidget(QPointF p) const;
};
QWidget *spectrumPlot(const Light &light);
}
