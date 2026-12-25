#pragma once
#include "processing.h"
#include "edr.h"
#include <QtWidgets>

namespace origin {
QIcon glyph(const QString &key, QColor normal = QColor("#bfc1c8"));
QPushButton *button(QString name, QString text, QString icon = {}, QString tip = {});
QComboBox *combo(QString name, const QStringList &items, bool flat=false);
QHBoxLayout *row(QWidget *parent, int margin=0, int gap=4);
QVBoxLayout *column(QWidget *parent, int gap=0);
QFrame *panel(QString name);
void styleApp(QApplication &app);
void showDialog(QWidget *owner, const QString &title, QWidget *body);
QLabel *paragraph(QString html);

class Segments : public QWidget {
    Q_OBJECT
public:
    Segments(QString key, QStringList options, int initial=0);
    QPushButton *option(int index) const {return static_cast<QPushButton *>(group->button(index));}
    void select(int index);
    int index() const;
signals:
    void selected(int index);
private:
    QButtonGroup *group;
};

class SliderRow : public QWidget {
    Q_OBJECT
public:
    SliderRow(QString key, const SliderSpec &spec);
    void updateValue(double value, bool enabled);
signals:
    void help();
    void beginEdit();
    void changed(double value);
    void endEdit();
protected:
    bool eventFilter(QObject *, QEvent *) override;
private:
    SliderSpec spec;
    QPushButton *name;
    QSlider *slider;
    QDoubleSpinBox *number;
    bool dragging = false;
    QPoint dragStart;
    double originValue=0;
};

class ImageView : public QWidget {
    Q_OBJECT
public:
    ImageView();
    void showFrame(const QImage &image,const QImage &detail={},Viewport where={},
                   const QImage &hdrImage={},const QImage &hdrDetail={});
    QSize fitPixels() const;
    Viewport visiblePixels() const;
    Viewport hdrTile() const {return extendedDetail.isNull()?Viewport{}:where;}
    double pixelScale() const {return ratio()*devicePixelRatioF();}
    QSize nativePixels() const {return nativeSize;}
    void setNativeSize(QSize size) {nativeSize=size;}
    void setPicking(bool value);
    void setGrid(bool value);
    void zoom(double ratio, QPointF anchor = {-1,-1});
    double ratio() const;
    bool fit() const {return scale==0;}
    QRectF bounds() const;
signals:
    void sample(QPoint pos);
    void hovered(QPoint pos);
    void zoomChanged();
    void viewportChanged();
    void monitorChanged(QString text);
protected:
    void paintEvent(QPaintEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void resizeEvent(QResizeEvent *) override;
private:
    QImage frame,detail,extended,extendedDetail;
    std::unique_ptr<EdrSurface> surface;
    QTimer monitorTimer;
    float headroom=0;
    QString monitorLabel;
    Viewport where;
    bool event(QEvent *event) override;
    QSize nativeSize;
    double scale=0;
    bool picking=false, grid=false;
    QPointF pan, start;
    void restrictPan();
};

class LightGrid : public QWidget {
    Q_OBJECT
public:
    explicit LightGrid(const Catalog &data);
    void refresh(QString family, QString active, int target, bool locked);
signals:
    void selected(QString id);
protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
private:
    const Catalog &catalog;
    QStringList ids;
    QString active, family;
    int target=0, cols=1, cellHeight=60;
    void layoutGrid();
    int hit(QPoint pos) const;
};

} // namespace origin
