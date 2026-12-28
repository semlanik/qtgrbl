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

#include "grbljobfile.h"

#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <limits>
#include <utility>

namespace {
// The scanner keeps this much of a line to parse, far beyond any line GRBL
// accepts. A longer line is counted as refused, unless what is kept cleans to
// nothing (spaces or a comment): then the rest, which the job would send, is
// missed. No real G-code file has such a line.
constexpr qsizetype ScanLineLimit = 64 * 1024;
// Progress is reported at most this often (bytes).
constexpr qint64 ProgressStep = 4 * 1024 * 1024;
// Wait this long after a filesystem change before rescanning, so multi-write
// CAM exports and atomic delete-and-rename saves settle first.
constexpr int WatchDebounceMs = 200;

// JobRules has no operator== (a machine/ contract type).
bool sameRules(const QtGrbl::JobRules &a, const QtGrbl::JobRules &b)
{
    return a.dialectName == b.dialectName && a.lineLimit == b.lineLimit
            && a.commandLimit == b.commandLimit && a.gModalGroups == b.gModalGroups
            && a.mModalGroups == b.mModalGroups && a.unmodelledCodes == b.unmodelledCodes
            && a.valueLetters == b.valueLetters;
}
} // namespace

namespace QtGrbl {

template<typename Work, typename Finish, typename Progress>
void GrblJobFile::startTask(quint64 GrblJobFile::*counter,
                            const std::shared_ptr<std::atomic_bool> &cancel, Work work,
                            Finish finish, Progress onProgress)
{
    const quint64 generation = this->*counter;
    m_pool.start([this, counter, generation, cancel, work = std::move(work),
                  finish = std::move(finish), onProgress = std::move(onProgress)] {
        // Superseded while it waited for the worker.
        if (cancel->load(std::memory_order_relaxed))
            return;
        const auto progress = [this, counter, generation, onProgress](double value) {
            QMetaObject::invokeMethod(this, [this, counter, generation, onProgress, value] {
                if (generation == this->*counter)
                    onProgress(value);
            }, Qt::QueuedConnection);
        };
        auto result = work(*cancel, progress);
        if (cancel->load(std::memory_order_relaxed))
            return;
        QMetaObject::invokeMethod(this, [this, counter, generation, finish,
                                         result = std::move(result)] {
            if (generation == this->*counter)
                finish(result);
        }, Qt::QueuedConnection);
    });
}

QString GrblJobFile::formatFileError(const FileError &error)
{
    switch (error.kind) {
    case FileError::Kind::NotRegular:
        return tr("Not a regular file: %1").arg(error.path);
    case FileError::Kind::ReadFailed:
        return tr("Unable to read %1: %2").arg(error.path, error.detail);
    case FileError::Kind::None:
        return { };
    }
    return { };
}

bool GrblJobFile::openRegular(QFile &file, FileError &error)
{
    // Before open(): opening a FIFO waits for a writer. Missing files fall
    // through to open() so the OS error ("No such file or directory") is kept.
    const QFileInfo info(file.fileName());
    if (info.exists() && !info.isFile()) {
        error = { FileError::Kind::NotRegular, file.fileName(), { } };
        return false;
    }
    if (!file.open(QFile::ReadOnly)) {
        error = { FileError::Kind::ReadFailed, file.fileName(), file.errorString() };
        return false;
    }
    error = { };
    return true;
}

bool GrblJobFile::openRegular(QFile &file, QString &error)
{
    FileError fileError;
    if (openRegular(file, fileError)) {
        error.clear();
        return true;
    }
    error = formatFileError(fileError);
    return false;
}

bool GrblJobFile::unchanged(const QFileInfo &info, qint64 size, const QDateTime &modified)
{
    return info.size() == size && info.lastModified() == modified;
}

GrblJobFile::GrblJobFile(QObject *parent) : QAbstractListModel(parent)
{
    m_cache.setMaxCost(CachedChunks);
    // One scan at a time: a new selection cancels the one before.
    m_pool.setMaxThreadCount(1);
    m_watchTimer.setSingleShot(true);
    m_watchTimer.setInterval(WatchDebounceMs);
    connect(&m_watchTimer, &QTimer::timeout, this, &GrblJobFile::checkWatchedFile);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] {
        m_fileTouched = true;
        m_watchTimer.start();
    });
    // Do not let continuous unrelated activity in the directory postpone a
    // pending check indefinitely.
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        if (!m_watchTimer.isActive())
            m_watchTimer.start();
    });
}

