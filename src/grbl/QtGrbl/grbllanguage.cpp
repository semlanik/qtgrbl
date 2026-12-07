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

#include "grbllanguage.h"

#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QSettings>
#include <QStandardPaths>

namespace QtGrbl {

namespace {
constexpr auto SettingsKey = "appearance/language";
const QStringList SupportedLanguages = { QStringLiteral("en"), QStringLiteral("de"),
                                         QStringLiteral("ru") };
} // namespace

GrblLanguage *GrblLanguage::instance()
{
    static GrblLanguage instance;
    return &instance;
}

QStringList GrblLanguage::languages() const
{
    return SupportedLanguages;
}

QString GrblLanguage::settingsPath()
{
    // The theme is stored in the same file by Theme.qml.
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
        + QStringLiteral("/appearance.ini");
}

void GrblLanguage::initialize()
{
    QString language = QSettings(settingsPath(), QSettings::IniFormat)
                           .value(QLatin1StringView(SettingsKey))
                           .toString();
    if (!SupportedLanguages.contains(language)) {
        language = QStringLiteral("en");
        for (const QString &uiLanguage : QLocale().uiLanguages(QLocale::TagSeparator::Dash)) {
            const QString code = uiLanguage.section(u'-', 0, 0).toLower();
            if (SupportedLanguages.contains(code)) {
                language = code;
                break;
            }
        }
    }
    install(language);
    m_language = language;
}

void GrblLanguage::setLanguage(const QString &language)
{
    if (language == m_language || !SupportedLanguages.contains(language))
        return;
    install(language);
    m_language = language;
    QSettings(settingsPath(), QSettings::IniFormat)
        .setValue(QLatin1StringView(SettingsKey), language);
    // qsTr() bindings; C++ text follows languageChanged.
    if (m_engine)
        m_engine->retranslate();
    emit languageChanged();
}

bool GrblLanguage::install(const QString &language)
{
    QCoreApplication::removeTranslator(&m_appTranslator);
    QCoreApplication::removeTranslator(&m_qtTranslator);
    // Qt's own strings (file dialogs); English has no catalogue.
    if (m_qtTranslator.load(QStringLiteral("qtbase_") + language,
                            QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        QCoreApplication::installTranslator(&m_qtTranslator);
    const bool loaded = m_appTranslator.load(QStringLiteral(":/qtgrbl/i18n/qtgrbl_") + language);
    if (loaded)
        QCoreApplication::installTranslator(&m_appTranslator);
    return loaded;
}

} // namespace QtGrbl
