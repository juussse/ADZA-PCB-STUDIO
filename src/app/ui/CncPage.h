// SPDX-License-Identifier: MIT
// Pestaña Control CNC, al estilo de Candle:
//
//   * izquierda: visualizador (el mismo de la simulación, en modo «en vivo»)
//     con el programa cargado y la herramienta en la posición que le ha
//     mandado el envío; debajo, el programa línea a línea con su estado y la
//     respuesta de GRBL, y los botones Cargar / Abrir / Enviar / Pausa / Detener;
//   * derecha: estado y coordenadas, mover ejes y ceros, y pestañas Consola,
//     Calibración (mapa de alturas, fiduciales, bordes) y Correcciones.
//
// Hasta la Etapa G la máquina es SIMULADA (sim::VirtualCnc): todo funciona
// igual, pero nada se mueve de verdad. El enlace es único: la calibración, el
// envío, la consola y los cambios de herramienta usan el mismo.
#pragma once

#include "calib/Sections.h"
#include "calib/Calibration.h"
#include "machine/MachineProfile.h"
#include "services/JogController.h"

#include <QSet>

#include <QAbstractTableModel>
#include <QWidget>

#include <functional>

class QCheckBox;
class QHBoxLayout;
class QGroupBox;
class QComboBox;
class QToolButton;
class QSpinBox;
class QSplitter;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QTabWidget;
class QTableView;
class QKeyEvent;
class QHideEvent;

namespace adza::cam {
struct GcodeFile;
}

namespace adza::app {

class ProjectModel;
class CalibrationPage;
class JobSender;
class SimulatedMachineLink;
class MachineLink;
class GrblMachineLink;
class SendJobDialog;
class FlipDialog;
class SimulationView;
class ToolChangeDialog;

/// Filas del programa para la tabla (vista perezosa: miles de líneas).
class SenderTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    explicit SenderTableModel(JobSender *s, QObject *parent = nullptr);
    int rowCount(const QModelIndex &) const override;
    int columnCount(const QModelIndex &) const override { return 4; }
    QVariant data(const QModelIndex &i, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;

private:
    JobSender *s_;
};

class CncPage : public QWidget {
    Q_OBJECT
public:
    using MachineFn = std::function<machine::MachineProfile()>;
    CncPage(ProjectModel *model, MachineFn machine, QWidget *parent = nullptr);

    CalibrationPage *calibration() const { return calib_; }
    /// Ventanas flotantes sobre el visualizador (como en A1) y pestañas de abajo.
    void showControlWindow();
    void showMachinesWindow();
    void showPanelTab(const QString &title);
    /// Pliega el panel de abajo (programa, consola…) a sus pestañas, o lo abre.
    void setPanelCollapsed(bool collapsed);
    bool isPanelCollapsed() const { return panelCollapsed_; }
    class FloatingPanel *controlWindow() const { return controlWindow_; }
    class FloatingPanel *machinesWindow() const { return machinesWindow_; }
    /// Máquina simulada (siempre existe; activa salvo con GRBL conectado).
    SimulatedMachineLink *machineLink() const { return simLink_; }
    /// Máquina con la que se trabaja ahora (simulada o GRBL).
    MachineLink *activeLink() const { return link_; }
    GrblMachineLink *grblLink() const { return grbl_; }
    /// Puerto especial: emulador de GRBL dentro del programa (sin máquina).
    static constexpr const char *kEmulatorPort = "emulador";
    /// Conecta con GRBL en `port` (nombre del puerto o kEmulatorPort) y la usa.
    bool connectMachine(const QString &port);
    void disconnectMachine();
    /// Vuelve a la máquina simulada (desconecta la real).
    void useSimulatedMachine();
    void refreshPorts();
    /// Movimiento con el teclado (mantener = mover, soltar = parar).
    void setKeyboardJog(bool on);
    bool keyboardJog() const { return keyboardJog_; }
    void setJogKeys(const JogKeys &k);
    const JogKeys &jogKeys() const { return keys_; }
    void openJogKeysDialog();
    /// Home de la máquina ($H, finales de carrera), con confirmación.
    void homeMachine();
    /// Encender (M3, con confirmación) o apagar (M5) el husillo a mano. En modo
    /// láser, el láser a la potencia indicada (%).
    void toggleSpindle();
    /// Modo láser de GRBL ($32): el de la máquina conectada (o el de la simulada).
    bool laserMode() const;
    /// Cambia el modo láser ($32=1/0; y $30 si el láser no comparte la escala del
    /// husillo). Con `ask`, pide confirmación. Adapta la interfaz.
    bool setLaserMode(bool on, bool ask = true);
    /// Pone la máquina en el modo que necesita el archivo (si el perfil lo permite).
    bool ensureModeFor(const cam::GcodeFile &f);
    /// Puntero láser: M3 con la S del puntero del perfil / M5.
    bool setLaserPointer(bool on);
    bool laserPointerOn() const { return pointerOn_; }
    JogController *jogController() const { return jog_; }
    /// Velocidad del emulador (pruebas y ensayos).
    void setEmulatorTimeScale(double f) { emulatorScale_ = f; }
    JobSender *sender() const { return sender_; }
    SimulationView *visualizer() const { return view_; }

