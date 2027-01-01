// SPDX-License-Identifier: MIT
#include "SectionPanel.h"
#include "SafetyDialogs.h"

#include "services/GcodeExport.h"
#include "services/ProjectModel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace adza::app {

namespace {
QDoubleSpinBox *spin(double min, double max, double value, int dec, const QString &name)
{
    auto *s = new QDoubleSpinBox;
    s->setRange(min, max);
    s->setDecimals(dec);
    s->setSuffix(QStringLiteral(" mm"));
    s->setValue(value);
    s->setKeyboardTracking(false);
    s->setObjectName(name);
    return s;
}

QString num(double v, int dec = 1)
{
    return QLocale().toString(v, 'f', dec);
}

QLabel *note()
{
    auto *l = new QLabel;
    l->setWordWrap(true);
    l->setObjectName(QStringLiteral("textoSecundario"));
    return l;
}
} // namespace

SectionPanel::SectionPanel(ProjectModel *model, MachineFn machine, QWidget *parent)
    : QGroupBox(QStringLiteral("Placa por secciones"), parent), model_(model), machine_(std::move(machine))
{
    setObjectName(QStringLiteral("panelSecciones"));
    auto *v = new QVBoxLayout(this);
    enabled_ = new QCheckBox(QStringLiteral("Cortar por secciones (placa mayor que la máquina)"));
    enabled_->setObjectName(QStringLiteral("cortePorSecciones"));
    enabled_->setToolTip(QStringLiteral(
        "La placa se corta por partes moviéndola entre una y otra. En cada colocación se miden tres fiduciales con la "
        "sonda 3D y el programa se lleva a la posición real (giro + desplazamiento). Cada trayectoria se corta entera "
        "en una sola sección."));
    v->addWidget(enabled_);
    body_ = new QWidget;
    auto *bv = new QVBoxLayout(body_);
    bv->setContentsMargins(0, 0, 0, 0);
    v->addWidget(body_);

    auto *f = new QFormLayout;
    secW_ = spin(20, 2000, 280, 1, QStringLiteral("anchoSeccion"));
    secH_ = spin(20, 2000, 180, 1, QStringLiteral("altoSeccion"));
    auto *rs = new QHBoxLayout;
    rs->addWidget(secW_);
    rs->addWidget(new QLabel(QStringLiteral("×")));
    rs->addWidget(secH_);
    f->addRow(QStringLiteral("Sección:"), rs);
    travel_ = note();
    travel_->setObjectName(QStringLiteral("recorridoSecciones"));
    f->addRow(QString(), travel_);
    fidKind_ = new QComboBox;
    fidKind_->setObjectName(QStringLiteral("tipoFiducialesSecciones"));
    fidKind_->addItems({QStringLiteral("Agujeros para la sonda 3D"), QStringLiteral("Taladros finos marcados con el láser")});
    fidKind_->setToolTip(QStringLiteral(
        "Sonda 3D: agujeros anchos que la sonda mide sola en cada colocación.\n"
        "Láser: taladros finos y pasantes (Ø 0,8 a 1,5 mm). En cada colocación se centra a mano el puntero láser en cada "
        "uno y se marca. Para cortar con láser (p. ej. MDF) es lo más preciso: la unión no depende del desfase "
        "láser↔husillo."));
    f->addRow(QStringLiteral("Fiduciales:"), fidKind_);
    fidD_ = spin(0.5, 20, 6, 2, QStringLiteral("diametroFiducialSecciones"));
    fidD_->setToolTip(QStringLiteral("Diámetro de los agujeros fiduciales (la bola de la sonda 3D tiene que entrar con holgura; "
                                     "para el láser, el de la broca fina)."));
    f->addRow(QStringLiteral("Fiduciales Ø:"), fidD_);
    overlap_ = spin(0, 5, 0.5, 2, QStringLiteral("traslapeSecciones"));
    overlap_->setToolTip(QStringLiteral(
        "Donde una trayectoria no cabe en ninguna sección se parte en el borde y sigue en otra. El trozo que empieza en "
        "el corte repasa esta distancia del anterior para que la unión no deje marca. 0 = sin traslape."));
    f->addRow(QStringLiteral("Traslape en los cortes:"), overlap_);
    bv->addLayout(f);

    // Fiduciales: tabla X/Y, colocar con el cursor, sugerir
    fiducials_ = new QTableWidget(3, 2);
    fiducials_->setObjectName(QStringLiteral("fiducialesSecciones"));
    fiducials_->setHorizontalHeaderLabels({QStringLiteral("X (mm)"), QStringLiteral("Y (mm)")});
    fiducials_->setVerticalHeaderLabels({QStringLiteral("F1"), QStringLiteral("F2"), QStringLiteral("F3")});
    fiducials_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    fiducials_->verticalHeader()->setDefaultSectionSize(22);
    fiducials_->setMaximumHeight(3 * 22 + fiducials_->horizontalHeader()->sizeHint().height() + 4);
    bv->addWidget(fiducials_);
    auto *rf = new QHBoxLayout;
    place_ = new QPushButton(QStringLiteral("Colocar con el cursor"));
    place_->setObjectName(QStringLiteral("colocarFiduciales"));
    place_->setCheckable(true);
    place_->setToolTip(QStringLiteral("Cada clic en el visor coloca el siguiente fiducial (F1, F2, F3). Después se pueden "
                                      "arrastrar para reacomodarlos."));
    suggest_ = new QPushButton(QStringLiteral("Sugerir"));
    suggest_->setObjectName(QStringLiteral("sugerirFiduciales"));
    rf->addWidget(place_);
    rf->addWidget(suggest_);
    rf->addStretch();
    bv->addLayout(rf);

    // Secciones
    list_ = new QListWidget;
    list_->setObjectName(QStringLiteral("listaSecciones"));
    list_->setMaximumHeight(120);
    bv->addWidget(list_);
    auto *rp = new QFormLayout;
    secX_ = spin(-2000, 4000, 0, 1, QStringLiteral("xSeccion"));
    secY_ = spin(-2000, 4000, 0, 1, QStringLiteral("ySeccion"));
    auto *rxy = new QHBoxLayout;
    rxy->addWidget(secX_);
    rxy->addWidget(secY_);
    rp->addRow(QStringLiteral("Esquina de la sección:"), rxy);
    bv->addLayout(rp);
    auto *rb = new QHBoxLayout;
    add_ = new QPushButton(QStringLiteral("Añadir"));
    add_->setObjectName(QStringLiteral("anadirSeccion"));
    remove_ = new QPushButton(QStringLiteral("Quitar"));
    remove_->setObjectName(QStringLiteral("quitarSeccion"));
    tile_ = new QPushButton(QStringLiteral("Repartir la placa"));
    tile_->setObjectName(QStringLiteral("repartirSecciones"));
    tile_->setToolTip(QStringLiteral("Cubre la placa con secciones del tamaño indicado, en filas y solapadas lo justo."));
    rb->addWidget(add_);
    rb->addWidget(remove_);
    rb->addWidget(tile_);
    rb->addStretch();
    bv->addLayout(rb);
    summary_ = note();
    summary_->setObjectName(QStringLiteral("resumenSecciones"));
    bv->addWidget(summary_);
    precision_ = note();
    precision_->setObjectName(QStringLiteral("precisionFiduciales"));
    bv->addWidget(precision_);
    notes_ = note();
    notes_->setObjectName(QStringLiteral("avisosSecciones"));
    bv->addWidget(notes_);
    // Orden de los programas y herramientas
    auto *fo = new QFormLayout;
    order_ = new QComboBox;
    order_->setObjectName(QStringLiteral("ordenProgramas"));
    order_->addItem(QStringLiteral("Automático: taladros primero, lo pasante al final, menos cambios"));
    order_->addItem(QStringLiteral("Tal cual: el orden de los programas y de cada uno"));
    order_->setToolTip(QStringLiteral("Automático: dentro de cada programa se respeta su orden; entre programas, primero los "
                                      "taladros, después lo demás y lo que atraviesa la placa al final; a igualdad, la "
                                      "herramienta que ya está montada (menos cambios). Con la misma herramienta no hay pausa."));
    fo->addRow(QStringLiteral("Orden en cada sección:"), order_);
    bv->addLayout(fo);
    noMix_ = new QListWidget;
    noMix_->setObjectName(QStringLiteral("noMezclarProgramas"));
    noMix_->setMaximumHeight(70);
    noMix_->setToolTip(QStringLiteral("Marcado: ese programa se corta entero en todas las secciones antes que los demás (p. ej. "
                                      "todos los taladros primero)."));
    // (lo de «No mezclar» de antes: sustituido por la estrategia; se conserva en proyectos viejos)
    noMix_->hide();
    strategy_ = new QComboBox;
    strategy_->setObjectName(QStringLiteral("estrategiaCorte"));
    strategy_->addItem(QStringLiteral("Por sección: todo lo de una sección y luego la siguiente"));
    strategy_->addItem(QStringLiteral("Por operación: cada operación en todas las secciones antes de la siguiente"));
    strategy_->setToolTip(QStringLiteral("Por sección: la placa se coloca una vez por sección (más cambios de herramienta). Por "
                                         "operación: menos cambios de herramienta, pero la placa se coloca (y se miden los "
                                         "fiduciales) una vez por operación y sección."));
    fo->addRow(QStringLiteral("Estrategia:"), strategy_);
    // El plan de corte: los pasos, reordenables (arrastrando o con las flechas)
    planTree_ = new QTreeWidget;
    planTree_->setObjectName(QStringLiteral("planCorte"));
    planTree_->setHeaderLabels({QStringLiteral("#"), QStringLiteral("Sección"), QStringLiteral("Programa"), QStringLiteral("Herramienta"),
                                QStringLiteral("Tipo"), QStringLiteral("Trozos"), QStringLiteral("Aviso")});
    planTree_->setRootIsDecorated(false);
    planTree_->setDragDropMode(QAbstractItemView::InternalMove);
    planTree_->setSelectionMode(QAbstractItemView::SingleSelection);
    planTree_->setMaximumHeight(170);
    planTree_->setToolTip(QStringLiteral("El orden en que se corta lo que falta. Arrastre un paso (o use las flechas) para "
                                         "cambiarlo; los avisos dicen si un orden es dudoso."));
    bv->addWidget(new QLabel(QStringLiteral("Plan de corte (arrastre para reordenar):")));
    bv->addWidget(planTree_);
    auto *rpl = new QHBoxLayout;
    stepUp_ = new QPushButton(QStringLiteral("↑"));
    stepUp_->setObjectName(QStringLiteral("subirPaso"));
    stepDown_ = new QPushButton(QStringLiteral("↓"));
    stepDown_->setObjectName(QStringLiteral("bajarPaso"));
    autoPlan_ = new QPushButton(QStringLiteral("Orden automático"));
    autoPlan_->setObjectName(QStringLiteral("ordenAutomatico"));
    rpl->addWidget(stepUp_);
    rpl->addWidget(stepDown_);
    rpl->addWidget(autoPlan_);
    rpl->addStretch();
    bv->addLayout(rpl);
    cutOrder_ = note();
    cutOrder_->setObjectName(QStringLiteral("ordenCorte"));
    bv->addWidget(cutOrder_);
    connect(strategy_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (loading_)
            return;
        auto p = model_->sectionPlan();
        p.strategy = i == 1 ? calib::SectionPlan::Strategy::ByOperation : calib::SectionPlan::Strategy::BySection;
        p.manualOrder.clear();   // otra estrategia: el orden a mano ya no corresponde
        model_->setSectionPlan(p);
    });
    connect(stepUp_, &QPushButton::clicked, this, [this] { moveStep(planTree_->indexOfTopLevelItem(planTree_->currentItem()), -1); });
    connect(stepDown_, &QPushButton::clicked, this, [this] { moveStep(planTree_->indexOfTopLevelItem(planTree_->currentItem()), 1); });
    connect(autoPlan_, &QPushButton::clicked, this, [this] {
        auto p = model_->sectionPlan();
        if (p.manualOrder.empty())
            return;
        p.manualOrder.clear();
        model_->setSectionPlan(p);
    });
    // Tras arrastrar: el orden de la lista
    connect(planTree_->model(), &QAbstractItemModel::rowsInserted, this, [this] {
        if (loading_)
            return;
        QTimer::singleShot(0, this, [this] {
            std::vector<std::string> keys;
            for (int i = 0; i < planTree_->topLevelItemCount(); ++i)
                keys.push_back(planTree_->topLevelItem(i)->data(0, Qt::UserRole).toString().toStdString());
            setManualOrder(keys);
        });
    });
    connect(order_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (loading_)
            return;
        auto p = model_->sectionPlan();
        p.programOrder = i == 1 ? calib::SectionPlan::ProgramOrder::ImportOrder : calib::SectionPlan::ProgramOrder::ContinueLastTool;
        model_->setSectionPlan(p);
    });
    connect(noMix_, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
        if (loading_ || !it)
            return;
        auto p = model_->sectionPlan();
        const std::string name = it->data(Qt::UserRole).toString().toStdString();
        auto &v = p.noMixPrograms;
        v.erase(std::remove(v.begin(), v.end(), name), v.end());
        if (it->checkState() == Qt::Checked)
            v.push_back(name);
        model_->setSectionPlan(p);
    });
    connect(model_, &ProjectModel::gcodeChanged, this, &SectionPanel::refresh);

    reset_ = new QPushButton(QStringLiteral("Olvidar lo cortado"));
    reset_->setObjectName(QStringLiteral("olvidarHechas"));
    reset_->setToolTip(QStringLiteral("Vuelve a dar por hacer todas las trayectorias y secciones."));
    bv->addWidget(reset_);

    connect(enabled_, &QCheckBox::toggled, this, [this](bool on) {
        if (!loading_)
            setEnabledPlan(on);
    });
    for (QDoubleSpinBox *s : {secW_, secH_, fidD_, overlap_})
        connect(s, &QDoubleSpinBox::valueChanged, this, [this] {
            if (!loading_)
                applyFields();
        });
    connect(fidKind_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (loading_)
            return;
        // Al cambiar de tipo, un Ø razonable para ese tipo (si tenía el del otro)
        const bool laser = i == 1;
        loading_ = true;
        if (laser && fidD_->value() > 2.0)
            fidD_->setValue(1.0);
        else if (!laser && fidD_->value() < 3.0)
            fidD_->setValue(6.0);
        loading_ = false;
        applyFields();
    });
    for (QDoubleSpinBox *s : {secX_, secY_})
        connect(s, &QDoubleSpinBox::valueChanged, this, [this] {
            if (!loading_)
                applySectionPosition();
        });
    connect(fiducials_, &QTableWidget::itemChanged, this, [this] {
        if (!loading_)
            applyFiducialTable();
    });
    connect(place_, &QPushButton::toggled, this, [this](bool on) {
        if (!loading_)
            emit placeFiducialsRequested(on);
    });
    connect(suggest_, &QPushButton::clicked, this, &SectionPanel::suggestFiducials);
    connect(add_, &QPushButton::clicked, this, &SectionPanel::addSection);
    connect(remove_, &QPushButton::clicked, this, &SectionPanel::removeSection);
    connect(tile_, &QPushButton::clicked, this, &SectionPanel::tileSections);
    connect(reset_, &QPushButton::clicked, this, &SectionPanel::resetDone);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int r) {
        if (loading_ || r == selected_)
            return;
        selected_ = r;
        refresh();
        emit selectedSectionChanged(r);
    });
    connect(model_, &ProjectModel::sectionsChanged, this, &SectionPanel::refresh);
    connect(model_, &ProjectModel::materialChanged, this, &SectionPanel::refresh);
    refresh();
}

