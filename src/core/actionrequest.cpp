#include "actionrequest.h"
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

namespace snip {
bool ActionRequest::parse(const QJsonObject &object, const Config &defaults, ActionRequest *request,
                          QString *error) {
  const auto reject = [&](const QString &message) {
    *error = message;
    return false;
  };
  const QSet<QString> booleans{"no-ui",        "cursor",        "live",
                               "frozen",       "system-audio",  "no-system-audio",
                               "microphone",   "no-microphone", "clipboard",
                               "no-clipboard", "notifications", "no-notifications"};
  const QSet<QString> strings{"command",
                              "target",
                              "region",
                              "window",
                              "monitor",
                              "output",
                              "action",
                              "directory",
                              "format",
                              "video-format",
                              "codec",
                              "encoder",
                              "fps",
                              "countdown",
                              "max-duration",
                              "editor",
                              "filename-template",
                              "ocr-languages",
                              "service",
                              "lens-service",
                              "system-audio-device",
                              "microphone-device"};
  for (auto it = object.begin(); it != object.end(); ++it) {
    if (booleans.contains(it.key())) {
      if (!it.value().isBool() || !it.value().toBool()) {
        return reject("Invalid flag " + it.key());
      }
    } else if (strings.contains(it.key())) {
      if (!it.value().isString() || it.value().toString().trimmed().isEmpty()) {
        return reject("Expected a nonempty value for " + it.key());
      }
    } else if (it.key() == "audio-source") {
      if (!it.value().isArray() || it.value().toArray().isEmpty()) {
        return reject("audio-source must be a nonempty array.");
      }
      for (const auto &value : it.value().toArray()) {
        if (!value.isString() || value.toString().isEmpty()) {
          return reject("Invalid audio-source.");
        }
      }
    } else {
      return reject("Unknown request option: " + it.key());
    }
  }
  ActionRequest next;
  next.config = defaults;
  next.command = object.value("command").toString("capture");
  if (!QStringList{"capture", "record", "qr", "ocr", "lens"}.contains(next.command)) {
    return reject("Action commands are capture, record, qr, ocr and lens.");
  }
  const bool record = next.command == "record";
  const bool recognition = next.command == "qr" || next.command == "ocr";
  next.target = object.value("target").toString(
      recognition || next.command == "lens" ? "region" : defaults.target);
  int targets = 0;
  for (const auto &key : {"region", "window", "monitor"}) {
    if (!object.contains(key)) {
      continue;
    }
    ++targets;
    const QString implied = QString(key);
    if (object.contains("target") && next.target != implied) {
      return reject("Explicit geometry/window/output conflicts with the target.");
    }
    next.target = implied;
  }
  if (targets > 1) {
    return reject("--region, --window and --monitor are mutually exclusive.");
  }
  if (!QStringList{"region", "monitor", "window"}.contains(next.target)) {
    return reject("Targets are region, monitor and window.");
  }
  next.noUi = object.value("no-ui").toBool();
  next.cursor = object.value("cursor").toBool();
  if (recognition && next.cursor) {
    return reject("QR/OCR always exclude cursor pixels.");
  }
  for (const auto &pair :
       {qMakePair("live", "frozen"), qMakePair("system-audio", "no-system-audio"),
        qMakePair("microphone", "no-microphone"), qMakePair("clipboard", "no-clipboard"),
        qMakePair("notifications", "no-notifications")}) {
    if (object.contains(pair.first) && object.contains(pair.second)) {
      return reject(QString("Conflicting options --%1 and --%2.").arg(pair.first, pair.second));
    }
  }
  if (record && (object.contains("live") || object.contains("frozen"))) {
    return reject("Recording selection is always live.");
  }
  for (const auto &key : {"video-format", "codec", "encoder", "fps", "countdown", "max-duration",
                          "system-audio", "no-system-audio", "microphone", "no-microphone",
                          "system-audio-device", "microphone-device", "audio-source"}) {
    if (!record && object.contains(key)) {
      return reject(QString("--%1 requires record.").arg(key));
    }
  }
  if (record && object.contains("format")) {
    return reject("Use --video-format with record.");
  }
  if (object.contains("ocr-languages") && next.command != "ocr") {
    return reject("--ocr-languages requires ocr.");
  }
  if (object.contains("lens-service") && next.command != "lens") {
    return reject("--lens-service requires lens.");
  }
  next.resultAction = object.value("action").toString("capture");
  if (!QStringList{"capture", "save", "copy", "open", "folder", "edit", "upload"}.contains(
          next.resultAction) ||
      (record && next.resultAction == "copy") ||
      ((recognition || next.command == "lens") && object.contains("action"))) {
    return reject("Invalid result action for this command.");
  }
  if (object.contains("region")) {
    static const QRegularExpression expression(
        R"(^\s*(-?\d+)\s*,\s*(-?\d+)(?:\s*,\s*|\s+)(\d+)(?:\s*,\s*|x)(\d+)\s*$)");
    const auto match = expression.match(object.value("region").toString());
    if (!match.hasMatch()) {
      return reject("Region must be 'x,y,width,height' or 'x,y widthxheight'.");
    }
    const double x = match.captured(1).toDouble(), y = match.captured(2).toDouble();
    const double w = match.captured(3).toDouble(), h = match.captured(4).toDouble();
    if (qAbs(x) > 1000000 || qAbs(y) > 1000000 || w < 1 || h < 1 || w > 32768 || h > 32768 ||
        w * h > 100000000) {
      return reject("Region exceeds capture bounds.");
    }
    next.region = {x, y, w, h};
  }
  next.window = object.value("window").toString();
  next.monitor = object.value("monitor").toString();
  if (object.contains("output")) {
    if (recognition || next.command == "lens" || next.resultAction == "copy") {
      return reject("--output requires a screenshot or recording that saves a file.");
    }
    next.outputFile = QFileInfo(object.value("output").toString()).absoluteFilePath();
    if (QFileInfo::exists(next.outputFile)) {
      return reject("Output file already exists; refusing to overwrite.");
    }
  }
  QJsonObject settings, screenshots, recording;
  const auto copy = [&](const char *option, QJsonObject &to, const char *key) {
    if (object.contains(option)) {
      to.insert(key, object.value(option));
    }
  };
  copy("directory", record ? recording : screenshots, "directory");
  copy("editor", record ? recording : screenshots, "editor");
  copy("format", screenshots, "format");
  copy("video-format", recording, "format");
  copy("codec", recording, "codec");
  copy("encoder", recording, "encoder");
  if (!next.outputFile.isEmpty() && !object.contains(record ? "video-format" : "format")) {
    auto extension = QFileInfo(next.outputFile).suffix().toLower();
    if (extension == "jpg") {
      extension = "jpeg";
    }
    (record ? recording : screenshots).insert("format", extension);
  }
  copy("filename-template", settings, "filenameTemplate");
  for (const auto &key : {"fps", "countdown", "max-duration"}) {
    if (!object.contains(key)) {
      continue;
    }
    bool ok = false;
    const int value = object.value(key).toString().toInt(&ok);
    if (!ok) {
      return reject(QString("Invalid integer for --%1.").arg(key));
    }
    recording.insert(QString(key) == "max-duration" ? "maxDuration" : key, value);
  }
  if (object.contains("live")) {
    screenshots.insert("live", true);
  }
  if (object.contains("frozen")) {
    screenshots.insert("live", false);
  }
  for (const auto &key : {"clipboard", "notifications"}) {
    if (object.contains(key)) {
      settings.insert(key, true);
    }
    if (object.contains(QString("no-") + key)) {
      settings.insert(key, false);
    }
  }
  if (object.contains("ocr-languages")) {
    settings.insert(
        "ocr", QJsonObject{
                   {"languages",
                    QJsonArray::fromStringList(
                        object.value("ocr-languages").toString().split(',', Qt::SkipEmptyParts))}});
  }
  if (!screenshots.isEmpty()) {
    settings.insert("screenshots", screenshots);
  }
  if (!recording.isEmpty()) {
    settings.insert("recording", recording);
  }
  if (!next.config.load(QJsonDocument(settings).toJson(QJsonDocument::Compact), {}, error)) {
    return false;
  }
  for (const auto &key : {"system-audio-device", "microphone-device"}) {
    if (!object.contains(key)) {
      continue;
    }
    const auto value = object.value(key).toString();
    for (auto ch : value) {
      if (!ch.isPrint()) {
        return reject("Invalid audio device name.");
      }
    }
    (QString(key) == "system-audio-device" ? next.config.systemAudioDevice
                                           : next.config.microphoneDevice) = value;
  }
  if (object.contains("system-audio")) {
    next.config.systemAudio = true;
  }
  if (object.contains("no-system-audio")) {
    next.config.systemAudio = false;
  }
  if (object.contains("microphone")) {
    next.config.microphone = true;
  }
  if (object.contains("no-microphone")) {
    next.config.microphone = false;
  }
  if (object.contains("service")) {
    next.config.uploadDestination = object.value("service").toString();
  }
  if (object.contains("lens-service")) {
    next.config.lensDestination = object.value("lens-service").toString();
  }
  for (const auto &id : object.value("audio-source").toArray()) {
    next.audioIds.append(id.toString());
  }
  next.audioIds.removeDuplicates();
  if (next.audioIds.size() > 16) {
    return reject("Select at most 16 audio sources.");
  }
  if (record) {
    next.config.live = true;
  }
  *request = std::move(next);
  return true;
}
} // namespace snip
