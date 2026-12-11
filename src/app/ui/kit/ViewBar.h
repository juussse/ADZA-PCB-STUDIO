// SPDX-License-Identifier: MIT
// Barra de vista estándar (rediseño v0.13.2): la misma en todos los visores 2D.
//
//   [ cara superior | cara inferior | 3D ]  ·  herramientas de icono  ·  ⋯ ▾      X … Y …
//
// La cara se elige con botones de icono exclusivos (ayuda «Nombre (atajo)»); las
// herramientas son acciones (las del registro de comandos cuando existen) y lo
// secundario va en el desplegable «⋯». Así la vista se ve y se usa igual en
// Preparar, Operaciones y donde se añada otra.
#pragma once

#include <QPointF>
#include <QWidget>

class QAction;
class QHBoxLayout;
class QLabel;
class QMenu;
class QToolButton;

namespace adza::app {

class ViewBar : public QWidget
{
    Q_OBJECT
public:
    enum View { Top = 0, Bottom = 1, ThreeD = 2 };

    explicit ViewBar(bool with3d, QWidget *parent = nullptr);

    /// Marca la vista sin emitir viewRequested.
    void setView(int v);
    int view() const { return view_; }
    /// Ayuda de un botón de vista (p. ej. con el atajo del registro).
    void setViewTip(int v, const QString &tip);
    QToolButton *viewButton(int v) const;

    /// Herramienta de icono (la acción decide icono, ayuda, marcado y estado).
    QToolButton *addTool(QAction *a);
    void addSeparator();
    /// Desplegable «⋯» para lo secundario (se crea al pedirlo).
    QMenu *moreMenu();

    void setCoordinates(const QPointF &w);
    void clearCoordinates();
    QLabel *coordinatesLabel() const { return coords_; }
    /// Como en A1: barra flotante (píldora) centrada abajo sobre `host`, sin coordenadas
    /// (van en la barra de estado). Se recoloca sola al cambiar el tamaño de `host`.
    void floatOver(QWidget *host, int bottomMargin = 14);
    bool isFloating() const { return host_ != nullptr; }

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

signals:
    void viewRequested(int v);

private:
    QHBoxLayout *lay_ = nullptr;
    QHBoxLayout *tools_ = nullptr;
    QToolButton *views_[3] = {nullptr, nullptr, nullptr};
    QToolButton *more_ = nullptr;
    QLabel *coords_ = nullptr;
    int view_ = Top;
    QWidget *host_ = nullptr;
    int bottomMargin_ = 14;
    void placeOverHost();
};

} // namespace adza::app
