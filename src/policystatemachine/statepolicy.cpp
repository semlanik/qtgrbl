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

#include "statepolicy.h"

#include <QLoggingCategory>
#include <QPointer>
#include <QQuickItem>

// Traces every policy check; off by default (QT_LOGGING_RULES="qtgrbl.policy.debug=true").
Q_STATIC_LOGGING_CATEGORY(PolicyTrace, "qtgrbl.policy", QtWarningMsg)

void StatePolicyCollection::enterState(const QString &state)
{
    m_stateList.append(state);
    scheduleEvaluation();
}

void StatePolicyCollection::exitState(const QString &state)
{
    qCDebug(PolicyTrace) << "StatePolicyCollection::exitState(" << state;
    m_stateList.removeAll(state);
    scheduleEvaluation();
}

void StatePolicyCollection::scheduleEvaluation()
{
    if (m_evaluationPending)
        return;
    m_evaluationPending = true;
    // Apply the final active configuration, not the gap between leaf states.
    // Disabling a control in that gap would cancel a held mouse/button grab.
    QMetaObject::invokeMethod(
        this,
        [this] {
            m_evaluationPending = false;
            const auto policies = m_policies;
            for (const auto &policy : policies)
                execPolicy(policy);
        },
        Qt::QueuedConnection);
}

void StatePolicyCollection::execPolicy(StatePolicyAttached *policy)
{
    if (policy == nullptr) {
        return;
    }

    auto item = qobject_cast<QQuickItem *>(policy->parent());
    if (item == nullptr) {
        return;
    }

    const auto &allowed = policy->allowedList();
    const auto &forbidden = policy->forbiddenList();

    bool result = allowed.isEmpty();
    for (const auto &policy : allowed) {
        qCDebug(PolicyTrace) << "check" << policy << "in " << m_stateList;
        if (m_stateList.contains(policy)) {
            result = true;
            break;
        }
    }

    for (const auto &policy : forbidden) {
        qCDebug(PolicyTrace) << "check" << policy << "in " << m_stateList;
        if (m_stateList.contains(policy)) {
            result = false;
            break;
        }
    }

    qCDebug(PolicyTrace) << "Execute policy for states: " << item->objectName() << "stateList:" << m_stateList
             << " allowed: " << allowed << " forbidden: " << forbidden << "result: " << result;
    item->setEnabled(result);
}

void StatePolicyAttached::setAllowed(QString allowed)
{
    if (m_allowed == allowed)
        return;

    m_allowed = allowed;
    m_allowedList = m_allowed.split(u'|', Qt::SkipEmptyParts);
    emit allowedChanged(m_allowed);
}

void StatePolicyAttached::setForbidden(QString forbidden)
{
    if (m_forbidden == forbidden)
        return;

    m_forbidden = forbidden;
    m_forbiddenList = m_forbidden.split(u'|', Qt::SkipEmptyParts);
    emit forbiddenChanged(m_forbidden);
}

void StatePolicyCollection::add(StatePolicyAttached *policy)
{
    if (!policy)
        return;
    m_policies.removeIf([](const auto &entry) { return entry.isNull(); });
    if (m_policies.contains(policy))
        return;
    m_policies.append(policy);
    // The policy is the sender: destruction disconnects these callbacks before
    // their captured pointer can be used again. The collection owns the context.
    connect(policy, &StatePolicyAttached::allowedChanged, this,
            [this, policy] { execPolicy(policy); });
    connect(policy, &StatePolicyAttached::forbiddenChanged, this,
            [this, policy] { execPolicy(policy); });
    execPolicy(policy);
}

StatePolicyAttached *StatePolicy::qmlAttachedProperties(QObject *object)
{
    auto policy = new StatePolicyAttached(object);
    StatePolicyCollection::instance()->add(policy);
    return policy;
}
