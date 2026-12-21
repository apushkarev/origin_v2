#pragma once
#include "raw.h"

namespace origin {
// Source edits are auto-loaded. Export records describe already baked pixels
// and have a different suffix to distinguish them from RAW sidecars.
QJsonObject readSidecar(const QString &source);
// Returns true when a matching older matrix edit has moved to a new SSF profile.
bool restoreSettings(const QJsonObject &record,const Catalog &catalog,Edit &edit,
                     const QStringList &lights,const QString &matrixCamera={});
QJsonObject writeSidecar(const QString &source,const Edit &edit,Framing crop,const QJsonObject &expected);
void checkExportRecord(const QString &output);
void writeExportRecord(const QString &output,QJsonObject record);
} // namespace origin
