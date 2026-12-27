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

#pragma once

#include "pcbjob.h"
#include "toolkit.h"

#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSizeF>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration>

#include <atomic>
#include <memory>

namespace QtGrbl {

// The PCB import dialog's side of PcbCam (design 2026-12-26 6.8): the chosen Gerber and drill
// files, the tools of the toolkit, the options (kept in the settings file) and the G-code made of
// them. The numbers of a cut come from the chosen tools only: without one there are no files. Every change
// converts again in a worker thread after a short pause; only the newest run's result is
// shown. Nothing here talks to the machine.
class PcbImportController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString copper READ copper WRITE setCopper NOTIFY sourcesChanged)
    Q_PROPERTY(QString outline READ outline WRITE setOutline NOTIFY sourcesChanged)
    Q_PROPERTY(QStringList drills READ drills WRITE setDrills NOTIFY sourcesChanged)
    Q_PROPERTY(bool back READ back WRITE setBack NOTIFY sourcesChanged)
    // Numbers by the keys of PcbCam::optionFields(), except the ones the tools give.
    Q_PROPERTY(QVariantMap options READ options NOTIFY optionsChanged)
    Q_PROPERTY(QtGrbl::Toolkit *toolkit READ toolkit WRITE setToolkit NOTIFY toolkitChanged)
    // { selected: id or "", summary, choices: [{ id, name }] }; the isolation's summary ends with
    // the width of the cut.
    Q_PROPERTY(QVariantMap isolationTool READ isolationTool NOTIFY toolsChanged)
    Q_PROPERTY(QVariantMap outlineTool READ outlineTool NOTIFY toolsChanged)
    // The same with hole, one per hole size of the last run, rising.
    Q_PROPERTY(QVariantList drillTools READ drillTools NOTIFY toolsChanged)
    // Converting, or about to; the result shown is still the earlier one.
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    // There are files, and they are of the current choices.
    Q_PROPERTY(bool ready READ ready NOTIFY runningChanged)
    // { name, lines, width, height } each.
    Q_PROPERTY(QVariantList files READ files NOTIFY resultChanged)
    // { error, text } each, errors first.
    Q_PROPERTY(QVariantList diagnostics READ diagnostics NOTIFY resultChanged)
    Q_PROPERTY(QSizeF boardSize READ boardSize NOTIFY resultChanged)
    // The paths written by the last save(); empty once the result changes.
    Q_PROPERTY(QStringList savedFiles READ savedFiles NOTIFY savedChanged)
    Q_PROPERTY(QString saveError READ saveError NOTIFY savedChanged)
    // gcode/ beside the copper file.
    Q_PROPERTY(QUrl defaultFolder READ defaultFolder NOTIFY sourcesChanged)
public:
    // An empty settingsPath is the application's own settings file, no toolkit its own toolkit.
    explicit PcbImportController(QObject *parent = nullptr, const QString &settingsPath = { },
                                 Toolkit *toolkit = nullptr);
    ~PcbImportController() override;

    // Takes one Gerber file as what its FileFunction says (copper if it says nothing) and
    // finds the board's other files beside it.
    Q_INVOKABLE void chooseGerber(const QUrl &file);
    // For QML: the path of a chosen file.
    Q_INVOKABLE static QString localPath(const QUrl &file) { return file.toLocalFile(); }
    Q_INVOKABLE void addDrills(const QList<QUrl> &files);
    Q_INVOKABLE void setOption(const QString &key, double value);
    // Not the tools.
    Q_INVOKABLE void resetOptions();
    // hole: for Drilling, as drillTools has it. A tool that does not suit the use is refused.
    Q_INVOKABLE void selectTool(QtGrbl::Toolkit::Use use, const QString &id, double hole = 0);
    // Converts, as the dialog opens; tools are selected anew where none is.
    Q_INVOKABLE void activate();
    // Stops the run, as the dialog closes; its result is dropped.
    Q_INVOKABLE void cancel();
    // The names save(folder) would replace.
    Q_INVOKABLE QStringList existingFiles(const QUrl &folder) const;
    // Writes every file, or none when some exist and replace is not set.
    Q_INVOKABLE bool save(const QUrl &folder, bool replace);

    QString copper() const { return m_sources.copper; }
    void setCopper(const QString &path);
    QString outline() const { return m_sources.outline; }
    void setOutline(const QString &path);
    QStringList drills() const { return m_sources.drills; }
    void setDrills(const QStringList &paths);
    bool back() const { return m_sources.side == PcbCam::Side::Back; }
    void setBack(bool back);
    QVariantMap options() const;
    Toolkit *toolkit() const { return m_toolkit; }
    void setToolkit(Toolkit *toolkit);
    QVariantMap isolationTool() const;
    QVariantMap outlineTool() const;
    QVariantList drillTools() const;
    bool running() const { return m_running; }
    bool ready() const { return !m_running && !m_stale && !m_result.files.isEmpty(); }
    QVariantList files() const;
    QVariantList diagnostics() const;
    QSizeF boardSize() const { return m_result.board.size(); }
    QStringList savedFiles() const { return m_savedFiles; }
    QString saveError() const { return m_saveError; }
    QUrl defaultFolder() const;
    const PcbCam::Result &result() const { return m_result; } // for the preview

signals:
    void sourcesChanged();
    void optionsChanged();
    void toolkitChanged();
    void toolsChanged();
    void runningChanged();
    void resultChanged();
    void savedChanged();

private:
    struct Selection
    {
        QString id;
        // The tool is gone or no longer suits: nothing takes its place unasked.
        bool lost = false;
    };
    struct Job;
    struct Outcome;
    static Outcome run(const Job &job, const std::atomic_bool *cancel);
    static PcbCam::Diagnostic missingTool(const QString &operation, bool noneSuits);
    Job makeJob() const;

    void connectToolkit();
    void toolsEdited();
    void openSelections(); // makes the start selection where none is
    void storeSelection(const QString &key, const QString &id);
    QString storedSelection(const QString &key) const;
    QVariantMap describe(Toolkit::Use use, const QString &id) const;
    PcbCam::IsolationOptions isolationOptions(const Tool &tool) const;
    void setSources(const PcbCam::Sources &sources);
    void invalidate(); // the result is of an earlier state: convert again
    void start();
    void finish(const Outcome &outcome);
    void setSaved(const QStringList &files, const QString &error);
    QString settingsFile() const;

    PcbCam::Sources m_sources;
    PcbCam::Options m_options; // without the tools' numbers
    QPointer<Toolkit> m_toolkit;
    Selection m_isolation;
    Selection m_outline;
    QMap<QString, Selection> m_drills; // by sizeName()
    QList<double> m_holes; // of the last run
    PcbCam::Result m_result;
    QStringList m_savedFiles;
    QString m_saveError;
    QString m_settingsPath;
    bool m_running = false; // a run is under way or about to start
    bool m_stale = true;
    bool m_active = false;
    quint64 m_generation = 0;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QTimer m_delay;
    QThreadPool m_pool; // last: its threads use the members above
};

} // namespace QtGrbl
