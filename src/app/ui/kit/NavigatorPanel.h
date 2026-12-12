// SPDX-License-Identifier: MIT
// Navegador flotante (rediseño v0.14.3, propuesta A1): árbol del proyecto sobre el visor,
// arriba a la izquierda. Máquina, capas (con ojo para ocultarlas), placa, material,
// operaciones y archivos. Un clic elige y resalta; el doble clic abre la sección o la operación;
// se contrae a su cabecera.
#pragma once

#include <QFrame>

class QTreeWidget;
class QTreeWidgetItem;
class QToolButton;

namespace adza::app {

class ProjectModel;

class NavigatorPanel : public QFrame {
    Q_OBJECT
public:
    NavigatorPanel(ProjectModel *model, QWidget *host);

    void setDocumentName(const QString &name);
    void setMachineName(const QString &name);
    /// Plegado a la cabecera.
    void setCollapsed(bool on);
    bool isCollapsed() const;
    QTreeWidget *tree() const { return tree_; }
    /// Busca la fila por su clave (p. ej. "maquina", "capa_0", "operacion_2").
    QTreeWidgetItem *item(const QString &key) const;
    /// Filas marcadas en el color de acento (la sección abierta y lo elegido en ella).
    void setMarked(const QStringList &keys);
    QStringList marked() const { return marked_; }

signals:
    /// Sección de Preparar: maquina, placa, material, capas, colocacion, archivos, programa, secciones.
    void sectionRequested(const QString &key);
    void operationRequested(int index);
    /// Doble clic en un programa G-code (además de abrir su ventana).
    void programRequested(int index);
    /// Un clic: solo elegir y resaltar (clave de la fila; vacía si no tiene).
    void itemSelected(const QString &key);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void rebuild();
    void place();
    void applyMarks();
    QStringList marked_;
    ProjectModel *model_;
    QWidget *host_;
    QTreeWidget *tree_;
    QToolButton *collapse_;
    QString docName_ = QStringLiteral("Sin título");
    QString machine_;
};

} // namespace adza::app
