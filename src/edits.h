#pragma once
#include "raw.h"
#include <optional>

namespace origin {
// Capture the original bytes before validation, including malformed JSON.
// Only a rejected sidecar needs to keep them until the first edit.
QJsonObject readSidecar(const QString &source,std::optional<QByteArray> *snapshot=nullptr);
// Returns true when a matching older matrix edit has moved to a new SSF profile.
bool restoreSettings(const QJsonObject &record,const Catalog &catalog,Edit &edit,
                     const QStringList &lights,const QString &matrixCamera={});
QJsonObject writeSidecar(const QString &source,const Edit &edit,Framing crop,const QJsonObject &expected,
                         const std::optional<QByteArray> &rejected=std::nullopt);
void checkExportRecord(const QString &output);
void writeExportRecord(const QString &output,QJsonObject record);
} // namespace origin
