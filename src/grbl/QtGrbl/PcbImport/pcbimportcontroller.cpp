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

#include "pcbimportcontroller.h"

#include "grbllanguage.h"
#include "optionfields.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>

#include <algorithm>
#include <utility>

namespace QtGrbl {
namespace {

constexpr QLatin1StringView SettingsGroup("pcbImport/");
// Typing a number must not start a run per digit.
constexpr int DelayMs = 200;
// FileFunction is in the first lines; KiCad writes it within 1 KiB.
constexpr qint64 HeaderSize = 16 * 1024;
constexpr int MaximumSiblings = 300;

// The X2 attribute, also as KiCad writes it into X1 and drill files ("G04 #@! TF...",
// "; #@! TF..."). Empty without one.
QString fileFunction(const QString &path)
{
    if (!QFileInfo(path).isFile())
        return { };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return { };
    static const QRegularExpression attribute(QStringLiteral("TF\\.FileFunction,([^*%\\r\\n]+)"));
    return attribute.match(QString::fromLatin1(file.read(HeaderSize))).captured(1);
}

bool isCopper(const QString &function)
{
    return function.startsWith(QLatin1StringView("Copper,"));
}

bool isProfile(const QString &function)
{
    return function.startsWith(QLatin1StringView("Profile"));
}

bool isDrill(const QString &function)
{
    return function.startsWith(QLatin1StringView("Plated,"))
        || function.startsWith(QLatin1StringView("NonPlated,"))
        || function.startsWith(QLatin1StringView("MixedPlating,"));
}

bool isBack(const QString &function)
{
    return function.contains(QLatin1StringView(",Bot"));
}

// How much two file names have in common, in whole parts: "board-F_Cu.gtl" and
// "board-PTH.drl" share "board-", "a-F_Cu.gtl" and "another-PTH.drl" nothing.
qsizetype commonPrefix(const QString &a, const QString &b)
{
    qsizetype length = std::mismatch(a.begin(), a.end(), b.begin(), b.end()).first - a.begin();
    while (length > 0 && a.at(length - 1).isLetterOrNumber())
        --length;
    return length;
}

} // namespace

PcbImportController::PcbImportController(QObject *parent, const QString &settingsPath)
    : QObject(parent), m_settingsPath(settingsPath)
{
    m_pool.setMaxThreadCount(1);
    m_delay.setSingleShot(true);
    m_delay.setInterval(DelayMs);
    connect(&m_delay, &QTimer::timeout, this, &PcbImportController::start);

    const QSettings settings(settingsFile(), QSettings::IniFormat);
    for (const PcbCam::OptionField &field : PcbCam::optionFields()) {
        bool valid = false;
        const double value = settings.value(SettingsGroup + QLatin1StringView(field.key))
                                 .toDouble(&valid);
        if (valid)
            field.set(m_options, value);
    }
}

PcbImportController::~PcbImportController()
{
    if (m_cancel)
        m_cancel->store(true, std::memory_order_relaxed);
    m_pool.clear(); // what has not started
    m_pool.waitForDone();
}

QString PcbImportController::settingsFile() const
{
    return m_settingsPath.isEmpty() ? GrblLanguage::settingsPath() : m_settingsPath;
}

void PcbImportController::chooseGerber(const QUrl &file)
{
    const QString chosen = file.toLocalFile();
    if (chosen.isEmpty())
        return;
    const QString function = fileFunction(chosen);
    if (isDrill(function)) {
        addDrills({ file });
        return;
    }

    PcbCam::Sources sources;
    (isProfile(function) ? sources.outline : sources.copper) = chosen;

    // A folder may hold several boards: the best match of the name decides.
    struct Sibling
    {
        QString path;
        QString function;
        qsizetype match = 0;
    };
    QList<Sibling> siblings;
    const QFileInfo info(chosen);
    const QFileInfoList entries = info.dir().entryInfoList(QDir::Files, QDir::Name);
    for (const QFileInfo &entry :
         entries.first(std::min<qsizetype>(entries.size(), MaximumSiblings))) {
        if (entry == info)
            continue;
        const QString found = fileFunction(entry.filePath());
        if (isCopper(found) || isProfile(found) || isDrill(found)) {
            siblings.append({ entry.filePath(), found,
                              commonPrefix(entry.fileName(), info.fileName()) });
        }
    }
    qsizetype best = 0;
    for (const Sibling &sibling : std::as_const(siblings)) {
        // Copper layers may have more of their names in common ("board-In1", "board-In2").
        if (!isCopper(sibling.function) || isProfile(function))
            best = std::max(best, sibling.match);
    }
    for (const Sibling &sibling : std::as_const(siblings)) {
        if (sibling.match < best)
            continue;
        if (isProfile(sibling.function) && sources.outline.isEmpty())
            sources.outline = sibling.path;
        else if (isDrill(sibling.function))
            sources.drills.append(sibling.path);
        // The front before the back, inner layers never.
        else if (isCopper(sibling.function) && isProfile(function)
                 && (sibling.function.contains(QLatin1StringView(",Top"))
                     || (sources.copper.isEmpty() && isBack(sibling.function))))
            sources.copper = sibling.path;
    }
    if (isBack(fileFunction(sources.copper)))
        sources.side = PcbCam::Side::Back;
    setSources(sources);
}

void PcbImportController::addDrills(const QList<QUrl> &files)
{
    PcbCam::Sources sources = m_sources;
    for (const QUrl &file : files) {
        const QString path = file.toLocalFile();
        if (!path.isEmpty() && !sources.drills.contains(path))
            sources.drills.append(path);
    }
    setSources(sources);
}

void PcbImportController::setCopper(const QString &path)
{
    PcbCam::Sources sources = m_sources;
    sources.copper = path;
    setSources(sources);
}

void PcbImportController::setOutline(const QString &path)
{
    PcbCam::Sources sources = m_sources;
    sources.outline = path;
    setSources(sources);
}

void PcbImportController::setDrills(const QStringList &paths)
{
    PcbCam::Sources sources = m_sources;
    sources.drills = paths;
    setSources(sources);
}

void PcbImportController::setBack(bool back)
{
    PcbCam::Sources sources = m_sources;
    sources.side = back ? PcbCam::Side::Back : PcbCam::Side::Front;
    setSources(sources);
}

void PcbImportController::setSources(const PcbCam::Sources &sources)
{
    if (sources.copper == m_sources.copper && sources.outline == m_sources.outline
        && sources.drills == m_sources.drills && sources.side == m_sources.side) {
        return;
    }
    m_sources = sources;
    emit sourcesChanged();
    invalidate();
}

QVariantMap PcbImportController::options() const
{
    QVariantMap values;
    for (const PcbCam::OptionField &field : PcbCam::optionFields())
        values.insert(QLatin1StringView(field.key), field.get(m_options));
    return values;
}

void PcbImportController::setOption(const QString &key, double value)
{
    for (const PcbCam::OptionField &field : PcbCam::optionFields()) {
        if (key != QLatin1StringView(field.key))
            continue;
        const double before = field.get(m_options);
        field.set(m_options, value);
        if (field.get(m_options) == before)
            return;
        QSettings(settingsFile(), QSettings::IniFormat)
            .setValue(SettingsGroup + key, field.get(m_options));
        emit optionsChanged();
        invalidate();
        return;
    }
    qWarning("PcbImportController: no option %s", qPrintable(key));
}

void PcbImportController::resetOptions()
{
    m_options = { };
    QSettings(settingsFile(), QSettings::IniFormat).remove(SettingsGroup.chopped(1));
    emit optionsChanged();
    invalidate();
}

void PcbImportController::activate()
{
    m_active = true;
    // The files may have been plotted again since.
    invalidate();
}

void PcbImportController::cancel()
{
    m_active = false;
    m_delay.stop();
    ++m_generation;
    if (m_cancel)
        m_cancel->store(true, std::memory_order_relaxed);
    if (std::exchange(m_running, false))
        emit runningChanged();
}

void PcbImportController::invalidate()
{
    ++m_generation;
    if (m_cancel)
        m_cancel->store(true, std::memory_order_relaxed);
    m_stale = true;
    setSaved({ }, { });
    m_running = m_active && !m_sources.copper.isEmpty();
    if (m_running)
        m_delay.start();
    else
        m_delay.stop();
    if (m_sources.copper.isEmpty()
        && !(m_result.board.isNull() && m_result.diagnostics.isEmpty())) {
        m_result = { };
        emit resultChanged();
    }
    emit runningChanged();
}

void PcbImportController::start()
{
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_pool.start([this, cancel = m_cancel, generation = m_generation, sources = m_sources,
                  options = m_options] {
        PcbCam::Result result = PcbCam::generate(sources, options, cancel.get());
        if (cancel->load(std::memory_order_relaxed))
            return;
        // Queued: a newer run may have started when this arrives.
        QMetaObject::invokeMethod(
            this,
            [this, generation, result = std::move(result)] {
                if (generation == m_generation)
                    finish(result);
            },
            Qt::QueuedConnection);
    });
}

void PcbImportController::finish(const PcbCam::Result &result)
{
    m_result = result;
    m_running = false;
    m_stale = false;
    emit resultChanged();
    emit runningChanged();
}

QVariantList PcbImportController::files() const
{
    QVariantList list;
    for (const PcbCam::OutputFile &file : m_result.files) {
        list.append(QVariantMap{
            { "name",   file.name              },
            { "lines",  file.gcode.count('\n') },
            { "width",  file.extents.width()   },
            { "height", file.extents.height()  }
        });
    }
    return list;
}

QVariantList PcbImportController::diagnostics() const
{
    QVariantList errors;
    QVariantList warnings;
    for (const PcbCam::Diagnostic &diagnostic : m_result.diagnostics) {
        QString text = diagnostic.message;
        if (!diagnostic.file.isEmpty()) {
            const QString name = QFileInfo(diagnostic.file).fileName();
            text = diagnostic.line > 0
                ? tr("%1, line %2: %3").arg(name).arg(diagnostic.line).arg(text)
                : tr("%1: %2").arg(name, text);
        }
        if (diagnostic.at) {
            text += tr(" (X%1 Y%2)")
                        .arg(diagnostic.at->x(), 0, 'f', 2)
                        .arg(diagnostic.at->y(), 0, 'f', 2);
        }
        const bool error = diagnostic.severity == PcbCam::Diagnostic::Severity::Error;
        (error ? errors : warnings)
            .append(QVariantMap{
                { "error", error },
                { "text",  text  }
        });
    }
    return errors + warnings;
}

QUrl PcbImportController::defaultFolder() const
{
    if (m_sources.copper.isEmpty())
        return { };
    return QUrl::fromLocalFile(QFileInfo(m_sources.copper).dir().filePath("gcode"));
}

QStringList PcbImportController::existingFiles(const QUrl &folder) const
{
    QStringList names;
    const QString path = folder.toLocalFile();
    if (path.isEmpty())
        return names; // QDir would take the current folder
    const QDir target(path);
    for (const PcbCam::OutputFile &file : m_result.files) {
        if (target.exists(file.name))
            names.append(file.name);
    }
    return names;
}

bool PcbImportController::save(const QUrl &folder, bool replace)
{
    const QString path = folder.toLocalFile();
    if (!ready() || path.isEmpty())
        return false;
    const QStringList existing = existingFiles(folder);
    if (!existing.isEmpty() && !replace) {
        setSaved({ }, tr("Already there: %1").arg(existing.join(", ")));
        return false;
    }
    if (!QDir().mkpath(path)) {
        setSaved({ }, tr("Unable to make the folder %1").arg(path));
        return false;
    }
    QStringList saved;
    for (const PcbCam::OutputFile &file : std::as_const(m_result.files)) {
        QSaveFile output(QDir(path).filePath(file.name));
        if (!output.open(QIODevice::WriteOnly) || output.write(file.gcode) != file.gcode.size()
            || !output.commit()) {
            setSaved(saved,
                     tr("Unable to write %1: %2").arg(output.fileName(), output.errorString()));
            return false;
        }
        saved.append(output.fileName());
    }
    setSaved(saved, { });
    return true;
}

void PcbImportController::setSaved(const QStringList &files, const QString &error)
{
    if (files == m_savedFiles && error == m_saveError)
        return;
    m_savedFiles = files;
    m_saveError = error;
    emit savedChanged();
}

} // namespace QtGrbl
