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

#include <QByteArray>
#include <QByteArrayView>

#include <algorithm>
#include <cstdint>

namespace QtGrbl {

// One line from GRBL, classified once. Every component that reacts to replies
// (transport, engine, stop, probe, position tracking) reads these fields
// instead of matching prefixes itself. Components that parse a reply's
// payload (status fields, $G, $#, $$) still get the raw line.
class GrblResponse
{
public:
    enum class Kind : uint8_t {
        Empty,
        Ok,
        Error, // error:<code>
        Alarm, // ALARM:<code>
        // "Grbl 1.1h ['$' for help]", "GrblHAL 1.1f ['$' or '$HELP' for help]":
        // the controller has (re)started.
        Banner,
        Status, // <State[:sub]|field|...>
        Message, // [MSG:text]
        Probe, // [PRB:x,y,z:result]
        GCodeState, // [GC:...]
        Feedback, // Any other [...] line: $# parameters, [VER:], [OPT:], [echo:]...
        Setting, // $<n>=<value>
        Other,
    };

    GrblResponse() = default;
    explicit GrblResponse(QByteArrayView raw) : m_raw(raw.toByteArray()) { parse(); }

    Kind kind() const { return m_kind; }
    bool is(Kind kind) const { return m_kind == kind; }
    // The line as received, line ending included.
    const QByteArray &raw() const { return m_raw; }
    // Without the line ending or surrounding blanks.
    QByteArrayView line() const { return QByteArrayView(m_raw).sliced(m_begin, m_end - m_begin); }

    // Error and Alarm: the number after the colon. codeValid() is false when
    // it is missing or not a plain integer; code() is then 0.
    int code() const { return m_code; }
    bool codeValid() const { return m_codeValid; }

    // Status: the state field, e.g. "Hold:0"; its name ("Hold") and the
    // sub-state (0), or -1 without one.
    QByteArrayView state() const { return slice(m_stateBegin, m_stateEnd); }
    QByteArrayView stateName() const
    {
        const auto state = this->state();
        const auto colon = state.indexOf(':');
        return colon < 0 ? state : state.first(colon);
    }
    int subState() const { return m_subState; }
    // Message: the text between "[MSG:" and "]".
    QByteArrayView message() const { return slice(m_messageBegin, m_messageEnd); }

private:
    QByteArrayView slice(qsizetype begin, qsizetype end) const
    {
        return end > begin ? QByteArrayView(m_raw).sliced(begin, end - begin) : QByteArrayView();
    }

    void parse()
    {
        while (m_end > 0 && isBlank(m_raw.at(m_end - 1)))
            --m_end;
        while (m_begin < m_end && isBlank(m_raw.at(m_begin)))
            ++m_begin;
        const auto text = line();
        if (text.isEmpty()) {
            m_kind = Kind::Empty;
        } else if (text == "ok") {
            m_kind = Kind::Ok;
        } else if (text.startsWith("error:")) {
            m_kind = Kind::Error;
            parseCode(text.sliced(6));
        } else if (text.startsWith("ALARM:")) {
            m_kind = Kind::Alarm;
            parseCode(text.sliced(6));
        } else if (text.startsWith("Grbl ") || text.startsWith("GrblHAL ")) {
            m_kind = Kind::Banner;
        } else if (text.startsWith('<') && text.endsWith('>')) {
            m_kind = Kind::Status;
            m_stateBegin = m_begin + 1;
            const auto bar = text.indexOf('|');
            m_stateEnd = m_begin + (bar < 0 ? text.size() - 1 : bar);
            const auto state = this->state();
            const auto colon = state.indexOf(':');
            if (colon >= 0) {
                bool ok = false;
                const int sub = state.sliced(colon + 1).toInt(&ok);
                m_subState = ok && sub >= 0 ? sub : -1;
            }
        } else if (text.startsWith("[MSG:") && text.endsWith(']')) {
            m_kind = Kind::Message;
            m_messageBegin = m_begin + 5;
            m_messageEnd = m_end - 1;
        } else if (text.startsWith("[PRB:")) {
            m_kind = Kind::Probe;
        } else if (text.startsWith("[GC:")) {
            m_kind = Kind::GCodeState;
        } else if (text.startsWith('[')) {
            m_kind = Kind::Feedback;
        } else if (text.startsWith('$') && text.contains('=')) {
            m_kind = Kind::Setting;
        } else {
            m_kind = Kind::Other;
        }
    }

    void parseCode(QByteArrayView digits)
    {
        bool ok = false;
        const int code = digits.toInt(&ok);
        // Only plain digits: toInt() would also take a sign or blanks.
        ok = ok && !digits.isEmpty() && std::all_of(digits.begin(), digits.end(), [](char c) {
            return c >= '0' && c <= '9';
        });
        m_code = ok ? code : 0;
        m_codeValid = ok;
    }

    static bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

    QByteArray m_raw;
    qsizetype m_begin = 0;
    qsizetype m_end = m_raw.size();
    Kind m_kind = Kind::Empty;
    int m_code = 0;
    bool m_codeValid = false;
    qsizetype m_stateBegin = 0;
    qsizetype m_stateEnd = 0;
    int m_subState = -1;
    qsizetype m_messageBegin = 0;
    qsizetype m_messageEnd = 0;
};

} // namespace QtGrbl
