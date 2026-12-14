#include "notification.h"
#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QUrl>
#include <QVariantMap>

namespace snip {
QDBusMessage screenshotNotification(const QString &title, const QString &body,
                                    const QString &imagePath, int timeout,
                                    const QStringList &actions, quint8 urgency, uint replaces) {
  QVariantMap hints;
  if (urgency <= 2) {
    hints.insert("urgency", QVariant::fromValue(uchar(urgency)));
  }
  // Saved files persist after overlays close and can be loaded asynchronously.
  const auto uri =
      imagePath.isEmpty() ? QString{} : QUrl::fromLocalFile(imagePath).toString(QUrl::FullyEncoded);
  if (!uri.isEmpty()) {
    hints.insert("image-path", uri);
  }
  auto message = QDBusMessage::createMethodCall("org.freedesktop.Notifications",
                                                "/org/freedesktop/Notifications",
                                                "org.freedesktop.Notifications", "Notify");
  message.setArguments({QStringLiteral("Snipline"), replaces,
                        uri.isEmpty() ? QStringLiteral("camera-photo") : uri, title,
                        body.toHtmlEscaped(), actions, hints, timeout});
  return message;
}

NotificationActions::NotificationActions(QObject *parent) : QObject(parent) {
  auto bus = QDBusConnection::sessionBus();
  bus.connect("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
              "org.freedesktop.Notifications", "ActionInvoked", this,
              SLOT(actionInvoked(uint, QString)));
  bus.connect("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
              "org.freedesktop.Notifications", "NotificationClosed", this,
              SLOT(notificationClosed(uint, uint)));
  auto *watcher = new QDBusServiceWatcher("org.freedesktop.Notifications", bus,
                                          QDBusServiceWatcher::WatchForOwnerChange, this);
  connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
          [this](const QString &, const QString &oldOwner, const QString &) {
            if (!oldOwner.isEmpty()) {
              ++m_serviceEpoch;
              m_visible.clear();
              m_progress.clear();
              m_activeProgress.clear();
              invalidate();
            }
          });
}

void NotificationActions::invalidate() {
  ++m_epoch;
  m_urls.clear();
  m_saved.clear();
  m_allowed.clear();
  m_replacements.clear();
  m_pending.clear();
  m_inFlight.clear();
  const auto tokens = m_activeProgress;
  for (const auto token : tokens) {
    closeProgress(token);
  }
}

void NotificationActions::closeNotification(uint id) {
  m_visible.remove(id);
  auto message = QDBusMessage::createMethodCall(
      "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
      "org.freedesktop.Notifications", "CloseNotification");
  message.setArguments({id});
  QDBusConnection::sessionBus().asyncCall(message);
}

void NotificationActions::dismissAll() {
  // Also invalidate queued/in-flight Notify calls. Their late replies must
  // close the returned IDs instead of registering stale actions again.
  invalidate();
  const auto visible = m_visible;
  for (const auto id : visible) {
    closeNotification(id);
  }
}

void NotificationActions::show(const QString &title, const QString &body, int timeout,
                               const QUrl &url, const NotificationOptions &options) {
  if (!options.enabled) {
    return;
  }
  const bool openable = url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty() &&
                        (url.scheme() == "https" || url.scheme() == "http") &&
                        options.buttons.contains("open");
  const auto message = screenshotNotification(
      title, body, {}, timeout, openable ? QStringList{"open", "Open"} : QStringList{},
      options.urgency);
  send(message, openable ? url : QUrl{}, {}, options);
}

void NotificationActions::showSaved(const QString &title, const QString &body, int timeout,
                                    const QString &filename, const QString &command, bool image,
                                    const QString &upload, const NotificationOptions &options) {
  if (!options.enabled) {
    return;
  }
  QStringList actions;
  if (options.buttons.contains("open")) {
    actions += QStringList{"open", "Open"};
  }
  if (options.buttons.contains("folder")) {
    actions += QStringList{"folder", "Open Folder"};
  }
  // The desktop notification protocol has no disabled-action representation.
  if (!command.trimmed().isEmpty() && options.buttons.contains("edit")) {
    actions += QStringList{"edit", "Edit"};
  }
  if (!upload.isEmpty() && options.buttons.contains("upload")) {
    actions += QStringList{"upload", "Upload"};
  }
  const auto message =
      screenshotNotification(title, body, image && options.preview ? filename : QString{}, timeout,
                             actions, options.urgency);
  send(message, {}, {filename, command, upload}, options);
}

