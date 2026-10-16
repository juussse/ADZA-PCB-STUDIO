// SPDX-License-Identifier: MIT
#include "CalibrationPage.h"
#include "Controls.h"
#include "Icons.h"

#include "SafetyDialogs.h"
#include "board/Placement.h"
#include "gcode/GcodeProgram.h"
#include "machine/GrblCommands.h"
#include "services/CamContextBuilder.h"
#include "services/MachineLink.h"
#include "services/ProjectModel.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace adza::app {

using board::MachiningSide;

namespace {
QString num(double v, int dec = 3)
{
    return QLocale().toString(v, 'f', dec);
}

QDoubleSpinBox *spin(double lo, double hi, double val, int dec, const QString &suffix = QStringLiteral(" mm"))
{
    auto *s = new QDoubleSpinBox;
    s->setRange(lo, hi);
    s->setDecimals(dec);
    s->setValue(val);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    return s;
}

QSpinBox *ispin(int lo, int hi, int val)
{
    auto *s = new QSpinBox;
    s->setRange(lo, hi);
    s->setValue(val);
    s->setKeyboardTracking(false);
    return s;
}

QLabel *note(const QString &html)
{
    auto *l = new QLabel(html);
    l->setWordWrap(true);
    l->setTextFormat(Qt::RichText);
    return l;
}

QString now()
{
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}
} // namespace

