#include "controller.h"
#include "core/commandoutput.h"
#include "desktop.h"
#include "doctor.h"
#include "startuptiming.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QScopeGuard>
#include <cstring>

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickStyle>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>

namespace {
constexpr auto service = "io.github.snipline.Application";
constexpr auto objectPath = "/io/github/snipline/Application";

bool isRecognitionCommand(const QString &command) {
  return command == "qr" || command == "ocr";
}

bool supportsScreenshotTiming(const QString &command) {
  return command == "capture" || isRecognitionCommand(command) || command == "lens";
}

bool isTopLevelControlCommand(const QString &command) {
  return command == "cancel" || command == "quit" || command == "recent" || command == "forget";
}

// D-Bus uses -1 to preserve the configured default, 0 for off and 1 for on.
int booleanOverride(const QCommandLineParser &parser, const QString &enableOption,
                    const QString &disableOption) {
  if (parser.isSet(enableOption)) {
    return 1;
  }
  if (parser.isSet(disableOption)) {
    return 0;
  }
  return -1;
}

volatile std::sig_atomic_t terminationPipe = -1;

void terminationSignal(int) {
  const int savedErrno = errno;
  if (terminationPipe >= 0) {
    const char value = 1;
    const auto ignored = ::write(int(terminationPipe), &value, 1);
    (void)ignored;
  }
  errno = savedErrno;
}

// Async-signal-safe self-pipe; all actual cleanup runs on Qt's event loop.
class TerminationSignals {
public:
  explicit TerminationSignals(snip::Controller &controller) {
    if (::pipe2(m_fds, O_NONBLOCK | O_CLOEXEC) != 0) {
      return;
    }
    terminationPipe = m_fds[1];
    struct sigaction action{};
    action.sa_handler = terminationSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    sigaction(SIGINT, &action, &m_oldInt);
    sigaction(SIGTERM, &action, &m_oldTerm);
    m_notifier = std::make_unique<QSocketNotifier>(m_fds[0], QSocketNotifier::Read);
    QObject::connect(
        m_notifier.get(), &QSocketNotifier::activated, &controller, [&controller, this] {
          char buffer[32];
          while (::read(m_fds[0], buffer, sizeof(buffer)) > 0) {
          }
          controller.Quit(); // Finalize a running video, discard an unstarted selection.
        });
  }

