// SPDX-License-Identifier: MIT
#include "CalibrationPage.h"

#include "SafetyDialogs.h"
#include "board/Placement.h"
#include "gcode/GcodeProgram.h"
#include "machine/GrblCommands.h"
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
CalibrationPage::CalibrationPage(ProjectModel *model, MachineFn machine, SimulatedMachineLink *link, QWidget *parent)
    : QWidget(parent), model_(model), machineFn_(std::move(machine)), sim_(link)
{
    machine_ = machineFn_();
    auto *right = new QVBoxLayout(this);
    right->setContentsMargins(0, 0, 0, 0);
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
        machineInfo_ = note(QStringLiteral(
            "<span style='color:#b9770e'><b>Máquina simulada</b> (ensayo): la placa «real» está desplazada, girada, "
            "inclinada y ondulada a propósito.</span>"));
        right->addWidget(machineInfo_);
    }
    // --- Métodos -----------------------------------------------------------
    auto *tabs = new QTabWidget;
    tabs->setObjectName(QStringLiteral("metodosCalibracion"));
    const double W = model_->board().stockWidth, H = model_->board().stockHeight;
    // Mapa de alturas
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->addWidget(note(QStringLiteral(
            "La sonda toca el cobre en una rejilla de puntos y se guarda la altura de cada uno. Con la sonda de "
            "<b>continuidad</b> la propia herramienta es la sonda y el cero Z se fija en el primer punto (punto de "
            "referencia); con la <b>3D</b>, fije después el cero Z de la herramienta en ese punto.<br>"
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
        hClear_ = spin(0.5, 10, 2.0, 2);
        hBelow_ = spin(0.2, 1.3, 1.0, 2);
        f->addRow(QStringLiteral("Altura entre puntos:"), hClear_);
        f->addRow(QStringLiteral("Buscar hasta (bajo la ref.):"), hBelow_);
        v->addLayout(f);
        auto *bArea = new QPushButton(QStringLiteral("Zona de las trayectorias de esta cara"));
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
        auto *rb = new QHBoxLayout;
        rb->addWidget(bMeasure);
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
        auto *f = new QFormLayout;
        fKind_ = new QComboBox;
        fKind_->setObjectName(QStringLiteral("tipoFiduciales"));
        fKind_->addItem(QString::fromUtf8(board::fiducialKindName(board::FiducialKind::Fine)));
        fKind_->addItem(QString::fromUtf8(board::fiducialKindName(board::FiducialKind::Wide)));
        fDia_ = spin(0.3, 6, 3.0, 2);
        fDia_->setObjectName(QStringLiteral("diametroFiduciales"));
        fCount_ = ispin(board::kMinFiducials, board::kMaxFiducials, 3);
        fCount_->setObjectName(QStringLiteral("numFiduciales"));
        f->addRow(QStringLiteral("Tipo:"), fKind_);
        f->addRow(QStringLiteral("Diámetro:"), fDia_);
        f->addRow(QStringLiteral("Cantidad:"), fCount_);
        v->addLayout(f);
        fDef_ = new QTableWidget(0, 2);
        fDef_->setObjectName(QStringLiteral("tablaFiduciales"));
        fDef_->setHorizontalHeaderLabels({QStringLiteral("X (diseño)"), QStringLiteral("Y (diseño)")});
        fDef_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        fDef_->setMaximumHeight(140);
        v->addWidget(fDef_);
        auto *rd = new QHBoxLayout;
        auto *bSuggest = new QPushButton(QStringLiteral("Sugerir posiciones"));
        connect(bSuggest, &QPushButton::clicked, this, &CalibrationPage::suggestFiducials);
        auto *bOp = new QPushButton(QStringLiteral("Añadir la operación de taladrado"));
        bOp->setObjectName(QStringLiteral("anadirOperacionFiduciales"));
        connect(bOp, &QPushButton::clicked, this, &CalibrationPage::addFiducialOperation);
        rd->addWidget(bSuggest);
        rd->addWidget(bOp);
        v->addLayout(rd);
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
            "avanzando hasta que ya no hay placa, baja junto al canto y lo toca en horizontal) en varios puntos. Con las "
            "dos rectas calcula el giro, la esquina y el centro. Supone una placa rectangular de las medidas indicadas.")));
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
    connect(model_, &ProjectModel::calibrationChanged, this, [this] {
        if (!updating_)
            refresh();
    });
    connect(model_, &ProjectModel::boardChanged, this, [this] {
        const auto &b = model_->board();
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
    connect(fKind_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (updating_)
            return;
        setFiducialKind(i == 0 ? board::FiducialKind::Fine : board::FiducialKind::Wide);
    });
    connect(fDia_, &QDoubleSpinBox::valueChanged, this, [this] {
        if (!updating_)
            storeFiducialDefinition();
    });
    connect(fCount_, &QSpinBox::valueChanged, this, [this](int n) {
        if (updating_)
            return;
        auto f = model_->calibration().fiducials;
        if (static_cast<int>(f.positions.size()) != n) {
            f.positions = board::suggestFiducials(model_->board(), n, f.diameter);
            updating_ = true;
            model_->setFiducials(f);
            updating_ = false;
            refresh();
        }
    });
    connect(fDef_, &QTableWidget::itemChanged, this, [this] {
        if (!updating_)
            storeFiducialDefinition();
    });
    for (const auto &p : machine_.probes)
        probe_->addItem(QString::fromStdString(p.name));
    probe_->setCurrentIndex(machine_.activeProbe);
    resetSimulatedBoard();
    refresh();
}

