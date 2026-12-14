#pragma once
#include "core/notificationconfig.h"
#include <QDBusMessage>
#include <QMap>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QUrl>

namespace snip {
QDBusMessage screenshotNotification(const QString &title, const QString &body,
                                    const QString &imagePath, int timeout,
                                    const QStringList &actions = {}, quint8 urgency = 255,
                                    uint replaces = 0);

// Retain URLs per notification, independently of the current recognition result.
class NotificationActions final : public QObject {
  Q_OBJECT
public:
  explicit NotificationActions(QObject *parent = nullptr);
  void show(const QString &title, const QString &body, int timeout, const QUrl &url = {},
            const NotificationOptions &options = {});
  void showSaved(const QString &title, const QString &body, int timeout, const QString &filename,
                 const QString &command, bool image, const QString &upload = {},
                 const NotificationOptions &options = {});
  void showProgress(const QString &title, const QString &body, quint64 token,
                    const NotificationOptions &options = {});
  void closeProgress(quint64 token);
  void invalidate();
  void dismissAll();
signals:
  void openRequested(const QUrl &url);
  void editRequested(const QString &filename, const QString &command);
  void fileOpenRequested(const QString &filename, bool folder);
  void uploadRequested(const QString &filename, const QString &destination, bool lens);
  void cancelRequested(quint64 token);
private slots:
  void actionInvoked(uint id, const QString &action);
  void notificationClosed(uint id, uint reason);

private:
  QMap<uint, QUrl> m_urls;
  QSet<uint> m_visible;
  QMap<uint, QSet<QString>> m_allowed;
  QMap<QString, uint> m_replacements;
  QSet<QString> m_inFlight;

  struct SavedAction {
    QString filename, command, upload;
  };

  QMap<uint, SavedAction> m_saved;
  QMap<uint, quint64> m_progress;
  QSet<quint64> m_activeProgress;

  struct Pending {
    QDBusMessage message;
    QUrl url;
    SavedAction saved;
    NotificationOptions options;
    quint64 token = 0;
  };

  QMap<QString, QQueue<Pending>> m_pending;
  void send(QDBusMessage message, const QUrl &url, const SavedAction &saved = {},
            const NotificationOptions &options = {}, quint64 token = 0);
  quint64 m_epoch = 0;
  quint64 m_serviceEpoch = 0;
  void closeNotification(uint id);
};
} // namespace snip
