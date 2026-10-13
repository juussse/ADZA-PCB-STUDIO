// SPDX-License-Identifier: MIT
// Biblioteca de herramientas persistente (un JSON compartido por todos los
// proyectos). Los proyectos guardarán una copia de las herramientas que usen.
#pragma once

#include "tools/Tool.h"

#include <QJsonObject>
#include <QString>

#include <vector>

namespace adza::app {

QJsonObject toJson(const tools::Tool &t);
tools::Tool toolFromJson(const QJsonObject &o, QString *error = nullptr);

class ToolLibraryStore {
public:
    /// `filePath` vacío = <datos de la aplicación>/tools.json
    explicit ToolLibraryStore(QString filePath = {});

    QString filePath() const { return path_; }
    /// Carga la biblioteca; si no existe, crea la inicial. Si el archivo está
    /// dañado devuelve la inicial y describe el problema en `error` (el
    /// archivo dañado no se sobrescribe hasta que se guarde explícitamente).
    std::vector<tools::Tool> load(QString *error = nullptr) const;
    bool save(const std::vector<tools::Tool> &tools, QString *error = nullptr) const;

private:
    QString path_;
};

} // namespace adza::app
