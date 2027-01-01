// SPDX-License-Identifier: MIT
// Estado del proyecto abierto: capas importadas, placa, colocación del diseño
// y secuencia de operaciones de manufactura.
#pragma once

#include "ImportService.h"
#include "ToolpathGraphics.h"

#include "board/BoardSetup.h"
#include "board/Placement.h"
#include "board/WorkMaterial.h"
#include "gcode/Transform.h"
#include "cam/Operation.h"
#include "calib/Calibration.h"

#include <QColor>
#include <QHash>
#include <QList>
#include <QObject>
#include <QTransform>

#include <memory>

namespace adza::app {

struct LayerItem {
    ImportedLayer source;
    layers::LayerFunction function = layers::LayerFunction::Unknown;  ///< asignada (auto o manual)
    bool functionAssignedManually = false;
    QColor color;
    double opacity = 0.75;
    bool visible = true;
};

enum class OpStatus {
    NotGenerated,   ///< sin trayectorias
    Generating,     ///< en cálculo
    Ready,          ///< trayectorias al día
    Stale,          ///< cambió algo de lo que depende: hay que regenerar
};

/// Una operación de la secuencia de fabricación. El orden de la lista es el
/// orden de ejecución.
struct OperationItem {
    cam::OperationSpec spec;
    std::shared_ptr<const cam::OperationResult> result;
    std::shared_ptr<const ToolpathGraphics> graphics;
    OpStatus status = OpStatus::NotGenerated;
    quint64 revision = 0;   ///< aumenta con cada cambio de la especificación
};

/// Ajustes de la secuencia que se guardan con el proyecto.
struct SequenceSettings {
    /// Insertar y mantener pausas automáticas en los cambios de herramienta o de cara.
    bool autoPauses = true;
};

/// Color por defecto de cada función de capa (vista sobre fondo oscuro).
QColor defaultColor(layers::LayerFunction f);
/// Orden de dibujo (mayor = encima).
int drawOrder(layers::LayerFunction f);
/// Color con el que se dibujan las trayectorias de cada tipo de operación.
QColor operationColor(cam::OperationType t);
/// Color de la operación en la interfaz (leyendas, secuencia, línea de tiempo).
QColor operationAccent(cam::OperationType t);
/// Descripción corta de la operación (menú «Añadir»).
QString operationDescription(cam::OperationType t);
const char *statusName(OpStatus s);

/// geo::Transform2D → QTransform (misma convención: x' = a·x + b·y + tx).
QTransform toQTransform(const geo::Transform2D &t);

/// Estado completo del proyecto en un instante (para deshacer). Copiarlo es barato:
/// la geometría y los resultados se comparten.
/// Programa G-code importado (modo Sender estándar): copia exacta del archivo.
struct GcodeSource {
    QString name;                   ///< nombre del archivo (sin carpeta)
    QString origin;                 ///< ruta original (informativa)
    QByteArray text;
    gcode::JobTransform transform;  ///< su colocación en el material (cada programa la suya)
    /// Grupo de colocación (vacío = ninguno): los programas de un grupo se mueven juntos como un
    /// sólido. La colocación del grupo se aplica encima de la de cada uno; todos los del grupo
    /// guardan la misma.
    QString group;
    gcode::JobTransform groupTransform;
    /// Lengüetas en los contornos que atraviesan la placa (ver gcode/Tabs.h).
    bool tabs = false;
    int tabCount = 4;
    double tabLength = 5.0, tabHeight = 1.5;
    bool hasOwnTransform = true;    ///< (al leer un proyecto: false = de antes de la v0.11.12)
    /// Fresa o láser. Automático: láser si usa M4 o corta con M3 sin bajar de Z0 (gcode::looksLikeLaser).
    /// Hay máquinas que encienden el láser con M3, como el husillo: entonces lo dice el operador.
    enum class Kind { Auto, Mill, Laser };
    Kind kind = Kind::Auto;
};

struct ProjectSnapshot {
    QList<LayerItem> layers;
    board::BoardSetup board;
    board::DesignPlacement placement;
    QList<OperationItem> ops;
    SequenceSettings seq;
    calib::ProjectCalibration calib;
    board::WorkMaterial material;
    QList<GcodeSource> gcode;
    gcode::JobTransform jobTransform;
};

/// Un proyecto abierto en una pestaña (rediseño v0.14.3): su estado completo, con las
/// trayectorias ya calculadas, para cambiar de pestaña sin volver a generar.
struct ProjectDocument {
    ProjectSnapshot snap;
    board::WorkMode mode = board::WorkMode::Pcb;
    QString filePath;
    bool modified = false;
};

class ProjectModel : public QObject {
    Q_OBJECT
public:
    explicit ProjectModel(QObject *parent = nullptr) : QObject(parent) {}

