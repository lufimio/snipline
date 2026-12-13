#include "notificationconfig.h"
#include <QJsonArray>
#include <QSet>
#include <cmath>

namespace snip {
QStringList notificationEventNames() {
  return {"screenshotSaved", "recordingSaved", "screenshotCopied", "uploadProgress",
          "uploadSucceeded", "uploadFailed",   "uploadCancelled",  "qrSucceeded",
          "qrEmpty",         "qrFailed",       "ocrSucceeded",     "ocrEmpty",
          "ocrFailed",       "captureFailed",  "recordingFailed",  "recordingStopped",
          "operationFailed"};
}

QStringList notificationButtons(const QString &event) {
  if (event == "screenshotSaved" || event == "recordingSaved" || event == "recordingStopped") {
    return {"open", "folder", "edit", "upload"};
  }
  if (event == "uploadSucceeded" || event == "qrSucceeded") {
    return {"open"};
  }
  if (event == "uploadProgress") {
    return {"cancel"};
  }
  return {};
}

namespace {
void apply(NotificationOptions &options, const QJsonObject &object) {
  if (object.contains("enabled")) {
    options.enabled = object["enabled"].toBool();
  }
  if (object.contains("timeout")) {
    options.timeout = object["timeout"].toInt();
  }
  if (object.contains("replace")) {
    options.replace = object["replace"].toBool();
  }
  if (object.contains("urgency")) {
    const auto urgency = object["urgency"].toString();
    options.urgency = urgency == "low" ? 0 : urgency == "critical" ? 2 : 1;
  }
  if (object.contains("buttons")) {
    options.buttons.clear();
    for (const auto &button : object["buttons"].toArray()) {
      options.buttons.append(button.toString());
    }
  }
  const auto content = object["content"].toObject();
  const QPair<const char *, bool *> fields[] = {{"path", &options.path},
                                                {"filename", &options.filename},
                                                {"uploader", &options.uploader},
                                                {"url", &options.url},
                                                {"text", &options.text},
                                                {"preview", &options.preview},
                                                {"errorDetails", &options.errorDetails}};
  for (const auto entry : fields) {
    if (content.contains(entry.first)) {
      *entry.second = content[entry.first].toBool();
    }
  }
}

bool validate(const QJsonObject &object, const QString &event, bool root, QString *error) {
  const auto reject = [&](const QString &message) {
    if (error) {
      *error =
          "notifications" + (event.isEmpty() ? QString{} : ".events." + event) + ": " + message;
    }
    return false;
  };
  for (auto it = object.begin(); it != object.end(); ++it) {
    const auto &key = it.key();
    if (key == "enabled" || key == "replace") {
      if (!it.value().isBool()) {
        return reject(key + " must be boolean.");
      }
    } else if (key == "timeout") {
      const double value = it.value().toDouble(-2);
      if (!it.value().isDouble() || !std::isfinite(value) || std::floor(value) != value ||
          value < -1 || value > 600000 || (event == "uploadFailed" && value <= 0)) {
        return reject(
            "timeout must be -1, 0, or 1–600000 ms; uploadFailed requires a positive timeout.");
      }
    } else if (key == "urgency") {
      if (!it.value().isString() ||
          !QStringList{"low", "normal", "critical"}.contains(it.value().toString())) {
        return reject("urgency must be low, normal or critical.");
      }
    } else if (key == "content") {
      if (!it.value().isObject()) {
        return reject("content must be an object.");
      }
      const auto content = it.value().toObject();
      for (auto field = content.begin(); field != content.end(); ++field) {
        if (!QStringList{"path", "filename", "uploader", "url", "text", "preview", "errorDetails"}
                 .contains(field.key()) ||
            !field.value().isBool()) {
          return reject("unknown/non-boolean content field " + field.key());
        }
      }
    } else if (key == "buttons" && !root) {
      if (!it.value().isArray()) {
        return reject("buttons must be an array.");
      }
      QSet<QString> seen;
      const auto allowed = notificationButtons(event);
      for (const auto &value : it.value().toArray()) {
        if (!value.isString() || !allowed.contains(value.toString()) ||
            seen.contains(value.toString())) {
          return reject("unsupported or duplicate button for this event.");
        }
        seen.insert(value.toString());
      }
    } else if (key == "events" && root) {
      if (!it.value().isObject()) {
        return reject("events must be an object.");
      }
      const auto events = it.value().toObject();
      for (auto entry = events.begin(); entry != events.end(); ++entry) {
        if (!notificationEventNames().contains(entry.key()) || !entry.value().isObject()) {
          return reject("unknown event or non-object policy: " + entry.key());
        }
        if (!validate(entry.value().toObject(), entry.key(), false, error)) {
          return false;
        }
      }
    } else {
      return reject("unknown setting " + key);
    }
  }
  return true;
}
} // namespace

bool validateNotificationSettings(const QJsonObject &settings, QString *error) {
  return validate(settings, {}, true, error);
}

NotificationOptions notificationOptions(const QJsonObject &settings, const QString &event,
                                        bool enabled, int timeout) {
  NotificationOptions options;
  options.event = event;
  options.buttons = notificationButtons(event);
  options.timeout = event == "uploadProgress" ? 0 : timeout;
  auto defaults = settings;
  defaults.remove("enabled"); // Config's master switch also handles CLI overrides.
  apply(options, defaults);
  apply(options, settings["events"].toObject()[event].toObject());
  options.enabled = enabled && options.enabled;
  // Upload failures must not become permanent, even with a persistent global default.
  if (event == "uploadFailed" && options.timeout <= 0) {
    options.timeout = 5000;
  }
  return options;
}
} // namespace snip
