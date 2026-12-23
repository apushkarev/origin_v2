#pragma once
#include "output.h"
#include "widgets.h"

namespace origin {
class ExportDialog : public QDialog {
    Q_OBJECT
public:
    ExportDialog(QWidget *parent, int count, bool raw, int space,
                 const ExportOptions &defaults);
    static ExportOptions lastUsed();
    static QString lastFolder(const QString &fallback);
    static void remember(const ExportOptions &options,const QString &folder);
    ExportOptions options() const;
    int target() const {return color->index();}
    QPushButton *save;
signals:
    void spaceChanged(int target);
private:
    int displaySpace;
    bool tiffAces;
    QComboBox *format;
    Segments *color,*depth,*compression,*sampling,*mode,*processor;
    QSlider *quality,*effort,*distance;
    QCheckBox *progressive;
    QWidget *line(QString title,QWidget *field);
    QSlider *slider(QString name,int low,int high,int value,int scale=1);
};
}
