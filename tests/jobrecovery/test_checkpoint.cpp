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

// Job recovery (design: docs/superpowers/orchestrator/2026-12-20-job-recovery; notes:
// docs/design/ui-state.md § Job recovery).

#include <QtTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QElapsedTimer>
#include <QFile>
#include <QCryptographicHash>
#include <QTemporaryDir>

#include <array>
#include <atomic>
#include <cmath>
#include <limits>

#ifdef Q_OS_LINUX
#include <sys/stat.h>
#endif
#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

#include "JobControl/grbljobcheckpoint.h"
#include "machine/machinetypes.h"

static QtGrbl::JobCheckpoint validCheckpoint(const QString &path)
{
    constexpr auto stopReason = QLatin1StringView("stop");
    constexpr auto dialect = QLatin1StringView("grbl11");
    constexpr auto hash = QLatin1StringView("ab");

    QtGrbl::JobCheckpoint checkpoint;
    checkpoint.state = QtGrbl::JobCheckpoint::State::Interrupted;
    checkpoint.interruption = QtGrbl::JobInterruption::Stopped;
    checkpoint.reason = QString(stopReason);
    checkpoint.startedAt = QDateTime(QDate(2026, 1, 2), QTime(3, 4, 5), QTimeZone::UTC);
    checkpoint.updatedAt = checkpoint.startedAt.addSecs(60);
    checkpoint.modified = checkpoint.startedAt.addSecs(-60);
    checkpoint.path = path;
    checkpoint.size = 1234;
    checkpoint.sha256 = QByteArray(hash.data(), static_cast<qsizetype>(hash.size()));
    checkpoint.dialectId = QString(dialect);
    checkpoint.startLine = 1;
    checkpoint.sourceLines = 60;
    checkpoint.ackedLine = 40;
    checkpoint.resumeLine = 26;
    checkpoint.coordinateSystem = 55;
    checkpoint.wcsOffset = {1, 2, 3};
    checkpoint.g92 = {0.5, 0, 0};
    checkpoint.tlo = 0.25;
    checkpoint.stopMachine = QtGrbl::Numeric::Position{10, 20, -5};
    checkpoint.stopWork = QtGrbl::Numeric::Position{9, 18, -8};
    checkpoint.stopFrameLine = 20;
    checkpoint.homedAtStart = true;
    checkpoint.compensated = true;
    return checkpoint;
}

