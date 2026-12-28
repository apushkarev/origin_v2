#include "widgets.h"
#include <algorithm>
#include <cmath>

namespace origin {

void ImageView::setTool(GeometryTool mode,const Geometry &edit,QSize source) {
    if(mode==tool && edit==baseline && source==upright)return;
    tool=mode;
    draft=baseline=edit;
    upright=source;
    correction=mode==GeometryTool::Perspective?edit.map(source).correction():QTransform{};
    drag=Drag::None;
    currentLine=-1;
    toolCursor(mapFromGlobal(QCursor::pos()));
    update();
}

QPointF ImageView::unitPoint(QPointF pos) const {
    const auto r=bounds();
    const auto offset=pos-r.topLeft();
    return {std::clamp(offset.x()/r.width(),0.,1.),std::clamp(offset.y()/r.height(),0.,1.)};
}
QPointF ImageView::onImage(QPointF point) const {
    const auto r=bounds();
    return r.topLeft()+QPointF(point.x()*r.width(),point.y()*r.height());
}

namespace {
QPointF bounded(QPointF point) {
    return {std::clamp(point.x(),0.,1.),std::clamp(point.y(),0.,1.)};
}
}

// Keep handles accessible even when automatic border removal crops an end.
QPointF ImageView::guidePoint(QPointF source) const {
    return onImage(bounded(correction.map(source)));
}

void ImageView::paintPerspective(QPainter &p,const QRectF &image,const QRectF &tile) const {
    const auto toUnit=QTransform::fromTranslate(-image.x(),-image.y())*
                      QTransform::fromScale(1/image.width(),1/image.height());
    const auto fromUnit=toUnit.inverted();
    auto draw=[&] {
        p.save();
        if(!correction.isIdentity())p.setWorldTransform(toUnit*correction*fromUnit,true);
        p.drawImage(image,frame);
        if(!tile.isEmpty())p.drawImage(tile,detail);
        p.restore();
    };

    p.save();
    p.setClipRect(image);
    draw();
    p.restore();
    if(currentLine<0 || dragPoint==pressed)return;

    // The magnifier samples the same stationary image as the guide.
    const auto &line=draft.guides[currentLine];
    const auto aim=drag==Drag::Move?onImage(dragPoint):
        guidePoint(drag==Drag::First?line.a:line.b);
    const double radius=std::min(49.,std::min(width(),height())*.14);
    const double offset=radius+24;
    const auto cx=aim.x()+offset+radius<width()?aim.x()+offset:aim.x()-offset;
    const QPointF center(cx,std::clamp(aim.y()-offset,radius+4,height()-radius-4));
    QPainterPath lens;
    lens.addEllipse(center,radius,radius);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillPath(lens,QColor("#161719"));
    p.save();
    p.setClipPath(lens);
    p.translate(center);p.scale(2.5,2.5);p.translate(-aim);
    p.setClipRect(image,Qt::IntersectClip);
    draw();
    p.restore();
    for(const auto &color:{QColor(0,0,0,195),QColor("#fafafa")}) {
        p.setPen(QPen(color,color.alpha()==255?1:3));
        p.drawEllipse(center,radius,radius);
        for(int sign:{-1,1}) {
            p.drawLine(center+QPointF(3*sign,0),center+QPointF(11*sign,0));
            p.drawLine(center+QPointF(0,3*sign),center+QPointF(0,11*sign));
        }
    }
    p.restore();
}

void ImageView::paintGeometry(QPainter &p) const {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QColor dark(0,0,0,175),white("#fafafa"),amber("#f3be73");
    if(tool==GeometryTool::Crop) {
        const QRectF box(onImage(draft.crop.topLeft()),onImage(draft.crop.bottomRight()));
        QPainterPath shade;
        shade.addRect(bounds());
        shade.addRect(box);
        p.fillPath(shade,QColor(0,0,0,156));
        p.setPen(QPen(dark,3));p.drawRect(box);
        p.setPen(QPen(white,1));p.drawRect(box);
        p.setPen(QPen(QColor(255,255,255,150),1));
        for(int i=1;i<3;i++) {
            double x=box.left()+i*box.width()/3,y=box.top()+i*box.height()/3;
            p.drawLine(QPointF(x,box.top()),QPointF(x,box.bottom()));
            p.drawLine(QPointF(box.left(),y),QPointF(box.right(),y));
        }
        // L-shaped corners and short edge grips remain visible on pale images.
        const double grip=std::min({15.,box.width()/5,box.height()/5});
        for(auto color:{dark,white}) {
            p.setPen(QPen(color,color==dark?5:3,Qt::SolidLine,Qt::SquareCap,Qt::MiterJoin));
            for(int x:{-1,1})for(int y:{-1,1}) {
                const auto c=box.center()+QPointF(x*box.width()/2,y*box.height()/2);
                p.drawPolyline(QPolygonF{c-QPointF(x*grip,0),c,c-QPointF(0,y*grip)});
            }
            for(double y:{box.top(),box.bottom()})
                p.drawLine(QPointF(box.center().x()-grip*.55,y),QPointF(box.center().x()+grip*.55,y));
            for(double x:{box.left(),box.right()})
                p.drawLine(QPointF(x,box.center().y()-grip*.55),QPointF(x,box.center().y()+grip*.55));
        }
    } else {
        for(int i=0;i<draft.guides.size();i++) {
            const auto &g=draft.guides[i];
            const QLineF line(guidePoint(g.a),guidePoint(g.b));
            const auto ink=g.vertical?QColor("#83dcfa"):amber;
            p.setPen(QPen(dark,4,Qt::SolidLine,Qt::RoundCap));p.drawLine(line);
            p.setPen(QPen(ink,2));p.drawLine(line);
            for(auto point:{line.p1(),line.p2()}) {
                p.setBrush(dark);p.setPen(QPen(dark,4));p.drawEllipse(point,5,5);
                p.setPen(QPen(i==currentLine?white:ink,2));p.drawEllipse(point,5,5);
            }
        }
    }
    p.restore();
}

Qt::Edges ImageView::cropEdges(QPointF pos) const {
    const QRectF box(onImage(draft.crop.topLeft()),onImage(draft.crop.bottomRight()));
    if(!box.adjusted(-8,-8,8,8).contains(pos))return {};
    Qt::Edges hit;
    if(std::abs(pos.x()-box.left())<=8)hit|=Qt::LeftEdge;
    else if(std::abs(pos.x()-box.right())<=8)hit|=Qt::RightEdge;
    if(std::abs(pos.y()-box.top())<=8)hit|=Qt::TopEdge;
    else if(std::abs(pos.y()-box.bottom())<=8)hit|=Qt::BottomEdge;
    return hit;
}

int ImageView::guideAt(QPointF pos,Drag &part) const {
    int best=-1;
    double distance=7;
    for(int i=int(draft.guides.size())-1;i>=0;i--) {
        const auto &line=draft.guides[i];
        const auto a=guidePoint(line.a),b=guidePoint(line.b);
        if(QLineF(a,pos).length()<=10) {part=Drag::First;return i;}
        if(QLineF(b,pos).length()<=10) {part=Drag::Second;return i;}
        const auto v=b-a;
        const double length=QPointF::dotProduct(v,v);
        if(length<=0)continue;
        const auto at=a+v*std::clamp(QPointF::dotProduct(pos-a,v)/length,0.,1.);
        const auto d=QLineF(pos,at).length();
        if(d<distance) {part=Drag::Move;distance=d;best=i;}
    }
    return best;
}

void ImageView::toolCursor(QPointF pos) {
    // Qt's Cocoa plugin synthesizes SizeAllCursor from a bitmap and can crash
    // in QImage::toCGImage. Use the same native hand as the pan tool instead.
    Qt::CursorShape shape=picking?Qt::CrossCursor:Qt::OpenHandCursor;
    if(tool==GeometryTool::Perspective) {
        Drag part=Drag::Draw;
        shape=guideAt(pos,part)<0?Qt::CrossCursor:Qt::OpenHandCursor;
    } else if(tool==GeometryTool::Crop) {
        const auto hit=cropEdges(pos);
        const int x=hit.testFlag(Qt::LeftEdge)?-1:hit.testFlag(Qt::RightEdge);
        const int y=hit.testFlag(Qt::TopEdge)?-1:hit.testFlag(Qt::BottomEdge);
        if(x && y)shape=x*y>0?Qt::SizeFDiagCursor:Qt::SizeBDiagCursor;
        else if(x || y)shape=x?Qt::SizeHorCursor:Qt::SizeVerCursor;
        else shape=draft.crop.contains(unitPoint(pos)) && draft.crop!=QRectF(0,0,1,1)?
                   Qt::OpenHandCursor:Qt::CrossCursor;
    }
    if(cursor().shape()!=shape)setCursor(shape);
}

void ImageView::guideMenu(int index,QPoint pos) {
    auto *menu=new QMenu(this);
    menu->setObjectName("guideMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const auto saved=baseline;
    auto change=[this,index,saved](std::optional<bool> axis){
        if(tool!=GeometryTool::Perspective || baseline!=saved)return;
        auto edit=saved;
        if(axis) {
            if(edit.guides[index].vertical==*axis)return;
            edit.guides[index].vertical=*axis;
            edit.guides[index].level=!*axis;
        } else edit.guides.removeAt(index);
        emit geometryEdited(edit);
    };
    for(bool vertical:{false,true}) {
        auto *action=menu->addAction(vertical?"Vertical":"Horizontal");
        action->setCheckable(true);
        action->setChecked(saved.guides[index].vertical==vertical);
        action->setEnabled(action->isChecked() || saved.count(vertical)<2);
        connect(action,&QAction::triggered,this,[=]{change(vertical);});
    }
    menu->addSeparator();
    connect(menu->addAction("Delete"),&QAction::triggered,this,[=]{change({});});
    menu->popup(pos);
}

void ImageView::beginGesture(QMouseEvent *e) {
    if(frame.isNull() || upright.isEmpty() || drag!=Drag::None)return;
    const auto pos=e->position();
    const bool right=e->button()==Qt::RightButton;
    if(!right && e->button()!=Qt::LeftButton)return;
    dragPoint=pressed=unitPoint(pos);
    if(tool==GeometryTool::Perspective) {
        Drag part=Drag::Draw;
        const int line=guideAt(pos,part);
        if(right) {
            if(line>=0)guideMenu(line,e->globalPosition().toPoint());
            return;
        }
        if(line<0) {
            if(!bounds().contains(pos))return;
            if(draft.guides.size()>=4) {
                QToolTip::showText(e->globalPosition().toPoint(),"Right-click a guide to change or delete it");return;
            }
            currentLine=int(draft.guides.size());
            const auto source=bounded(correction.inverted().map(pressed));
            draft.guides.append({source,source,false});
        } else currentLine=line;
        drag=part;
    } else {
        if(right)return;
        edges=cropEdges(pos);
        if(edges)drag=Drag::Resize;
        else if(!bounds().contains(pos))return;
        else if(draft.crop.contains(pressed) && draft.crop!=QRectF(0,0,1,1) &&
                !e->modifiers().testFlag(Qt::ShiftModifier))drag=Drag::Move;
        else drag=Drag::Draw;
    }
    if(drag==Drag::Move || drag==Drag::First || drag==Drag::Second)setCursor(Qt::ClosedHandCursor);
    update();
}

void ImageView::resizeCrop(QPointF point) {
    const auto &box=baseline.crop;
    const bool draw=drag==Drag::Draw;
    const int x=draw?(point.x()>=pressed.x()?1:-1):edges.testFlag(Qt::LeftEdge)?-1:edges.testFlag(Qt::RightEdge);
    const int y=draw?(point.y()>=pressed.y()?1:-1):edges.testFlag(Qt::TopEdge)?-1:edges.testFlag(Qt::BottomEdge);
    // A corner fixes its opposite corner. An edge fixes the opposite edge's midpoint.
    const auto anchor=draw?pressed:box.center()-QPointF(x*box.width()/2,y*box.height()/2);
    auto available=[](double a,int sign){return sign>0?1-a:sign<0?a:2*std::min(a,1.-a);};
    const double maxW=available(anchor.x(),x),maxH=available(anchor.y(),y);
    const auto size=draft.orientedSize(upright);
    const double minW=std::min(maxW,std::max(1./size.width(),14./bounds().width()));
    const double minH=std::min(maxH,std::max(1./size.height(),14./bounds().height()));
    if(!draw)point=box.center()+QPointF(x*box.width()/2,y*box.height()/2)+(point-pressed);
    double w=x?x*(point.x()-anchor.x()):box.width();
    double h=y?y*(point.y()-anchor.y()):box.height();
    if(const double ratio=draft.aspectRatio()*size.height()/size.width();ratio>0) {
        const double limit=std::min(maxW,maxH*ratio);
        if(!x)w=h*ratio;
        else if(y)w=std::max(w,h*ratio);
        w=std::clamp(w,std::min(limit,std::max(minW,minH*ratio)),limit);
        h=std::min(maxH,w/ratio);
    } else {
        w=std::clamp(w,minW,maxW);
        h=std::clamp(h,minH,maxH);
    }
    if(w<=0 || h<=0)return;
    draft.crop={std::clamp(anchor.x()+(x-1)*w/2,0.,1.-w),std::clamp(anchor.y()+(y-1)*h/2,0.,1.-h),w,h};
}

void ImageView::moveGesture(QPointF pos) {
    if(drag==Drag::None) {toolCursor(pos);return;}
    const auto point=unitPoint(pos);
    auto shift=[](QRectF box,QPointF delta) {
        return QPointF(std::clamp(delta.x(),-box.left(),1.-box.right()),
                       std::clamp(delta.y(),-box.top(),1.-box.bottom()));
    };
    if(tool==GeometryTool::Crop) {
        if(drag==Drag::Move)draft.crop=baseline.crop.translated(shift(baseline.crop,point-pressed));
        else resizeCrop(point);
        emit cropSizeChanged(draft.pixels(upright).size());
    } else {
        // Map the moving handle back through the last accepted correction.
        // On release geometryEdited supplies the new edit to setTool().
        const auto toSource=correction.inverted();
        dragPoint=point;
        auto &line=draft.guides[currentLine];
        if(drag==Drag::Draw) {
            line.b=bounded(toSource.map(point));
            auto d=onImage(point)-onImage(pressed);
            line.vertical=std::abs(d.y())>std::abs(d.x());
            line.level=!line.vertical;
        } else if(drag==Drag::Move) {
            const auto &g=baseline.guides[currentLine];
            const auto delta=shift(QRectF(g.a,g.b).normalized(),toSource.map(point)-toSource.map(pressed));
            line.a=g.a+delta;line.b=g.b+delta;
        } else {
            auto &end=drag==Drag::First?line.a:line.b;
            const auto &g=baseline.guides[currentLine];
            const auto initial=bounded(correction.map(drag==Drag::First?g.a:g.b));
            end=bounded(toSource.map(bounded(initial+point-pressed)));
        }
        const auto length=QLineF(guidePoint(line.a),guidePoint(line.b)).length();
        emit guidesChanged(length<6 || draft.count(line.vertical)>2?baseline:draft);
    }
    update();
}

bool ImageView::cancelGesture() {
    if(drag==Drag::None)return false;
    draft=baseline;drag=Drag::None;currentLine=-1;
    if(tool==GeometryTool::Perspective)emit guidesChanged(baseline);
    else emit cropSizeChanged(draft.pixels(upright).size());
    toolCursor(mapFromGlobal(QCursor::pos()));update();
    return true;
}

void ImageView::endGesture(QPointF pos) {
    if(unitPoint(pos)==pressed) {cancelGesture();return;}
    moveGesture(pos);
    if(tool==GeometryTool::Crop)draft.alignCrop(upright);
    if((drag==Drag::Draw && QLineF(onImage(pressed),pos).length()<6) ||
       (tool==GeometryTool::Crop && draft.pixels(upright)==baseline.pixels(upright))) {
        cancelGesture();return;
    }
    if(tool==GeometryTool::Perspective) {
        const auto &g=draft.guides[currentLine];
        if(QLineF(guidePoint(g.a),guidePoint(g.b)).length()<6) {cancelGesture();return;}
        if(draft.count(g.vertical)>2) {
            QToolTip::showText(mapToGlobal(pos.toPoint()),g.vertical?"Two vertical guides already set":"Two horizontal guides already set");
            cancelGesture();return;
        }
    }
    drag=Drag::None;currentLine=-1;
    if(draft!=baseline)emit geometryEdited(draft);
    update();
}

} // namespace origin
