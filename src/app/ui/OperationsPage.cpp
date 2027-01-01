// SPDX-License-Identifier: MIT
#include "OperationsPage.h"
#include "kit/ViewBar.h"
#include "Controls.h"

#include "OperationEditor.h"
#include "Theme.h"
#include "Icons.h"
#include "PcbViewer.h"
#include "GcodeExportDialog.h"
#include "SafetyDialogs.h"
#include "services/CamContextBuilder.h"
#include "services/GcodeExport.h"
#include "services/ProjectModel.h"
#include "services/ToolLibraryStore.h"

#include <QAction>
#include <QButtonGroup>
#include <QTableWidget>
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
#include <QWidgetAction>
#include <QHash>
#include <QPainter>
#include <QApplication>
#include <QMouseEvent>
#include <QPropertyAnimation>
#include <QShortcut>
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
    QPixmap pm(24, 24);
    pm.setDevicePixelRatio(2.0);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawEllipse(QRectF(1.5, 1.5, 9, 9));
    return QIcon(pm);
}

const OperationType kTypes[] = {OperationType::WorkAreaCut, OperationType::Isolation, OperationType::Clearing, OperationType::Drilling,
                                OperationType::Contour, OperationType::LaserExpose,
                                OperationType::Fiducials, OperationType::LaserRefHole};   // la pausa va aparte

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
    // Visor a todo el ancho; abajo, la secuencia como línea de tiempo (y su detalle plegable)
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto *split = new QSplitter(Qt::Vertical);
    root->addWidget(split, 1);

    // ===== Izquierda: asistente rápido, secuencia y resumen =====================
    quick_ = buildQuickAssistant();
    quick_->setVisible(false);

    auto *seqBox = new QGroupBox;
    seqBox->setObjectName(QStringLiteral("tarjetaSecuencia"));
    auto *sv = new QVBoxLayout(seqBox);
    sv->setContentsMargins(10, 10, 10, 10);
    auto *seqHead = new QHBoxLayout;
    auto *seqTitle = new QLabel(QStringLiteral("SECUENCIA"));
    seqTitle->setObjectName(QStringLiteral("tituloTarjeta"));
    seqHead->addWidget(seqTitle, 1);

    // Botón «Añadir» con el menú de tipos (nombre + descripción)
    auto *btnAdd = new QToolButton;
    btnAdd->setObjectName(QStringLiteral("anadirOperacion"));
    btnAdd->setText(QStringLiteral("Añadir"));
    btnAdd->setToolTip(QStringLiteral("Añadir operación"));
    btnAdd->setIcon(icons::icon(QStringLiteral("plus"), Qt::white));
    btnAdd->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btnAdd->setPopupMode(QToolButton::InstantPopup);
    theme::setRole(btnAdd, theme::Role::Primary);
    auto *menu = new QMenu(btnAdd);
    menu->setObjectName(QStringLiteral("menuAnadir"));
    auto addEntry = [this, menu](OperationType t, const QString &iconName, const QString &name, const QString &objName,
                                 std::function<void()> fn) {
        auto *wa = new QWidgetAction(menu);
        wa->setObjectName(objName);
        wa->setText(name);
        auto *b = new QToolButton;
        b->setAutoRaise(true);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setIcon(icons::icon(iconName, operationAccent(t)));
        b->setIconSize(QSize(22, 22));
        b->setText(name);
        b->setToolTip(operationDescription(t));
        b->setStyleSheet(QStringLiteral("QToolButton { text-align: left; padding: 5px 12px; min-width: 200px; }"));
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        wa->setDefaultWidget(b);
        connect(b, &QToolButton::clicked, wa, &QAction::trigger);
        connect(wa, &QAction::triggered, this, [menu, fn] {
            menu->hide();
            fn();
        });
        menu->addAction(wa);
        return wa;
    };
    const QHash<OperationType, QString> typeIcons = {
        {OperationType::Isolation, QStringLiteral("iso")},       {OperationType::Clearing, QStringLiteral("clear")},
        {OperationType::Drilling, QStringLiteral("drill")},      {OperationType::Contour, QStringLiteral("contour")},
        {OperationType::WorkAreaCut, QStringLiteral("contour")},
        {OperationType::LaserExpose, QStringLiteral("laser")},   {OperationType::Fiducials, QStringLiteral("fiducial")},
        {OperationType::LaserRefHole, QStringLiteral("target")},
        {OperationType::Pause, QStringLiteral("pause")}};
    for (OperationType t : kTypes)
        addEntry(t, typeIcons.value(t), QString::fromUtf8(cam::operationTypeName(t)),
                 QStringLiteral("anadirOp_%1").arg(static_cast<int>(t)), [this, t] { addOperation(t); });
    menu->addSeparator();
    addEntry(OperationType::Pause, typeIcons.value(OperationType::Pause), QStringLiteral("Pausa (M0)"),
             QStringLiteral("anadirPausa"), [this] { addPause(); });
    btnAdd->setMenu(menu);
    sv->addLayout(seqHead);

    tree_ = new SequenceTree;
    tree_->setObjectName(QStringLiteral("secuencia"));
    tree_->setToolTip(QStringLiteral("Se ejecuta de arriba abajo. Reordene arrastrando o con las flechas. "
                                     "Las filas en ámbar son pausas (M0)."));
    tree_->setColumnCount(6);
    tree_->setHeaderLabels({QStringLiteral("Paso"), QStringLiteral("Operación"), QStringLiteral("Herramienta"),
                            QStringLiteral("Cara"), QStringLiteral("Estado"), QStringLiteral("Tiempo")});
    tree_->setRootIsDecorated(true);
    tree_->setIndentation(14);
    tree_->setUniformRowHeights(true);
    tree_->setDragDropMode(QAbstractItemView::NoDragDrop);   // se reordena arrastrando en la línea de tiempo
    tree_->setDefaultDropAction(Qt::MoveAction);
    tree_->setSelectionMode(QAbstractItemView::SingleSelection);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(2, QHeaderView::Interactive);
    tree_->setColumnWidth(2, 105);
    tree_->setColumnHidden(3, true);   // cara y estado: en el panel de la operación
    tree_->setColumnHidden(4, true);
    tree_->setMinimumHeight(110);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sv->addWidget(tree_, 1);

    auto iconBtn = [](const QString &icon, const QString &tip) {
        auto *b = new QPushButton(icons::icon(icon), QString());
        b->setToolTip(tip);
        b->setFixedWidth(38);
        return b;
    };
    auto *bar = new QHBoxLayout;
    btnUp_ = iconBtn(QStringLiteral("up"), QStringLiteral("Subir"));
    btnDown_ = iconBtn(QStringLiteral("down"), QStringLiteral("Bajar"));
    btnDup_ = iconBtn(QStringLiteral("copy"), QStringLiteral("Duplicar"));
    btnDel_ = iconBtn(QStringLiteral("trash"), QStringLiteral("Eliminar"));
    btnDel_->setIcon(icons::icon(QStringLiteral("trash"), QColor(192, 57, 43)));
    for (auto *b : {btnUp_, btnDown_, btnDup_, btnDel_})
        bar->addWidget(b);
    // Borrar y reordenar se hacen en la línea de tiempo (clic derecho, Supr, arrastrar): el
    // detalle de la secuencia queda solo para consultar
    for (auto *b : {btnUp_, btnDown_, btnDel_})
        b->hide();
    bar->addStretch();
    btnGenAll_ = new QPushButton(icons::icon(QStringLiteral("refresh"), Qt::white), QStringLiteral("Generar todas"));
    btnGenAll_->setObjectName(QStringLiteral("generarTodas"));
    sv->addLayout(bar);
    autoPauses_ = new QCheckBox(QStringLiteral("Pausas automáticas en cambios de herramienta o cara"));
    autoPauses_->setObjectName(QStringLiteral("pausasAutomaticas"));
    autoPauses_->setToolTip(QStringLiteral(
        "Inserta una pausa (M0) entre dos operaciones con herramientas distintas o de caras distintas, y la\n"
        "quita si al reordenar deja de hacer falta. Las pausas que añada usted no se tocan.\n"
        "Aunque se desactive, al exportar nunca se cambia de herramienta sin una pausa."));
    autoPauses_->setChecked(model_->sequenceSettings().autoPauses);
    theme::markExpert(autoPauses_);
    sv->addWidget(autoPauses_);
    sequenceInfo_ = new QLabel;
    sequenceInfo_->setWordWrap(true);
    sequenceInfo_->setTextFormat(Qt::RichText);
    sequenceInfo_->setObjectName(QStringLiteral("revisionSecuencia"));
    totals_ = new QLabel;
    totals_->setObjectName(QStringLiteral("textoSecundario"));
    sequenceInfo_->hide();   // los avisos van a las notificaciones (sequenceWarnings)
    totals_->hide();          // el total va en la línea de tiempo
    sv->addWidget(sequenceInfo_);
    sv->addWidget(totals_);
    auto *bar2 = new QHBoxLayout;
    btnSim_ = new QPushButton(icons::icon(QStringLiteral("play")), QStringLiteral("Simular"));
    btnSim_->setObjectName(QStringLiteral("simular"));
    btnExport_ = new QPushButton(icons::icon(QStringLiteral("export")), QStringLiteral("Exportar G-code…"));
    btnExport_->setObjectName(QStringLiteral("exportarGcode"));
    Q_UNUSED(bar2);

    // Detalle de la secuencia (árbol con los cambios de herramienta y resumen del trabajo),
    // plegado bajo el visor; se abre con «Detalle» en la línea de tiempo
    drawer_ = new QWidget;
    drawer_->setObjectName(QStringLiteral("detalleSecuencia"));
    auto *dl = new QHBoxLayout(drawer_);
    dl->setContentsMargins(8, 6, 8, 6);
    dl->setSpacing(8);
    dl->addWidget(seqBox, 3);
    dl->addWidget(new FitScrollArea(buildSummary(), 90), 2);
    drawer_->setVisible(false);

    // ===== Centro: visor con las trayectorias ====================================
    auto *center = new QWidget;
    auto *rv = new QVBoxLayout(center);
    rv->setContentsMargins(0, 0, 0, 0);
    rv->setSpacing(0);
    // Barra de vista estándar (la misma que en Preparar)
    auto *vbar = new ViewBar(false);
    auto *aOnly = new QAction(icons::icon(QStringLiteral("target")), QStringLiteral("Solo la seleccionada"), this);
    aOnly->setObjectName(QStringLiteral("soloSeleccionada"));
    aOnly->setCheckable(true);
    auto *aWidth = new QAction(icons::icon(QStringLiteral("tool")), QStringLiteral("Ancho de herramienta"), this);
    aWidth->setObjectName(QStringLiteral("anchoHerramienta"));
    aWidth->setCheckable(true);
    aWidth->setToolTip(QStringLiteral("Ancho de herramienta\nDibuja el ancho real que barre la herramienta"));
    auto *aFit = new QAction(icons::icon(QStringLiteral("fit")), QStringLiteral("Ajustar a la vista"), this);
    vbar->addTool(aFit);
    vbar->addTool(aOnly);
    vbar->addTool(aWidth);
    viewer_ = new PcbViewer(model_);
    viewer_->setShowMachineArea(false);
    viewer_->setLayerDimming(0.45); // las trayectorias destacan sobre el cobre
    // El visor lleva encima la ventana flotante de la operación (estilo «comando»)
    auto *viewHost = new QWidget;
    auto *vh = new QVBoxLayout(viewHost);
    vh->setContentsMargins(0, 0, 0, 0);
    vh->addWidget(viewer_);
    rv->addWidget(viewHost, 1);
    vbar->floatOver(viewHost);   // píldora flotante abajo al centro, como en A1
    split->addWidget(center);
    split->addWidget(drawer_);
    split->setCollapsible(0, false);

    // ===== Derecha: panel de la operación seleccionada ===========================
    auto *opPanel = new QWidget;
    opPanel->setObjectName(QStringLiteral("panelOperacion"));
    auto *ov = new QVBoxLayout(opPanel);
    ov->setContentsMargins(10, 10, 10, 10);
    ov->setSpacing(8);
    opHeader_ = new QLabel;
    opHeader_->setObjectName(QStringLiteral("cabeceraOperacion"));
    opHeader_->setTextFormat(Qt::RichText);
    opHeader_->setWordWrap(true);
    ov->addWidget(opHeader_);
    auto *edScroll = new QScrollArea;
    edScroll->setWidgetResizable(true);
    edScroll->setFrameShape(QFrame::NoFrame);
    edScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *edHost = new QWidget;
    auto *ev = new QVBoxLayout(edHost);
    ev->setContentsMargins(0, 0, 4, 0);
    editor_ = new OperationEditor(model_, [this] { return tools_->load(); });
    ev->addWidget(editor_);
    ev->addStretch();
    edScroll->setWidget(edHost);
    ov->addWidget(edScroll, 1);
    auto *resBox = new QWidget;
    auto *rl = new QVBoxLayout(resBox);
    rl->setContentsMargins(0, 0, 0, 0);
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
    editor_->addSection(QStringLiteral("Resultado"), resBox, false);   // plegado: la vista ya lo muestra
    btnGen_ = new QPushButton(icons::icon(QStringLiteral("play"), Qt::white), QStringLiteral("Generar trayectorias"));
    btnGen_->setObjectName(QStringLiteral("generarOperacion"));
    theme::setRole(btnGen_, theme::Role::Primary);
    ov->addWidget(btnGen_);
    // Ventana flotante de la operación seleccionada, sobre el visor (arrastrable; se
    // cierra con ✕, que deja la secuencia sin selección)
    opWindow_ = new FloatingPanel(QString(), QString(), false, viewHost);
    opWindow_->setProperty("ventanaOperacion", true);
    opWindow_->resize(390, 600);
    opWindow_->setContent(opPanel);
    opWindow_->setFillHeight(true);
    opWindow_->setAcceptButton(true);
    opWindow_->placeAt(Qt::TopRightCorner, 10);
    opWindow_->hide();
    connect(opWindow_, &FloatingPanel::closed, this, [this] { tree_->setCurrentItem(nullptr); });
    editorArea_ = opWindow_;
    split->setStretchFactor(0, 1);
    split->setSizes({700, 240});

    // Asistente rápido (modo simple): ventana flotante arriba a la izquierda del visor
    quickWindow_ = new FloatingPanel(QStringLiteral("Asistente rápido"), QStringLiteral("bolt"), false, viewHost);
    quickWindow_->resize(330, 300);
    quickWindow_->setContent(quick_);
    quickWindow_->placeAt(Qt::TopLeftCorner, 10);
    quickWindow_->hide();

    // ===== Abajo: línea de tiempo de la secuencia ================================
    strip_ = new QWidget;
    strip_->setObjectName(QStringLiteral("lineaTiempo"));
    strip_->setAttribute(Qt::WA_StyledBackground, true);
    auto *stl = new QHBoxLayout(strip_);
    stl->setContentsMargins(8, 4, 8, 4);
    stl->setSpacing(4);
    // Como en A1: navegación por los pasos a la izquierda, solo iconos; añadir está en CREAR
    btnAdd->hide();
    stl->addWidget(btnAdd);
    auto navButton = [this, stl](const char *name, const char *icon, const QString &tip, auto fn) {
        auto *b = new QToolButton;
        b->setObjectName(QLatin1String(name));
        b->setProperty("botonLineaTiempo", true);
        b->setIcon(icons::icon(QLatin1String(icon)));
        b->setIconSize(QSize(14, 14));
        b->setToolTip(tip);
        b->setAutoRaise(true);
        connect(b, &QToolButton::clicked, this, fn);
        stl->addWidget(b);
        return b;
    };
    auto stepTo = [this](int delta, bool absolute) {
        const int n = model_->operationCount();
        if (n == 0)
            return;
        int i = absolute ? (delta < 0 ? 0 : n - 1) : std::clamp(selectedOperation() + delta, 0, n - 1);
        selectOperation(i);
    };
    navButton("pasoPrimero", "prev", QStringLiteral("Primer paso"), [stepTo] { stepTo(-1, true); });
    navButton("pasoAnterior", "left", QStringLiteral("Paso anterior"), [stepTo] { stepTo(-1, false); });
    navButton("simularLineaTiempo", "play", QStringLiteral("Simular (F5)"), [this] { btnSim_->click(); });
    navButton("pasoSiguiente", "right", QStringLiteral("Paso siguiente"), [stepTo] { stepTo(1, false); });
    navButton("pasoUltimo", "next", QStringLiteral("Último paso"), [stepTo] { stepTo(1, true); });
    stl->addSpacing(14);
    auto *chipScroll = new QScrollArea;
    chipScroll->setObjectName(QStringLiteral("pasosLineaTiempo"));
    chipScroll->setWidgetResizable(true);
    chipScroll->setFrameShape(QFrame::NoFrame);
    chipScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    chipScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    chipScroll->setFixedHeight(36);
    auto *chipHost = new QWidget;
    chipHost->setObjectName(QStringLiteral("pasosHost"));
    chips_ = new QHBoxLayout(chipHost);
    chips_->setContentsMargins(0, 0, 0, 0);
    chips_->setSpacing(4);
    chips_->addStretch(1);
    chipScroll->setWidget(chipHost);
    stl->addWidget(chipScroll, 1);
    stripTotal_ = new QLabel;
    stripTotal_->setObjectName(QStringLiteral("totalLineaTiempo"));
    stl->addWidget(stripTotal_);
    auto compact = [](QPushButton *b, const QString &tip) {
        b->setText(QString());
        b->setToolTip(tip);
        b->setFixedSize(34, 30);
        b->setProperty("botonLineaTiempo", true);
    };
    compact(btnGenAll_, QStringLiteral("Generar todas"));
    btnGenAll_->setIcon(icons::icon(QStringLiteral("refresh")));
    compact(btnSim_, QStringLiteral("Simular (F5)"));
    compact(btnExport_, QStringLiteral("Exportar G-code (Ctrl+E)"));
    // Generar, simular y exportar están en la cinta (GENERAR, EXPORTAR) y en el botón de reproducir
    for (auto *b : {btnGenAll_, btnSim_, btnExport_}) {
        stl->addWidget(b);
        b->hide();
    }
    stripTotal_->hide();
    auto *detail = new QToolButton;
    detail->setObjectName(QStringLiteral("verDetalleSecuencia"));
    detail->setIcon(icons::icon(QStringLiteral("cog")));
    detail->setToolTip(QStringLiteral("Detalle de la secuencia y resumen"));
    detail->setCheckable(true);
    detail->setAutoRaise(true);
    connect(detail, &QToolButton::toggled, drawer_, &QWidget::setVisible);
    stl->addWidget(detail);
    root->addWidget(strip_);

    connect(viewer_, &PcbViewer::viewSideChanged, vbar, [vbar](PcbViewer::ViewSide sd) {
        vbar->setView(sd == PcbViewer::ViewSide::Top ? ViewBar::Top : ViewBar::Bottom);
    });
    connect(vbar, &ViewBar::viewRequested, this, [this](int v) {
        viewer_->setViewSide(v == ViewBar::Bottom ? PcbViewer::ViewSide::Bottom : PcbViewer::ViewSide::Top);
    });
    connect(viewer_, &PcbViewer::cursorMoved, vbar, &ViewBar::setCoordinates);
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
    connect(btnDel_, &QPushButton::clicked, this, [this] { deleteOperation(selectedOperation()); });
    // Supr: elimina la operación seleccionada (con advertencia). En un campo de texto Supr
    // sigue borrando texto: el campo se queda la tecla antes que el atajo.
    auto *del = new QShortcut(QKeySequence(Qt::Key_Delete), this);
    del->setObjectName(QStringLiteral("atajoEliminarOperacion"));
    connect(del, &QShortcut::activated, this, [this] {
        if (selectedOperation() >= 0)
            deleteOperation(selectedOperation());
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
        refreshHeader(i);
        updateOperationWindow(i);
        for (int k = 0; k < chipButtons_.size(); ++k)
            chipButtons_[k]->setChecked(k == i);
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
        refreshSummary();
        if (i == selectedOperation()) {
            showResult(i);
            refreshHeader(i);
        }
    });
    connect(&watcher_, &QFutureWatcher<GenerationOutput>::finished, this, &OperationsPage::onGenerated);
    connect(model_, &ProjectModel::calibrationChanged, this, &OperationsPage::refreshSummary);
    btnGenAll_->setProperty("rol", QStringLiteral("primario"));
    btnDel_->setProperty("rol", QStringLiteral("peligro"));
    theme::markExpert(btnDup_);
    theme::markExpert(autoPauses_);
    rebuildTree();
}

