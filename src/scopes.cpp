#include "scopes.h"
#include "wave_kernel.h"
#include "skin_kernel.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace origin {
namespace {
// Both scopes sample the same image grid. With the filter off the first
// pass only selects the RGB or luma channels from the requested domain.
std::vector<WaveRGB> scopeGrid(const Frame &frame,const WaveSpec &spec) {
    const auto src=frame.scopeValues();
    std::vector<WaveRGB> temp(src.size());
    if(spec.pq) {
        std::vector<WaveRGB> decoded(src.size());
        for(int i=0;i<int(src.size());++i)decoded[i]=waveNits(src.data(),spec,i);
        if(!spec.lowPass)return decoded;
        for(int i=0;i<int(src.size());++i)temp[i]=filterWave(decoded.data(),spec,i,false);
    } else for(int i=0;i<int(src.size());++i)temp[i]=vertical(src.data(),spec,i);
    if(!spec.lowPass)return temp;
    std::vector<WaveRGB> filtered(src.size());
    for(int i=0;i<int(src.size());++i)filtered[i]=horizontal(temp.data(),spec,i);
    return filtered;
}
}
QImage waveImage(const Frame &frame,QSize size,bool scene,int mode,bool lowPass,bool *accelerated) {
    if(accelerated)*accelerated=false;
    int n=int(frame.scopeValues().size());
    if(!n || frame.sampleColumns<=0 || n%frame.sampleColumns || size.isEmpty())return {};
    int w=size.width(),h=size.height();
    float density=float(n)/(w*h)*(mode==2?3:1);
    const bool pq=!scene && !frame.edr.isNull();
    WaveSpec s{frame.sampleColumns,n/frame.sampleColumns,w,h,scene,mode,lowPass,(pq?.58f:.46f)/(1+4.5f*density),pq};
    QImage result(size,QImage::Format_RGB32);
    if(result.isNull())return {};
#if defined(ORIGIN_D3D12)
    if(!qEnvironmentVariableIsSet("ORIGIN_WAVEFORM_CPU") && runWaveDirect(frame,s,result)) {
        if(accelerated)*accelerated=true;
        return result;
    }
#elif defined(Q_OS_MACOS)
    if(!qEnvironmentVariableIsSet("ORIGIN_WAVEFORM_CPU") && runWaveMetal(frame,s,result)) {
        if(accelerated)*accelerated=true;
        return result;
    }
#endif
    const auto filtered=scopeGrid(frame,s);
    std::vector<Bin> bins(3*w*h);
    for(int i=0;i<n;++i)projectWave(filtered.data(),bins.data(),s,i);
    auto *pixels=reinterpret_cast<QRgb *>(result.bits());
    for(int i=0;i<w*h;++i)pixels[i]=wavePixel(bins.data(),s,i);
    return result;
}
ScopeBins histogramBins(const Frame &frame,bool *accelerated) {
    if(accelerated)*accelerated=false;
    ScopeBins result{};
#if defined(ORIGIN_D3D12)
    static constexpr auto compute=runHistogramDirect;
#elif defined(Q_OS_MACOS)
    static constexpr auto compute=runHistogramMetal;
#endif
#if defined(ORIGIN_D3D12) || defined(Q_OS_MACOS)
    if(frame.scope && !qEnvironmentVariableIsSet("ORIGIN_SCOPES_CPU")) {
        auto &s=*frame.scope;
        std::call_once(s.once,[&]{s.ready=compute(frame,s.bins);});
        if(s.ready) {
            if(accelerated)*accelerated=true;
            return s.bins;
        }
    }
#endif
    for(const auto &v:frame.scopeValues())for(int c=0;c<4;c++) {
        ++result[c][std::clamp(qRound(v.scene[c]*255),0,255)];
        ++result[c+4][std::clamp(qRound(v.display[c]*255),0,255)];
    }
    return result;
}

