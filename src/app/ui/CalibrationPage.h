// SPDX-License-Identifier: MIT
// Panel de calibración (Etapa F) dentro de la pestaña Control CNC: mapa de
// alturas, agujeros fiduciales y bordes de la placa, medidos con las sondas
// sobre la placa real. Usa el enlace con la máquina y el visualizador de la
// pestaña CNC; dibuja sus mediciones como una capa del visualizador.
//
// Hasta la Etapa G la máquina es SIMULADA: una placa «real» desplazada,
// girada, inclinada y ondulada, con los fiduciales taladrados. Sirve para
// ensayar todo el flujo; las mismas rutinas hablarán con GRBL en la Etapa G.
// Las correcciones medidas se activan en la pestaña CNC.
#pragma once

#include "calib/Calibration.h"
#include "calib/ProbeRoutines.h"
#include "calib/Sections.h"
#include "machine/MachineProfile.h"

#include <algorithm>
#include <QMetaObject>
#include <QPointF>
#include <QPolygonF>
#include <QStringList>
#include <QVector3D>
#include <QWidget>

#include <functional>
#include <optional>

class QCheckBox;
class QComboBox;
class QFrame;
class QDoubleSpinBox;
class QLabel;
class QPainter;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTabWidget;

namespace adza::app {

class ProjectModel;
class SimulatedMachineLink;
class MachineLink;
class StepIndicator;

class CalibrationPage : public QWidget {
    Q_OBJECT
public:
    using MachineFn = std::function<machine::MachineProfile()>;
    CalibrationPage(ProjectModel *model, MachineFn machine, MachineLink *link, QWidget *parent = nullptr);
    /// Cambia la máquina (simulada o GRBL real) con la que se mide.
    void setLink(MachineLink *link);
    MachineLink *link() const { return link_; }

    /// Máquina simulada activa (nula con GRBL real).
    SimulatedMachineLink *simulatedMachine() const { return sim_; }
    /// Dibuja las mediciones (placa real simulada, malla del mapa de alturas,
    /// fiduciales, bordes, placa estimada) sobre el visualizador.
    void paintOverlay(QPainter &p, const std::function<bool(double, double, double, QPointF &)> &map, double pxPerMm,
                      bool threeD) const;

    /// Cómo se dibuja el mapa de alturas: colores, relieve exagerado o solo los puntos.
    enum class HeightView { Colors, Relief, Points };
    void setHeightMapView(HeightView v);
    HeightView heightMapView() const;
    /// Exageración del relieve (0 = automática: el desnivel se ve de unos 3 mm).
    void setReliefExaggeration(double k);
    double reliefExaggeration() const;
    /// Ajusta la zona del mapa al área de trabajo (el material de Proyecto, en su
    /// posición real si ya se alineó) más el desfase indicado (negativo = hacia
    /// dentro; por defecto 1 mm dentro del borde), con la misma separación entre puntos.
    void fitHeightMapToBoard();
    void fitHeightMapToWorkArea(double offset);
    /// Desfase del ajuste al área de trabajo (mm; > 0 = fuera del área: material en bruto).
    void setWorkAreaOffset(double mm);
    double workAreaOffset() const;
    /// «Ajustar a espacio PCB»: la zona cubre el G-code mayor de la placa, el del
    /// contorneado final (o el contorno si aún no se generó), sin fiduciales ni el
    /// corte del área de trabajo. Devuelve false si no hay contorno ni contorneado.
    bool fitHeightMapToPcb();
    /// Ventana para cambiar la zona del mapa (desde el volteo o un cambio de herramienta).
    void editHeightMapArea(QWidget *parent);
    /// Punto de referencia que se usará (el del mapa medido de la cara o el previsto).
    QPointF referencePoint(board::MachiningSide s) const;
    /// Recupera un mapa del historial para su cara (el actual queda en el historial).
    void recoverHeightMap(const calib::HeightGrid &grid, board::MachiningSide side, const QString &date,
                          const QString &probe);
    calib::GridSpec heightMapGrid() const;
    void setHeightMapGrid(const calib::GridSpec &g);
    /// Puntos de la rejilla que caen sobre un taladro o fiducial (índices j·nx + i).
    std::vector<int> heightMapHoleConflicts() const;
    /// Cara que se calibra. No se elige: es la primera de la secuencia (con la que
    /// se empieza) o la del archivo que se está enviando (tras el volteo, la inferior).
    board::MachiningSide side() const;
    void setSide(board::MachiningSide s);
    /// Vuelve a seguir la secuencia (primera cara) en lugar de la fijada con setSide().
    void followSequence();
    /// Índice de la sonda del perfil que se usa (-1 = ninguna).
    void selectProbe(int index);
    /// Avance de los movimientos manuales (botones de Mover), mm/min.
    /// Punto de referencia del mapa de alturas: posición de la herramienta / centro de la placa.
    void setReferenceHere();
    void setReferenceCenter();
    void setManualFeed(double f) { manualFeed_ = std::max(1.0, f); }
    double manualFeed() const { return manualFeed_; }

