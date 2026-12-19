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

#include "grblconsole.h"
#include "grbldialects.h"
#include "grbllanguage.h"

#include <QSettings>

namespace QtGrbl {

namespace {

const QString SettingsKey = QStringLiteral("connection/backend");

// The id itself when it is one of the choices, else "auto".
QString knownChoice(const QString &id)
{
    const auto choices = MachineBackendRegistry::choices();
    for (const auto &choice : choices) {
        if (choice.id == id)
            return id;
    }
    return choices.constFirst().id;
}

QString settingsFile(const QString &path)
{
    return path.isEmpty() ? GrblLanguage::settingsPath() : path;
}

// The backend lives in the hardware thread in the application: queued there, direct in tests.
void forwardChoice(MachineBackend *backend, const QString &choice)
{
    if (!backend)
        return;
    QMetaObject::invokeMethod(backend, [backend, choice] { backend->setDialectChoice(choice); });
}

} // namespace

BackendSelection::BackendSelection()
{
    load();
    // The mismatch warning is translated text: shown again in the new language.
    connect(GrblLanguage::instance(), &GrblLanguage::languageChanged, this, [this] {
        if (!m_detectedId.isEmpty())
            emit detectedChanged();
    });
}

void BackendSelection::attach(MachineBackend *backend)
{
    detach();
    m_backend = backend;
    if (!backend)
        return;
    connect(backend, &MachineBackend::identified, this,
            [this](const MachineIdentity &identity) {
                // Empty until the first identification of this connection.
                const bool first = m_detectedId.isEmpty();
                if (m_detectedId != identity.detectedDialectId) {
                    m_detectedId = identity.detectedDialectId;
                    emit detectedChanged();
                }
                const QString warning = mismatch();
                if (first && !warning.isEmpty())
                    GrblConsole::instance()->writeNote(warning);
            });
    connect(backend, &MachineBackend::connectedChanged, this, [this](bool connected) {
        if (!connected && !m_detectedId.isEmpty()) {
            m_detectedId.clear();
            emit detectedChanged();
        }
    });
    forwardChoice(backend, m_selected);
}

void BackendSelection::detach()
{
    if (m_backend)
        m_backend->disconnect(this);
    m_backend = nullptr;
    if (!m_detectedId.isEmpty()) {
        m_detectedId.clear();
        emit detectedChanged();
    }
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
    const QString choice = knownChoice(id);
    if (m_selected == choice)
        return;
    m_selected = choice;
    QSettings saved(settingsFile(m_settingsPath), QSettings::IniFormat);
    saved.setValue(SettingsKey, m_selected);
    forwardChoice(m_backend, m_selected);
    emit selectedChanged();
    // The warning depends on the choice too.
    if (!m_detectedId.isEmpty())
        emit detectedChanged();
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
    if (m_detectedId.isEmpty())
        return { };
    const GrblDialect *dialect = grblDialect(m_detectedId);
    return dialect ? dialect->displayName() : m_detectedId;
}

QString BackendSelection::mismatch() const
{
    if (m_detectedId.isEmpty() || m_selected == QLatin1StringView("auto")
        || m_selected == m_detectedId) {
        return { };
    }
    const auto choices = MachineBackendRegistry::choices();
    return tr("The controller reports %1, but %2 is selected: QtGrbl follows %2.")
            .arg(detected(), choices.value(selectedIndex()).displayName);
}

void BackendSelection::setSettingsPath(const QString &path)
{
    m_settingsPath = path;
    load();
}

// Reads the saved choice; the backend and QML follow a change.
void BackendSelection::load()
{
    const QSettings saved(settingsFile(m_settingsPath), QSettings::IniFormat);
    const QString choice = knownChoice(saved.value(SettingsKey).toString());
    if (m_selected == choice)
        return;
    m_selected = choice;
    forwardChoice(m_backend, m_selected);
    emit selectedChanged();
}

} // namespace QtGrbl