    // Correcciones
    void setHeightMapEnabled(bool on);
    void setAlignMethod(calib::AlignMethod m);
    /// Avisos con la configuración actual (sin conocer aún la zona de corte).
    std::vector<calib::Notice> currentNotices() const;

    // Envío
    /// Genera el trabajo de la secuencia (con las correcciones activas) y lo carga.
    bool loadProjectJob();
    /// Corte por secciones: carga el corte de la sección `k` (sus trayectorias, llevadas a la
    /// colocación medida con sus fiduciales) o el taladrado de los fiduciales (primera colocación,
    /// con los bordes medidos). Al terminar (o al detenerlo) se marcan las trayectorias hechas.
    bool loadSectionJob(int k);
    bool loadFiducialDrillJob();
    /// Lo que está cargado: −1 otro trabajo, −2 el taladrado de los fiduciales, k ≥ 0 la sección k.
    int sectionJob() const { return sectionJob_; }
    void loadFiles(const std::vector<cam::GcodeFile> &files, const QString &source);
    /// Empieza a enviar (avisos de calibración y lista de seguridad antes).
    bool startJob();
    /// «Enviar a la CNC…»: carga el trabajo del proyecto (o usa el abierto) y
    /// muestra el diálogo de envío; al aceptarlo empieza el primer archivo.
    bool openSendDialog();
    /// Pruebas sin operador: qué hacer en el diálogo de envío.
    void setSendDialogHandler(std::function<bool(SendJobDialog &)> h) { sendDialogHandler_ = std::move(h); }
    void pauseOrResume();
    void stopJob();
    /// Pausa entre archivos con la ventana de cambio de herramienta (o de volteo)
    /// cerrada sin continuar: el archivo pendiente (-1 = ninguno).
    int pendingFile() const { return pendingFile_; }
    /// Vuelve a la ventana de la pausa entre archivos, donde se dejó.
    bool resumePending();
    /// Láser: posición (trabajo) del agujero de referencia para la cara `side`, con la
    /// alineación activa. False si el proyecto no tiene esa operación.
    bool laserRefHoleWork(board::MachiningSide side, double &x, double &y) const;
    /// Factor de velocidad del ensayo con la máquina simulada.
    void setSimulationSpeed(double f);
    /// Cero de trabajo en los ejes indicados (no mientras se envía un programa).
    bool setWorkZero(bool x, bool y, bool z);
    /// Orden manual desde la consola.
    void sendConsole(const QString &line);
    QString consoleText() const;
    /// Pruebas sin operador: qué hacer en la ventana de cambio de herramienta.
    void setToolChangeHandler(std::function<bool(ToolChangeDialog &)> h) { toolChangeHandler_ = std::move(h); }
    /// Pruebas sin operador: qué hacer en el volteo guiado (doble cara).
    void setFlipHandler(std::function<bool(FlipDialog &)> h) { flipHandler_ = std::move(h); }

signals:
    /// «Exportar G-code con correcciones…»
    void exportRequested();
    /// Desde «Ajustes de GRBL»: copiar velocidades y recorridos de la máquina al perfil.
    void profileUpdateRequested(const machine::MachineProfile &profile);
    /// Texto corto para la barra de estado («CNC: En reposo · GRBL 1.1h en COM3»).
    void machineStatusChanged(const QString &text);
    /// Calibración → «Definir posiciones en Operaciones».
    void editFiducialsRequested();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    double stepValue() const;
    void refreshManualLimits();
    void refreshSpindleButton();
    QWidget *buildCorrections();
    QWidget *buildMachines();
    void refreshMachines();
    void setActiveLink(MachineLink *link);
    void compareWithProfile();
    void openGrblSettings();
    bool handleJogKey(QKeyEvent *ke);
    void applyJog();
    void releaseKeys();
    void refreshKeysInfo();
    void refreshCorrections();
    void storeCorrections();
    void updateLive();
    void updateState();
    void pushJobToView();
    void onFileFinished(int index);
    /// Ventanas de la pausa entre archivos (volteo y cambio de herramienta) para pendingFile_.
    void continuePending();
    /// Conecta la casilla «Mover con el teclado» de una ventana con la de Dispositivo.
    void bindKeyboardCheck(class QCheckBox *c);
    bool confirmFile(int index);
    void appendConsole(const QString &t);
    bool beginFile(int index);

