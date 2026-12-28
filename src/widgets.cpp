#include "widgets.h"
#include <cmath>

namespace origin {
QIcon glyph(const QString &key, QColor normal) {
    const bool geometry=key=="crop" || key=="perspective" || key=="rotateClockwise";
    if(geometry || key=="disclosure" || key=="expand") {
        // Draw in the same 24-unit grid as the icon sheet. The disclosure
        // rotates inside a fixed canvas, independent of font baselines.
        auto draw=[&](QColor ink,bool open){
            QPixmap bitmap(96,96);
            bitmap.fill(Qt::transparent);
            QPainter p(&bitmap);
            p.scale(4,4);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(geometry && open?QColor("#f3be73"):ink,key=="expand" || geometry?1.9:3.1,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            if(key=="crop") {
                p.drawPolyline(QPolygonF{{2,6},{18,6},{18,22}});
                p.drawPolyline(QPolygonF{{6,2},{6,18},{22,18}});
            } else if(key=="rotateClockwise") {
                p.drawArc(QRectF(3.5,3.5,17,17),22*16,313*16);
                p.drawPolyline(QPolygonF{{20.5,3},{20.5,9},{14.5,9}});
            } else if(key=="perspective") {
                p.drawPolygon(QPolygonF{{6.5,4},{17.5,4},{21,20},{3,20}});
                p.drawLine(12,4,12,20);
                p.drawLine(5,11,19,11);
            } else if(key=="expand") {
                p.drawPolyline(QPolygonF{{4,14},{4,20},{10,20}});
                p.drawLine(4,20,10,14);
                p.drawPolyline(QPolygonF{{14,4},{20,4},{20,10}});
                p.drawLine(14,10,20,4);
            } else {
                p.translate(12,12);
                if(open)p.rotate(90);
                p.drawPolyline(QPolygonF{{-3.6,-7.2},{3.6,0},{-3.6,7.2}});
            }
            p.end();
            return bitmap;
        };
        QIcon icon;
        for(auto state:{QIcon::Off,QIcon::On}) {
            icon.addPixmap(draw(normal,state==QIcon::On),QIcon::Normal,state);
            icon.addPixmap(draw(QColor("#f3be73"),state==QIcon::On),QIcon::Active,state);
        }
        return icon;
    }
    static const auto names=jsonResource("icons.json").array().toVariantList();
    static const QPixmap sheet(":/icons.png");
    const int index=names.indexOf(key);
    if (index<0) return {};
    auto paint=[&](QColor color) {
        auto icon=sheet.copy(index%8*96,index/8*96,96,96);
        QPainter painter(&icon);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(icon.rect(),color);
        painter.end();
        return icon;
    };
    QIcon icon(paint(normal));
    icon.addPixmap(paint(QColor("#f3be73")),QIcon::Normal,QIcon::On);
    icon.addPixmap(paint(QColor("#62646a")),QIcon::Disabled);
    return icon;
}

void styleApp(QApplication &app) {
#ifdef Q_OS_MACOS
    // Give the raster surface an explicit ICC tag before any windows exist.
    // P3 holds both output gamuts. ColorSync handles the current monitor.
    if(app.platformName()=="cocoa") {
        auto format=QSurfaceFormat::defaultFormat();
        format.setColorSpace(targetSpace(1));
        QSurfaceFormat::setDefaultFormat(format);
    }
#endif
#ifdef Q_OS_WIN
    // Match the desktop when using the offscreen plugin for snapshots and tests.
    if(app.platformName()=="offscreen")app.setFont(QFont("Segoe UI"));
#endif
    app.setWindowIcon(QIcon(":/Origin.png"));
    app.setStyle("Fusion");
    auto p=app.palette();
    p.setColor(QPalette::Window,QColor("#202124"));
    p.setColor(QPalette::Base,QColor("#202124"));
    p.setColor(QPalette::Text,QColor("#e9e9eb"));
    p.setColor(QPalette::WindowText,QColor("#e9e9eb"));
    p.setColor(QPalette::ButtonText,QColor("#e9e9eb"));
    p.setColor(QPalette::Button,QColor("#2d2f33"));
    p.setColor(QPalette::Highlight,QColor("#f3be73"));
    p.setColor(QPalette::HighlightedText,QColor("#211a11"));
    app.setPalette(p);
    app.setStyleSheet(QString::fromUtf8(resource("style.qss")));
}

QFrame *panel(QString name) {
    auto *widget=new QFrame;
    widget->setObjectName(name);
    return widget;
}
QHBoxLayout *row(QWidget *w, int margin,int gap) {
    auto *l=new QHBoxLayout(w);
    l->setContentsMargins(margin,0,margin,0);
    l->setSpacing(gap);
    return l;
}
QVBoxLayout *column(QWidget *w,int gap) {
    auto *l=new QVBoxLayout(w);
    l->setContentsMargins(0,0,0,0);
    l->setSpacing(gap);
    return l;
}
QPushButton *button(QString name, QString text, QString icon, QString tip) {
    auto *b=new QPushButton(text);
    b->setObjectName(name);
    b->setAccessibleName(text.isEmpty()?tip:text);
    b->setToolTip(tip);
    b->setCursor(Qt::PointingHandCursor);
    b->setAutoDefault(false);
    b->setFixedHeight(28);
    if (!icon.isEmpty()) {
        b->setIcon(glyph(icon));
        b->setIconSize({17,17});
        if (text.isEmpty()) {
            b->setProperty("square",true);
            b->setFixedWidth(28);
        }
    }
    return b;
}

class Picker : public QComboBox {
    void paintEvent(QPaintEvent *e) override {
        QComboBox::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#a9abb2"),1.2));
        p.translate(width()-12,height()/2);
        p.drawPolyline(QPolygonF{{-3,-1.5},{0,1.5},{3,-1.5}});
    }
    void wheelEvent(QWheelEvent *e) override { e->ignore(); }
};
QComboBox *combo(QString name, const QStringList &items,bool flat) {
    auto *box=new Picker;
    box->setObjectName(name);
    box->setAccessibleName(name);
    box->addItems(items);
    box->setFixedHeight(28);
    box->setProperty("flatBox",flat);
    box->setCursor(Qt::PointingHandCursor);
    if (!flat) {
        box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        box->setMinimumWidth(50);
    }
    return box;
}

Segments::Segments(QString key, QStringList options, int initial):group(new QButtonGroup(this)) {
    setObjectName(key);
    auto *h=row(this,2,1);
    setAttribute(Qt::WA_StyledBackground);
    setProperty("segments",true);
    setFixedHeight(28);
    for (int i=0;i<options.size();++i) {
        auto *b=button(key+QString::number(i),options[i]);
        b->setProperty("segment",true);
        b->setCheckable(true);
        b->setFixedHeight(24);
        b->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
        group->addButton(b,i);
        h->addWidget(b,1);
    }
    select(initial);
    connect(group,&QButtonGroup::idClicked,this,&Segments::selected);
}
void Segments::select(int index) {
    if(index>=0)group->button(index)->setChecked(true);
    else if(auto *checked=group->checkedButton()) {
        group->setExclusive(false);
        checked->setChecked(false);
        group->setExclusive(true);
    }
}
int Segments::index() const {return group->checkedId();}

QLabel *paragraph(QString html) {
    auto *p=new QLabel(html);
    p->setWordWrap(true);
    p->setTextFormat(Qt::RichText);
    p->setTextInteractionFlags(Qt::TextSelectableByMouse);
    p->setObjectName("paragraph");
    return p;
}
void showDialog(QWidget *owner,const QString &title,QWidget *body) {
    auto *d=new QDialog(owner);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName("details");
    d->setWindowTitle(title);
    d->setFixedWidth(438);
    auto *v=column(d,14);
    v->setContentsMargins(20,20,20,20);
    auto *h=row(nullptr,0,6);
    auto *heading=new QLabel(title);
    heading->setObjectName("dialogTitle");
    h->addWidget(heading,1);
    auto *x=button("close",{},"x","Close");
    h->addWidget(x);
    QObject::connect(x,&QPushButton::clicked,d,&QDialog::reject);
    v->addLayout(h);
    v->addWidget(body);
    d->open();
}

class Track : public QSlider {
public:
    Track(const SliderSpec &s) : QSlider(Qt::Horizontal), spec(s) {}
    void wheelEvent(QWheelEvent *e) override { e->ignore(); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled()) p.setOpacity(.42);
        const int y=height()/2;
        auto pos=[&](double u){return 6+u*(width()-12);};
        double x=pos(double(value())/maximum());
        double reset=pos((spec.reset-spec.low)/(spec.high-spec.low));
        QLinearGradient gradient(6,0,width()-6,0);
        if (!spec.track.isEmpty()) {
            const bool heat=spec.track=="heat";
            gradient.setColorAt(0,QColor(heat?"#609ef0":"#65ba88"));
            gradient.setColorAt(.5,QColor("#d6d7d7"));
            gradient.setColorAt(1,QColor(heat?"#ecaa49":"#cb74bd"));
        } else {
            gradient.setColorAt(0,QColor("#505258"));
            gradient.setColorAt(1,QColor("#505258"));
        }
        p.fillRect(QRectF(5,y-1.5,width()-10,3),gradient);
        if (spec.track.isEmpty()) p.fillRect(QRectF(std::min(x,reset),y-1.5,std::abs(x-reset),3),QColor("#f3be73"));
        p.setPen(QColor("#191a1d"));
        p.setBrush(QColor(isSliderDown()||hasFocus()?"#f3be73":"#dedfe2"));
        p.drawEllipse(QPointF(x,y),6.,6.);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button()==Qt::LeftButton) {setSliderDown(true);place(e);}
    }
    void mouseMoveEvent(QMouseEvent *e) override {if (isSliderDown()) place(e);}
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(e->button()==Qt::LeftButton)setSliderDown(false);
    }
    bool event(QEvent *e) override {
        if(isSliderDown() && (e->type()==QEvent::UngrabMouse || e->type()==QEvent::WindowDeactivate ||
                              e->type()==QEvent::Hide))setSliderDown(false);
        return QSlider::event(e);
    }
    void mouseDoubleClickEvent(QMouseEvent *) override {
        setSliderDown(true);
        setValue(qRound((spec.reset-spec.low)/spec.step));
        setSliderDown(false);
    }
