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
#include <cmath>
#include <utility>

namespace QtGrbl {
namespace {

constexpr QLatin1StringView SettingsGroup("pcbImport/");
constexpr QLatin1StringView ToolsGroup("pcbImportTools/");
constexpr QLatin1StringView IsolationKey("isolation");
constexpr QLatin1StringView OutlineKey("outline");
constexpr QLatin1StringView DrillKey("drill-"); // and the size
constexpr double WidestIsolation = 5; // mm, as PcbCam::validate() has it
constexpr double SameSize = 1e-9;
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

// These come from the tools.
bool isToolOption(QLatin1StringView key)
{
    return key == QLatin1StringView("tip") || key == QLatin1StringView("angle")
        || key == QLatin1StringView("cutter");
}

// "0.65", as in the names of the drill files.
QString sizeName(double value)
{
    QString text = QString::number(value, 'f', 4);
    while (text.endsWith(u'0'))
        text.chop(1);
    if (text.endsWith(u'.'))
        text.chop(1);
    return text;
}

const Tool *findTool(const QList<Tool> &tools, const QString &id)
{
    const auto tool = std::find_if(tools.begin(), tools.end(),
                                   [&](const Tool &known) { return known.id == id; });
    return id.isEmpty() || tool == tools.end() ? nullptr : &*tool;
}

// The closest diameter, of two equally close the larger; then a drill before an end mill, then the
// longer cutting length. V-bits only among themselves.
QString startDrill(double hole, const QList<Tool> &tools, double depth)
{
    const auto better = [&](const Tool &a, const Tool &b) {
        if ((a.type == ToolType::VBit) != (b.type == ToolType::VBit))
            return b.type == ToolType::VBit;
        const double diameterA = drilledDiameter(a, depth);
        const double diameterB = drilledDiameter(b, depth);
        const double awayA = std::abs(diameterA - hole);
        const double awayB = std::abs(diameterB - hole);
        if (std::abs(awayA - awayB) > SameSize)
            return awayA < awayB;
        if (std::abs(diameterA - diameterB) > SameSize)
            return diameterA > diameterB;
        if (a.type != b.type)
            return a.type == ToolType::Drill;
        return cuttingLength(a) > cuttingLength(b);
    };
    const Tool *best = nullptr;
    for (const Tool &tool : tools) {
        if (!best || better(tool, *best))
            best = &tool;
    }
    return best ? best->id : QString();
}

} // namespace

// What a run needs, copied for the worker.
struct PcbImportController::Job
{
    PcbCam::Sources sources;
    PcbCam::Options options; // with the numbers of the milling tools
    QList<PcbCam::Diagnostic> problems; // of the milling tools: no files then
    QList<Tool> drilling;
    QMap<QString, Selection> drills;
    QMap<QString, QString> stored; // the drills used last, by sizeName()
};

struct PcbImportController::Outcome
{
    PcbCam::Result result;
    QList<double> holes;
    QMap<QString, Selection> drills;
};

PcbImportController::PcbImportController(QObject *parent, const QString &settingsPath,
                                         Toolkit *toolkit)
    : QObject(parent), m_toolkit(toolkit ? toolkit : Toolkit::instance()),
      m_settingsPath(settingsPath)
{
    m_pool.setMaxThreadCount(1);
    m_delay.setSingleShot(true);
    m_delay.setInterval(DelayMs);
    connect(&m_delay, &QTimer::timeout, this, &PcbImportController::start);

    const QSettings settings(settingsFile(), QSettings::IniFormat);
    for (const PcbCam::OptionField &field : PcbCam::optionFields()) {
        if (isToolOption(QLatin1StringView(field.key)))
            continue;
        bool valid = false;
        const double value = settings.value(SettingsGroup + QLatin1StringView(field.key))
                                 .toDouble(&valid);
        if (valid)
            field.set(m_options, value);
    }
    connectToolkit();
    openSelections();
    // The messages of the last run are in the old language.
    connect(GrblLanguage::instance(), &GrblLanguage::languageChanged, this, [this] {
        emit toolsChanged();
        invalidate();
    });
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
    for (const PcbCam::OptionField &field : PcbCam::optionFields()) {
        if (!isToolOption(QLatin1StringView(field.key)))
            values.insert(QLatin1StringView(field.key), field.get(m_options));
    }
    return values;
}

void PcbImportController::setOption(const QString &key, double value)
{
    for (const PcbCam::OptionField &field : PcbCam::optionFields()) {
        if (key != QLatin1StringView(field.key) || isToolOption(QLatin1StringView(field.key)))
            continue;
        const double before = field.get(m_options);
        field.set(m_options, value);
        if (field.get(m_options) == before)
            return;
        QSettings(settingsFile(), QSettings::IniFormat)
            .setValue(SettingsGroup + key, field.get(m_options));
        emit optionsChanged();
        if (key == QLatin1StringView("depth"))
            emit toolsChanged(); // the width of the cut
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
    emit toolsChanged();
    invalidate();
}

void PcbImportController::setToolkit(Toolkit *toolkit)
{
    if (toolkit == m_toolkit)
        return;
    if (m_toolkit)
        disconnect(m_toolkit, nullptr, this, nullptr);
    m_toolkit = toolkit;
    connectToolkit();
    m_isolation = { };
    m_outline = { };
    m_drills.clear();
    openSelections();
    emit toolkitChanged();
    emit toolsChanged();
    invalidate();
}

void PcbImportController::connectToolkit()
{
    if (m_toolkit)
        connect(m_toolkit, &Toolkit::changed, this, &PcbImportController::toolsEdited);
}

void PcbImportController::toolsEdited()
{
    const auto check = [this](Selection &selection, Toolkit::Use use) {
        if (!selection.id.isEmpty() && !findTool(m_toolkit->suitable(use), selection.id))
            selection = { { }, true };
    };
    check(m_isolation, Toolkit::Use::Isolation);
    check(m_outline, Toolkit::Use::Outline);
    for (Selection &selection : m_drills)
        check(selection, Toolkit::Use::Drilling);
    openSelections();
    emit toolsChanged();
    invalidate();
}

// The drills follow in the run: it finds the sizes.
void PcbImportController::openSelections()
{
    if (!m_toolkit)
        return;
    const auto open = [this](Selection &selection, Toolkit::Use use, const QString &key) {
        if (selection.lost || !selection.id.isEmpty())
            return;
        const QList<Tool> tools = m_toolkit->suitable(use);
        if (const Tool *stored = findTool(tools, storedSelection(key)))
            selection.id = stored->id;
        else if (tools.size() == 1)
            selection.id = tools.first().id;
    };
    open(m_isolation, Toolkit::Use::Isolation, IsolationKey);
    open(m_outline, Toolkit::Use::Outline, OutlineKey);
}

QString PcbImportController::storedSelection(const QString &key) const
{
    return QSettings(settingsFile(), QSettings::IniFormat).value(ToolsGroup + key).toString();
}

void PcbImportController::storeSelection(const QString &key, const QString &id)
{
    if (!id.isEmpty())
        QSettings(settingsFile(), QSettings::IniFormat).setValue(ToolsGroup + key, id);
}

void PcbImportController::selectTool(Toolkit::Use use, const QString &id, double hole)
{
    if (!m_toolkit || !findTool(m_toolkit->suitable(use), id)) {
        qWarning("PcbImportController: no suitable tool %s", qPrintable(id));
        return;
    }
    switch (use) {
    case Toolkit::Use::Isolation:
        m_isolation = { id };
        storeSelection(IsolationKey, id);
        break;
    case Toolkit::Use::Outline:
        m_outline = { id };
        storeSelection(OutlineKey, id);
        break;
    case Toolkit::Use::Drilling:
        m_drills.insert(sizeName(hole), { id });
        storeSelection(DrillKey + sizeName(hole), id);
        break;
    }
    emit toolsChanged();
    invalidate();
}

QVariantMap PcbImportController::describe(Toolkit::Use use, const QString &id) const
{
    const QList<Tool> tools = m_toolkit ? m_toolkit->suitable(use) : QList<Tool>();
    QVariantList choices;
    for (const Tool &tool : tools) {
        choices.append(QVariantMap{
            { "id",   tool.id   },
            { "name", tool.name }
        });
    }
    const Tool *selected = findTool(tools, id);
    return {
        { "selected", selected ? id : QString()                     },
        { "summary",  selected ? toolSummary(*selected) : QString() },
        { "choices",  choices                                       }
    };
}

QVariantMap PcbImportController::isolationTool() const
{
    QVariantMap description = describe(Toolkit::Use::Isolation, m_isolation.id);
    if (const auto tool = m_toolkit ? m_toolkit->find(m_isolation.id) : std::nullopt) {
        const double width = PcbCam::cutWidth(isolationOptions(*tool));
        description["summary"] = tr("%1 · cut width %2 mm")
                                     .arg(description.value("summary").toString(),
                                          QString::number(width, 'f', 3));
    }
    return description;
}

QVariantMap PcbImportController::outlineTool() const
{
    return describe(Toolkit::Use::Outline, m_outline.id);
}

QVariantList PcbImportController::drillTools() const
{
    QVariantList list;
    for (const double hole : m_holes) {
        QVariantMap description = describe(Toolkit::Use::Drilling,
                                           m_drills.value(sizeName(hole)).id);
        description.insert("hole", hole);
        list.append(description);
    }
    return list;
}

PcbCam::IsolationOptions PcbImportController::isolationOptions(const Tool &tool) const
{
    PcbCam::IsolationOptions options = m_options.isolation;
    const bool vbit = tool.type == ToolType::VBit;
    options.tipDiameter = tool.values.value(vbit ? ToolCode::Tip : ToolCode::Diameter);
    options.angle = vbit ? tool.values.value(ToolCode::Angle) : 0; // 0: a straight cutter
    options.cuttingLength = cuttingLength(tool);
    return options;
}

void PcbImportController::activate()
{
    m_active = true;
    m_isolation.lost = false;
    m_outline.lost = false;
    for (Selection &selection : m_drills)
        selection.lost = false;
    openSelections();
    emit toolsChanged();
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
        m_holes.clear();
        emit toolsChanged();
        emit resultChanged();
    }
    emit runningChanged();
}

// In the worker. One run finds the hole sizes, gives them tools and converts, so that no state in
// between is shown.
PcbImportController::Outcome PcbImportController::run(const Job &job,
                                                      const std::atomic_bool *cancel)
{
    PcbCam::Options options = job.options;
    QList<PcbCam::Diagnostic> problems = job.problems;
    const double depth = options.boardThickness + options.drill.breakthrough;
    Outcome outcome;
    outcome.drills = job.drills;
    outcome.holes = PcbCam::holeSizes(job.sources.drills, cancel);
    for (const double hole : std::as_const(outcome.holes)) {
        const QString size = sizeName(hole);
        Selection &selection = outcome.drills[size];
        if (selection.id.isEmpty() && !selection.lost) {
            const Tool *stored = findTool(job.drilling, job.stored.value(size));
            selection.id = stored ? stored->id : startDrill(hole, job.drilling, depth);
        }
        const Tool *tool = findTool(job.drilling, selection.id);
        if (!tool) {
            problems.append(missingTool(tr("Drilling %1 mm").arg(size), job.drilling.isEmpty()));
            continue;
        }
        PcbCam::DrillTool drill;
        drill.hole = hole;
        drill.diameter = drilledDiameter(*tool, depth);
        drill.cuttingLength = cuttingLength(*tool);
        if (tool->type == ToolType::VBit) {
            drill.description = QStringLiteral("%1 mm, %2 deg")
                                    .arg(sizeName(tool->values.value(ToolCode::Tip)),
                                         sizeName(tool->values.value(ToolCode::Angle)));
        }
        options.drill.tools.append(drill);
    }
    // The copper and the holes are shown all the same.
    options.previewOnly = !problems.isEmpty();
    outcome.result = PcbCam::generate(job.sources, options, cancel);
    outcome.result.diagnostics = problems + outcome.result.diagnostics;
    return outcome;
}

PcbCam::Diagnostic PcbImportController::missingTool(const QString &operation, bool noneSuits)
{
    PcbCam::Diagnostic diagnostic;
    diagnostic.severity = PcbCam::Diagnostic::Severity::Error;
    diagnostic.message = (noneSuits ? tr("%1: the toolkit has no suitable tool.")
                                    : tr("%1: no tool is selected."))
                             .arg(operation);
    return diagnostic;
}

PcbImportController::Job PcbImportController::makeJob() const
{
    Job job;
    job.sources = m_sources;
    job.options = m_options;
    job.drills = m_drills;
    const auto suitable = [this](Toolkit::Use use) {
        return m_toolkit ? m_toolkit->suitable(use) : QList<Tool>();
    };
    job.drilling = suitable(Toolkit::Use::Drilling);

    const QList<Tool> isolating = suitable(Toolkit::Use::Isolation);
    if (const Tool *tool = findTool(isolating, m_isolation.id)) {
        job.options.isolation = isolationOptions(*tool);
        if (PcbCam::cutWidth(job.options.isolation) > WidestIsolation + SameSize) {
            PcbCam::Diagnostic diagnostic;
            diagnostic.severity = PcbCam::Diagnostic::Severity::Error;
            diagnostic.message = tr("Isolation: %1 cuts wider than %2 mm at this depth.")
                                     .arg(tool->name)
                                     .arg(WidestIsolation);
            job.problems.append(diagnostic);
        }
    } else {
        job.problems.append(missingTool(tr("Isolation"), isolating.isEmpty()));
    }
    if (!m_sources.outline.isEmpty()) {
        const QList<Tool> cutting = suitable(Toolkit::Use::Outline);
        if (const Tool *tool = findTool(cutting, m_outline.id)) {
            job.options.outline.cutter = tool->values.value(ToolCode::Diameter);
            job.options.outline.cuttingLength = cuttingLength(*tool);
        } else {
            job.problems.append(missingTool(tr("Outline"), cutting.isEmpty()));
        }
    }

    QSettings settings(settingsFile(), QSettings::IniFormat);
    settings.beginGroup(ToolsGroup.chopped(1));
    for (const QString &key : settings.childKeys()) {
        if (key.startsWith(DrillKey))
            job.stored.insert(key.mid(DrillKey.size()), settings.value(key).toString());
    }
    return job;
}

void PcbImportController::start()
{
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_pool.start([this, cancel = m_cancel, generation = m_generation, job = makeJob()] {
        Outcome outcome = run(job, cancel.get());
        if (cancel->load(std::memory_order_relaxed))
            return;
        // Queued: a newer run may have started when this arrives.
        QMetaObject::invokeMethod(
            this,
            [this, generation, outcome = std::move(outcome)] {
                if (generation == m_generation)
                    finish(outcome);
            },
            Qt::QueuedConnection);
    });
}

void PcbImportController::finish(const Outcome &outcome)
{
    m_result = outcome.result;
    m_holes = outcome.holes;
    m_drills = outcome.drills;
    m_running = false;
    m_stale = false;
    emit toolsChanged();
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
    // Used now, so the same tools are selected next time.
    storeSelection(IsolationKey, m_isolation.id);
    if (!m_sources.outline.isEmpty())
        storeSelection(OutlineKey, m_outline.id);
    for (const double hole : std::as_const(m_holes))
        storeSelection(DrillKey + sizeName(hole), m_drills.value(sizeName(hole)).id);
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