    ProjectModel *model_;
    MachineFn machineFn_;
    MachineLink *link_ = nullptr;
    SimulatedMachineLink *simLink_ = nullptr;
    GrblMachineLink *grbl_ = nullptr;
    double emulatorScale_ = 1.0;
    QComboBox *portCombo_ = nullptr;
    QPushButton *connectBtn_ = nullptr, *settingsBtn_ = nullptr, *homeBtn_ = nullptr;
    QLabel *connInfo_ = nullptr, *ovLabel_ = nullptr;
    QWidget *realtimeBox_ = nullptr;
    JogController *jog_ = nullptr;
    JogKeys keys_;
    QSet<int> pressed_;
    bool slow_ = false, keyboardJog_ = false;
    QPushButton *keyboardBtn_ = nullptr;
    QLabel *keysInfo_ = nullptr;
    QLabel *simCardLabel_ = nullptr, *realCardLabel_ = nullptr;
    JobSender *sender_;
    SimulationView *view_;
    CalibrationPage *calib_;
    SenderTableModel *table_;
    std::function<bool(ToolChangeDialog &)> toolChangeHandler_;
    std::function<bool(SendJobDialog &)> sendDialogHandler_;
    std::function<bool(FlipDialog &)> flipHandler_;
    QString source_;
    bool updating_ = false;
    bool projectJob_ = false;
    // Corte por secciones: programas cargados y de qué trayectoria es cada línea
    int sectionJob_ = -1;
    std::vector<geo::Point> drillCenters_;   ///< taladrado de los fiduciales cargado (trabajo)
    bool drillNominal_ = false;              ///< …con la colocación nominal (sin 1a)
    std::vector<calib::SectionProgram> sectionPrograms_;
    std::vector<std::vector<int>> sectionLineMaps_;   ///< línea del archivo enviado → línea del programa de la sección
    std::string sectionKey_;
    size_t sectionTrajectoryCount_ = 0;
    std::vector<char> sectionFileDone_;
    std::vector<std::pair<int, double>> sectionFileGroups_;   ///< programa y Ø de cada archivo de la sección
    /// Por programa (en el orden de la lista): marcado «No mezclar» en el plan.
    std::vector<char> noMixFlags() const;
    /// Recuerda lo último cortado (programa y herramienta del archivo `file`).
    void noteLastCut(int file);
    /// Marca hechas las trayectorias del archivo `file`: todas (terminado) o las confirmadas por GRBL.
    void markSectionProgress(int file, bool finished);

    // Visualizador y programa
    QComboBox *speed_, *fileCombo_;
    QToolButton *planBtn_, *threeDBtn_, *follow_, *zoomTool_;
    QTableView *program_;
    QLabel *programInfo_, *progress_, *remaining_;
    QProgressBar *bar_;
    QPushButton *btnSend_, *btnPause_, *btnStop_;
    int pendingFile_ = -1;            ///< archivo que espera tras la pausa entre archivos
    bool pendingFlipDone_ = false;    ///< el volteo de esa pausa ya se completó
    bool pendingFlipFresh_ = true;    ///< la ventana de volteo aún no se abrió en esa pausa
    bool pendingZSet_ = false;        ///< el cero Z ya se fijó en la ventana de cambio
    bool pendingLaserSet_ = false;    ///< el origen del láser ya se fijó en esa pausa
    bool pendingLaserFresh_ = true;   ///< la pausa del láser aún no se abrió (se olvidan bordes viejos)
    // Estado y control
    QLabel *state_, *work_, *machinePos_;
    QLabel *tile_[3];
    QTabWidget *panelTabs_;
    QWidget *viewHost_ = nullptr;
    QGroupBox *programBox_ = nullptr;
    QGroupBox *jobBox_ = nullptr;
    ::QHBoxLayout *rootLayout_ = nullptr;
    class FloatingPanel *controlWindow_ = nullptr;
    class FloatingPanel *machinesWindow_ = nullptr;
    QComboBox *step_;
    QSplitter *mainSplit_ = nullptr, *rightSplit_ = nullptr;
    bool userSplit_ = false;   ///< el usuario movió un divisor: se respeta su reparto
    bool panelCollapsed_ = false;   ///< panel de abajo plegado a sus pestañas
    QToolButton *panelToggle_ = nullptr;
    QSpinBox *manualFeed_ = nullptr, *spindleRpm_ = nullptr;
    QPushButton *spindleBtn_ = nullptr;
    QPushButton *laserModeBtn_ = nullptr, *pointerBtn_ = nullptr;
    QLabel *spindleLabel_ = nullptr;
    bool simLaserMode_ = false;       ///< modo láser de la máquina simulada
    bool pointerOn_ = false;
    bool laserAsked_ = false;         ///< ya se confirmó el cambio automático de modo en esta sesión
    int laserPercent_ = 10;           ///< potencia del láser al encenderlo a mano (%)
    int spindleValue_ = 10000;        ///< RPM al encenderlo a mano
    void refreshSpindleUi();
    // Consola
    QPlainTextEdit *console_;
    QLineEdit *consoleIn_;
    QCheckBox *consoleProgram_;
    // Correcciones
    QCheckBox *heightMap_;
    QRadioButton *none_, *fid_, *edges_;
    QCheckBox *share_;
    QDoubleSpinBox *segment_;
    QLabel *hmState_, *alignState_;
    QListWidget *notices_;
    QLabel *correctionsMini_ = nullptr;
    QList<QWidget *> machineCards_;
};

} // namespace adza::app