private:
    SliderSpec spec;
    void place(QMouseEvent *e) {setValue(qRound((e->position().x()-6)*maximum()/(width()-12)));}
};

SliderRow::SliderRow(QString key,const SliderSpec &s):spec(s) {
    setFixedHeight(31);
    auto *h=row(this,0,6);
    name=button("help-"+key,s.name,{},"Click for help or drag to adjust");
    name->setProperty("label",true);
    name->setFixedWidth(79);
    name->setCursor(Qt::WhatsThisCursor);
    name->installEventFilter(this);
    connect(name,&QPushButton::clicked,this,&SliderRow::help);
    slider=new Track(s);
    slider->setObjectName(key);
    const QString label=(key.startsWith("shadow")?"Shadows ":key.startsWith("highlight")?"Highlights ":QString())+s.name;
    slider->setAccessibleName(label);
    slider->setCursor(Qt::SizeHorCursor);
    slider->setRange(0,qRound((s.high-s.low)/s.step));
    slider->setToolTip("Double-click to reset");
    number=new QDoubleSpinBox;
    number->setLocale(QLocale::c());
    number->setObjectName("num-"+key);
    number->setAccessibleName(label+" value");
    number->setFixedSize(s.unit.isEmpty()?62:70,23);
    number->setDecimals(s.step<.01?3:s.step<1?2:0);
    number->setRange(s.low,s.high);
    number->setSingleStep(s.step);
    number->setKeyboardTracking(false);
    number->setAlignment(Qt::AlignRight);
    number->setButtonSymbols(QAbstractSpinBox::NoButtons);
    if (s.track=="heat") number->setSuffix(" K");
    else if(!s.unit.isEmpty())number->setSuffix(s.unit);
    connect(slider,&QSlider::sliderPressed,this,&SliderRow::beginEdit);
    connect(slider,&QSlider::sliderReleased,this,&SliderRow::endEdit);
    connect(slider,&QSlider::valueChanged,this,[this](int v){emit changed(spec.low+v*spec.step);});
    connect(number,&QDoubleSpinBox::valueChanged,this,[this](double n){emit changed(n);});
    h->addWidget(name); h->addWidget(slider,1); h->addWidget(number);
}