void NotificationActions::send(QDBusMessage message, const QUrl &url, const SavedAction &saved,
                               const NotificationOptions &options, quint64 token) {
  const auto group = options.replace ? options.event : QString{};
  if (!group.isEmpty()) {
    if (m_inFlight.contains(group)) {
      auto &pending = m_pending[group];
      if (pending.size() >= 128) {
        pending.dequeue();
      }
      pending.enqueue({message, url, saved, options, token});
      return;
    }
    m_inFlight.insert(group);
    auto arguments = message.arguments();
    const auto previous = m_replacements.value(group);
    arguments[1] = previous;
    // Revoke old targets before the replacement is visible, not after its reply.
    m_urls.remove(previous);
    m_saved.remove(previous);
    m_allowed.remove(previous);
    m_progress.remove(previous);
    message.setArguments(arguments);
  }
  QSet<QString> allowed;
  const auto buttons = message.arguments()[5].toStringList();
  for (int i = 0; i + 1 < buttons.size(); i += 2) {
    allowed.insert(buttons[i]);
  }
  const auto epoch = m_epoch;
  const auto serviceEpoch = m_serviceEpoch;
  auto *pending =
      new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), this);
  connect(pending, &QDBusPendingCallWatcher::finished, this,
          [this, epoch, serviceEpoch, url, saved, group, allowed,
           token](QDBusPendingCallWatcher *call) {
            const QDBusPendingReply<uint> reply = *call;
            if (!reply.isError() && serviceEpoch == m_serviceEpoch &&
                (epoch != m_epoch || (token && !m_activeProgress.contains(token)))) {
              closeNotification(reply.value());
            } else if (serviceEpoch == m_serviceEpoch && epoch == m_epoch && !reply.isError()) {
              // Track actionless notices too; otherwise UI opening cannot dismiss them.
              if (!m_visible.contains(reply.value()) && m_visible.size() >= 256) {
                const auto retired = *m_visible.begin();
                closeNotification(retired);
                notificationClosed(retired, 3);
              }
              m_visible.insert(reply.value());
              m_urls.remove(reply.value());
              m_saved.remove(reply.value());
              m_allowed.remove(reply.value());
              if (!group.isEmpty()) {
                m_replacements[group] = reply.value();
              }
              if ((!url.isEmpty() || !saved.filename.isEmpty()) &&
                  m_urls.size() + m_saved.size() >= 128) {
                if (!m_urls.isEmpty()) {
                  m_allowed.remove(m_urls.firstKey());
                  m_urls.erase(m_urls.begin());
                } else {
                  m_allowed.remove(m_saved.firstKey());
                  m_saved.erase(m_saved.begin());
                }
              }
              if (token) {
                m_progress.insert(reply.value(), token);
              } else if (!url.isEmpty()) {
                m_urls.insert(reply.value(), url);
              } else if (!saved.filename.isEmpty()) {
                m_saved.insert(reply.value(), saved);
              }
              if (!allowed.isEmpty()) {
                m_allowed.insert(reply.value(), allowed);
              }
            }
            call->deleteLater();
            if (epoch == m_epoch && !group.isEmpty()) {
              m_inFlight.remove(group);
              if (m_pending.contains(group) && !m_pending[group].isEmpty()) {
                const auto next = m_pending[group].dequeue();
                if (m_pending[group].isEmpty()) {
                  m_pending.remove(group);
                }
                send(next.message, next.url, next.saved, next.options, next.token);
              }
            }
          });
}

void NotificationActions::actionInvoked(uint id, const QString &action) {
  if (!m_allowed.value(id).contains(action)) {
    return;
  }
  if (action == "cancel" && m_progress.contains(id)) {
    const auto token = m_progress.value(id);
    closeProgress(token);
    emit cancelRequested(token);
    return;
  }
  if (m_saved.contains(id)) {
    const auto saved = m_saved.value(id);
    if (action == "edit" && !saved.command.trimmed().isEmpty()) {
      m_saved.remove(id);
      m_allowed.remove(id);
      emit editRequested(saved.filename, saved.command);
    } else if (action == "open" || action == "folder") {
      m_saved.remove(id);
      m_allowed.remove(id);
      emit fileOpenRequested(saved.filename, action == "folder");
    } else if (action == "upload" && !saved.upload.isEmpty()) {
      m_saved.remove(id);
      m_allowed.remove(id);
      emit uploadRequested(saved.filename, saved.upload, false);
    }
    return;
  }
  if (action != "open" || !m_urls.contains(id)) {
    return;
  }
  const auto url = m_urls.take(id);
  m_allowed.remove(id);
  emit openRequested(url);
}

void NotificationActions::notificationClosed(uint id, uint reason) {
  Q_UNUSED(reason)
  m_visible.remove(id);
  m_urls.remove(id);
  m_saved.remove(id);
  m_allowed.remove(id);
  for (auto it = m_replacements.begin(); it != m_replacements.end();) {
    if (it.value() == id) {
      it = m_replacements.erase(it);
    } else {
      ++it;
    }
  }
  if (m_progress.contains(id)) {
    m_activeProgress.remove(m_progress.take(id));
  }
}

void NotificationActions::showProgress(const QString &title, const QString &body, quint64 token,
                                       const NotificationOptions &options) {
  if (!options.enabled) {
    return;
  }
  m_activeProgress.insert(token);
  const auto message = screenshotNotification(
      title, body, {}, options.event.isEmpty() ? 0 : options.timeout,
      options.buttons.contains("cancel") ? QStringList{"cancel", "Cancel"} : QStringList{},
      options.urgency);
  send(message, {}, {}, options, token);
}

void NotificationActions::closeProgress(quint64 token) {
  m_activeProgress.remove(token);
  for (auto it = m_progress.begin(); it != m_progress.end();) {
    if (it.value() != token) {
      ++it;
      continue;
    }
    closeNotification(it.key());
    m_allowed.remove(it.key());
    for (auto replacement = m_replacements.begin(); replacement != m_replacements.end();) {
      if (replacement.value() == it.key()) {
        replacement = m_replacements.erase(replacement);
      } else {
        ++replacement;
      }
    }
    it = m_progress.erase(it);
  }
}
} // namespace snip