void SectionPanel::setView(std::shared_ptr<const SectionsView> v)
{
    view_ = std::move(v);
    refresh();
}

void SectionPanel::setSelectedSection(int index)
{
    if (index == selected_)
        return;
    selected_ = index;
    refresh();
    emit selectedSectionChanged(index);
}

void SectionPanel::placingFinished()
{
    loading_ = true;
    place_->setChecked(false);
    loading_ = false;
}

void SectionPanel::setEnabledPlan(bool on)
{
    auto p = model_->sectionPlan();
    p.enabled = on;
    if (on) {
        // Al activarlo por primera vez: secciones del tamaño del recorrido (con margen) y fiduciales sugeridos
        const auto m = machine_();
        if (p.sections.empty()) {
            p.sectionW = std::max(20.0, m.travelX - 20);
            p.sectionH = std::max(20.0, m.travelY - 20);
        }
    }
    model_->setSectionPlan(p);
    if (on && model_->sectionPlan().sections.empty())
        tileSections();
    if (on && model_->sectionPlan().fiducials.size() != 3)
        suggestFiducials();
}

void SectionPanel::applyFields()
{
    auto p = model_->sectionPlan();
    p.sectionW = secW_->value();
    p.sectionH = secH_->value();
    p.fiducialDiameter = fidD_->value();
    p.fiducialKind = fidKind_->currentIndex() == 1 ? calib::SectionPlan::FiducialKind::LaserMark
                                                   : calib::SectionPlan::FiducialKind::Probe;
    p.overlap = overlap_->value();
    for (auto &s : p.sections)
        s.w = p.sectionW, s.h = p.sectionH;   // todas del mismo tamaño
    model_->setSectionPlan(p);
}