void SliderRow::updateValue(double v,bool enabled) {
    QSignalBlocker one(slider),two(number);
    slider->setValue(qRound((v-spec.low)/spec.step));
    number->setValue(v);
    slider->setEnabled(enabled);
    number->setEnabled(enabled);
}

bool SliderRow::eventFilter(QObject *o,QEvent *event) {
    if(o==name && dragging && (event->type()==QEvent::UngrabMouse ||
            event->type()==QEvent::WindowDeactivate || event->type()==QEvent::Hide)) {
        dragging=false;name->setDown(false);emit endEdit();
    }
    if (o==name && number->isEnabled()) {
        if (event->type()==QEvent::MouseButtonPress) {
            dragStart=static_cast<QMouseEvent *>(event)->globalPosition().toPoint();
            originValue=number->value();
        } else if (event->type()==QEvent::MouseMove && name->isDown()) {
            auto dx=static_cast<QMouseEvent *>(event)->globalPosition().x()-dragStart.x();
            if (std::abs(dx)>=4 && !dragging) {dragging=true;emit beginEdit();}
            if (dragging) {
                emit changed(originValue+dx*(spec.high-spec.low)/250.);
                return true;
            }
        } else if (event->type()==QEvent::MouseButtonRelease && dragging) {
            dragging=false;name->setDown(false);emit endEdit();
            return true;
        }
    }
    return QWidget::eventFilter(o,event);
}

