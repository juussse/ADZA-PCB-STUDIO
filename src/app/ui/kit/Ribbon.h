// SPDX-License-Identifier: MIT
// Cinta de comandos (rediseño v0.13, fase 2).
//
// Tres franjas: barra de aplicación (menú ≡, accesos rápidos, nombre del proyecto…), fila de
// pestañas (tipo carpeta, la activa con una barra del color de acento arriba) y fila de grupos.
// Cada grupo muestra sus comandos principales como iconos grandes y, debajo, su nombre con ▾:
// al pulsarlo se despliegan todos los comandos del grupo con icono, nombre y atajo. Los botones
// usan las acciones del registro de comandos, así que el mismo comando se ve y se comporta igual
// en la cinta, los menús y los atajos.
#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QHBoxLayout;
class QVBoxLayout;
class QPushButton;
class QStackedWidget;
class QToolButton;
class QButtonGroup;

namespace adza::app {

class CommandRegistry;

class Ribbon : public QWidget {
    Q_OBJECT
public:
    explicit Ribbon(CommandRegistry *commands, QWidget *parent = nullptr);

    /// Franja superior: se añaden aquí el menú de la aplicación y los accesos rápidos.
    QHBoxLayout *appBar() const { return appBar_; }
    /// Lado izquierdo de la fila de pestañas (selector de modo de trabajo).
    QHBoxLayout *tabLead() const { return tabLead_; }
    /// Columna a la izquierda que abarca pestañas y grupos (el selector de modo, como en A1).
    QVBoxLayout *leadColumn() const { return leadColumn_; }

    /// Añade una pestaña; devuelve su botón (el texto se muestra en mayúsculas).
    QPushButton *addTab(const QString &key, const QString &title);
    /// Añade un grupo a la pestaña `tabKey`: `big` = comandos con icono grande (los más usados),
    /// `menu` = todos los del desplegable (si se omite, los mismos que `big`).
    QWidget *addGroup(const QString &tabKey, const QString &name, const QStringList &big,
                      const QStringList &menu = QStringList());
    void setCurrentTab(int index);
    int currentTab() const;
    int tabCount() const { return static_cast<int>(tabs_.size()); }
    QPushButton *tabButton(int index) const { return tabs_.value(index); }
    /// Botón grande de un comando en la cinta (nulo si no está).
    QToolButton *commandButton(const QString &id) const;
    /// Botón «NOMBRE ▾» de un grupo.
    QToolButton *groupButton(const QString &tabKey, const QString &name) const;

signals:
    void tabClicked(int index);

private:
    CommandRegistry *commands_;
    QHBoxLayout *appBar_;
    QHBoxLayout *tabLead_;
    QVBoxLayout *leadColumn_ = nullptr;
    QHBoxLayout *tabRow_;
    QStackedWidget *groups_;
    QButtonGroup *tabGroup_;
    QList<QPushButton *> tabs_;
    QStringList tabKeys_;
    QHash<QString, QHBoxLayout *> groupRows_;
    QHash<QString, QToolButton *> commandButtons_;
    QHash<QString, QToolButton *> groupButtons_;
};

} // namespace adza::app