    /// Vuelve a leer el proyecto y el perfil de máquina (sondas incluidas).
    void refresh();
    /// Lista de sondas = las del perfil de máquina actual (cambia al editar el perfil).
    void syncProbes();

protected:
    void showEvent(QShowEvent *e) override;

public:

    // Acciones (también las usan las pruebas)
    void jog(double dx, double dy, double dz);
    void goTo(double x, double y);
    void setXYZeroHere();
    /// Cero de trabajo en los ejes elegidos, en la posición actual (Z: a ojo, sin sonda).
    bool setAxesZeroHere(bool x, bool y, bool z);
    /// Cero Z con la sonda de continuidad en la posición actual.
    bool zeroZWithContinuity();
    void mountSelectedProbe();
    void mountTool();
    bool measureHeightMap();
    void clearHeightMap();
    /// Olvida los bordes medidos en la cara actual.
    void clearEdges();
    void goToReference();
    void suggestFiducials();
    void setFiducialKind(board::FiducialKind k);
    void addFiducialOperation();
    void goToFiducial(int index);
    /// Fiducial fino (o cualquiera): la posición actual de la herramienta es su centro.
    bool assignFiducial(int index);
    /// Fiducial ancho: la sonda 3D mide el centro (busca el agujero si hace falta).
    bool probeFiducial(int index);
    void clearFiducial(int index);
    bool measureEdges();
    /// Placa simulada a partir del proyecto (desplazada, girada, inclinada, con fiduciales).
    void resetSimulatedBoard();

    QString lastLog() const;
    QString lastResult() const;

    /// Lo que hizo la sonda en la última rutina, para dibujarlo: el rastro (trabajo, mm) y los
    /// puntos previstos (rojo), medidos (verde) y fallidos (naranja).
    struct ProbeTrace {
        struct Point {
            double x = 0, y = 0;
            calib::PointState state = calib::PointState::Pending;
        };
        std::vector<Point> points;
        QPolygonF trail;
        bool active = false;   ///< la rutina está en marcha
        bool failed = false;
        QPointF failAt;
    };
    const ProbeTrace &probeTrace() const { return trace_; }
    /// Registro en vivo de la última rutina: cada paso con su orden y la respuesta de GRBL.
    QString routineLog() const;
    /// Retirada del canto mínima en los bordes: radio de la sonda + desviación esperada + 2 mm.
    double edgeRetreatNeeded() const;

    // --- Corte por secciones (modo estándar, pestaña «Secciones») ---------------------
    /// Primera colocación: bordes inferior e izquierdo de la placa (su esquina = X0 Y0 del
    /// programa), en la parte que alcanza la máquina.
    bool measureFirstEdges();
    /// Mide los tres fiduciales de la sección `k` y calcula el ajuste rígido (con residuo).
    /// `fromFiducial` = −1: automático, donde los pone la colocación prevista (la esquina de la
    /// sección en X0 Y0; si la sonda está a menos de 4 mm de uno, desde ahí). 0, 1 o 2: la sonda
    /// ya está sobre ese fiducial (el operador la acercó): se mide desde la posición actual y los
    /// otros se predicen con él (desplazamiento) y con los dos primeros (ajuste). Así X0 Y0 puede
    /// estar en cualquier sitio.
    bool measureSectionFiducials(int k, int fromFiducial = -1);
    /// Dónde se espera el fiducial `f` de la sección `k` (trabajo): con su ajuste medido o, sin él,
    /// con la colocación prevista (esquina en X0 Y0).
    geo::Point predictedSectionFiducial(int k, int f) const;
    /// «Ir al fiducial N previsto» (opcional: solo sirve si la predicción es buena).
    void goToSectionFiducial(int k, int f);
    /// Radio de búsqueda del agujero alrededor de la posición de partida (mm).
    void setSectionSearchRadius(double mm);

