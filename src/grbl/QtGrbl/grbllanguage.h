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

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QStringList>
#include <QTranslator>

namespace QtGrbl {

// The user interface language. Swaps the app and Qt translators, keeps the
// choice in appearance.ini next to the theme, and retranslates the QML engine;
// C++ owners of displayed text refresh on languageChanged.
class GrblLanguage : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged FINAL)
    Q_PROPERTY(QStringList languages READ languages CONSTANT FINAL)
public:
    static GrblLanguage *instance();

    // Installs the saved language, or the first supported system UI language,
    // or English. Call once after the application object exists.
    void initialize();

    QString language() const { return m_language; }
    void setLanguage(const QString &language);
    // Language codes with a catalogue, in display order.
    QStringList languages() const;

    void setEngine(QQmlEngine *engine) { m_engine = engine; }

    // appearance.ini: the theme, the language and the saved positions.
    static QString settingsPath();

signals:
    void languageChanged();

private:
    GrblLanguage() = default;
    bool install(const QString &language);

    QString m_language;
    QTranslator m_appTranslator;
    QTranslator m_qtTranslator;
    QPointer<QQmlEngine> m_engine;
};

class QmlGrblLanguage
{
    Q_GADGET
    QML_FOREIGN(GrblLanguage)
    QML_SINGLETON
    QML_NAMED_ELEMENT(GrblLanguage)
public:
    static GrblLanguage *create(QQmlEngine *engine, QJSEngine *)
    {
        // The instance outlives every engine; the latest engine is the one
        // retranslated.
        GrblLanguage::instance()->setEngine(engine);
        QJSEngine::setObjectOwnership(GrblLanguage::instance(), QJSEngine::CppOwnership);
        return GrblLanguage::instance();
    }
};

} // namespace QtGrbl
