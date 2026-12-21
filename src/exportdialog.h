#pragma once
#include "output.h"
#include "widgets.h"

namespace origin {
class ExportDialog : public QDialog {
public:
    ExportDialog(QWidget *parent, int count, bool raw, int space,
                 const ExportOptions &defaults);
    ExportOptions options() const;
    int target() const {return color->index();}
    QPushButton *save;
private:
    QComboBox *format;
    Segments *color,*depth,*compression,*sampling,*mode,*processor;
    QSlider *quality,*effort,*distance;
    QCheckBox *progressive;
    QWidget *line(QString title,QWidget *field);
    QSlider *slider(QString name,int low,int high,int value,int scale=1);
};
}