    /// Medición guiada (lo normal en cada sección): la sonda está sobre el fiducial `first` (el
    /// operador la acercó); se mide desde ahí y la máquina va (Z seguro, luego XY) a donde se
    /// espera el siguiente y se detiene. El operador lo ve en la vista ampliada, acerca la sonda
    /// si hace falta y confirma con confirmGuidedFiducial(); igual con el tercero (estimado con los
    /// dos medidos). Al terminar, el ajuste rígido con su residuo, como en el automático.
    bool startGuidedFiducials(int k, int first);
    /// «La sonda está sobre FN: medir»: mide el que se espera desde la posición actual (con la
    /// búsqueda en anillo). Si no lo encuentra, la guía sigue: se acerca la sonda y se reintenta.
    bool confirmGuidedFiducial();
    /// Cancela la guía en cualquier paso y deja la máquina en Z seguro.
    void cancelGuidedFiducials();
    /// Fiducial que espera la guía (−1 = no hay guía en marcha).
    int guidedNext() const { return guide_.active && guide_.step < guide_.order.size() ? static_cast<int>(guide_.order[guide_.step]) : -1; }

    /// La placa no se movió desde la primera colocación: la sección `k` usa la alineación de los
    /// bordes de 1a (giro + esquina = X0 Y0) sin medir los fiduciales. Comprueba que el cero de
    /// trabajo XY es el mismo que al medir (si no, avisa y pide confirmar).
    bool useFirstEdgesAlignment(int k);
    /// La placa no se movió desde la última medición (bordes de 1a o fiduciales de una sección):
    /// la sección `k` reutiliza esa alineación (p. ej. para recargar una sección interrumpida).
    bool reuseLastAlignment(int k);
    /// Se midieron los fiduciales con la sección equivocada elegida: la última medición pasa a la
    /// sección `k` y aquella vuelve a como estaba (calib::assignLastMeasurement). Se deshace con
    /// undoAssignMeasurement() (o Edición → Deshacer).
    bool assignLastMeasurement(int k);
    bool canAssignLastMeasurement(int k) const;
    bool undoAssignMeasurement();

    /// Herramienta del taladrado de los fiduciales (broca o fresa, con sus datos).
    calib::FiducialDrillOptions drillOptions() const;
    /// «Taladrar sin medir bordes (suponer esquina en X0 Y0 y sin giro)» marcado.
    bool drillWithoutEdges() const;
    /// «Incluir lo ya hecho (volver a cortar)» marcado.
    bool includeDone() const;
    /// Antes de medir, taladrar o cortar: con la máquina simulada, empieza un ensayo (pregunta si
    /// partir de lo real o de nada; lo del ensayo no se guarda); con la real, lo termina.
    void ensureShopMode();
    /// Pruebas: con false, la máquina simulada trabaja sobre lo real (como antes de la v0.12.2).
    static void setRehearsalOnSimulator(bool on);
    /// «Olvidar» en Dispositivo: lo cortado o las mediciones de la sección `k` (−1 = de todas), con
    /// confirmación. Se deshace con Edición → Deshacer.
    bool forgetCutHere(int k);
    bool forgetMeasurementsHere(int k);
    /// Contacto en la pared de los fiduciales: centro de la bola tantos mm bajo la superficie.
    double wallContactDepth() const;
    /// Profundidad del taladrado de los fiduciales: la escrita o, en «automática», la necesaria.
    double fiducialDrillDepthMm() const;
    /// Avisos de esa profundidad (la bola no tocaría la pared; atraviesa la placa).
    QStringList drillDepthWarnings() const;
    void setDrillWithoutEdges(bool on);
    /// El taladrado de los fiduciales terminó (centros en trabajo). Si fue con la colocación
    /// nominal, guía a medir los fiduciales de la sección 1 (y en la máquina simulada deja los
    /// agujeros donde cayeron).
    void fiducialsDrilled(const std::vector<geo::Point> &workCenters, bool nominal);
    /// Desfase XY de la sonda 3D activa respecto al husillo (lo de su perfil).
    QPointF probeOffset() const;
    /// Quién guarda el perfil de máquina cuando se calibra el desfase de la sonda.
    void setMachineSaver(std::function<void(const machine::MachineProfile &)> f) { machineSaver_ = std::move(f); }
    /// Guarda el desfase en el perfil de la sonda activa (vacío `date` = olvidarlo).
    bool saveProbeOffset(double dx, double dy, const QString &date);
    /// Repetibilidad: mide `n` veces el fiducial `f` de la sección `k` desde donde está la sonda;
    /// devuelve la desviación máxima del centro respecto a la media y la típica (mm).
    bool probeRepeatability(int k, int f, int n, double &maxDev, double &stdDev);
    /// La calibración pendiente del desfase deja de valer (otro corte cargado, búsqueda de origen…).
    /// (También la del desfase láser↔husillo.)
    void invalidatePendingProbeCalibration();

