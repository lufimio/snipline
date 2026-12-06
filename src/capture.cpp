#include "capture.h"
#include "startuptiming.h"

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLocalSocket>
#include <QTimer>
#include <memory>

namespace snip {

GrimCapture::GrimCapture(QObject *parent)
    : CaptureBackend(parent), m_compositor(currentCompositor()) {
}

void GrimCapture::run(const QString &program, const QStringList &arguments, Completion complete,
                      qsizetype limit) {
  auto *process = new QProcess(this);
  m_process = process;

  struct Result {
    QByteArray bytes;
    bool finished = false;
    QString error;
  };

  auto result = std::make_shared<Result>();
  if (m_preparingSelector && startupTimingEnabled()) {
    auto timer = std::make_shared<QElapsedTimer>();
    timer->start();
    connect(process, &QProcess::started, this, [process, timer] {
      qInfo() << "Snipline native helper:" << process->program() << "started after"
              << timer->elapsed() << "ms";
    });
    connect(process, &QProcess::finished, this, [process, timer] {
      qInfo() << "Snipline native helper:" << process->program() << "finished after"
              << timer->elapsed() << "ms";
    });
  }
  auto finish = [this, process, result, complete](QString error) {
    if (result->finished || m_process != process) {
      return;
    }
    result->finished = true;
    m_process = nullptr;
    complete(std::move(result->bytes), std::move(error));
  };
  connect(process, &QProcess::readyReadStandardOutput, this, [process, result, limit] {
    const auto bytes = process->readAllStandardOutput();
    if (result->bytes.size() + bytes.size() > limit) {
      result->error = QStringLiteral("Capture backend exceeded its output limit.");
      process->kill();
    } else {
      result->bytes += bytes;
    }
  });
  connect(process, &QProcess::readyReadStandardError, process,
          [process] { process->readAllStandardError(); });
  connect(process, &QProcess::finished, this,
          [process, result, finish](int code, QProcess::ExitStatus status) {
            QString error = result->error;
            if (error.isEmpty() && (status != QProcess::NormalExit || code != 0)) {
              error = QStringLiteral("Native capture command failed. Run snipline "
                                     "doctor; this protocol may be unsupported.");
            }
            finish(error);
            process->deleteLater();
          });
  connect(process, &QProcess::errorOccurred, this, [process, finish](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
      finish(
          QStringLiteral("Cannot start %1. Check that it is installed.").arg(process->program()));
      process->deleteLater();
    }
  });
  auto *timeout = new QTimer(process);
  timeout->setSingleShot(true);
  connect(timeout, &QTimer::timeout, process, [process, result] {
    result->error = QStringLiteral("Capture backend timed out.");
    process->kill();
  });
  timeout->start(15000);
  process->start(program, arguments, QIODevice::ReadOnly);
}

void GrimCapture::discover(std::function<void(QVector<Output>)> complete) {
  if (m_compositor == Compositor::Unsupported) {
    emit failed(QStringLiteral("Only Hyprland and niri are supported by this prototype."));
    return;
  }
  const Completion parse = [this, complete](QByteArray bytes, QString error) {
    if (!error.isEmpty()) {
      emit failed(error);
      return;
    }
    auto outputs = parseOutputs(m_compositor, bytes, &error);
    if (!error.isEmpty()) {
      emit failed(error);
      return;
    }
    complete(std::move(outputs));
  };
  if (m_compositor == Compositor::Hyprland && queryHyprlandOutputs(parse)) {
    return;
  }
  run(discoveryProgram(m_compositor), discoveryArguments(m_compositor), parse);
}

bool GrimCapture::queryHyprlandOutputs(Completion complete) {
  const auto signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
  const auto runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
  if (signature.isEmpty() || signature.contains('/') || signature.contains("..") ||
      runtime.isEmpty()) {
    return false;
  }
  const auto path = QDir(runtime).filePath("hypr/" + signature + "/.socket.sock");
  if (!QFileInfo::exists(path)) {
    return false; // Older installations and command-fixture tests use hyprctl.
  }

  auto *socket = new QLocalSocket(this);
  socket->setReadBufferSize(1024 * 1024 + 1);
  m_socket = socket;

  struct Reply {
    QByteArray bytes;
    bool connected = false;
    bool finished = false;
    QElapsedTimer timer;
  };

  auto reply = std::make_shared<Reply>();
  const bool trace = m_preparingSelector && startupTimingEnabled();
  if (trace) {
    reply->timer.start();
  }
  auto *timeout = new QTimer(socket);
  timeout->setSingleShot(true);
  const auto finish = [this, socket, timeout, reply, complete, trace](QString error,
                                                                      bool fallback = false) {
    if (reply->finished || m_socket != socket) {
      return;
    }
    reply->finished = true;
    m_socket = nullptr;
    timeout->stop();
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
    if (trace) {
      qInfo() << "Snipline native IPC: Hyprland output query finished after"
              << reply->timer.elapsed() << "ms";
    }
    if (fallback) {
      // Only retry connection failures. A connected peer's malformed response
      // must fail validation rather than silently use different output data.
      run(discoveryProgram(m_compositor), discoveryArguments(m_compositor), complete);
    } else {
      complete(std::move(reply->bytes), error);
    }
  };
  connect(socket, &QLocalSocket::connected, this, [socket, reply] {
    reply->connected = true;
    socket->write("j/monitors");
    socket->flush();
  });
  connect(socket, &QLocalSocket::readyRead, this, [socket, reply, finish] {
    const auto bytes = socket->readAll();
    if (reply->bytes.size() + bytes.size() > 1024 * 1024) {
      finish("Compositor output discovery exceeded its output limit.");
      return;
    }
    reply->bytes += bytes;
  });
  connect(socket, &QLocalSocket::disconnected, this,
          [reply, finish] { finish({}, !reply->connected); });
  connect(socket, &QLocalSocket::errorOccurred, this,
          [reply, finish](QLocalSocket::LocalSocketError error) {
            if (error != QLocalSocket::PeerClosedError) {
              finish("Native compositor output discovery failed.", !reply->connected);
            }
          });
  connect(timeout, &QTimer::timeout, this,
          [finish] { finish("Native compositor output discovery timed out."); });
  timeout->start(15000);
  socket->connectToServer(path);
  return true;
}