void SectionPanel::applyFiducialTable()
{
    auto p = model_->sectionPlan();
    p.fiducials.resize(3, geo::Point(0.0, 0.0));
    for (int r = 0; r < 3; ++r) {
        auto *x = fiducials_->item(r, 0), *y = fiducials_->item(r, 1);
        bool okx = false, oky = false;
        const double vx = x ? QLocale().toDouble(x->text(), &okx) : 0, vy = y ? QLocale().toDouble(y->text(), &oky) : 0;
        if (okx && oky)
            p.fiducials[static_cast<size_t>(r)] = geo::Point(vx, vy);
    }
    model_->setSectionPlan(p);
}

void SectionPanel::applySectionPosition()
{
    auto p = model_->sectionPlan();
    if (selected_ < 0 || selected_ >= static_cast<int>(p.sections.size()))
        return;
    p.sections[static_cast<size_t>(selected_)].x0 = secX_->value();
    p.sections[static_cast<size_t>(selected_)].y0 = secY_->value();
    model_->setSectionPlan(p);
}

void SectionPanel::addSection()
{
    auto p = model_->sectionPlan();
    const auto &m = model_->material();
    calib::Section s;
    s.w = p.sectionW, s.h = p.sectionH;
    // La primera celda de la rejilla de la placa sin una sección en ella
    const int nx = std::max(1, static_cast<int>(std::ceil(m.width / s.w - 1e-9)));
    const int ny = std::max(1, static_cast<int>(std::ceil(m.height / s.h - 1e-9)));
    bool placed = false;
    for (int j = 0; j < ny && !placed; ++j)
        for (int i = 0; i < nx && !placed; ++i) {
            const double x = nx > 1 ? (m.width - s.w) * i / (nx - 1) : 0, y = ny > 1 ? (m.height - s.h) * j / (ny - 1) : 0;
            bool used = false;
            for (const auto &o : p.sections)
                used = used || (std::fabs(o.x0 - x) < 1 && std::fabs(o.y0 - y) < 1);
            if (!used)
                s.x0 = std::max(0.0, x), s.y0 = std::max(0.0, y), placed = true;
        }
    p.sections.push_back(s);
    model_->setSectionPlan(p);
    setSelectedSection(static_cast<int>(p.sections.size()) - 1);
}

