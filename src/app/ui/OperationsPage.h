// SPDX-License-Identifier: MIT
// Pestaña Operaciones: secuencia de fabricación ordenada, editor, generación
// en segundo plano y visualización de trayectorias.
#pragma once

#include "cam/GrblPost.h"
#include "cam/Operation.h"
#include "machine/MachineProfile.h"
#include "services/ToolpathGraphics.h"

#include <QFutureWatcher>
#include <QTreeWidget>
#include <QWidget>

#include <deque>
#include <functional>
#include <memory>

class QButtonGroup;
class QCheckBox;
class QTableWidget;
class QLabel;
class QPushButton;
class QHBoxLayout;
class QToolButton;
class QMenu;

namespace adza::app {

class OperationEditor;
class PcbViewer;
class ProjectModel;
class ToolLibraryStore;

/// Árbol de la secuencia: permite reordenar arrastrando.
class SequenceTree : public QTreeWidget {
    Q_OBJECT
public:
    using QTreeWidget::QTreeWidget;
signals:
    void reordered(const QStringList &idsInNewOrder);

protected:
    void dropEvent(QDropEvent *e) override;
};

struct GenerationOutput {
    std::shared_ptr<const cam::OperationResult> result;
    std::shared_ptr<const ToolpathGraphics> graphics;
};

class OperationsPage : public QWidget {
    Q_OBJECT
public:
    using MachineFn = std::function<machine::MachineProfile()>;
    OperationsPage(ProjectModel *model, ToolLibraryStore *tools, MachineFn machine, QWidget *parent = nullptr);

    int addOperation(cam::OperationType type);
    /// Elige la operación `index`. Con `openWindow` falso solo la resalta (un clic en el
    /// navegador); la ventana de la operación se abre con doble clic.
    void selectOperation(int index, bool openWindow = true);
    /// Cierra la ventana de la operación sin cambiar la elegida (Esc).
    bool closeOperationWindow();
    int selectedOperation() const;
    /// Mueve la seleccionada `delta` posiciones (−1 sube, +1 baja).
    void moveSelected(int delta);
    void generate(int index);
    void generateAll();
    bool isBusy() const;
    void refreshTools();
    PcbViewer *viewer() const { return viewer_; }
    /// Ventana flotante de la operación seleccionada (sobre el visor).
    QWidget *operationWindow() const { return editorArea_; }
    /// Icono de dos tonos de un tipo de operación (cam::OperationType).
    static QString operationIconName(int type);
    /// Ancho que tapa el navegador flotante a la izquierda (para ajustar la vista).
    void setNavigatorInset(int px) { navInset_ = px; updateOperationWindow(selectedOperation()); }
    /// Añade una pausa justo después de la operación seleccionada.
    int addPause();
    /// Abre el diálogo de exportación de G-code.
    void exportGcode();
    /// Genera el G-code en memoria y lo envía a la simulación (avisa si hay errores).
    void simulate();

    /// Modo simple: asistente rápido en lugar del editor de parámetros.
    void setSimpleMode(bool simple);
    /// Asistente rápido: qué se quiere fabricar.
    enum class QuickPlan { SingleSide, DoubleSide, DrillOnly };
    /// Calidad del aislamiento: 0 rápida (1 pasada), 1 normal (2), 2 fina (3).
    /// Sustituye la secuencia (pregunta si ya hay operaciones) y la genera.
    /// Devuelve el número de operaciones creadas (0 si se cancela).
    int createQuickSequence(QuickPlan plan, int quality);
    /// Elimina la operación `index` después de confirmarlo (menú del paso y tecla Supr).
    /// Devuelve true si se eliminó.
    bool deleteOperation(int index);
    /// Mueve la operación de `from` a `to` y anima los pasos de la línea de tiempo hasta su
    /// sitio nuevo (arrastrar un paso, «Mover antes/después»).
    void moveOperationAnimated(int from, int to);
    /// Menú contextual del paso `index` de la línea de tiempo.
    QMenu *stepMenu(int index);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

signals:
    void generationFinished();
    /// Advertencias nuevas de la revisión de la secuencia (se muestran como notificaciones).
    void sequenceWarnings(const QStringList &messages);
    void simulateRequested(const std::vector<cam::GcodeFile> &files);

private:
    void rebuildTree();
    void refreshRow(int index);
    void refreshChildren(QTreeWidgetItem *it, int index);
    void applyOrder(const QStringList &ids);
    void refreshSequenceInfo();
    void showResult(int index);
    void processQueue();
    void onGenerated();
    void refreshSummary();
    void refreshHeader(int index);
    QWidget *buildQuickAssistant();
    QWidget *buildSummary();

    ProjectModel *model_;
    ToolLibraryStore *tools_;
    MachineFn machine_;

    SequenceTree *tree_;
    QPushButton *btnUp_, *btnDown_, *btnDup_, *btnDel_, *btnGen_, *btnGenAll_, *btnExport_, *btnSim_;
    QCheckBox *autoPauses_;
    QLabel *sequenceInfo_;
    QLabel *totals_;
    OperationEditor *editor_;
    QLabel *resultStats_;
    QLabel *resultDiag_;
    QLabel *opHeader_ = nullptr;
    PcbViewer *viewer_;
    QWidget *quick_ = nullptr, *editorArea_ = nullptr;
    class FloatingPanel *opWindow_ = nullptr;   ///< ventana flotante de la operación seleccionada
    class FloatingPanel *quickWindow_ = nullptr; ///< asistente rápido (modo simple)
    QWidget *drawer_ = nullptr;                  ///< detalle de la secuencia (plegable)
    QWidget *strip_ = nullptr;                   ///< línea de tiempo de la secuencia
    QHBoxLayout *chips_ = nullptr;
    QList<QToolButton *> chipButtons_;
    QList<QWidget *> chipSeparators_;
    /// Arrastre de un paso en la línea de tiempo para reordenarlo
    struct ChipDrag {
        QToolButton *chip = nullptr;
        int from = -1;
        QPoint press;      ///< posición global al pulsar
        int startX = 0;    ///< x del paso al pulsar (en su contenedor)
        bool active = false;
    } drag_;
    QWidget *dropMarker_ = nullptr;           ///< línea que marca dónde quedará el paso
    QHash<QString, int> chipOldX_;            ///< x de cada paso (por id) antes de reordenar
    int dropIndex(int centerX) const;
    void animateChips();
    bool quietSelect_ = false;   ///< elegir sin abrir la ventana
    int navInset_ = 0;
    QLabel *stripTotal_ = nullptr;
    QStringList lastWarnings_;
    void refreshStrip();
    bool simple_ = false;
    void updateOperationWindow(int i);
    QButtonGroup *quickPlan_ = nullptr, *quickQuality_ = nullptr;
    QLabel *quickInfo_ = nullptr;
    QTableWidget *summary_ = nullptr;
    QLabel *summaryTotal_ = nullptr, *toolChanges_ = nullptr, *summaryNote_ = nullptr;
    bool rebuilding_ = false;

    std::deque<std::string> queue_;
    std::string runningId_;
    quint64 runningRevision_ = 0;
    bool running_ = false;      ///< hay un cálculo lanzado cuyo resultado aún no se ha recogido
    QFutureWatcher<GenerationOutput> watcher_;
};

} // namespace adza::app