    // --- Capas ----------------------------------------------------------------
    const QList<LayerItem> &layers() const { return layers_; }
    int count() const { return static_cast<int>(layers_.size()); }
    const LayerItem &at(int i) const { return layers_[i]; }

    void addLayers(const QList<ImportedLayer> &imported);
    void removeLayer(int index);
    void clear();

    void setVisible(int index, bool v);
    void setColor(int index, const QColor &c);
    void setOpacity(int index, double o);
    /// Asignación manual de la función (no cambia el color si el usuario lo
    /// personalizó).
    void setFunction(int index, layers::LayerFunction f);

    /// Cajas en coordenadas COLOCADAS (tras rotar/desplazar el diseño).
    QRectF visibleBounds() const;
    QRectF allBounds() const;
    QRectF placedBounds(int index) const;
    /// Índices ordenados para dibujar (de abajo arriba).
    QList<int> drawingOrder() const;

    // --- Placa --------------------------------------------------------------
    const board::BoardSetup &board() const { return board_; }
    void setBoard(const board::BoardSetup &b);
    /// Placa sobre la que se calibra, se simula y se envía: en modo PCB la del proyecto; en
    /// modo Sender estándar, una equivalente al material base (una cara, la superior; X0 Y0
    /// en su esquina inferior izquierda; espesor = altura del material; sin cobre).
    board::BoardSetup workBoard() const;
    /// Caja del diseño (colocado): la del contorno de placa (línea central)
    /// si existe; si no, la de todas las capas.
    QRectF designBounds() const;
    bool hasOutline() const;
    bool isFabricated(int index) const;
    QString notFabricatedReason(int index) const;

    // --- Modo de trabajo y material base (modo Sender estándar) ------------
    /// PCB (capas → operaciones) o Sender estándar (G-code ya generado sobre un material).
    board::WorkMode workMode() const { return mode_; }
    void setWorkMode(board::WorkMode m);
    bool isStandardMode() const { return mode_ == board::WorkMode::Standard; }
    const board::WorkMaterial &material() const { return material_; }
    void setMaterial(const board::WorkMaterial &m);
    /// Programas G-code del modo estándar, en el orden en que se ejecutan.
    const QList<GcodeSource> &gcodePrograms() const { return gcode_; }
    void addGcodePrograms(const QList<GcodeSource> &files);
    void removeGcodeProgram(int index);
    /// «Recargar G-code»: sustituye el texto (y el origen) del programa `index` sin tocar nada más.
    /// Con `plan`, también el plan de secciones (lo hecho emparejado con el nuevo programa), en el
    /// mismo cambio (un solo paso de deshacer).
    void replaceGcodeProgram(int index, const GcodeSource &src, const calib::SectionPlan *plan = nullptr);
    void moveGcodeProgram(int from, int to);
    void clearGcodePrograms();
    /// Colocación de los programas sobre el material (desplazar, girar, espejar, escalar).
    /// Colocación del primer programa (la de todos si no se movieron por separado).
    const gcode::JobTransform &jobTransform() const;
    /// La misma colocación para todos los programas.
    void setJobTransform(const gcode::JobTransform &t);
    /// Colocación de cada programa.
    const gcode::JobTransform &programTransform(int index) const;
    void setProgramTransform(int index, const gcode::JobTransform &t);
    /// Todas a la vez (una por programa) y, con `plan`, el plan de secciones (lo hecho emparejado
    /// con la nueva colocación) en el mismo cambio.
    void setProgramTransforms(const QList<gcode::JobTransform> &t, const calib::SectionPlan *plan = nullptr);
    /// Grupos de colocación (en el orden de su primer programa) y la colocación de cada uno.
    QStringList placementGroups() const;
    gcode::JobTransform groupTransform(const QString &group) const;
    /// Mete el programa en un grupo (con la colocación del grupo si ya existe) o lo saca (vacío).
    void setProgramGroup(int index, const QString &group);
    void renamePlacementGroup(const QString &from, const QString &to);
    /// Lengüetas del programa `index`.
    void setProgramTabs(int index, bool on, int count, double length, double height);
    void setProgramKind(int index, GcodeSource::Kind kind);
    /// Colocación de cada programa y de cada grupo a la vez (y, con `plan`, el plan de secciones).
    void setPlacement(const QList<gcode::JobTransform> &own, const QHash<QString, gcode::JobTransform> &groups,
                      const calib::SectionPlan *plan = nullptr);

