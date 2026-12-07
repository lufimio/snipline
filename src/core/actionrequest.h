#pragma once
#include "config.h"
#include <QJsonObject>
#include <QRectF>

namespace snip {
// A validated, per-invocation override. Parsing has no capture/network effects.
struct ActionRequest {
  Config config;
  QString command, target, window, monitor, outputFile, resultAction;
  QStringList audioIds;
  QRectF region;
  bool noUi = false, cursor = false;
  static bool parse(const QJsonObject &object, const Config &defaults, ActionRequest *request,
                    QString *error);
};
} // namespace snip
