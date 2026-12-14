#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QProcess>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QProcessEnvironment>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

class InstanceTest : public QObject {
    Q_OBJECT
private slots:
    void reportsDefaultToReadableOutputAndKeepJsonBehindAFlag()
    {
        const auto binary = qEnvironmentVariable("SNIPLINE_BINARY");
        QTemporaryDir fixtures;
        for (const auto &program : {"grim", "gst-inspect-1.0"}) {
            QFile executable(fixtures.filePath(program));
            QVERIFY(executable.open(QIODevice::WriteOnly));
            executable.write(QByteArray(program) == "grim"
                ? "#!/bin/sh\nprintf '%s\\n' '-T <identifier>'\n" : "#!/bin/sh\nexit 0\n");
            executable.close();
            QVERIFY(executable.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        }
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("QT_QPA_PLATFORM", "nonexistent-snipline-test-platform");
        environment.insert("WAYLAND_DISPLAY", "snipline-test-unavailable");
        environment.insert("PATH", fixtures.path());
        environment.insert("NO_COLOR", "1");
        environment.insert("XDG_CURRENT_DESKTOP", "snipline-test");
        auto run = [&](const QStringList &arguments, QByteArray &output, int expected = 0, QByteArray *error = nullptr) {
            QProcess process;
            process.setProcessEnvironment(environment);
            process.start(binary, arguments);
            if (!process.waitForFinished(10000)) return false;
            output = process.readAllStandardOutput();
            if (error) *error = process.readAllStandardError();
            return process.exitStatus() == QProcess::NormalExit && process.exitCode() == expected;
        };
        QByteArray output;
        QVERIFY(run({"recent"}, output));
        QVERIFY(output.contains("No recent captures"));
        QVERIFY(!output.contains('\033'));
        QVERIFY(run({"recent", "-j"}, output));
        QCOMPARE(output.trimmed(), QByteArray("[]"));
        QVERIFY(run({"recent", "--json"}, output));
        QCOMPARE(output.trimmed(), QByteArray("[]"));
        QVERIFY(run({"record", "status"}, output));
        QVERIFY(output.contains("Recording status"));
        QVERIFY(output.contains("Idle"));
        QVERIFY(!output.contains('\033'));
        for (const auto &flag : {"-j", "--json"}) {
            QVERIFY(run({"record", "status", flag}, output));
            const auto status = QJsonDocument::fromJson(output);
            QVERIFY(status.isObject());
            QCOMPARE(status.object()["state"].toString(), QString("Idle"));
            QVERIFY(!status.object()["recording"].toBool());
            QVERIFY(!output.contains('\033'));
        }
        QVERIFY(run({"doctor"}, output));
        QVERIFY(output.contains("Snipline doctor"));
        QVERIFY(output.contains("Dependencies"));
        QVERIFY(output.contains("GStreamer elements"));
        QVERIFY(output.contains("No pixels or streams were requested"));
        QVERIFY(!output.contains('\033'));
        for (const auto &flag : {"-j", "--json"}) {
            QVERIFY(run({"doctor", flag}, output));
            const auto doctor = QJsonDocument::fromJson(output);
            QVERIFY(doctor.isObject());
            QVERIFY(doctor.object()["dependencies"].toObject()["grim"].toBool());
            QVERIFY(doctor.object().contains("implemented"));
            QVERIFY(!output.contains('\033'));
        }
        QVERIFY(run({"capture", "-j"}, output, 1));
        QVERIFY(run({"record", "stop", "--json"}, output, 1));
        QByteArray error;
        for (const auto &command : {"upload", "qr", "ocr", "lens"}) {
            QVERIFY(run({command, "--recent", "1"}, output, 1, &error));
            QVERIFY(error.contains("No running Snipline instance"));
            QVERIFY(!error.contains("platform plugin"));
        }
        for (const auto &arguments : QList<QStringList>{
            {"upload", "--recent", "0"}, {"qr", "--recent", "-1"},
            {"ocr", "--recent", "33"}, {"lens", "--recent", "abc"},
            {"qr", "--recent", "1", "--recent", "2"},
            {"qr", "--recent", "1", "--file", "image.png"},
            {"qr", "window", "--recent", "1"}, {"qr", "--recent", "1", "--live"},
            {"ocr", "--recent", "1", "--region", "0,0,20,20"},
            {"lens", "--recent", "1", "--frozen"}, {"capture", "--recent", "1"}}) {
            QVERIFY(run(arguments, output, 1, &error));
            QVERIFY(!error.contains("No running Snipline instance")); // Validate before contacting a daemon.
        }
    }
    void helpUsesSubcommandsWithoutAGraphicalSession()
    {
        const auto binary = qEnvironmentVariable("SNIPLINE_BINARY");
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("QT_QPA_PLATFORM", "nonexistent-snipline-test-platform");
        const QList<QStringList> commands{
            {"--help"}, {"help", "record"}, {"record", "--help"},
            {"record", "pause", "--help"}, {"record", "resume", "--help"},
            {"record", "stop", "--help"}, {"capture", "--help"},
            {"help", "capture", "window"}, {"qr", "--help"}, {"ocr", "--help"},
            {"help", "ocr", "region"}, {"capture", "region", "--help"},
            {"capture", "monitor", "--help"}, {"qr", "window", "--help"},
            {"qr", "monitor", "--help"}, {"ocr", "window", "--help"},
            {"record", "region", "--help"}, {"record", "monitor", "--help"},
            {"record", "window", "--help"}, {"record", "discard", "--help"},
            {"record", "status", "--help"}, {"daemon", "--help"},
            {"cancel", "--help"}, {"quit", "--help"}, {"doctor", "--help"},
            {"upload", "--help"}, {"lens", "--help"}, {"lens", "window", "--help"},
            {"recent", "--help"}, {"forget", "--help"}, {"--help-all"}};
        for (const auto &arguments : commands) {
            QProcess process;
            process.setProcessEnvironment(environment);
            process.start(binary, arguments + QStringList{"--config", "/nonexistent/snipline-config.json"});
            QVERIFY(process.waitForFinished(5000));
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 0);
            const auto output = process.readAllStandardOutput();
            QVERIFY(output.contains("Usage: snipline"));
            QVERIFY(!output.contains("Arguments:"));
            QVERIFY(!output.contains("snipline [command]"));
            if (arguments == QStringList{"--help"}) {
                QVERIFY(output.contains("Commands:"));
                QVERIFY(output.contains("Toggle recording"));
            }
            if (arguments == QStringList{"help", "record"}) QVERIFY(output.contains("Subcommands:"));
             if (arguments.contains("pause") || arguments.contains("resume"))
                 QVERIFY(output.contains("same toggle"));
              if (arguments == QStringList{"qr", "--help"} || arguments == QStringList{"ocr", "--help"}) {
                 QVERIFY(output.contains("[target]"));
                  QVERIFY(output.contains("--file"));
                  QVERIFY(output.contains("--recent"));
                 QVERIFY(output.contains("--live"));
                 QVERIFY(output.contains("--frozen"));
                 QVERIFY(!output.contains("default frozen"));
                 QVERIFY(!output.contains("--video-format"));
             }
              if (arguments == QStringList{"help", "ocr", "region"}) {
                 QVERIFY(output.contains("Positional arguments:"));
                 QVERIFY(!output.contains("  --file <path>"));
                 QVERIFY(output.contains("--live"));
              }
              if (arguments == QStringList{"capture", "--help"}) {
                  QVERIFY(output.contains("-n, --no-ui"));
                  QVERIFY(output.contains("-o, --output"));
                  QVERIFY(output.contains("-f, --frozen"));
                  QVERIFY(output.contains("-l, --live"));
                  QVERIFY(output.contains("-c, --cursor"));
                  QVERIFY(output.contains("  --region"));
                  QVERIFY(output.contains("  --window"));
                  QVERIFY(output.contains("  --monitor"));
              }
             QVERIFY(!output.contains("config.target"));
             QVERIFY(!output.contains("config.live"));
             QVERIFY(!output.contains("ocr.languages"));
             QVERIFY(!output.contains("config default"));
             QVERIFY(!output.contains("30 FPS"));
             QVERIFY(!output.contains("countdown 3"));
             QVERIFY(!output.contains("Startup settings:"));
        }
        for (const auto &arguments : QList<QStringList>{
                 {"help", "unknown"}, {"pause"}, {"record", "unknown"},
                 {"record", "stop", "extra"}}) {
            QProcess process;
            process.setProcessEnvironment(environment);
            process.start(binary, arguments);
            QVERIFY(process.waitForFinished(5000));
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), 1);
        }
    }
    void forwardsCommandsWithoutCapturing()
    {
        const auto binary = qEnvironmentVariable("SNIPLINE_BINARY");
        QVERIFY(!binary.isEmpty());
        QTemporaryDir configDirectory;
        QVERIFY(configDirectory.isValid());
        qputenv("XDG_CONFIG_HOME", configDirectory.path().toUtf8());
        QFile config(configDirectory.filePath("custom.json"));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write(R"({"screenshots":{"format":"webp","live":true},"clipboard":false})");
        config.close();
        QProcess resident;
        resident.start(binary, {"daemon", "--config", config.fileName()});
        QVERIFY(resident.waitForStarted());
        auto bus = QDBusConnection::sessionBus();
        QVERIFY(bus.isConnected());
        QTRY_VERIFY(bus.interface()->isServiceRegistered("io.github.snipline.Application").value());
        // A relay must use the resident's configuration, not reopen the client's
        // default config or initialize any graphical platform.
        QVERIFY(QDir(configDirectory.path()).mkdir("snipline"));
        QFile clientConfig(configDirectory.filePath("snipline/config.json"));
        QVERIFY(clientConfig.open(QIODevice::WriteOnly));
        clientConfig.write("deliberately invalid client configuration");
        clientConfig.close();
        auto run = [&binary](QStringList arguments, QString *error = nullptr, QByteArray *output = nullptr) {
            QProcess client;
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert("QT_QPA_PLATFORM", "nonexistent-snipline-relay-platform");
            environment.insert("SNIPLINE_TRACE_STARTUP", "1");
            client.setProcessEnvironment(environment);
            client.start(binary, arguments);
            if (!client.waitForFinished(5000)) return -1;
            if (error) *error = QString::fromUtf8(client.readAllStandardError());
            if (output) *output = client.readAllStandardOutput();
            return client.exitCode();
        };
        QCOMPARE(run({"daemon"}), 0);
        QString trace;
        QCOMPARE(run({"daemon"}, &trace), 0);
        QCOMPARE(trace.contains("Snipline client:"),
                 qEnvironmentVariable("SNIPLINE_EXPECT_TIMING_LOGS") == "1");
        QCOMPARE(run({"daemon", "--config", config.fileName()}), 1);
        QCOMPARE(run({"daemon", "--config", configDirectory.filePath("missing.json")}), 1);
        QCOMPARE(run({"cancel"}), 0);
        QCOMPARE(run({"record", "status"}), 0);
        QCOMPARE(run({"recent"}), 0);
        QByteArray report;
        QCOMPARE(run({"recent"}, nullptr, &report), 0);
        QVERIFY(report.contains("Recent captures"));
        QCOMPARE(run({"recent", "-j"}, nullptr, &report), 0);
        QVERIFY(QJsonDocument::fromJson(report).isArray());
        QCOMPARE(run({"record", "status"}, nullptr, &report), 0);
        QVERIFY(report.contains("Recording status"));
        QCOMPARE(run({"record", "status", "--json"}, nullptr, &report), 0);
        QVERIFY(QJsonDocument::fromJson(report).isObject());
        QString recentError;
        for (const auto &command : {"upload", "qr", "ocr", "lens"}) {
            QCOMPARE(run({command, "--recent", "1"}, &recentError), 1);
            QVERIFY(recentError.contains("0 available"));
            QVERIFY(!recentError.contains("invalid client configuration"));
            QVERIFY(!recentError.contains("platform plugin"));
        }
        QCOMPARE(run({"forget"}), 0);
        QCOMPARE(run({"daemon", "--tray"}), 1); // Cannot change an existing instance's mode.
        QString error;
        QCOMPARE(run({"record", "pause"}, &error), 1);
        QVERIFY(error.contains("No active recording to pause/resume."));
        QCOMPARE(run({"record", "resume"}, &error), 1);
        QVERIFY(error.contains("No active recording to pause/resume."));
        QCOMPARE(run({"record", "stop"}), 1);
        QCOMPARE(run({"record", "discard"}), 0);
        QCOMPARE(run({"pause"}), 1); // Controls are no longer top-level commands.
        QCOMPARE(run({"record", "stop", "extra"}), 1);
        QCOMPARE(run({"record", "status", "--microphone"}), 1);
        QCOMPARE(run({"record", "window"}), 1); // Offscreen must reject real recording.
        QCOMPARE(run({"capture", "window"}), 1);
        // Offscreen platform must reject real capture even when forwarded.
        QCOMPARE(run({"capture", "region"}), 1);
        QCOMPARE(run({"capture", "region", "--live"}), 1);
        QCOMPARE(run({"capture", "window", "--live"}), 1);
        QCOMPARE(run({"capture", "-n", "-c", "-l", "--region", "0,0,100,80"}, &error), 1);
        QVERIFY(error.contains("Capture requires the Qt Wayland platform"));
        QCOMPARE(run({"capture", "-n", "-c", "-f", "--monitor", "DP-1"}, &error), 1);
        QVERIFY(error.contains("Capture requires the Qt Wayland platform"));
        QCOMPARE(run({"capture", "-n", "-l", "-f"}, &error), 1);
        QVERIFY(error.contains("mutually exclusive"));
        QCOMPARE(run({"capture", "--region", "bad", "-n"}, &error), 1);
        QVERIFY(error.contains("Region must be"));
        QCOMPARE(run({"capture", "window", "--region", "0,0,10,10"}, &error), 1);
        QVERIFY(error.contains("conflicts"));
        QCOMPARE(run({"qr", "-c"}, &error), 1);
        QVERIFY(error.contains("Unknown option"));
        QCOMPARE(run({"record", "-f"}, &error), 1);
        QVERIFY(error.contains("Unknown option"));
        QCOMPARE(run({"capture", "-n", "-o", configDirectory.filePath("new.png")}, &error), 1);
        QVERIFY(error.contains("Capture requires the Qt Wayland platform"));
        QCOMPARE(run({"qr", "region"}), 1);
        QCOMPARE(run({"qr", "region", "--live"}, &error), 1);
        QVERIFY(error.contains("Wayland")); // Forwarded timing request, not rejected by parser.
        QCOMPARE(run({"ocr", "monitor", "--frozen"}, &error), 1);
        QVERIFY(error.contains("Wayland"));
        QCOMPARE(run({"qr", "--live", "--frozen"}), 1);
        QCOMPARE(run({"ocr", "--file", "image.png", "--live"}), 1);
        QCOMPARE(run({"qr", "--file", "image.png", "--frozen"}), 1);
        QCOMPARE(run({"qr", "--file", configDirectory.filePath("missing.png")}), 0);
        QCOMPARE(run({"cancel"}), 0);
        QCOMPARE(run({"ocr", "--file", configDirectory.filePath("missing.png")}), 0);
        QCOMPARE(run({"cancel"}), 0);
        QCOMPARE(run({"capture", "--file", "image.png"}), 1);
        QCOMPARE(run({"qr", "region", "--file", "image.png"}), 1);
        QCOMPARE(run({"upload"}), 1);
        QCOMPARE(run({"upload", "--file", configDirectory.filePath("missing.png")}), 1);
        QCOMPARE(run({"upload", "--file", "missing.png", "--service", "missing-host"}, &error), 1);
        QVERIFY(error.contains("fallback") || error.contains("grabit"));
        QCOMPARE(run({"lens", "--file", configDirectory.filePath("missing.png")}), 1);
        QCOMPARE(run({"lens", "--file", "image.png", "--live"}), 1);
        QCOMPARE(run({"lens", "region"}), 1); // Offscreen rejects capture; never uploads.
        QCOMPARE(run({"daemon", "--format", "jpeg"}), 1);
        QCOMPARE(run({"quit"}), 0);
        QVERIFY(resident.waitForFinished(5000));
        QCOMPARE(resident.exitCode(), 0);
        QVERIFY(!bus.interface()->isServiceRegistered("io.github.snipline.Application").value());
        QVERIFY(clientConfig.remove());
        resident.start(binary, {"daemon", "--tray"});
        QVERIFY(resident.waitForStarted());
        QTRY_VERIFY(bus.interface()->isServiceRegistered("io.github.snipline.Application").value());
        resident.terminate(); // SIGTERM is handled on Qt's loop, not abrupt termination.
        QVERIFY(resident.waitForFinished(5000));
        QCOMPARE(resident.exitStatus(), QProcess::NormalExit);
        QCOMPARE(resident.exitCode(), 0);
    }
};

QTEST_GUILESS_MAIN(InstanceTest)
#include "instance_test.moc"
