// SPDX-License-Identifier: MIT
#include "CommandRegistry.h"

#include "ui/Icons.h"

#include <QAction>
#include <QSettings>
#include <QWidget>

namespace adza::app {

namespace {
QString settingKey(const QString &id)
{
    return QStringLiteral("atajos/") + id;
}
} // namespace

CommandRegistry::CommandRegistry(QWidget *host) : QObject(host), host_(host) {}

QAction *CommandRegistry::add(const CommandSpec &spec, std::function<void()> run)
{
    if (QAction *existing = actions_.value(spec.id))
        return existing;
    auto *a = new QAction(host_);
    adopt(a, spec);
    if (run)
        connect(a, &QAction::triggered, a, [run] { run(); });
    return a;
}

QAction *CommandRegistry::adopt(QAction *a, const CommandSpec &spec)
{
    if (!a || spec.id.isEmpty())
        return a;
    if (!actions_.contains(spec.id))
        order_ << spec.id;
    specs_.insert(spec.id, spec);
    actions_.insert(spec.id, a);
    a->setObjectName(spec.id);   // el registro de uso identifica el comando por su id
    a->setText(spec.name);
    if (!spec.icon.isEmpty() && icons::exists(spec.icon))
        a->setIcon(icons::icon(spec.icon));
    if (spec.checkable)
        a->setCheckable(true);
    a->setShortcutContext(Qt::WindowShortcut);
    if (host_ && !host_->actions().contains(a))
        host_->addAction(a);     // el atajo funciona aunque el comando no esté en ningún menú visible
    applyShortcut(spec.id);
    return a;
}

QAction *CommandRegistry::action(const QString &id) const
{
    return actions_.value(id);
}

CommandSpec CommandRegistry::spec(const QString &id) const
{
    return specs_.value(id);
}

QStringList CommandRegistry::ids(const QString &tab, const QString &group) const
{
    if (tab.isEmpty() && group.isEmpty())
        return order_;
    QStringList out;
    for (const QString &id : order_) {
        const CommandSpec &s = specs_[id];
        if ((tab.isEmpty() || s.tab == tab) && (group.isEmpty() || s.group == group))
            out << id;
    }
    return out;
}

QKeySequence CommandRegistry::shortcut(const QString &id) const
{
    QSettings st;
    const QString key = settingKey(id);
    if (st.contains(key))
        return QKeySequence(st.value(key).toString(), QKeySequence::PortableText);
    return specs_.value(id).shortcut;
}

void CommandRegistry::setShortcut(const QString &id, const QKeySequence &seq)
{
    if (!specs_.contains(id))
        return;
    QSettings().setValue(settingKey(id), seq.toString(QKeySequence::PortableText));
    applyShortcut(id);
    emit shortcutChanged(id);
}

void CommandRegistry::resetShortcut(const QString &id)
{
    if (!specs_.contains(id))
        return;
    QSettings().remove(settingKey(id));
    applyShortcut(id);
    emit shortcutChanged(id);
}

QHash<QString, QStringList> CommandRegistry::conflicts() const
{
    QHash<QString, QStringList> byKey;
    for (const QString &id : order_) {
        const QKeySequence k = shortcut(id);
        if (!k.isEmpty())
            byKey[k.toString(QKeySequence::PortableText)] << id;
    }
    for (auto it = byKey.begin(); it != byKey.end();)
        it = it.value().size() > 1 ? std::next(it) : byKey.erase(it);
    return byKey;
}

QString CommandRegistry::tooltipFor(const CommandSpec &spec, const QKeySequence &k)
{
    QString t = spec.name;
    if (!k.isEmpty())
        t += QStringLiteral(" (%1)").arg(k.toString(QKeySequence::NativeText));
    if (!spec.tip.isEmpty())
        t += QLatin1Char('\n') + spec.tip;
    return t;
}

void CommandRegistry::applyShortcut(const QString &id)
{
    QAction *a = actions_.value(id);
    if (!a)
        return;
    const QKeySequence k = shortcut(id);
    a->setShortcut(k);
    a->setToolTip(tooltipFor(specs_.value(id), k));
}

} // namespace adza::app
