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

#include "backendselection.h"

// Wave 0 stub (contract only); plan task I5 implements persistence and the mismatch text.

namespace QtGrbl {

BackendSelection::BackendSelection() = default;

void BackendSelection::attach(MachineBackend *backend)
{
    m_backend = backend;
}

void BackendSelection::detach()
{
    m_backend = nullptr;
}

QVariantList BackendSelection::choices() const
{
    QVariantList result;
    for (const auto &choice : MachineBackendRegistry::choices())
        result.append(QVariantMap{ { QStringLiteral("id"), choice.id },
                                   { QStringLiteral("name"), choice.displayName } });
    return result;
}

void BackendSelection::setSelected(const QString &id)
{
    if (m_selected != id) {
        m_selected = id;
        emit selectedChanged();
    }
}

int BackendSelection::selectedIndex() const
{
    const auto choices = MachineBackendRegistry::choices();
    for (int i = 0; i < choices.size(); ++i) {
        if (choices.at(i).id == m_selected)
            return i;
    }
    return 0;
}

void BackendSelection::setSelectedIndex(int index)
{
    const auto choices = MachineBackendRegistry::choices();
    if (index >= 0 && index < choices.size())
        setSelected(choices.at(index).id);
}

QString BackendSelection::detected() const
{
    return {};
}

QString BackendSelection::mismatch() const
{
    return {};
}

void BackendSelection::setSettingsPath(const QString &path)
{
    m_settingsPath = path;
}

void BackendSelection::load() { }

} // namespace QtGrbl