    // --- Secciones con láser: fiduciales finos marcados a mano con el puntero ------------------
    /// Desfase del punto del láser respecto al husillo (el del perfil de máquina: láser = husillo + desfase).
    QPointF laserOffset() const;
    /// Guarda el desfase láser↔husillo en el perfil de máquina (vacío `date` = olvidarlo).
    bool saveLaserOffset(double dx, double dy, const QString &date);
    /// Marcado guiado: el haz del puntero está centrado en el fiducial `first` de la sección `k`
    /// (el operador lo acercó). Se marca ahí; la máquina lleva el haz (solo XY, sin tocar Z) a donde
    /// espera el siguiente y espera a confirmLaserMark(); igual con el tercero. Al terminar, el
    /// ajuste rígido con su residuo. Si los fiduciales se acaban de taladrar sin mover la placa,
    /// ofrece calibrar con ellos el desfase láser↔husillo.
    bool startLaserMarking(int k, int first);
    /// «El haz está en el centro de FN: marcar» (posición actual).
    bool confirmLaserMark();
    /// Calibración del desfase con un agujero fino: 1) la broca está en el agujero recién taladrado
    /// (se guarda la posición de máquina); 2) el haz está centrado en él: desfase = agujero − husillo.
    bool storeLaserCalHole();
    bool finishLaserCalibration();
    bool laserCalHoleStored() const { return laserCalHole_.has_value(); }
    /// Pruebas: respuesta automática a «¿La placa NO se ha movido?» (−1 = la de por defecto, no).
    static void setProbeCalibrationAutoAnswer(int answer);
    /// Máquina simulada: coloca la placa como la pondría el operador para la sección `k` (−1 =
    /// primera colocación), algo girada y desplazada, con los fiduciales si ya están taladrados.
    void placeSimulatedSection(int k);
    /// Máquina simulada (pruebas): al colocar la placa, el cero Z de trabajo queda `mm` por encima
    /// (> 0) o por debajo (< 0) de la superficie real; la sonda sigue 10 mm sobre ella.
    void setSimulatedZeroError(double mm) { simZeroError_ = mm; }
    int sectionChoice() const;
    void setSectionChoice(int k);

