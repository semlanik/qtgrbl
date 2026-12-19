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

#include "grblconsole.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace QtGrbl;
using namespace Qt::StringLiterals;

class ConsoleTest : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        GrblConsole::instance()->clear();
        GrblConsole::instance()->setNoStatus(true);
    }

    // Sent lines are marked ">", received ones "<", status polls and reports
    // (as the backend classifies them) included only when shown.
    void serializesRecordsInOrder()
    {
        auto *console = GrblConsole::instance();
        console->setNoStatus(true);
        console->writeCommand("G0 X1\n", false);
        console->writeCommand("?", true);
        console->writeResponse("<Idle|MPos:0.000,0.000,0.000>", true);
        console->writeResponse("ok\r\n", false);
        console->setNoStatus(false);
        console->writeResponse("<Run|MPos:1.000,0.000,0.000>", true);

        const auto lines = QString::fromUtf8(console->serialize()).split(u'\n');
        QCOMPARE(lines.size(), 4); // trailing newline
        QVERIFY(lines.last().isEmpty());
        static const QRegularExpression stamp(
                uR"(^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} )"_s);
        for (int i = 0; i < 3; ++i)
            QVERIFY2(stamp.match(lines[i]).hasMatch(), qPrintable(lines[i]));
        QVERIFY(lines[0].endsWith(u" > G0 X1"_s));
        QVERIFY(lines[1].endsWith(u" < ok"_s));
        QVERIFY(lines[2].endsWith(u" < <Run|MPos:1.000,0.000,0.000>"_s));
    }

    // Realtime bytes and stray CRs are escaped, so each record stays one line.
    void escapesControlBytes()
    {
        auto *console = GrblConsole::instance();
        console->writeCommand(QByteArray(1, '\x18'), false);
        console->writeCommand(QByteArray(1, '\x85'), false);
        console->writeResponse("ok\rok\r\n", false);

        const auto lines = QString::fromUtf8(console->serialize()).split(u'\n');
        QCOMPARE(lines.size(), 4);
        QVERIFY2(lines[0].endsWith(u" > \\x18"_s), qPrintable(lines[0]));
        QVERIFY2(lines[1].endsWith(u" > \\x85"_s), qPrintable(lines[1]));
        QVERIFY2(lines[2].endsWith(u" < ok\\x0Dok"_s), qPrintable(lines[2]));
    }

    // The app's notes are translated text: kept as written, and saved as UTF-8.
    void notesKeepTranslatedText()
    {
        auto *console = GrblConsole::instance();
        const auto note = u"Контроллер сообщает grblHAL"_s;
        console->writeNote(note);
        QCOMPARE(console->index(0).data(GrblConsole::LogRole).toString(), note);
        QCOMPARE(console->index(0).data(GrblConsole::TypeRole).toInt(),
                 int(GrblConsoleRecord::Response));
        QVERIFY(QString::fromUtf8(console->serialize()).trimmed().endsWith(u" < "_s + note));
    }

    // Latin-1 letters of a note (German umlauts) are text, written as UTF-8; the same code
    // points received from the controller are bytes, written as \xNN. A note's control
    // characters stay escaped: one record per line.
    void notesWriteLatin1LettersAsUtf8()
    {
        auto *console = GrblConsole::instance();
        console->writeNote(u"Grbl prüft: Maß\x85 ok"_s);
        console->writeResponse("Ma\xDF", false);
        const auto lines = QString::fromUtf8(console->serialize()).split(u'\n');
        QVERIFY(lines.size() >= 2);
        QVERIFY2(lines[0].endsWith(u" < Grbl prüft: Maß\\x85 ok"_s), qPrintable(lines[0]));
        QVERIFY2(lines[1].endsWith(u" < Ma\\xDF"_s), qPrintable(lines[1]));
    }

    // The saved log marks the status poll as sent and its report as received.
    void savedLogKeepsStatusDirection()
    {
        auto *console = GrblConsole::instance();
        console->setNoStatus(false);
        console->writeCommand("?", true);
        console->writeResponse("<Idle|MPos:0.000,0.000,0.000|FS:0,0>", true);
        console->setNoStatus(true);
        const auto lines = console->serialize().split('\n');
        QVERIFY(lines.size() >= 2);
        QVERIFY(lines[0].endsWith(" > ?"));
        QVERIFY(lines[1].endsWith(" < <Idle|MPos:0.000,0.000,0.000|FS:0,0>"));
    }

    // The QML delegate reads the roles type, timestamp and log.
    void exposesRecordsAsRoles()
    {
        auto *console = GrblConsole::instance();
        QSignalSpy countSpy(console, &GrblConsole::countChanged);
        console->writeCommand("G0 X1\n", false);
        console->writeResponse("ok\r\n", false);
        QCOMPARE(console->rowCount(), 2);
        QCOMPARE(console->count(), 2);
        QCOMPARE(countSpy.count(), 2);

        const auto roles = console->roleNames();
        QCOMPARE(roles.value(GrblConsole::TypeRole), QByteArray("type"));
        QCOMPARE(roles.value(GrblConsole::TimestampRole), QByteArray("timestamp"));
        QCOMPARE(roles.value(GrblConsole::LogRole), QByteArray("log"));

        const auto first = console->index(0);
        QCOMPARE(first.data(GrblConsole::TypeRole).toInt(), int(GrblConsoleRecord::Command));
        QVERIFY(first.data(GrblConsole::TimestampRole).toDateTime().isValid());
        QCOMPARE(first.data(GrblConsole::LogRole).toString(), u"G0 X1\n"_s);
        QCOMPARE(console->index(1).data(GrblConsole::TypeRole).toInt(),
                 int(GrblConsoleRecord::Response));
        QVERIFY(!console->index(2).data(GrblConsole::LogRole).isValid());

        console->clear();
        QCOMPARE(console->rowCount(), 0);
        QCOMPARE(countSpy.count(), 3);
    }

    // The newest 5000 records are kept; the oldest 500 go at once.
    void dropsOldestRecordsAtLimit()
    {
        auto *console = GrblConsole::instance();
        for (int i = 0; i < 5000; ++i)
            console->writeResponse("ok " + QByteArray::number(i), false);
        QCOMPARE(console->rowCount(), 5000);
        QSignalSpy removed(console, &QAbstractItemModel::rowsRemoved);
        console->writeResponse("ok 5000", false);
        QCOMPARE(removed.count(), 1);
        QCOMPARE(removed.first().at(1).toInt(), 0);
        QCOMPARE(removed.first().at(2).toInt(), 499);
        QCOMPARE(console->rowCount(), 4501);
        QCOMPARE(console->index(0).data(GrblConsole::LogRole).toString(), u"ok 500"_s);
        QCOMPARE(console->index(4500).data(GrblConsole::LogRole).toString(), u"ok 5000"_s);
    }

    void emptyConsoleSavesEmptyFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(u"empty.log"_s);
        QVERIFY(GrblConsole::instance()->serialize().isEmpty());
        QVERIFY(GrblConsole::instance()->save(QUrl::fromLocalFile(path)));
        QFile file(path);
        QVERIFY(file.exists());
        QCOMPARE(file.size(), 0);
    }

    void overwritesExistingFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(u"work.log"_s);
        {
            QFile old(path);
            QVERIFY(old.open(QIODevice::WriteOnly));
            old.write("a much longer previous log that must not survive\n");
        }
        GrblConsole::instance()->writeCommand("$X", false);
        QVERIFY(GrblConsole::instance()->save(QUrl::fromLocalFile(path)));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), GrblConsole::instance()->serialize());
    }

    void savesToLocalFile()
    {
        auto *console = GrblConsole::instance();
        console->writeCommand("$X", false);
        console->writeResponse("ok", false);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(u"work.log"_s);
        QVERIFY(console->save(QUrl::fromLocalFile(path)));

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), console->serialize());
    }

    void refusesRemoteAndUnwritableTargets()
    {
        auto *console = GrblConsole::instance();
        console->writeCommand("$X", false);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Only local files"_s));
        QVERIFY(!console->save(QUrl(u"https://example.invalid/work.log"_s)));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Only local files"_s));
        QVERIFY(!console->save(QUrl()));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Unable to save"_s));
        QVERIFY(!console->save(QUrl::fromLocalFile(dir.filePath(u"missing/work.log"_s))));

        // A failed save leaves an existing file as it was: the target here is
        // a directory, which QSaveFile cannot replace.
        const auto target = dir.filePath(u"busy"_s);
        QVERIFY(QDir(dir.path()).mkdir(u"busy"_s));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Unable to save"_s));
        QVERIFY(!console->save(QUrl::fromLocalFile(target)));
        QVERIFY(QFileInfo(target).isDir());
    }

    // A read-only directory: QSaveFile cannot create its temporary file, so
    // the existing log keeps its contents.
    void failedSaveKeepsExistingFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(u"work.log"_s);
        {
            QFile old(path);
            QVERIFY(old.open(QIODevice::WriteOnly));
            old.write("previous\n");
        }
        QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::ExeOwner);
        if (QFileInfo(dir.path()).isWritable()) {
            QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            QSKIP("Running with permissions that ignore a read-only directory");
        }
        GrblConsole::instance()->writeCommand("$X", false);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Unable to save"_s));
        const bool saved = GrblConsole::instance()->save(QUrl::fromLocalFile(path));
        QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QVERIFY(!saved);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("previous\n"));
    }
};

QTEST_GUILESS_MAIN(ConsoleTest)
#include "test_console.moc"