// ===========================================================================
// Pestaña
// ===========================================================================
CalibrationPage::CalibrationPage(ProjectModel *model, MachineFn machine, MachineLink *link, QWidget *parent)
    : QWidget(parent), model_(model), machineFn_(std::move(machine)), sim_(qobject_cast<SimulatedMachineLink *>(link)),
      link_(link)
{
    machine_ = machineFn_();
    auto *right = new QVBoxLayout(this);
    right->setContentsMargins(0, 0, 0, 0);
    steps_ = new StepIndicator({QStringLiteral("Sonda"), QStringLiteral("Cero Z"), QStringLiteral("Mapa de alturas"),
                                QStringLiteral("Alineación"), QStringLiteral("Revisar")});
    steps_->setObjectName(QStringLiteral("pasosCalibracion"));
    steps_->setToolTip(QStringLiteral("Pasos de la calibración. Clic en un paso para ir a él."));
    right->addWidget(steps_);
    {
        auto *top = new QHBoxLayout;
        side_ = new QComboBox;
        side_->setObjectName(QStringLiteral("caraCalibracion"));
        side_->addItem(QStringLiteral("Cara superior"));
        side_->addItem(QStringLiteral("Cara inferior"));
        side_->setCurrentIndex(model_->board().sides == board::Sides::Single
                                       && model_->board().singleSidedCopper == board::CopperSide::Bottom
                                   ? 1
                                   : 0);
        probe_ = new QComboBox;
        probe_->setObjectName(QStringLiteral("sondaCalibracion"));
        top->addWidget(new QLabel(QStringLiteral("Cara:")));
        top->addWidget(side_);
        top->addWidget(new QLabel(QStringLiteral("Sonda:")));
        top->addWidget(probe_, 1);
        right->addLayout(top);
        machineInfo_ = note(QString());
        right->addWidget(machineInfo_);
    }
    // --- Métodos -----------------------------------------------------------
    auto *tabs = new QTabWidget;
    methods_ = tabs;
    tabs->setObjectName(QStringLiteral("metodosCalibracion"));
    const double W = model_->board().stockWidth, H = model_->board().stockHeight;
    // Mapa de alturas
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->addWidget(note(QStringLiteral(
            "La sonda toca el cobre en una rejilla de puntos y se guarda la altura de cada uno. Primero mide el "
            "<b>punto de referencia</b> (por defecto, el centro de la placa): con la sonda de <b>continuidad</b> la "
            "propia herramienta es la sonda y el cero Z se fija ahí; con la <b>3D</b>, fije después el cero Z de la "
            "herramienta en ese punto.<br>"
            "La corrección se activa en la pestaña <b>Correcciones</b>.")));
        auto *f = new QFormLayout;
        // 6 mm dentro del borde: fuera de los fiduciales sugeridos
        hx0_ = spin(-500, 500, 6, 2);
        hy0_ = spin(-500, 500, 6, 2);
        hx1_ = spin(-500, 500, W - 6, 2);
        hy1_ = spin(-500, 500, H - 6, 2);
        auto *r1 = new QHBoxLayout;
        r1->addWidget(hx0_);
        r1->addWidget(hy0_);
        auto *r2 = new QHBoxLayout;
        r2->addWidget(hx1_);
        r2->addWidget(hy1_);
        f->addRow(QStringLiteral("Desde X, Y:"), r1);
        f->addRow(QStringLiteral("Hasta X, Y:"), r2);
        hnx_ = ispin(2, 40, std::clamp(static_cast<int>(std::round(W / 15)) + 1, 2, 12));
        hny_ = ispin(2, 40, std::clamp(static_cast<int>(std::round(H / 15)) + 1, 2, 12));
        hnx_->setObjectName(QStringLiteral("mapaNx"));
        hny_->setObjectName(QStringLiteral("mapaNy"));
        auto *r3 = new QHBoxLayout;
        r3->addWidget(hnx_);
        r3->addWidget(new QLabel(QStringLiteral("×")));
        r3->addWidget(hny_);
        f->addRow(QStringLiteral("Puntos:"), r3);
        // Punto de referencia: las correcciones son relativas a él (allí se fija el cero Z)
        refX_ = spin(-500, 500, W / 2, 2);
        refY_ = spin(-500, 500, H / 2, 2);
        refX_->setObjectName(QStringLiteral("referenciaX"));
        refY_->setObjectName(QStringLiteral("referenciaY"));
        auto *rr = new QHBoxLayout;
        rr->addWidget(refX_);
        rr->addWidget(refY_);
        f->addRow(QStringLiteral("Referencia X, Y:"), rr);
        auto *rrb = new QHBoxLayout;
        auto *bRefHere = new QPushButton(icons::icon(QStringLiteral("target")), QStringLiteral("Referencia aquí"));
        bRefHere->setObjectName(QStringLiteral("referenciaAqui"));
        bRefHere->setToolTip(QStringLiteral("Asignar el punto de referencia aquí: la posición actual de la herramienta (X, Y)"));
        auto *bRefCenter = new QPushButton(icons::icon(QStringLiteral("center")), QStringLiteral("Referencia al centro"));
        bRefCenter->setObjectName(QStringLiteral("referenciaCentro"));
        bRefCenter->setToolTip(QStringLiteral("Punto de referencia central: el centro de la placa"));
        rrb->addWidget(bRefHere);
        rrb->addWidget(bRefCenter);
        f->addRow(QString(), rrb);
        connect(bRefHere, &QPushButton::clicked, this, &CalibrationPage::setReferenceHere);
        connect(bRefCenter, &QPushButton::clicked, this, &CalibrationPage::setReferenceCenter);
        for (auto *sp : {refX_, refY_})
            connect(sp, &QDoubleSpinBox::valueChanged, this, [this] {
                if (!updating_ && !settingRef_)
                    refCentered_ = false;   // escrito a mano
                emit overlayChanged();
            });
        hClear_ = spin(0.5, 10, 2.0, 2);
        hBelow_ = spin(0.2, 1.3, 1.0, 2);
        hRetract_ = spin(0.1, 5, 1.0, 2);
        hRetract_->setObjectName(QStringLiteral("subidaMapa"));
        hRetract_->setToolTip(QStringLiteral(
            "Cuánto sube la sonda tras el primer contacto antes de la medición precisa. Menos subida = "
            "sondeo más rápido; demasiado poca puede no repetir bien el contacto."));
        f->addRow(QStringLiteral("Altura entre puntos:"), hClear_);
        f->addRow(QStringLiteral("Buscar hasta:"), hBelow_);
        f->addRow(QStringLiteral("Subida antes de medir con precisión:"), hRetract_);
        hBelow_->setToolTip(QStringLiteral("Profundidad máxima de búsqueda por debajo del punto de referencia"));
        hView_ = new QComboBox;
        hView_->setObjectName(QStringLiteral("vistaMapa"));
        hView_->addItems({QStringLiteral("Colores"), QStringLiteral("Relieve (alturas exageradas)"), QStringLiteral("Solo los puntos")});
        hExag_ = spin(0, 5000, 0, 0, QString());
        hExag_->setObjectName(QStringLiteral("exageracionMapa"));
        hExag_->setPrefix(QStringLiteral("×"));
        hExag_->setSpecialValueText(QStringLiteral("automática"));
        hExag_->setSingleStep(50);
        f->addRow(QStringLiteral("Vista del mapa:"), hView_);
        f->addRow(QStringLiteral("Exageración:"), hExag_);
        v->addLayout(f);
        auto *bBoard = new QPushButton(QStringLiteral("Ajustar a la placa"));
        bBoard->setObjectName(QStringLiteral("ajustarMapaPlaca"));
        bBoard->setToolTip(QStringLiteral("La zona cubre la placa completa (1 mm dentro del borde), en su posición real si ya "
                                          "se alineó: así el mapa abarca todo el G-code"));
        connect(bBoard, &QPushButton::clicked, this, &CalibrationPage::fitHeightMapToBoard);
        v->addWidget(bBoard);
        for (auto *sp : {hx0_, hy0_, hx1_, hy1_})
            connect(sp, &QDoubleSpinBox::valueChanged, this, [this] { updatePlan(); });
        for (auto *sp : {hnx_, hny_})
            connect(sp, &QSpinBox::valueChanged, this, [this] { updatePlan(); });
        connect(hView_, &QComboBox::currentIndexChanged, this, [this] { emit overlayChanged(); });
        connect(hExag_, &QDoubleSpinBox::valueChanged, this, [this] { emit overlayChanged(); });
        auto *bArea = new QPushButton(QStringLiteral("Zona de las trayectorias"));
        bArea->setToolTip(QStringLiteral("La zona del mapa cubre las trayectorias de esta cara (2 mm de margen)"));
        connect(bArea, &QPushButton::clicked, this, [this] {
            const auto T = board::machiningTransform(model_->board(), side());
            geo::BBox b;
            for (const auto &op : model_->operations()) {
                if (op.spec.isPause() || op.spec.side != side() || !op.result)
                    continue;
                for (const auto &tp : op.result->toolpaths) {
                    for (const auto &c : tp.chains)
                        for (const auto &q : c.pts)
                            b.extend(T.apply(geo::Point(q.x, q.y)));
                    for (const auto &d : tp.drills)
                        b.extend(T.apply(d.pos));
                }
            }
            if (!b.valid) {
                popup::info(this, QStringLiteral("Mapa de alturas"), QStringLiteral("Genere antes las operaciones de esta cara."));
                return;
            }
            hx0_->setValue(std::max(0.5, b.minX - 2));
            hy0_->setValue(std::max(0.5, b.minY - 2));
            hx1_->setValue(std::min(model_->board().stockWidth - 0.5, b.maxX + 2));
            hy1_->setValue(std::min(model_->board().stockHeight - 0.5, b.maxY + 2));
        });
        v->addWidget(bArea);
        auto *bMeasure = new QPushButton(QStringLiteral("Medir el mapa de alturas"));
        bMeasure->setObjectName(QStringLiteral("medirMapa"));
        connect(bMeasure, &QPushButton::clicked, this, &CalibrationPage::measureHeightMap);
        auto *bRef = new QPushButton(QStringLiteral("Ir al punto de referencia"));
        connect(bRef, &QPushButton::clicked, this, &CalibrationPage::goToReference);
        auto *bClear = new QPushButton(QStringLiteral("Borrar el mapa"));
        connect(bClear, &QPushButton::clicked, this, &CalibrationPage::clearHeightMap);
        bRef->setText(QStringLiteral("Ir a la referencia"));
        v->addWidget(bMeasure);
        auto *rb = new QHBoxLayout;
        rb->addWidget(bRef);
        rb->addWidget(bClear);
        v->addLayout(rb);
        hInfo_ = note(QString());
        hInfo_->setObjectName(QStringLiteral("infoMapa"));
        v->addWidget(hInfo_);
        v->addStretch();
        tabs->addTab(w, QStringLiteral("Mapa de alturas"));
    }
    // Fiduciales
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->addWidget(note(QStringLiteral(
            "3 o 4 agujeros pasantes de referencia. <b>Finos</b>: ponga la herramienta encima a ojo y asigne la "
            "posición (rápido, impreciso). <b>Anchos</b> (&gt; 2 mm): la bola de la sonda 3D toca la pared en 3 "
            "puntos y se calcula el centro. Taládrelos con la operación «Agujeros fiduciales» antes de mover la placa.")));
        // Las posiciones, el tipo y el diámetro se definen en Operaciones (operación
        // «Agujeros fiduciales»); aquí solo se miden
        fDefInfo_ = note(QString());
        fDefInfo_->setObjectName(QStringLiteral("definicionFiduciales"));
        v->addWidget(fDefInfo_);
        auto *bEdit = new QPushButton(icons::icon(QStringLiteral("edit")), QStringLiteral("Definir posiciones en Operaciones"));
        bEdit->setObjectName(QStringLiteral("editarFiduciales"));
        bEdit->setToolTip(QStringLiteral("Abre la operación «Agujeros fiduciales» (la crea si no existe)"));
        connect(bEdit, &QPushButton::clicked, this, &CalibrationPage::editFiducialsRequested);
        v->addWidget(bEdit);
        v->addWidget(note(QStringLiteral("<b>Medición en la cara elegida</b> (coordenadas de trabajo):")));
        fMeas_ = new QTableWidget(0, 4);
        fMeas_->setObjectName(QStringLiteral("medicionFiduciales"));
        fMeas_->setHorizontalHeaderLabels({QStringLiteral("Nominal"), QStringLiteral("Medido"), QStringLiteral("Error"),
                                           QStringLiteral("Método")});
        fMeas_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        fMeas_->setSelectionBehavior(QAbstractItemView::SelectRows);
        fMeas_->setSelectionMode(QAbstractItemView::SingleSelection);
        fMeas_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        fMeas_->setMaximumHeight(150);
        v->addWidget(fMeas_);
        auto *rm = new QGridLayout;
        auto sel = [this] { return fMeas_->currentRow(); };
        auto *bGo = new QPushButton(QStringLiteral("Ir al fiducial"));
        connect(bGo, &QPushButton::clicked, this, [this, sel] { goToFiducial(sel()); });
        auto *bAssign = new QPushButton(QStringLiteral("Asignar nueva coordenada (posición actual)"));
        bAssign->setObjectName(QStringLiteral("asignarFiducial"));
        connect(bAssign, &QPushButton::clicked, this, [this, sel] { assignFiducial(sel()); });
        auto *bProbe = new QPushButton(QStringLiteral("Medir con la sonda 3D"));
        bProbe->setObjectName(QStringLiteral("medirFiducial"));
        connect(bProbe, &QPushButton::clicked, this, [this, sel] { probeFiducial(sel()); });
        auto *bDel = new QPushButton(QStringLiteral("Borrar medición"));
        connect(bDel, &QPushButton::clicked, this, [this, sel] { clearFiducial(sel()); });
        rm->addWidget(bGo, 0, 0);
        rm->addWidget(bProbe, 0, 1);
        rm->addWidget(bAssign, 1, 0, 1, 2);
        rm->addWidget(bDel, 2, 0);
        v->addLayout(rm);
        fInfo_ = note(QString());
        fInfo_->setObjectName(QStringLiteral("infoFiduciales"));
        v->addWidget(fInfo_);
        v->addStretch();
        auto *scroll = new QScrollArea;
        scroll->setWidget(w);
        scroll->setWidgetResizable(true);
        tabs->addTab(scroll, QStringLiteral("Fiduciales"));
        connect(fMeas_, &QTableWidget::currentCellChanged, this, [this](int row) {
            selectedFiducial_ = row;
            const auto nominal = nominalFiducials();
            hasPrediction_ = row >= 0 && row < static_cast<int>(nominal.size());
            if (hasPrediction_)
                prediction_ = calib::predictFiducial(nominal, cache_.fiducials, static_cast<size_t>(row));
            emit overlayChanged();
        });
    }
    // Bordes
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->addWidget(note(QStringLiteral(
            "Sin fiduciales: la sonda 3D busca el <b>borde superior</b> y el <b>derecho</b> de la placa (sondea en Z "
            "avanzando hasta que ya no hay placa, baja junto al canto y lo toca en horizontal) en varios puntos, por el "
            "centro de cada borde y lejos de las esquinas (sujeciones). Con las dos rectas calcula el giro, la esquina y el "
            "centro. Supone una placa rectangular de las medidas indicadas.")));
        auto *f = new QFormLayout;
        eX_ = spin(-500, 500, 0, 2);
        eY_ = spin(-500, 500, 0, 2);
        auto *r1 = new QHBoxLayout;
        r1->addWidget(eX_);
        r1->addWidget(eY_);
        f->addRow(QStringLiteral("Esquina inf. izq. (aprox.):"), r1);
        eW_ = spin(20, 1000, W, 2);
        eH_ = spin(20, 1000, H, 2);
        eW_->setObjectName(QStringLiteral("anchoBordes"));
        eH_->setObjectName(QStringLiteral("altoBordes"));
        f->addRow(QStringLiteral("Ancho de la placa:"), eW_);
        f->addRow(QStringLiteral("Alto de la placa:"), eH_);
        ePts_ = ispin(2, 6, 3);
        f->addRow(QStringLiteral("Puntos por borde:"), ePts_);
        eStep_ = spin(0.2, 5, 1.0, 2);
        f->addRow(QStringLiteral("Avance de la búsqueda:"), eStep_);
        eCorner_ = spin(0, 100, 15.0, 1);
        eCorner_->setObjectName(QStringLiteral("distanciaEsquinas"));
        eCorner_->setToolTip(QStringLiteral("No se sondea a menos de esta distancia de las esquinas (tornillos y sujeciones)"));
        f->addRow(QStringLiteral("Lejos de las esquinas:"), eCorner_);
        eInset_ = spin(1, 30, 3.0, 1);
        eInset_->setObjectName(QStringLiteral("entradaBordes"));
        eInset_->setToolTip(QStringLiteral("Punto de partida de la búsqueda: cuánto dentro de la placa se empieza a bajar."));
        eSearch_ = spin(1, 50, 12.0, 1);
        eSearch_->setToolTip(QStringLiteral("Hasta cuánto fuera del borde previsto se busca el canto."));
        eClear_ = spin(0.5, 10, 2.0, 1);
        eClear_->setToolTip(QStringLiteral("Altura de desplazamiento sobre la superficie entre puntos."));
        eRetreat_ = spin(0.1, 10, 1.0, 2);
        eRetreat_->setObjectName(QStringLiteral("retiradaCanto"));
        eRetreat_->setToolTip(QStringLiteral(
            "Tras tocar el canto en Z, la sonda se aleja esta distancia antes de medir de lado. "
            "Debe ser mayor que la desviación del borde real."));
        eRetract_ = spin(0.1, 5, 1.0, 2);
        eRetract_->setObjectName(QStringLiteral("subidaBordes"));
        eRetract_->setToolTip(QStringLiteral(
            "Cuánto sube la sonda tras el primer contacto antes de la medición precisa."));
        f->addRow(QStringLiteral("Entrar dentro del borde:"), eInset_);
        f->addRow(QStringLiteral("Buscar hasta fuera del borde:"), eSearch_);
        f->addRow(QStringLiteral("Altura de desplazamiento:"), eClear_);
        f->addRow(QStringLiteral("Retirada del canto al tocarlo:"), eRetreat_);
        f->addRow(QStringLiteral("Subida antes de medir con precisión:"), eRetract_);
        v->addLayout(f);
        auto *bEdges = new QPushButton(QStringLiteral("Medir los bordes"));
        bEdges->setObjectName(QStringLiteral("medirBordes"));
        connect(bEdges, &QPushButton::clicked, this, &CalibrationPage::measureEdges);
        v->addWidget(bEdges);
        eInfo_ = note(QString());
        eInfo_->setObjectName(QStringLiteral("infoBordes"));
        v->addWidget(eInfo_);
        v->addStretch();
        tabs->addTab(w, QStringLiteral("Bordes"));
    }
    right->addWidget(tabs, 1);
    result_ = note(QString());
    result_->setObjectName(QStringLiteral("resultadoCalibracion"));
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    right->addWidget(result_);

    // --- Conexiones ----------------------------------------------------------
    connect(side_, &QComboBox::currentIndexChanged, this, [this] {
        resetSimulatedBoard();
        refresh();
    });
    connect(probe_, &QComboBox::currentIndexChanged, this, [this] {
        updatePlan();
        updateSteps();
    });
    connect(steps_, &StepIndicator::stepClicked, this, [this](int i) {
        switch (i) {
        case 0: probe_->setFocus(); break;
        case 1:
            result_->setText(QStringLiteral("Cero Z: coloque la herramienta sobre el cobre y pulse «Z con sonda» en "
                                            "Mover, o mida el mapa de alturas con la sonda de continuidad (fija el cero en "
                                            "el punto de referencia)."));
            break;
        case 2: methods_->setCurrentIndex(0); break;
        case 3: methods_->setCurrentIndex(cache_.edges.measured && !cache_.fiducialFit.ok ? 2 : 1); break;
        default: emit reviewRequested(); break;
        }
    });
    connect(model_, &ProjectModel::layersReset, this, [this] { updatePlan(); });
    connect(model_, &ProjectModel::placementChanged, this, [this] { updatePlan(); });
    connect(model_, &ProjectModel::calibrationChanged, this, [this] {
        if (!updating_)
            refresh();
    });
    connect(model_, &ProjectModel::boardChanged, this, [this] {
        const auto &b = model_->board();
        if (refCentered_)
            setReferenceCenter();
        eW_->setValue(b.stockWidth);
        eH_->setValue(b.stockHeight);
        hx0_->setValue(6);
        hy0_->setValue(6);
        hx1_->setValue(std::max(7.0, b.stockWidth - 6));
        hy1_->setValue(std::max(7.0, b.stockHeight - 6));
        hnx_->setValue(std::clamp(static_cast<int>(std::round(b.stockWidth / 15)) + 1, 2, 12));
        hny_->setValue(std::clamp(static_cast<int>(std::round(b.stockHeight / 15)) + 1, 2, 12));
        resetSimulatedBoard();
        refresh();
    });

    syncProbes();
    refreshMachineInfo();
    resetSimulatedBoard();
    refresh();
}

