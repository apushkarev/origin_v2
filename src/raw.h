#pragma once

#include "profile.h"
#include "output.h"
#include "processing.h"
#include <QMutex>
#include <QRect>

namespace origin {
struct SceneBuffer;
struct PublishSource;
// Exports have a separate native-resolution renderer.
enum class RenderMode { Reference, Preview };
enum class Framing { Camera, Full, ThreeTwo, FourThree };
enum class Recovery { Off, Conservative, Guided };
struct RawPhoto {
    static bool accepts(const QString &path);
    static QString fileFilter();
    static QString formatList();
    static QImage thumbnail(const QString &path,Edit &base,QStringList &lights,QString &matrixCamera);
    static QImage filmstripPreview(const QString &path,Framing framing,const Edit &base,
                                   const Edit &grade,const Catalog &catalog,int target);
    bool matrixOnly() const {return profile->lights.isEmpty();}
    // Exact name written by the matrix fallback, for reading its earlier edits.
    QString matrixCamera;
    static std::shared_ptr<RawPhoto> open(const QString &path,const QString &root=dataRoot(),Framing framing=Framing::Camera);
    std::shared_ptr<const Profile> profile;
    QString path,digest,sensorDigest,decoder,format;
    QSize sensorSize;
    QRect crop;
    QString cropSource;
    Framing framing=Framing::Camera;
    int orientation=0,iso=0,white=0;
    double shutter=0,aperture=0,scale=0,normalizer=0;
    bool calibrated=false,linear=false,warpPending=false;
    Matrix cameraToXYZ{};
    Vec asShot{1,1,1};
    Vec clipStart{1,1,1}; // Normalized recovery onset in camera RGB
    QString cfa() const;
    std::array<int,4> black{},limit{},channels{};
    int clipped=0,underBlack=0;
    std::vector<quint16> pixels;
    std::vector<quint8> flags;
    // Camera RGB ratios per upright tile. Empty when no highlight qualifies.
    std::vector<float> highlightMap;
    // Zero means the declared white levels are also the clipping levels.
    int fileCeiling=0;
    std::array<int,4> flagLevels() const;
    void classifySites(bool dxoLinear=false);
    void buildHighlightMap();
    QSize size() const;
    QSize outputSize(const Edit &edit) const {return edit.geometry.pixels(size()).size();}
    Edit defaults(const Catalog &catalog) const;
    Vec gains(const Edit &edit) const;
    Vec camera(int x,int y,bool *clipped=nullptr,quint8 *mask=nullptr) const;
    Vec recover(int x,int y,Vec sensor,quint8 mask,Vec gains,Recovery mode) const;
    bool pickNeutral(QPoint pos,Edit &edit) const;
    QJsonObject metadata(const Edit &edit) const;
    Frame render(const Edit &edit,const Catalog &catalog,int target,bool full,
                 RenderMode mode=RenderMode::Reference) const;
    Frame renderFit(const Edit &,const Catalog &,int target,QSize raster,
                    RenderMode mode=RenderMode::Reference,SkinView monitor=SkinView::Off) const;
    // Update only the missing part of this grade's zoomed view.
    void refine(Frame &,const Edit &,const Catalog &,int target,Viewport) const;
    QJsonObject exportImage(const QString &output,const Edit &,const Catalog &,int target,const ExportOptions &) const;
    void preparePublish(PublishSource &,const Catalog &,int target,int longEdge) const;
    void clearCache() const;
private:
    QJsonObject developOutput(const QString &,const Edit &,const Catalog &,int,const ExportOptions &,PublishSource *) const;
    friend struct SceneBuffer;
#if defined(Q_OS_MACOS) || defined(ORIGIN_D3D12)
    mutable std::shared_ptr<struct SensorSource> source;
#endif
    std::shared_ptr<const SceneBuffer> sceneBuffer(const Edit &,const Catalog &,QSize raster,
                                                   QRect area={},RenderMode mode=RenderMode::Reference,
                                                   bool analysis=false) const;
    AutoLevels autoLevels(const Edit &,const Catalog &,int target,bool *accelerated=nullptr) const;
    mutable QMutex cacheLock;
    mutable std::shared_ptr<const SceneBuffer> cache,regionCache,analysisCache;
    mutable std::optional<Edit> analyzed;
    mutable int analyzedTarget=-1;
    mutable AutoLevels endpoints;
    mutable bool analysisPreview=false,analysisGpu=false;
};
}