// ---------------------------------------------------------------------------
int OperationsPage::addOperation(OperationType type)
{
    // Una cara: la del cobre. Doble cara: la que se está viendo en el visor (la operación
    // nueva es para la cara en la que se trabaja en ese momento).
    const board::MachiningSide side =
        model_->board().sides == board::Sides::Single
            ? (model_->board().singleSidedCopper == board::CopperSide::Top ? board::MachiningSide::Top
                                                                           : board::MachiningSide::Bottom)
            : (viewer_->viewSide() == PcbViewer::ViewSide::Bottom ? board::MachiningSide::Bottom
                                                                  : board::MachiningSide::Top);
    auto spec = cam::defaultSpec(type, tools_->load(), side);
    if (type == OperationType::Fiducials && model_->calibration().fiducials.positions.size() < static_cast<size_t>(board::kMinFiducials)) {
        // Posiciones de partida en las esquinas (se ajustan en la sección «Fiduciales»)
        auto f = model_->calibration().fiducials;
        f.positions = board::suggestFiducials(model_->board(), 4, f.diameter);
        model_->defineFiducials(f);
    }
    const int i = model_->addOperation(spec);
    selectOperation(i);
    return i;
}

void OperationsPage::selectOperation(int index, bool openWindow)
{
    quietSelect_ = !openWindow;
    if (index >= 0 && index < tree_->topLevelItemCount())
        tree_->setCurrentItem(tree_->topLevelItem(index));
    else
        tree_->setCurrentItem(nullptr);
    quietSelect_ = false;
    if (openWindow)
        updateOperationWindow(selectedOperation());   // ya elegida: solo abre su ventana
}

