// SPDX-License-Identifier: MIT
// Movimiento continuo mientras se mantiene pulsada una tecla (o un botón).
//
// Con GRBL se usa el método recomendado para el «jog» continuo: se envían
// movimientos manuales cortos ($J=G91 …, 0,1 s de recorrido cada uno) sin ir
// nunca más de 0,3 s por delante de la máquina; al soltar se manda «cancelar movimiento manual»
// (0x85) y GRBL frena al momento. Si el programa se cuelga o se pierde la
// conexión, la máquina se para sola en cuanto agota esos pocos milímetros.
// Con la máquina simulada se avanza un paso corto en cada tic.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QTimer>
#include <QVector3D>

namespace adza::app {

class MachineLink;

/// Teclas y avances del movimiento con el teclado (se guardan en la configuración).
struct JogKeys {
    enum Axis { XPlus, XMinus, YPlus, YMinus, ZPlus, ZMinus, Count };
    int keys[Count] = {Qt::Key_Right, Qt::Key_Left, Qt::Key_Up, Qt::Key_Down, Qt::Key_PageUp, Qt::Key_PageDown};
    double feedXY = 600;    ///< mm/min
    double feedZ = 300;     ///< mm/min
    bool shiftSlow = true;  ///< con Mayús, al 25 %

    static QString axisName(int a);
    /// Dirección de cada tecla (±1 en un eje).
    static QVector3D direction(int a);
    /// Índice del eje de la tecla (−1 si no es ninguna).
    int axisOf(int key) const;
    static JogKeys load();
    void save() const;
};

class JogController : public QObject {
    Q_OBJECT
public:
    explicit JogController(QObject *parent = nullptr);

    void setLink(MachineLink *link);
    /// Empieza o cambia el movimiento: `dir` con componentes −1, 0 o +1.
    void move(const QVector3D &dir, double feedXY, double feedZ);
    /// Suelta: se detiene al momento.
    void stop();
    bool active() const { return active_; }
    QVector3D direction() const { return dir_; }

signals:
    /// El movimiento se detuvo solo (error de GRBL, límite, desconexión).
    void interrupted(const QString &why);

private:
    void tick();
    QString stepCommand(double seconds) const;

    MachineLink *link_ = nullptr;
    QTimer timer_;
    QVector3D dir_;
    double feedXY_ = 600, feedZ_ = 300;
    bool active_ = false;
    QElapsedTimer clock_;
    double sentSeconds_ = 0;  ///< tiempo de movimiento ya enviado (GRBL)
};

} // namespace adza::app