static QByteArray validJson(const QString &path)
{
    const QJsonObject object{
        {QStringLiteral("schema"), 1},
        {QStringLiteral("state"), QStringLiteral("interrupted")},
        {QStringLiteral("interruption"), QStringLiteral("stopped")},
        {QStringLiteral("reason"), QStringLiteral("stop")},
        {QStringLiteral("startedAt"), QStringLiteral("2026-01-02T03:04:05Z")},
        {QStringLiteral("updatedAt"), QStringLiteral("2026-01-02T03:05:05Z")},
        {QStringLiteral("modified"), QStringLiteral("2026-01-02T03:03:05Z")},
        {QStringLiteral("path"), path},
        {QStringLiteral("size"), 1234},
        {QStringLiteral("sha256"), QStringLiteral("ab")},
        {QStringLiteral("dialectId"), QStringLiteral("grbl11")},
        {QStringLiteral("startLine"), 1},
        {QStringLiteral("sourceLines"), 60},
        {QStringLiteral("ackedLine"), 40},
        {QStringLiteral("resumeLine"), 26},
        {QStringLiteral("coordinateSystem"), 55},
        {QStringLiteral("wcsOffset"), QJsonArray{1, 2, 3}},
        {QStringLiteral("g92"), QJsonArray{0.5, 0, 0}},
        {QStringLiteral("tlo"), 0.25},
        {QStringLiteral("stopMachine"), QJsonArray{10, 20, -5}},
        {QStringLiteral("stopWork"), QJsonArray{9, 18, -8}},
        {QStringLiteral("homedAtStart"), true},
        {QStringLiteral("compensated"), true},
    };
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

static QByteArray withKey(const QByteArray &json, const char *key, const QJsonValue &value)
{
    QJsonObject object = QJsonDocument::fromJson(json).object();
    const QString name = QString::fromLatin1(key);
    if (value.isUndefined())
        object.remove(name);
    else
        object.insert(name, value);
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

class TestCheckpoint : public QObject
{
    Q_OBJECT
private slots:
    void contractsCompile() { QVERIFY(true); }

    void validity()
    {
        QVERIFY(validCheckpoint(QStringLiteral("/tmp/x.nc")).isValid());

        auto checkpoint = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpoint.path = QStringLiteral("relative.nc");
        QVERIFY(!checkpoint.isValid());

        checkpoint = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpoint.resumeLine = 0;
        QVERIFY(!checkpoint.isValid());

        checkpoint = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpoint.resumeLine = 61;
        QVERIFY(!checkpoint.isValid());

        checkpoint = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpoint.ackedLine = -1;
        QVERIFY(!checkpoint.isValid());

        checkpoint = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpoint.wcsOffset[0] = std::numeric_limits<double>::quiet_NaN();
        QVERIFY(!checkpoint.isValid());

        checkpoint = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpoint.interruption = std::nullopt;
        QVERIFY(!checkpoint.isValid());

        checkpoint = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpoint.state = QtGrbl::JobCheckpoint::State::Running;
        QVERIFY(!checkpoint.isValid());
    }

    void loadLiteral()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto checkpointName = QLatin1StringView("checkpoint.json");
        const QString path = dir.filePath(QString(checkpointName));
        const QString jobPath = QStringLiteral("/tmp/x.nc");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(validJson(jobPath)),
                 static_cast<qint64>(validJson(jobPath).size()));
        file.close();

        QtGrbl::JobCheckpoint loaded;
        QString error;
        QVERIFY2(QtGrbl::loadJobCheckpoint(path, &loaded, &error), qPrintable(error));
        QCOMPARE(loaded.state, QtGrbl::JobCheckpoint::State::Interrupted);
        QVERIFY(loaded.interruption.has_value());
        QCOMPARE(loaded.interruption.value(), QtGrbl::JobInterruption::Stopped);
        QCOMPARE(loaded.ackedLine, 40);
        QCOMPARE(loaded.resumeLine, 26);
        QCOMPARE(loaded.coordinateSystem, 55);
        QCOMPARE(loaded.wcsOffset, (QtGrbl::Numeric::Position{1, 2, 3}));
        QCOMPARE(loaded.g92, (QtGrbl::Numeric::Position{0.5, 0, 0}));
        QCOMPARE(loaded.tlo, 0.25);
        QVERIFY(loaded.stopWork.has_value());
        QCOMPARE(loaded.stopWork.value(), (QtGrbl::Numeric::Position{9, 18, -8}));
        QVERIFY(loaded.homedAtStart);
        QVERIFY(loaded.compensated);
        QCOMPARE(loaded.path, jobPath);
    }

    void loadRejects()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto checkpointName = QLatin1StringView("checkpoint.json");
        const QString path = dir.filePath(QString(checkpointName));
        const QString jobPath = QStringLiteral("/tmp/x.nc");
        const QByteArray valid = validJson(jobPath);
        QByteArray infinite = withKey(valid, "tlo", 12345);
        infinite.replace("12345", "1e400");

        const std::pair<const char *, QByteArray> cases[] = {
            {"not json", QByteArray("not json")},
            {"truncated", valid.left(valid.size() / 2)},
            {"schema 2", withKey(valid, "schema", 2)},
            {"no path", withKey(valid, "path", QJsonValue(QJsonValue::Undefined))},
            {"no resumeLine", withKey(valid, "resumeLine", QJsonValue(QJsonValue::Undefined))},
            {"negative acked", withKey(valid, "ackedLine", -1)},
            {"resume past end", withKey(valid, "resumeLine", 61)},
            {"string coordinate",
             withKey(valid, "wcsOffset", QJsonArray{QStringLiteral("a"), 0, 0})},
            {"infinite", infinite},
            {"unknown interruption",
             withKey(valid, "interruption", QStringLiteral("melted"))},
            {"relative path",
             withKey(valid, "path", QStringLiteral("relative/file.nc"))},
        };

        for (const auto &testCase : cases) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(testCase.second),
                     static_cast<qint64>(testCase.second.size()));
            file.close();

            QtGrbl::JobCheckpoint sentinel;
            sentinel.ackedLine = 777;
            QString error;
            QVERIFY2(!QtGrbl::loadJobCheckpoint(path, &sentinel, &error), testCase.first);
            QVERIFY(!error.isEmpty());
            QCOMPARE(sentinel.ackedLine, 777);
        }
    }

    void roundTripInterrupted()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto checkpointName = QLatin1StringView("checkpoint.json");
        const QString path = dir.filePath(QString(checkpointName));
        const std::array interruptions{
            QtGrbl::JobInterruption::Stopped,
            QtGrbl::JobInterruption::ControllerAlarm,
            QtGrbl::JobInterruption::ControllerError,
            QtGrbl::JobInterruption::ControllerReset,
            QtGrbl::JobInterruption::Disconnected,
            QtGrbl::JobInterruption::AppClosing,
        };

        for (const auto interruption : interruptions) {
            auto checkpoint = validCheckpoint(QStringLiteral("/tmp/x.nc"));
            checkpoint.interruption = interruption;

            QString error;
            QVERIFY2(QtGrbl::saveJobCheckpoint(path, checkpoint, &error),
                     qPrintable(error));

            QtGrbl::JobCheckpoint loaded;
            QVERIFY2(QtGrbl::loadJobCheckpoint(path, &loaded, &error), qPrintable(error));

            QCOMPARE(loaded.state, checkpoint.state);
            QVERIFY(loaded.interruption.has_value());
            QCOMPARE(loaded.interruption.value(), interruption);
            QCOMPARE(loaded.reason, checkpoint.reason);
            QCOMPARE(loaded.startedAt.toSecsSinceEpoch(), checkpoint.startedAt.toSecsSinceEpoch());
            QCOMPARE(loaded.updatedAt.toSecsSinceEpoch(), checkpoint.updatedAt.toSecsSinceEpoch());
            QCOMPARE(loaded.modified.toSecsSinceEpoch(), checkpoint.modified.toSecsSinceEpoch());
            QCOMPARE(loaded.path, checkpoint.path);
            QCOMPARE(loaded.size, checkpoint.size);
            QCOMPARE(loaded.sha256, checkpoint.sha256);
            QCOMPARE(loaded.dialectId, checkpoint.dialectId);
            QCOMPARE(loaded.startLine, checkpoint.startLine);
            QCOMPARE(loaded.sourceLines, checkpoint.sourceLines);
            QCOMPARE(loaded.ackedLine, checkpoint.ackedLine);
            QCOMPARE(loaded.resumeLine, checkpoint.resumeLine);
            QCOMPARE(loaded.coordinateSystem, checkpoint.coordinateSystem);
            QCOMPARE(loaded.wcsOffset, checkpoint.wcsOffset);
            QCOMPARE(loaded.g92, checkpoint.g92);
            QCOMPARE(loaded.tlo, checkpoint.tlo);
            QVERIFY(loaded.stopMachine.has_value());
            QCOMPARE(loaded.stopMachine.value(), checkpoint.stopMachine.value());
            QVERIFY(loaded.stopWork.has_value());
            QCOMPARE(loaded.stopWork.value(), checkpoint.stopWork.value());
            QCOMPARE(loaded.stopFrameLine, checkpoint.stopFrameLine);
            QCOMPARE(loaded.homedAtStart, checkpoint.homedAtStart);
            QCOMPARE(loaded.compensated, checkpoint.compensated);
        }
    }

    void roundTripRunning()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto checkpointName = QLatin1StringView("checkpoint.json");
        const QString path = dir.filePath(QString(checkpointName));
        auto checkpoint = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpoint.state = QtGrbl::JobCheckpoint::State::Running;
        checkpoint.interruption = std::nullopt;
        checkpoint.stopMachine = std::nullopt;
        checkpoint.stopWork = std::nullopt;
        checkpoint.stopFrameLine = std::nullopt; // Older files have no key: ackedLine.
        checkpoint.compensated = false;
        checkpoint.coordinateSystem = 591;

        QString error;
        QVERIFY2(QtGrbl::saveJobCheckpoint(path, checkpoint, &error), qPrintable(error));

        QtGrbl::JobCheckpoint loaded;
        QVERIFY2(QtGrbl::loadJobCheckpoint(path, &loaded, &error), qPrintable(error));

        QCOMPARE(loaded.state, checkpoint.state);
        QVERIFY(!loaded.interruption.has_value());
        QVERIFY(!loaded.stopMachine.has_value());
        QVERIFY(!loaded.stopWork.has_value());
        QVERIFY(!loaded.stopFrameLine.has_value());
        QCOMPARE(loaded.compensated, checkpoint.compensated);
        QCOMPARE(loaded.coordinateSystem, checkpoint.coordinateSystem);
    }

    void failedSaveKeepsOld()
    {
#ifdef Q_OS_UNIX
        if (geteuid() == 0)
            QSKIP("Running as root bypasses directory permissions");
#else
        QSKIP("Read-only directories are POSIX-only here");
#endif

        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto checkpointName = QLatin1StringView("checkpoint.json");
        const QString path = dir.filePath(QString(checkpointName));
        auto checkpointA = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpointA.ackedLine = 40;
        auto checkpointB = validCheckpoint(QStringLiteral("/tmp/x.nc"));
        checkpointB.ackedLine = 50;

        QString error;
        QVERIFY2(QtGrbl::saveJobCheckpoint(path, checkpointA, &error), qPrintable(error));

        QVERIFY(QFile::setPermissions(dir.path(),
                                      QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const bool saved = QtGrbl::saveJobCheckpoint(path, checkpointB, &error);
        QVERIFY(QFile::setPermissions(dir.path(),
                                      QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                          | QFileDevice::ExeOwner));
        QVERIFY(!saved);

        QtGrbl::JobCheckpoint loaded;
        QVERIFY2(QtGrbl::loadJobCheckpoint(path, &loaded, &error), qPrintable(error));
        QCOMPARE(loaded.ackedLine, 40);
    }

    void saveRefusesInvalid()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto relativePath = QLatin1StringView("relative.nc");
        constexpr auto checkpointName = QLatin1StringView("c.json");
        const QString outputPath = dir.filePath(QString(checkpointName));
        auto checkpoint = validCheckpoint(QString(relativePath));
        QString error;

        QVERIFY(!QtGrbl::saveJobCheckpoint(outputPath, checkpoint, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!QFile::exists(outputPath));
    }

    void removeExisting()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto checkpointName = QLatin1StringView("checkpoint.json");
        constexpr auto contents = QLatin1StringView("checkpoint");
        const QString path = dir.filePath(QString(checkpointName));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write(contents.data(), static_cast<qint64>(contents.size()))
                == static_cast<qint64>(contents.size()));
        file.close();

        QString error;
        QVERIFY(QtGrbl::removeJobCheckpoint(path, &error));
        QVERIFY(!QFile::exists(path));
    }

    void removeMissing()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto checkpointName = QLatin1StringView("missing.json");
        const QString path = dir.filePath(QString(checkpointName));
        QString error;

        QVERIFY(QtGrbl::removeJobCheckpoint(path, &error));
        QVERIFY(!QFile::exists(path));
    }

    void sha256Known()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto fileName = QLatin1StringView("abc.txt");
        constexpr auto contents = QLatin1StringView("abc");
        constexpr auto abcHash = QLatin1StringView(
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        constexpr auto emptyHash = QLatin1StringView(
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        const QString path = dir.filePath(QString(fileName));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write(contents.data(), static_cast<qint64>(contents.size()))
                == static_cast<qint64>(contents.size()));
        file.close();

        QCOMPARE(QtGrbl::fileSha256(path),
                 QByteArray(abcHash.data(), static_cast<qsizetype>(abcHash.size())));

        QFile emptyFile(dir.filePath(QStringLiteral("empty.txt")));
        QVERIFY(emptyFile.open(QIODevice::WriteOnly));
        emptyFile.close();
        QCOMPARE(QtGrbl::fileSha256(emptyFile.fileName()),
                 QByteArray(emptyHash.data(), static_cast<qsizetype>(emptyHash.size())));
    }

    void sha256Large()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto fileName = QLatin1StringView("large.bin");
        const QString path = dir.filePath(QString(fileName));
        QByteArray data(200 * 1024, Qt::Uninitialized);
        for (int i = 0; i < data.size(); ++i)
            data[i] = static_cast<char>(i * 7 % 251);

        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), static_cast<qint64>(data.size()));
        file.close();

        const QByteArray expected =
            QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
        const QByteArray firstHash = QtGrbl::fileSha256(path);
        QCOMPARE(firstHash, expected);

        data[0] = static_cast<char>(data[0] ^ 1);
        QFile rewritten(path);
        QVERIFY(rewritten.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(rewritten.write(data), static_cast<qint64>(data.size()));
        rewritten.close();
        QVERIFY(QtGrbl::fileSha256(path) != firstHash);
    }

    void sha256Missing()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto fileName = QLatin1StringView("missing.bin");
        const QString path = dir.filePath(QString(fileName));
        QVERIFY(QtGrbl::fileSha256(path).isEmpty());
    }

    void sha256Cancel()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto fileName = QLatin1StringView("cancel.bin");
        constexpr auto contents = QLatin1StringView("abc");
        const QString path = dir.filePath(QString(fileName));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write(contents.data(), static_cast<qint64>(contents.size()))
                == static_cast<qint64>(contents.size()));
        file.close();

        std::atomic_bool cancel{ true };
        QVERIFY(QtGrbl::fileSha256(path, &cancel).isEmpty());
    }

    void sha256Fifo()
    {
#ifdef Q_OS_LINUX
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        constexpr auto fileName = QLatin1StringView("fifo.bin");
        const QString path = dir.filePath(QString(fileName));
        QCOMPARE(mkfifo(path.toLocal8Bit().constData(), 0600), 0);

        QElapsedTimer timer;
        timer.start();
        const QByteArray hash = QtGrbl::fileSha256(path);
        QVERIFY(hash.isEmpty());
        QVERIFY(timer.elapsed() < 2000);
#else
        QSKIP("FIFOs are Linux-only here");
#endif
    }
};

QTEST_GUILESS_MAIN(TestCheckpoint)
#include "test_checkpoint.moc"