QImage vectorImage(const Frame &frame,int side,bool scene,int gain,bool lowPass,bool *accelerated,bool isolate) {
    if(accelerated)*accelerated=false;
    if(side<=0)return {};
    QImage cloud(side,side,QImage::Format_ARGB32);
    if(cloud.isNull())return {};
    const int count=int(frame.scopeValues().size());
    if(!count) {cloud.fill(Qt::transparent);return cloud;}
    const bool grid=frame.sampleColumns>0 && count%frame.sampleColumns==0;
    const int cols=grid?frame.sampleColumns:count;
    const WaveSpec spec{cols,count/cols,side,side,scene,0,lowPass && grid,1.f,0};
#if defined(ORIGIN_D3D12)
    if(!qEnvironmentVariableIsSet("ORIGIN_SCOPES_CPU") && runVectorDirect(frame,spec,gain,cloud,isolate)) {
        if(accelerated)*accelerated=true;
        return cloud;
    }
#elif defined(Q_OS_MACOS)
    if(frame.scope && !qEnvironmentVariableIsSet("ORIGIN_SCOPES_CPU") && runVectorMetal(frame,spec,gain,cloud,isolate)) {
        if(accelerated)*accelerated=true;
        return cloud;
    }
#endif
    cloud.fill(Qt::transparent);
    for(const auto &sample:scopeGrid(frame,spec)) {
        const auto &c=sample.v;
        const float y=skinY(c[0],c[1],c[2]);
        const float u=(c[2]-y)*gain/1.8556f,w=(c[0]-y)*gain/1.5748f;
        float sat=std::hypot(u,w);
        if (sat>=.5) continue;
        auto bin=[side](float n){return std::clamp(int(n*side),0,side-1);};
        auto &px=reinterpret_cast<QRgb *>(cloud.scanLine(bin(.5f-w)))[bin(.5f+u)];
        if(isolate) {
            const auto ink=skinInk(u/gain,w/gain,scene);
            const int density=int(85*ink.weight+.5f);
            if(density)px=qRgba(skinByte(ink.r),skinByte(ink.g),skinByte(ink.b),std::min(255,density+qAlpha(px)));
            continue;
        }
        auto tone=[](float n){return std::clamp(int(n),0,255);};
        float norm=1/(sat+.05f);
        px=qRgba(tone(200+285*w*norm),tone(206-(94*w+54*u)*norm),tone(210+276*u*norm),std::min(255,85+qAlpha(px)));
    }
    return cloud;
}