    // --- Transformaciones del diseño (no son operaciones) -----------------
    const board::DesignPlacement &placement() const { return placement_; }
    /// Cambia la colocación. Devuelve false si está bloqueada (salvo que solo
    /// se cambie el propio bloqueo).
    bool setPlacement(const board::DesignPlacement &p);
    QTransform placementTransform() const { return toQTransform(placement_.transform()); }
    /// Centro del diseño en coordenadas del ARCHIVO (pivote de rotación).
    QPointF unplacedDesignCenter() const;

    // --- Operaciones de manufactura (secuencia ordenada) -------------------
    const QList<OperationItem> &operations() const { return ops_; }
    int operationCount() const { return static_cast<int>(ops_.size()); }
    const OperationItem &operation(int i) const { return ops_[i]; }
    int addOperation(const cam::OperationSpec &spec);
    int duplicateOperation(int i);
    void removeOperation(int i);
    /// Mueve la operación `from` a la posición `to` (orden de ejecución).
    void moveOperation(int from, int to);
    /// Marca por recalcular las operaciones con «evitar pasadas innecesarias» desde `from` en adelante.
    void invalidateDependents(int from);
    void setOperationSpec(int i, const cam::OperationSpec &spec);
    void setOperationEnabled(int i, bool enabled);
    void markGenerating(int i);
    /// Guarda el resultado si la especificación no cambió mientras se calculaba.
    bool setOperationResult(int i, quint64 revision, std::shared_ptr<const cam::OperationResult> r,
                            std::shared_ptr<const ToolpathGraphics> g = nullptr);
    int indexOfOperation(const std::string &id) const;
    /// Revisión de la secuencia (orden arriesgado, volteos innecesarios…).
    Diagnostics sequenceDiagnostics() const;
    /// Herramientas con las que empieza y termina la operación i.
    cam::ToolUse toolUse(int i) const;

    const SequenceSettings &sequenceSettings() const { return seq_; }
    /// Activa o desactiva las pausas automáticas. Al desactivarlas, las que
    /// existen se conservan como pausas manuales.
    void setAutoPauses(bool on);

    // --- Calibración (Etapa F) --------------------------------------------
    const calib::ProjectCalibration &calibration() const { return calib_; }
    /// Lo que se guarda en el proyecto: en un ensayo, lo real (no lo del ensayo).
    calib::ProjectCalibration persistentCalibration() const;
    /// Ensayo con la máquina simulada: lo cortado y medido en él (SectionShopState) se aparta de lo
    /// real y nunca se guarda. Al empezar, se parte de lo real (`copyReal`) o de nada; al acabar,
    /// vuelve lo real tal cual estaba.
    bool rehearsal() const { return rehearsal_; }
    void beginRehearsal(bool copyReal);
    void endRehearsal();
    /// Fiduciales definidos (colocado). Las operaciones de fiduciales quedan desactualizadas.
    void setFiducials(const board::FiducialSet &f);
    /// Como setFiducials(), pero si cambian las posiciones se borran las
    /// mediciones de fiduciales de las dos caras (ya no corresponden a los agujeros).
    void defineFiducials(const board::FiducialSet &f);
    /// Mediciones de una cara (mapa de alturas, fiduciales, bordes).
    void setSideCalibration(board::MachiningSide side, const calib::SideCalibration &c);
    /// Corte por secciones (modo estándar): plan, fiduciales, mediciones y trayectorias hechas.
    const calib::SectionPlan &sectionPlan() const { return calib_.sections; }
    void setSectionPlan(const calib::SectionPlan &p);
    /// Qué correcciones se aplican al G-code (pestaña CNC).
    void setCorrectionSettings(const calib::CorrectionSettings &s);
    /// Conectado a la máquina simulada: se admiten los mapas de alturas medidos en ella (su
    /// superficie es inventada). Con la máquina real nunca se aplican. No se guarda.
    void setAllowSimulatedMaps(bool on);