void SectionPanel::removeSection()
{
    auto p = model_->sectionPlan();
    if (selected_ < 0 || selected_ >= static_cast<int>(p.sections.size()))
        return;
    const auto &s = p.sections[static_cast<size_t>(selected_)];
    if ((s.fit.ok || s.cut)
        && !popup::question(this, QStringLiteral("Quitar la sección %1").arg(selected_ + 1),
                            QStringLiteral("La sección %1 tiene %2. ¿Quitarla igualmente? (Edición → Deshacer la recupera)")
                                .arg(selected_ + 1)
                                .arg(s.cut ? QStringLiteral("lo cortado marcado") : QStringLiteral("una alineación medida")),
                            false))
        return;
    p.sections.erase(p.sections.begin() + selected_);
    const int next = std::min(selected_, static_cast<int>(p.sections.size()) - 1);
    model_->setSectionPlan(p);
    setSelectedSection(next);
}

void SectionPanel::tileSections()
{
    auto p = model_->sectionPlan();
    int kept = 0;
    for (const auto &s : p.sections)
        kept += s.fit.ok || s.cut;
    if (kept > 0
        && !popup::question(this, QStringLiteral("Repartir la placa"),
                            QStringLiteral("%1 de las secciones actuales tienen alineaciones medidas o lo cortado marcado: al "
                                           "repartir la placa se pierden. ¿Repartirla igualmente? (Edición → Deshacer lo "
                                           "recupera)")
                                .arg(kept),
                            false))
        return;
    const auto &m = model_->material();
    const int nx = std::max(1, static_cast<int>(std::ceil(m.width / p.sectionW - 1e-9)));
    const int ny = std::max(1, static_cast<int>(std::ceil(m.height / p.sectionH - 1e-9)));
    p.sections.clear();
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            calib::Section s;
            s.w = p.sectionW, s.h = p.sectionH;
            s.x0 = nx > 1 ? std::max(0.0, (m.width - s.w) * i / (nx - 1)) : 0;
            s.y0 = ny > 1 ? std::max(0.0, (m.height - s.h) * j / (ny - 1)) : 0;
            p.sections.push_back(s);
        }
    model_->setSectionPlan(p);
    setSelectedSection(p.sections.empty() ? -1 : 0);
}

