// SPDX-License-Identifier: MIT
// Persistencia de perfiles de máquina en JSON (un archivo por perfil).
#pragma once

#include "machine/MachineProfile.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace adza::app {

QJsonObject toJson(const machine::MachineProfile &p);
/// Lee un perfil; los campos ausentes toman el valor por defecto. `error`
/// describe el primer problema de formato encontrado.
machine::MachineProfile profileFromJson(const QJsonObject &o, QString *error = nullptr);

class MachineProfileStore {
public:
    /// `directory` vacío = carpeta de datos de la aplicación /machines.
    explicit MachineProfileStore(QString directory = {});

    QString directory() const { return dir_; }

    /// Nombres (campo `name`) de los perfiles guardados, ordenados.
    QStringList names() const;
    bool load(const QString &name, machine::MachineProfile &out, QString *error = nullptr) const;
    /// Guarda (crea o reemplaza). Si `previousName` difiere de p.name, elimina
    /// el archivo anterior (renombrado).
    bool save(const machine::MachineProfile &p, QString *error = nullptr, const QString &previousName = {});
    bool remove(const QString &name);

    QString activeName() const;
    void setActiveName(const QString &name);

    /// Crea el perfil de la Genmitsu 3020-PRO MAX V2 si no hay ninguno y lo
    /// marca como activo. Devuelve true si lo creó.
    bool ensureDefault();

    /// Nombre de archivo seguro para un nombre de perfil.
    static QString fileNameFor(const QString &name);

private:
    QString dir_;
    QString pathFor(const QString &name) const;
};

} // namespace adza::app
