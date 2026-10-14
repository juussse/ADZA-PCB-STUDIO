// SPDX-License-Identifier: MIT
#include "OperationsPage.h"

#include "OperationEditor.h"
#include "PcbViewer.h"
#include "GcodeExportDialog.h"
#include "SafetyDialogs.h"
#include "services/CamContextBuilder.h"
#include "services/GcodeExport.h"
#include "services/ProjectModel.h"
#include "services/ToolLibraryStore.h"

#include <QAction>
#include <QCheckBox>
#include <QMessageBox>
#include <QActionGroup>
#include <QDropEvent>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace adza::app {

using cam::OperationType;

namespace {

QString minutes(double seconds)
{
    if (seconds <= 0)
        return QStringLiteral("—");
    const int m = static_cast<int>(seconds / 60.0 + 0.5);
    if (m < 1)
        return QStringLiteral("< 1 min");
    if (m < 60)
        return QStringLiteral("%1 min").arg(m);
    return QStringLiteral("%1 h %2 min").arg(m / 60).arg(m % 60);
}

QIcon swatch(const QColor &c)
{
    QPixmap pm(12, 12);
    pm.fill(c);
    return QIcon(pm);
}

const OperationType kTypes[] = {OperationType::Isolation, OperationType::Clearing, OperationType::Drilling,
                                OperationType::Contour, OperationType::LaserExpose,
                                OperationType::Fiducials};   // la pausa va aparte

} // namespace

void SequenceTree::dropEvent(QDropEvent *e)
{
    // Solo se reordenan operaciones (elementos de primer nivel), nunca dentro de otra
    if (auto *target = itemAt(e->position().toPoint()); target && target->parent()) {
        e->ignore();
        return;
    }
    QTreeWidget::dropEvent(e);
    QStringList ids;
    for (int i = 0; i < topLevelItemCount(); ++i)
        ids << topLevelItem(i)->data(0, Qt::UserRole).toString();
    emit reordered(ids);
}