    // --- Estado del documento ---------------------------------------------
    bool isModified() const { return modified_; }
    void setModified(bool m);
    QString filePath() const { return filePath_; }
    void setFilePath(const QString &p) { filePath_ = p; }
    /// Reemplaza todo el contenido (al abrir un proyecto o crear uno nuevo).
    /// Deshacer: copia del estado y vuelta a él (las operaciones conservan sus trayectorias).
    ProjectSnapshot snapshot() const;
    void restore(const ProjectSnapshot &s);
    /// Estado completo del documento (pestañas de proyectos).
    ProjectDocument takeDocument() const;
    /// Carga un documento guardado con takeDocument(): como abrirlo (borra el deshacer).
    void loadDocument(const ProjectDocument &d);
    /// Sin capas, operaciones ni programas.
    bool isEmptyDocument() const { return layers_.isEmpty() && ops_.isEmpty() && gcode_.isEmpty(); }
    void reset(const QList<LayerItem> &layers, const board::BoardSetup &b,
               const board::DesignPlacement &placement = {}, const QList<cam::OperationSpec> &ops = {},
               const SequenceSettings &settings = {}, const calib::ProjectCalibration &calibration = calib::ProjectCalibration(),
               board::WorkMode mode = board::WorkMode::Pcb, const board::WorkMaterial &material = {},
               const QList<GcodeSource> &gcode = {}, const gcode::JobTransform &jobTransform = {});

signals:
    void layersReset();
    void layerChanged(int index);
    void boardChanged();
    void placementChanged();
    void operationsChanged();          ///< estructura de la secuencia (añadir, quitar, mover)
    void operationChanged(int index);  ///< especificación, estado o resultado
    void sequenceSettingsChanged();
    void calibrationChanged();
    void workModeChanged(board::WorkMode mode);
    void materialChanged();
    void gcodeChanged();
    void jobTransformChanged();
    /// Empezó o acabó un ensayo con la máquina simulada.
    void rehearsalChanged(bool on);
    void sectionsChanged();
    void modifiedChanged(bool modified);
    /// Proyecto nuevo o abierto (el historial de deshacer empieza de cero).
    void documentReset();

private:
    void recomputePlacedBounds();
    void applySnapshot(const ProjectSnapshot &s);
    void invalidateOperations();
    /// Pone al día las pausas automáticas (si están activadas). Devuelve true
    /// si cambió la estructura de la secuencia (y emite operationsChanged).
    bool syncPauses(bool emitStructure = true);
    static OperationItem makeItem(const cam::OperationSpec &s);

    QList<LayerItem> layers_;
    QList<QRectF> placedBounds_;
    QList<QRectF> placedCenterline_;
    board::BoardSetup board_;
    board::DesignPlacement placement_;
    QList<OperationItem> ops_;
    SequenceSettings seq_;
    calib::ProjectCalibration calib_;
    board::WorkMode mode_ = board::WorkMode::Pcb;
    board::WorkMaterial material_;
    QList<GcodeSource> gcode_;
    gcode::JobTransform jobTransform_;
    bool rehearsal_ = false;
    calib::SectionShopState realShop_;   ///< lo real, apartado durante un ensayo
    /// Calibración real de cada cara (mapa de alturas, fiduciales, bordes), apartada durante un
    /// ensayo: lo medido en la máquina simulada nunca se mezcla con lo real.
    calib::SideCalibration realSides_[2];
    bool allowSimulatedMaps_ = false;
    bool modified_ = false;
    QString filePath_;
    quint64 revisionBase_ = 1'000'000;   ///< revisiones nuevas al restaurar (los cálculos en curso se descartan)
};

} // namespace adza::app