namespace {
const QColor colors[]={QColor("#fa767e"),QColor("#65dfa3"),QColor("#7caaff"),QColor("#e7e7eb")};
void grid(QPainter &p,QRectF r,int n=4) {
    p.setPen(QColor(255,255,255,22));
    for (int i=0;i<=n;++i) {
        const double x=r.left()+r.width()*i/n,y=r.top()+r.height()*i/n;
        p.drawLine(QPointF(x,r.top()),QPointF(x,r.bottom()));
        p.drawLine(QPointF(r.left(),y),QPointF(r.right(),y));
    }
}
void drawHist(QPainter &p,QRectF area,const Frame &frame,bool scene,int channel,double alpha=1) {
    if (frame.scopeValues().empty()) return;
    const QVector<int> channels=channel<0?QVector<int>{0,1,2}:QVector<int>{channel};
    const auto distribution=histogramBins(frame);
    const auto *bins=distribution.data()+(scene?0:4);
    QVector<int> counts;
    for (int c:channels) for (int bin:bins[c]) counts<<bin;
    std::sort(counts.begin(),counts.end());
    const double high=std::max(1.,1.12*counts[int(counts.size()*.987)]);
    p.save();
    p.setCompositionMode(QPainter::CompositionMode_Screen);
    for (int c:channels) {
        const auto &q=bins[c];
        QPainterPath line(area.bottomLeft());
        for (int i=0;i<256;++i) {
            double n=.25*(q[std::max(0,i-1)]+2*q[i]+q[std::min(255,i+1)]);
            line.lineTo(area.left()+area.width()*i/255,area.bottom()-area.height()*std::pow(std::min(1.,n/high),.61));
        }
        line.lineTo(area.bottomRight());
        p.setOpacity(.4*alpha);p.fillPath(line,colors[c]);
        p.setOpacity(.92*alpha);p.strokePath(line,QPen(colors[c],1.15));
    }
    p.restore();
}
void label(QPainter &p,QPointF center,const QString &text,QColor ink=QColor("#a8aab2")) {
    p.setPen(ink);
    p.drawText(QRectF(center.x()-20,center.y()-8,40,16),Qt::AlignCenter,text);
}
void waveform(QPainter &p,QSize size,const Frame &frame,bool scene,int mode,bool lowPass) {
    const bool large=size.width()>550;
    const bool pq=!scene && !frame.edr.isNull();
    const int margin=large?46:pq?34:27;
    const QRect area(margin,12,size.width()-margin-(large?8:5),size.height()-24);
    if(area.isEmpty())return;
    p.fillRect(QRect(QPoint(),size),Qt::black);
    QSize res=area.size()*p.device()->devicePixelRatioF();
    if(res.width()>2880 || res.height()>1920)res.scale(2880,1920,Qt::KeepAspectRatio);
    auto img=waveImage(frame,res,scene,mode,lowPass);
    p.drawImage(area,img);
    auto f=p.font();f.setPixelSize(large?13:10);p.setFont(f);
    const int divisions=scene?6:10;
    if(pq) {
        auto line=[&](int level,bool guide=false) {
            const auto y=area.top()+(area.height()-1)*(1.-hdr::height(level));
            p.setPen(QPen(guide?QColor(255,208,115,160):QColor(228,181,58,84),0,guide?Qt::DashLine:Qt::SolidLine));
            p.drawLine(QPointF(area.left(),y),QPointF(area.right(),y));
            label(p,{margin*.5,y},QString::number(level),guide?QColor("#ffd073"):QColor("#cba74c"));
        };
        for(int level:{0,1,10,100,1000})line(level);
        line(int(hdr::white()),true);
        if(large)for(int decade:{1,10,100})for(int j=2;j<10;++j) {
            const auto y=area.top()+(area.height()-1)*(1.-hdr::height(decade*j));
            p.setPen(QPen(QColor(228,181,58,130),0));
            p.drawLine(QPointF(margin,y),QPointF(margin+8,y));
        }
        label(p,{double(area.right()-18),area.top()+10.},"nits",QColor("#cba74c"));
    } else for(int i=0;i<=divisions*5;++i) {
        double y=area.top()+area.height()*i/(5.*divisions);
        bool main=i%5==0;
        if(!main && !large)continue;
        p.setPen(QPen(QColor(228,181,58,main?76:110),0));
        p.drawLine(QPointF(area.left(),y),QPointF(main?area.right():area.left()+8,y));
        if(main)label(p,{area.left()-(large?20.:14.),y},QString::number(scene?4-2*i/5:100-10*i/5),QColor("#cba74c"));
    }
    if(large) {
        p.setPen(QPen(QColor(228,181,58,92),0));
        for(int i=0;i<121;++i) {
            double x=area.left()+area.width()*i/120.;
            p.drawLine(QPointF(x,area.bottom()+1),QPointF(x,area.bottom()+(i%5?4:9)));
        }
    }
}
void vectorPlot(QPainter &p,QSize size,const Frame &frame,bool scene,int gain,bool skin,bool lowPass,bool isolate) {
    const QPointF center(size.width()*.5,size.height()*.5);
    const double radius=.42*std::min(size.width(),size.height());
    if (radius<10) return;
    p.save();p.translate(center);
    for (int i=1;i<=4;++i) {
        p.setPen(QColor(i==4?"#61646c":"#36373c"));
        p.drawEllipse(QPointF(),radius*i/4,radius*i/4);
    }
    for (int i=0;i<72;++i) {
        const double theta=i*std::numbers::pi/36;
        QPointF r=QPointF(std::cos(theta),std::sin(theta))*radius;
        p.drawLine(r*(i%18==0?0:i%6==0?.925:.97),r);
    }
    const struct {const char *name;double u,v;const char *color;} targets[]={
        {"R",-.1146,.5,"#fc777a"},{"Mg",.3854,.4542,"#ea83d4"},{"B",.5,-.0458,"#7aabfc"},
        {"Cy",.1146,-.5,"#6ed9dc"},{"G",-.3854,-.4542,"#72d7a0"},{"Yl",-.5,.0458,"#e8d975"}};
    for (auto &t:targets) {
        auto dir=QPointF(t.u,-t.v)/std::hypot(t.u,t.v);
        label(p,dir*(radius+9),t.name,QColor(t.color));
        p.drawRect(QRectF(dir*(radius*.83)-QPointF(3,3),QSizeF(6,6)));
    }
    if (skin) {
        p.setPen(QPen(QColor("#edb77c"),1,Qt::DashLine));
        p.drawLine(QPointF(.17,.3)*radius,QPointF(-.5,-.866)*radius);
    }
    if(isolate) {
        // Hue key at the rim. The trace itself stays at the measured angle.
        for(int degree=99;degree<141;degree++) {
            const double a=(degree+.5)*std::numbers::pi/180;
            const auto ink=skinInk(std::cos(a),std::sin(a),scene);
            p.setPen(QPen(QColor::fromRgbF(ink.r,ink.g,ink.b,ink.weight),3));
            p.drawArc(QRectF(-radius,-radius,radius*2,radius*2),degree*16,17);
        }
    }
    const int side=int(3*radius);
    const QImage cloud=vectorImage(frame,side,scene,gain,lowPass,nullptr,isolate);
    p.setCompositionMode(QPainter::CompositionMode_Screen);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QRectF(-radius,-radius,2*radius,2*radius),cloud);
    p.restore();
}
} // namespace

