// SPDX-License-Identifier: MIT
// Página de inicio (rediseño v0.14): proyectos recientes y creación rápida.
//
//  ┌──────────┬────────────────────────────────────────────────────────────┐
//  │ Adza     │ [Buscar proyectos]                     [Abrir…] [Nuevo]   │
//  │ ▸ Inicio │ NUEVO     [PCB desde Gerber] [ZIP] [G-code] [Vacío]       │
//  │ Herram.  │ RECIENTES [miniatura] [miniatura] [miniatura] …           │
//  │ Máquinas │                                                            │
//  └──────────┴────────────────────────────────────────────────────────────┘
#pragma once

#include <QWidget>

class QGridLayout;
class QLabel;
class QLineEdit;
class QToolButton;

namespace adza::app {

class HomePage : public QWidget
{
    Q_OBJECT
public:
    explicit HomePage(QWidget *parent = nullptr);

    /// Vuelve a leer los proyectos recientes.
    void refresh();
    /// Tarjetas de recientes visibles (tras el filtro de búsqueda).
    int visibleRecentCount() const;
    QLineEdit *searchBox() const { return search_; }

signals:
    /// "gerber", "zip", "gcode" o "vacio".
    void createRequested(const QString &kind);
    void openRequested(const QString &path);
    void browseRequested();
    void toolsRequested();
    void machinesRequested();

protected:
    void showEvent(QShowEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    void rebuildRecents();
    int columns() const;
    int lastColumns_ = 0;
    QLineEdit *search_ = nullptr;
    QWidget *recentHost_ = nullptr;
    QGridLayout *recentGrid_ = nullptr;
    QLabel *empty_ = nullptr;
    QList<QToolButton *> recentCards_;
};

} // namespace adza::app