GrblJobFile::~GrblJobFile()
{
    m_watchTimer.stop();
    if (m_cancel)
        m_cancel->store(true);
    if (m_filterCancel)
        m_filterCancel->store(true);
    // Its results are posted to this object: none may arrive after it is gone.
    m_pool.waitForDone();
}

void GrblJobFile::load(const QString &path)
{
    m_watchTimer.stop();
    m_fileTouched = false;
    if (m_cancel)
        m_cancel->store(true);
    ++m_generation;
    m_rescanQueued = false;
    // The filter pattern stays: the scan's end applies it to the new lines.
    if (m_filterCancel)
        m_filterCancel->store(true);
    ++m_filterGeneration;

    const bool wasScanning = scanning();
    const bool wasFiltering = filtering();
    beginResetModel();
    m_index.clear();
    m_index.squeeze();
    m_cache.clear();
    m_size = 0;
    m_modified = { };
    m_statistics = { };
    m_scanPhase = path.isEmpty() ? ScanPhase::Empty : ScanPhase::Scanning;
    m_matches.clear();
    m_matches.squeeze();
    m_filterPhase = FilterPhase::Off;
    m_filterTruncated = false;
    endResetModel();
    emit filterResultChanged();
    if (wasFiltering)
        emit filteringChanged();
    // A pattern error comes back with the new scan's filter, if still due.
    setFilterError(QString());

    if (m_path != path) {
        m_path = path;
        emit pathChanged();
    }
    updateWatch();
    emit statisticsChanged();
    setError({ });
    m_scanProgress = 0;
    emit scanProgressChanged();
    if (wasScanning != scanning())
        emit scanningChanged();
    if (path.isEmpty())
        return;

    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_cancel = cancel;
    startTask(
            &GrblJobFile::m_generation, cancel,
            // The worker gets its own copy: setJobRules() may change m_jobRules meanwhile.
            [path, rules = m_jobRules](const std::atomic_bool &cancelled, const auto &progress) {
                return scan(path, rules, cancelled, progress);
            },
            [this](const ScanResult &result) { finishScan(result); },
            [this](double value) {
                m_scanProgress = value;
                emit scanProgressChanged();
            });
}

void GrblJobFile::refresh()
{
    if (!m_path.isEmpty() && !scanning())
        checkWatchedFile();
}

void GrblJobFile::retranslate()
{
    if (!m_errorInfo.isEmpty()) {
        const auto text = formatFileError(m_errorInfo);
        if (m_error != text) {
            m_error = text;
            emit errorChanged();
        }
    }
    if (!m_filterErrorInfo.isEmpty()) {
        const auto text = formatFileError(m_filterErrorInfo);
        if (m_filterError != text) {
            m_filterError = text;
            emit filterErrorChanged();
        }
    }
}

GrblJobFile::ScanResult GrblJobFile::scan(const QString &path, const JobRules &rules,
                                          const std::atomic_bool &cancel,
                                          const std::function<void(double)> &progress)
{
    ScanResult result;
    QFile file(path);
    if (!openRegular(file, result.error))
        return result;
    result.size = file.size();
    result.modified = QFileInfo(file).lastModified();

    GCodeStatisticsBuilder builder;
    builder.setJobRules(rules);
    builder.setFileSize(result.size);
    // The area counts only positions the file gives.
    builder.setStartUnknown();
    GCodeLineReader reader(&file, ScanLineLimit, &cancel);
    QByteArray line;
    qint64 reported = 0;
    qint64 number = 0;
    qint64 lastIndexedRow = 0;
    qint64 lastIndexedOffset = 0;
    while (reader.next(line)) {
        if (number == 0 || number - lastIndexedRow >= IndexStride
            || reader.lineStart() - lastIndexedOffset >= IndexByteStride) {
            result.index.append({ number, reader.lineStart() });
            lastIndexedRow = number;
            lastIndexedOffset = reader.lineStart();
        }
        ++number;
        builder.addLine(line);
        if (reader.position() - reported >= ProgressStep) {
            if (cancel.load(std::memory_order_relaxed))
                return result;
            reported = reader.position();
            progress(result.size > 0 ? double(reported) / result.size : 1);
        }
    }
    if (file.error() != QFile::NoError) {
        result.error = { FileError::Kind::ReadFailed, path, file.errorString() };
        return result;
    }
    result.statistics = builder.statistics();
    result.index.squeeze();
    return result;
}