Scopes::Scopes() {
    setObjectName("scopes");
    auto *v=column(this);
    auto *top=row(nullptr,15);
    types=new Segments("scope",{"Histogram","Waveform","Vectorscope"},1);
    top->addWidget(types);
    v->addSpacing(8);v->addLayout(top);v->addSpacing(9);
    plot=new QLabel;
    plot->setObjectName("plot");
    plot->installEventFilter(this);
    plot->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
    v->addWidget(plot,1);
    auto *bar=row(nullptr,7,2);
    histogram=combo("histogramMode",{"RGB","Luma","Red","Green","Blue"},true);
    wave=combo("waveformMode",{"RGB","Luma","Parade"},true);
    wave->setFixedWidth(74);
    auto filterButton=[this](const QString &id,const QString &name){
        auto *filter=button(id,"Low pass",{},"Reduce fine detail before drawing the "+name);
        filter->setAccessibleName(name+" low pass");
        filter->setCheckable(true);
        filter->setChecked(true);
        connect(filter,&QPushButton::clicked,this,&Scopes::redraw);
        return filter;
    };
    lowPass=filterButton("lowPass","waveform");
    vectorLowPass=filterButton("vectorLowPass","vectorscope");
    expand=button("expandWaveform",{},"expand","Open waveform in a separate window");
    expand->setIconSize({18,18});
    connect(expand,&QPushButton::clicked,this,&Scopes::enlarge);
    skin=button("skin",{},"skin","Skin tone guide");
    skin->setCheckable(true);skin->setChecked(true);
    monitor=button("skinMonitor","Skin",{},
        "Isolate hues near the skin-tone line in the image and vectorscope.\n"
        "Yellow follows the line. Red and green show the direction of the shift.\n"
        "Other hues turn gray in the viewer. Low pass affects only the scope.");
    monitor->setAccessibleName("Skin hue monitor");
    monitor->setCheckable(true);
    magnify=combo("vectorGain",{"1×","2×","4×"},true);
    magnify->setCurrentIndex(1);
    magnify->setFixedWidth(47);
    bar->addWidget(histogram);
    bar->addWidget(wave);bar->addWidget(lowPass);bar->addWidget(expand);
    bar->addWidget(skin);bar->addWidget(monitor);bar->addWidget(magnify);bar->addWidget(vectorLowPass);
    bar->addStretch();
    domain=new Segments("scopeDomain",{"Scene","Display"},1);
    domain->setMinimumWidth(106);
    bar->addWidget(domain);
    v->addSpacing(6);v->addLayout(bar);v->addSpacing(6);
    connect(types,&Segments::selected,this,[this]{if(types->index()!=2)stopSkinMonitor();redraw();});
    connect(monitor,&QPushButton::toggled,this,[this](bool on){
        emit skinChanged(!on?SkinView::Off:domain->index()?SkinView::Display:SkinView::Scene);
        redraw();
    });
    connect(domain,&Segments::selected,this,[this]{
        if(monitor->isChecked())emit skinChanged(domain->index()?SkinView::Display:SkinView::Scene);
    });
    connect(domain,&Segments::selected,this,&Scopes::redraw);
    connect(skin,&QPushButton::clicked,this,&Scopes::redraw);
    for (auto *box:{histogram,wave,magnify}) connect(box,&QComboBox::activated,this,&Scopes::redraw);
    redraw();
}

void Scopes::stopSkinMonitor() {monitor->setChecked(false);}

