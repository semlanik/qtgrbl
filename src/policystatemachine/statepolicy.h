/*
 * MIT License
 *
 * Copyright (c) 2020 Alexey Edelev <semlanik@gmail.com>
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

#include <QList>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QStringList>

class StatePolicyAttached : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Only can be created from C++")
    Q_PROPERTY(QString allowed READ allowed WRITE setAllowed NOTIFY allowedChanged)
    Q_PROPERTY(QString forbidden READ forbidden WRITE setForbidden NOTIFY forbiddenChanged)
public:
    StatePolicyAttached(QObject *parent) : QObject(parent) { }

    QString allowed() const { return m_allowed; }

    QString forbidden() const { return m_forbidden; }
    // The '|'-separated state names, split once when set.
    const QStringList &allowedList() const { return m_allowedList; }
    const QStringList &forbiddenList() const { return m_forbiddenList; }

public slots:
    void setAllowed(QString allowed);
    void setForbidden(QString forbidden);

signals:
    void allowedChanged(QString allowed);
    void forbiddenChanged(QString forbidden);

private:
    QString m_allowed;
    QString m_forbidden;
    QStringList m_allowedList;
    QStringList m_forbiddenList;
};

class StatePolicyCollection : public QObject
{
    Q_OBJECT
public:
    StatePolicyCollection() = default;
    static StatePolicyCollection *instance()
    {
        static StatePolicyCollection _instance;
        return &_instance;
    }

    Q_INVOKABLE void enterState(const QString &state);
    Q_INVOKABLE void exitState(const QString &state);

    void add(StatePolicyAttached *policy);

private:
    Q_DISABLE_COPY_MOVE(StatePolicyCollection)

    void execPolicy(StatePolicyAttached *policy);
    void scheduleEvaluation();

    QList<QPointer<StatePolicyAttached>> m_policies;
    QList<QString> m_stateList;
    bool m_evaluationPending = false;
};

struct QmlStatePolicyCollection
{
    Q_GADGET
    QML_FOREIGN(StatePolicyCollection)
    QML_SINGLETON
    QML_NAMED_ELEMENT(StatePolicyCollection)
public:
    static StatePolicyCollection *create(QQmlEngine *, QJSEngine *engine)
    {
        // The instance has to exist before it is used. We cannot replace it.
        Q_ASSERT(StatePolicyCollection::instance());

        // The engine has to have the same thread affinity as the singleton.
        Q_ASSERT(engine->thread() == StatePolicyCollection::instance()->thread());

        // There can only be one engine accessing the singleton.
        if (s_engine)
            Q_ASSERT(engine == s_engine);
        else
            s_engine = engine;

        // Explicitly specify C++ ownership so that the engine doesn't delete
        // the instance.
        QJSEngine::setObjectOwnership(StatePolicyCollection::instance(), QJSEngine::CppOwnership);
        return StatePolicyCollection::instance();
    }

private:
    inline static QJSEngine *s_engine = nullptr;
};

class StatePolicy : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_ATTACHED(StatePolicyAttached)
public:
    static StatePolicyAttached *qmlAttachedProperties(QObject *object);
};