void GrblJobFile::finishScan(const ScanResult &result)
{
    beginResetModel();
    m_cache.clear();
    if (result.error.isEmpty()) {
        m_index = result.index;
        m_size = result.size;
        m_modified = result.modified;
        m_statistics = result.statistics;
        m_scanPhase = ScanPhase::Ready;
    } else {
        m_scanPhase = ScanPhase::Error;
    }
    endResetModel();
    m_scanProgress = 1;
    emit scanProgressChanged();
    emit statisticsChanged();
    setError(result.error);
    emit scanningChanged();
    if (ready() && !m_filter.isEmpty())
        startFilter();
}

void GrblJobFile::setFilter(const QString &pattern)
{
    if (m_filterCancel)
        m_filterCancel->store(true);
    ++m_filterGeneration;
    if (m_filter != pattern) {
        m_filter = pattern;
        emit filterChanged();
    }
    setFilterPhase(filterActive() ? FilterPhase::Active : FilterPhase::Off);
    setFilterError(QString());
    if (pattern.isEmpty()) {
        dropFilterResult();
        return;
    }
    // Otherwise the scan's end starts it.
    if (ready())
        startFilter();
}

void GrblJobFile::startFilter()
{
    QRegularExpression expression(m_filter, QRegularExpression::CaseInsensitiveOption);
    if (!expression.isValid()) {
        setFilterError(expression.errorString());
        return;
    }
    expression.optimize();
    setFilterError(QString());
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_filterCancel = cancel;
    m_filterProgress = 0;
    emit filterProgressChanged();
    setFilterPhase(filterActive() ? FilterPhase::FilteringActive
                                  : FilterPhase::FilteringUnfiltered);
    startTask(
            &GrblJobFile::m_filterGeneration, cancel,
            [path = m_path, size = m_size, modified = m_modified,
             expression](const std::atomic_bool &cancelled, const auto &progress) {
                return match(path, size, modified, expression, cancelled, progress);
            },
            [this](const FilterResult &result) { finishFilter(result); },
            [this](double value) {
                m_filterProgress = value;
                emit filterProgressChanged();
            });
}

GrblJobFile::FilterResult GrblJobFile::match(const QString &path, qint64 size,
                                             const QDateTime &modified,
                                             const QRegularExpression &expression,
                                             const std::atomic_bool &cancel,
                                             const std::function<void(double)> &progress)
{
    FilterResult result;
    QFile file(path);
    if (!openRegular(file, result.error))
        return result;
    // Row numbers belong to the file as scanned.
    if (!unchanged(QFileInfo(file), size, modified)) {
        result.stale = true;
        return result;
    }
    // The lines as the viewer shows them.
    GCodeLineReader reader(&file, DisplayLineLimit, &cancel);
    QByteArray line;
    qint64 row = 0;
    qint64 reported = 0;
    while (row < std::numeric_limits<int>::max() && reader.next(line)) {
        // Check every line so a backtracking pattern cancels within one match.
        if (cancel.load(std::memory_order_relaxed))
            return result;
        if (expression.match(QString::fromUtf8(line)).hasMatch()) {
            if (result.rows.size() >= MaximumFilterMatches) {
                result.truncated = true;
                break;
            }
            result.rows.append(int(row));
        }
        ++row;
        if (reader.position() - reported >= ProgressStep) {
            reported = reader.position();
            progress(size > 0 ? double(reported) / size : 1);
        }
    }
    if (file.error() != QFile::NoError) {
        result.error = { FileError::Kind::ReadFailed, path, file.errorString() };
        result.rows.clear();
        return result;
    }
    result.rows.squeeze();
    return result;
}

