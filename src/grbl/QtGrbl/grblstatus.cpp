/*
 * MIT License
 *
 * Copyright (c) 2021 Alexey Edelev <semlanik@gmail.com>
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

#include "grblstatus.h"

#include "qtgrblcommon.h"

#include "ProbeControl/grblnumeric.h"
#include <QDebug>
#include <QMetaEnum>

#include <cmath>
#include <optional>

Q_STATIC_LOGGING_CATEGORY(StatusParsing, "qtgrbl.status.parsing")
#define dumpParsing qCDebug(StatusParsing)

namespace QtGrbl {

qreal GrblCoordinates::x() const
{
    return m_coord[GrblCoordinates::X];
}

qreal GrblCoordinates::y() const
{
    return m_coord[GrblCoordinates::Y];
}

qreal GrblCoordinates::z() const
{
    return m_coord[GrblCoordinates::Z];
}

bool GrblCoordinates::update(QByteArrayView data)
{
    Numeric::Position parsed;
    if (!Numeric::triplet(data.toByteArray(), parsed))
        return false;
    bool changed = false;
    for (size_t i = 0; i < 3; ++i) {
        changed |= m_coord[i] != parsed[i];
        m_coord[i] = parsed[i];
    }
    return changed;
}

QDebug operator<<(QDebug debug, const GrblCoordinates &coord)
{
    const QDebugStateSaver save(debug);
    debug.nospace().noquote();
    debug << "GrblCoordinates(x: " << coord.m_coord[GrblCoordinates::X]
          << ", y: " << coord.m_coord[GrblCoordinates::Y]
          << ", z: " << coord.m_coord[GrblCoordinates::Z] << ')';
    return debug;
}

namespace {
// XYZ from a position field. Builds with more axes (grblHAL, 4-axis GRBL)
// send extra values after Z; those are ignored rather than rejecting X/Y/Z.
std::optional<GrblCoordinates> xyz(QByteArrayView value)
{
    // Parsed in place: no split, join or copy of the report text.
    double parsed[3];
    qsizetype start = 0;
    for (int i = 0; i < 3; ++i) {
        qsizetype end = value.indexOf(',', start);
        if (end < 0) {
            if (i < 2)
                return std::nullopt;
            end = value.size();
        }
        bool ok = false;
        parsed[i] = value.sliced(start, end - start).toDouble(&ok);
        if (!ok || !std::isfinite(parsed[i]))
            return std::nullopt;
        start = end + 1;
    }
    return GrblCoordinates(parsed[0], parsed[1], parsed[2]);
}
} // namespace

// Optional fields of one report, applied together once the report is accepted.
struct GrblStatus::Fields
{
    std::optional<GrblCoordinates> mPos;
    std::optional<GrblCoordinates> wPos;
    std::optional<GrblCoordinates> wco;
    std::optional<qreal> feed;
};

GrblStatus::GrblStatus()
{
    connect(this, &GrblStatus::grblStateChanged, this, &GrblStatus::grblStateStringChanged);
    // The state text reads "-" while invalid, so it changes with isValid.
    // isValidChanged follows every report; re-announce only on a real change.
    connect(this, &GrblAbstractDataModel::isValidChanged, this, [this] {
        if (m_wasValid == isValid())
            return;
        m_wasValid = isValid();
        emit grblStateChanged();
        emit posChanged();
    });
}

bool GrblStatus::parseData()
{
    const auto raw = m_raw.trimmed();
    if (!raw.startsWith('<') || !raw.endsWith('>') || raw.size() < 3)
        return false;
    QByteArrayView data(raw.constData() + 1, raw.size() - 2);
    dumpParsing << "GrblStatus::parseData" << data;

    // The machine state decides whether the report is usable; a malformed
    // optional field is skipped with a warning. Nothing is applied before the
    // whole report is read.
    GrblState state = GrblState::Invalid;
    Fields fields;
    bool stateOk = false;
    qsizetype start = 0;
    for (qsizetype end = data.indexOf('|'); start < data.size(); end = data.indexOf('|', start)) {
        if (end < 0)
            end = data.size();
        const QByteArrayView dataPart(data.cbegin() + start, data.cbegin() + end);
        if (start == 0)
            stateOk = parseState(dataPart, state);
        else
            parseStatusField(dataPart, fields);
        start = end + 1;
    }
    if (!stateOk) {
        setGrblState(GrblState::Invalid);
        return false;
    }

    setGrblState(state);
    // Positions are recomputed from this report's fields and announced once.
    const auto oldMPos = m_mPos;
    const auto oldWPos = m_wPos;
    const bool oldKnown = m_wcoKnown;
    const bool oldLastMPos = m_lastUpdateMPos;
    const bool oldPosKnown = m_posKnown;
    if (fields.mPos || fields.wPos)
        m_posKnown = true;
    if (fields.wco) {
        m_wCO = *fields.wco;
        m_wcoKnown = true;
    }
    if (fields.mPos) {
        m_lastUpdateMPos = true;
        m_mPos = *fields.mPos;
    } else if (fields.wPos) {
        m_lastUpdateMPos = false;
        m_wPos = *fields.wPos;
    }
    if (m_lastUpdateMPos)
        m_wPos = m_mPos - m_wCO;
    else
        m_mPos = m_wPos + m_wCO;
    if (!(m_mPos == oldMPos) || !(m_wPos == oldWPos) || m_wcoKnown != oldKnown
        || m_lastUpdateMPos != oldLastMPos || m_posKnown != oldPosKnown)
        emit posChanged();
    if (fields.feed)
        setFeedSpeed(*fields.feed);
    return true;
}

void GrblStatus::resetData()
{
    m_mPos = { };
    m_wPos = { };
    m_wCO = { };
    m_wcoKnown = false;
    m_posKnown = false;
    m_lastUpdateMPos = false;
    setFeedSpeed(0);
    setGrblState(GrblState::Invalid);
    emit posChanged();
}

bool GrblStatus::parseState(QByteArrayView data, GrblState &result) const
{
    dumpParsing << "GrblStatus::parseState" << data;
    if (const auto colonIndex = data.indexOf(':'); colonIndex >= 0)
        data = QByteArrayView(data.cbegin(), data.cbegin() + colonIndex);

    const auto stateEnum = QMetaEnum::fromType<GrblState>();
    const auto enumKey = data.toByteArray();
    bool ok = false;
    int value = stateEnum.keyToValue(enumKey.data(), &ok);
    if (!ok || value == int(GrblState::Invalid)) {
        qWarning() << "Invalid grbl state: " << data;
        return false;
    }
    result = static_cast<GrblStatus::GrblState>(value);
    return true;
}

void GrblStatus::parseStatusField(QByteArrayView data, Fields &fields) const
{
    dumpParsing << "GrblStatus::parseStatusField" << data;

    auto colonIndex = data.indexOf(':');
    if (colonIndex < 1) {
        qWarning() << "Invalid grbl status field, skipped: " << data;
        return;
    }

    const QByteArrayView key(data.cbegin(), data.cbegin() + colonIndex);
    const QByteArrayView value(data.cbegin() + colonIndex + 1, data.cend());
    dumpParsing << "GrblStatus::parseStatusField key:" << key << "value:" << value;

    if (key == "MPos" || key == "WPos" || key == "WCO") {
        const auto position = xyz(value);
        if (!position) {
            qWarning() << "Invalid grbl position field, skipped: " << data;
            return;
        }
        (key == "MPos" ? fields.mPos : key == "WPos" ? fields.wPos : fields.wco) = position;
    } else if (key == "FS" || key == "F") {
        // "FS:feed,speed" with variable spindle, "F:feed" without.
        bool ok = false;
        const auto comma = value.indexOf(',');
        const auto feed = value.first(comma < 0 ? value.size() : comma).toDouble(&ok);
        if (!ok || !std::isfinite(feed) || feed < 0) {
            qWarning() << "Invalid grbl feed field, skipped: " << data;
            return;
        }
        fields.feed = feed;
    } else if (key == "Bf" || key == "Ln" || key == "Pn" || key == "Ov" || key == "A") {
        // Standard GRBL 1.1 fields the app does not use yet (buffer, line
        // number, input pins, overrides, accessories): not worth a warning.
        dumpParsing << "Ignored status field" << key;
    } else {
        qWarning() << "Unhandled status field: " << key;
    }
}

QString GrblStatus::grblStateString() const
{
    if (!isValid())
        return QStringLiteral("-");
    // GRBL's state names, shown to the user.
    switch (m_grblState) {
    case GrblState::Idle:
        return tr("Idle");
    case GrblState::Run:
        return tr("Run");
    case GrblState::Hold:
        return tr("Hold", "machine state");
    case GrblState::Jog:
        return tr("Jog");
    case GrblState::Alarm:
        return tr("Alarm");
    case GrblState::Door:
        return tr("Door");
    case GrblState::Check:
        return tr("Check");
    case GrblState::Home:
        return tr("Home");
    case GrblState::Sleep:
        return tr("Sleep");
    case GrblState::Invalid:
        break;
    }
    return QStringLiteral("-");
}

void GrblStatus::setFeedSpeed(qreal newFeedSpeed)
{
    if (qFuzzyCompare(m_feedSpeed, newFeedSpeed))
        return;
    m_feedSpeed = newFeedSpeed;
    emit feedSpeedChanged();
}

// Wave 0 stubs (contract only).

void GrblStatus::apply(const MachineStatus &) { }

} // namespace QtGrbl
