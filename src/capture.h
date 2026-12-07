#pragma once

#include "core/outputs.h"
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <functional>
class QLocalSocket;

namespace snip {

// Backends acquire pixels; they never manage the selection UI.
class CaptureBackend : public QObject {
  Q_OBJECT
public:
  using QObject::QObject;

  void setIncludeCursor(bool include) { m_includeCursor = include; }

  bool includeCursor() const { return m_includeCursor; }

  virtual void start() = 0;
  virtual void startLive() = 0;
  virtual void captureLive(const QVector<Output> &expected) = 0;

  virtual void captureRecording(const QVector<Output> &expected, const QString &outputName) {
    Q_UNUSED(outputName)
    captureLive(expected);
  }

  virtual bool requiresWayland() const { return true; }

  virtual void verifyLayout(const QVector<Output> &expected) = 0;
  virtual void cancel() = 0;
signals:
  void ready(QVector<snip::Frame> frames);
  void layoutVerified();
  void failed(QString message);

private:
  bool m_includeCursor = false;
};

// Initial native adapter: delegate screencopy to grim using argument lists.
class GrimCapture final : public CaptureBackend {
  Q_OBJECT
public:
  explicit GrimCapture(QObject *parent = nullptr);
  void start() override;
  void startLive() override;
  void captureLive(const QVector<Output> &expected) override;
  void captureRecording(const QVector<Output> &expected, const QString &outputName) override;
  void verifyLayout(const QVector<Output> &expected) override;
  void cancel() override;

private:
  using Completion = std::function<void(QByteArray, QString)>;
  void run(const QString &program, const QStringList &arguments, Completion complete,
           qsizetype limit = 1024 * 1024);
  void discover(std::function<void(QVector<Output>)> complete);
  bool queryHyprlandOutputs(Completion complete);
  void nextFrame();
  Compositor m_compositor;
  QPointer<QProcess> m_process;
  QPointer<QLocalSocket> m_socket;
  QVector<Output> m_outputs;
  QVector<Output> m_expected;
  QVector<Frame> m_frames;
  bool m_preparingSelector = false;
};

} // namespace snip