void GrblJobFile::finishFilter(const FilterResult &result)
{
    if (result.stale) {
        setFilterPhase(filterActive() ? FilterPhase::Active : FilterPhase::Off);
        rescan();
        return;
    }
    if (!result.error.isEmpty()) {
        setFilterPhase(filterActive() ? FilterPhase::Active : FilterPhase::Off);
        setFilterError(result.error);
        return;
    }
    const bool wasFiltering = filtering();
    beginResetModel();
    m_matches = result.rows;
    m_filterPhase = FilterPhase::Active;
    m_filterTruncated = result.truncated;
    endResetModel();
    if (wasFiltering)
        emit filteringChanged();
    m_filterProgress = 1;
    emit filterProgressChanged();
    emit filterResultChanged();
}

void GrblJobFile::dropFilterResult()
{
    if (!filterActive() && m_matches.isEmpty())
        return;
    const bool wasFiltering = filtering();
    beginResetModel();
    m_matches.clear();
    m_matches.squeeze();
    m_filterPhase = FilterPhase::Off;
    m_filterTruncated = false;
    endResetModel();
    if (wasFiltering)
        emit filteringChanged();
    emit filterResultChanged();
}

void GrblJobFile::setFilterPhase(FilterPhase phase)
{
    if (m_filterPhase == phase)
        return;
    const bool wasFiltering = filtering();
    const bool wasActive = filterActive();
    m_filterPhase = phase;
    if (wasFiltering != filtering())
        emit filteringChanged();
    if (wasActive != filterActive())
        emit filterResultChanged();
}

void GrblJobFile::setError(const FileError &error)
{
    m_errorInfo = error;
    const auto text = formatFileError(error);
    if (m_error == text)
        return;
    m_error = text;
    emit errorChanged();
}

void GrblJobFile::setFilterError(const QString &error)
{
    m_filterErrorInfo = { };
    if (m_filterError == error)
        return;
    m_filterError = error;
    emit filterErrorChanged();
}

void GrblJobFile::setFilterError(const FileError &fileError)
{
    m_filterErrorInfo = fileError;
    const auto text = formatFileError(fileError);
    if (m_filterError == text)
        return;
    m_filterError = text;
    emit filterErrorChanged();
}

void GrblJobFile::rescan() const
{
    if (m_rescanQueued)
        return;
    m_rescanQueued = true;
    auto *self = const_cast<GrblJobFile *>(this);
    QMetaObject::invokeMethod(self, [self, generation = m_generation] {
        if (generation == self->m_generation)
            self->load(self->m_path);
    }, Qt::QueuedConnection);
}

void GrblJobFile::releaseLines()
{
    setFilter({ });
    m_cache.clear();
}

void GrblJobFile::updateWatch()
{
    if (const auto files = m_watcher.files(); !files.isEmpty())
        m_watcher.removePaths(files);
    if (const auto dirs = m_watcher.directories(); !dirs.isEmpty())
        m_watcher.removePaths(dirs);
    if (m_path.isEmpty())
        return;
    // Watch both the file (for in-place writes) and its directory (for atomic
    // rename-over-target saves, removals, and later re-creation). Never watch
    // non-regular paths (devices, FIFOs, directories).
    const QFileInfo info(m_path);
    if (info.exists() && !info.isFile())
        return;
    if (info.isFile())
        m_watcher.addPath(m_path);
    const QString directory = info.absolutePath();
    if (QFileInfo(directory).isDir())
        m_watcher.addPath(directory);
}