void SectionPanel::suggestFiducials()
{
    auto p = model_->sectionPlan();
    const auto &m = model_->material();
    // Las secciones se cruzan en una franja estrecha: a lo largo de ella, lo más separados posible
    if (std::vector<geo::Point> strip; calib::suggestFiducialsInOverlap(p, m.width, m.height, strip)) {
        p.fiducials = strip;
        model_->setSectionPlan(p);
        return;
    }
    // Triángulo alrededor del centro: lo bastante abierto para el giro y lo bastante cerca del
    // centro para alcanzarlo desde cada sección
    const double cx = m.width / 2, cy = m.height / 2;
    const double a = std::clamp(std::min(m.width, m.height) * 0.15, 15.0, 45.0), b = a * 0.8;
    p.fiducials = {geo::Point(cx - a, cy - b / 2), geo::Point(cx + a, cy - b / 2), geo::Point(cx + a * 0.25, cy + b)};
    model_->setSectionPlan(p);
}

void SectionPanel::resetDone()
{
    auto p = model_->sectionPlan();
    if (!popup::question(this, QStringLiteral("Olvidar lo cortado"),
                         QStringLiteral("Se vuelven a dar por hacer todas las trayectorias y secciones. ¿Seguir? (Edición → "
                                        "Deshacer lo recupera)"),
                         false))
        return;
    p.done.clear();
    p.programKey.clear();
    for (auto &s : p.sections)
        s.cut = false;
    model_->setSectionPlan(p);
}

