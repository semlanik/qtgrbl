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

#include "optionfields.h"
#include "pcbjob.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

#include <cstdio>

// Gerber and Excellon files to G-code without the app (design 6.9).
namespace {

enum ExitCode { Done = 0, Failed = 1, Warned = 2 };

void say(std::FILE *stream, const QString &line)
{
    std::fprintf(stream, "%s\n", qPrintable(line));
}

int fail(const QString &message)
{
    say(stderr, QStringLiteral("qtgrbl-pcb: ") + message);
    return Failed;
}

QString describe(const PcbCam::Diagnostic &diagnostic)
{
    QString line;
    if (!diagnostic.file.isEmpty()) {
        line += diagnostic.file;
        if (diagnostic.line > 0)
            line += u':' + QString::number(diagnostic.line);
        line += QLatin1StringView(": ");
    }
    line += diagnostic.severity == PcbCam::Diagnostic::Severity::Error
        ? QLatin1StringView("error: ")
        : QLatin1StringView("warning: ");
    line += diagnostic.message;
    if (diagnostic.at) {
        line += QStringLiteral(" [X%1 Y%2]")
                    .arg(diagnostic.at->x(), 0, 'f', 3)
                    .arg(diagnostic.at->y(), 0, 'f', 3);
    }
    return line;
}

// Nothing is written unless every file can be; each one is replaced whole or not at all.
int save(const QList<PcbCam::OutputFile> &files, const QString &folder, bool force)
{
    const QDir target(folder);
    if (!force) {
        bool taken = false;
        for (const PcbCam::OutputFile &file : files) {
            if (QFileInfo::exists(target.filePath(file.name))) {
                taken = true;
                fail(QStringLiteral("%1 exists already (--force replaces it)")
                         .arg(target.filePath(file.name)));
            }
        }
        if (taken)
            return Failed;
    }
    if (!QDir().mkpath(folder))
        return fail(QStringLiteral("cannot make the folder %1").arg(folder));
    for (const PcbCam::OutputFile &file : files) {
        const QString path = target.filePath(file.name);
        QSaveFile output(path);
        if (!output.open(QIODevice::WriteOnly) || output.write(file.gcode) != file.gcode.size()
            || !output.commit()) {
            return fail(QStringLiteral("cannot write %1: %2").arg(path, output.errorString()));
        }
        say(stdout, path);
    }
    return Done;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("qtgrbl-pcb"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Converts the Gerber and Excellon files of a circuit board to G-code "
                       "for GRBL 1.1: isolation, drilling and outline."));
    const QCommandLineOption help = parser.addHelpOption();
    parser.addOption({ "copper", "Copper layer (Gerber).", "file" });
    parser.addOption({ "outline", "Board outline (Gerber).", "file" });
    parser.addOption({ "drill", "Drill file (Excellon); may be given several times.", "file" });
    parser.addOption({ "back", "The copper is the back: mirror the board left to right." });
    parser.addOption({ "output", "Folder for the G-code files.", "folder" });
    parser.addOption({ "force", "Replace existing files." });
    parser.addOption({ "strict", "Exit with 2 when there are warnings." });
    PcbCam::Options options;
    for (const PcbCam::OptionField &field : PcbCam::optionFields()) {
        parser.addOption({ field.key, field.help, "number", QString::number(field.get(options)) });
    }

    if (!parser.parse(app.arguments()))
        return fail(parser.errorText());
    if (parser.isSet(help))
        parser.showHelp(Done);
    if (!parser.positionalArguments().isEmpty())
        return fail(QStringLiteral("unexpected argument %1")
                        .arg(parser.positionalArguments().first()));
    for (const char *needed : { "copper", "output" }) {
        if (parser.value(needed).isEmpty())
            return fail(QStringLiteral("--%1 is missing (see --help)")
                            .arg(QLatin1StringView(needed)));
    }

    for (const PcbCam::OptionField &field : PcbCam::optionFields()) {
        if (!parser.isSet(field.key))
            continue;
        const QString text = parser.value(field.key);
        bool valid = false;
        const double value = field.whole ? text.toInt(&valid) : text.toDouble(&valid);
        if (!valid) {
            return fail(QStringLiteral("--%1 needs a %2")
                            .arg(QLatin1StringView(field.key),
                                 field.whole ? QLatin1StringView("whole number")
                                             : QLatin1StringView("number")));
        }
        field.set(options, value);
    }

    PcbCam::Sources sources;
    sources.copper = parser.value("copper");
    sources.outline = parser.value("outline");
    sources.drills = parser.values("drill");
    sources.side = parser.isSet("back") ? PcbCam::Side::Back : PcbCam::Side::Front;

    const PcbCam::Result result = PcbCam::generate(sources, options, nullptr);
    for (const PcbCam::Diagnostic &diagnostic : result.diagnostics)
        say(stderr, describe(diagnostic));
    if (result.files.isEmpty())
        return Failed;
    const int saved = save(result.files, parser.value("output"), parser.isSet("force"));
    if (saved != Done)
        return saved;
    return parser.isSet("strict") && !result.diagnostics.isEmpty() ? Warned : Done;
}
