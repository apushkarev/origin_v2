#include "window.h"

namespace origin {

void Window::geometryControls(QVBoxLayout *viewer,QHBoxLayout *tools) {
    cropButton=button("crop",{},"crop","Crop");
    perspectiveButton=button("perspective",{},"perspective","Perspective correction");
    for(auto *b:{cropButton,perspectiveButton}) {
        b->setCheckable(true);
        b->setIconSize({19,19});
        tools->addWidget(b);
        connect(b,&QPushButton::clicked,this,[this,b](bool on){
            setGeometryTool(!on?GeometryTool::None:b==cropButton?GeometryTool::Crop:GeometryTool::Perspective);
        });
    }

    auto *rotate=button("rotateClockwise",{},"rotateClockwise","Rotate 90° clockwise");
    rotate->setIconSize({19,19});
    tools->addWidget(rotate);
    connect(rotate,&QPushButton::clicked,this,[this]{
        if(index<0)return;
        auto g=photos[index].edit.geometry;
        g.rotateClockwise(sourceSize());
        applyGeometry(g);
    });

    geometryBar=panel("geometryBar");
    geometryBar->setFixedHeight(40);
    auto *bar=row(geometryBar,12,6);
    cropLabel=new QLabel("Aspect ratio");
    cropAspect=combo("cropAspect",Geometry::aspects());
    cropAspect->setAccessibleName("Crop aspect ratio");
    cropAspect->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
    cropAspect->setFixedWidth(90);
    cropLabel->setBuddy(cropAspect);
    cropLabel->setToolTip("Drag a corner or edge to resize. Drag inside to move. Shift-drag to start a new crop.");
    bar->addWidget(cropLabel);
    bar->addWidget(cropAspect);
    geometryStatus=new QLabel;
    geometryStatus->setObjectName("geometryStatus");
    geometryStatus->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    geometryStatus->setMargin(4);
    bar->addWidget(geometryStatus,1);
    geometryPreview=button("geometryPreview","Preview",{},"See the finished image. Click again to continue editing.");
    geometryPreview->setCheckable(true);
    bar->addWidget(geometryPreview);
    resetCrop=button("resetCrop","Reset crop","reset","Restore the full frame and free aspect ratio");
    resetPerspective=button("resetPerspective","Reset guides","reset","Remove all perspective guides");
    bar->addWidget(resetCrop);
    bar->addWidget(resetPerspective);
    auto *done=button("geometryDone","Done",{},"Return to the corrected photo (Enter)");
    bar->addWidget(done);
    geometryBar->hide();
    viewer->addWidget(geometryBar);

    connect(cropAspect,&QComboBox::currentTextChanged,this,[this](const QString &aspect){
        auto g=photos[index].edit.geometry;
        g.setAspect(aspect,sourceSize());
        applyGeometry(g);
    });
    connect(resetCrop,&QPushButton::clicked,this,[this]{
        auto g=photos[index].edit.geometry;
        g.crop={0,0,1,1};g.aspect="free";
        geometryPreview->setChecked(false);
        applyGeometry(g);
    });
    connect(resetPerspective,&QPushButton::clicked,this,[this]{
        auto g=photos[index].edit.geometry;
        g.guides.clear();
        geometryPreview->setChecked(false);
        applyGeometry(g);
    });
    connect(done,&QPushButton::clicked,this,[this]{setGeometryTool(GeometryTool::None);});
    connect(geometryPreview,&QPushButton::clicked,this,[this]{
        sync();
        view->zoom(0);
    });
    connect(view,&ImageView::geometryEdited,this,&Window::applyGeometry);
    connect(view,&ImageView::cropSizeChanged,this,&Window::showCropSize);
    connect(view,&ImageView::guidesChanged,this,&Window::showGuideStatus);
}

QSize Window::sourceSize() const {
    return photos[index].raw?photos[index].size:input.size();
}

void Window::applyGeometry(const Geometry &geometry) {
    auto value=photos[index].edit;
    value.geometry=geometry;
    edit(value);
}

void Window::setGeometryTool(GeometryTool mode) {
    if(index<0)return;
    if(publishing)inspector->leavePublish();
    geometryTool=mode;
    geometryPreview->setChecked(false);
    view->setPicking(false);
    inspector->setPicking(false);
    hand->setChecked(mode==GeometryTool::None);
    sync();
    view->zoom(0);
}

void Window::showCropSize(QSize size) {
    if(geometryTool==GeometryTool::Crop)
        geometryStatus->setText(QString("%1 × %2 px").arg(size.width()).arg(size.height()));
}

void Window::showGuideStatus(const Geometry &g) {
    const int h=g.count(false),v=g.count(true);
    const bool valid=g.map(sourceSize()).valid;
    QString status;
    if(!valid)status="Adjust crossing or overlapping guides";
    else if(v==1 && !g.active(true) && !h)status="Draw a second vertical guide";
    else if(h==1 && !g.active(false) && !v)status="Draw a second horizontal guide";
    else if(!h && !v)status="Drag along a horizon or straight edge";
    else {
        QStringList applied;
        if(v==2)applied<<"Vertical";
        if(h==1)applied<<(g.active(false)?"Horizon":"1 horizontal pending");
        if(h==2)applied<<"Horizontal";
        if(v==1)applied<<(g.active(true)?"Vertical alignment":"1 vertical pending");
        status=applied.join("  +  ");
    }
    geometryStatus->setText(status);
}

// The perspective editor projects the viewer image after each completed drag.
// Clean preview and the crop editor use the full camera sampling pipeline.
Geometry Window::viewerGeometry() const {
    auto g=photos[index].edit.geometry;
    if(geometryTool==GeometryTool::None || geometryPreview->isChecked())return g;
    if(geometryTool==GeometryTool::Perspective)g.guides.clear();
    g.crop={0,0,1,1};g.aspect="free";
    return g;
}

void Window::syncGeometry() {
    const auto &g=photos[index].edit.geometry;
    const bool crop=geometryTool==GeometryTool::Crop;
    const bool perspective=geometryTool==GeometryTool::Perspective;
    cropButton->setChecked(crop);
    perspectiveButton->setChecked(perspective);
    const QSignalBlocker blocked(cropAspect);
    cropAspect->setCurrentText(g.aspect);
    if(crop || perspective) {
        cropLabel->setVisible(crop);cropAspect->setVisible(crop);
        geometryPreview->setText(perspective?"Clean preview":"Preview");
        geometryPreview->setToolTip(perspective?
            "See the finished crop without guides. Click again to continue editing.":
            "See the finished image. Click again to continue editing.");
        resetCrop->setVisible(crop);resetPerspective->setVisible(perspective);
        resetCrop->setEnabled(g.crop!=QRectF(0,0,1,1) || g.aspect!="free");
        resetPerspective->setEnabled(!g.guides.isEmpty());
        const bool valid=g.map(sourceSize()).valid;
        const bool available=crop?g.crop!=QRectF(0,0,1,1):valid && (g.active(false) || g.active(true));
        if(!available)geometryPreview->setChecked(false);
        geometryPreview->setEnabled(available);
        if(crop) {
            showCropSize(g.pixels(sourceSize()).size());
            geometryStatus->setToolTip(cropLabel->toolTip());
        } else {
            showGuideStatus(g);
            geometryStatus->setToolTip("Gold guides set the horizon or horizontal perspective. Blue guides set vertical perspective. "
                                       "Drag a guide or endpoint. Release to update the image. Right-click to change orientation or delete.");
        }
    }
    geometryBar->setVisible(crop || perspective);
    if(crop || perspective)geometryBar->layout()->activate();
    view->setTool(geometryPreview->isChecked()?GeometryTool::None:geometryTool,g,sourceSize());
}

} // namespace origin
