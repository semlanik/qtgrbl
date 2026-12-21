/*
 * MIT License
 *
 * Copyright (c) 2026 Alexey Edelev <semlanik@gmail.com>
 *
 * This file is part of QtGrbl project https://github.com/semlanik/qtgrbl
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify,
 * merge, publish, distribute, sublicense, and/or sell copies of the Software, and
 * to permit persons to whom the Software is furnished to do so, subject to the following
 * conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies
 * or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
 * FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#include "grbljobcheckpoint.h"

#include "grbljobfile.h"
#include "qtgrblcommon.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <array>
#include <cmath>
#include <utility>

namespace QtGrbl {

namespace {

// The JSON names of JobInterruption, shared by save and load.
constexpr std::array<std::pair<JobInterruption, QLatin1StringView>, 6> InterruptionNames{ {
    { JobInterruption::Stopped,         QLatin1StringView("stopped")         },
    { JobInterruption::ControllerAlarm, QLatin1StringView("controllerAlarm") },
    { JobInterruption::ControllerError, QLatin1StringView("controllerError") },
    { JobInterruption::ControllerReset, QLatin1StringView("controllerReset") },
    { JobInterruption::Disconnected,    QLatin1StringView("disconnected")    },
    { JobInterruption::AppClosing,      QLatin1StringView("appClosing")      },
} };
constexpr qint64 Sha256BlockSize = 64 * 1024;

QString translated(const char *text)
{
    return QCoreApplication::translate("QtGrbl::GrblJobRecovery", text);
}

void setError(QString *error, const QString &text)
{
    if (error)
        *error = text;
}

bool isLowerHex(const QByteArray &text)
{
    for (const char c : text)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    return true;
}

bool finiteOrUnset(const std::optional<Numeric::Position> &position)
{
    return !position || Numeric::finite(*position);
}

QJsonArray toJson(const Numeric::Position &position)
{
    return QJsonArray{ position[0], position[1], position[2] };
}

QString isoUtc(const QDateTime &time)
{
    return time.toUTC().toString(Qt::ISODate);
}

constexpr qint64 MaximumCheckpointSize = 1024 * 1024;

bool readString(const QJsonObject &data, const char *key, QString *out)
{
    const auto value = data.value(QLatin1StringView(key));
    if (!value.isString())
        return false;
    *out = value.toString();
    return true;
}

bool readBool(const QJsonObject &data, const char *key, bool *out)
{
    const auto value = data.value(QLatin1StringView(key));
    if (!value.isBool())
        return false;
    *out = value.toBool();
    return true;
}

bool readNumber(const QJsonValue &value, double *out)
{
    if (!value.isDouble() || !std::isfinite(value.toDouble()))
        return false;
    *out = value.toDouble();
    return true;
}

// An integral number in [minimum, maximum]; the range check comes before the cast.
bool readInteger(const QJsonObject &data, const char *key, double minimum, double maximum,
                 qint64 *out)
{
    double value = 0;
    if (!readNumber(data.value(QLatin1StringView(key)), &value) || std::floor(value) != value
        || value < minimum || value > maximum)
        return false;
    *out = qint64(value);
    return true;
}

bool readInt(const QJsonObject &data, const char *key, int *out)
{
    qint64 value = 0;
    if (!readInteger(data, key, -2147483648.0, 2147483647.0, &value))
        return false;
    *out = int(value);
    return true;
}

bool readPosition(const QJsonValue &value, Numeric::Position *out)
{
    const auto array = value.toArray();
    if (!value.isArray() || array.size() != 3)
        return false;
    Numeric::Position position{ };
    for (int i = 0; i < 3; ++i)
        if (!readNumber(array[i], &position[i]))
            return false;
    *out = position;
    return true;
}

bool readOptionalPosition(const QJsonObject &data, const char *key,
                          std::optional<Numeric::Position> *out)
{
    const auto value = data.value(QLatin1StringView(key));
    if (value.isUndefined()) {
        out->reset();
        return true;
    }
    Numeric::Position position{ };
    if (!readPosition(value, &position))
        return false;
    *out = position;
    return true;
}

bool readOptionalInt(const QJsonObject &data, const char *key, std::optional<int> *out)
{
    if (data.value(QLatin1StringView(key)).isUndefined()) {
        out->reset();
        return true;
    }
    int value = 0;
    if (!readInt(data, key, &value))
        return false;
    *out = value;
    return true;
}

bool readTime(const QJsonObject &data, const char *key, QDateTime *out)
{
    QString text;
    if (!readString(data, key, &text))
        return false;
    const auto time = QDateTime::fromString(text, Qt::ISODate);
    if (!time.isValid())
        return false;
    *out = time.toUTC();
    return true;
}

bool readInterruption(const QJsonObject &data, std::optional<JobInterruption> *out)
{
    const auto value = data.value(QLatin1StringView("interruption"));
    if (value.isUndefined()) {
        out->reset();
        return true;
    }
    for (const auto &entry : InterruptionNames) {
        if (value.isString() && value.toString() == entry.second) {
            *out = entry.first;
            return true;
        }
    }
    return false;
}

} // namespace

bool JobCheckpoint::isValid() const
{
    return (state == State::Interrupted) == interruption.has_value()
           && QDir::isAbsolutePath(path) && size >= 0 && startedAt.isValid()
           && updatedAt.isValid() && modified.isValid() && isLowerHex(sha256)
           && sourceLines >= 1 && startLine >= 1 && startLine <= sourceLines
           && ackedLine >= 0 && ackedLine <= sourceLines && resumeLine >= 1
           && resumeLine <= sourceLines && !Numeric::wcsWord(coordinateSystem).isEmpty()
           && Numeric::finite(wcsOffset) && Numeric::finite(g92) && std::isfinite(tlo)
           && finiteOrUnset(stopMachine) && finiteOrUnset(stopWork)
           && (!stopFrameLine || (*stopFrameLine >= 0 && *stopFrameLine <= sourceLines));
}

bool saveJobCheckpoint(const QString &path, const JobCheckpoint &checkpoint, QString *error)
{
    if (!checkpoint.isValid()) {
        setError(error, translated(QT_TRANSLATE_NOOP(
            "QtGrbl::GrblJobRecovery", "Refusing to save an invalid job checkpoint")));
        return false;
    }

    QJsonObject data{
        { "schema", 1 },
        { "state", checkpoint.state == JobCheckpoint::State::Interrupted
                       ? QStringLiteral("interrupted")
                       : QStringLiteral("running") },
        { "reason", checkpoint.reason },
        { "startedAt", isoUtc(checkpoint.startedAt) },
        { "updatedAt", isoUtc(checkpoint.updatedAt) },
        { "modified", isoUtc(checkpoint.modified) },
        { "path", checkpoint.path },
        { "size", double(checkpoint.size) },
        { "sha256", QString::fromLatin1(checkpoint.sha256) },
        { "dialectId", checkpoint.dialectId },
        { "startLine", checkpoint.startLine },
        { "sourceLines", checkpoint.sourceLines },
        { "ackedLine", checkpoint.ackedLine },
        { "resumeLine", checkpoint.resumeLine },
        { "coordinateSystem", checkpoint.coordinateSystem },
        { "wcsOffset", toJson(checkpoint.wcsOffset) },
        { "g92", toJson(checkpoint.g92) },
        { "tlo", checkpoint.tlo },
        { "homedAtStart", checkpoint.homedAtStart },
        { "compensated", checkpoint.compensated },
    };

    if (checkpoint.interruption) {
        for (const auto &entry : InterruptionNames) {
            if (entry.first == *checkpoint.interruption)
                data.insert("interruption", QString(entry.second));
        }
    }
    if (checkpoint.stopMachine)
        data.insert("stopMachine", toJson(*checkpoint.stopMachine));
    if (checkpoint.stopWork)
        data.insert("stopWork", toJson(*checkpoint.stopWork));
    if (checkpoint.stopFrameLine)
        data.insert("stopFrameLine", *checkpoint.stopFrameLine);

    QSaveFile file(path);
    const auto bytes = QJsonDocument(data).toJson();
    if (!file.open(QFile::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        setError(error, translated(QT_TRANSLATE_NOOP("QtGrbl::GrblJobRecovery",
                                                     "Unable to save the job checkpoint: %1"))
                                .arg(file.errorString()));
        return false;
    }
    return true;
}

bool loadJobCheckpoint(const QString &path, JobCheckpoint *checkpoint, QString *error)
{
    QFile file(path);
    QString openError;
    if (!GrblJobFile::openRegular(file, openError) || file.size() > MaximumCheckpointSize) {
        setError(error, translated(QT_TRANSLATE_NOOP("QtGrbl::GrblJobRecovery",
                                                     "Unable to read the job checkpoint")));
        return false;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
    const auto data = document.object();
    JobCheckpoint candidate;
    QString state;
    QString sha256;
    double schema = 0;
    qint64 size = 0;
    const bool parsed = parseError.error == QJsonParseError::NoError && document.isObject()
        && readNumber(data.value(QLatin1StringView("schema")), &schema) && schema == 1
        && readString(data, "state", &state)
        && (state == QLatin1StringView("running") || state == QLatin1StringView("interrupted"))
        && readInterruption(data, &candidate.interruption)
        && readString(data, "reason", &candidate.reason)
        && readTime(data, "startedAt", &candidate.startedAt)
        && readTime(data, "updatedAt", &candidate.updatedAt)
        && readTime(data, "modified", &candidate.modified)
        && readString(data, "path", &candidate.path)
        && readInteger(data, "size", 0, 9007199254740992.0, &size)
        && readString(data, "sha256", &sha256)
        && readString(data, "dialectId", &candidate.dialectId)
        && readInt(data, "startLine", &candidate.startLine)
        && readInt(data, "sourceLines", &candidate.sourceLines)
        && readInt(data, "ackedLine", &candidate.ackedLine)
        && readInt(data, "resumeLine", &candidate.resumeLine)
        && readInt(data, "coordinateSystem", &candidate.coordinateSystem)
        && readPosition(data.value(QLatin1StringView("wcsOffset")), &candidate.wcsOffset)
        && readPosition(data.value(QLatin1StringView("g92")), &candidate.g92)
        && readNumber(data.value(QLatin1StringView("tlo")), &candidate.tlo)
        && readOptionalPosition(data, "stopMachine", &candidate.stopMachine)
        && readOptionalPosition(data, "stopWork", &candidate.stopWork)
        && readOptionalInt(data, "stopFrameLine", &candidate.stopFrameLine)
        && readBool(data, "homedAtStart", &candidate.homedAtStart)
        && readBool(data, "compensated", &candidate.compensated);
    if (parsed) {
        candidate.state = state == QLatin1StringView("interrupted")
                              ? JobCheckpoint::State::Interrupted
                              : JobCheckpoint::State::Running;
        candidate.size = size;
        candidate.sha256 = sha256.toLatin1();
    }
    if (!parsed || !candidate.isValid()) {
        setError(error, translated(QT_TRANSLATE_NOOP("QtGrbl::GrblJobRecovery",
                                                     "Invalid or incomplete job checkpoint")));
        return false;
    }
    *checkpoint = std::move(candidate);
    return true;
}

bool removeJobCheckpoint(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.exists() || file.remove())
        return true;
    setError(error, translated(QT_TRANSLATE_NOOP("QtGrbl::GrblJobRecovery",
                                                 "Unable to remove the job checkpoint: %1"))
                            .arg(file.errorString()));
    return !file.exists();
}

QByteArray fileSha256(const QString &path, const std::atomic_bool *cancel)
{
    QFile file(path);
    QString openError;
    if (!GrblJobFile::openRegular(file, openError) || file.size() > GrblMaximumJobFileSize)
        return { };
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 total = 0;
    for (;;) {
        if (cancel && cancel->load())
            return { };
        const auto block = file.read(Sha256BlockSize);
        if (block.isEmpty())
            break;
        total += block.size();
        if (total > GrblMaximumJobFileSize)
            return { };
        hash.addData(block);
    }
    if (file.error() != QFileDevice::NoError)
        return { };
    return hash.result().toHex();
}

} // namespace QtGrbl