  ~TerminationSignals() {
    if (m_fds[0] < 0) {
      return;
    }
    sigaction(SIGINT, &m_oldInt, nullptr);
    sigaction(SIGTERM, &m_oldTerm, nullptr);
    terminationPipe = -1;
    m_notifier.reset();
    ::close(m_fds[0]);
    ::close(m_fds[1]);
  }

private:
  int m_fds[2]{-1, -1};
  struct sigaction m_oldInt{}, m_oldTerm{};
  std::unique_ptr<QSocketNotifier> m_notifier;
};

void configure(QCommandLineParser &parser, const QString &scope = {},
               bool targetSpecified = false) {
  parser.setApplicationDescription("Snipline — Wayland screenshots and recording");
  parser.addHelpOption();
  parser.addVersionOption();
  if (scope.isEmpty() || scope == "doctor" || scope == "recent" || scope == "status") {
    parser.addOption(
        {QStringList{"j", "json"},
         "Use JSON for doctor, recent or record status instead of a readable report."});
  }
  if (scope == "control" || scope == "doctor" || scope == "recent" || scope == "status") {
    return;
  }
  parser.addOption({"tray", "Show the optional system tray icon for this resident instance."});
  const bool acceptsImageFile =
      (isRecognitionCommand(scope) || scope == "lens") && !targetSpecified;
  if (scope.isEmpty() || scope == "upload" || acceptsImageFile) {
    parser.addOption({"file", "Use an existing file (upload) or image (qr/ocr/lens).", "path"});
    parser.addOption({"recent", "Use the Nth recent file from the resident (1 is newest).", "N"});
  }
  if (scope.isEmpty() || scope == "upload" || scope == "capture" || scope == "record") {
    parser.addOption({"service",
                      "Upload destination: catbox, litterbox-1h/12h/24h/72h, pomf or sxcu:Name.",
                      "destination"});
  }
  if (scope.isEmpty() || supportsScreenshotTiming(scope)) {
    parser.addOption({QStringList{"l", "live"}, "Select over the live desktop; acquire pixels only "
                                                "after confirmation."});
    parser.addOption({QStringList{"f", "frozen"}, "Select over a frozen frame."});
  }
  const bool actionScope = scope.isEmpty() || scope == "capture" || scope == "record" ||
                           isRecognitionCommand(scope) || scope == "lens";
  if (actionScope) {
    parser.addOption({QStringList{"n", "no-ui"},
                      "Execute immediately; show only a minimal target picker if needed."});
    parser.addOption({"region",
                      "Global logical rectangle: 'x,y,width,height' or 'x,y widthxheight'.",
                      "geometry"});
    parser.addOption({"window",
                      "Exact window ID, capture identifier, Hyprland address, or unique app ID.",
                      "id"});
    parser.addOption({"monitor", "Select the compositor output by name.", "name"});
    parser.addOption({"filename-template", "Filename template for saved captures.", "template"});
    parser.addOption({"notifications", "Enable completion notifications for this request."});
    parser.addOption({"no-notifications", "Disable notifications for this request."});
  }
  if (scope.isEmpty() || scope == "capture" || scope == "record") {
    parser.addOption({QStringList{"c", "cursor"}, "Include the compositor cursor."});
    parser.addOption({QStringList{"o", "output"},
                      "Save to this exact file; never overwrite an existing file.", "path"});
    parser.addOption(
        {"action",
         "Result action: capture, save, copy (screenshots), open, folder, edit or upload.",
         "action"});
    parser.addOption({"editor", "Editor command; no implicit shell.", "command"});
    parser.addOption({"clipboard", "Copy saved screenshots to the clipboard."});
    parser.addOption({"no-clipboard", "Do not copy saved screenshots."});
  }
  if (scope.isEmpty() || scope == "ocr") {
    parser.addOption({"ocr-languages", "Comma-separated installed OCR languages.", "languages"});
  }
  if (scope.isEmpty() || scope == "lens") {
    parser.addOption({"lens-service", "Upload destination for Lens.", "destination"});
  }
  parser.addOption({"config", "Load a JSON configuration file.", "path"});
  parser.addOption({"directory", "Set the screenshot and recording output directories.", "path"});
  if (scope.isEmpty() || scope == "capture" || scope == "daemon") {
    parser.addOption({"format", "Screenshot format: png, jpeg or webp.", "format"});
  }
  parser.addOption({"theme", "Load a JSON theme file.", "path"});
  if (scope.isEmpty() || scope == "record") {
    parser.addOption({"video-format", "Recording format: mp4, webm or gif.", "format"});
    parser.addOption({"codec", "Video codec: auto, h264, h265, vp8, vp9 or av1.", "codec"});
    parser.addOption({"encoder", "Encoder: software, auto, vaapi, nvenc or qsv.", "backend"});
    parser.addOption({"system-audio", "Enable system audio."});
    parser.addOption({"microphone", "Enable microphone."});
    parser.addOption({"no-system-audio", "Disable system audio."});
    parser.addOption({"no-microphone", "Disable microphone."});
    parser.addOption({"fps", "Recording frame rate (1–120).", "fps"});
    parser.addOption({"countdown", "Recording countdown (0–30 seconds).", "seconds"});
    parser.addOption({"max-duration", "Maximum recording duration (1–86400 seconds).", "seconds"});
    parser.addOption({"system-audio-device", "PulseAudio system monitor source.", "source"});
    parser.addOption({"microphone-device", "PulseAudio microphone source.", "source"});
    parser.addOption(
        {"audio-source", "Select an exact audio source ID (repeatable, at most 16).", "id"});
  }
}

bool showCommandHelp(QStringList path) {
  if (path.value(0) == "help") {
    path.removeFirst();
  }
  const auto root = path.value(0);
  const auto child = path.value(1);
  const QStringList targets{"region", "monitor", "window"};
  const QStringList controls{"pause", "resume", "stop", "discard", "status"};
  const QStringList roots{"capture", "record", "qr",   "ocr",    "lens",   "upload",
                          "daemon",  "cancel", "quit", "doctor", "recent", "forget"};
  if (path.size() > 2 || (!root.isEmpty() && !roots.contains(root)) ||
      (!child.isEmpty() && (root != "capture" && root != "record" && root != "qr" &&
                            root != "ocr" && root != "lens")) ||
      (!child.isEmpty() && !targets.contains(child) &&
       !(root == "record" && controls.contains(child)))) {
    return false;
  }
  QTextStream out(stdout);
  const bool recognition = isRecognitionCommand(root);
  const bool lens = root == "lens";
  const bool recordingControl = root == "record" && controls.contains(child);
  const bool selecting =
      root == "capture" || recognition || lens || (root == "record" && !recordingControl);
  if (root.isEmpty()) {
    out << "Usage: snipline <command> [options]\n"
           "       snipline [capture-options]  (defaults to capture)\n"
           "       snipline help <command> [target-or-control]\n\n"
           "Commands:\n"
           "  capture [target]        Select and confirm a screenshot\n"
           "  record [target]         Select and confirm a recording\n"
           "  record <control>        Control an active recording\n"
           "  qr [target]             Scan QR/barcodes and copy the first link/payload\n"
           "  ocr [target]            Recognize text and copy it\n"
           "  qr|ocr --file <path>    Recognize a saved capture or existing image\n"
           "  upload --file <path>    Upload an existing file and copy its URL\n"
           "  upload|qr|ocr|lens --recent <N>  Act on the Nth recent file (1 is newest)\n"
           "  lens [target]           Upload an image and search with Google Lens\n"
           "  lens --file <path>      Search with an existing local image\n"
           "  daemon                  Start the resident instance without a selector\n"
           "  recent                  Show recent captures (-j for JSON)\n"
           "  forget                  Forget recent metadata without deleting files\n"
           "  cancel                  Cancel selection/recognition/upload or discard recording\n"
           "  quit                    Finalize recording and quit the resident instance\n"
           "  doctor                  Show capability diagnostics (-j for JSON); no capture\n"
           "  help [command] [child]  Show help without a graphical session\n\n"
           "Targets: region, monitor, window. --no-ui executes without a toolbar/confirmation.\n"
           "Recording controls: pause, resume, stop, discard, status.\n"
           "  pause/resume: Toggle recording between running and paused (same toggle).\n\n"
           "Options below are an overview, not valid with every command. Use\n"
           "'snipline <command> --help' for applicable options.\n\n";
  } else if (selecting) {
    out << "Usage: snipline " << root << (child.isEmpty() ? " [target]" : " " + child)
        << " [options]\n";
    if ((recognition || lens) && child.isEmpty()) {
      out << "       snipline " << root << " --file <path> [options]\n";
      out << "       snipline " << root << " --recent <N> [options]\n";
    }
    out << "\nPositional arguments:\n";
    if (child.isEmpty()) {
      out << "  target                  region | monitor | window (optional)\n"
             "    region                Drag/select a rectangle\n"
             "    monitor               Select one output\n"
             "    window                Select an isolated application window\n\n";
    } else {
      out << "  None after '" << child << "'. This command "
          << (child == "region"    ? "selects a rectangle."
              : child == "monitor" ? "selects one output."
                                   : "selects an isolated application window.")
          << "\n\n";
    }
    if (root == "record" && child.isEmpty()) {
      out << "Subcommands:\n"
             "  Use instead of a target; '<control> --help' shows details.\n"
             "  pause, resume           Toggle running/paused state (both the same toggle)\n"
             "  stop                    Finalize and save\n"
             "  discard                 Discard without saving\n"
             "  status                  Show recording state/elapsed time (-j for JSON)\n\n";
    }
    out << "Behavior:\n  ";
    if (root == "record") {
      out << "Recording selection is always live.\n"
             "  Record must fit one output. Reinvoking record shows active controls.\n";
      out << "  Audio on/off switches conflict for the same source. Codec/container combinations:\n"
             "    MP4: H.264/H.265/AV1; WebM: VP8/VP9/AV1; GIF: auto/VP8, no audio.\n"
             "  GIF uses software; hardware is optional and preflighted before recording.\n";
    } else {
      out << "--live and --frozen select timing for this request and conflict.\n";
      if (recognition) {
        out << "  No cursor is captured. Results copy automatically; no results window.\n"
               "  Links open only through an explicit notification action.\n"
               "  --file cannot be combined with a target, --live or --frozen.\n";
      }
      if (lens) {
        out << "  Sends the image to the selected host, then its public URL to Google.\n"
               "  Opens Lens without an extra confirmation dialog. No automatic searches.\n"
               "  --file cannot be combined with a target, --live or --frozen.\n"
               "  Existing images must be PNG, JPEG, WebP or GIF, at most 20 MiB.\n";
      }
    }
    out << "  Normally confirm to execute; -n/--no-ui executes after selecting the target.\n"
           "  --region/--window/--monitor preselect a target; with -n no selector is shown.\n"
           "  Escape cancels minimal selection. Output files are never overwritten.\n\n";
  } else {
    out << "Usage: snipline " << root << (child.isEmpty() ? "" : " " + child)
        << (root == "upload" ? " (--file <path> | --recent <N>)" : "")
        << " [options]\n\n"
           "Positional arguments: none after the command shown above.\n\n";
    if (child == "pause" || child == "resume") {
      out << "Toggle running → paused or paused → running. Both use the same toggle.\n"
             "No active recording is an error.\n\n";
    } else if (child == "stop") {
      out << "Finalize/save the active recording. No active recording is an error.\n\n";
    } else if (child == "discard" || root == "cancel") {
      out << "Cancel selection/recognition/upload or discard recording without saving.\n"
             "No running instance is a successful no-op.\n\n";
    } else if (child == "status") {
      out << "Show recording state, elapsed time and output/error details (-j for JSON).\n"
             "Without a running instance, reports Idle; does not start one.\n\n";
    } else if (root == "quit") {
      out << "Finalize recording and quit. No instance is a successful no-op.\n\n";
    } else if (root == "daemon") {
      out << "Start the resident instance; no selector opens. Already running: no-op.\n\n";
    } else if (root == "doctor") {
      out << "Show capabilities without requesting pixels or recording streams (-j for JSON).\n\n";
    } else if (root == "recent") {
      out << "Show recent captures with timestamps and paths (-j for JSON).\n"
             "Without a running instance, the list is empty; does not start one.\n\n";
    } else if (root == "upload") {
      out << "Upload a local file and copy its HTTP(S) URL. The local file is retained.\n"
             "Runs immediately without an extra confirmation dialog; never uploads on import.\n"
             "Use --service to select a destination for this request.\n"
             "Cancel from the progress notification, recording UI or 'snipline cancel'.\n\n";
    }
  }
  if (root == "upload" || recognition || lens) {
    out << "Recent files: --recent <N> uses the same 1-based order as 'snipline recent'.\n"
           "  Requires a resident with history; never scans directories or skips unusable "
           "entries.\n"
           "  Conflicts with --file, targets, live/frozen and capture options.\n"
           "  Upload supports --service; Lens supports --lens-service.\n\n";
  }
  QCommandLineParser options;
  configure(options,
            recordingControl                 ? (child == "status" ? "status" : "control")
            : root == "recent"               ? "recent"
            : isTopLevelControlCommand(root) ? "control"
                                             : root,
            !child.isEmpty());
  const auto nativeHelp = options.helpText();
  out << nativeHelp.mid(nativeHelp.indexOf("Options:\n"));
  out << "\nHelp: snipline help <command> [target-or-control], or append --help.\n";
  return true;
}
} // namespace

