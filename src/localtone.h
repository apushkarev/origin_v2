#pragma once
#include <QMap>
#include <QMutex>
#include <QString>
#include <vector>

namespace origin {
enum class ToneFilter { Guarded, Legacy };

// Bound to a single converted frame. Comparing the guide itself also catches
// changes to exposure, contrast and pivot. Both creative CATs run later.
class ToneCache {
    friend struct LocalTone;
    struct Entry {
        int radius;
        std::vector<float> base;
    };
    QMutex mutex;
    int width=0;
    std::vector<float> guide;
    std::vector<Entry> entries;
};

struct LocalTone {
    explicit LocalTone(const QMap<QString,double> &settings,ToneFilter filter);
    bool enabled() const {return method!=ToneFilter::Legacy && (shadow.amount || highlight.amount);}
    // Add local tone to an existing gain plane, or create it when EQ is off.
    int padding(int longEdge) const;
    void apply(const std::vector<float> &stops,int width,int height,
               std::vector<float> &gains,ToneCache *cache=nullptr,int longEdge=0) const;
    struct Zone {double amount,width,radius;};
    static int pixels(Zone zone,int length);
    ToneFilter method;
    Zone shadow,highlight;
};
} // namespace origin