OperationsPage::OperationsPage(ProjectModel *model, ToolLibraryStore *tools, MachineFn machine, QWidget *parent)
    : QWidget(parent), model_(model), tools_(tools), machine_(std::move(machine))
{
    auto *root = new QHBoxLayout(this);
    auto *split = new QSplitter;
    root->addWidget(split);

    // ===== Columna izquierda: secuencia + editor + resultado ===================
    auto *leftSplit = new QSplitter(Qt::Vertical);

    auto *seqBox = new QGroupBox(QStringLiteral("Secuencia de fabricación"));
    auto *sv = new QVBoxLayout(seqBox);
    auto *hint = new QLabel(QStringLiteral(
        "<span style='color:#555'>Se ejecuta <b>de arriba abajo</b>. Reordene con ▲ ▼ o arrastrando. "
        "Las filas <span style='color:#c27c0e'><b>⏸</b></span> son pausas (M0).</span>"));
    sv->addWidget(hint);
    tree_ = new SequenceTree;
    tree_->setObjectName(QStringLiteral("secuencia"));
    tree_->setColumnCount(6);
    tree_->setHeaderLabels({QStringLiteral("Paso"), QStringLiteral("Operación"), QStringLiteral("Herramienta"),
                            QStringLiteral("Cara"), QStringLiteral("Estado"), QStringLiteral("Tiempo")});
    tree_->setRootIsDecorated(true);
    tree_->setIndentation(14);
    tree_->setUniformRowHeights(true);
    tree_->setDragDropMode(QAbstractItemView::InternalMove);
    tree_->setDefaultDropAction(Qt::MoveAction);
    tree_->setSelectionMode(QAbstractItemView::SingleSelection);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(2, QHeaderView::Interactive);
    tree_->setColumnWidth(2, 150);
    tree_->setMinimumHeight(170);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sv->addWidget(tree_, 1);

    auto *bar = new QHBoxLayout;
    auto *btnAdd = new QToolButton;
    btnAdd->setText(QStringLiteral("Añadir"));
    btnAdd->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(btnAdd);
    for (OperationType t : kTypes) {
        auto *a = menu->addAction(swatch(operationColor(t)), QString::fromUtf8(cam::operationTypeName(t)), this,
                                  [this, t] { addOperation(t); });
        a->setObjectName(QStringLiteral("anadirOp_%1").arg(static_cast<int>(t)));
    }
    menu->addSeparator();
    auto *aPause = menu->addAction(swatch(operationColor(OperationType::Pause)),
                                   QStringLiteral("Pausa (M0) después de la seleccionada"), this, [this] { addPause(); });
    aPause->setObjectName(QStringLiteral("anadirPausa"));
    btnAdd->setMenu(menu);
    btnUp_ = new QPushButton(QStringLiteral("▲ Subir"));
    btnDown_ = new QPushButton(QStringLiteral("▼ Bajar"));
    btnDup_ = new QPushButton(QStringLiteral("Duplicar"));
    btnDel_ = new QPushButton(QStringLiteral("Eliminar"));
    bar->addWidget(btnAdd);
    bar->addWidget(btnUp_);
    bar->addWidget(btnDown_);
    bar->addWidget(btnDup_);
    bar->addWidget(btnDel_);
    sv->addLayout(bar);
    auto *bar2 = new QHBoxLayout;
    btnGen_ = new QPushButton(QStringLiteral("Generar trayectorias"));
    btnGenAll_ = new QPushButton(QStringLiteral("Generar todas"));
    btnGenAll_->setObjectName(QStringLiteral("generarTodas"));
    btnExport_ = new QPushButton(QStringLiteral("Exportar G-code…"));
    btnExport_->setObjectName(QStringLiteral("exportarGcode"));
    btnSim_ = new QPushButton(QStringLiteral("Simular"));
    btnSim_->setObjectName(QStringLiteral("simular"));
    bar2->addWidget(btnGen_);
    bar2->addWidget(btnGenAll_);
    bar2->addStretch();
    bar2->addWidget(btnSim_);
    bar2->addWidget(btnExport_);
    sv->addLayout(bar2);
    autoPauses_ = new QCheckBox(QStringLiteral("Pausas automáticas en los cambios de herramienta y de cara"));
    autoPauses_->setObjectName(QStringLiteral("pausasAutomaticas"));
    autoPauses_->setToolTip(QStringLiteral(
        "Inserta una pausa (M0) entre dos operaciones con herramientas distintas o de caras distintas, y la\n"
        "quita si al reordenar deja de hacer falta. Las pausas que añada usted no se tocan.\n"
        "Aunque se desactive, al exportar nunca se cambia de herramienta sin una pausa."));
    autoPauses_->setChecked(model_->sequenceSettings().autoPauses);
    sv->addWidget(autoPauses_);
    sequenceInfo_ = new QLabel;
    sequenceInfo_->setWordWrap(true);
    sequenceInfo_->setTextFormat(Qt::RichText);
    sequenceInfo_->setObjectName(QStringLiteral("revisionSecuencia"));
    totals_ = new QLabel;
    sv->addWidget(sequenceInfo_);
    sv->addWidget(totals_);
    leftSplit->addWidget(seqBox);

    auto *edScroll = new QScrollArea;
    edScroll->setWidgetResizable(true);
    auto *edHost = new QWidget;
    auto *ev = new QVBoxLayout(edHost);
    auto *edBox = new QGroupBox(QStringLiteral("Parámetros de la operación"));
    auto *ebl = new QVBoxLayout(edBox);
    editor_ = new OperationEditor(model_, [this] { return tools_->load(); });
    ebl->addWidget(editor_);
    ev->addWidget(edBox);
    auto *resBox = new QGroupBox(QStringLiteral("Resultado"));
    auto *rl = new QVBoxLayout(resBox);
    resultStats_ = new QLabel;
    resultStats_->setWordWrap(true);
    resultStats_->setTextFormat(Qt::RichText);
    resultDiag_ = new QLabel;
    resultDiag_->setWordWrap(true);
    resultDiag_->setTextFormat(Qt::RichText);
    resultDiag_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    resultDiag_->setObjectName(QStringLiteral("mensajesResultado"));
    rl->addWidget(resultStats_);
    rl->addWidget(resultDiag_);
    ev->addWidget(resBox);
    ev->addStretch();
    edScroll->setWidget(edHost);
    leftSplit->addWidget(edScroll);
    leftSplit->setStretchFactor(0, 1);
    leftSplit->setStretchFactor(1, 1);
    leftSplit->setSizes({460, 360});
    split->addWidget(leftSplit);

    // ===== Derecha: visor con las trayectorias ================================
    auto *right = new QWidget;
    auto *rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    rv->setSpacing(0);
    auto *tb = new QToolBar;
    tb->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto *grp = new QActionGroup(tb);
    auto *aTop = tb->addAction(QStringLiteral("Superior"));
    auto *aBot = tb->addAction(QStringLiteral("Inferior"));
    for (auto *a : {aTop, aBot}) {
        a->setCheckable(true);
        grp->addAction(a);
    }
    aTop->setChecked(true);
    tb->addSeparator();
    auto *aOnly = tb->addAction(QStringLiteral("Solo la seleccionada"));
    aOnly->setCheckable(true);
    auto *aWidth = tb->addAction(QStringLiteral("Ancho de herramienta"));
    aWidth->setCheckable(true);
    aWidth->setToolTip(QStringLiteral("Dibuja el ancho real que barre la herramienta"));
    tb->addSeparator();
    auto *aFit = tb->addAction(QStringLiteral("Ajustar"));
    rv->addWidget(tb);
    viewer_ = new PcbViewer(model_);
    viewer_->setShowMachineArea(false);
    viewer_->setLayerDimming(0.45); // las trayectorias destacan sobre el cobre
    rv->addWidget(viewer_, 1);
    auto *legend = new QLabel(QStringLiteral(
        "<span style='color:#c0392b'>■</span> la herramienta no cabe (cobre unido) &nbsp; "
        "<span style='color:#e67e22'>■</span> material sin retirar &nbsp; "
        "<span style='color:#c000c0'>■</span> fuera del material &nbsp; ● inicio de la operación"));
    legend->setContentsMargins(6, 3, 6, 3);
    rv->addWidget(legend);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({640, 760});

    connect(viewer_, &PcbViewer::viewSideChanged, this, [aTop, aBot](PcbViewer::ViewSide sd) {
        (sd == PcbViewer::ViewSide::Top ? aTop : aBot)->setChecked(true);
    });
    connect(aTop, &QAction::triggered, this, [this] { viewer_->setViewSide(PcbViewer::ViewSide::Top); });
    connect(aBot, &QAction::triggered, this, [this] { viewer_->setViewSide(PcbViewer::ViewSide::Bottom); });
    connect(aOnly, &QAction::toggled, viewer_, &PcbViewer::setOnlySelectedOperation);
    connect(aWidth, &QAction::toggled, viewer_, &PcbViewer::setShowToolWidth);
    connect(aFit, &QAction::triggered, viewer_, &PcbViewer::fitToContent);

    // ===== Conexiones ==========================================================
    connect(btnUp_, &QPushButton::clicked, this, [this] { moveSelected(-1); });
    connect(btnDown_, &QPushButton::clicked, this, [this] { moveSelected(+1); });
    connect(btnDup_, &QPushButton::clicked, this, [this] {
        const int i = model_->duplicateOperation(selectedOperation());
        if (i >= 0)
            selectOperation(i);
    });
    connect(btnDel_, &QPushButton::clicked, this, [this] {
        const int i = selectedOperation();
        if (i < 0)
            return;
        model_->removeOperation(i);
        selectOperation(std::min(i, model_->operationCount() - 1));
    });
    connect(btnGen_, &QPushButton::clicked, this, [this] { generate(selectedOperation()); });
    connect(btnGenAll_, &QPushButton::clicked, this, &OperationsPage::generateAll);
    connect(btnExport_, &QPushButton::clicked, this, &OperationsPage::exportGcode);
    connect(btnSim_, &QPushButton::clicked, this, &OperationsPage::simulate);
    connect(autoPauses_, &QCheckBox::toggled, model_, &ProjectModel::setAutoPauses);
    connect(model_, &ProjectModel::sequenceSettingsChanged, this, [this] {
        autoPauses_->blockSignals(true);
        autoPauses_->setChecked(model_->sequenceSettings().autoPauses);
        autoPauses_->blockSignals(false);
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *it) {
        if (rebuilding_)
            return;
        while (it && it->parent())
            it = it->parent();
        const int i = it ? tree_->indexOfTopLevelItem(it) : -1;
        editor_->setOperation(i);
        viewer_->setSelectedOperation(i);
        showResult(i);
        if (i >= 0 && !model_->operation(i).spec.isPause()) // la vista sigue a la cara de la operación
            viewer_->setViewSide(model_->operation(i).spec.side == board::MachiningSide::Top
                                     ? PcbViewer::ViewSide::Top
                                     : PcbViewer::ViewSide::Bottom);
        btnUp_->setEnabled(i > 0);
        btnDown_->setEnabled(i >= 0 && i < model_->operationCount() - 1);
        btnDup_->setEnabled(i >= 0);
        btnDel_->setEnabled(i >= 0);
        btnGen_->setEnabled(i >= 0 && !model_->operation(i).spec.isPause());
    });
    connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it, int col) {
        if (rebuilding_ || col != 1 || it->parent())
            return;
        // Diferido: activar o desactivar puede añadir o quitar pausas automáticas y
        // reconstruir el árbol; hacerlo aquí destruiría el elemento mientras Qt
        // todavía procesa el clic sobre su casilla (cierre inesperado).
        const std::string id = it->data(0, Qt::UserRole).toString().toStdString();
        const bool on = it->checkState(1) == Qt::Checked;
        QTimer::singleShot(0, this, [this, id, on] { model_->setOperationEnabled(model_->indexOfOperation(id), on); });
    });
    connect(tree_, &SequenceTree::reordered, this, [this](const QStringList &ids) {
        QTimer::singleShot(0, this, [this, ids] { applyOrder(ids); });
    });
    connect(model_, &ProjectModel::operationsChanged, this, &OperationsPage::rebuildTree);
    connect(model_, &ProjectModel::operationChanged, this, [this](int i) {
        refreshRow(i);
        refreshSequenceInfo();
        if (i == selectedOperation())
            showResult(i);
    });
    connect(&watcher_, &QFutureWatcher<GenerationOutput>::finished, this, &OperationsPage::onGenerated);
    rebuildTree();
}

