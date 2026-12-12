// SPDX-License-Identifier: MIT
// Ventana «Actualizar Adza PCB Studio» (Configuración → Buscar actualizaciones).
#pragma once

#include "services/Updater.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTextBrowser;

namespace adza::app {

class UpdateDialog : public QDialog {
    Q_OBJECT
public:
    explicit UpdateDialog(QWidget *parent = nullptr);
    /// Muestra una publicación ya consultada (p. ej. la búsqueda al iniciar).
    void showRelease(const update::Release &r);
    QString installedVersion() const;

public slots:
    void check();

signals:
    /// El paquete está listo: hay que cerrar el programa y ejecutar `script`.
    void installReady(const QString &script);

private:
    void install();
    void downloaded(const QString &zip);
    void setBusy(bool busy, const QString &status);

    update::Client *client_;
    std::optional<update::Release> release_;
    QLabel *current_, *status_;
    QLineEdit *repo_;
    QTextBrowser *notes_;
    QProgressBar *bar_;
    QPushButton *checkBtn_, *installBtn_;
    QCheckBox *atStart_;
};

} // namespace adza::app