std::vector<calib::PlanStep> SectionPanel::planSteps() const
{
    if (!view_)
        return {};
    const auto &p = model_->sectionPlan();
    const auto &progs = model_->gcodePrograms();
    std::vector<char> noMix;
    std::vector<std::string> names;
    for (const auto &g : progs) {
        noMix.push_back(std::find(p.noMixPrograms.begin(), p.noMixPrograms.end(), g.name.toStdString()) != p.noMixPrograms.end());
        names.push_back(g.name.toStdString());
    }
    return calib::cutPlanSteps(view_->assignment, static_cast<int>(p.sections.size()),
                               p.strategy == calib::SectionPlan::Strategy::ByOperation, noMix,
                               p.programOrder == calib::SectionPlan::ProgramOrder::ContinueLastTool, p.lastCutTool,
                               [this](int k) { return sectionTrajectoryIds(*view_, k); },
                               calib::classifyPieces(view_->assignment, view_->programs, model_->material().thickness), names,
                               p.manualOrder);
}

void SectionPanel::setManualOrder(const std::vector<std::string> &keys)
{
    auto p = model_->sectionPlan();
    if (p.manualOrder == keys)
        return;
    p.manualOrder = keys;
    model_->setSectionPlan(p);
}

void SectionPanel::moveStep(int row, int delta)
{
    const auto steps = planSteps();
    const int to = row + delta;
    if (row < 0 || to < 0 || row >= static_cast<int>(steps.size()) || to >= static_cast<int>(steps.size()))
        return;
    std::vector<std::string> keys;
    for (const auto &s : steps)
        keys.push_back(s.key);
    std::swap(keys[static_cast<size_t>(row)], keys[static_cast<size_t>(to)]);
    setManualOrder(keys);
    planTree_->setCurrentItem(planTree_->topLevelItem(to));
}

