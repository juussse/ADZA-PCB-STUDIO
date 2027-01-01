// SPDX-License-Identifier: MIT
// Controles propios de la interfaz (solo texto, sin símbolos):
//   * JogPad: rejilla de botones para mover X, Y y Z, con el origen (casa) en el centro;
//   * StepIndicator: pasos numerados de un asistente (hecho / actual / pendiente);
//   * JobTimeline: línea de tiempo del trabajo, un tramo por archivo, con los
//     cambios de herramienta y de cara marcados;
//   * GradientVeil: velo de color en degradado sobre la parte superior de la ventana,
//     que aparece y desaparece de forma progresiva (modo Sender estándar).
#pragma once

#include <QColor>
#include <QFrame>
#include <QPointer>
#include <QScrollArea>
#include <QString>
#include <QWidget>

#include <vector>

class QLabel;
class QPropertyAnimation;
class QPushButton;
class QScrollArea;
class QToolButton;

namespace adza::app {

/// La rueda del ratón sobre un campo numérico, una lista desplegable o un deslizador
/// solo cambia su valor si antes se hizo clic en él (tiene el foco). Si no, la rueda
/// desplaza el panel que lo contiene, como si el campo no estuviera. Además, las ventanas
/// emergentes se ajustan a la pantalla (si no caben, su contenido se desplaza). Se instala
/// una vez para toda la aplicación.
void installWheelGuard();

/// Contenedor para un texto que cambia muy a menudo (posición, línea en curso…).
/// En Qt, cada setText() de una etiqueta dentro de un layout acaba recolocando la
/// ventana entera (y todas sus etiquetas con formato); aquí la etiqueta no tiene
/// layout encima, así que solo se repinta ella. El tamaño pedido sale de `sample`
/// (el texto más ancho esperado) y no cambia con el texto.
class GeometryShield : public QWidget {
public:
    GeometryShield(QLabel *child, const QString &sample, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    QLabel *label() const { return label_; }

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    QLabel *label_;
    QString sample_;
};

/// Área de desplazamiento que pide el tamaño completo de su contenido, pero que, si no
/// cabe, se desplaza en vez de comprimirlo (los botones nunca quedan encimados).
class FitScrollArea : public QScrollArea {
public:
    FitScrollArea(QWidget *content, int minHeight, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

private:
    int minHeight_;
};

class JogPad : public QWidget {
    Q_OBJECT
public:
    /// Con `machineHome`, la casa del centro es el origen de la MÁQUINA ($H, finales de
    /// carrera) y abajo a la izquierda hay otra casa, «work», para ir al cero de trabajo.
    /// Sin él, la casa del centro va al cero de trabajo.
    explicit JogPad(bool machineHome = false, QWidget *parent = nullptr);

signals:
    /// Dirección del movimiento (−1, 0, +1 en X e Y).
    void jog(int dx, int dy);
    /// Dirección en Z (+1 sube, −1 baja).
    void jogZ(int dz);
    /// Ir al cero de trabajo (X0 Y0).
    void home();
    /// Búsqueda del origen de la máquina con los finales de carrera ($H).
    void machineHome();

protected:
    void changeEvent(QEvent *e) override;

private:
    void refreshIcons();
    QPushButton *xp_, *xm_, *yp_, *ym_, *zp_, *zm_, *center_;
    QToolButton *work_ = nullptr;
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
    double drawnX_ = 0;   ///< x del cabezal tal como está dibujado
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
    /// Ocupa todo el alto de su padre (ventana de comando con su propia barra de desplazamiento).
    void setFillHeight(bool on);
    /// Botón «Aceptar» abajo que cierra la ventana (como la ✕, emite closed()).
    void setAcceptButton(bool on);

signals:
    void closed();

protected:
    void showEvent(QShowEvent *e) override;
    void keepContentHeight();
    bool settingMin_ = false;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void fitToParent();
    void fitHeightToContent();
    void placeCorner();
    QWidget *header_;
    QLabel *icon_, *title_;
    QToolButton *pop_;
    QScrollArea *scroll_;
    QWidget *footer_ = nullptr;
    QPushButton *accept_ = nullptr;
    QWidget *content_ = nullptr;
    QPointer<QWidget> home_;
    QPoint dragStart_, posStart_;
    bool dragging_ = false, detached_ = false;
    bool anchored_ = false;
    bool fillHeight_ = false;
    Qt::Corner anchor_ = Qt::TopRightCorner;
    int margin_ = 12;
};

/// Velo de color en degradado vertical sobre la parte superior de su ventana: de `color`
/// arriba a transparente abajo, en una franja de `coverage` de la altura. No recibe el
/// ratón ni el foco: la interfaz de debajo funciona igual. Al mostrarse, el degradado
/// baja desde el borde superior mientras gana intensidad; al ocultarse, sube y se apaga.
class GradientVeil : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal progress READ progress WRITE setProgress)
public:
    explicit GradientVeil(QWidget *window);
    void setColor(const QColor &c);
    void setCoverage(double fraction);
    double coverage() const { return coverage_; }
    /// Muestra u oculta el velo (con animación, o al instante).
    void setShown(bool on, bool animated = true);
    bool isShownTarget() const { return target_; }
    bool isAnimating() const;
    qreal progress() const { return progress_; }
    void setProgress(qreal p);
    static constexpr int kShowMs = 650, kHideMs = 380;

protected:
    void paintEvent(QPaintEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void relayout();

    QColor color_{46, 204, 113, 32};   // la mitad de opaco: tiñe sin tapar botones ni textos
    double coverage_ = 1.0 / 6.0;
    qreal progress_ = 0;
    bool target_ = false;
    QPropertyAnimation *anim_;
};

} // namespace adza::app