bool OperationsPage::closeOperationWindow()
{
    if (!opWindow_ || !opWindow_->isVisible())
        return false;
    opWindow_->hide();
    viewer_->setFitInsets(QMargins(navInset_, 0, 0, 50));
    return true;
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
    // La seleccionada por su id guardado en la fila, no por su posición: la secuencia ya
    // cambió (p. ej. una pausa automática nueva antes de ella al cambiar de herramienta) y
    // en esa posición ahora puede haber otra operación.
    std::string selId;
    {
        auto *cur = tree_->currentItem();
        while (cur && cur->parent())
            cur = cur->parent();
        if (cur)
            selId = cur->data(0, Qt::UserRole).toString().toStdString();
    }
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
    refreshSummary();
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
    it->setIcon(1, swatch(operationAccent(s.type)));
    it->setText(1, QString::fromStdString(s.name));
    it->setToolTip(1, QString::fromUtf8(cam::operationTypeName(s.type)));
    it->setCheckState(1, s.enabled ? Qt::Checked : Qt::Unchecked);
    if (s.isPause()) {
        const bool dark = theme::current() == theme::Mode::Dark;
        const QColor bg = dark ? QColor(58, 44, 20) : QColor(255, 241, 214), fg = dark ? QColor(240, 190, 110) : QColor(140, 85, 0);
        it->setText(1, QString::fromStdString(s.name));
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
    // Cara y estado van en columnas ocultas (panel estrecho): también en la ayuda emergente
    const QString tip = QStringLiteral("%1 · %2").arg(it->text(3), it->text(4));
    for (int c = 0; c < 6; ++c)
        it->setToolTip(c, tip);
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
    const bool dark = theme::current() == theme::Mode::Dark;
    const QColor pauseFg = dark ? QColor(240, 190, 110) : QColor(140, 85, 0), pauseBg = dark ? QColor(48, 38, 20) : QColor(255, 248, 232);
    std::string lastTool;
    for (const auto &tp : op.result->toolpaths) {
        if (!lastTool.empty() && tp.tool.id != lastTool) {
            auto *p = new QTreeWidgetItem(it);
            p->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            p->setText(1, QStringLiteral("Cambio a «%1»").arg(QString::fromStdString(tp.tool.name)));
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
        ch->setText(1, QString::fromStdString(tp.label));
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
        const QString c = x.severity == Severity::Warning ? "#b9770e" : "gray";
        rows << QStringLiteral("<span style='color:%1'>%2</span>").arg(c, QString::fromStdString(x.message).toHtmlEscaped());
    }
    sequenceInfo_->setText(rows.isEmpty() && model_->operationCount() > 0
                               ? QStringLiteral("<span style='color:#1e8449'>Orden de la secuencia sin observaciones.</span>")
                               : rows.join("<br>"));
    // Solo las advertencias, y solo cuando cambian: a las notificaciones (esquina inferior derecha)
    QStringList warnings;
    for (const auto &x : d)
        if (x.severity == Severity::Warning || x.severity == Severity::Error)
            warnings << QString::fromStdString(x.message);
    if (warnings != lastWarnings_) {
        QStringList fresh;
        for (const QString &w : warnings)
            if (!lastWarnings_.contains(w))
                fresh << w;
        lastWarnings_ = warnings;
        if (!fresh.isEmpty())
            emit sequenceWarnings(fresh);
    }
    refreshStrip();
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

void OperationsPage::refreshStrip()
{
    if (!chips_)
        return;
    for (auto *c : chipButtons_) {
        chips_->removeWidget(c);
        c->hide();
        c->deleteLater();
    }
    chipButtons_.clear();
    for (auto *sep : chipSeparators_) {
        chips_->removeWidget(sep);
        sep->deleteLater();
    }
    chipSeparators_.clear();
    const int sel = selectedOperation();
    double total = 0;
    int pending = 0;
    for (int i = 0; i < model_->operationCount(); ++i) {
        const auto &op = model_->operation(i);
        const auto &sp = op.spec;
        auto *b = new QToolButton;
        b->setObjectName(QStringLiteral("paso_%1").arg(i));
        b->setProperty("chipPaso", true);
        b->setProperty("pausa", sp.isPause());
        b->setCheckable(true);
        b->setChecked(i == sel);
        b->setAutoRaise(true);
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setIcon(icons::icon(operationIconName(static_cast<int>(sp.type)), operationAccent(sp.type)));
        b->setIconSize(QSize(18, 18));
        QString t;
        if (sp.isPause()) {
            t = QStringLiteral("M0");
        } else {
            const bool ready = op.result && op.status == OpStatus::Ready;
            if (sp.enabled) {
                if (ready)
                    total += op.result->stats.estimatedSeconds;
                else
                    ++pending;
            }
            t = QString::fromStdString(sp.name) + QLatin1Char('\n')
                + (ready ? minutes(op.result->stats.estimatedSeconds) : QStringLiteral("sin generar"));
        }
        b->setText(t);
        b->setToolTip(QStringLiteral("Paso %1 · %2").arg(i + 1).arg(t.replace(QLatin1Char('\n'), QStringLiteral(" · "))));
        if (sp.isPause()) {   // las pausas, entre separadores
            auto *sep = new QFrame;
            sep->setObjectName(QStringLiteral("separadorPaso"));
            sep->setFixedSize(1, 18);
            chips_->insertWidget(chips_->count() - 1, sep);
            chipSeparators_ << sep;
        }
        b->setEnabled(true);
        if (!sp.enabled)
            b->setProperty("desactivado", true);
        connect(b, &QToolButton::clicked, this, [this, i] { selectOperation(i); });
        // Clic derecho: menú del paso. Arrastrar: reordenar (ver eventFilter)
        b->setProperty("opId", QString::fromStdString(sp.id));
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(b, &QToolButton::customContextMenuRequested, this, [this, b, i](const QPoint &pos) {
            selectOperation(i, false);
            QMenu *m = stepMenu(i);
            m->setAttribute(Qt::WA_DeleteOnClose);
            m->popup(b->mapToGlobal(pos));
        });
        b->installEventFilter(this);
        chips_->insertWidget(chips_->count() - 1, b);
        chipButtons_ << b;
        if (sp.isPause()) {
            auto *sep = new QFrame;
            sep->setObjectName(QStringLiteral("separadorPaso"));
            sep->setFixedSize(1, 18);
            chips_->insertWidget(chips_->count() - 1, sep);
            chipSeparators_ << sep;
        }
    }
    stripTotal_->setText(model_->operationCount() == 0
                             ? QString()
                             : QStringLiteral("<b>%1</b>%2").arg(minutes(total), pending ? QStringLiteral(" · %1 sin generar").arg(pending) : QString()));
}

QMenu *OperationsPage::stepMenu(int i)
{
    auto *m = new QMenu(this);
    m->setObjectName(QStringLiteral("menuPaso"));
    if (i < 0 || i >= model_->operationCount())
        return m;
    const auto &sp = model_->operation(i).spec;
    m->addAction(icons::icon(QStringLiteral("edit")), QStringLiteral("Abrir la ventana de la operación"), this,
                 [this, i] { selectOperation(i); });
    if (!sp.isPause())
        m->addAction(icons::icon(QStringLiteral("play")), QStringLiteral("Generar trayectorias"), this, [this, i] { generate(i); });
    m->addAction(icons::icon(QStringLiteral("copy")), QStringLiteral("Duplicar"), this, [this, i] {
        const int k = model_->duplicateOperation(i);
        if (k >= 0)
            selectOperation(k, false);
    });
    m->addSeparator();
    QAction *before = m->addAction(icons::icon(QStringLiteral("left")), QStringLiteral("Mover antes"), this,
                                   [this, i] { moveOperationAnimated(i, i - 1); });
    before->setEnabled(i > 0);
    QAction *after = m->addAction(icons::icon(QStringLiteral("right")), QStringLiteral("Mover después"), this,
                                  [this, i] { moveOperationAnimated(i, i + 1); });
    after->setEnabled(i + 1 < model_->operationCount());
    m->addAction(sp.enabled ? QStringLiteral("Desactivar") : QStringLiteral("Activar"), this,
                 [this, i, on = !sp.enabled] { model_->setOperationEnabled(i, on); });
    m->addSeparator();
    QAction *del = m->addAction(icons::icon(QStringLiteral("trash"), QColor(192, 57, 43)), QStringLiteral("Eliminar…"), this,
                                [this, i] { deleteOperation(i); });
    del->setShortcut(QKeySequence(Qt::Key_Delete));   // solo se muestra: el atajo es el de la página
    del->setObjectName(QStringLiteral("eliminarPaso"));
    return m;
}

bool OperationsPage::deleteOperation(int i)
{
    if (i < 0 || i >= model_->operationCount())
        return false;
    const auto &sp = model_->operation(i).spec;
    const QString what = sp.isPause() ? QStringLiteral("la pausa «%1»").arg(QString::fromStdString(sp.name))
                                      : QStringLiteral("la operación «%1»").arg(QString::fromStdString(sp.name));
    if (!popup::question(this, QStringLiteral("Eliminar"),
                         QStringLiteral("¿Eliminar %1 (paso %2)?\n\nSe puede recuperar con Deshacer (Ctrl+Z).").arg(what).arg(i + 1),
                         false, 1))
        return false;
    model_->removeOperation(i);
    if (model_->operationCount() > 0)
        selectOperation(std::min(i, model_->operationCount() - 1), false);
    return true;
}

void OperationsPage::moveOperationAnimated(int from, int to)
{
    const int n = model_->operationCount();
    if (from < 0 || from >= n || to < 0 || to >= n || from == to)
        return;
    chipOldX_.clear();
    for (auto *c : chipButtons_)
        chipOldX_.insert(c->property("opId").toString(), c->x());
    const std::string id = model_->operation(from).spec.id;
    model_->moveOperation(from, to);
    const int k = model_->indexOfOperation(id);
    if (k >= 0)
        selectOperation(k, false);
    // Cuando la fila de pasos ya tiene sus posiciones nuevas, cada paso se desliza desde donde estaba
    QTimer::singleShot(0, this, [this] { animateChips(); });
}

void OperationsPage::animateChips()
{
    if (chipOldX_.isEmpty() || chipButtons_.isEmpty())
        return;
    if (QWidget *host = chipButtons_.first()->parentWidget(); host && host->layout()) {
        host->layout()->invalidate();   // devuelve a su sitio también al que se arrastró
        host->layout()->activate();
    }
    for (auto *c : chipButtons_) {
        const auto it = chipOldX_.constFind(c->property("opId").toString());
        const QPoint end = c->pos();
        if (it == chipOldX_.constEnd() || *it == end.x())
            continue;
        auto *a = new QPropertyAnimation(c, "pos", c);
        a->setDuration(260);
        a->setEasingCurve(QEasingCurve::OutCubic);
        a->setStartValue(QPoint(*it, end.y()));
        a->setEndValue(end);
        a->start(QAbstractAnimation::DeleteWhenStopped);
    }
    chipOldX_.clear();
}

int OperationsPage::dropIndex(int centerX) const
{
    // Cuántos de los otros pasos quedan a la izquierda del centro del que se arrastra
    int k = 0;
    for (auto *c : chipButtons_)
        if (c != drag_.chip && c->geometry().center().x() < centerX)
            ++k;
    return k;
}

bool OperationsPage::eventFilter(QObject *o, QEvent *e)
{
    auto *chip = qobject_cast<QToolButton *>(o);
    if (!chip || !chipButtons_.contains(chip))
        return QWidget::eventFilter(o, e);
    switch (e->type()) {
    case QEvent::MouseButtonPress: {
        auto *me = static_cast<QMouseEvent *>(e);
        if (me->button() == Qt::LeftButton) {
            drag_ = ChipDrag{};
            drag_.chip = chip;
            drag_.from = chipButtons_.indexOf(chip);
            drag_.press = me->globalPosition().toPoint();
            drag_.startX = chip->x();
        }
        break;
    }
    case QEvent::MouseMove: {
        auto *me = static_cast<QMouseEvent *>(e);
        if (drag_.chip != chip || !(me->buttons() & Qt::LeftButton))
            break;
        const int dx = me->globalPosition().toPoint().x() - drag_.press.x();
        if (!drag_.active && std::abs(dx) < QApplication::startDragDistance())
            break;
        if (!drag_.active) {
            drag_.active = true;
            chip->setDown(false);
            chip->raise();
            chip->setCursor(Qt::ClosedHandCursor);
            if (!dropMarker_) {
                dropMarker_ = new QWidget(chip->parentWidget());
                dropMarker_->setObjectName(QStringLiteral("marcaSoltarPaso"));
                dropMarker_->setAttribute(Qt::WA_TransparentForMouseEvents);
                dropMarker_->setAutoFillBackground(true);
                QPalette pal = dropMarker_->palette();
                pal.setColor(QPalette::Window, theme::accent());
                dropMarker_->setPalette(pal);
            }
        }
        // El paso sigue al ratón y una línea marca dónde quedará
        const int maxX = std::max(0, chip->parentWidget()->width() - chip->width());
        chip->move(std::clamp(drag_.startX + dx, 0, maxX), chip->y());
        const int to = dropIndex(chip->geometry().center().x());
        int mx = 0;
        QList<QToolButton *> others;
        for (auto *c : chipButtons_)
            if (c != chip)
                others << c;
        if (others.isEmpty())
            mx = chip->x();
        else if (to < others.size())
            mx = others[to]->x() - 3;
        else
            mx = others.last()->geometry().right() + 2;
        dropMarker_->setGeometry(mx, chip->y(), 2, chip->height());
        dropMarker_->show();
        dropMarker_->raise();
        chip->raise();
        return true;
    }
    case QEvent::MouseButtonRelease: {
        if (drag_.chip != chip || !drag_.active) {
            drag_ = ChipDrag{};
            break;
        }
        const int from = drag_.from;
        const int to = dropIndex(chip->geometry().center().x());
        chip->unsetCursor();
        chip->setDown(false);
        if (dropMarker_)
            dropMarker_->hide();
        drag_ = ChipDrag{};
        if (to != from) {
            moveOperationAnimated(from, to);
        } else {
            // Sin cambio: vuelve a su sitio deslizándose
            chipOldX_.insert(chip->property("opId").toString(), chip->x());
            QTimer::singleShot(0, this, [this] { animateChips(); });
        }
        return true;   // sin «clic»
    }
    default:
        break;
    }
    return QWidget::eventFilter(o, e);
}

void OperationsPage::refreshHeader(int i)
{
    if (!opHeader_)
        return;
    if (i < 0 || i >= model_->operationCount()) {
        opHeader_->setText(QStringLiteral("<b style='font-size:12pt'>Ninguna operación</b><br>"
                                          "<span style='color:gray'>Seleccione una en la secuencia o pulse «Añadir».</span>"));
        btnGen_->setEnabled(false);
        return;
    }
    const auto &op = model_->operation(i);
    const auto &s = op.spec;
    QStringList info{QString::fromUtf8(cam::operationTypeName(s.type))};
    if (!s.isPause()) {
        info << (s.side == board::MachiningSide::Top ? QStringLiteral("cara superior") : QStringLiteral("cara inferior"));
        info << QString::fromUtf8(statusName(op.status)).toLower();
        if (op.result)
            info << minutes(op.result->stats.estimatedSeconds);
    }
    // El nombre va en el título de la ventana flotante; aquí, el paso y el estado
    opHeader_->setText(QStringLiteral("<span style='color:%1'>●</span>&nbsp;<span style='color:gray'>Paso %2 · %3</span>")
                           .arg(operationAccent(s.type).name())
                           .arg(i + 1)
                           .arg(info.join(QStringLiteral(" · "))));
    btnGen_->setEnabled(!s.isPause());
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
        const QString c = d.severity == Severity::Error ? "#c0392b" : d.severity == Severity::Warning ? "#b9770e" : "gray";
        const QString tag = d.severity == Severity::Error ? "Error" : d.severity == Severity::Warning ? "Aviso" : "Info";
        rows << QStringLiteral("<p style='margin:0 0 4px 0'><span style='color:%1'><b>%2:</b> %3</span></p>")
                    .arg(c, tag, QString::fromStdString(d.message).toHtmlEscaped());
    }
    resultDiag_->setText(rows.join(QString()));
    // «Resultado» va plegado; se abre solo si hay algo que revisar (avisos o errores)
    bool attention = op.status == OpStatus::Stale;
    for (const auto &d : op.result->diagnostics)
        attention = attention || d.severity != Severity::Info;
    if (attention)
        editor_->setSectionExpanded(QStringLiteral("Resultado"), true);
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
        if (spec.skipCleared) {
            for (int j = 0; j < i; ++j) {
                const auto &prev = model_->operation(j);
                if (prev.spec.isPause() || !prev.spec.enabled)
                    continue;
                cam::PriorOperation po;
                po.spec = prev.spec;
                if (prev.status == OpStatus::Ready)
                    po.result = prev.result;
                in.ctx.prior.push_back(std::move(po));
            }
        }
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


// ---------------------------------------------------------------------------
// Modo simple: asistente rápido
// ---------------------------------------------------------------------------
QWidget *OperationsPage::buildQuickAssistant()
{
    auto *box = new QGroupBox(QStringLiteral("Asistente rápido"));
    box->setObjectName(QStringLiteral("asistenteRapido"));
    auto *v = new QVBoxLayout(box);
    v->setSpacing(8);
    auto *q1 = new QLabel(QStringLiteral("¿Qué quiere fabricar?"));
    v->addWidget(q1);
    quickPlan_ = new QButtonGroup(box);
    const struct {
        QuickPlan plan;
        const char *title, *detail, *name;
    } plans[] = {
        {QuickPlan::SingleSide, "Placa de una cara", "Aislar, taladrar y recortar", "planUnaCara"},
        {QuickPlan::DoubleSide, "Placa de doble cara", "Fiduciales, dos caras y volteo", "planDobleCara"},
        {QuickPlan::DrillOnly, "Solo taladrar", "Sin fresar el cobre", "planSoloTaladrar"},
    };
    auto *row = new QHBoxLayout;
    for (const auto &p : plans) {
        auto *b = new QPushButton(QStringLiteral("%1\n%2").arg(QString::fromUtf8(p.title), QString::fromUtf8(p.detail)));
        b->setObjectName(QString::fromLatin1(p.name));
        b->setCheckable(true);
        b->setMinimumHeight(54);
        b->setStyleSheet(QStringLiteral("text-align: left; padding: 6px 10px;"));
        quickPlan_->addButton(b, static_cast<int>(p.plan));
        row->addWidget(b, 1);
    }
    quickPlan_->button(model_->board().sides == board::Sides::Double ? 1 : 0)->setChecked(true);
    v->addLayout(row);
    auto *q2 = new QHBoxLayout;
    q2->addWidget(new QLabel(QStringLiteral("Calidad del aislamiento:")));
    quickQuality_ = new QButtonGroup(box);
    int id = 0;
    for (const char *t : {"Rápida", "Normal", "Fina"}) {
        auto *b = new QPushButton(QString::fromUtf8(t));
        b->setCheckable(true);
        b->setObjectName(QStringLiteral("calidad%1").arg(id));
        quickQuality_->addButton(b, id++);
        q2->addWidget(b);
    }
    quickQuality_->button(1)->setChecked(true);
    q2->addStretch();
    v->addLayout(q2);
    auto *create = new QPushButton(QStringLiteral("Crear y generar la secuencia"));
    create->setObjectName(QStringLiteral("crearSecuencia"));
    create->setProperty("rol", QStringLiteral("primario"));
    v->addWidget(create);
    create->setToolTip(QStringLiteral(
        "Rápida: 1 pasada de aislamiento. Normal: 2 pasadas. Fina: 3 pasadas con más solape. Los demás parámetros "
        "salen de la biblioteca de herramientas; se pueden ajustar en el modo Experto."));
    quickInfo_ = new QLabel;   // solo el resultado al crear (la explicación va en la ayuda del botón)
    quickInfo_->setWordWrap(true);
    quickInfo_->setTextFormat(Qt::RichText);
    v->addWidget(quickInfo_);
    connect(create, &QPushButton::clicked, this, [this] {
        createQuickSequence(static_cast<QuickPlan>(quickPlan_->checkedId()), quickQuality_->checkedId());
    });
    return box;
}

void OperationsPage::setSimpleMode(bool simple)
{
    simple_ = simple;
    quick_->setVisible(simple);
    if (quickWindow_)
        quickWindow_->setVisible(simple);
    updateOperationWindow(selectedOperation());
}

QString OperationsPage::operationIconName(int type)
{
    switch (static_cast<cam::OperationType>(type)) {
    case cam::OperationType::Isolation: return QStringLiteral("iso");
    case cam::OperationType::Drilling: return QStringLiteral("drill");
    case cam::OperationType::Contour: return QStringLiteral("contour");
    case cam::OperationType::LaserExpose: return QStringLiteral("laser");
    case cam::OperationType::WorkAreaCut: return QStringLiteral("contour");
    case cam::OperationType::Clearing: return QStringLiteral("clear");
    case cam::OperationType::LaserRefHole: return QStringLiteral("target");
    case cam::OperationType::Fiducials: return QStringLiteral("fiducial");
    default: break;
    }
    return static_cast<cam::OperationType>(type) == cam::OperationType::Pause ? QStringLiteral("pause") : QStringLiteral("clear");
}

void OperationsPage::updateOperationWindow(int i)
{
    if (!opWindow_)
        return;
    // Elegir sin abrir (un clic en el navegador): si ya estaba abierta, sigue a la elegida
    const bool show = !simple_ && i >= 0 && i < model_->operationCount() && (!quietSelect_ || opWindow_->isVisible());
    // Libres: el navegador (izquierda), la ventana de la operación (derecha) y la barra de vista (abajo)
    viewer_->setFitInsets(QMargins(navInset_, 0, show ? opWindow_->width() + 20 : 0, 50));
    if (show) {
        const auto &s = model_->operation(i).spec;
        opWindow_->setTitle(QString::fromStdString(s.name), operationIconName(static_cast<int>(s.type)));
        if (!opWindow_->isVisible()) {
            opWindow_->show();
            opWindow_->raise();
        }
    } else {
        opWindow_->hide();
    }
}

int OperationsPage::createQuickSequence(QuickPlan plan, int quality)
{
    if (model_->operationCount() > 0
        && !popup::question(this, QStringLiteral("Asistente rápido"),
                            QStringLiteral("La secuencia actual tiene %1 operación(es). ¿Sustituirla por la nueva?")
                                .arg(model_->operationCount()),
                            false))
        return 0;
    using board::MachiningSide;
    auto b = model_->board();
    QStringList notes;
    if (plan == QuickPlan::DoubleSide && b.sides != board::Sides::Double) {
        b.sides = board::Sides::Double;
        model_->setBoard(b);
        notes << QStringLiteral("La placa se cambió a doble cara.");
    }
    const MachiningSide copper = b.sides == board::Sides::Double || b.singleSidedCopper == board::CopperSide::Top
                                     ? MachiningSide::Top
                                     : MachiningSide::Bottom;
    if (plan == QuickPlan::DoubleSide && model_->calibration().fiducials.empty()) {
        auto f = model_->calibration().fiducials;
        f.positions = board::suggestFiducials(b, 4, f.diameter);
        model_->setFiducials(f);
        notes << QStringLiteral("Se colocaron 4 fiduciales en las esquinas (ajustables en Dispositivo → Calibración).");
    }
    while (model_->operationCount() > 0)
        model_->removeOperation(model_->operationCount() - 1);

    const auto library = tools_->load();
    const int passes = std::clamp(quality, 0, 2) + 1;
    const double overlap = quality >= 2 ? 0.5 : 0.4;
    auto add = [&](OperationType t, MachiningSide side) {
        auto spec = cam::defaultSpec(t, library, side);
        spec.side = side;
        if (t == OperationType::Isolation) {
            spec.passes = passes;
            spec.overlap = overlap;
        }
        model_->addOperation(spec);
    };
    switch (plan) {
    case QuickPlan::SingleSide:
        add(OperationType::Isolation, copper);
        add(OperationType::Drilling, copper);
        add(OperationType::Contour, copper);
        break;
    case QuickPlan::DoubleSide:
        add(OperationType::Fiducials, MachiningSide::Top);
        add(OperationType::Isolation, MachiningSide::Top);
        add(OperationType::Drilling, MachiningSide::Top);
        add(OperationType::Isolation, MachiningSide::Bottom);
        add(OperationType::Contour, MachiningSide::Bottom);
        break;
    case QuickPlan::DrillOnly:
        add(OperationType::Drilling, copper);
        add(OperationType::Contour, copper);
        break;
    }
    int created = 0;
    for (const auto &op : model_->operations())
        created += !op.spec.isPause();
    QStringList tools;
    for (const auto &op : model_->operations())
        if (!op.spec.isPause()) {
            const QString t = op.spec.hasTool ? QString::fromStdString(op.spec.tool.name) : QStringLiteral("brocas de la biblioteca");
            if (!tools.contains(t))
                tools << t;
        }
    quickInfo_->setText(QStringLiteral("<b>%1 operaciones creadas.</b> Herramientas que necesitará: %2.%3")
                            .arg(created)
                            .arg(tools.join(QStringLiteral(", ")).toHtmlEscaped())
                            .arg(notes.isEmpty() ? QString() : QStringLiteral("<br>") + notes.join(QStringLiteral(" "))));
    selectOperation(0);
    generateAll();
    return created;
}

// ---------------------------------------------------------------------------
// Resumen del trabajo (tiempos por operación, cambios de herramienta)
// ---------------------------------------------------------------------------
QWidget *OperationsPage::buildSummary()
{
    auto *box = new QGroupBox(QStringLiteral("Resumen del trabajo"));
    box->setObjectName(QStringLiteral("resumenTrabajo"));
    box->setMinimumWidth(300);
    auto *v = new QVBoxLayout(box);
    summaryTotal_ = new QLabel;
    summaryTotal_->setObjectName(QStringLiteral("valorGrande"));
    v->addWidget(summaryTotal_);
    summary_ = new QTableWidget(0, 3);
    summary_->setObjectName(QStringLiteral("tablaResumen"));
    summary_->setHorizontalHeaderLabels({QStringLiteral("Operación"), QStringLiteral("Herramienta"), QStringLiteral("Tiempo")});
    summary_->verticalHeader()->setVisible(false);
    summary_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    summary_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
    summary_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    summary_->setColumnWidth(1, 110);
    summary_->setTextElideMode(Qt::ElideRight);
    summary_->setWordWrap(false);
    summary_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    summary_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    summary_->setSelectionMode(QAbstractItemView::NoSelection);
    summary_->setShowGrid(false);
    summary_->setFocusPolicy(Qt::NoFocus);
    v->addWidget(summary_, 1);
    auto *tcTitle = new QLabel(QStringLiteral("Cambios de herramienta y de cara"));
    tcTitle->setObjectName(QStringLiteral("tituloTarjeta"));
    v->addWidget(tcTitle);
    toolChanges_ = new QLabel;
    toolChanges_->setObjectName(QStringLiteral("cambiosHerramienta"));
    toolChanges_->setWordWrap(true);
    toolChanges_->setTextFormat(Qt::RichText);
    v->addWidget(toolChanges_);
    summaryNote_ = new QLabel;
    summaryNote_->setObjectName(QStringLiteral("avisoResumen"));
    summaryNote_->setWordWrap(true);
    summaryNote_->setTextFormat(Qt::RichText);
    v->addWidget(summaryNote_);
    return box;
}

void OperationsPage::refreshSummary()
{
    if (!summary_)
        return;
    summary_->setRowCount(0);
    double total = 0;
    int pending = 0;
    QStringList changes;
    std::string lastTool;
    int lastSide = -1;
    int n = 0;
    for (int i = 0; i < model_->operationCount(); ++i) {
        const auto &op = model_->operation(i);
        const auto &s = op.spec;
        if (!s.enabled || s.isPause())
            continue;
        const bool ready = op.result && op.status == OpStatus::Ready;
        const int r = summary_->rowCount();
        summary_->insertRow(r);
        auto *name = new QTableWidgetItem(swatch(operationAccent(s.type)), QString::fromStdString(s.name));
        name->setToolTip(QString::fromUtf8(cam::operationTypeName(s.type)));
        summary_->setItem(r, 0, name);
        summary_->setItem(r, 1, new QTableWidgetItem(s.hasTool ? QString::fromStdString(s.tool.name) : QStringLiteral("Brocas")));
        summary_->setItem(r, 2, new QTableWidgetItem(ready ? minutes(op.result->stats.estimatedSeconds) : QStringLiteral("sin generar")));
        if (ready)
            total += op.result->stats.estimatedSeconds;
        else
            ++pending;
        // Herramientas en el orden en que se usan (una perforación puede usar varias brocas)
        std::vector<std::pair<std::string, std::string>> used;
        if (ready)
            for (const auto &tp : op.result->toolpaths)
                used.emplace_back(tp.tool.id, tp.tool.name);
        else if (s.hasTool)
            used.emplace_back(s.tool.id, s.tool.name);
        const int side = s.side == board::MachiningSide::Top ? 0 : 1;
        if (lastSide >= 0 && side != lastSide)
            changes << QStringLiteral("Voltear la placa antes de «%1»").arg(QString::fromStdString(s.name).toHtmlEscaped());
        lastSide = side;
        for (const auto &[id, toolName] : used) {
            if (id == lastTool)
                continue;
            const QString tn = QString::fromStdString(toolName).toHtmlEscaped();
            if (lastTool.empty())
                changes << QStringLiteral("%1 <span style='color:gray'>(al inicio)</span>").arg(tn);
            else
                changes << QStringLiteral("%1 <span style='color:gray'>(antes de «%2»)</span>")
                               .arg(tn, QString::fromStdString(s.name).toHtmlEscaped());
            lastTool = id;
        }
        ++n;
    }
    summaryTotal_->setText(n == 0 ? QStringLiteral("Sin operaciones")
                                  : QStringLiteral("Total %1%2")
                                        .arg(minutes(total))
                                        .arg(pending ? QStringLiteral(" · %1 sin generar").arg(pending) : QString()));
    QStringList numbered;
    for (int i = 0; i < changes.size(); ++i)
        numbered << QStringLiteral("%1. %2").arg(i + 1).arg(changes[i]);
    toolChanges_->setText(numbered.isEmpty() ? QStringLiteral("—") : numbered.join(QStringLiteral("<br>")));
    const auto &cs = model_->calibration().settings;
    QStringList notes;
    if (!cs.heightMap)
        notes << QStringLiteral("<b>Mapa de alturas desactivado:</b> la profundidad del aislamiento puede variar con la "
                                "ondulación de la placa (Dispositivo → Correcciones).");
    if (cs.align == calib::AlignMethod::None && model_->board().sides == board::Sides::Double)
        notes << QStringLiteral("<b>Doble cara sin alineación:</b> las dos caras pueden quedar desplazadas.");
    summaryNote_->setText(notes.join(QStringLiteral("<br><br>")));
    summaryNote_->setStyleSheet(notes.isEmpty() ? QString()
                                                : QStringLiteral("QLabel { background: #FFF6E5; color: #6B4A12; border: 1px solid "
                                                                 "#F2C27A; border-radius: 6px; padding: 8px; }"));
    summaryNote_->setVisible(!notes.isEmpty());
}

} // namespace adza::app