    /// Vista previa de los puntos antes de medir (mapa de alturas o bordes): se dibujan sobre el
    /// visualizador, activos en rojo e inactivos en gris con una cruz; clic izquierdo desactiva y
    /// derecho reactiva (en 3D, el más cercano a la cámara). «Enviar» mide solo los activos. La
    /// selección se guarda con el proyecto.
    enum class PreviewKind { None, HeightMap, Edges, FirstEdges };
    /// Primera colocación del corte por secciones: vista previa de los puntos de los bordes
    /// inferior e izquierdo (en el tramo de cada cara) antes de medirlos.
    void previewFirstEdges();
    /// Ajustes de la medición de la primera colocación (tramos, puntos y puntos activos).
    calib::EdgeSettings firstEdgeSettings() const;
    void previewHeightMap();
    void previewEdges();
    void cancelPreview();
    /// Mide con los puntos activos (la rutina de la vista previa). Devuelve si salió bien.
    bool sendPreview();
    PreviewKind previewKind() const { return preview_; }
    /// Puntos de la vista previa (trabajo) y cuáles están activos (1).
    std::vector<geo::Point> previewPoints() const;
    std::vector<char> previewMask() const;
    /// Motivo por el que no se puede enviar (vacío = se puede).
    QString previewProblem() const;
    void setPreviewPointActive(int index, bool on);
    /// Clic en el visualizador durante la vista previa: elige el punto más cercano al cursor (en
    /// 3D, de los que están bajo el cursor, el más cercano a la cámara). Devuelve si eligió uno.
    using ScreenFn = std::function<bool(double, double, double, QPointF &)>;
    using DepthFn = std::function<double(double, double, double)>;
    bool previewClick(const QPointF &pos, bool activate, const ScreenFn &toScreen, const DepthFn &depth);
    /// «Desactivar los que caen en cortes»: los puntos a menos del radio de la herramienta + el de
    /// la sonda de un corte del G-code de esta cara. Nunca se hace solo. Devuelve cuántos.
    int deactivatePointsInCuts();
    /// «Desactivar los que no están sobre el G-code» (mapa de alturas): los puntos a más del radio
    /// de la herramienta + el margen (por defecto, un espaciado de la rejilla) de todo corte con
    /// fresa; después reactiva los mínimos para que los cortes queden dentro de lo medido
    /// (calib::keepPointsNearCuts). Nunca se hace solo; se deshace. Devuelve cuántos desactivó.
    int deactivatePointsOffCode();
    /// Máscaras guardadas (1 = activo) para la rejilla y los bordes actuales.
    std::vector<char> heightMapMask() const;
    std::vector<char> edgeMask() const;

signals:
    /// Órdenes y respuestas de la última rutina (para la consola).
    void logText(const QString &text);
    /// Cambiaron las mediciones o la selección: hay que redibujar la capa.
    void overlayChanged();
    /// Alineación a ojo: ampliar la vista en la herramienta.
    void zoomToToolRequested(bool on);
    /// Último paso del asistente: revisar y activar las correcciones.
    void reviewRequested();
    /// «Definir posiciones en Operaciones»: abrir la operación «Agujeros fiduciales».
    void editFiducialsRequested();
    /// Una rutina falló aquí (trabajo): la vista se queda en ese punto.
    void failureAt(double x, double y, double z);
    /// Corte por secciones: cargar en Dispositivo el taladrado de los fiduciales o el corte de una sección.
    void drillFiducialsRequested();
    void cutSectionRequested(int section);
    /// Encender (true) o apagar el puntero láser (en modo láser; lo hace la página del dispositivo).
    void laserPointerRequested(bool on);

private:

    void updateSteps();
    void refreshFiducialTables();
    void updateFit(calib::SideCalibration &sc);
    calib::SideCalibration sideData() const;
    void commit(const calib::SideCalibration &sc);
    std::vector<geo::Point> nominalFiducials() const;
    const machine::ProbeConfig *probe() const;
    bool confirmStart(const QString &what, bool needs3D);
    void report(const calib::RoutineResult &r, const QString &title, bool popupOnSuccess = true);
    calib::RoutineContext context();
    std::vector<calib::HoleMark> holesForSide() const;
    double probeClearance() const;
    const calib::Rigid2D *currentFit() const;
    /// Zona útil de la placa para el mapa (1 mm dentro del borde, en su posición real si se alineó).
    geo::BBox boardArea(double offset = -1.0) const;
    void updatePlan();
    bool send(const std::string &line);

    ProjectModel *model_;
    MachineFn machineFn_;
    machine::MachineProfile machine_;
    SimulatedMachineLink *sim_ = nullptr;
    MachineLink *link_ = nullptr;
    /// Monta la sonda: en la simulada, al momento; con la máquina real, se pide al operador.
    bool mountProbe(const machine::ProbeConfig &probe);
    void refreshMachineInfo();
    bool updating_ = false;
    int selectedFiducial_ = -1;
    geo::Point prediction_{0.0, 0.0};
    bool hasPrediction_ = false;
    QStringList log_;
    calib::SideCalibration cache_;   ///< copia para la vista

