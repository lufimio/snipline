#pragma once
#include <QJsonObject>
#include <QStringList>

namespace snip {
struct NotificationOptions {
  bool enabled = true;
  int timeout = 5000;
  quint8 urgency = 1;
  bool replace = false;
  QString event;
  QStringList buttons{"open", "folder", "edit", "upload", "cancel"};
  bool path = true, filename = true, uploader = true, url = true;
  bool text = false, preview = true, errorDetails = true;
};

QStringList notificationEventNames();
QStringList notificationButtons(const QString &event);
bool validateNotificationSettings(const QJsonObject &settings, QString *error);
NotificationOptions notificationOptions(const QJsonObject &settings, const QString &event,
                                        bool enabled, int timeout);
} // namespace snip