void Scopes::enlarge() {
    if(!large) {
        large=new QLabel(this,Qt::Window);
        large->setObjectName("waveformWindow");
        large->setWindowTitle("Origin 2   ·   Waveform");
        large->setAttribute(Qt::WA_DeleteOnClose);
        large->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);
        large->setMinimumSize(420,260);
        const auto available=screen()->availableGeometry();
        const auto initial=QSize(1040,680).boundedTo(available.size()*.70);
        large->setGeometry(QStyle::alignedRect(Qt::LeftToRight,Qt::AlignCenter,initial,available));
        large->installEventFilter(this);
    }
    if(!large->isVisible() || large->isMinimized())large->showNormal();
    large->raise();large->activateWindow();redraw();
}
bool Scopes::eventFilter(QObject *object,QEvent *e) {
    if(object==plot && e->type()==QEvent::MouseButtonDblClick && types->index()==1) {
        enlarge();return true;
    }
    if(object==large && e->type()==QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key()==Qt::Key_Escape) {
        large->close();
        return true;
    }
    if(object==large && e->type()==QEvent::Resize)redraw();
    return QWidget::eventFilter(object,e);
}
void Scopes::resizeEvent(QResizeEvent *) {redraw();}
void Scopes::setFrame(const Frame &f) {frame=f;redraw();}
void Scopes::redraw() {
    const int type=types->index();
    lowPass->setVisible(type==1);expand->setVisible(type==1);
    vectorLowPass->setVisible(type==2);
    plot->setToolTip(type==1?"Double-click for a larger live waveform":QString());
    histogram->setVisible(type==0);wave->setVisible(type==1);
    monitor->setVisible(type==2);
    skin->setVisible(type==2);magnify->setVisible(type==2);
    const QSize size=plot->size();
    if (size.width()<60 || size.height()<60) return;
    QPixmap img(size*devicePixelRatioF());
    img.setDevicePixelRatio(devicePixelRatioF());img.fill(QColor("#17181b"));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QFont f=font();f.setPixelSize(10);p.setFont(f);
    bool scene=domain->index()==0;
    if (type==0) {
        QRectF r(8,9,size.width()-16,size.height()-29);
        grid(p,r);
        const int channels[]={-1,3,0,1,2};
        drawHist(p,r,frame,scene,channels[histogram->currentIndex()]);
        for(int i=0;i<=4;++i) {
            auto x=std::clamp(r.x()+r.width()*i/4,15.,size.width()-16.);
            label(p,{x,r.bottom()+10},QString::number(scene?i*3-8:std::min(255,i*64)));
        }
    } else if (type==1) waveform(p,size,frame,scene,wave->currentIndex(),lowPass->isChecked());
    else vectorPlot(p,size,frame,scene,1<<magnify->currentIndex(),skin->isChecked(),vectorLowPass->isChecked(),monitor->isChecked());
    p.end();plot->setPixmap(img);
    if(large && large->isVisible()) {
        QPixmap image(large->size()*large->devicePixelRatioF());
        image.setDevicePixelRatio(large->devicePixelRatioF());
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        waveform(painter,large->size(),frame,scene,wave->currentIndex(),lowPass->isChecked());
        painter.end();large->setPixmap(image);
    }
}

CurveEditor::CurveEditor() {
    setObjectName("curve");
    setCursor(Qt::CrossCursor);
    setAccessibleName("Tone curve editor");
    setToolTip("Drag the black and white points along either edge. Right-click an interior point to remove it.");
    setFixedHeight(220);
}

void CurveEditor::refresh(const Frame &f,const Curve &points,int domain,int color) {
    const bool changed=domain!=space || color!=channel || points!=curve;
    frame=f;curve=points;space=domain;channel=color;
    if (changed) selectPoint(-1);
    update();
}

