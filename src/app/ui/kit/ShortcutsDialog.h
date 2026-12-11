// SPDX-License-Identifier: MIT
// Atajos de teclado reasignables (rediseño v0.14): todos los comandos del registro con su
// atajo, buscador, edición en la propia fila (QKeySequenceEdit), «restablecer» por fila y
// para todos, y los atajos repetidos resaltados. Los cambios se guardan al momento
// (`atajos/<id>` en la configuración) a través de CommandRegistry.
#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QTableWidget;

namespace adza::app {

class CommandRegistry;

class ShortcutsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ShortcutsDialog(CommandRegistry *registry, QWidget *parent = nullptr);

    /// Fila de un comando (−1 si está oculto por el buscador o no existe).
    int rowOf(const QString &id) const;
    QTableWidget *table() const { return table_; }

private:
    void rebuild();
    void refreshConflicts();
    CommandRegistry *reg_;
    QLineEdit *search_;
    QTableWidget *table_;
    QLabel *status_;
};

} // namespace adza::app