// ---------------------------------------------------------------------------
int OperationsPage::addOperation(OperationType type)
{
    auto spec = cam::defaultSpec(type, tools_->load(), model_->board().sides == board::Sides::Single
                                                           ? (model_->board().singleSidedCopper == board::CopperSide::Top
                                                                  ? board::MachiningSide::Top
                                                                  : board::MachiningSide::Bottom)
                                                           : board::MachiningSide::Top);
    const int i = model_->addOperation(spec);
    selectOperation(i);
    return i;
}

void OperationsPage::selectOperation(int index)
{
    if (index >= 0 && index < tree_->topLevelItemCount())
        tree_->setCurrentItem(tree_->topLevelItem(index));
    else
        tree_->setCurrentItem(nullptr);
}

int OperationsPage::selectedOperation() const
{
    auto *it = tree_->currentItem();
    while (it && it->parent())
        it = it->parent();
    return it ? tree_->indexOfTopLevelItem(it) : -1;
}

int OperationsPage::addPause()
{
    const int sel = selectedOperation();
    auto spec = cam::defaultSpec(OperationType::Pause, {}, board::MachiningSide::Top);
    if (sel >= 0)
        spec.side = model_->operation(sel).spec.side;
    const std::string id = spec.id;
    int i = model_->addOperation(spec);
    if (sel >= 0 && i != sel + 1)
        model_->moveOperation(i, std::min(sel + 1, model_->operationCount() - 1));
    i = model_->indexOfOperation(id);
    selectOperation(i);
    return i;
}