void GrblJobFile::checkWatchedFile()
{
    const bool touched = std::exchange(m_fileTouched, false);
    if (m_path.isEmpty())
        return;
    const QFileInfo info(m_path);
    switch (m_scanPhase) {
    case ScanPhase::Empty:
        return;
    case ScanPhase::Scanning:
        // Cancel an obsolete scan if the file was modified or removed; ignore
        // unrelated directory activity while scanning.
        if (touched || !info.exists())
            load(m_path);
        return;
    case ScanPhase::Ready:
        if (!touched && info.exists() && info.isFile() && unchanged(info, m_size, m_modified)) {
            if (!m_watcher.files().contains(m_path))
                m_watcher.addPath(m_path);
            return;
        }
        load(m_path);
        return;
    case ScanPhase::Error:
        // Previously missing or unreadable: rescan once a readable regular file
        // is present again, without looping while it remains absent.
        if (info.exists() && info.isFile() && info.isReadable())
            load(m_path);
        return;
    }
}

qsizetype GrblJobFile::indexEntryFor(qint64 row) const
{
    const auto it = std::upper_bound(m_index.cbegin(), m_index.cend(), row,
                                     [](qint64 target, const IndexEntry &entry) {
                                         return target < entry.row;
                                     });
    return it == m_index.cbegin() ? 0 : (it - m_index.cbegin()) - 1;
}

int GrblJobFile::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid() || !ready())
        return 0;
    if (filterActive())
        return int(m_matches.size());
    return int(std::min<qint64>(m_statistics.lines, std::numeric_limits<int>::max()));
}

QVariant GrblJobFile::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount())
        return { };
    const qint64 row = filterActive() ? m_matches.at(index.row()) : index.row();
    switch (role) {
    case LineNumberRole:
        return row + 1;
    case TextRole:
    case Qt::DisplayRole: {
        if (m_index.isEmpty())
            return QString();
        const qsizetype entryIndex = indexEntryFor(row);
        const auto *lines = chunk(entryIndex);
        const qsizetype offset = qsizetype(row - m_index.at(entryIndex).row);
        return lines && offset < lines->size() ? lines->at(offset) : QString();
    }
    default:
        return { };
    }
}

QHash<int, QByteArray> GrblJobFile::roleNames() const
{
    return { { LineNumberRole, "lineNumber" }, { TextRole, "text" } };
}

const QStringList *GrblJobFile::chunk(qsizetype entryIndex) const
{
    if (auto *cached = m_cache.object(entryIndex))
        return cached;
    if (entryIndex < 0 || entryIndex >= m_index.size())
        return nullptr;
    QFile file(m_path);
    FileError error;
    const bool opened = openRegular(file, error);
    // The index belongs to the file as scanned: read nothing from a changed
    // one, scan it again.
    if (!opened || !unchanged(QFileInfo(file), m_size, m_modified)) {
        rescan();
        return nullptr;
    }
    const auto &entry = m_index.at(entryIndex);
    const qint64 nextRow = entryIndex + 1 < m_index.size() ? m_index.at(entryIndex + 1).row
                                                           : m_statistics.lines;
    const qsizetype count = qsizetype(std::min<qint64>(nextRow - entry.row, IndexStride));
    if (count <= 0 || !file.seek(entry.offset))
        return nullptr;
    auto lines = std::make_unique<QStringList>();
    lines->reserve(count);
    GCodeLineReader reader(&file, DisplayLineLimit);
    QByteArray line;
    // All lines before the last fit inside IndexByteStride. For the last line
    // of the entry, stop once DisplayLineLimit is passed so a giant line does
    // not stall the GUI thread.
    while (lines->size() < count) {
        const bool lastInChunk = lines->size() + 1 == count;
        if (!reader.next(line, lastInChunk))
            break;
        auto text = QString::fromUtf8(line);
        if (reader.truncated())
            text.append(u'…');
        lines->append(text);
    }
    // A failed read is not kept: the next request reads the chunk again.
    if (file.error() != QFile::NoError)
        return nullptr;
    auto *result = lines.get();
    m_cache.insert(entryIndex, lines.release());
    return result;
}

void GrblJobFile::setJobRules(const JobRules &rules)
{
    // The same rules arrive again with every capabilitiesChanged (reconnects): a
    // multi-megabyte file is not scanned again for them.
    if (sameRules(m_jobRules, rules))
        return;
    m_jobRules = rules;
    // load() cancels a scan under the old rules and starts one under these.
    if (!m_path.isEmpty())
        load(m_path);
}

} // namespace QtGrbl