QString SectionPanel::cutOrderText() const
{
    if (!view_)
        return QString();
    const auto &progs = model_->gcodePrograms();
    const auto steps = planSteps();
    std::vector<calib::CutGroup> order;
    for (const auto &s : steps)
        order.push_back(s.g);
    if (order.empty())
        return QString();
    QStringList rows;
    int changes = 0;
    for (size_t i = 0; i < order.size(); ++i) {
        const auto &g = order[i];
        if (i > 0 && std::fabs(g.tool - order[i - 1].tool) > 1e-6)
            ++changes;   // (otro programa con la misma herramienta: sin cambio)
        rows << QStringLiteral("%1. Sección %2 · %3 · Ø %4 mm%6 · %5 trozos")
                    .arg(i + 1)
                    .arg(g.section + 1)
                    .arg(g.program < progs.size() ? progs[g.program].name : QStringLiteral("?"))
                    .arg(num(g.tool, 3))
                    .arg(g.pieces.size())
                    .arg(g.kind == calib::OpKind::Drill     ? QStringLiteral(" · taladros")
                         : g.kind == calib::OpKind::Through ? QStringLiteral(" · pasante")
                                                            : QString());
    }
    QString issues;
    for (const auto &s : steps)
        if (!s.issue.empty())
            issues += QStringLiteral("<br><span style='color:%1'>%2 Sección %3: %4</span>")
                          .arg(s.critical ? QStringLiteral("#c0392b") : QStringLiteral("#b9770e"))
                          .arg(s.critical ? QStringLiteral("Error:") : QStringLiteral("Aviso:"))
                          .arg(s.g.section + 1)
                          .arg(QString::fromStdString(s.issue).toHtmlEscaped());
    return QStringLiteral("<b>Orden de corte</b> (lo que falta; %1 cambios de herramienta · %2 colocaciones de la placa%3):<br>%4%5")
        .arg(changes)
        .arg(calib::placementsOf(steps))
        .arg(model_->sectionPlan().manualOrder.empty() ? QString() : QStringLiteral(" · orden a mano"))
        .arg(rows.join(QStringLiteral("<br>")))
        .arg(issues);
}