ImageView::ImageView() {
    setMouseTracking(true);
    setObjectName("viewer");
    setMinimumSize(180,140);
    connect(&monitorTimer,&QTimer::timeout,this,[this]{
        if(isVisible() && surface && std::abs(surface->headroom()-headroom)>.005f)update();
    });
    setCursor(Qt::OpenHandCursor);
}
void ImageView::showFrame(const QImage &image,const QImage &tile,Viewport location,
                          const QImage &hdrImage,const QImage &hdrDetail) {
    frame=image;detail=tile;where=location;
    extended=hdrImage;extendedDetail=hdrDetail;
    if(extended.isNull()) {
        monitorTimer.stop();
        surface.reset();
        if(!monitorLabel.isEmpty()) {monitorLabel.clear();emit monitorChanged({});}
    }
#ifdef Q_OS_MACOS
    else if(!surface) {
        surface=EdrSurface::create(this);
        if(surface)monitorTimer.start(500);
    }
#endif
    restrictPan();update();
}
QSize ImageView::fitPixels() const {
    if(nativeSize.isEmpty())return {};
    const double pad=std::min(24.,.032*std::min(width(),height()));
    const auto s=std::min((width()-2*pad)/nativeSize.width(),(height()-2*pad)/nativeSize.height());
    auto physical=s*devicePixelRatioF();
    if(!fit())physical=std::min(physical,scale);
    return QSize(std::max(1,qCeil(nativeSize.width()*physical)),std::max(1,qCeil(nativeSize.height()*physical))).boundedTo(nativeSize);
}
Viewport ImageView::visiblePixels() const {
    if(fit() || nativeSize.isEmpty())return {};
    const auto raster=(nativeSize*std::min(scale,1.)).expandedTo({1,1});
    const auto fitSize=fitPixels();
    if(raster.width()<=fitSize.width() && raster.height()<=fitSize.height())return {};
    const auto r=bounds();
    auto piece=r.intersected(QRectF(rect())).translated(-r.topLeft());
    // Request source tiles covering the rectified viewport. Retain the same
    // tiles for the duration of a drag, then refine once on release.
    if(!correction.isIdentity()) {
        const auto inverse=QTransform::fromScale(1/r.width(),1/r.height())*
                           correction.inverted()*QTransform::fromScale(r.width(),r.height());
        piece=inverse.mapRect(piece);
    }
    const auto x=raster.width()/r.width(),y=raster.height()/r.height();
    // Snap the requested buffer, never the gesture. Small pans see the
    // prefetched border immediately and larger pans request whole strips.
    constexpr int step=128,margin=24;
    auto first=[](double p){return qFloor((p-margin)/step)*step;};
    auto last=[](double p){return qCeil((p+margin)/step)*step-1;};
    QRect area(QPoint(first(piece.left()*x),first(piece.top()*y)),
               QPoint(last(piece.right()*x),last(piece.bottom()*y)));
    return {raster,area.intersected(QRect(QPoint(),raster))};
}
void ImageView::setPicking(bool v) {picking=v;toolCursor(mapFromGlobal(QCursor::pos()));}
void ImageView::setGrid(bool v) {grid=v;update();}
double ImageView::ratio() const {
    if (frame.isNull()) return 1;
    const double pad=std::min(24.,.032*std::min(width(),height()));
    auto size=nativeSize.isEmpty()?frame.size():nativeSize;
    return fit()?std::min((width()-2*pad)/size.width(),(height()-2*pad)/size.height()):scale/devicePixelRatioF();
}
QRectF ImageView::bounds() const {
    QRectF r({},QSizeF(nativeSize.isEmpty()?frame.size():nativeSize)*ratio());
    r.moveCenter(QRectF(rect()).center()+pan);
    // At native scale a half-pixel origin would mix adjacent sensor pixels.
    if(!fit() && qFuzzyCompare(scale,1.)) {
        const auto dpr=devicePixelRatioF();
        r.moveTopLeft(QPointF(qRound(r.x()*dpr)/dpr,qRound(r.y()*dpr)/dpr));
    }
    return r;
}
void ImageView::restrictPan() {
    const QSizeF excess=(bounds().size()-QSizeF(size()))/2;
    auto limit=[](double n,double v){return std::clamp(n,-std::max(v,0.),std::max(v,0.));};
    pan={limit(pan.x(),excess.width()),limit(pan.y(),excess.height())};
}
void ImageView::zoom(double r,QPointF anchor) {
    const double before=ratio();
    scale=r==0?0:std::clamp(r,.1,10.);
    if (fit()) pan={};
    else {
        auto offset=anchor.x()<0?QPointF():anchor-QRectF(rect()).center();
        pan=offset+(pan-offset)*ratio()/before;
    }
    restrictPan();update();emit zoomChanged();
}
void ImageView::resizeEvent(QResizeEvent *) {restrictPan();emit viewportChanged();}
bool ImageView::event(QEvent *e) {
    const auto changed=e->type()==QEvent::DevicePixelRatioChange;
    const bool result=QWidget::event(e);
    if(changed) {restrictPan();emit viewportChanged();}
    return result;
}
void ImageView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(),QColor("#131416"));
    if (frame.isNull()) return;
    p.setRenderHint(QPainter::SmoothPixmapTransform,ratio()<2);
    auto r=bounds();
    QRectF tile;
    if(!detail.isNull() && !where.area.isEmpty()) {
        const double dx=r.width()/where.raster.width(),dy=r.height()/where.raster.height();
        const auto &a=where.area;
        tile=QRectF(r.x()+a.x()*dx,r.y()+a.y()*dy,a.width()*dx,a.height()*dy);
    }
    if(!extended.isNull()) {
        const bool live=surface && surface->draw(extended,extendedDetail,r,tile,grid);
        if(!live) {surface.reset();monitorTimer.stop();}
        headroom=live?surface->headroom():0;
        const QString label=live && headroom>1.001f?QString("EDR · %1×").arg(headroom,0,'f',2):"SDR proof";
        if(monitorLabel!=label) {monitorLabel=label;emit monitorChanged(label);}
        if(live)return;
    }
    if(tool==GeometryTool::Perspective)paintPerspective(p,r,tile);
    else {
        p.drawImage(r,frame);
        if(!tile.isEmpty())p.drawImage(tile,detail);
    }
    if(tool!=GeometryTool::None)paintGeometry(p);
    else if(grid) {
        p.setPen(QColor(255,255,255,130));
        for (int i=1;i<=2;++i) {
            double x=r.left()+r.width()*i/3, y=r.top()+r.height()*i/3;
            p.drawLine(QPointF(x,r.top()),QPointF(x,r.bottom()));
            p.drawLine(QPointF(r.left(),y),QPointF(r.right(),y));
        }
    }
}
void ImageView::wheelEvent(QWheelEvent *e) {zoom(pixelScale()*std::exp(e->angleDelta().y()*.0015),e->position());}
void ImageView::mouseDoubleClickEvent(QMouseEvent *e) {
    if(!picking && tool==GeometryTool::None)zoom(fit()?1:0,e->position());
}
void ImageView::mousePressEvent(QMouseEvent *e) {
    if(e->button()==Qt::MiddleButton) {
        middlePan=true;start=e->position()-pan;setCursor(Qt::ClosedHandCursor);return;
    }
    if(tool!=GeometryTool::None) {beginGesture(e);return;}
    if (e->button()!=Qt::LeftButton) return;
    start=e->position()-pan;
    if (picking) {
        if (bounds().contains(e->position())) {
            auto pt=(e->position()-bounds().topLeft())/ratio();
            emit sample(QPoint(int(pt.x()),int(pt.y())));
        }
    } else setCursor(Qt::ClosedHandCursor);
}
void ImageView::mouseMoveEvent(QMouseEvent *e) {
    if(!nativeSize.isEmpty() && bounds().contains(e->position())) {
        auto pt=(e->position()-bounds().topLeft())/ratio();
        if(!correction.isIdentity()) {
            const auto source=correction.inverted().map(unitPoint(e->position()));
            pt={source.x()*nativeSize.width(),source.y()*nativeSize.height()};
        }
        emit hovered(QPoint(int(pt.x()),int(pt.y())));
    }
    if(tool!=GeometryTool::None && !middlePan) {moveGesture(e->position());return;}
    if (middlePan || (!picking && e->buttons()&Qt::LeftButton)) {
        const auto before=pan;
        pan=e->position()-start;restrictPan();update();
        if(before!=pan)emit viewportChanged();
    }
}
void ImageView::mouseReleaseEvent(QMouseEvent *e) {
    if(e->button()==Qt::MiddleButton)middlePan=false;
    if(e->button()==Qt::LeftButton && drag!=Drag::None)endGesture(e->position());
    toolCursor(e->position());
}

