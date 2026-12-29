#pragma once
#include "output.h"
#include "widgets.h"

namespace origin {
class ExportDialog : public QDialog {
    Q_OBJECT
public:
    ExportDialog(QWidget *parent, int count, bool raw, int space,
                 const ExportOptions &defaults,bool mixedSpaces=false);
    static ExportOptions lastUsed(int target=0);
    static QString lastFolder(const QString &fallback);
    static void remember(const ExportOptions &options,const QString &folder,int target=0);
    ExportOptions options() const;
    int target() const {return color->index();}
    int displayTarget() const {return displaySpace;}
    std::optional<int> exportSpace() const;
    QPushButton *save;
signals:
    void spaceChanged(int target);
    void fitChanged(int edge);
private:
    int displaySpace;
    int pendingDepth[2]; // SDR and PQ segment indices during this dialog
    bool usePhotoSpaces=false;
    QComboBox *format,*fit;
    Segments *color,*sceneTiffMode,*exrMode,*depth,*compression,*sampling,*mode,*processor,*jxlDepth,*avifSampling;
    QSlider *quality,*effort,*distance,*avifQuality,*avifSpeed;
    QCheckBox *progressive,*perPhoto;
    QWidget *line(QString title,QWidget *field);
    QSlider *slider(QString name,int low,int high,int value,int scale=1);
};
}
