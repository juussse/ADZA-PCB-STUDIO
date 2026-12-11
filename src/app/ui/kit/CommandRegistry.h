// SPDX-License-Identifier: MIT
// Registro único de comandos (rediseño v0.13, fase 1).
//
// Cada orden que el usuario puede dar (importar, añadir una operación, generar, cambiar de
// vista…) se registra una sola vez con su identificador, nombre, icono, atajo por omisión,
// pestaña y grupo de la cinta. De aquí salen las acciones (QAction) que usan los menús, la
// cinta, los desplegables, las ayudas emergentes, la ventana de atajos y el registro de uso,
// así que un comando se ve y se comporta igual en todos los sitios donde aparece.
//
// El atajo de cada comando se puede cambiar; el elegido se guarda en QSettings
// («atajos/<id>») y gana al de omisión.
#pragma once

#include <QHash>
#include <QKeySequence>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

class QAction;
class QWidget;

namespace adza::app {

struct CommandSpec {
    QString id;          ///< identificador estable, p. ej. "operacion.aislamiento"
    QString name;        ///< texto visible, p. ej. "Aislamiento"
    QString icon;        ///< nombre del icono (icons::icon), vacío = sin icono
    QKeySequence shortcut; ///< atajo por omisión (puede estar vacío)
    QString tab;         ///< pestaña de la cinta: preparar, operaciones, simular, dispositivo, global
    QString group;       ///< grupo de la cinta, p. ej. "CREAR"
    QString tip;         ///< una línea para la ayuda emergente (opcional)
    bool checkable = false;
};

class CommandRegistry : public QObject {
    Q_OBJECT
public:
    /// `host`: la ventana a la que se añaden las acciones (sus atajos valen en toda ella).
    explicit CommandRegistry(QWidget *host);

    /// Crea y registra un comando. Devuelve su acción (propiedad de `host`). Un id repetido
    /// devuelve la acción existente sin cambiarla.
    QAction *add(const CommandSpec &spec, std::function<void()> run = {});
    /// Registra una acción ya creada (la deja con el id, el nombre, el atajo guardado y la
    /// ayuda del registro). Sirve para pasar al registro las acciones existentes.
    QAction *adopt(QAction *action, const CommandSpec &spec);

    QAction *action(const QString &id) const;
    CommandSpec spec(const QString &id) const;
    bool contains(const QString &id) const { return actions_.contains(id); }
    /// Ids en el orden en que se registraron (opcionalmente solo los de una pestaña/grupo).
    QStringList ids(const QString &tab = QString(), const QString &group = QString()) const;

    /// Atajo en uso (el guardado o el de omisión).
    QKeySequence shortcut(const QString &id) const;
    /// Cambia el atajo (se guarda). Una secuencia vacía deja el comando sin atajo.
    void setShortcut(const QString &id, const QKeySequence &seq);
    /// Vuelve al atajo de omisión (borra el guardado).
    void resetShortcut(const QString &id);
    /// Atajos repetidos: secuencia → ids que la usan (solo las que tienen más de uno).
    QHash<QString, QStringList> conflicts() const;

    /// Ayuda emergente estándar: «Nombre (atajo)» y, debajo, la línea de ayuda.
    static QString tooltipFor(const CommandSpec &spec, const QKeySequence &shortcut);

signals:
    void shortcutChanged(const QString &id);

private:
    void applyShortcut(const QString &id);
    QWidget *host_;
    QStringList order_;
    QHash<QString, CommandSpec> specs_;
    QHash<QString, QAction *> actions_;
};

} // namespace adza::app
