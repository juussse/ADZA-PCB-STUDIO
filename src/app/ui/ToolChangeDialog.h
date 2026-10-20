// SPDX-License-Identifier: MIT
// Ventana emergente entre dos archivos del trabajo: indica qué hacer (cambiar
// la herramienta, voltear la placa…), permite mover los ejes, volver a fijar
// el cero Z con la sonda de continuidad o con el método del papel, y pasar al
// archivo siguiente cuando el usuario lo decida.
#pragma once

#include "calib/Calibration.h"
#include "cam/GrblPost.h"
#include "machine/MachineProfile.h"

#include <QDialog>
#include <QPointF>

#include <functional>
#include <vector>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;

namespace adza::app {

class MachineLink;

class ToolChangeDialog : public QDialog {
    Q_OBJECT
public:
    /// `link` puede ser nulo o estar desconectado: entonces el diálogo solo
    /// indica los pasos y el usuario los hace con su programa de envío.
    ToolChangeDialog(const cam::GcodeFile &next, const machine::MachineProfile &machine, MachineLink *link,
                     QWidget *parent = nullptr);

    bool zCalibrated() const { return zSet_; }
    /// Al volver a abrir la ventana tras cerrarla: el cero Z ya se fijó.
    void setZCalibrated(bool on);

    /// Punto de referencia (trabajo): donde se fija el cero Z de la herramienta nueva
    /// (el del mapa de alturas: allí su corrección vale 0). `what` lo describe.
    void setReferencePoint(double x, double y, const QString &what);
    bool hasReferencePoint() const { return hasRef_; }
    /// Va al punto de referencia: sube a la altura segura si está más abajo y se
    /// desplaza en X Y. Devuelve false si no hay conexión o la máquina se detuvo.
    bool goToReference();
    /// Ir al punto de referencia al mostrarse la ventana.
    void setAutoGoToReference(bool on) { autoRef_ = on; }
    /// Láser: agujero de referencia (coordenadas de trabajo). Muestra el paso «Origen
    /// del láser»: centrar el haz en el agujero y fijar X Y = las del agujero.
    void setLaserOrigin(double x, double y);
    bool hasLaserOrigin() const { return hasLaser_; }
    /// Fija el origen: la posición actual pasa a ser la del agujero (G10 L20 P1 X Y).
    bool assignLaserOrigin();
    bool laserOriginSet() const { return laserSet_; }
    void setLaserOriginSet(bool on);
    /// Láser: alineación por los bordes inferior e izquierdo marcados a mano con el haz.
    /// `width`, `height` = medidas de la placa (material); `spot` = diámetro del punto.
    /// `onMeasured` recibe el resultado (o uno sin medir si se descarta); `previous`,
    /// lo ya medido en esta pausa.
    void setLaserEdges(double width, double height, double spot,
                       std::function<void(const calib::EdgeResult &)> onMeasured,
                       const calib::EdgeResult *previous = nullptr);
    bool hasLaserEdges() const { return hasLaserEdges_; }
    /// Botón «Puntero láser» (M3 S`s` / M5); la máquina debe estar en modo láser.
    void setLaserPointer(double s);
    bool setPointer(bool on);
    bool pointerOn() const { return pointerOn_; }
    void done(int r) override;
    /// Lleva la máquina al siguiente punto sugerido (3 mm dentro del borde).
    bool goToNextLaserEdgePoint();
    /// Marca la posición actual como punto del borde (inferior y después izquierdo).
    bool markLaserEdgePoint();
    void clearLaserEdges();
    QPointF nextLaserEdgeTarget() const;
    bool laserEdgesDone() const { return edgesDone_; }
    const calib::EdgeResult &laserEdgeResult() const { return edgeResult_; }
    int laserEdgePointsPerEdge() const;
    void setLaserEdgePointsPerEdge(int n);
    /// Casilla «Mover con el teclado» (la conecta la pestaña Dispositivo).
    QCheckBox *keyboardCheck() const { return keys_; }

    /// La ventana se cerró sin continuar ni detener: el trabajo queda en pausa
    /// entre archivos y se puede volver a ella sin perder lo hecho.
    bool postponed() const { return later_; }
    /// «Cerrar y seguir después» (también Esc o cerrar la ventana).
    void closeLater();
    /// Se pulsó «Detener el trabajo».
    bool stopped() const { return stopped_; }
    void reject() override;

    // Acciones (también para las pruebas)
    void jog(double dx, double dy, double dz);
    void raiseToToolChange();
    bool probeZ();               ///< mide con la sonda de continuidad
    void setZWithPaper();        ///< fija Z = espesor del papel en la posición actual
    void setPaperThickness(double t);
    double jogStep() const;
    void setJogStep(double s);
    /// Intenta continuar (pregunta si falta fijar Z). Devuelve true si acepta.
    bool tryContinue();

protected:
    void showEvent(QShowEvent *e) override;

private:
    void sendAll(const std::vector<std::string> &lines, bool *ok = nullptr);
    void refreshPosition();
    void log(const QString &line);

    cam::GcodeFile next_;
    machine::MachineProfile machine_;
    MachineLink *link_;
    bool zSet_ = false;
    bool stopped_ = false, later_ = false;
    bool hasRef_ = false, autoRef_ = false, shown_ = false;
    double refX_ = 0, refY_ = 0;
    bool hasLaser_ = false, laserSet_ = false;
    double laserX_ = 0, laserY_ = 0;
    QGroupBox *laserBox_ = nullptr;
    QTabWidget *laserTabs_ = nullptr;
    QWidget *laserHoleTab_ = nullptr, *laserEdgeTab_ = nullptr;
    QComboBox *edgeCount_ = nullptr;
    QCheckBox *edgeSpot_ = nullptr;
    QLabel *edgeState_ = nullptr;
    bool hasLaserEdges_ = false, edgesDone_ = false, pointerOn_ = false;
    double pointerS_ = 0;
    QPushButton *pointerBtn_ = nullptr;
    double boardW_ = 100, boardH_ = 70, spot_ = 0;
    std::vector<geo::Point> bottomPts_, leftPts_;
    calib::EdgeResult edgeResult_;
    std::function<void(const calib::EdgeResult &)> onEdges_;
    void refreshLaserEdges();
    QLabel *laserInfo_ = nullptr;
    bool lastOk_ = true;
    QString lastReply_;

    QLabel *pos_, *simInfo_, *status_, *refInfo_;
    QPushButton *refBtn_;
    QCheckBox *keys_;
    QComboBox *step_;
    QDoubleSpinBox *feed_, *paper_;
    QTabWidget *zTabs_;
    QPlainTextEdit *log_;
    QList<QPushButton *> machineButtons_;
};

} // namespace adza::app