// ---------------------------------------------------------------------------
void CalibrationPage::paintOverlay(QPainter &p, const std::function<bool(double, double, QPointF &)> &map, double s) const
{
    auto pt = [&](double x, double y, QPointF &q) { return map(x, y, q); };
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
            QPointF a;
            if (pt(c0.x, c0.y, a))
                p.drawEllipse(a, std::max(1.5, h.diameter / 2 * s), std::max(1.5, h.diameter / 2 * s));
        }
    }
    // Placa estimada con el ajuste vigente
    const auto &cal = model_->calibration();
    const calib::Rigid2D *fit = cal.settings.align == calib::AlignMethod::Edges && cache_.edges.measured ? &cache_.edges.t
                                : cache_.fiducialFit.ok                                                  ? &cache_.fiducialFit.t
                                : cache_.edges.measured                                                  ? &cache_.edges.t
                                                                                                         : nullptr;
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
    // Mapa de alturas: malla interpolada (bilineal) con color por altura
    const auto &h = cache_.heightMap;
    if (h.measured()) {
        const double lo = h.minZ(), hi = h.maxZ(), ref = h.interpolate(h.refX, h.refY);
        auto color = [&](double z, int alpha) {
            const double t = hi - lo > 1e-9 ? (z - lo) / (hi - lo) : 0.5;
            QColor c = QColor::fromHsvF((1 - t) * 0.66, 0.8, 0.95);
            c.setAlpha(alpha);
            return c;
        };
        const int sub = 4;   // subdivisiones por celda medida
        const int mx = (h.nx - 1) * sub, my = (h.ny - 1) * sub;
        p.setPen(Qt::NoPen);
        for (int j = 0; j < my; ++j)
            for (int i = 0; i < mx; ++i) {
                const double x0 = h.x0 + h.dx * i / sub, x1 = h.x0 + h.dx * (i + 1) / sub;
                const double y0 = h.y0 + h.dy * j / sub, y1 = h.y0 + h.dy * (j + 1) / sub;
                if (!poly({geo::Point(x0, y0), geo::Point(x1, y0), geo::Point(x1, y1), geo::Point(x0, y1)}, q))
                    continue;
                p.setBrush(color(h.interpolate((x0 + x1) / 2, (y0 + y1) / 2), 95));
                p.drawPolygon(q);
            }
        // Líneas de la malla de interpolación
        p.setPen(QPen(QColor(255, 255, 255, 55), 0.8));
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
        // Puntos medidos
        for (int j = 0; j < h.ny; ++j)
            for (int i = 0; i < h.nx; ++i) {
                QPointF a;
                if (!pt(h.x0 + i * h.dx, h.y0 + j * h.dy, a))
                    continue;
                const bool ok = h.valid.empty() || h.valid[static_cast<size_t>(j) * h.nx + i];
                p.setPen(QPen(Qt::black, 0.8));
                p.setBrush(ok ? color(h.at(i, j), 255) : QColor(90, 90, 90));
                p.drawEllipse(a, 4, 4);
                if (s > 6) {
                    p.setPen(QColor(235, 235, 235));
                    p.drawText(a + QPointF(6, -6), num(h.at(i, j) - ref, 3));
                }
            }
        QPointF a;
        if (pt(h.refX, h.refY, a)) {
            p.setPen(QPen(Qt::white, 2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(a, 8, 8);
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
        p.drawEllipse(a, r, r);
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
    if (probe_->count() != static_cast<int>(machine_.probes.size())) {
        probe_->clear();
        for (const auto &p : machine_.probes)
            probe_->addItem(QString::fromStdString(p.name));
    }
    probe_->setCurrentIndex(index);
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
    LinkGrblIO io(sim_);
    const calib::GrblReply r = io.send(line);
    emit logText(QStringLiteral("> %1\n< %2").arg(QString::fromStdString(line), QString::fromStdString(r.text)));
    if (!r.ok)
        result_->setText(QStringLiteral("<span style='color:#c0392b'>%1</span>").arg(QString::fromStdString(r.text).toHtmlEscaped()));
    return r.ok;
}

// ---------------------------------------------------------------------------
void CalibrationPage::jog(double dx, double dy, double dz)
{
    const double f = (std::fabs(dz) > 1e-9 && std::fabs(dx) + std::fabs(dy) < 1e-9) ? machine_.maxFeedZ * 0.5 : machine_.maxFeedXY * 0.5;
    send(machine::grbl::jog(dx, dy, dz, f));
}

void CalibrationPage::goTo(double x, double y)
{
    const QVector3D p = sim_->workPosition();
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

bool CalibrationPage::zeroZWithContinuity()
{
    const machine::ProbeConfig *pc = nullptr;
    for (const auto &p : machine_.probes)
        if (p.type == machine::ProbeType::Continuity)
            pc = &p;
    const machine::ProbeConfig probe = pc ? *pc : machine::defaultContinuityProbe();
    sim_->mountProbe(probe);
    for (const auto &l : machine::grbl::probeZ(probe, std::max(2.0, machine_.safeZ)))
        if (!send(l))
            return false;
    result_->setText(QStringLiteral("Cero Z fijado en la superficie del cobre (X %1, Y %2).")
                         .arg(num(sim_->workPosition().x()), num(sim_->workPosition().y())));
    return true;
}

void CalibrationPage::mountSelectedProbe()
{
    if (const auto *p = probe()) {
        sim_->mountProbe(*p);
        result_->setText(QStringLiteral("Sonda montada: %1.").arg(QString::fromStdString(p->name)));
    }
}

void CalibrationPage::mountTool()
{
    sim_->mountTool();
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
        const QString c = d.severity == Severity::Error ? "#c0392b" : d.severity == Severity::Warning ? "#b9770e" : "#555";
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
    if (!confirmStart(QStringLiteral("Mapa de alturas"), false))
        return false;
    sim_->mountProbe(*probe());
    calib::HeightMapParams p;
    p.x0 = std::min(hx0_->value(), hx1_->value());
    p.x1 = std::max(hx0_->value(), hx1_->value());
    p.y0 = std::min(hy0_->value(), hy1_->value());
    p.y1 = std::max(hy0_->value(), hy1_->value());
    p.nx = hnx_->value();
    p.ny = hny_->value();
    p.clearance = hClear_->value();
    p.searchBelow = hBelow_->value();
    LinkGrblIO io(sim_);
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

void CalibrationPage::goToReference()
{
    const auto &h = model_->calibration().side(side()).heightMap;
    if (!h.measured()) {
        popup::info(this, QStringLiteral("Punto de referencia"), QStringLiteral("Todavía no hay mapa de alturas en esta cara."));
        return;
    }
    goTo(h.refX, h.refY);
}

// ---------------------------------------------------------------------------
void CalibrationPage::suggestFiducials()
{
    auto f = model_->calibration().fiducials;
    f.positions = board::suggestFiducials(model_->board(), fCount_->value(), f.diameter);
    updating_ = true;
    model_->setFiducials(f);
    // Las mediciones anteriores ya no corresponden
    for (auto s : {MachiningSide::Top, MachiningSide::Bottom}) {
        auto sc = model_->calibration().side(s);
        sc.fiducials.clear();
        sc.fiducialFit = calib::RigidFit{};
        model_->setSideCalibration(s, sc);
    }
    updating_ = false;
    resetSimulatedBoard();
    refresh();
}

void CalibrationPage::setFiducialKind(board::FiducialKind k)
{
    auto f = model_->calibration().fiducials;
    f.kind = k;
    f.diameter = board::defaultFiducialDiameter(k);
    if (f.positions.empty())
        f.positions = board::suggestFiducials(model_->board(), fCount_->value(), f.diameter);
    updating_ = true;
    model_->setFiducials(f);
    updating_ = false;
    resetSimulatedBoard();
    refresh();
}

void CalibrationPage::storeFiducialDefinition()
{
    auto f = model_->calibration().fiducials;
    f.diameter = fDia_->value();
    if (f.kind == board::FiducialKind::Wide && f.diameter < board::kWideFiducialMin)
        result_->setText(QStringLiteral("<span style='color:#b9770e'>Los fiduciales anchos deben medir más de 2 mm "
                                        "para que entre la bola de la sonda.</span>"));
    auto val = [](const QTableWidgetItem *it) {
        if (!it)
            return 0.0;
        bool ok = false;
        double v = QLocale().toDouble(it->text(), &ok);
        if (!ok)
            v = it->text().toDouble(&ok);
        return ok ? v : 0.0;
    };
    std::vector<geo::Point> pos;
    for (int r = 0; r < fDef_->rowCount(); ++r)
        pos.push_back(geo::Point(val(fDef_->item(r, 0)), val(fDef_->item(r, 1))));
    const bool moved = pos.size() != f.positions.size()
                       || !std::equal(pos.begin(), pos.end(), f.positions.begin(), [](const geo::Point &a, const geo::Point &b) {
                              return std::hypot(a.x - b.x, a.y - b.y) < 1e-6;
                          });
    f.positions = pos;
    updating_ = true;
    model_->setFiducials(f);
    if (moved)
        for (auto s : {MachiningSide::Top, MachiningSide::Bottom}) {
            auto sc = model_->calibration().side(s);
            sc.fiducials.clear();
            sc.fiducialFit = calib::RigidFit{};
            model_->setSideCalibration(s, sc);
        }
    updating_ = false;
    resetSimulatedBoard();
    refresh();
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
    const QVector3D p = sim_->workPosition();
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
    sim_->mountProbe(*probe());
    auto sc = sideData();
    geo::Point start = calib::predictFiducial(nominal, sc.fiducials, static_cast<size_t>(index));
    // Si el operador ya acercó la sonda al agujero, se parte de ahí
    const QVector3D here = sim_->workPosition();
    if (std::hypot(here.x() - start.x, here.y() - start.y) < 4.0)
        start = geo::Point(here.x(), here.y());
    calib::HoleParams hp;
    hp.x = start.x, hp.y = start.y;
    hp.diameter = model_->calibration().fiducials.diameter;
    hp.towardX = model_->board().stockWidth / 2 - nominal[static_cast<size_t>(index)].x;
    hp.towardY = model_->board().stockHeight / 2 - nominal[static_cast<size_t>(index)].y;
    LinkGrblIO io(sim_);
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
    sim_->mountProbe(*probe());
    calib::EdgeSettings s;
    s.cornerX = eX_->value();
    s.cornerY = eY_->value();
    s.width = eW_->value();
    s.height = eH_->value();
    s.pointsPerEdge = ePts_->value();
    s.step = eStep_->value();
    LinkGrblIO io(sim_);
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
void CalibrationPage::resetSimulatedBoard()
{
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
    cache_ = sideData();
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
    fKind_->setCurrentIndex(f.kind == board::FiducialKind::Fine ? 0 : 1);
    fDia_->setValue(f.diameter);
    if (!f.positions.empty())
        fCount_->setValue(static_cast<int>(f.positions.size()));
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
    emit overlayChanged();
}

void CalibrationPage::refreshFiducialTables()
{
    const auto &f = model_->calibration().fiducials;
    fDef_->setRowCount(static_cast<int>(f.positions.size()));
    for (int r = 0; r < fDef_->rowCount(); ++r) {
        fDef_->setItem(r, 0, new QTableWidgetItem(QString::number(f.positions[static_cast<size_t>(r)].x, 'f', 3)));
        fDef_->setItem(r, 1, new QTableWidgetItem(QString::number(f.positions[static_cast<size_t>(r)].y, 'f', 3)));
    }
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
        fInfo_->setText(QStringLiteral("<span style='color:#b9770e'>Defina 3 o 4 fiduciales («Sugerir posiciones»).</span>"));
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

} // namespace adza::app
