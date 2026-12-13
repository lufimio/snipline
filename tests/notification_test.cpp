#include "notification.h"
#include "controller.h"
#include <QDBusConnection>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QGuiApplication>
#include <QScreen>
#include <QClipboard>
#include <ZXing/MultiFormatWriter.h>
#include <ZXing/BitMatrix.h>
#include <QtTest>

class FakeNotifications : public QObject {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")
public:
  uint next = 1;
  QList<QStringList> actions;
  QStringList bodies;
  QList<uint> closed;
  QList<uint> replacements, ids;
  QList<int> timeouts;
  QList<QVariantMap> hints;
public slots:

  uint Notify(const QString &, uint replaces, const QString &, const QString &, const QString &body,
              const QStringList &buttons, const QVariantMap &metadata, int timeout) {
    actions.append(buttons);
    bodies.append(body);
    replacements.append(replaces);
    timeouts.append(timeout);
    hints.append(metadata);
    const uint id = replaces ? replaces : next++;
    ids.append(id);
    return id;
  }

  void CloseNotification(uint id) {
    closed.append(id);
    emit NotificationClosed(id, 3);
  }

signals:
  void ActionInvoked(uint id, const QString &action);
  void NotificationClosed(uint id, uint reason);
};

class NotificationTest : public QObject {
  Q_OBJECT
private slots:
  void controllerAppliesEventAndContentPolicies() {
    class Pixels : public snip::CaptureBackend {
    public:
      snip::Output output{QGuiApplication::primaryScreen()->name(), {0, 0, 2, 2}, 1};
      QImage supplied;
      bool requiresWayland() const override { return false; }
      void startLive() override { emit ready({{output, {}}}); }
      void start() override {
        QImage image(2, 2, QImage::Format_RGB32);
        image.fill(Qt::red);
        emit ready({{output, supplied.isNull() ? image : supplied}});
      }
      void captureLive(const QVector<snip::Output> &) override { start(); }
      void verifyLayout(const QVector<snip::Output> &) override { emit layoutVerified(); }
      void cancel() override {}
    };
    auto bus = QDBusConnection::sessionBus();
    FakeNotifications server;
    QVERIFY(bus.registerObject("/org/freedesktop/Notifications", &server,
        QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals));
    QVERIFY(bus.registerService("org.freedesktop.Notifications"));
    const auto cleanup = qScopeGuard([&] {
      bus.unregisterService("org.freedesktop.Notifications");
      bus.unregisterObject("/org/freedesktop/Notifications");
    });
    QTemporaryDir directory;
    Pixels pixels;
    snip::Uploader uploader(nullptr, directory.path());
    snip::Controller controller(directory.path(), "png", {}, nullptr, &pixels, nullptr,
                                nullptr, nullptr, nullptr, nullptr, &uploader);
    snip::Config config;
    QString error;
    QVERIFY(config.load(R"({"notifications":{"events":{
      "screenshotSaved":{"buttons":["folder"],"timeout":1300,"urgency":"low",
        "content":{"path":false,"filename":false,"uploader":false,"preview":false}},
      "screenshotCopied":{"enabled":false},
      "uploadFailed":{"enabled":false},
      "uploadSucceeded":{"buttons":[],"content":{"url":false,"uploader":false}},
      "qrSucceeded":{"buttons":[],"content":{"text":true,"url":false}},
      "qrEmpty":{"enabled":false},
      "captureFailed":{"timeout":1400,"content":{"errorDetails":false}}
    }}})", {}, &error));
    controller.configure(config);
    QVERIFY(controller.Execute(R"({"no-ui":true,"target":"monitor","frozen":true})").isEmpty());
    QTRY_COMPARE(server.actions.size(), 1);
    QCOMPARE(server.actions.first(), (QStringList{"folder", "Open Folder"}));
    QCOMPARE(server.timeouts.first(), 1300);
    QCOMPARE(server.hints.first()["urgency"].toUInt(), 0u);
    QVERIFY(!server.hints.first().contains("image-path"));
    QVERIFY(!server.bodies.first().contains(directory.path()));
    QVERIFY(!server.bodies.first().contains(".png"));
    QVERIFY(!server.bodies.first().contains("Catbox"));
    QVERIFY(controller.Execute(R"({"no-ui":true,"target":"monitor","frozen":true,"action":"copy"})").isEmpty());
    QTest::qWait(30);
    QCOMPARE(server.actions.size(), 1);
    emit pixels.failed("Sensitive /private/path and details");
    QTRY_COMPARE(server.actions.size(), 2);
    QCOMPARE(server.bodies.last(), QString("Operation failed."));
    QCOMPARE(server.timeouts.last(), 1400);
    // Missing input never reaches the network; it just initializes the upload's policy snapshot.
    QVERIFY(!controller.Upload(directory.filePath("missing.png"), "catbox").isEmpty());
    QTest::qWait(30);
    QCOMPARE(server.actions.size(), 2);
    emit uploader.completed(QUrl("https://example.com/private"), {}, "catbox", false);
    QTRY_COMPARE(server.actions.size(), 3);
    QVERIFY(server.actions.last().isEmpty());
    QVERIFY(!server.bodies.last().contains("example.com"));
    QVERIFY(!server.bodies.last().contains("Catbox"));
    auto *recognition = static_cast<snip::Recognition *>(controller.recognition());
    QSignalSpy recognized(recognition, &snip::Recognition::finished);
    QVERIFY(controller.Execute(R"({"command":"qr","no-ui":true,"target":"monitor","frozen":true})").isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(recognized.size(), 1, 10000);
    QTest::qWait(30);
    QCOMPARE(server.actions.size(), 3); // No-code event is independently disabled.
    const auto bits = ZXing::MultiFormatWriter(ZXing::BarcodeFormat::QRCode)
        .setMargin(4).encode(L"https://example.com/private-qr", 240, 240);
    pixels.output.logical = {0, 0, qreal(bits.width()), qreal(bits.height())};
    pixels.supplied = QImage(bits.width(), bits.height(), QImage::Format_RGB32);
    for (int y = 0; y < bits.height(); ++y)
      for (int x = 0; x < bits.width(); ++x)
        pixels.supplied.setPixelColor(x, y, bits.get(x, y) ? Qt::black : Qt::white);
    QVERIFY(controller.Execute(R"({"command":"qr","no-ui":true,"target":"monitor","frozen":true})").isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(recognized.size(), 2, 10000);
    QTRY_COMPARE(server.actions.size(), 4);
    QVERIFY(!server.bodies.last().contains("private-qr"));
    QVERIFY(server.actions.last().isEmpty());
    QCOMPARE(QGuiApplication::clipboard()->text(), QString("https://example.com/private-qr"));
    QVERIFY(config.load(R"({"notifications":{"events":{"qrSucceeded":{
      "buttons":[],"content":{"text":true}}}}})", {}, &error));
    controller.configure(config);
    QVERIFY(controller.Execute(R"({"command":"qr","no-ui":true,"target":"monitor","frozen":true})").isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(recognized.size(), 3, 10000);
    QTRY_COMPARE(server.actions.size(), 5);
    QVERIFY(server.bodies.last().contains("private-qr"));
  }
  void policiesFilterActionsAndReplaceWithoutReusingStaleTargets() {
    auto bus = QDBusConnection::sessionBus();
    FakeNotifications server;
    QVERIFY(bus.registerObject("/org/freedesktop/Notifications", &server,
        QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals));
    QVERIFY(bus.registerService("org.freedesktop.Notifications"));
    const auto cleanup = qScopeGuard([&] {
      bus.unregisterService("org.freedesktop.Notifications");
      bus.unregisterObject("/org/freedesktop/Notifications");
    });
    snip::NotificationActions notifications;
    snip::NotificationOptions options;
    options.event = "screenshotSaved";
    options.buttons = {"folder"};
    options.preview = false;
    options.urgency = 2;
    options.replace = true;
    QSignalSpy files(&notifications, &snip::NotificationActions::fileOpenRequested);
    QSignalSpy edits(&notifications, &snip::NotificationActions::editRequested);
    QSignalSpy uploads(&notifications, &snip::NotificationActions::uploadRequested);
    notifications.showSaved("Saved", "one", 750, "/one.png", "editor {}", true, "catbox", options);
    notifications.showSaved("Saved", "two", 750, "/two.png", "editor {}", true, "catbox", options);
    notifications.showSaved("Saved", "three", 750, "/three.png", "editor {}", true, "catbox", options);
    QTRY_COMPARE(server.actions.size(), 3);
    QTest::qWait(30);
    QCOMPARE(server.replacements, (QList<uint>{0, 1, 1}));
    QCOMPARE(server.ids, (QList<uint>{1, 1, 1}));
    QCOMPARE(server.timeouts.last(), 750);
    QCOMPARE(server.hints.last()["urgency"].toUInt(), 2u);
    QVERIFY(!server.hints.last().contains("image-path"));
    QCOMPARE(server.actions.last(), (QStringList{"folder", "Open Folder"}));
    for (const auto &action : {"open", "edit", "upload", "lens"})
      emit server.ActionInvoked(1, action);
    QTest::qWait(30);
    QCOMPARE(files.size(), 0);
    QCOMPARE(edits.size(), 0);
    QCOMPARE(uploads.size(), 0);
    emit server.ActionInvoked(1, "folder");
    QTRY_COMPARE(files.size(), 1);
    QCOMPARE(files[0][0].toString(), "/three.png");
    options.event = "recordingSaved";
    notifications.showSaved("Saved", "video", 750, "/video.mp4", {}, false, {}, options);
    QTRY_COMPARE(server.actions.size(), 4);
    QCOMPARE(server.replacements.last(), 0u);
    options.enabled = false;
    notifications.showSaved("Disabled", {}, 1, "/disabled.png", {}, true, {}, options);
    QTest::qWait(30);
    QCOMPARE(server.actions.size(), 4);
    options.enabled = true;
    options.event = "uploadProgress";
    options.buttons.clear();
    options.timeout = 1200;
    QSignalSpy cancelled(&notifications, &snip::NotificationActions::cancelRequested);
    notifications.showProgress("Uploading", "No cancel", 50, options);
    QTRY_COMPARE(server.actions.size(), 5);
    QTest::qWait(30);
    QVERIFY(server.actions.last().isEmpty());
    QCOMPARE(server.timeouts.last(), 1200);
    emit server.ActionInvoked(server.ids.last(), "cancel");
    QTest::qWait(30);
    QCOMPARE(cancelled.size(), 0);
    notifications.closeProgress(50);
    QTRY_VERIFY(server.closed.contains(server.ids.last()));
    notifications.invalidate();
    options.event = "screenshotSaved";
    options.buttons = {"open"};
    notifications.showSaved("New epoch", {}, 1, "/new.png", {}, true, {}, options);
    QTRY_COMPARE(server.actions.size(), 6);
    QCOMPARE(server.replacements.last(), 0u);
  }

  void actionsKeepOriginalUrlsAndRequireExplicitClick() {
    auto bus = QDBusConnection::sessionBus();
    QVERIFY(bus.isConnected());
    FakeNotifications server;
    QVERIFY(
        bus.registerObject("/org/freedesktop/Notifications", &server,
                           QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals));
    QVERIFY(bus.registerService("org.freedesktop.Notifications"));
    const auto cleanup = qScopeGuard([&] {
      bus.unregisterService("org.freedesktop.Notifications");
      bus.unregisterObject("/org/freedesktop/Notifications");
    });
    snip::NotificationActions notifications;
    QSignalSpy opened(&notifications, &snip::NotificationActions::openRequested);
    const QUrl first("https://example.com/first"), second("https://example.com/second");
    notifications.show("QR", "Copied <link>", 5000, first);
    notifications.show("QR", "Copied another link", 5000, second);
    QTRY_COMPARE(server.actions.size(), 2);
    QTest::qWait(30); // Process Notify replies before simulating user actions.
    QCOMPARE(server.actions[0], (QStringList{"open", "Open"}));
    QCOMPARE(server.bodies[0], "Copied &lt;link&gt;");
    QCOMPARE(opened.size(), 0);
    emit server.ActionInvoked(999, "open");
    emit server.ActionInvoked(1, "unknown");
    QTest::qWait(30);
    QCOMPARE(opened.size(), 0);
    emit server.ActionInvoked(1, "open");
    QTRY_COMPARE(opened.size(), 1);
    QCOMPARE(opened[0][0].toUrl(), first);
    emit server.ActionInvoked(1, "open"); // Consumed; do not launch twice.
    emit server.NotificationClosed(2, 1);
    emit server.ActionInvoked(2, "open");
    QTest::qWait(30);
    QCOMPARE(opened.size(), 1);
    notifications.show("OCR", "Text copied", 5000);
    notifications.show("QR", "Non-web payload", 5000, QUrl("file:///etc/passwd"));
    notifications.show("QR", "Credentials", 5000, QUrl("https://user:password@example.com/"));
    notifications.show("QR", "Link", 5000, second);
    QTRY_COMPARE(server.actions.size(), 6);
    QTest::qWait(30);
    QVERIFY(server.actions[2].isEmpty());
    QVERIFY(server.actions[3].isEmpty());
    QVERIFY(server.actions[4].isEmpty());
    notifications.invalidate(); // Session lock invalidates old actions, including after unlock.
    emit server.ActionInvoked(6, "open");
    QTest::qWait(30);
    QCOMPARE(opened.size(), 1);
    notifications.show("QR", "New link", 5000, first);
    QTRY_COMPARE(server.actions.size(), 7);
    QTest::qWait(30);
    emit server.ActionInvoked(7, "open");
    QTRY_COMPARE(opened.size(), 2);
    QCOMPARE(opened[1][0].toUrl(), first);
    notifications.show("QR", "Pending link", 5000, second);
    notifications.invalidate(); // Lock before the asynchronous Notify reply arrives.
    QTRY_COMPARE(server.actions.size(), 8);
    QTest::qWait(30);
    emit server.ActionInvoked(8, "open");
    QTest::qWait(30);
    QCOMPARE(opened.size(), 2);
    QSignalSpy edits(&notifications, &snip::NotificationActions::editRequested);
    notifications.showSaved("Screenshot", "Saved", 5000, "/first.png", "satty --filename -", true);
    notifications.showSaved("Recording", "Saved", 5000, "/second.mp4", "losslesscut {}", false);
    QTRY_COMPARE(server.actions.size(), 10);
    QTest::qWait(30);
    QCOMPARE(server.actions[8],
             (QStringList{"open", "Open", "folder", "Open Folder", "edit", "Edit"}));
    QCOMPARE(edits.size(), 0);
    emit server.ActionInvoked(9, "edit");
    QTRY_COMPARE(edits.size(), 1);
    QCOMPARE(edits[0][0].toString(), "/first.png");
    QCOMPARE(edits[0][1].toString(), "satty --filename -");
    emit server.NotificationClosed(10, 1);
    emit server.ActionInvoked(10, "edit");
    QTest::qWait(30);
    QCOMPARE(edits.size(), 1);
    notifications.show("QR", "Old server link", 5000, first);
    QTRY_COMPARE(server.actions.size(), 11);
    QTest::qWait(30);
    QVERIFY(bus.unregisterService("org.freedesktop.Notifications"));
    QTest::qWait(30);
    QVERIFY(bus.registerService("org.freedesktop.Notifications"));
    QTest::qWait(30);
    emit server.ActionInvoked(11, "open"); // Never reuse actions from a previous server owner.
    QTest::qWait(30);
    QCOMPARE(opened.size(), 2);
    QSignalSpy files(&notifications, &snip::NotificationActions::fileOpenRequested);
    notifications.showSaved("Screenshot", "Saved", 5000, "/no-editor.png", {}, true);
    QTRY_COMPARE(server.actions.size(), 12);
    QTest::qWait(30);
    QCOMPARE(server.actions[11], (QStringList{"open", "Open", "folder", "Open Folder"}));
    emit server.ActionInvoked(12, "edit"); // Omitted actions cannot be forged.
    QTest::qWait(30);
    QCOMPARE(edits.size(), 1);
    emit server.ActionInvoked(12, "open");
    QTRY_COMPARE(files.size(), 1);
    QCOMPARE(files[0][0].toString(), "/no-editor.png");
    QVERIFY(!files[0][1].toBool());
    notifications.showSaved("Recording", "Saved", 5000, "/video.mp4", {}, false);
    QTRY_COMPARE(server.actions.size(), 13);
    QTest::qWait(30);
    emit server.ActionInvoked(13, "folder");
    QTRY_COMPARE(files.size(), 2);
    QCOMPARE(files[1][0].toString(), "/video.mp4");
    QVERIFY(files[1][1].toBool());
    notifications.showSaved("Screenshot", "Saved", 5000, "/locked.png", "editor {}", true);
    notifications.invalidate();
    QTRY_COMPARE(server.actions.size(), 14);
    QTest::qWait(30);
    emit server.ActionInvoked(14, "edit");
    QTest::qWait(30);
    QCOMPARE(edits.size(), 1);
    QSignalSpy transfers(&notifications, &snip::NotificationActions::uploadRequested);
    notifications.showSaved("Screenshot", "Saved", 5000, "/transfer.png", {}, true, "catbox");
    QTRY_COMPARE(server.actions.size(), 15);
    QTest::qWait(30);
    QVERIFY(server.actions[14].contains("upload"));
    QVERIFY(!server.actions[14].contains("lens"));
    QCOMPARE(transfers.size(), 0); // No confirmation or implicit upload on notification creation.
    emit server.ActionInvoked(15, "upload");
    QTRY_COMPARE(transfers.size(), 1);
    QCOMPARE(transfers[0][0].toString(), "/transfer.png");
    QCOMPARE(transfers[0][1].toString(), "catbox");
    QVERIFY(!transfers[0][2].toBool());
    QSignalSpy cancellations(&notifications, &snip::NotificationActions::cancelRequested);
    notifications.showProgress("Uploading", "Fixture", 77);
    notifications.closeProgress(77); // May finish before Notify replies.
    QTRY_COMPARE(server.actions.size(), 16);
    QTRY_VERIFY(server.closed.contains(16));
    emit server.ActionInvoked(16, "cancel");
    QTest::qWait(30);
    QCOMPARE(cancellations.size(), 0);
    notifications.showProgress("Uploading", "Fixture", 78);
    QTRY_COMPARE(server.actions.size(), 17);
    QTest::qWait(30);
    emit server.ActionInvoked(17, "cancel");
    QTRY_COMPARE(cancellations.size(), 1);
    QCOMPARE(cancellations[0][0].toULongLong(), quint64(78));
    notifications.show("Upload complete", "Link copied", 5000, first);
    notifications.show("Google Lens", "Image uploaded", 5000, second);
    QTRY_COMPARE(server.actions.size(), 19);
    QCOMPARE(server.actions[17], (QStringList{"open", "Open"}));
    QCOMPARE(server.actions[18], (QStringList{"open", "Open"}));
  }
};
QTEST_MAIN(NotificationTest)
#include "notification_test.moc"