// ---------------------------------------------------------------------------
void CalibrationPage::paintOverlay(QPainter &p, const std::function<bool(double, double, double, QPointF &)> &map3, double s,
                                   bool threeD) const
{
    auto pt = [&](double x, double y, QPointF &q) { return map3(x, y, 0.0, q); };
    auto poly = [&](const std::vector<geo::Point> &v, QPolygonF &out) {
        out.clear();
        for (const auto &a : v) {
            QPointF q;
            if (!pt(a.x, a.y, q))
                return false;
            out << q;
        }
        return true;
    };
    // Círculo de radio real (mm) sobre la superficie de la placa: en 3D se proyecta (elipse
    // en perspectiva, apoyada en la placa) en vez de dibujarse plano frente a la cámara
    auto circle = [&](double cx, double cy, double rMm, double minPx) {
        if (!threeD) {
            QPointF a;
            if (pt(cx, cy, a))
                p.drawEllipse(a, std::max(minPx, rMm * s), std::max(minPx, rMm * s));
            return;
        }
        QPolygonF c;
        constexpr int n = 40;
        for (int k = 0; k < n; ++k) {
            const double t = 2 * 3.14159265358979 * k / n;
            QPointF q;
            if (!pt(cx + rMm * std::cos(t), cy + rMm * std::sin(t), q))
                return;
            c << q;
        }
        p.drawPolygon(c);
    };
    const double W = model_->board().stockWidth, H = model_->board().stockHeight;
    const std::vector<geo::Point> nominalRect = {geo::Point(0.0, 0.0), geo::Point(W, 0.0), geo::Point(W, H), geo::Point(0.0, H)};
    QPolygonF q;
    // Placa real (solo en la simulación): contorno y agujeros
    if (sim_) {
        const auto &c = sim_->cnc();
        const auto &w = c.world();
        auto toWork = [&](double u, double v) {
            double x, y;
            c.boardToMachine(u, v, x, y);
            return geo::Point(x - c.wcoX(), y - c.wcoY());
        };
        if (poly({toWork(0, 0), toWork(w.width, 0), toWork(w.width, w.height), toWork(0, w.height)}, q)) {
            p.setPen(QPen(QColor(255, 170, 60), 1.4));
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(q);
        }
        p.setBrush(QColor(20, 20, 24, 200));
        p.setPen(QPen(QColor(255, 170, 60), 1));
        for (const auto &h : w.holes) {
            const geo::Point c0 = toWork(h.u, h.v);
            circle(c0.x, c0.y, h.diameter / 2, 1.5);
        }
    }
    // Placa estimada con el ajuste vigente
    const auto &cal = model_->calibration();
    const calib::Rigid2D *fit = currentFit();
    if (fit) {
        std::vector<geo::Point> r;
        for (const auto &v : nominalRect)
            r.push_back(fit->apply(v));
        if (poly(r, q)) {
            p.setPen(QPen(QColor(90, 230, 120), 1.6));
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(q);
        }
    }
    // Mapa de alturas
    const auto &h = cache_.heightMap;
    const QColor red(225, 25, 25);
    if (h.measured()) {
        const HeightView mode = heightMapView();
        const double lo = h.minZ(), hi = h.maxZ(), ref = h.interpolate(h.refX, h.refY);
        const double range = std::max(1e-4, hi - lo);
        // Relieve: el desnivel se exagera hasta verse (unos 3 mm, o lo indicado)
        const double k = reliefExaggeration() > 0 ? reliefExaggeration() : std::clamp(3.0 / range, 20.0, 3000.0);
        const double base = 0.3;   // un poco por encima del cobre
        auto rp = [&](double x, double y, double z, QPointF &q) {
            const double e = base + (z - lo) * k;
            if (!map3(x, y, threeD ? e : 0.0, q))
                return false;
            if (!threeD)
                q.ry() -= (e - base) * s * 0.6;   // planta: perspectiva oblicua
            return true;
        };
        const int sub = mode == HeightView::Relief ? 6 : 4;   // subdivisiones de cada celda medida
        const int mx = (h.nx - 1) * sub, my = (h.ny - 1) * sub;
        if (mode == HeightView::Colors) {
            auto color = [&](double z) {
                QColor c = QColor::fromHsvF((1 - (z - lo) / range) * 0.66, 0.8, 0.95);
                c.setAlpha(95);
                return c;
            };
            p.setPen(Qt::NoPen);
            for (int j = 0; j < my; ++j)
                for (int i = 0; i < mx; ++i) {
                    const double x0 = h.x0 + h.dx * i / sub, x1 = h.x0 + h.dx * (i + 1) / sub;
                    const double y0 = h.y0 + h.dy * j / sub, y1 = h.y0 + h.dy * (j + 1) / sub;
                    if (!poly({geo::Point(x0, y0), geo::Point(x1, y0), geo::Point(x1, y1), geo::Point(x0, y1)}, q))
                        continue;
                    p.setBrush(color(h.interpolate((x0 + x1) / 2, (y0 + y1) / 2)));
                    p.drawPolygon(q);
                }
            p.setPen(QPen(QColor(255, 255, 255, 50), 0.7));
            p.setBrush(Qt::NoBrush);
            for (int i = 0; i <= mx; ++i) {
                QPointF a, b;
                const double x = h.x0 + h.dx * i / sub;
                if (pt(x, h.y0, a) && pt(x, h.y1(), b))
                    p.drawLine(a, b);
            }
            for (int j = 0; j <= my; ++j) {
                QPointF a, b;
                const double y = h.y0 + h.dy * j / sub;
                if (pt(h.x0, y, a) && pt(h.x1(), y, b))
                    p.drawLine(a, b);
            }
        } else if (mode == HeightView::Relief) {
            // Malla de alambre de la superficie interpolada: crestas y valles
            auto line = [&](double xa, double ya, double xb, double yb) {
                QPointF a, b;
                if (rp(xa, ya, h.interpolate(xa, ya), a) && rp(xb, yb, h.interpolate(xb, yb), b)) {
                    // Más claro en las crestas, más oscuro en los valles
                    const double t = (h.interpolate((xa + xb) / 2, (ya + yb) / 2) - lo) / range;
                    p.setPen(QPen(QColor::fromRgbF(0.45 + 0.5 * t, 0.65 + 0.3 * t, 0.85 + 0.15 * t, 0.85), 0.9));
                    p.drawLine(a, b);
                }
            };
            for (int j = 0; j <= my; ++j)
                for (int i = 0; i < mx; ++i) {
                    const double y = h.y0 + h.dy * j / sub;
                    line(h.x0 + h.dx * i / sub, y, h.x0 + h.dx * (i + 1) / sub, y);
                }
            for (int i = 0; i <= mx; ++i)
                for (int j = 0; j < my; ++j) {
                    const double x = h.x0 + h.dx * i / sub;
                    line(x, h.y0 + h.dy * j / sub, x, h.y0 + h.dy * (j + 1) / sub);
                }
            // Varillas hasta la superficie en los puntos medidos (3D)
            if (threeD) {
                p.setPen(QPen(QColor(255, 255, 255, 70), 0.8));
                for (int j = 0; j < h.ny; ++j)
                    for (int i = 0; i < h.nx; ++i) {
                        QPointF a, b;
                        const double x = h.x0 + i * h.dx, y = h.y0 + j * h.dy;
                        if (pt(x, y, a) && rp(x, y, h.at(i, j), b))
                            p.drawLine(a, b);
                    }
            }
        }
        // Puntos medidos: finos y de un solo color
        for (int j = 0; j < h.ny; ++j)
            for (int i = 0; i < h.nx; ++i) {
                QPointF a;
                const double x = h.x0 + i * h.dx, y = h.y0 + j * h.dy;
                if (!(mode == HeightView::Relief ? rp(x, y, h.at(i, j), a) : pt(x, y, a)))
                    continue;
                const bool ok = h.valid.empty() || h.valid[static_cast<size_t>(j) * h.nx + i];
                p.setPen(ok ? Qt::NoPen : QPen(red, 1.2));
                p.setBrush(ok ? QBrush(red) : QBrush(Qt::NoBrush));
                p.drawEllipse(a, 2.2, 2.2);
                if (s > 8) {
                    p.setPen(QColor(220, 220, 220));
                    p.drawText(a + QPointF(5, -4), num(h.at(i, j) - ref, 3));
                }
            }
        QPointF a;
        if (mode == HeightView::Relief ? rp(h.refX, h.refY, ref, a) : pt(h.refX, h.refY, a)) {
            p.setPen(QPen(red, 1.2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(a, 5.5, 5.5);
        }
    }
    // Rejilla prevista (antes de medir) y puntos que caen sobre un taladro
    if (!h.measured() || std::fabs(plan_.x0 - h.x0) > 1e-6 || plan_.nx != h.nx || plan_.ny != h.ny
        || std::fabs(plan_.x1 - h.x1()) > 1e-6 || std::fabs(plan_.y1 - h.y1()) > 1e-6) {
        p.setPen(QPen(QColor(200, 200, 200, 150), 1));
        p.setBrush(Qt::NoBrush);
        for (int j = 0; j < plan_.ny; ++j)
            for (int i = 0; i < plan_.nx; ++i) {
                QPointF a;
                if (pt(plan_.px(i), plan_.py(j), a))
                    p.drawEllipse(a, 1.8, 1.8);
            }
    }
    // Punto de referencia previsto (cruz roja en un círculo)
    if (!h.measured() || std::fabs(h.refX - refX_->value()) > 1e-6 || std::fabs(h.refY - refY_->value()) > 1e-6) {
        QPointF a;
        if (pt(refX_->value(), refY_->value(), a)) {
            p.setPen(QPen(red, 1.4));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(a, 6, 6);
            p.drawLine(a + QPointF(-9, 0), a + QPointF(9, 0));
            p.drawLine(a + QPointF(0, -9), a + QPointF(0, 9));
            p.setPen(QColor(255, 140, 140));
            p.drawText(a + QPointF(9, -8), QStringLiteral("ref."));
        }
    }
    p.setPen(QPen(QColor(255, 150, 0), 1.6));
    for (int c : planConflicts_) {
        QPointF a;
        if (pt(plan_.px(c % plan_.nx), plan_.py(c / plan_.nx), a)) {
            p.drawLine(a + QPointF(-5, -5), a + QPointF(5, 5));
            p.drawLine(a + QPointF(-5, 5), a + QPointF(5, -5));
        }
    }
    // Fiduciales: nominal (discontinuo), medido (cruz verde), predicción (cian)
    const auto nominal = nominalFiducials();
    const double fd = cal.fiducials.diameter;
    for (size_t i = 0; i < nominal.size(); ++i) {
        QPointF a;
        if (!pt(nominal[i].x, nominal[i].y, a))
            continue;
        const double r = std::max(3.0, fd / 2 * s);
        p.setPen(QPen(static_cast<int>(i) == selectedFiducial_ ? QColor(255, 235, 90) : QColor(230, 200, 90), 1.2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        circle(nominal[i].x, nominal[i].y, fd / 2, 3.0);
        p.setPen(QColor(255, 235, 140));
        p.drawText(a + QPointF(r + 3, -r - 2), QString::number(i + 1));
        if (i < cache_.fiducials.size() && cache_.fiducials[i].measured) {
            QPointF m;
            if (pt(cache_.fiducials[i].x, cache_.fiducials[i].y, m)) {
                p.setPen(QPen(QColor(90, 230, 120), 2));
                p.drawLine(m + QPointF(-6, 0), m + QPointF(6, 0));
                p.drawLine(m + QPointF(0, -6), m + QPointF(0, 6));
            }
        }
    }
    if (hasPrediction_) {
        QPointF a;
        if (pt(prediction_.x, prediction_.y, a)) {
            p.setPen(QPen(QColor(80, 220, 255), 1.2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(a, 5, 5);
        }
    }
    // Bordes medidos
    if (cache_.edges.measured) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 90, 220));
        for (const auto *v : {&cache_.edges.top, &cache_.edges.right})
            for (const auto &e : *v) {
                QPointF a;
                if (pt(e.x, e.y, a))
                    p.drawEllipse(a, 3.5, 3.5);
            }
    }
}

// ---------------------------------------------------------------------------
const calib::Rigid2D *CalibrationPage::currentFit() const
{
    const auto &cal = model_->calibration();
    // La elegida en Correcciones (la de esta cara o, si se comparte, la de la otra)
    if (cal.settings.align != calib::AlignMethod::None)
        if (const auto *t = calib::alignmentFor(cal, side()))
            return t;
    if (cache_.fiducialFit.ok)
        return &cache_.fiducialFit.t;
    if (cache_.edges.measured)
        return &cache_.edges.t;
    if (cal.settings.shareAlignment) {
        const auto &o = cal.side(side() == MachiningSide::Top ? MachiningSide::Bottom : MachiningSide::Top);
        if (o.fiducialFit.ok)
            return &o.fiducialFit.t;
        if (o.edges.measured)
            return &o.edges.t;
    }
    return nullptr;
}

void CalibrationPage::setHeightMapView(HeightView v)
{
    hView_->setCurrentIndex(static_cast<int>(v));
}

CalibrationPage::HeightView CalibrationPage::heightMapView() const
{
    return static_cast<HeightView>(std::clamp(hView_->currentIndex(), 0, 2));
}

void CalibrationPage::setReliefExaggeration(double k)
{
    hExag_->setValue(k);
}

double CalibrationPage::reliefExaggeration() const
{
    return hExag_->value();
}

calib::GridSpec CalibrationPage::heightMapGrid() const
{
    calib::GridSpec g;
    g.x0 = std::min(hx0_->value(), hx1_->value());
    g.x1 = std::max(hx0_->value(), hx1_->value());
    g.y0 = std::min(hy0_->value(), hy1_->value());
    g.y1 = std::max(hy0_->value(), hy1_->value());
    g.nx = hnx_->value();
    g.ny = hny_->value();
    return g;
}

void CalibrationPage::setHeightMapGrid(const calib::GridSpec &g)
{
    const bool u = updating_;
    updating_ = true;
    hx0_->setValue(g.x0);
    hy0_->setValue(g.y0);
    hx1_->setValue(g.x1);
    hy1_->setValue(g.y1);
    hnx_->setValue(g.nx);
    hny_->setValue(g.ny);
    updating_ = u;
    updatePlan();
}

double CalibrationPage::probeClearance() const
{
    // Continuidad: la punta (y un margen); 3D: la bola entera no debe rozar el agujero
    const auto *p = probe();
    if (p && p->type == machine::ProbeType::Mechanical3D)
        return p->tipDiameter / 2 + 0.2;
    return 0.3;
}

std::vector<calib::HoleMark> CalibrationPage::holesForSide() const
{
    std::vector<calib::HoleMark> out;
    const auto T = board::machiningTransform(model_->board(), side());
    const calib::Rigid2D *fit = currentFit();
    auto add = [&](const geo::Point &placed, double d) {
        geo::Point w = T.apply(placed);
        if (fit)
            w = fit->apply(w);   // posición real si la placa ya está alineada
        out.push_back({w.x, w.y, d / 2});
    };
    for (const auto &h : placedHoles(*model_))
        add(h.pos, h.diameter);
    const auto &f = model_->calibration().fiducials;
    for (const auto &p : f.positions)
        add(p, f.diameter);
    return out;
}

std::vector<int> CalibrationPage::heightMapHoleConflicts() const
{
    return calib::gridHoleConflicts(heightMapGrid(), holesForSide(), probeClearance());
}

void CalibrationPage::updatePlan()
{
    if (updating_)
        return;
    plan_ = heightMapGrid();
    planConflicts_ = calib::gridHoleConflicts(plan_, holesForSide(), probeClearance());
    emit overlayChanged();
}

geo::BBox CalibrationPage::boardArea() const
{
    const auto &b = model_->board();
    const calib::Rigid2D *fit = currentFit();
    geo::BBox bb;
    for (const auto &c : {geo::Point(0.0, 0.0), geo::Point(b.stockWidth, 0.0), geo::Point(b.stockWidth, b.stockHeight),
                          geo::Point(0.0, b.stockHeight)})
        bb.extend(fit ? fit->apply(c) : c);
    // 1 mm dentro del borde: la sonda no debe resbalar por el canto. Con la placa
    // girada, la caja que la contiene se recorta lo que sobresale.
    const double rot = fit ? std::fabs(std::sin(fit->angleRad)) * std::max(b.stockWidth, b.stockHeight) : 0.0;
    const double inset = 1.0 + rot;
    geo::BBox r;
    r.extend(geo::Point(bb.minX + inset, bb.minY + inset));
    r.extend(geo::Point(bb.maxX - inset, bb.maxY - inset));
    return r;
}

void CalibrationPage::fitHeightMapToBoard()
{
    const calib::Rigid2D *fit = currentFit();
    const geo::BBox area = boardArea();
    const calib::GridSpec old = heightMapGrid();
    const double sx = old.nx > 1 ? (old.x1 - old.x0) / (old.nx - 1) : 15, sy = old.ny > 1 ? (old.y1 - old.y0) / (old.ny - 1) : 15;
    calib::GridSpec g;
    g.x0 = area.minX, g.x1 = area.maxX;
    g.y0 = area.minY, g.y1 = area.maxY;
    g.nx = std::clamp(static_cast<int>(std::round((g.x1 - g.x0) / std::max(2.0, sx))) + 1, 2, 40);
    g.ny = std::clamp(static_cast<int>(std::round((g.y1 - g.y0) / std::max(2.0, sy))) + 1, 2, 40);
    setHeightMapGrid(g);
    result_->setText(QStringLiteral("Zona del mapa ajustada a la placa%1: X %2 a %3, Y %4 a %5 mm (%6 × %7 puntos).%8")
                         .arg(fit ? QStringLiteral(" (posición real)") : QString())
                         .arg(num(g.x0, 2), num(g.x1, 2), num(g.y0, 2), num(g.y1, 2))
                         .arg(g.nx)
                         .arg(g.ny)
                         .arg(planConflicts_.empty() ? QString()
                                                     : QStringLiteral(" <span style='color:#d35400'>%1 punto(s) sobre un "
                                                                      "taladro.</span>")
                                                           .arg(planConflicts_.size())));
}

// ---------------------------------------------------------------------------
MachiningSide CalibrationPage::side() const
{
    return side_->currentIndex() == 0 ? MachiningSide::Top : MachiningSide::Bottom;
}

void CalibrationPage::setSide(MachiningSide s)
{
    side_->setCurrentIndex(s == MachiningSide::Top ? 0 : 1);
}

void CalibrationPage::selectProbe(int index)
{
    machine_ = machineFn_();
    syncProbes();
    probe_->setCurrentIndex(index);
}

void CalibrationPage::syncProbes()
{
    QStringList names;
    for (const auto &p : machine_.probes)
        names << QString::fromStdString(p.name) + (p.enabled ? QString() : QStringLiteral(" (no disponible)"));
    QStringList have;
    for (int i = 0; i < probe_->count(); ++i)
        have << probe_->itemText(i);
    if (names == have)
        return;
    // El perfil cambió (o se cargó después de crear esta pestaña): se rehace la lista,
    // conservando la sonda elegida si sigue existiendo
    const QString current = probe_->currentText();
    const QSignalBlocker block(probe_);
    probe_->clear();
    probe_->addItems(names);
    int idx = names.indexOf(current);
    if (idx < 0)
        idx = std::clamp(machine_.activeProbe, -1, static_cast<int>(names.size()) - 1);
    probe_->setCurrentIndex(idx);
}

void CalibrationPage::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    machine_ = machineFn_();
    syncProbes();
    refreshMachineInfo();
}

const machine::ProbeConfig *CalibrationPage::probe() const
{
    const int i = probe_->currentIndex();
    return i >= 0 && i < static_cast<int>(machine_.probes.size()) ? &machine_.probes[static_cast<size_t>(i)] : nullptr;
}

calib::SideCalibration CalibrationPage::sideData() const
{
    calib::SideCalibration sc = model_->calibration().side(side());
    sc.fiducials.resize(model_->calibration().fiducials.positions.size());
    return sc;
}

void CalibrationPage::commit(const calib::SideCalibration &sc)
{
    updating_ = true;
    model_->setSideCalibration(side(), sc);
    updating_ = false;
    refresh();
}

std::vector<geo::Point> CalibrationPage::nominalFiducials() const
{
    return calib::nominalFiducials(model_->calibration().fiducials, model_->board(), side());
}

calib::RoutineContext CalibrationPage::context()
{
    calib::RoutineContext c;
    c.probe = probe() ? *probe() : machine::defaultContinuityProbe();
    c.boardThickness = model_->board().thickness;
    c.startZ = std::max(5.0, machine_.safeZ);
    return c;
}

bool CalibrationPage::send(const std::string &line)
{
    LinkGrblIO io(link_);
    const calib::GrblReply r = io.send(line);
    emit logText(QStringLiteral("> %1\n< %2").arg(QString::fromStdString(line), QString::fromStdString(r.text)));
    if (!r.ok)
        result_->setText(QStringLiteral("<span style='color:#c0392b'>%1</span>").arg(QString::fromStdString(r.text).toHtmlEscaped()));
    return r.ok;
}

// ---------------------------------------------------------------------------
void CalibrationPage::jog(double dx, double dy, double dz)
{
    // «Avance manual» de Dispositivo (Z, como mucho a su máximo)
    const bool onlyZ = std::fabs(dz) > 1e-9 && std::fabs(dx) + std::fabs(dy) < 1e-9;
    const double f = std::min(manualFeed_, onlyZ ? machine_.maxFeedZ : machine_.maxFeedXY);
    send(machine::grbl::jog(dx, dy, dz, f));
}

void CalibrationPage::goTo(double x, double y)
{
    const QVector3D p = link_->workPosition();
    const double safe = std::max(machine_.safeZ, 3.0) + (probe() && probe()->type == machine::ProbeType::Mechanical3D
                                                             ? std::max(0.0, probe()->zOffset)
                                                             : 0.0);
    if (p.z() < safe && !send("G90 G0 Z" + gcode::formatNumber(safe, 3)))
        return;
    send("G90 G0 X" + gcode::formatNumber(x, 4) + " Y" + gcode::formatNumber(y, 4));
}

void CalibrationPage::setXYZeroHere()
{
    send(machine::grbl::setXYZero());
}

bool CalibrationPage::setAxesZeroHere(bool x, bool y, bool z)
{
    if (!x && !y && !z)
        return false;
    if (!send(machine::grbl::setAxesZero(x, y, z)))
        return false;
    QStringList axes;
    if (x)
        axes << QStringLiteral("X");
    if (y)
        axes << QStringLiteral("Y");
    if (z)
        axes << QStringLiteral("Z");
    QString txt = QStringLiteral("Cero de trabajo %1 fijado en la posición actual.").arg(axes.join(QStringLiteral(", ")));
    if (z) {
        zZero_ = true;   // fijado a mano: vale como cero Z, pero sin la precisión de la sonda
        txt += QStringLiteral(" Z se fijó a mano (sin sonda): compruebe que la punta toca justo el cobre.");
        updateSteps();
    }
    result_->setText(txt);
    return true;
}

bool CalibrationPage::zeroZWithContinuity()
{
    const machine::ProbeConfig *pc = nullptr;
    for (const auto &p : machine_.probes)
        if (p.type == machine::ProbeType::Continuity)
            pc = &p;
    const machine::ProbeConfig probe = pc ? *pc : machine::defaultContinuityProbe();
    if (!mountProbe(probe))
        return false;
    for (const auto &l : machine::grbl::probeZ(probe, std::max(2.0, machine_.safeZ)))
        if (!send(l))
            return false;
    zZero_ = true;
    updateSteps();
    result_->setText(QStringLiteral("Cero Z fijado en la superficie del cobre (X %1, Y %2).")
                         .arg(num(link_->workPosition().x()), num(link_->workPosition().y())));
    return true;
}

void CalibrationPage::mountSelectedProbe()
{
    if (const auto *p = probe()) {
        if (!mountProbe(*p))
            return;
        result_->setText(QStringLiteral("Sonda montada: %1.").arg(QString::fromStdString(p->name)));
    }
}

void CalibrationPage::mountTool()
{
    if (sim_)
        sim_->mountTool();
    else if (!popup::question(this, QStringLiteral("Montar la herramienta"),
                              QStringLiteral("Retire la sonda y monte la herramienta de corte. ¿Está montada?"), true))
        return;
    result_->setText(QStringLiteral("Herramienta de corte montada: vuelva a fijar el cero Z (en el punto de referencia del "
                                    "mapa, si lo hay)."));
}

bool CalibrationPage::confirmStart(const QString &what, bool needs3D)
{
    const auto *p = probe();
    if (!p) {
        popup::warning(this, what, QStringLiteral("Elija una sonda del perfil de máquina."));
        return false;
    }
    if (needs3D && p->type != machine::ProbeType::Mechanical3D) {
        popup::warning(this, what,
                       QStringLiteral("Esta medición necesita la sonda 3D: la de continuidad solo detecta el cobre, no "
                                      "el canto de FR-4 ni la pared de un agujero."));
        return false;
    }
    return popup::question(
        this, what,
        QStringLiteral("Antes de empezar:\n• La zona de trabajo está despejada y la placa bien sujeta.\n"
                       "• Está montada «%1»%2.\n• El cero Z aproximado está fijado (la máquina baja como mucho %3 mm "
                       "para buscar la superficie).\n• El paro de emergencia está a mi alcance.\n\n¿Empezar?")
            .arg(QString::fromStdString(p->name))
            .arg(p->type == machine::ProbeType::Continuity ? QStringLiteral(" y la pinza conectada al cobre") : QString())
            .arg(num(context().startZ + p->maxTravel, 1)),
        true);
}

namespace {
/// Ejecuta una rutina con una barra de progreso cancelable.
template <class R>
R runWithProgress(QWidget *parent, const QString &title, calib::RoutineContext ctx, const std::function<R(calib::RoutineContext &)> &f)
{
    QProgressDialog dlg(title, QStringLiteral("Cancelar"), 0, 100, parent);
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setMinimumDuration(400);
    ctx.progress = [&](double frac, const std::string &m) {
        dlg.setValue(static_cast<int>(frac * 100));
        dlg.setLabelText(title + QStringLiteral("\n") + QString::fromStdString(m));
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    };
    ctx.cancelled = [&] { return dlg.wasCanceled(); };
    R r = f(ctx);
    dlg.setValue(100);
    return r;
}
} // namespace

void CalibrationPage::report(const calib::RoutineResult &r, const QString &title, bool popupOnSuccess)
{
    QStringList lines;
    const int from = std::max(0, static_cast<int>(r.log.size()) - 400);
    for (size_t i = static_cast<size_t>(from); i < r.log.size(); ++i)
        lines << QString::fromStdString(r.log[i]);
    log_ = lines;
    emit logText(lines.join(QLatin1Char('\n')));
    QStringList rows;
    for (const auto &d : r.diagnostics) {
        const QString c = d.severity == Severity::Error ? "#c0392b" : d.severity == Severity::Warning ? "#b9770e" : "gray";
        rows << QStringLiteral("<span style='color:%1'>%2</span>").arg(c, QString::fromStdString(d.message).toHtmlEscaped());
    }
    result_->setText(QStringLiteral("<b>%1</b><br>%2").arg(title.toHtmlEscaped(), rows.join(QStringLiteral("<br>"))));
    if (!r.ok) {
        QString msg;
        for (const auto &d : r.diagnostics)
            if (d.severity == Severity::Error)
                msg = QString::fromStdString(d.message);
        popup::warning(this, title, msg.isEmpty() ? QStringLiteral("La medición no terminó.") : msg);
    } else if (popupOnSuccess && probe() && probe()->type == machine::ProbeType::Mechanical3D) {
        popup::info(this, title,
                    QStringLiteral("Medición terminada. Antes de cortar: retire la sonda 3D, monte la herramienta y vuelva a "
                                   "fijar el cero Z (en el punto de referencia del mapa de alturas, si lo usa)."));
    }
}

// ---------------------------------------------------------------------------
bool CalibrationPage::measureHeightMap()
{
    machine_ = machineFn_();
    if (!probe()) {
        popup::warning(this, QStringLiteral("Mapa de alturas"), QStringLiteral("Elija una sonda del perfil de máquina."));
        return false;
    }
    // ¿Algún punto cae sobre un taladro? (doble cara: agujeros ya metalizados)
    {
        const auto holes = holesForSide();
        const auto conflicts = calib::gridHoleConflicts(heightMapGrid(), holes, probeClearance());
        if (!conflicts.empty()) {
            const int c = popup::choice(
                this, QStringLiteral("Puntos sobre taladros"),
                QStringLiteral("%1 punto(s) del mapa coinciden con un taladro o fiducial (marcados con una cruz en la vista). Si el "
                               "agujero ya está hecho, la sonda no tocará el cobre o medirá mal.\n\n"
                               "• Reajustar: se busca la rejilla más parecida sin puntos sobre agujeros (un punto más en "
                               "un eje o la zona un poco más ancha o estrecha).\n"
                               "• Ignorar: si los taladros aún no están hechos, no afecta.")
                    .arg(conflicts.size()),
                {QStringLiteral("Reajustar los puntos"), QStringLiteral("Ignorar"), QStringLiteral("Cancelar")}, 0);
            if (c == 0) {
                // Sin salir de la placa (1 mm dentro del borde real) ni de la zona pedida si es mayor
                calib::GridSpec g = heightMapGrid();
                const geo::BBox area = boardArea();
                geo::BBox lim;
                lim.extend(geo::Point(std::min(g.x0, area.minX), std::min(g.y0, area.minY)));
                lim.extend(geo::Point(std::max(g.x1, area.maxX), std::max(g.y1, area.maxY)));
                if (!calib::adjustGridAvoidingHoles(g, holes, probeClearance(), lim)) {
                    popup::warning(this, QStringLiteral("Puntos sobre taladros"),
                                   QStringLiteral("No se encontró una rejilla parecida que evite todos los agujeros: cambie "
                                                  "la zona o el número de puntos a mano, o elija «Ignorar»."));
                    return false;
                }
                setHeightMapGrid(g);
                result_->setText(QStringLiteral("Rejilla reajustada para no tocar taladros: X %1 a %2, Y %3 a %4 mm, %5 × %6 "
                                                "puntos.")
                                     .arg(num(g.x0, 2), num(g.x1, 2), num(g.y0, 2), num(g.y1, 2))
                                     .arg(g.nx)
                                     .arg(g.ny));
            } else if (c != 1) {
                return false;
            }
        }
    }
    if (!confirmStart(QStringLiteral("Mapa de alturas"), false))
        return false;
    if (!mountProbe(*probe()))
        return false;
    calib::HeightMapParams p;
    const calib::GridSpec g = heightMapGrid();
    p.x0 = g.x0, p.x1 = g.x1, p.y0 = g.y0, p.y1 = g.y1;
    p.nx = g.nx, p.ny = g.ny;
    p.clearance = hClear_->value();
    p.searchBelow = hBelow_->value();
    p.retract = hRetract_->value();
    p.customReference = true;
    p.refX = refX_->value();
    p.refY = refY_->value();
    LinkGrblIO io(link_);
    auto ctx = context();
    ctx.io = &io;
    const auto run = runWithProgress<calib::HeightMapRun>(this, QStringLiteral("Midiendo el mapa de alturas"), ctx,
                                                          [&](calib::RoutineContext &c) { return calib::probeHeightMap(c, p); });
    if (run.ok) {
        auto sc = sideData();
        sc.heightMap = run.grid;
        sc.heightMapDate = now().toStdString();
        sc.heightMapProbe = probe()->name;
        commit(sc);
    }
    report(run, QStringLiteral("Mapa de alturas"));
    return run.ok;
}

void CalibrationPage::clearHeightMap()
{
    auto sc = sideData();
    sc.heightMap = calib::HeightGrid{};
    sc.heightMapDate.clear();
    commit(sc);
}

void CalibrationPage::clearEdges()
{
    auto sc = sideData();
    calib::EdgeResult none;
    sc.edges = none;
    sc.edgeDate.clear();
    commit(sc);
}

void CalibrationPage::setReferenceHere()
{
    if (!link_)
        return;
    const QVector3D p = link_->workPosition();
    settingRef_ = true;
    refX_->setValue(p.x());
    refY_->setValue(p.y());
    settingRef_ = false;
    refCentered_ = false;
    result_->setText(QStringLiteral("Punto de referencia del mapa: X %1, Y %2 (posición de la herramienta).")
                         .arg(num(p.x(), 2), num(p.y(), 2)));
    emit overlayChanged();
}

void CalibrationPage::setReferenceCenter()
{
    const auto &b = model_->board();
    settingRef_ = true;
    refX_->setValue(b.stockWidth / 2);
    refY_->setValue(b.stockHeight / 2);
    settingRef_ = false;
    refCentered_ = true;
    emit overlayChanged();
}

void CalibrationPage::goToReference()
{
    // El del mapa medido; si aún no hay, el que se usará al medir
    const auto &h = model_->calibration().side(side()).heightMap;
    if (h.measured())
        goTo(h.refX, h.refY);
    else
        goTo(refX_->value(), refY_->value());
}

// ---------------------------------------------------------------------------
void CalibrationPage::suggestFiducials()
{
    auto f = model_->calibration().fiducials;
    const int n = f.positions.size() >= static_cast<size_t>(board::kMinFiducials) ? static_cast<int>(f.positions.size()) : 3;
    f.positions = board::suggestFiducials(model_->board(), n, f.diameter);
    model_->defineFiducials(f);   // borra las mediciones que ya no corresponden
}

void CalibrationPage::setFiducialKind(board::FiducialKind k)
{
    auto f = model_->calibration().fiducials;
    f.kind = k;
    f.diameter = board::defaultFiducialDiameter(k);
    if (f.positions.empty())
        f.positions = board::suggestFiducials(model_->board(), 3, f.diameter);
    model_->defineFiducials(f);
}

void CalibrationPage::addFiducialOperation()
{
    if (model_->calibration().fiducials.positions.size() < static_cast<size_t>(board::kMinFiducials))
        suggestFiducials();
    std::vector<tools::Tool> lib = tools::defaultToolLibrary();
    cam::OperationSpec s = cam::defaultSpec(cam::OperationType::Fiducials, lib, side());
    const auto &f = model_->calibration().fiducials;
    // Broca del diámetro exacto si la hay; si no, una fresa más fina
    for (const auto &t : lib)
        if (t.type == tools::ToolType::Drill && std::fabs(t.diameter - f.diameter) <= s.drillTolerance) {
            s.tool = t;
            s.hasTool = true;
        }
    const int i = model_->addOperation(s);
    if (i > 0)
        model_->moveOperation(i, 0);   // primero: antes de mover la placa
    result_->setText(QStringLiteral("Operación «Agujeros fiduciales» añadida al principio de la secuencia (pestaña "
                                    "Operaciones): genérela y taládrelos antes de nada."));
}

void CalibrationPage::updateFit(calib::SideCalibration &sc)
{
    const auto nominal = nominalFiducials();
    std::vector<geo::Point> n, r;
    for (size_t i = 0; i < nominal.size() && i < sc.fiducials.size(); ++i)
        if (sc.fiducials[i].measured) {
            n.push_back(nominal[i]);
            r.push_back(geo::Point(sc.fiducials[i].x, sc.fiducials[i].y));
        }
    sc.fiducialFit = n.size() >= 2 ? calib::fitRigid(n, r) : calib::RigidFit{};
    sc.fiducialDate = now().toStdString();
}

void CalibrationPage::goToFiducial(int index)
{
    const auto nominal = nominalFiducials();
    if (index < 0 || index >= static_cast<int>(nominal.size())) {
        popup::info(this, QStringLiteral("Fiduciales"), QStringLiteral("Elija un fiducial de la tabla."));
        return;
    }
    const geo::Point p = calib::predictFiducial(nominal, sideData().fiducials, static_cast<size_t>(index));
    goTo(p.x, p.y);
    if (model_->calibration().fiducials.kind == board::FiducialKind::Fine) {
        emit zoomToToolRequested(true);
        result_->setText(QStringLiteral("Mueva la herramienta hasta que quede centrada sobre el agujero (vista ampliada) "
                                        "y pulse «Asignar nueva coordenada»."));
    }
}

bool CalibrationPage::assignFiducial(int index)
{
    auto sc = sideData();
    if (index < 0 || index >= static_cast<int>(sc.fiducials.size())) {
        popup::info(this, QStringLiteral("Fiduciales"), QStringLiteral("Elija un fiducial de la tabla."));
        return false;
    }
    const QVector3D p = link_->workPosition();
    sc.fiducials[static_cast<size_t>(index)] = {true, p.x(), p.y(), false, 0};
    updateFit(sc);
    commit(sc);
    if (index + 1 < fMeas_->rowCount())
        fMeas_->setCurrentCell(index + 1, 0);
    return true;
}

bool CalibrationPage::probeFiducial(int index)
{
    machine_ = machineFn_();
    const auto nominal = nominalFiducials();
    if (index < 0 || index >= static_cast<int>(nominal.size())) {
        popup::info(this, QStringLiteral("Fiduciales"), QStringLiteral("Elija un fiducial de la tabla."));
        return false;
    }
    if (!confirmStart(QStringLiteral("Fiducial %1").arg(index + 1), true))
        return false;
    if (!mountProbe(*probe()))
        return false;
    auto sc = sideData();
    geo::Point start = calib::predictFiducial(nominal, sc.fiducials, static_cast<size_t>(index));
    // Si el operador ya acercó la sonda al agujero, se parte de ahí
    const QVector3D here = link_->workPosition();
    if (std::hypot(here.x() - start.x, here.y() - start.y) < 4.0)
        start = geo::Point(here.x(), here.y());
    calib::HoleParams hp;
    hp.x = start.x, hp.y = start.y;
    hp.diameter = model_->calibration().fiducials.diameter;
    hp.towardX = model_->board().stockWidth / 2 - nominal[static_cast<size_t>(index)].x;
    hp.towardY = model_->board().stockHeight / 2 - nominal[static_cast<size_t>(index)].y;
    LinkGrblIO io(link_);
    auto ctx = context();
    ctx.io = &io;
    const auto run = runWithProgress<calib::HoleRun>(this, QStringLiteral("Midiendo el fiducial %1").arg(index + 1), ctx,
                                                     [&](calib::RoutineContext &c) { return calib::probeHoleCenter(c, hp); });
    if (run.ok) {
        sc.fiducials[static_cast<size_t>(index)] = {true, run.cx, run.cy, true, run.diameter};
        updateFit(sc);
        commit(sc);
    }
    // Sin ventana tras cada fiducial salvo al terminar todos
    bool all = run.ok;
    for (const auto &m : sideData().fiducials)
        all = all && m.measured;
    report(run, QStringLiteral("Fiducial %1").arg(index + 1), all);
    if (run.ok && index + 1 < fMeas_->rowCount())
        fMeas_->setCurrentCell(index + 1, 0);
    return run.ok;
}

void CalibrationPage::clearFiducial(int index)
{
    auto sc = sideData();
    if (index < 0 || index >= static_cast<int>(sc.fiducials.size()))
        return;
    sc.fiducials[static_cast<size_t>(index)] = calib::FiducialMeasurement{};
    updateFit(sc);
    commit(sc);
}

// ---------------------------------------------------------------------------
bool CalibrationPage::measureEdges()
{
    machine_ = machineFn_();
    if (!confirmStart(QStringLiteral("Bordes de la placa"), true))
        return false;
    if (!mountProbe(*probe()))
        return false;
    calib::EdgeSettings s;
    s.cornerX = eX_->value();
    s.cornerY = eY_->value();
    s.width = eW_->value();
    s.height = eH_->value();
    s.pointsPerEdge = ePts_->value();
    s.step = eStep_->value();
    s.cornerClearance = eCorner_->value();
    s.inset = eInset_->value();
    s.maxSearch = eSearch_->value();
    s.clearance = eClear_->value();
    s.retreat = eRetreat_->value();
    s.retract = eRetract_->value();
    LinkGrblIO io(link_);
    auto ctx = context();
    ctx.io = &io;
    const auto run = runWithProgress<calib::EdgeRun>(this, QStringLiteral("Midiendo los bordes"), ctx,
                                                     [&](calib::RoutineContext &c) { return calib::probeEdges(c, s); });
    if (run.ok) {
        auto sc = sideData();
        sc.edges = run.edges;
        sc.edgeSettings = s;
        sc.edgeDate = now().toStdString();
        commit(sc);
    }
    report(run, QStringLiteral("Bordes de la placa"));
    return run.ok;
}

// ---------------------------------------------------------------------------
bool CalibrationPage::mountProbe(const machine::ProbeConfig &p)
{
    if (sim_) {
        sim_->mountProbe(p);
        return true;
    }
    // Máquina real: lo hace el operador
    const QString how = p.type == machine::ProbeType::Mechanical3D
                            ? QStringLiteral("Monte la sonda 3D «%1» en el husillo y conecte su cable.")
                            : QStringLiteral("Ponga la pinza de la sonda «%1» en la herramienta y el otro cable en el cobre "
                                             "(o la placa de contacto bajo la punta).");
    return popup::question(this, QStringLiteral("Sonda"),
                           how.arg(QString::fromStdString(p.name))
                               + QStringLiteral("\n\nEl husillo debe estar parado. ¿Está lista?"),
                           true);
}

void CalibrationPage::setLink(MachineLink *link)
{
    if (!link || link == link_)
        return;
    link_ = link;
    sim_ = qobject_cast<SimulatedMachineLink *>(link);
    refreshMachineInfo();
    resetSimulatedBoard();
    emit overlayChanged();
}

void CalibrationPage::refreshMachineInfo()
{
    if (sim_)
        machineInfo_->setText(QStringLiteral(
            "<span style='color:#b9770e'><b>Máquina simulada</b> (ensayo): la placa «real» está desplazada, girada, "
            "inclinada y ondulada a propósito.</span>"));
    else
        machineInfo_->setText(QStringLiteral(
            "<span style='color:#c0392b'><b>Máquina real</b> (%1): las mediciones mueven la CNC. Compruebe la sonda "
            "antes de cada medición y tenga a mano el botón de parada.</span>")
                                  .arg(link_->name().toHtmlEscaped()));
}

void CalibrationPage::resetSimulatedBoard()
{
    if (!sim_)
        return;
    const auto &b = model_->board();
    sim::VirtualWorld w;
    w.width = b.stockWidth;
    w.height = b.stockHeight;
    w.thickness = b.thickness;
    // El operador puso el cero «en la esquina», pero la placa real está 0,6 mm a la
    // derecha, 0,45 mm más abajo y girada 0,5°; además no está plana.
    const double wx = 40, wy = 30, wz = -50 + 0.04;
    w.cornerX = wx + 0.6;
    w.cornerY = wy - 0.45;
    w.angleDeg = 0.5;
    w.surfaceZ = -50;
    w.tiltX = 0.0007;
    w.tiltY = -0.0004;
    w.waveAmplitude = 0.025;
    w.wavePeriod = 45;
    const bool topCopper = b.sides == board::Sides::Double || b.singleSidedCopper == board::CopperSide::Top;
    const bool bottomCopper = b.sides == board::Sides::Double || b.singleSidedCopper == board::CopperSide::Bottom;
    w.copperOnTop = side() == MachiningSide::Top ? topCopper : bottomCopper;
    // Fiduciales ya taladrados (pasantes: se ven igual desde las dos caras)
    for (const auto &p : nominalFiducials())
        w.holes.push_back({p.x, p.y, model_->calibration().fiducials.diameter});
    sim_->setWorld(w);
    sim_->cnc().setWorkOffset(wx, wy, wz);
    if (sim_->cnc().mz() < -45 || std::fabs(sim_->cnc().mx()) < 1e-9)
        sim_->cnc().setMachinePosition(wx + 5, wy + 5, wz + 10);
    sim_->cnc().clearAlarm();
    emit sim_->positionChanged();
}

void CalibrationPage::refresh()
{
    updating_ = true;
    machine_ = machineFn_();
    syncProbes();
    cache_ = sideData();
    updateSteps();
    const auto &cal = model_->calibration();
    const auto &f = cal.fiducials;
    // Mapa
    if (cache_.heightMap.measured()) {
        const auto &h = cache_.heightMap;
        hInfo_->setText(QStringLiteral("<b>Medido</b> %1 con «%2»: %3 × %4 puntos, desnivel <b>%5 mm</b>%6.<br>"
                                       "Punto de referencia: X %7, Y %8.<br>%9")
                            .arg(QString::fromStdString(cache_.heightMapDate), QString::fromStdString(cache_.heightMapProbe))
                            .arg(h.nx)
                            .arg(h.ny)
                            .arg(num(h.maxZ() - h.minZ()))
                            .arg(h.invalidCount() ? QStringLiteral(" (%1 sin contacto, rellenados)").arg(h.invalidCount()) : QString())
                            .arg(num(h.refX, 2), num(h.refY, 2))
                            .arg(cal.settings.heightMap ? QStringLiteral("<span style='color:#1e8449'>Activado en Correcciones.</span>")
                                                        : QStringLiteral("<span style='color:#c0392b'>No está activado en Correcciones.</span>")));
    } else {
        hInfo_->setText(QStringLiteral("<span style='color:#b9770e'>Sin medir en esta cara.</span>"));
    }
    // Fiduciales
    {
        // El simulador taladra los fiduciales donde estén definidos: si cambian, se rehace
        QString sig = QString::number(f.diameter);
        for (const auto &p : f.positions)
            sig += QStringLiteral(";%1,%2").arg(p.x).arg(p.y);
        if (sig != fiducialSig_) {
            const bool first = fiducialSig_.isEmpty();
            fiducialSig_ = sig;
            if (!first)
                resetSimulatedBoard();
        }
        int ops = 0;
        for (int i = 0; i < model_->operationCount(); ++i)
            ops += model_->operation(i).spec.type == cam::OperationType::Fiducials;
        fDefInfo_->setText(f.positions.empty()
                               ? QStringLiteral("<span style='color:#b9770e'>Sin fiduciales definidos.</span> Añada la "
                                                "operación «Agujeros fiduciales» en Operaciones y elija allí sus posiciones.")
                               : QStringLiteral("<b>%1 fiduciales %2</b> de Ø %3 mm%4. Se definen en Operaciones → «Agujeros "
                                                "fiduciales»; aquí se miden en la cara elegida.")
                                     .arg(f.positions.size())
                                     .arg(f.kind == board::FiducialKind::Fine ? QStringLiteral("finos") : QStringLiteral("anchos"))
                                     .arg(num(f.diameter, 2))
                                     .arg(ops ? QString() : QStringLiteral(" (falta la operación que los taladra)")));
    }
    refreshFiducialTables();
    // Bordes
    if (cache_.edges.measured) {
        const auto &e = cache_.edges;
        eInfo_->setText(QStringLiteral("<b>Medido</b> %1: giro <b>%2°</b>, esquina superior derecha X %3, Y %4, centro X %5, "
                                       "Y %6; escuadra %7°.")
                            .arg(QString::fromStdString(cache_.edgeDate), num(e.angleDeg, 3), num(e.corner.x), num(e.corner.y),
                                 num(e.center.x), num(e.center.y), num(90 + e.squarenessDeg, 2)));
    } else {
        eInfo_->setText(QStringLiteral("<span style='color:#b9770e'>Sin medir en esta cara.</span>"));
    }
    updating_ = false;
    updatePlan();
}

void CalibrationPage::refreshFiducialTables()
{
    const auto &f = model_->calibration().fiducials;
    const auto nominal = nominalFiducials();
    const int keep = fMeas_->currentRow();
    fMeas_->setRowCount(static_cast<int>(nominal.size()));
    std::vector<double> res(nominal.size(), -1);
    {
        size_t k = 0;
        for (size_t i = 0; i < nominal.size() && i < cache_.fiducials.size(); ++i)
            if (cache_.fiducials[i].measured) {
                if (cache_.fiducialFit.ok && k < cache_.fiducialFit.residuals.size())
                    res[i] = cache_.fiducialFit.residuals[k];
                ++k;
            }
    }
    for (int r = 0; r < fMeas_->rowCount(); ++r) {
        const auto &n = nominal[static_cast<size_t>(r)];
        fMeas_->setItem(r, 0, new QTableWidgetItem(QStringLiteral("%1, %2").arg(num(n.x, 2), num(n.y, 2))));
        const auto &m = cache_.fiducials[static_cast<size_t>(r)];
        fMeas_->setItem(r, 1, new QTableWidgetItem(m.measured ? QStringLiteral("%1, %2").arg(num(m.x), num(m.y)) : QStringLiteral("—")));
        fMeas_->setItem(r, 2, new QTableWidgetItem(res[static_cast<size_t>(r)] >= 0 ? num(res[static_cast<size_t>(r)]) : QStringLiteral("—")));
        fMeas_->setItem(r, 3, new QTableWidgetItem(!m.measured ? QString()
                                                   : m.byProbe ? QStringLiteral("sonda 3D (Ø %1)").arg(num(m.diameter, 2))
                                                               : QStringLiteral("a ojo")));
    }
    if (keep >= 0 && keep < fMeas_->rowCount())
        fMeas_->setCurrentCell(keep, 0);
    else if (fMeas_->rowCount())
        fMeas_->setCurrentCell(0, 0);
    const auto &fit = cache_.fiducialFit;
    int measured = 0;
    for (const auto &m : cache_.fiducials)
        measured += m.measured;
    if (fit.ok) {
        fInfo_->setText(QStringLiteral("%1 de %2 medidos. Giro <b>%3°</b>, desplazamiento X %4, Y %5 mm; error medio %6 mm, "
                                       "máximo %7 mm.%8")
                            .arg(measured)
                            .arg(nominal.size())
                            .arg(num(fit.t.angleDeg(), 3), num(fit.t.tx), num(fit.t.ty), num(fit.rms), num(fit.maxResidual))
                            .arg(f.kind == board::FiducialKind::Fine
                                     ? QStringLiteral("<br><span style='color:#b9770e'>Alineación a ojo: precisión limitada por el operador.</span>")
                                     : QString()));
    } else if (nominal.empty()) {
        fInfo_->setText(QStringLiteral("<span style='color:#b9770e'>Defina 3 o 4 fiduciales en Operaciones → «Agujeros fiduciales».</span>"));
    } else {
        fInfo_->setText(QStringLiteral("%1 de %2 medidos (hacen falta al menos 2; mejor todos).").arg(measured).arg(nominal.size()));
    }
}

QString CalibrationPage::lastLog() const
{
    return log_.join(QLatin1Char('\n'));
}

QString CalibrationPage::lastResult() const
{
    return result_->text();
}


// ---------------------------------------------------------------------------
// Pasos del asistente
// ---------------------------------------------------------------------------
void CalibrationPage::updateSteps()
{
    if (!steps_)
        return;
    const auto &cal = model_->calibration();
    bool shared = false;
    const bool aligned = calib::alignmentFor(cal, side(), &shared) != nullptr;
    const bool map = cache_.heightMap.measured();
    const bool done[] = {
        probe() != nullptr,
        zZero_ || (map && cache_.heightMapProbe.find("ontinuidad") != std::string::npos),
        map,
        aligned,
        map && cal.settings.heightMap && (cal.settings.align == calib::AlignMethod::None ? false : aligned),
    };
    int current = -1;
    for (int i = 0; i < 5; ++i) {
        if (!done[i] && current < 0)
            current = i;
        steps_->setState(i, done[i] ? StepIndicator::State::Done
                            : i == current ? StepIndicator::State::Current
                                           : StepIndicator::State::Pending);
    }
}

} // namespace adza::app