    StepIndicator *steps_ = nullptr;
    QTabWidget *methods_ = nullptr;
    QPushButton *fitPcbButton_ = nullptr;   ///< «Ajustar a espacio PCB» / «Ajustar al programa»
    QLabel *edgesNote_ = nullptr;
    QLabel *heightNote_ = nullptr;
    int fiducialTab_ = -1;
    /// Modo Sender estándar: sin fiduciales, «material» en lugar de «placa», sondas según el material.
    void applyWorkMode();
    /// La placa de trabajo cambió (placa del proyecto o material base): zonas y máquina simulada.
    void onWorkAreaChanged();
    bool zZero_ = false;          ///< se fijó el cero Z con la sonda en esta sesión
    QComboBox *probe_;
    QLabel *sideLabel_ = nullptr;
    board::MachiningSide sideValue_ = board::MachiningSide::Top;
    bool autoSide_ = true;
    board::MachiningSide sequenceSide() const;
    void updateSideLabel();
    QLabel *machineInfo_, *result_;
    // Mapa de alturas
    QDoubleSpinBox *hcx_, *hcy_, *hw_, *hh_, *hClear_, *hBelow_, *hRetract_, *hOffset_;
    QLabel *hOffsetWarn_ = nullptr;
    QDoubleSpinBox *hExtend_ = nullptr;   ///< «Extender mapa» (mm)
    QLabel *hExtendInfo_ = nullptr;
    void updateExtendInfo();
    QSpinBox *hnx_, *hny_;
    QComboBox *hView_;
    QDoubleSpinBox *hExag_;
    calib::GridSpec plan_;
    std::vector<int> planConflicts_;
    QLabel *hInfo_;
    // Fiduciales
    QLabel *fDefInfo_ = nullptr;     ///< resumen de los fiduciales definidos en Operaciones
    QString fiducialSig_;
    double manualFeed_ = 1000;
    QDoubleSpinBox *refX_ = nullptr, *refY_ = nullptr;   ///< punto de referencia del mapa de alturas
    bool refCentered_ = true, settingRef_ = false;            ///< posiciones y diámetro vistos la última vez
    QTableWidget *fMeas_;
    QLabel *fInfo_;
    // Bordes
    QDoubleSpinBox *eX_, *eY_, *eW_, *eH_, *eStep_, *eCorner_;
    QDoubleSpinBox *eInset_, *eSearch_, *eClear_, *eRetreat_, *eRetract_;
    QSpinBox *ePts_;
    QCheckBox *eAll_ = nullptr;
    QLabel *eInfo_;
    QDoubleSpinBox *eAngle_ = nullptr;
    QLabel *eRetreatInfo_ = nullptr;
    void updateRetreatInfo();
    // Rastro y registro de la rutina en curso
    QPlainTextEdit *routineLog_ = nullptr;
    ProbeTrace trace_;
    QMetaObject::Connection traceConn_;
    /// Empieza el rastro (lo llama context(), justo antes de cada rutina) y lo cierra (report()).
    void beginTrace();
    void endTrace(bool ok);
    void appendRoutineLog(const QString &line);
    // Vista previa de los puntos
    PreviewKind preview_ = PreviewKind::None;
    QFrame *previewBox_ = nullptr;
    QLabel *previewTitle_ = nullptr, *previewCount_ = nullptr, *previewWhy_ = nullptr;
    QPushButton *previewSend_ = nullptr;
    void startPreview(PreviewKind k);
    void updatePreviewPanel();
    calib::EdgeSettings edgeSettingsFromUi() const;
    void setMask(PreviewKind k, const std::vector<char> &mask);
    // Corte por secciones
    int sectionsTab_ = -1;
    QComboBox *secChoice_ = nullptr;
    QComboBox *secFid_ = nullptr;          ///< fiducial sobre el que está la sonda (F1, F2, F3)
    QPushButton *useEdges_ = nullptr, *reuseFit_ = nullptr;
    QPushButton *assignFit_ = nullptr, *undoAssign_ = nullptr;
    QCheckBox *drillNominal_ = nullptr;
    QCheckBox *includeDone_ = nullptr;
    QLabel *rehearsalInfo_ = nullptr;
    void updateRehearsalInfo();
    QDoubleSpinBox *wallContact_ = nullptr;
    QDoubleSpinBox *drillDepth_ = nullptr;
    std::function<void(const machine::MachineProfile &)> machineSaver_;
    /// Tras taladrar los fiduciales: dónde los hizo el husillo (máquina), para calibrar el desfase
    /// de la sonda con la primera medición (sin mover la placa).
    std::vector<geo::Point> pendingProbeCal_;
    QVector3D pendingProbeWco_;
    QLabel *probeOffsetInfo_ = nullptr;
    void updateProbeOffsetInfo();
    std::vector<geo::Point> simDrilled_;   ///< simulación: dónde quedaron los agujeros (placa)
    std::optional<calib::SectionPlan> assignUndo_;   ///< el plan antes de la última asignación
    /// La sección `k` ya tiene una alineación: pregunta antes de sustituirla (true = seguir).
    bool confirmReplaceAlignment(int k);
    bool assumedStillWarned_ = false;      ///< ya se avisó de que se supone que nada se movió
    /// Asigna a la sección `k` el ajuste `fit` (de `source`), comprobando el cero de trabajo XY.
    bool applyStoredAlignment(int k, const calib::RigidFit &fit, const std::string &source, double wcoX, double wcoY,
                              bool wcoKnown);
    // Primera colocación: tramo (desde, hasta) y puntos de las caras inferior e izquierda
    QDoubleSpinBox *fbFrom_ = nullptr, *fbTo_ = nullptr, *flFrom_ = nullptr, *flTo_ = nullptr;
    QSpinBox *fbPts_ = nullptr, *flPts_ = nullptr;
    void applyFirstSpans();
    // Medición guiada
    struct Guide {
        bool active = false;
        int section = -1;
        std::vector<size_t> order;
        size_t step = 0;
        std::vector<calib::FiducialMeasurement> meas;
        calib::RoutineResult all;
        bool laser = false;                 ///< marcado con el puntero láser (no con la sonda)
        std::vector<geo::Point> raw;        ///< láser: posición de máquina del husillo en cada marca
    };
    Guide guide_;
    QFrame *guideBox_ = nullptr;
    QLabel *guideText_ = nullptr;
    QPushButton *guideConfirm_ = nullptr;
    void guideAdvance();
    /// Mide el fiducial `f` de la sección `k` desde (x, y) de trabajo; añade su registro a `all`.
    bool measureOneSectionFiducial(int k, size_t f, double x, double y, calib::FiducialMeasurement &m,
                                   calib::RoutineResult &all);
    /// Ajuste rígido de la sección con las tres mediciones; lo guarda y lo informa.
    bool finishSectionFit(int k, const std::vector<calib::FiducialMeasurement> &meas, calib::RoutineResult &all,
                          bool laser = false, const std::vector<geo::Point> &raw = {});
    // Láser: calibración pendiente con los fiduciales recién taladrados (máquina), desfase de
    // trabajo de entonces, el agujero de la calibración suelta y la interfaz
    std::vector<geo::Point> pendingLaserCal_;
    QVector3D pendingLaserWco_;
    std::optional<geo::Point> laserCalHole_;
    QLabel *laserOffsetInfo_ = nullptr, *fidHereLabel_ = nullptr;
    QPushButton *laserCalBeam_ = nullptr, *calPointer_ = nullptr;
    QList<QWidget *> probeOnly_, laserOnly_;   ///< se ven según el tipo de fiduciales del plan
    void updateLaserOffsetInfo();
    bool laserFiducials() const;
    /// Lleva el husillo a (x, y) de trabajo solo en XY (el láser sigue a su altura de foco).
    bool moveXY(double x, double y);
    // Superficie medida al empezar cada rutina (las alturas son relativas a ella, no al cero Z)
    QDoubleSpinBox *surfSearch_ = nullptr;
    QLabel *surfaceInfo_ = nullptr;
    QDoubleSpinBox *nearMargin_ = nullptr;   ///< margen de «Desactivar los que no están sobre el G-code»
    /// Tramos de corte con fresa del G-code de esta cara (trabajo), con el radio de su herramienta.
    std::vector<calib::CutSegment> cutSegmentsOfSide();
    bool surfaceKnown_ = false;
    double simZeroError_ = 0;
    double lastBoardW_ = -1, lastBoardH_ = -1, lastBoardT_ = -1;   ///< tamaño de la placa la última vez
    int lastMaterialKind_ = -2;
    double surfaceMachineZ_ = 0;           ///< Z de máquina (vale aunque cambie el cero Z)
    void noteSurface(const calib::RoutineResult &r);
    double surfaceWorkZ() const;
    /// Sube a la altura segura sobre la última superficie medida; nunca baja (sin superficie medida
    /// no se mueve).
    bool liftAboveSurface();
    // Taladrado de los fiduciales
    QComboBox *drillTool_ = nullptr;
    QDoubleSpinBox *drillDia_ = nullptr, *drillPitch_ = nullptr, *drillFeed_ = nullptr;
    QLabel *drillInfo_ = nullptr;
    void updateDrillInfo();
    QDoubleSpinBox *secSearch_ = nullptr;  ///< radio de búsqueda del agujero
    QLabel *secInfo_ = nullptr, *secFit_ = nullptr;
    void refreshSectionsTab();
};

} // namespace adza::app
