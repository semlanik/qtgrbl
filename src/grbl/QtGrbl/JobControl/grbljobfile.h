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

#include "../machine/machinetypes.h"
#include "grblgcodestatistics.h"

#include <QAbstractListModel>
#include <QCache>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QList>
#include <QRegularExpression>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QtQmlIntegration>

#include <atomic>
#include <functional>
#include <memory>

namespace QtGrbl {

// The selected G-code file for the job panel and its viewer: statistics and
// the lines, read without holding the file in memory. A scan in a worker
// thread collects the statistics and a sparse index (every IndexStride lines
// or IndexByteStride bytes); rows are read from the file by that index when a
// view asks for them, a few chunks are cached. The file is open only while it
// is scanned or a chunk is read. A file changed since its scan is scanned
// again.
//
// A filter (a regular expression, case-insensitive) is matched against the
// lines as shown, in a second pass in the worker thread that keeps only the
// numbers of matching lines (at most MaximumFilterMatches). Until it ends the
// rows stay as they were; then the rows are the matching lines. A rescan
// applies the filter again.
class GrblJobFile : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the active GrblEngine")
    Q_PROPERTY(QString path READ path NOTIFY pathChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(double scanProgress READ scanProgress NOTIFY scanProgressChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY statisticsChanged)
    Q_PROPERTY(QtGrbl::GCodeStatistics statistics READ statistics NOTIFY statisticsChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(bool filtering READ filtering NOTIFY filteringChanged)
    Q_PROPERTY(double filterProgress READ filterProgress NOTIFY filterProgressChanged)
    Q_PROPERTY(bool filterActive READ filterActive NOTIFY filterResultChanged)
    Q_PROPERTY(bool filterTruncated READ filterTruncated NOTIFY filterResultChanged)
    Q_PROPERTY(QString filterError READ filterError NOTIFY filterErrorChanged)
public:
    // The rules the statistics follow (GRBL 1.1 by default). A scan keeps the rules it
    // started with; setting different ones scans the selected file again.
    void setJobRules(const QtGrbl::JobRules &rules);
    QtGrbl::JobRules jobRules() const { return m_jobRules; }
    enum Roles { LineNumberRole = Qt::UserRole + 1, TextRole };
    static constexpr qsizetype IndexStride = 256;
    // Also add an index entry when a span reaches this many bytes, so chunk()
    // never has to scan past giant lines on the GUI thread.
    static constexpr qint64 IndexByteStride = 256 * 1024;
    // Characters of a line shown; the rest is cut off with an ellipsis.
    static constexpr qsizetype DisplayLineLimit = 1024;
    static constexpr int CachedChunks = 8;
    // Matching lines a filter keeps (4 bytes each); the rest are not shown.
    static constexpr int MaximumFilterMatches = 1000000;

    explicit GrblJobFile(QObject *parent = nullptr);
    ~GrblJobFile() override;

    // Opens a regular file to read, or explains why not. Devices, FIFOs and
    // sockets are refused before open() so a FIFO cannot block waiting for a
    // writer; missing files fall through to open() for the OS error.
    static bool openRegular(QFile &file, QString &error);

    // Scans the file at path (absolute, local); an empty path clears.
    void load(const QString &path);
    // Re-checks the selected file on disk (e.g. on window activation, for
    // network shares that do not emit local filesystem events).
    Q_INVOKABLE void refresh();
    // Drops the cached lines and the filter, as when the viewer closes.
    Q_INVOKABLE void releaseLines();
    // Re-emits translated error strings after a runtime language change.
    void retranslate();
    // Shows only the lines matching pattern, once they are found; an empty
    // pattern shows all lines at once. An invalid pattern sets filterError
    // and leaves the rows as they are.
    void setFilter(const QString &pattern);

    QString path() const { return m_path; }
    bool scanning() const { return m_scanPhase == ScanPhase::Scanning; }
    double scanProgress() const { return m_scanProgress; }
    bool ready() const { return m_scanPhase == ScanPhase::Ready; }
    const GCodeStatistics &statistics() const { return m_statistics; }
    QString error() const { return m_error; }
    QString filter() const { return m_filter; }
    bool filtering() const
    {
        return m_filterPhase == FilterPhase::FilteringUnfiltered
                || m_filterPhase == FilterPhase::FilteringActive;
    }
    double filterProgress() const { return m_filterProgress; }
    bool filterActive() const
    {
        return m_filterPhase == FilterPhase::Active
                || m_filterPhase == FilterPhase::FilteringActive;
    }
    bool filterTruncated() const { return m_filterTruncated; }
    QString filterError() const { return m_filterError; }
    // Entries of the sparse line index and cached chunks, for tests.
    qsizetype indexSize() const { return m_index.size(); }
    int cachedChunks() const { return m_cache.count(); }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void pathChanged();
    void scanningChanged();
    void scanProgressChanged();
    void statisticsChanged();
    void errorChanged();
    void filterChanged();
    void filteringChanged();
    void filterProgressChanged();
    void filterResultChanged();
    void filterErrorChanged();

private:
    enum class ScanPhase { Empty, Scanning, Ready, Error };
    enum class FilterPhase { Off, FilteringUnfiltered, Active, FilteringActive };

    struct IndexEntry
    {
        qint64 row = 0;
        qint64 offset = 0;
    };
    struct FileError
    {
        enum class Kind { None, NotRegular, ReadFailed };
        Kind kind = Kind::None;
        QString path;
        QString detail;
        bool isEmpty() const { return kind == Kind::None; }
    };
    struct ScanResult
    {
        GCodeStatistics statistics;
        QList<IndexEntry> index;
        qint64 size = 0;
        QDateTime modified;
        FileError error;
    };
    struct FilterResult
    {
        QList<int> rows;
        bool truncated = false;
        bool stale = false;
        FileError error;
    };

    static bool openRegular(QFile &file, FileError &error);
    static QString formatFileError(const FileError &error);
    // Whether the file still matches the size and mtime the index was built from.
    static bool unchanged(const QFileInfo &info, qint64 size, const QDateTime &modified);
    // Runs work(cancel, progress) in the worker thread; progress values and
    // the result reach onProgress and finish in this thread while the
    // generation counter still has its value from the start. Nothing runs
    // once cancel is set.
    template<typename Work, typename Finish, typename Progress>
    void startTask(quint64 GrblJobFile::*counter, const std::shared_ptr<std::atomic_bool> &cancel,
                   Work work, Finish finish, Progress onProgress);
    static ScanResult scan(const QString &path, const QtGrbl::JobRules &rules,
                           const std::atomic_bool &cancel,
                           const std::function<void(double)> &progress);
    static FilterResult match(const QString &path, qint64 size, const QDateTime &modified,
                              const QRegularExpression &expression,
                              const std::atomic_bool &cancel,
                              const std::function<void(double)> &progress);
    void finishScan(const ScanResult &result);
    void startFilter();
    void finishFilter(const FilterResult &result);
    void dropFilterResult();
    void setFilterPhase(FilterPhase phase);
    void setError(const FileError &error);
    void setFilterError(const QString &error);
    void setFilterError(const FileError &fileError);
    void rescan() const;
    void updateWatch();
    void checkWatchedFile();
    qsizetype indexEntryFor(qint64 row) const;
    const QStringList *chunk(qsizetype entryIndex) const;

    QString m_path;
    ScanPhase m_scanPhase = ScanPhase::Empty;
    double m_scanProgress = 0;
    GCodeStatistics m_statistics;
    FileError m_errorInfo;
    QString m_error;
    QList<IndexEntry> m_index;
    qint64 m_size = 0;
    QDateTime m_modified;
    quint64 m_generation = 0;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QString m_filter;
    FilterPhase m_filterPhase = FilterPhase::Off;
    double m_filterProgress = 0;
    bool m_filterTruncated = false;
    FileError m_filterErrorInfo;
    QString m_filterError;
    // Rows of the matching lines while filterActive.
    QList<int> m_matches;
    quint64 m_filterGeneration = 0;
    std::shared_ptr<std::atomic_bool> m_filterCancel;
    mutable QCache<qsizetype, QStringList> m_cache;
    mutable bool m_rescanQueued = false;
    QFileSystemWatcher m_watcher;
    QTimer m_watchTimer;
    bool m_fileTouched = false;
    QThreadPool m_pool;
    QtGrbl::JobRules m_jobRules = grbl11JobRules();
};

} // namespace QtGrbl