void GrimCapture::start() {
  cancel();
  m_preparingSelector = true;
  discover([this](QVector<Output> outputs) {
    m_outputs = std::move(outputs);
    m_expected = m_outputs;
    nextFrame();
  });
}

void GrimCapture::startLive() {
  cancel();
  m_preparingSelector = true;
  discover([this](QVector<Output> outputs) {
    QVector<Frame> placeholders;
    for (const auto &output : outputs) {
      placeholders.push_back({output, {}});
    }
    m_preparingSelector = false;
    emit ready(std::move(placeholders));
  });
}

void GrimCapture::captureLive(const QVector<Output> &expected) {
  cancel();
  discover([this, expected](QVector<Output> outputs) {
    if (outputs != expected) {
      emit failed("Output layout changed before live capture. No image was saved.");
      return;
    }
    m_outputs = std::move(outputs);
    m_expected = m_outputs;
    nextFrame(); // Also verifies the layout after the final frame.
  });
}

void GrimCapture::captureRecording(const QVector<Output> &expected, const QString &outputName) {
  cancel();
  discover([this, expected, outputName](QVector<Output> outputs) {
    if (outputs != expected) {
      emit failed("Output layout changed during recording.");
      return;
    }
    m_expected = expected;
    for (const auto &output : outputs) {
      if (output.name == outputName) {
        m_outputs.push_back(output);
      }
    }
    if (m_outputs.size() != 1) {
      emit failed("Recording output is unavailable.");
      return;
    }
    nextFrame();
  });
}

void GrimCapture::nextFrame() {
  if (m_frames.size() == m_outputs.size()) {
    discover([this](QVector<Output> outputs) {
      if (outputs != m_expected) {
        cancel();
        emit failed(QStringLiteral("Output layout changed. Start a new selection."));
        return;
      }
      auto frames = std::move(m_frames);
      m_frames.clear();
      m_preparingSelector = false;
      emit ready(std::move(frames));
    });
    return;
  }
  const auto output = m_outputs.at(m_frames.size());
  if (output.logical.width() * output.logical.height() * output.scale * output.scale >
      100'000'000) {
    emit failed(QStringLiteral("Output exceeds the 100 megapixel capture limit."));
    return;
  }
  run(
      QStringLiteral("grim"),
      // Deliberately omit grim's -c: recognition and native captures must not
      // composite cursor pixels into the source image.
      {"-o", output.name, "-s", QString::number(output.scale, 'g', 12), "-t", "ppm", "-"},
      [this, output](QByteArray bytes, QString error) {
        if (!error.isEmpty()) {
          m_frames.clear();
          emit failed(error);
          return;
        }
        auto image = QImage::fromData(bytes, "PPM");
        if (image.isNull()) {
          m_frames.clear();
          emit failed(QStringLiteral("Capture backend returned an invalid image."));
          return;
        }
        const QSizeF expected = output.logical.size() * output.scale;
        if (qAbs(image.width() - expected.width()) > output.scale + 1 ||
            qAbs(image.height() - expected.height()) > output.scale + 1) {
          m_frames.clear();
          emit failed(QStringLiteral("Capture dimensions do not match the output layout."));
          return;
        }
        m_frames.push_back({output, std::move(image)});
        nextFrame();
      },
      400 * 1024 * 1024);
}

void GrimCapture::verifyLayout(const QVector<Output> &expected) {
  discover([this, expected](QVector<Output> outputs) {
    if (outputs != expected) {
      emit failed(QStringLiteral("Output layout changed. Cancel and start a new selection."));
    } else {
      emit layoutVerified();
    }
  });
}

void GrimCapture::cancel() {
  m_preparingSelector = false;
  if (auto *socket = m_socket.data()) {
    m_socket = nullptr;
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
  }
  if (auto *process = m_process.data()) {
    m_process = nullptr;
    process->kill();
  }
  m_frames.clear();
  m_outputs.clear();
  m_expected.clear();
}

} // namespace snip