int main(int argc, char **argv) {
  QCoreApplication::setApplicationName("snipline");
  QCoreApplication::setApplicationVersion(QStringLiteral(SNIPLINE_VERSION));
  QCoreApplication::setOrganizationName("Snipline");
  auto fail = [](const QString &message) {
    QTextStream(stderr) << message << '\n';
    return 1;
  };
  QCommandLineParser parser;
  configure(parser);
  QStringList arguments;
  for (int i = 0; i < argc; ++i) {
    arguments.append(QString::fromLocal8Bit(argv[i]));
  }
  if (!parser.parse(arguments)) {
    return fail(parser.errorText());
  }
  const auto args = parser.positionalArguments();
  const auto root = args.value(0, "capture");
  const auto action = args.value(1);
  const bool help = parser.isSet("help") || parser.isSet("help-all") || root == "help";
  const QStringList recordControls{"pause", "resume", "stop", "discard", "status"};
  const bool recordControl = root == "record" && recordControls.contains(action);
  QString command = root;
  if (recordControl) {
    command = action;
    if (action == "pause" || action == "resume") {
      command = "toggle";
    }
  }
  const bool recognition = isRecognitionCommand(command);
  const bool lens = command == "lens";
  const bool uploading = command == "upload";
  const bool recentRequest = parser.isSet("recent");
  int recentIndex = 0;
  const bool selecting = command == "capture" || (command == "record" && !recordControl);
  const bool control = isTopLevelControlCommand(command) || recordControl;
  const QStringList requestFlags{"no-ui",
                                 "cursor",
                                 "output",
                                 "region",
                                 "window",
                                 "monitor",
                                 "action",
                                 "editor",
                                 "filename-template",
                                 "clipboard",
                                 "no-clipboard",
                                 "notifications",
                                 "no-notifications",
                                 "fps",
                                 "countdown",
                                 "max-duration",
                                 "system-audio-device",
                                 "microphone-device",
                                 "audio-source",
                                 "ocr-languages",
                                 "lens-service"};
  bool advancedRequest = false;
  for (const auto &flag : requestFlags) {
    advancedRequest |= parser.isSet(flag);
  }
  advancedRequest |=
      (selecting || recognition || lens) && (parser.isSet("directory") || parser.isSet("format") ||
                                             (parser.isSet("service") && !uploading));
  if (!help && !parser.isSet("version")) {
    if (!QStringList{"capture", "record", "qr", "ocr", "lens", "upload", "daemon", "cancel", "quit",
                     "doctor", "recent", "forget"}
             .contains(root)) {
      return fail("Unknown command. See 'snipline --help'.");
    }
    if (args.size() > 2 ||
        ((root != "capture" && root != "record" && !recognition && !lens) && args.size() > 1)) {
      return fail("Unexpected arguments. See 'snipline help " + root + "'.");
    }
    if (selecting && !action.isEmpty() &&
        !QStringList{"region", "monitor", "window"}.contains(action)) {
      return fail("Unknown " + root + " subcommand. See 'snipline help " + root + "'.");
    }
    if ((recognition || lens) && !action.isEmpty() &&
        !QStringList{"region", "monitor", "window"}.contains(action)) {
      return fail("Image targets are region, monitor and window.");
    }
    if (parser.isSet("file") && ((!recognition && !lens && !uploading) || !action.isEmpty())) {
      return fail("--file is only valid with qr/ocr/lens/upload without a target.");
    }
    if (recentRequest) {
      if ((!uploading && !recognition && !lens) || !action.isEmpty() || parser.isSet("file")) {
        return fail("--recent is only valid with upload/qr/ocr/lens, without --file or a target.");
      }
      bool ok = false;
      recentIndex = parser.value("recent").toInt(&ok);
      if (!ok || recentIndex < 1 || recentIndex > 32 || parser.values("recent").size() != 1) {
        return fail("--recent requires one integer from 1 to 32 (1 is newest).");
      }
      for (const auto &flag : requestFlags) {
        if (flag != "lens-service" && parser.isSet(flag)) {
          return fail("--recent cannot be combined with --" + flag + ".");
        }
      }
      for (const auto &flag :
           {"live", "frozen", "directory", "format", "config", "theme", "tray"}) {
        if (parser.isSet(flag)) {
          return fail(QString("--recent cannot be combined with --%1.").arg(flag));
        }
      }
    }
    if (uploading && !parser.isSet("file") && !recentRequest) {
      return fail("Upload requires --file <path> or --recent <N>.");
    }
    QCommandLineParser scoped;
    configure(scoped,
              command == "recent" || command == "status" ? command
              : control                                  ? "control"
                                                         : command,
              !action.isEmpty());
    if (!scoped.parse(arguments)) {
      return fail(scoped.errorText());
    }
  }
  // Parse first so command names used as option values do not affect whether
  // the process needs a graphical application.
  const bool headless =
      help || parser.isSet("version") || control || command == "doctor" || recentRequest;
  // Most invocations only forward a command. Do not initialize Wayland, fonts,
  // widgets or the graphics stack just to send a D-Bus message.
  //
  // If no resident exists, re-exec once in GUI mode rather than trying to
  // upgrade a live QCoreApplication into QApplication. The PID token cannot
  // accidentally put a child process into GUI mode.
  const auto guiToken = QByteArray::number(::getpid());
  const bool guiProcess = qgetenv("_SNIPLINE_GUI_PID") == guiToken;
  qunsetenv("_SNIPLINE_GUI_PID");
  const bool traceStartup = snip::startupTimingEnabled();
  QElapsedTimer clientTimer;
  if (traceStartup) {
    clientTimer.start();
  }
  std::unique_ptr<QCoreApplication> app;
  if (headless || !guiProcess) {
    app = std::make_unique<QCoreApplication>(argc, argv);
  } else {
    QQuickStyle::setStyle("Basic");
    app = std::make_unique<QApplication>(argc, argv);
    QGuiApplication::setQuitOnLastWindowClosed(false);
    QGuiApplication::setDesktopFileName("snipline");
  }
  if (help) {
    return showCommandHelp(args) ? 0 : fail("Unknown help command. See 'snipline --help'.");
  }
  if (parser.isSet("version")) {
    QTextStream(stdout) << "snipline " << QCoreApplication::applicationVersion() << '\n';
    return 0;
  }
  if (command == "doctor") {
    return snip::doctor(parser.isSet("json"));
  }
  const auto printReport = [&](const QString &kind, const QString &json) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError ||
        (kind == "recent" ? !document.isArray() : !document.isObject())) {
      return fail("The resident returned an invalid " + kind + " report.");
    }
    QTextStream out(stdout);
    if (parser.isSet("json")) {
      out << json << (json.endsWith('\n') ? "" : "\n");
    } else {
      out << snip::formatCommandOutput(kind, document, snip::terminalColorsEnabled());
    }
    return 0;
  };
  snip::Config config;
  auto bus = QDBusConnection::sessionBus();
  if (!bus.isConnected()) {
    return fail("A session D-Bus is required for single-instance operation.");
  }
  const bool residentActive = bus.interface()->isServiceRegistered(service).value();
  const auto traceClient = qScopeGuard([&] {
    if (traceStartup && residentActive) {
      QTextStream(stderr) << "Snipline client: " << command << " forwarded/validated in "
                          << clientTimer.elapsed() << " ms (no GUI initialization)" << Qt::endl;
    }
  });
  if (recentRequest) {
    if (!residentActive) {
      return fail("No running Snipline instance; recent history is kept in resident memory.");
    }
    QDBusInterface remote(service, objectPath, service, bus);
    const QDBusReply<QString> reply = remote.call("RecentAction", command, recentIndex,
                                                  uploading ? parser.value("service")
                                                  : lens    ? parser.value("lens-service")
                                                            : QString{});
    if (!reply.isValid()) {
      return fail(reply.error().message());
    }
    return reply.value().isEmpty() ? 0 : fail(reply.value());
  }
  if (residentActive &&
      ((!advancedRequest && (parser.isSet("directory") || parser.isSet("format"))) ||
       parser.isSet("theme") || parser.isSet("config") || parser.isSet("tray"))) {
    return fail("An instance is running. Quit it before changing directory, "
                "format, theme, config, or tray mode.");
  }
  QString configError;
  if (!control && !residentActive &&
      !config.loadFile(parser.isSet("config") ? parser.value("config")
                                              : snip::Config::defaultPath(),
                       !parser.isSet("config"), &configError)) {
    return fail(configError);
  }
  const QString target = args.value(1, config.target);
  const QString recognitionTarget = action.isEmpty() ? "region" : action;
  const QString recognitionFile =
      parser.isSet("file") ? QFileInfo(parser.value("file")).absoluteFilePath() : QString{};
  if (selecting && target != "region" && target != "monitor" && target != "window") {
    return fail("Capture targets are region, monitor and window.");
  }
  if (parser.isSet("live") && parser.isSet("frozen")) {
    return fail("--live and --frozen are mutually exclusive.");
  }
  if (!supportsScreenshotTiming(command) && (parser.isSet("live") || parser.isSet("frozen"))) {
    return fail("--live/--frozen are only valid with capture, qr, ocr or lens.");
  }
  if (parser.isSet("file") && (parser.isSet("live") || parser.isSet("frozen"))) {
    return fail("--live/--frozen cannot be used with --file.");
  }
  const int recognitionLive = booleanOverride(parser, "live", "frozen");
  const bool live = parser.isSet("live") || (!parser.isSet("frozen") && config.live);
  const auto format = parser.isSet("format") ? parser.value("format").toLatin1() : config.format;
  if (format != "png" && format != "jpeg" && format != "webp") {
    return fail("Format must be png, jpeg, or webp.");
  }
  if ((!selecting || command != "record") &&
      (parser.isSet("video-format") || parser.isSet("system-audio") || parser.isSet("microphone") ||
       parser.isSet("no-system-audio") || parser.isSet("no-microphone") || parser.isSet("codec") ||
       parser.isSet("encoder"))) {
    return fail("Recording options are only valid with record.");
  }
  if ((parser.isSet("system-audio") && parser.isSet("no-system-audio")) ||
      (parser.isSet("microphone") && parser.isSet("no-microphone"))) {
    return fail("Conflicting audio options.");
  }
  const auto videoFormat = parser.isSet("video-format") ? parser.value("video-format") : QString{};
  const auto codec = parser.value("codec");
  const auto encoder = parser.value("encoder");
  const int systemAudio = booleanOverride(parser, "system-audio", "no-system-audio");
  const int microphone = booleanOverride(parser, "microphone", "no-microphone");
  QJsonObject requestObject{{"command", command}};
  if (!action.isEmpty()) {
    requestObject.insert("target", action);
  }
  if (advancedRequest) {
    if (parser.isSet("file")) {
      return fail("Target/action options cannot be combined with --file.");
    }
    for (const auto &key :
         {"no-ui", "cursor", "live", "frozen", "system-audio", "no-system-audio", "microphone",
          "no-microphone", "clipboard", "no-clipboard", "notifications", "no-notifications"}) {
      if (parser.isSet(key)) {
        requestObject.insert(key, true);
      }
    }
    for (const auto &key : {"region",
                            "window",
                            "monitor",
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
                            "microphone-device",
                            "output"}) {
      if (!parser.isSet(key)) {
        continue;
      }
      const QString value = QString(key) == "directory" || QString(key) == "output"
                                ? QFileInfo(parser.value(key)).absoluteFilePath()
                                : parser.value(key);
      requestObject.insert(key, value);
    }
    if (parser.isSet("audio-source")) {
      requestObject.insert("audio-source",
                           QJsonArray::fromStringList(parser.values("audio-source")));
    }
    if (!residentActive) {
      snip::ActionRequest validated;
      if (!snip::ActionRequest::parse(requestObject, config, &validated, &configError)) {
        return fail(configError);
      }
    }
  }
  const auto requestJson =
      QString::fromUtf8(QJsonDocument(requestObject).toJson(QJsonDocument::Compact));
  if (residentActive) {
    if (command == "daemon") {
      return 0;
    }
    QDBusInterface remote(service, objectPath, service, bus);
    if (advancedRequest) {
      const QDBusReply<QString> reply = remote.call("Execute", requestJson);
      if (!reply.isValid()) {
        return fail(reply.error().message());
      }
      return reply.value().isEmpty() ? 0 : fail(reply.value());
    }
    if (command == "recent" || command == "forget") {
      const auto reply = remote.call(command == "recent" ? "Recent" : "ClearRecent");
      if (reply.type() == QDBusMessage::ErrorMessage) {
        return fail(reply.errorMessage());
      }
      if (command == "recent") {
        return printReport("recent", reply.arguments().value(0).toString());
      }
      return 0;
    }
    if (uploading || lens) {
      const QDBusReply<QString> reply =
          uploading ? remote.call("Upload", recognitionFile, parser.value("service"))
                    : remote.call("Lens", recognitionTarget, recognitionFile, recognitionLive);
      if (!reply.isValid()) {
        return fail(reply.error().message());
      }
      return reply.value().isEmpty() ? 0 : fail(reply.value());
    }
    if (recognition) {
      const QDBusReply<QString> reply = remote.call("RecognizeWithMode", command, recognitionTarget,
                                                    recognitionFile, recognitionLive);
      if (!reply.isValid()) {
        return fail(reply.error().message());
      }
      return reply.value().isEmpty() ? 0 : fail(reply.value());
    }
    if (command == "quit" || command == "cancel") {
      const auto reply = remote.call(command == "quit" ? "Quit" : "Cancel");
      return reply.type() == QDBusMessage::ErrorMessage ? fail(reply.errorMessage()) : 0;
    }
    if (command == "discard") {
      const auto reply = remote.call("Cancel");
      return reply.type() == QDBusMessage::ErrorMessage ? fail(reply.errorMessage()) : 0;
    }
    if (command == "toggle" || command == "stop" || command == "status") {
      const QString method = command == "toggle" ? "TogglePause"
                             : command == "stop" ? "Stop"
                                                 : "Status";
      const QDBusReply<QString> reply = remote.call(method);
      if (!reply.isValid()) {
        return fail(reply.error().message());
      }
      if (command == "status") {
        return printReport("status", reply.value());
      }
      return reply.value().isEmpty() ? 0 : fail(reply.value());
    }
    if (command == "record") {
      const QDBusReply<QString> reply =
          remote.call("RecordEncoding", args.size() > 1 ? target : QString{}, videoFormat,
                      systemAudio, microphone, codec, encoder);
      if (!reply.isValid()) {
        return fail(reply.error().message());
      }
      return reply.value().isEmpty() ? 0 : fail(reply.value());
    }
    const QDBusReply<QString> reply = remote.call("CaptureConfigured", action, recognitionLive);
    if (!reply.isValid()) {
      return fail(reply.error().message());
    }
    return reply.value().isEmpty() ? 0 : fail(reply.value());
  }
  if (control) {
    if (command == "recent") {
      return printReport("recent", "[]");
    }
    if (command == "status") {
      return printReport("status", "{\"recording\":false,\"state\":\"Idle\"}");
    }
    if (command == "toggle" || command == "stop") {
      return fail("No running Snipline instance.");
    }
    return 0;
  }
  if (!qobject_cast<QGuiApplication *>(app.get())) {
    const auto executable = QFile::encodeName(QCoreApplication::applicationFilePath());
    qputenv("_SNIPLINE_GUI_PID", guiToken);
    ::execv(executable.constData(), argv);
    const auto error = QString::fromLocal8Bit(std::strerror(errno));
    qunsetenv("_SNIPLINE_GUI_PID");
    return fail("Could not start the graphical resident: " + error);
  }

  QString directory = advancedRequest ? config.directory : parser.value("directory");
  if (directory.isEmpty()) {
    directory = config.directory;
  }
  if (parser.isSet("directory") && !advancedRequest) {
    config.recordingDirectory = QDir(directory).absolutePath();
  }
  snip::Controller controller(QDir(directory).absolutePath(),
                              advancedRequest ? config.format : format,
                              parser.isSet("theme") ? parser.value("theme") : config.theme);
  controller.configure(config);
  TerminationSignals terminationSignals(controller);
  if (!bus.registerObject(objectPath, &controller, QDBusConnection::ExportScriptableSlots) ||
      !bus.registerService(service)) {
    return fail("Could not register the single-instance service. Try again.");
  }
  std::unique_ptr<snip::DesktopIntegration> desktop;
  if (parser.isSet("tray")) {
    desktop = std::make_unique<snip::DesktopIntegration>(controller);
  }
  if (advancedRequest) {
    QTimer::singleShot(0, &controller, [&controller, requestJson] {
      const auto error = controller.Execute(requestJson);
      if (!error.isEmpty()) {
        QTextStream(stderr) << error << '\n';
      }
    });
  } else if (uploading || lens) {
    const auto service = parser.value("service");
    QTimer::singleShot(
        0, &controller,
        [&controller, uploading, recognitionTarget, recognitionFile, recognitionLive, service] {
          const auto error =
              uploading ? controller.Upload(recognitionFile, service)
                        : controller.Lens(recognitionTarget, recognitionFile, recognitionLive);
          if (!error.isEmpty()) {
            QTextStream(stderr) << error << '\n';
          }
        });
  } else if (recognition) {
    QTimer::singleShot(0, &controller,
                       [&controller, command, recognitionTarget, recognitionFile, recognitionLive] {
                         const auto error = controller.RecognizeWithMode(
                             command, recognitionTarget, recognitionFile, recognitionLive);
                         if (!error.isEmpty()) {
                           QTextStream(stderr) << error << '\n';
                         }
                       });
  } else if (selecting) {
    QTimer::singleShot(
        0, &controller,
        [&controller, command, target, live, videoFormat, systemAudio, microphone, codec, encoder] {
          const auto error = command == "record"
                                 ? controller.RecordEncoding(target, videoFormat, systemAudio,
                                                             microphone, codec, encoder)
                                 : controller.CaptureWithMode(target, live);
          if (!error.isEmpty()) {
            QTextStream(stderr) << error << '\n';
          }
        });
  }
  return app->exec();
}
