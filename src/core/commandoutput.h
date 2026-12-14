#pragma once
#include <QJsonDocument>
#include <QString>

namespace snip {
bool terminalColorsEnabled();
QString formatCommandOutput(const QString &command, const QJsonDocument &report, bool color);
} // namespace snip