void OperationsPage::exportGcode()
{
    GcodeExportDialog dlg(model_, machine_(), this);
    connect(&dlg, &GcodeExportDialog::simulateRequested, this, &OperationsPage::simulateRequested);
    dlg.exec();
}

void OperationsPage::simulate()
{
    const auto r = buildGcode(*model_, machine_(), defaultProgramName(*model_));
    if (!r.ok()) {
        QStringList errs;
        for (const auto &d : r.diagnostics)
            if (d.severity == Severity::Error)
                errs << QString::fromStdString(d.message);
        popup::warning(this, QStringLiteral("Simular"),
                       QStringLiteral("No se puede generar el G-code:\n\n• ") + errs.join(QStringLiteral("\n• ")));
        return;
    }
    emit simulateRequested(r.files);
}

void OperationsPage::moveSelected(int delta)
{
    const int i = selectedOperation();
    const int j = i + delta;
    if (i < 0 || j < 0 || j >= model_->operationCount())
        return;
    model_->moveOperation(i, j);
    selectOperation(j);
}

void OperationsPage::rebuildTree()
{
    const std::string selId = selectedOperation() >= 0 && selectedOperation() < model_->operationCount()
                                  ? model_->operation(selectedOperation()).spec.id
                                  : std::string();
    rebuilding_ = true;
    tree_->clear();
    for (int i = 0; i < model_->operationCount(); ++i) {
        auto *it = new QTreeWidgetItem(tree_);
        it->setFlags((it->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
        it->setData(0, Qt::UserRole, QString::fromStdString(model_->operation(i).spec.id));
    }
    rebuilding_ = false;
    for (int i = 0; i < model_->operationCount(); ++i)
        refreshRow(i);
    refreshSequenceInfo();
    const int sel = model_->indexOfOperation(selId);
    if (sel >= 0)
        selectOperation(sel);
    else if (model_->operationCount() > 0)
        selectOperation(0);
    else {
        editor_->setOperation(-1);
        viewer_->setSelectedOperation(-1);
        showResult(-1);
    }
}

void OperationsPage::refreshRow(int i)
{
    auto *it = tree_->topLevelItem(i);
    if (!it || i >= model_->operationCount())
        return;
    rebuilding_ = true;
    const auto &op = model_->operation(i);
    const auto &s = op.spec;
    it->setText(0, QString::number(i + 1));
    it->setTextAlignment(0, Qt::AlignCenter);
    it->setIcon(1, swatch(operationColor(s.type)));
    it->setText(1, QString::fromStdString(s.name));
    it->setToolTip(1, QString::fromUtf8(cam::operationTypeName(s.type)));
    it->setCheckState(1, s.enabled ? Qt::Checked : Qt::Unchecked);
    if (s.isPause()) {
        const QColor bg(255, 241, 214), fg(140, 85, 0);
        it->setText(1, QStringLiteral("⏸ ") + QString::fromStdString(s.name));
        it->setToolTip(1, QString::fromStdString(s.pauseMessage));
        it->setText(2, s.recalibrateZ ? QStringLiteral("M0 · fijar cero Z") : QStringLiteral("M0"));
        it->setText(3, QString());
        it->setText(4, s.automatic ? QStringLiteral("Automática") : QStringLiteral("Manual"));
        it->setText(5, QString());
        QFont f = it->font(1);
        f.setItalic(true);
        for (int c = 0; c < tree_->columnCount(); ++c) {
            it->setBackground(c, bg);
            it->setForeground(c, s.enabled ? QBrush(fg) : QBrush(QColor(150, 150, 150)));
            it->setFont(c, f);
        }
        if (!s.enabled)
            it->setText(4, it->text(4) + QStringLiteral(" · desactivada"));
        qDeleteAll(it->takeChildren());
        rebuilding_ = false;
        return;
    }
    QString tool = s.hasTool ? QString::fromStdString(s.tool.name) : QStringLiteral("Brocas de la biblioteca");
    if (s.type == OperationType::Drilling && s.hasTool)
        tool = QStringLiteral("Brocas + ") + tool;
    it->setText(2, tool);
    it->setText(3, s.side == board::MachiningSide::Top ? QStringLiteral("Superior") : QStringLiteral("Inferior"));
    QString st = QString::fromUtf8(statusName(op.status));
    QColor stc;
    if (op.status == OpStatus::Ready && op.result) {
        if (!op.result->ok()) {
            st = QStringLiteral("Con errores");
            stc = QColor(192, 57, 43);
        } else {
            int w = 0;
            for (const auto &d : op.result->diagnostics)
                w += d.severity == Severity::Warning;
            if (w) {
                st = QStringLiteral("Generada (%1 aviso%2)").arg(w).arg(w > 1 ? "s" : "");
                stc = QColor(185, 119, 14);
            } else {
                stc = QColor(30, 132, 73);
            }
        }
    } else if (op.status == OpStatus::Stale) {
        stc = QColor(185, 119, 14);
    }
    it->setText(4, st);
    it->setForeground(4, stc.isValid() ? QBrush(stc) : QBrush());
    it->setText(5, op.result && op.status != OpStatus::NotGenerated ? minutes(op.result->stats.estimatedSeconds)
                                                                      : QStringLiteral("—"));
    // Operación desactivada: toda la fila en gris (no se ejecutará)
    for (int c : {1, 2, 3, 5})
        it->setForeground(c, s.enabled ? QBrush() : QBrush(QColor(150, 150, 150)));
    if (!s.enabled) {
        it->setForeground(4, QBrush(QColor(150, 150, 150)));
        it->setText(4, it->text(4) + QStringLiteral(" · desactivada"));
    }
    refreshChildren(it, i);
    rebuilding_ = false;
}

/// Una operación con varias herramientas (p. ej. perforación con varias
/// brocas) muestra cada herramienta como subelemento y, entre ellas, la pausa
/// de cambio que se añadirá al exportar.
void OperationsPage::refreshChildren(QTreeWidgetItem *it, int i)
{
    qDeleteAll(it->takeChildren());
    const auto &op = model_->operation(i);
    if (!op.result || op.result->toolpaths.size() < 2)
        return;
    const QColor pauseFg(140, 85, 0), pauseBg(255, 248, 232);
    std::string lastTool;
    for (const auto &tp : op.result->toolpaths) {
        if (!lastTool.empty() && tp.tool.id != lastTool) {
            auto *p = new QTreeWidgetItem(it);
            p->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            p->setText(1, QStringLiteral("⏸ Cambio a «%1»").arg(QString::fromStdString(tp.tool.name)));
            p->setText(2, QStringLiteral("M0 · fijar cero Z"));
            p->setText(4, QStringLiteral("Al exportar"));
            p->setToolTip(1, QStringLiteral("Pausa obligatoria dentro de la operación: se añade al exportar."));
            for (int c = 0; c < tree_->columnCount(); ++c) {
                p->setForeground(c, pauseFg);
                p->setBackground(c, pauseBg);
            }
        }
        auto *ch = new QTreeWidgetItem(it);
        ch->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        ch->setText(1, QStringLiteral("↳ ") + QString::fromStdString(tp.label));
        ch->setText(2, QString::fromStdString(tp.tool.name));
        lastTool = tp.tool.id;
    }
    it->setExpanded(true);
}

void OperationsPage::refreshSequenceInfo()
{
    const auto d = model_->sequenceDiagnostics();
    QStringList rows;
    for (const auto &x : d) {
        const QString c = x.severity == Severity::Warning ? "#b9770e" : "#555";
        rows << QStringLiteral("<span style='color:%1'>%2</span>").arg(c, QString::fromStdString(x.message).toHtmlEscaped());
    }
    sequenceInfo_->setText(rows.isEmpty() && model_->operationCount() > 0
                               ? QStringLiteral("<span style='color:#1e8449'>Orden de la secuencia sin observaciones.</span>")
                               : rows.join("<br>"));
    double total = 0;
    int pending = 0;
    int pauses = 0;
    for (const auto &op : model_->operations()) {
        if (!op.spec.enabled)
            continue;
        if (op.spec.isPause()) {
            ++pauses;
            continue;
        }
        if (op.result && op.status == OpStatus::Ready)
            total += op.result->stats.estimatedSeconds;
        else
            ++pending;
    }
    totals_->setText(QStringLiteral("Tiempo estimado de las operaciones generadas: <b>%1</b>%2 · %3 pausa(s)")
                         .arg(minutes(total),
                              pending ? QStringLiteral(" (%1 sin generar o desactualizadas)").arg(pending) : QString())
                         .arg(pauses));
}

void OperationsPage::showResult(int i)
{
    resultDiag_->clear();
    if (i < 0 || i >= model_->operationCount()) {
        resultStats_->setText(QString());
        return;
    }
    const auto &op = model_->operation(i);
    if (op.spec.isPause()) {
        resultStats_->setText(QStringLiteral("Pausa: el programa se detiene (M0) con el husillo parado y la herramienta "
                                             "a la altura de cambio. Se reanuda con «Iniciar ciclo».<br><i>%1</i>")
                                  .arg(QString::fromStdString(op.spec.pauseMessage).toHtmlEscaped()));
        return;
    }
    if (!op.result) {
        resultStats_->setText(op.status == OpStatus::Generating ? QStringLiteral("Calculando trayectorias…")
                                                                : QStringLiteral("Sin trayectorias: pulse «Generar trayectorias»."));
        return;
    }
    const auto &st = op.result->stats;
    QString txt = QStringLiteral("Longitud de corte <b>%1 mm</b> · penetraciones %2 · taladros %3 · tiempo estimado <b>%4</b>")
                      .arg(st.cutLength, 0, 'f', 0)
                      .arg(st.plunges)
                      .arg(st.drillCount)
                      .arg(minutes(st.estimatedSeconds));
    if (op.status == OpStatus::Stale)
        txt.prepend(QStringLiteral("<span style='color:#b9770e'><b>Desactualizada:</b> cambió el diseño, la placa o "
                                   "los parámetros. Vuelva a generar.</span><br>"));
    for (const auto &tp : op.result->toolpaths)
        txt += QStringLiteral("<br>• %1").arg(QString::fromStdString(tp.label).toHtmlEscaped());
    resultStats_->setText(txt);
    QStringList rows;
    for (const auto &d : op.result->diagnostics) {
        const QString c = d.severity == Severity::Error ? "#c0392b" : d.severity == Severity::Warning ? "#b9770e" : "#666";
        const QString tag = d.severity == Severity::Error ? "Error" : d.severity == Severity::Warning ? "Aviso" : "Info";
        rows << QStringLiteral("<p style='margin:0 0 4px 0'><span style='color:%1'><b>%2:</b> %3</span></p>")
                    .arg(c, tag, QString::fromStdString(d.message).toHtmlEscaped());
    }
    resultDiag_->setText(rows.join(QString()));
}

// ---------------------------------------------------------------------------
// Generación en segundo plano (una operación cada vez, en el orden pedido)
// ---------------------------------------------------------------------------
void OperationsPage::generate(int index)
{
    if (index < 0 || index >= model_->operationCount())
        return;
    if (model_->operation(index).spec.isPause())
        return;
    const auto id = model_->operation(index).spec.id;
    if (std::find(queue_.begin(), queue_.end(), id) == queue_.end() && id != runningId_)
        queue_.push_back(id);
    model_->markGenerating(index);
    processQueue();
}

void OperationsPage::generateAll()
{
    for (int i = 0; i < model_->operationCount(); ++i)
        if (model_->operation(i).spec.enabled && !model_->operation(i).spec.isPause())
            generate(i);
}

bool OperationsPage::isBusy() const
{
    return running_ || !queue_.empty();
}

void OperationsPage::refreshTools()
{
    editor_->refreshTools();
}

void OperationsPage::processQueue()
{
    // No basta con watcher_.isRunning(): el cálculo puede haber terminado sin que
    // haya llegado todavía la señal `finished`; lanzar otro ahora haría perder
    // ese resultado (la operación se quedaba «Generando…» para siempre).
    if (running_)
        return;
    while (!queue_.empty()) {
        const std::string id = queue_.front();
        queue_.pop_front();
        const int i = model_->indexOfOperation(id);
        if (i < 0)
            continue;
        runningId_ = id;
        runningRevision_ = model_->operation(i).revision;
        running_ = true;
        const cam::OperationSpec spec = model_->operation(i).spec;
        CamInputs in = buildCamContext(*model_, machine_(), tools_->load());
        auto ctx = std::make_shared<cam::CamContext>(std::move(in.ctx));
        auto prep = in.messages;
        watcher_.setFuture(QtConcurrent::run([ctx, spec, prep] {
            auto r = std::make_shared<cam::OperationResult>(cam::generateOperation(spec, *ctx));
            // Avisos al preparar las entradas (contorno abierto, polaridad…)
            Diagnostics pre;
            for (const auto &m : prep)
                pre.push_back({m.severity, 0, (m.file + QStringLiteral(": ") + m.text).toStdString()});
            r->diagnostics.insert(r->diagnostics.begin(), pre.begin(), pre.end());
            auto g = std::make_shared<ToolpathGraphics>(buildGraphics(*r));
            return GenerationOutput{r, g};
        }));
        return;
    }
    runningId_.clear();
    emit generationFinished();
}

void OperationsPage::onGenerated()
{
    running_ = false;
    const GenerationOutput out = watcher_.result();
    const int i = model_->indexOfOperation(runningId_);
    if (i >= 0)
        model_->setOperationResult(i, runningRevision_, out.result, out.graphics);
    runningId_.clear();
    processQueue();
}

void OperationsPage::applyOrder(const QStringList &ids)
{
    // Aplica el nuevo orden con movimientos sucesivos
    for (int target = 0; target < ids.size(); ++target) {
        const int cur = model_->indexOfOperation(ids[target].toStdString());
        if (cur >= 0 && cur != target)
            model_->moveOperation(cur, target);
    }
    rebuildTree();
}

} // namespace adza::app