LightGrid::LightGrid(const Catalog &c):catalog(c) {
    setObjectName("swatches");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
}
void LightGrid::refresh(QString f,QString id,int t,bool locked) {
    family=f;active=id;target=std::min(1,t);
    ids=f=="Planckian"?QStringList{}:catalog.groups.value(f);
    if(ids.size()==1)ids.clear();
    setVisible(!ids.empty());setEnabled(!locked);
    setAccessibleName("Light presets, "+active);
    layoutGrid();update();
}
void LightGrid::resizeEvent(QResizeEvent *) {layoutGrid();}
void LightGrid::layoutGrid() {
    cols=ids.size()>6?(width()>320?9:6):std::max(1,int(ids.size()));
    cellHeight=std::min(43,std::max(18,width()/cols-10))+27;
    setFixedHeight((ids.size()+cols-1)/cols*cellHeight+6);
}
int LightGrid::hit(QPoint p) const {
    if (!rect().contains(p)) return -1;
    const int i=p.y()/cellHeight*cols+p.x()*cols/std::max(1,width());
    return i<ids.size()?i:-1;
}
void LightGrid::mousePressEvent(QMouseEvent *e) {
    const int i=hit(e->pos());
    if (i>=0 && e->button()==Qt::LeftButton) emit selected(ids[i]);
}
void LightGrid::mouseMoveEvent(QMouseEvent *e) {
    const int i=hit(e->pos());
    if (i<0) return;
    const auto l=catalog.lights.value(ids[i]);
    setToolTip(QString("%1 · %2 K · Duv %3").arg(l.id).arg(l.cct).arg(l.duv,0,'f',4));
}
void LightGrid::keyPressEvent(QKeyEvent *e) {
    const QMap<int,int> offsets{{Qt::Key_Left,-1},{Qt::Key_Right,1},{Qt::Key_Up,-cols},{Qt::Key_Down,cols}};
    if (!offsets.contains(e->key())) {QWidget::keyPressEvent(e);return;}
    const int next=ids.indexOf(active)+offsets[e->key()];
    if (next>=0 && next<ids.size()) emit selected(ids[next]);
}
void LightGrid::paintEvent(QPaintEvent *) {
    static const QMap<QString,QString> shortNames={{"Zenith-04","Zenith"},{"Sun-50","Sun"},
        {"Shade-clear-111","Clear shade"},{"Shade-cloud-285","Overcast"},{"Blue-sky-D12000","Blue sky"}};
    QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
    QFont f=font();f.setPixelSize(10);p.setFont(f);
    const double step=double(width())/cols, side=cellHeight-27;
    const auto display=targetSpace(target).transformationToColorSpace(canvasSpace());
    for (int i=0;i<ids.size();++i) {
        const double cx=(i%cols+.5)*step, y=(i/cols)*cellHeight+7;
        const QRectF r(cx-side/2,y,side,side);
        const bool on=ids[i]==active;
        const auto lamp=catalog.lights.value(ids[i]);
        const auto color=display.map(lamp.swatch[target]);
        p.setBrush(color);p.setPen(QColor("#40ffffff"));p.drawRoundedRect(r,4,4);
        if (on) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(hasFocus()?"#ffffff":"#f3be73"),2));
            p.drawRoundedRect(r.adjusted(-3,-3,3,3),6,6);
            p.setBrush(QColor(20,20,20,190));p.setPen(Qt::NoPen);
            auto center=r.bottomRight()-QPointF(10,10);
            p.drawEllipse(center,7,7);
            p.setPen(QPen(Qt::white,1.4));
            p.drawPolyline(QPolygonF{center+QPointF(-3,0),center+QPointF(-1,2),center+QPointF(3,-2)});
        }
        auto text=family=="Measured daylight"?shortNames.value(ids[i],ids[i]):QString(ids[i]).remove("LED-");
        p.setPen(QColor(on?"#f3be73":"#c8c9cf"));
        p.drawText(QRectF(cx-step/2,y+side+4,step,18),Qt::AlignCenter,text);
    }
}
} // namespace origin