void SectionPanel::refresh()
{
    loading_ = true;
    const auto &p = model_->sectionPlan();
    const auto m = machine_();
    enabled_->setChecked(p.enabled);
    body_->setVisible(p.enabled);
    secW_->setMaximum(std::max(20.0, m.travelX));
    secH_->setMaximum(std::max(20.0, m.travelY));
    secW_->setValue(p.sectionW);
    secH_->setValue(p.sectionH);
    fidD_->setValue(p.fiducialDiameter);
    fidKind_->setCurrentIndex(p.fiducialKind == calib::SectionPlan::FiducialKind::LaserMark ? 1 : 0);
    overlap_->setValue(p.overlap);
    travel_->setText(QStringLiteral("Como mucho el recorrido de la máquina: %1 × %2 mm ($130/$131).")
                         .arg(num(m.travelX), num(m.travelY)));
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 2; ++c) {
            const bool has = r < static_cast<int>(p.fiducials.size());
            const double v = has ? (c == 0 ? p.fiducials[static_cast<size_t>(r)].x : p.fiducials[static_cast<size_t>(r)].y) : 0;
            fiducials_->setItem(r, c, new QTableWidgetItem(has ? num(v, 2) : QString()));
        }
    if (selected_ >= static_cast<int>(p.sections.size()))
        selected_ = static_cast<int>(p.sections.size()) - 1;
    list_->clear();
    for (size_t k = 0; k < p.sections.size(); ++k) {
        const auto &s = p.sections[k];
        QString t = QStringLiteral("Sección %1 · X %2, Y %3").arg(k + 1).arg(num(s.x0), num(s.y0));
        if (view_ && k < view_->assignment.perSection.size())
            t += QStringLiteral(" · %1 trozos").arg(view_->assignment.perSection[k]);
        if (s.cut)
            t += QStringLiteral(" · cortada");
        else if (s.fit.ok)
            t += QStringLiteral(" · fiduciales medidos");
        list_->addItem(t);
    }
    list_->setCurrentRow(selected_);
    const bool hasSel = selected_ >= 0 && selected_ < static_cast<int>(p.sections.size());
    secX_->setEnabled(hasSel);
    secY_->setEnabled(hasSel);
    remove_->setEnabled(hasSel);
    if (hasSel) {
        secX_->setValue(p.sections[static_cast<size_t>(selected_)].x0);
        secY_->setValue(p.sections[static_cast<size_t>(selected_)].y0);
    }
    if (view_) {
        const auto &a = view_->assignment;
        const int pieces = static_cast<int>(a.pieces.size());
        summary_->setText(QStringLiteral("%1 trayectorias en %2 trozos (%3 partidas en el borde de una sección): %4 hechos "
                                         "(gris), %5 por cortar, %6 apartados para la última sección por pasar por un "
                                         "fiducial (naranja), %7 fuera de todas las secciones (violeta).")
                              .arg(view_->trajectories.size())
                              .arg(pieces)
                              .arg(a.splitTrajectories.size())
                              .arg(a.doneCount)
                              .arg(pieces - a.doneCount - static_cast<int>(a.unplaceable.size()))
                              .arg(a.fiducialHazard.size())
                              .arg(a.unplaceable.size()));
        QStringList rows;
        for (const auto &d : view_->planDiagnostics)
            rows << QStringLiteral("<span style='color:%1'>%2</span>")
                        .arg(d.severity == Severity::Error ? QStringLiteral("#c0392b") : QStringLiteral("#b9770e"),
                             QString::fromStdString(d.message).toHtmlEscaped());
        notes_->setText(rows.isEmpty() ? QStringLiteral("<span style='color:#1e8449'>El plan es válido para esta máquina.</span>")
                                       : rows.join(QStringLiteral("<br>")));
    } else {
        summary_->setText(QStringLiteral("Abra un programa G-code para ver qué corta cada sección."));
        notes_->clear();
    }
    // Orden de los programas y lo que no se mezcla
    order_->setCurrentIndex(p.programOrder == calib::SectionPlan::ProgramOrder::ImportOrder ? 1 : 0);
    noMix_->clear();
    std::vector<char> noMix;
    const auto &progs = model_->gcodePrograms();
    for (const auto &g : progs) {
        const bool on = std::find(p.noMixPrograms.begin(), p.noMixPrograms.end(), g.name.toStdString()) != p.noMixPrograms.end();
        auto *it = new QListWidgetItem(g.name);
        it->setData(Qt::UserRole, g.name);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        noMix_->addItem(it);
        noMix.push_back(on);
    }
    noMix_->setVisible(false);
    strategy_->setCurrentIndex(p.strategy == calib::SectionPlan::Strategy::ByOperation ? 1 : 0);
    planTree_->clear();
    {
        const auto steps = planSteps();
        for (size_t i = 0; i < steps.size(); ++i) {
            const auto &s = steps[i];
            auto *it = new QTreeWidgetItem;
            it->setData(0, Qt::UserRole, QString::fromStdString(s.key));
            it->setText(0, QString::number(i + 1));
            it->setText(1, QString::number(s.g.section + 1));
            it->setText(2, s.g.program < progs.size() ? progs[s.g.program].name : QStringLiteral("?"));
            it->setText(3, QStringLiteral("Ø %1").arg(num(s.g.tool, 3)));
            it->setText(4, s.g.kind == calib::OpKind::Drill ? QStringLiteral("taladros")
                           : s.g.kind == calib::OpKind::Through ? QStringLiteral("pasante")
                                                                : QStringLiteral("fresado"));
            it->setText(5, QString::number(s.g.pieces.size()));
            it->setText(6, QString::fromStdString(s.issue));
            if (!s.issue.empty())
                it->setForeground(6, s.critical ? QColor(192, 57, 43) : QColor(185, 119, 14));
            it->setFlags((it->flags() | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
            planTree_->addTopLevelItem(it);
        }
    }
    cutOrder_->setText(cutOrderText());
    if (p.fiducials.size() == 3 && !p.sections.empty()) {
        const double e = calib::planEdgeError(p);
        precision_->setText(QStringLiteral("Fiduciales: separación máx. %1 mm · error estimado en el extremo ≈ %2 mm%3")
                                .arg(num(calib::fiducialSeparation(p.fiducials), 0))
                                .arg(e > 99 ? QStringLiteral("—") : num(e, 3))
                                .arg(e > 0.1 ? QStringLiteral(" <span style='color:#b9770e'>(más de 0,1: sepárelos más)</span>")
                                             : QString()));
    } else {
        precision_->clear();
    }
    loading_ = false;
}

} // namespace adza::app
