// SPDX-License-Identifier: MIT
// Monitoreo del flujo de trabajo: observa toda la interfaz (filtro de eventos de la
// aplicación) y pasa al registro de uso (services/UsageLog) lo que hace el usuario, sin que
// cada página tenga que anotarlo: clics en botones, opciones de menú, atajos de teclado,
// listas desplegables, pestañas internas, valores editados, ventanas que se abren y cierran
// (con su duración y cómo se cerraron), interacción con los visores (agrupada), periodos de
// inactividad y la aplicación en primer o segundo plano.
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>

class QAction;
class QTimer;
class QWidget;

namespace adza::app {

class UsageMonitor : public QObject {
    Q_OBJECT
public:
    explicit UsageMonitor(QObject *parent = nullptr);
    ~UsageMonitor() override;

    /// Descripción breve de un control para el registro: texto visible, nombre interno,
    /// ayuda emergente, clase y su ubicación (grupos, pestañas y ventana que lo contienen).
    static QJsonObject describe(const QWidget *w);
    /// Texto sin «&» de los atajos de menú ni puntos suspensivos.
    static QString cleanText(QString s);

    /// Segundos sin actividad a partir de los cuales se anota un periodo de inactividad.
    static constexpr int kIdleSeconds = 90;

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;

private:
    void hook(QWidget *w);
    void onWindowShown(QWidget *w);
    void onWindowHidden(QWidget *w);
    void noteViewInteraction(QWidget *viewer, bool wheel);
    void flushView();
    void noteInput();

    QHash<QWidget *, qint64> windowSince_;
    QElapsedTimer clock_;
    qint64 lastInput_ = 0;
    // Interacción con un visor, agrupada en ráfagas
    QPointer<QWidget> viewWidget_;
    int viewWheel_ = 0, viewDrags_ = 0;
    qint64 viewStart_ = 0;
    QTimer *viewTimer_;
    // Una opción de submenú se emite en cada menú padre: se anota una vez
    QPointer<QAction> lastMenuAction_;
    qint64 lastMenuAt_ = -1000;
};

} // namespace adza::app