QPointF CurveEditor::fromWidget(QPointF p) const {
    return {std::clamp((p.x()-11)/(width()-22),0.,1.),std::clamp(1.-(p.y()-11)/(height()-22),0.,1.)};
}
void CurveEditor::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(),QColor("#17181b"));
    if (curve.isEmpty()) return;
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r=QRectF(rect()).adjusted(11,11,-11,-11);
    auto pos=[&](QPointF pt){return QPointF(r.x()+pt.x()*r.width(),r.bottom()-pt.y()*r.height());};
    grid(p,r,8);drawHist(p,r,frame,!space,channel?channel-1:3,isEnabled()?.48:.22);
    if(!isEnabled())p.setOpacity(.45);
    p.setPen(QPen(QColor("#797b81"),1,Qt::DashLine));p.drawLine(r.bottomLeft(),r.topRight());
    QPainterPath path;
    for (int i=0;i<=400;++i) {
        auto pt=pos({i/400.,evaluate(curve,i/400.)});
        if (i==0) path.moveTo(pt); else path.lineTo(pt);
    }
    p.setPen(QPen(colors[channel?channel-1:3],1.5));
    p.drawPath(path);
    for(int i=0;i<curve.size();++i) {
        p.setBrush(QColor(i==selected?"#f3be73":"#212328"));p.drawEllipse(pos(curve[i]),4,4);
    }
}
void CurveEditor::selectPoint(int index) {
    selected=index;
    update();
}
void CurveEditor::mousePressEvent(QMouseEvent *e) {
    if(e->button()==Qt::RightButton) {
        int nearest=-1;
        double distance=9;
        for(int i=0;i<curve.size();++i) {
            QPointF at(11+curve[i].x()*(width()-22),height()-11-curve[i].y()*(height()-22));
            double d=QLineF(e->position(),at).length();
            if(d<distance) {nearest=i;distance=d;}
        }
        if(nearest>0 && nearest+1<curve.size()) {
            curve.removeAt(nearest);selectPoint(-1);emit edited(curve);
        }
        return;
    }
    if (e->button()!=Qt::LeftButton) return;
    const auto hit=fromWidget(e->position());
    // Test all existing handles before inserting. This also catches a click
    // slightly to the left of the white handle or right of the black one.
    int nearest=-1;
    double distance=10;
    for(int i=0;i<curve.size();++i) {
        const auto d=curve[i]-hit;
        const auto pixels=std::hypot(d.x()*(width()-22),d.y()*(height()-22));
        if(pixels<distance) {nearest=i;distance=pixels;}
    }
    if(nearest>=0) {emit beginEdit();selectPoint(nearest);return;}
    if(curve.size()>=256)return;
    for(int i=1;i<curve.size();++i)if(curve[i].x()>hit.x()) {
        if(curve[i].x()-hit.x()<.007 || hit.x()-curve[i-1].x()<.007)return;
        emit beginEdit();curve.insert(i,hit);selectPoint(i);emit edited(curve);return;
    }
}
void CurveEditor::mouseMoveEvent(QMouseEvent *e) {
    if (selected<0 || !(e->buttons()&Qt::LeftButton)) return;
    auto hit=fromWidget(e->position());
    constexpr double gap=.005;
    if(selected==0 || selected==curve.size()-1) {
        // Slide around the corner onto the nearest edge in screen pixels.
        const bool black=selected==0;
        const double edge=black?0.:1.;
        const double dx=std::abs(hit.x()-edge)*(width()-22);
        const double dy=std::abs(hit.y()-edge)*(height()-22);
        if(dx>dy) {
            hit.setY(edge);
            hit.setX(black?std::min(hit.x(),curve[1].x()-gap):
                           std::max(hit.x(),curve[selected-1].x()+gap));
        } else hit.setX(edge);
    } else {
        hit.setX(std::clamp(hit.x(),curve[selected-1].x()+gap,curve[selected+1].x()-gap));
    }
    if(curve[selected]==hit)return;
    curve[selected]=hit;update();emit edited(curve);
}
void CurveEditor::mouseReleaseEvent(QMouseEvent *) {emit endEdit();}
QWidget *spectrumPlot(const Light &light) {
    auto *w=new QLabel;
    QPixmap pix(792,320);pix.setDevicePixelRatio(2);pix.fill(QColor("#17181b"));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r(12,10,372,124);grid(p,r);
    QLinearGradient g(r.topLeft(),r.topRight());
    const QStringList palette={"#8367ce","#6494ed","#45dacf","#72d583","#f0d665","#ff994c","#ec655e","#b03e57","#814054"};
    for (int i=0;i<palette.size();++i) g.setColorAt(i/8.,QColor(palette[i]));
    const auto &values=light.spectrum;
    const auto high=*std::max_element(values.begin(),values.end());
    QPainterPath path(r.bottomLeft());
    for(int i=0;i<values.size();++i)
        path.lineTo(r.left()+i*r.width()/(values.size()-1),r.bottom()-r.height()*values[i]/high);
    p.strokePath(path,QPen(g,2));
    path.lineTo(r.bottomRight());p.setOpacity(.3);p.fillPath(path,g);p.setOpacity(1);
    for(int i=0;i<5;++i) label(p,{r.left()+i*r.width()/4,147},QString::number(380+i*100));
    p.end();w->setPixmap(pix);
    return w;
}
} // namespace origin
