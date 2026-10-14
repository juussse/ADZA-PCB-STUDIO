// SPDX-License-Identifier: MIT
// Controles propios de la interfaz (solo texto, sin símbolos):
//   * JogPad: control circular para mover X/Y, con el origen en el centro;
//   * StepIndicator: pasos numerados de un asistente (hecho / actual / pendiente);
//   * JobTimeline: línea de tiempo del trabajo, un tramo por archivo, con los
//     cambios de herramienta y de cara marcados.
#pragma once

#include <QColor>
#include <QFrame>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <vector>

class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;

namespace adza::app {

class JogPad : public QWidget {
    Q_OBJECT
public:
    explicit JogPad(QWidget *parent = nullptr);
    QSize sizeHint() const override { return {176, 176}; }
    QSize minimumSizeHint() const override { return {176, 176}; }

signals:
    /// Dirección del movimiento (−1, 0, +1 en X e Y).
    void jog(int dx, int dy);
    void home();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    QPushButton *xp_, *xm_, *yp_, *ym_, *center_;
};

class StepIndicator : public QWidget {
    Q_OBJECT
public:
    enum class State { Pending, Current, Done };
    explicit StepIndicator(const QStringList &steps, QWidget *parent = nullptr);
    void setState(int step, State s);
    State state(int step) const { return states_.at(step); }
    int count() const { return static_cast<int>(steps_.size()); }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void stepClicked(int step);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;

private:
    QRectF stepRect(int i) const;
    QStringList steps_;
    std::vector<State> states_;
};

class JobTimeline : public QWidget {
    Q_OBJECT
public:
    struct Segment {
        double seconds = 0;
        QString label;          ///< herramienta o título del archivo
        bool toolChange = false; ///< antes de este archivo se cambia la herramienta
        bool sideChange = false; ///< antes de este archivo se voltea la placa
        QColor color;            ///< color de la operación (inválido: tonos de azul marino)
    };
    explicit JobTimeline(QWidget *parent = nullptr);
    void setSegments(const std::vector<Segment> &s);
    const std::vector<Segment> &segments() const { return segs_; }
    /// Archivo en curso y segundos dentro de él.
    void setPosition(int file, double seconds);
    double totalSeconds() const;
    /// Fracción (0..1) del trabajo completo que corresponde a la posición.
    double fraction() const;
    QSize sizeHint() const override { return {600, 52}; }
    QSize minimumSizeHint() const override { return {200, 52}; }

signals:
    void seekRequested(int file, double seconds);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;

private:
    void seekTo(double x);
    QRectF bar() const;
    std::vector<Segment> segs_;
    int file_ = -1;
    double t_ = 0;
};

/// Ventana flotante dentro de una vista: cabecera para arrastrarla, botón de
/// cerrar y, si se pide, de desacoplar (se convierte en una ventana aparte).
class FloatingPanel : public QFrame {
    Q_OBJECT
public:
    FloatingPanel(const QString &title, const QString &iconName, bool detachable, QWidget *parent);
    void setTitle(const QString &title, const QString &iconName = QString());
    /// Coloca `w` dentro (la anterior queda sin padre y se devuelve).
    QWidget *setContent(QWidget *w);
    QWidget *takeContent();
    QWidget *content() const { return content_; }
    /// Coloca la ventana en la esquina superior izquierda (o derecha) de su padre.
    void placeAt(Qt::Corner corner, int margin = 12);
    bool isDetached() const { return detached_; }
    void setDetached(bool on);

signals:
    void closed();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void fitToParent();
    void placeCorner();
    QWidget *header_;
    QLabel *icon_, *title_;
    QToolButton *pop_;
    QScrollArea *scroll_;
    QWidget *content_ = nullptr;
    QPointer<QWidget> home_;
    QPoint dragStart_, posStart_;
    bool dragging_ = false, detached_ = false;
    bool anchored_ = false;
    Qt::Corner anchor_ = Qt::TopRightCorner;
    int margin_ = 12;
};

} // namespace adza::app
