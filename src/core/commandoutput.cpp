#include "commandoutput.h"
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <unistd.h>

namespace snip {
bool terminalColorsEnabled() {
  return ::isatty(STDOUT_FILENO) && !qEnvironmentVariableIsSet("NO_COLOR") &&
         qEnvironmentVariable("TERM") != "dumb";
}

namespace {
// Paths, window/application metadata and error messages may contain terminal controls.
QString safe(QString text) {
  QString result;
  for (const auto character : text) {
    if (character.category() == QChar::Other_Control ||
        character.category() == QChar::Other_Format) {
      if (character == '\n') {
        result += "\\n";
      } else if (character == '\t') {
        result += "\\t";
      } else {
        result += QString("\\u%1").arg(uint(character.unicode()), 4, 16, QLatin1Char('0'));
      }
    } else {
      result += character;
    }
  }
  return result;
}

QString painted(const QString &text, const QString &code, bool color) {
  return color ? "\033[" + code + "m" + text + "\033[0m" : text;
}

QString label(QString key) {
  if (key == "gstreamerElements") {
    return "GStreamer elements";
  }
  if (key == "elapsedMs") {
    return "Elapsed";
  }
  if (key == "qr") {
    return "QR";
  }
  if (key == "ocr") {
    return "OCR";
  }
  if (key == "url") {
    return "URL";
  }
  key.replace(QRegularExpression("([a-z0-9])([A-Z])"), "\\1 \\2");
  key.replace('_', ' ');
  if (!key.isEmpty()) {
    key[0] = key[0].toUpper();
  }
  return safe(key);
}

QString duration(qint64 milliseconds) {
  milliseconds = qMax<qint64>(0, milliseconds);
  return QString("%1:%2:%3.%4")
      .arg(milliseconds / 3600000, 2, 10, QLatin1Char('0'))
      .arg(milliseconds / 60000 % 60, 2, 10, QLatin1Char('0'))
      .arg(milliseconds / 1000 % 60, 2, 10, QLatin1Char('0'))
      .arg(milliseconds % 1000, 3, 10, QLatin1Char('0'));
}

QString valueText(const QString &key, const QJsonValue &value, bool color) {
  if (value.isBool()) {
    return painted(value.toBool() ? "yes" : "no", value.toBool() ? "32" : "2", color);
  }
  if (key == "elapsedMs" && value.isDouble()) {
    return duration(value.toInteger());
  }
  if (value.isDouble()) {
    return QString::number(value.toDouble(), 'g', 15);
  }
  if (value.isNull()) {
    return painted("—", "2", color);
  }
  auto text = safe(value.toString());
  if (key == "error") {
    text = painted(text, "31", color);
  } else if (key == "warning") {
    text = painted(text, "33", color);
  } else if (key == "state") {
    text = painted(text,
                   text == "Recording" ? "32"
                   : text == "Paused"  ? "33"
                   : text == "Failed"  ? "31"
                                       : "36",
                   color);
  }
  return text;
}

void objectLines(QString &text, const QJsonObject &object, int indent, bool color,
                 bool rawKeys = false);

void arrayLines(QString &text, const QJsonArray &array, int indent, bool color) {
  const QString pad(indent, ' ');
  if (array.isEmpty()) {
    text += pad + painted("None", "2", color) + "\n";
    return;
  }
  for (const auto &entry : array) {
    if (entry.isObject()) {
      text += pad + painted("•", "36", color) + "\n";
      objectLines(text, entry.toObject(), indent + 2, color);
    } else if (entry.isArray()) {
      arrayLines(text, entry.toArray(), indent + 2, color);
    } else {
      text += pad + "• " + valueText({}, entry, color) + "\n";
    }
  }
}

void objectLines(QString &text, const QJsonObject &object, int indent, bool color, bool rawKeys) {
  const QString pad(indent, ' ');
  qsizetype width = 0;
  const auto keyLabel = [rawKeys](const QString &key) { return rawKeys ? safe(key) : label(key); };
  for (auto it = object.begin(); it != object.end(); ++it) {
    if (!it.value().isObject() && !it.value().isArray()) {
      width = qMax(width, keyLabel(it.key()).size());
    }
  }
  for (auto it = object.begin(); it != object.end(); ++it) {
    if (it.value().isObject() || it.value().isArray() ||
        (it.value().isString() && it.value().toString().isEmpty())) {
      continue;
    }
    text += pad + painted(keyLabel(it.key()).leftJustified(width), "1", color) + "  " +
            valueText(it.key(), it.value(), color) + "\n";
  }
  for (auto it = object.begin(); it != object.end(); ++it) {
    if (!it.value().isObject() && !it.value().isArray()) {
      continue;
    }
    text += "\n" + pad + painted(label(it.key()), "1;36", color) + "\n";
    if (it.value().isObject()) {
      objectLines(text, it.value().toObject(), indent + 2, color,
                  it.key() == "dependencies" || it.key() == "gstreamerElements" ||
                      it.key() == "wayland");
    } else {
      arrayLines(text, it.value().toArray(), indent + 2, color);
    }
  }
}
} // namespace

QString formatCommandOutput(const QString &command, const QJsonDocument &report, bool color) {
  QString text;
  if (command == "recent") {
    const auto entries = report.array();
    text = painted(QString("Recent captures (%1)").arg(entries.size()), "1;36", color) + "\n";
    if (entries.isEmpty()) {
      return text + "  No recent captures.\n";
    }
    int index = 0;
    for (const auto &value : entries) {
      const auto entry = value.toObject();
      auto date = QDateTime::fromString(entry["savedAt"].toString(), Qt::ISODateWithMs);
      const auto time = safe(date.isValid() ? date.toLocalTime().toString("yyyy-MM-dd HH:mm:ss t")
                                            : entry["savedAt"].toString());
      const auto kind =
          entry["kind"].toString() == "video" ? QString("Recording") : QString("Screenshot");
      text += "\n  " + painted(QString::number(++index) + ".", "1;36", color) + " " +
              painted(kind, "1", color) + "  " + painted(time, "2", color) + "\n     " +
              safe(entry["path"].toString()) + "\n";
    }
    return text;
  }
  const auto heading =
      command == "doctor" ? QString("Snipline doctor") : QString("Recording status");
  text = painted(heading, "1;36", color) + "\n\n";
  auto object = report.object();
  const auto note = object.take("note").toString();
  objectLines(text, object, 2, color);
  if (!note.isEmpty()) {
    text += "\n" + painted("Note: ", "1;33", color) + safe(note) + "\n";
  }
  return text;
}
} // namespace snip
