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

#include "../ProbeControl/grblnumeric.h"
#include "../machine/machinetypes.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <atomic>
#include <optional>

namespace QtGrbl {

// The durable record of a job (design: docs/superpowers/orchestrator/2026-12-20-job-recovery,
// §5.6). Written by GrblJobRecovery on the GUI thread; positions in mm.
struct JobCheckpoint
{
    enum class State : uint8_t { Running, Interrupted };
    State state = State::Running;
    std::optional<JobInterruption> interruption; // Set when Interrupted.
    QString reason; // Display only, translated when written.
    QDateTime startedAt; // UTC
    QDateTime updatedAt; // UTC
    // The job file's identity.
    QString path; // Absolute.
    qint64 size = 0;
    QDateTime modified; // UTC
    QByteArray sha256; // Hex; empty until hashed.
    QString dialectId;
    int startLine = 1;
    int sourceLines = 0;
    int ackedLine = 0; // The last acknowledged source line; 0 none.
    int resumeLine = 1; // Suggested: the first line that may not have run.
    int coordinateSystem = 54; // The WCS the job started in.
    Numeric::Position wcsOffset{ }; // Its offset at start.
    Numeric::Position g92{ }; // The line-1 frame (JobStartReport).
    double tlo = 0;
    std::optional<Numeric::Position> stopMachine; // The last reported position.
    std::optional<Numeric::Position> stopWork;
    // The acknowledged line when stopWork was reported: GRBL reports work coordinates in
    // the frame of the lines it has parsed (acknowledged), not of the stop. Unset: ackedLine.
    std::optional<int> stopFrameLine;
    bool homedAtStart = false;
    bool compensated = false;

    // Every field in range: lines, finite numbers, an absolute path, interruption set
    // exactly when Interrupted.
    bool isValid() const;
};

// Versioned JSON written through QSaveFile: a failed write keeps the old file. One object:
//   "schema": 1, "state": "running" | "interrupted",
//   "interruption": "stopped" | "controllerAlarm" | "controllerError" | "controllerReset"
//                   | "disconnected" | "appClosing"            (only when interrupted),
//   "reason": string, "startedAt", "updatedAt", "modified": ISO-8601 UTC strings,
//   "path": absolute string, "size": number, "sha256": lower-case hex or "",
//   "dialectId": string, "startLine", "sourceLines", "ackedLine", "resumeLine",
//   "coordinateSystem": integers, "wcsOffset", "g92": [x, y, z], "tlo": number,
//   "stopMachine", "stopWork": [x, y, z], "stopFrameLine": integer (omitted when unknown),
//   "homedAtStart", "compensated": booleans.
// Every key but the optional ones is required; numbers must be finite.
bool saveJobCheckpoint(const QString &path, const JobCheckpoint &checkpoint, QString *error);
// Rejects bad JSON, another schema, missing fields, non-finite numbers, lines out of range,
// unknown names and a relative job path. On failure checkpoint is left unchanged.
bool loadJobCheckpoint(const QString &path, JobCheckpoint *checkpoint, QString *error);
// True when the file is gone afterwards (also when it never existed).
bool removeJobCheckpoint(const QString &path, QString *error);
// Lower-case hex SHA-256 of a regular file (GrblJobFile::openRegular()) of at most
// GrblMaximumJobFileSize bytes, read in 64 KiB blocks; empty on any error, refusal or cancel.
QByteArray fileSha256(const QString &path, const std::atomic_bool *cancel = nullptr);

} // namespace QtGrbl
