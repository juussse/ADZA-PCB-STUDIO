// SPDX-License-Identifier: MIT
#include "CalibrationPage.h"
#include "services/GcodeExport.h"
#include "gcode/Transform.h"
#include "Controls.h"
#include "Icons.h"

#include "SafetyDialogs.h"
#include "Theme.h"
#include "board/Placement.h"
#include "gcode/GcodeProgram.h"
#include "machine/GrblCommands.h"
#include "services/CamContextBuilder.h"
#include "services/HeightMapHistory.h"
#include "services/MachineLink.h"
#include "services/ProjectModel.h"

#include <QApplication>
#include <QCheckBox>
#include <QMenu>
#include <QToolButton>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QFileInfo>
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
#include <QTimer>
#include <QSpinBox>
#include <QStandardItemModel>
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
    if (link_)
        model_->setAllowSimulatedMaps(link_->isSimulated());
    auto *right = new QVBoxLayout(this);
    right->setContentsMargins(0, 0, 0, 0);
    steps_ = new StepIndicator({QStringLiteral("Sonda"), QStringLiteral("Cero Z"), QStringLiteral("Mapa de alturas"),
                                QStringLiteral("Alineación"), QStringLiteral("Revisar")});
    steps_->setObjectName(QStringLiteral("pasosCalibracion"));
    steps_->setToolTip(QStringLiteral("Pasos de la calibración. Clic en un paso para ir a él."));
    right->addWidget(steps_);
    {
        auto *top = new QHBoxLayout;
        // La cara no se elige: es la primera de la secuencia (con la que se empieza)
        // o, durante el envío, la del archivo actual (tras el volteo, la inferior)
        sideValue_ = sequenceSide();
        sideLabel_ = new QLabel;
        sideLabel_->setObjectName(QStringLiteral("caraCalibracion"));
        sideLabel_->setToolTip(QStringLiteral("Cara que se calibra: la primera de la secuencia (con la que se empieza). "
                                              "Tras voltear la placa, la inferior."));
        probe_ = new QComboBox;
        probe_->setObjectName(QStringLiteral("sondaCalibracion"));
        top->addWidget(sideLabel_);
        top->addWidget(new QLabel(QStringLiteral("Sonda:")));
        top->addWidget(probe_, 1);
        // Las mediciones no suponen el cero Z: bajan vigilando desde donde está la sonda
        top->addWidget(new QLabel(QStringLiteral("Bajada máx. para buscar la superficie:")));
        surfSearch_ = spin(1, 100, 40, 1);
        surfSearch_->setObjectName(QStringLiteral("busquedaSuperficie"));
        surfSearch_->setSuffix(QStringLiteral(" mm"));
        surfSearch_->setToolTip(QStringLiteral(
            "Cada medición empieza bajando la sonda (G38.3, a la velocidad de búsqueda) desde donde está hasta tocar la "
            "superficie, como mucho esta distancia; si no toca, se detiene. Las alturas de la medición (Z seguro, "
            "profundidades) son relativas a esa superficie: el cero Z de trabajo no se usa."));
        top->addWidget(surfSearch_);
        right->addLayout(top);
        machineInfo_ = note(QString());
        right->addWidget(machineInfo_);
        surfaceInfo_ = note(QString());
        surfaceInfo_->setObjectName(QStringLiteral("superficieMedida"));
        right->addWidget(surfaceInfo_);
    }
    // --- Métodos -----------------------------------------------------------
    auto *tabs = new QTabWidget;
    methods_ = tabs;
    tabs->setObjectName(QStringLiteral("metodosCalibracion"));
    const double W = model_->workBoard().stockWidth, H = model_->workBoard().stockHeight;
    // Mapa de alturas
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        heightNote_ = note(QString());
        v->addWidget(heightNote_);
        auto *f = new QFormLayout;
        // Zona por su centro y su tamaño (6 mm dentro del borde: fuera de los fiduciales
        // sugeridos). Así, para dejar fuera las orillas, basta reducir el ancho o el alto.
        hcx_ = spin(-500, 500, W / 2, 2);
        hcy_ = spin(-500, 500, H / 2, 2);
        hw_ = spin(1, 1000, std::max(1.0, W - 12), 2);
        hh_ = spin(1, 1000, std::max(1.0, H - 12), 2);
        hcx_->setObjectName(QStringLiteral("mapaCentroX"));
        hcy_->setObjectName(QStringLiteral("mapaCentroY"));
        hw_->setObjectName(QStringLiteral("mapaAncho"));
        hh_->setObjectName(QStringLiteral("mapaAlto"));
        auto *r1 = new QHBoxLayout;
        r1->addWidget(hcx_);
        r1->addWidget(hcy_);
        auto *r2 = new QHBoxLayout;
        r2->addWidget(hw_);
        r2->addWidget(new QLabel(QStringLiteral("×")));
        r2->addWidget(hh_);
        f->addRow(QStringLiteral("Centro X, Y:"), r1);
        f->addRow(QStringLiteral("Ancho × alto:"), r2);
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
        hExtend_ = spin(0, 20, 0.0, 1);
        hExtend_->setObjectName(QStringLiteral("extenderMapa"));
        hExtend_->setToolTip(QStringLiteral(
            "Extiende el mapa fuera de lo medido: allí la altura sigue un plano (o una cuadrática, con 6 puntos o más) "
            "ajustado por mínimos cuadrados a los puntos activos, con una transición suave desde el borde medido. Como "
            "mucho 20 mm o el 25 % del lado menor de lo medido. La zona extrapolada se ve rayada y, si el G-code corta "
            "en ella, se avisa (sin bloquear)."));
        f->addRow(QStringLiteral("Extender mapa:"), hExtend_);
        hExtendInfo_ = note(QString());
        hExtendInfo_->setObjectName(QStringLiteral("infoExtenderMapa"));
        f->addRow(QString(), hExtendInfo_);
        connect(hExtend_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            if (!updating_) {
                auto sc = sideData();
                if (sc.heightMap.measured() && sc.heightMap.extend != v) {
                    sc.heightMap.extend = v;   // se aplica al mapa ya medido
                    sc.heightMap.resetCaches();
                    commit(sc);
                }
            }
            updateExtendInfo();
            emit overlayChanged();
        });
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
        // Ajustes rápidos de la zona
        hOffset_ = spin(-20, 30, -1.0, 1);
        hOffset_->setObjectName(QStringLiteral("desfaseMapa"));
        hOffset_->setToolTip(QStringLiteral(
            "Distancia del borde del mapa al del área de trabajo. Negativo = hacia dentro (por defecto 1 mm, para que "
            "la sonda no resbale por el canto). Positivo = por fuera, sobre el material en bruto: útil para medir antes "
            "del corte del área de trabajo."));
        auto *bBoard = new QPushButton(QStringLiteral("Ajustar al área de trabajo"));
        bBoard->setObjectName(QStringLiteral("ajustarMapaPlaca"));
        bBoard->setToolTip(QStringLiteral("La zona cubre el área de trabajo (el material de Proyecto) más el desfase, en "
                                          "su posición real si ya se alineó"));
        connect(bBoard, &QPushButton::clicked, this, &CalibrationPage::fitHeightMapToBoard);
        auto *ro = new QHBoxLayout;
        ro->addWidget(new QLabel(QStringLiteral("Desfase:")));
        ro->addWidget(hOffset_);
        ro->addWidget(bBoard, 1);
        v->addLayout(ro);
        hOffsetWarn_ = note(QStringLiteral(
            "<span style='color:#d35400'>El mapa sale del área de trabajo: esos puntos deben caer sobre el material en "
            "bruto (con cobre). Si la placa es irregular o tiene cortes, la sonda puede no tocar nada. Esa franja se "
            "desecha con el corte del área de trabajo.</span>"));
        hOffsetWarn_->setObjectName(QStringLiteral("avisoDesfaseMapa"));
        hOffsetWarn_->setVisible(false);
        v->addWidget(hOffsetWarn_);
        connect(hOffset_, &QDoubleSpinBox::valueChanged, this, [this](double d) { hOffsetWarn_->setVisible(d > 0); });
        for (auto *sp : {hcx_, hcy_, hw_, hh_})
            connect(sp, &QDoubleSpinBox::valueChanged, this, [this] { updatePlan(); });
        for (auto *sp : {hnx_, hny_})
            connect(sp, &QSpinBox::valueChanged, this, [this] { updatePlan(); });
        connect(hView_, &QComboBox::currentIndexChanged, this, [this] { emit overlayChanged(); });
        connect(hExag_, &QDoubleSpinBox::valueChanged, this, [this] { emit overlayChanged(); });
        auto *bArea = new QPushButton(QStringLiteral("Ajustar a espacio PCB"));
        fitPcbButton_ = bArea;
        bArea->setObjectName(QStringLiteral("ajustarMapaPcb"));
        bArea->setToolTip(QStringLiteral("La zona cubre solo la placa final: el G-code del contorneado (el mayor de la "
                                         "placa), sin los fiduciales ni el corte del área de trabajo"));
        connect(bArea, &QPushButton::clicked, this, [this] { fitHeightMapToPcb(); });
        v->addWidget(bArea);
        auto *bMeasure = new QPushButton(QStringLiteral("Medir el mapa de alturas"));
        bMeasure->setObjectName(QStringLiteral("medirMapa"));
        bMeasure->setToolTip(QStringLiteral("Muestra antes los puntos sobre el visualizador para desactivar los que no deben "
                                            "medirse (sujeciones, cortes)."));
        connect(bMeasure, &QPushButton::clicked, this, &CalibrationPage::previewHeightMap);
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
    fiducialTab_ = tabs->count();   // la siguiente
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
        edgesNote_ = note(QStringLiteral(
            "Sin fiduciales: la sonda 3D busca el <b>borde superior</b> y el <b>derecho</b> de la placa (sondea en Z "
            "avanzando hasta que ya no hay placa, baja junto al canto y lo toca en horizontal) en varios puntos, por el "
            "centro de cada borde y lejos de las esquinas (sujeciones). Con las dos rectas calcula el giro, la esquina y el "
            "centro. Supone una placa rectangular de las medidas indicadas. Con «Medir los cuatro bordes» mide también el "
            "inferior y el izquierdo y centra el diseño entre los bordes opuestos (más preciso en doble cara)."));
        v->addWidget(edgesNote_);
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
        eAll_ = new QCheckBox(QStringLiteral("Medir los cuatro bordes"));
        eAll_->setObjectName(QStringLiteral("cuatroBordes"));
        eAll_->setToolTip(QStringLiteral(
            "Mide también el borde inferior y el izquierdo. El diseño se centra entre los bordes opuestos (no depende de "
            "que la placa mida exactamente lo indicado) y se obtiene su tamaño real. Más lento y más preciso: "
            "recomendable en doble cara, para que los taladros de las dos caras coincidan."));
        f->addRow(QString(), eAll_);
        eStep_ = spin(0.2, 5, 1.0, 2);
        f->addRow(QStringLiteral("Avance de la búsqueda:"), eStep_);
        eCorner_ = spin(0, 100, 5.0, 1);
        eCorner_->setObjectName(QStringLiteral("distanciaEsquinas"));
        eCorner_->setToolTip(QStringLiteral("Los puntos se reparten por todo el borde hasta esta distancia de las esquinas "
                                            "(las esquinas no se omiten): los que caigan sobre una sujeción se desactivan "
                                            "en la vista previa."));
        f->addRow(QStringLiteral("Lejos de las esquinas:"), eCorner_);
        eInset_ = spin(1, 30, 3.0, 1);
        eInset_->setObjectName(QStringLiteral("entradaBordes"));
        eInset_->setToolTip(QStringLiteral("Punto de partida de la búsqueda: cuánto dentro de la placa se empieza a bajar."));
        eSearch_ = spin(1, 50, 12.0, 1);
        eSearch_->setToolTip(QStringLiteral("Hasta cuánto fuera del borde previsto se busca el canto."));
        eClear_ = spin(0.5, 10, 2.0, 1);
        eClear_->setToolTip(QStringLiteral("Altura de desplazamiento sobre la superficie entre puntos."));
        eRetreat_ = spin(0, 40, 0.0, 2);
        eRetreat_->setObjectName(QStringLiteral("retiradaCanto"));
        eRetreat_->setSpecialValueText(QStringLiteral("automática"));
        eRetreat_->setToolTip(QStringLiteral(
            "Distancia de salida: tras encontrar el canto, la sonda se aleja tanto de él y baja (con G38.3, que se "
            "detiene si toca) para medirlo de lado; los demás puntos del borde bajan a la misma distancia. Debe ser al "
            "menos el radio de la sonda + la desviación esperada del canto + 2 mm. «Automática» usa ese mínimo."));
        eAngle_ = spin(0, 10, 1.0, 1);
        eAngle_->setObjectName(QStringLiteral("giroMaximoBordes"));
        eAngle_->setSuffix(QStringLiteral(" °"));
        eAngle_->setToolTip(QStringLiteral(
            "Giro máximo esperado de la pieza respecto a los ejes de la máquina. Con él se calcula cuánto puede "
            "acercarse el canto entre el primer punto de un borde y el último."));
        eRetreatInfo_ = note(QString());
        eRetreatInfo_->setObjectName(QStringLiteral("infoRetiradaCanto"));
        eRetract_ = spin(0.1, 5, 1.0, 2);
        eRetract_->setObjectName(QStringLiteral("subidaBordes"));
        eRetract_->setToolTip(QStringLiteral(
            "Cuánto sube la sonda tras el primer contacto antes de la medición precisa."));
        f->addRow(QStringLiteral("Entrar dentro del borde:"), eInset_);
        f->addRow(QStringLiteral("Buscar hasta fuera del borde:"), eSearch_);
        f->addRow(QStringLiteral("Altura de desplazamiento:"), eClear_);
        f->addRow(QStringLiteral("Giro máximo esperado:"), eAngle_);
        f->addRow(QStringLiteral("Retirada del canto (salida):"), eRetreat_);
        f->addRow(QString(), eRetreatInfo_);
        for (QDoubleSpinBox *b : {eW_, eH_, eCorner_, eRetreat_, eAngle_})
            connect(b, &QDoubleSpinBox::valueChanged, this, &CalibrationPage::updateRetreatInfo);
        f->addRow(QStringLiteral("Subida antes de medir con precisión:"), eRetract_);
        v->addLayout(f);
        auto *bEdges = new QPushButton(QStringLiteral("Medir los bordes"));
        bEdges->setObjectName(QStringLiteral("medirBordes"));
        bEdges->setToolTip(QStringLiteral("Muestra antes los puntos sobre el visualizador para desactivar los que caen "
                                          "sobre una sujeción."));
        connect(bEdges, &QPushButton::clicked, this, &CalibrationPage::previewEdges);
        v->addWidget(bEdges);
        eInfo_ = note(QString());
        eInfo_->setObjectName(QStringLiteral("infoBordes"));
        v->addWidget(eInfo_);
        v->addStretch();
        tabs->addTab(w, QStringLiteral("Bordes"));
    }
    // --- Corte por secciones (modo estándar) -----------------------------------------
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->addWidget(note(QStringLiteral(
            "Placa más grande que la máquina, por secciones (se configuran en Preparar → Placa por secciones).<br>"
            "<b>1. Primera colocación:</b> la esquina inferior izquierda de la placa cerca de X0 Y0. Se miden los bordes "
            "inferior e izquierdo (escuadrados; su esquina es el origen del programa) y se taladran los tres fiduciales.<br>"
            "<b>2. Cada sección:</b> mueva la placa para que la sección quede al alcance (el cero XY puede quedarse donde "
            "esté), acerque la sonda 3D a uno de los fiduciales y mídalos: el programa se lleva a la posición real (giro + "
            "desplazamiento). Después, cargue el corte y envíelo.")));
        secInfo_ = note(QString());
        secInfo_->setObjectName(QStringLiteral("estadoSecciones"));
        v->addWidget(secInfo_);
        auto *bEdges = new QPushButton(QStringLiteral("1a. Medir bordes inferior e izquierdo"));
        bEdges->setObjectName(QStringLiteral("medirBordesSecciones"));
        bEdges->setToolTip(QStringLiteral("Muestra antes los puntos en el visualizador (con el tramo de cada cara) para "
                                          "desactivar los que caigan sobre una sujeción."));
        connect(bEdges, &QPushButton::clicked, this, &CalibrationPage::previewFirstEdges);
        // Tramo de cada cara que se mide (desde la esquina) y sus puntos: lejos de las sujeciones
        {
            auto *g = new QGridLayout;
            g->addWidget(new QLabel(QStringLiteral("Cara")), 0, 0);
            g->addWidget(new QLabel(QStringLiteral("Medir desde")), 0, 1);
            g->addWidget(new QLabel(QStringLiteral("hasta")), 0, 2);
            g->addWidget(new QLabel(QStringLiteral("Puntos")), 0, 3);
            auto mk = [&](int row, const QString &name, const QString &key, QDoubleSpinBox *&from, QDoubleSpinBox *&to,
                          QSpinBox *&pts) {
                g->addWidget(new QLabel(name), row, 0);
                from = spin(0, 2000, 5.0, 1);
                from->setObjectName(key + QStringLiteral("Desde"));
                to = spin(0, 2000, 0.0, 1);
                to->setObjectName(key + QStringLiteral("Hasta"));
                to->setSpecialValueText(QStringLiteral("alcance"));
                to->setToolTip(QStringLiteral("mm desde la esquina. «alcance» = hasta donde llega la máquina (recorrido − 10 mm) "
                                              "o el largo de la placa."));
                pts = ispin(2, 12, 3);
                pts->setObjectName(key + QStringLiteral("Puntos"));
                g->addWidget(from, row, 1);
                g->addWidget(to, row, 2);
                g->addWidget(pts, row, 3);
                for (QDoubleSpinBox *b : {from, to})
                    connect(b, &QDoubleSpinBox::valueChanged, this, [this] {
                        if (!updating_)
                            applyFirstSpans();
                    });
                connect(pts, &QSpinBox::valueChanged, this, [this] {
                    if (!updating_)
                        applyFirstSpans();
                });
            };
            mk(1, QStringLiteral("Inferior"), QStringLiteral("bordeInf"), fbFrom_, fbTo_, fbPts_);
            mk(2, QStringLiteral("Izquierda"), QStringLiteral("bordeIzq"), flFrom_, flTo_, flPts_);
            v->addLayout(g);
        }
        auto *bDrill = new QPushButton(QStringLiteral("1b. Cargar el taladrado de los fiduciales"));
        bDrill->setObjectName(QStringLiteral("taladrarFiduciales"));
        connect(bDrill, &QPushButton::clicked, this, &CalibrationPage::drillFiducialsRequested);
        drillNominal_ = new QCheckBox(QStringLiteral("Taladrar sin medir bordes (suponer esquina en X0 Y0 y sin giro)"));
        drillNominal_->setObjectName(QStringLiteral("taladrarSinBordes"));
        drillNominal_->setToolTip(QStringLiteral(
            "Sin «1a»: los fiduciales se taladran suponiendo la esquina inferior izquierda de la placa en X0 Y0 y sin giro. "
            "Quedan donde caigan respecto a la placa real (las secciones se alinean igual midiéndolos), pero después hay "
            "que medir también los fiduciales de la sección 1, sin mover la placa."));
        // Herramienta del taladrado: broca (Ø del fiducial) o fresa en hélice
        auto *fd = new QFormLayout;
        drillTool_ = new QComboBox;
        drillTool_->setObjectName(QStringLiteral("herramientaTaladro"));
        drillTool_->addItems({QStringLiteral("Broca (Ø del fiducial)"), QStringLiteral("Fresa (en hélice)")});
        drillDia_ = spin(0.3, 20, 3.175, 3);
        drillDia_->setObjectName(QStringLiteral("diametroHerramientaTaladro"));
        drillDia_->setToolTip(QStringLiteral("Diámetro de la fresa: menor que el de los fiduciales."));
        drillPitch_ = spin(0.05, 5, 0.5, 2);
        drillPitch_->setObjectName(QStringLiteral("pasoHelice"));
        drillPitch_->setToolTip(QStringLiteral("Cuánto baja la fresa en cada vuelta de la hélice (0,5 mm va bien en madera)."));
        drillFeed_ = spin(10, 5000, 300, 0, QStringLiteral(" mm/min"));
        drillFeed_->setObjectName(QStringLiteral("avanceHelice"));
        drillDepth_ = spin(0, 30, 0, 2);
        drillDepth_->setObjectName(QStringLiteral("profundidadFiduciales"));
        drillDepth_->setSpecialValueText(QStringLiteral("automática"));
        drillDepth_->setToolTip(QStringLiteral(
            "Profundidad del taladrado de los fiduciales. «automática» = lo que necesita la bola para tocar la pared («tocar la "
            "pared a» + su radio + 1 mm). Se avisa si queda menos de lo necesario o si atraviesa la placa."));
        connect(drillDepth_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            if (updating_)
                return;
            auto p = model_->sectionPlan();
            if (std::fabs(p.drillDepth - v) < 1e-9)
                return;
            p.drillDepth = v;
            model_->setSectionPlan(p);
            updateDrillInfo();
        });
        fd->addRow(QStringLiteral("Profundidad:"), drillDepth_);
        fd->addRow(QStringLiteral("Herramienta:"), drillTool_);
        fd->addRow(QStringLiteral("Ø de la fresa:"), drillDia_);
        fd->addRow(QStringLiteral("Paso por vuelta:"), drillPitch_);
        fd->addRow(QStringLiteral("Avance de la fresa:"), drillFeed_);
        drillInfo_ = note(QString());
        drillInfo_->setObjectName(QStringLiteral("infoTaladrado"));
        fd->addRow(QString(), drillInfo_);
        v->addLayout(fd);
        connect(drillTool_, &QComboBox::currentIndexChanged, this, &CalibrationPage::updateDrillInfo);
        for (QDoubleSpinBox *b : {drillDia_, drillPitch_, drillFeed_})
            connect(b, &QDoubleSpinBox::valueChanged, this, &CalibrationPage::updateDrillInfo);
        v->addWidget(bEdges);
        v->addWidget(drillNominal_);
        v->addWidget(bDrill);
        rehearsalInfo_ = note(QString());
        rehearsalInfo_->setObjectName(QStringLiteral("estadoEnsayo"));
        rehearsalInfo_->hide();
        v->addWidget(rehearsalInfo_);
        connect(model_, &ProjectModel::rehearsalChanged, this, [this] { updateRehearsalInfo(); });
        auto *row = new QHBoxLayout;
        row->addWidget(new QLabel(QStringLiteral("2. Sección:")));
        secChoice_ = new QComboBox;
        secChoice_->setObjectName(QStringLiteral("seccionDispositivo"));
        row->addWidget(secChoice_, 1);
        v->addLayout(row);
        // Medir desde un fiducial al que se acerca la sonda: no depende de dónde esté X0 Y0
        auto *probeNote = note(QStringLiteral(
            "<b>2a.</b> Acerque la sonda (moviéndola con los botones o el teclado) hasta tenerla sobre uno de los "
            "fiduciales, elija cuál y pulse «medir desde aquí». Después la máquina va a donde espera cada uno de los "
            "otros dos y se para: compruébelo en la vista ampliada, acerque la sonda si hace falta y confirme. No hace "
            "falta poner X0 Y0 en la esquina de la sección: el programa se lleva a donde esté la placa."));
        v->addWidget(probeNote);
        // Láser: el operador centra el haz del puntero en cada taladro fino y lo marca
        auto *laserNote = note(QStringLiteral(
            "<b>2a (láser).</b> Encienda el puntero, mueva el haz hasta el centro de uno de los taladros finos, elija cuál "
            "y pulse «marcar con el láser». Después la máquina lleva el haz (sin tocar Z) a donde espera cada uno de los "
            "otros dos: céntrelo si hace falta y confirme. La unión entre secciones no depende del desfase láser↔husillo: "
            "las marcas y el corte usan el mismo."));
        laserNote->setObjectName(QStringLiteral("notaMarcarLaser"));
        v->addWidget(laserNote);
        auto *rowF = new QHBoxLayout;
        fidHereLabel_ = new QLabel(QStringLiteral("La sonda está sobre"));
        rowF->addWidget(fidHereLabel_);
        secFid_ = new QComboBox;
        secFid_->setObjectName(QStringLiteral("fiducialDesdeAqui"));
        secFid_->addItems({QStringLiteral("F1"), QStringLiteral("F2"), QStringLiteral("F3")});
        rowF->addWidget(secFid_);
        auto *bHere = new QPushButton(QStringLiteral("medir desde aquí"));
        bHere->setObjectName(QStringLiteral("medirDesdeAqui"));
        connect(bHere, &QPushButton::clicked, this,
                [this] { startGuidedFiducials(sectionChoice(), secFid_->currentIndex()); });
        rowF->addWidget(bHere, 1);
        auto *bMark = new QPushButton(QStringLiteral("marcar con el láser"));
        bMark->setObjectName(QStringLiteral("marcarConLaser"));
        bMark->setToolTip(QStringLiteral("El haz del puntero está en el centro del fiducial elegido: se marca y la máquina "
                                         "lleva el haz al siguiente."));
        connect(bMark, &QPushButton::clicked, this, [this] { startLaserMarking(sectionChoice(), secFid_->currentIndex()); });
        rowF->addWidget(bMark, 1);
        calPointer_ = new QPushButton(QStringLiteral("Puntero"));
        calPointer_->setObjectName(QStringLiteral("punteroSecciones"));
        calPointer_->setCheckable(true);
        calPointer_->setToolTip(QStringLiteral("Enciende o apaga el puntero láser (potencia mínima visible; pasa la máquina a "
                                               "modo láser $32=1 si hace falta). Use gafas de protección."));
        connect(calPointer_, &QPushButton::toggled, this, [this](bool on) { emit laserPointerRequested(on); });
        rowF->addWidget(calPointer_);
        v->addLayout(rowF);
        probeOnly_ << probeNote << bHere;
        laserOnly_ << laserNote << bMark;
        // Guía: la máquina espera sobre el siguiente fiducial previsto
        guideBox_ = new QFrame;
        guideBox_->setObjectName(QStringLiteral("guiaFiducial"));
        guideBox_->setFrameShape(QFrame::StyledPanel);
        {
            auto *gv = new QVBoxLayout(guideBox_);
            gv->setContentsMargins(6, 4, 6, 4);
            guideText_ = note(QString());
            guideText_->setObjectName(QStringLiteral("guiaTexto"));
            guideConfirm_ = new QPushButton;
            guideConfirm_->setObjectName(QStringLiteral("confirmarFiducial"));
            theme::setRole(guideConfirm_, theme::Role::Primary);
            auto *gc = new QPushButton(QStringLiteral("Cancelar (sube a Z seguro)"));
            gc->setObjectName(QStringLiteral("cancelarGuia"));
            auto *gr = new QHBoxLayout;
            gr->addWidget(guideConfirm_, 1);
            gr->addWidget(gc);
            gv->addWidget(guideText_);
            gv->addLayout(gr);
            connect(guideConfirm_, &QPushButton::clicked, this, [this] {
                if (guide_.laser)
                    confirmLaserMark();
                else
                    confirmGuidedFiducial();
            });
            connect(gc, &QPushButton::clicked, this, &CalibrationPage::cancelGuidedFiducials);
        }
        guideBox_->hide();
        v->addWidget(guideBox_);
        auto *rowG = new QHBoxLayout;
        auto *bGo = new QPushButton(QStringLiteral("Ir al fiducial previsto"));
        bGo->setObjectName(QStringLiteral("irFiducialPrevisto"));
        bGo->setToolTip(QStringLiteral("Opcional: va a donde se espera el fiducial elegido (con el ajuste ya medido o, si no, "
                                       "con la esquina de la sección en X0 Y0). Si la placa se movió, acerque la sonda a mano."));
        connect(bGo, &QPushButton::clicked, this, [this] { goToSectionFiducial(sectionChoice(), secFid_->currentIndex()); });
        rowG->addWidget(bGo);
        auto *bFid = new QPushButton(QStringLiteral("Automático"));
        bFid->setObjectName(QStringLiteral("medirFiducialesSeccion"));
        bFid->setToolTip(QStringLiteral("Mide los tres donde los pone la colocación prevista: la esquina de la sección en X0 Y0 "
                                        "(útil en la primera sección). Si la sonda está a menos de 4 mm de uno, parte de ahí."));
        connect(bFid, &QPushButton::clicked, this, [this] { measureSectionFiducials(sectionChoice()); });
        rowG->addWidget(bFid);
        v->addLayout(rowG);
        probeOnly_ << bFid;
        auto *rowSW = new QWidget;
        auto *rowS = new QHBoxLayout(rowSW);
        rowS->setContentsMargins(0, 0, 0, 0);
        probeOnly_ << rowSW;
        rowS->addWidget(new QLabel(QStringLiteral("Buscar el agujero hasta")));
        secSearch_ = spin(0.5, 15, 3.0, 1);
        secSearch_->setObjectName(QStringLiteral("radioBusquedaSecciones"));
        secSearch_->setToolTip(QStringLiteral("Si al bajar toca la superficie, busca el agujero en anillos hasta esta distancia."));
        rowS->addWidget(secSearch_);
        rowS->addWidget(new QLabel(QStringLiteral("· tocar la pared a")));
        wallContact_ = spin(0.8, 5, 1.2, 1);
        wallContact_->setObjectName(QStringLiteral("contactoPared"));
        wallContact_->setSuffix(QStringLiteral(" mm bajo la superficie"));
        wallContact_->setToolTip(QStringLiteral(
            "Al medir un fiducial, el centro de la bola baja tanto bajo la superficie para tocar la pared (la punta baja esto + el "
            "radio de la bola). El taladrado de los fiduciales es de esto + el radio + 1 mm."));
        connect(wallContact_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            if (updating_)
                return;
            auto p = model_->sectionPlan();
            if (std::fabs(p.wallContact - v) < 1e-9)
                return;
            p.wallContact = v;
            model_->setSectionPlan(p);
            updateDrillInfo();
        });
        rowS->addWidget(wallContact_);
        rowS->addStretch();
        v->addWidget(rowSW);
        // Sin medir: la placa no se movió desde la última alineación
        useEdges_ = new QPushButton(QStringLiteral("La placa no se ha movido: usar la alineación de los bordes (1a)"));
        useEdges_->setObjectName(QStringLiteral("usarBordes1a"));
        useEdges_->setToolTip(QStringLiteral("Para las secciones que se cortan en la misma colocación que «1a» (la primera, o "
                                             "varias si caben): no hace falta medir los fiduciales."));
        connect(useEdges_, &QPushButton::clicked, this, [this] { useFirstEdgesAlignment(sectionChoice()); });
        reuseFit_ = new QPushButton(QStringLiteral("La placa no se ha movido: reutilizar la última alineación medida"));
        reuseFit_->setObjectName(QStringLiteral("reutilizarAlineacion"));
        reuseFit_->setToolTip(QStringLiteral("La de «1a» o la de la última medición de fiduciales (p. ej. para volver a cargar una "
                                             "sección interrumpida)."));
        connect(reuseFit_, &QPushButton::clicked, this, [this] { reuseLastAlignment(sectionChoice()); });
        v->addWidget(useEdges_);
        v->addWidget(reuseFit_);
        // Medida con la sección equivocada elegida: pasarla a la elegida (con deshacer)
        assignFit_ = new QPushButton;
        assignFit_->setObjectName(QStringLiteral("asignarMedicion"));
        assignFit_->setToolTip(QStringLiteral("Las medidas de los fiduciales son de la placa: valen para cualquier sección en esa "
                                              "colocación. La sección en la que se guardó vuelve a como estaba."));
        connect(assignFit_, &QPushButton::clicked, this, [this] { assignLastMeasurement(sectionChoice()); });
        undoAssign_ = new QPushButton(QStringLiteral("Deshacer la asignación"));
        undoAssign_->setObjectName(QStringLiteral("deshacerAsignacion"));
        connect(undoAssign_, &QPushButton::clicked, this, [this] { undoAssignMeasurement(); });
        v->addWidget(assignFit_);
        v->addWidget(undoAssign_);
        // Olvidar lo cortado o las mediciones (de esta sección o de todas)
        auto *forget = new QToolButton;
        forget->setObjectName(QStringLiteral("menuOlvidar"));
        forget->setText(QStringLiteral("Olvidar ▾"));
        forget->setPopupMode(QToolButton::InstantPopup);
        auto *fm = new QMenu(forget);
        fm->addAction(QStringLiteral("Lo cortado de esta sección…"), this, [this] { forgetCutHere(sectionChoice()); });
        fm->addAction(QStringLiteral("Lo cortado de todas las secciones…"), this, [this] { forgetCutHere(-1); });
        fm->addSeparator();
        fm->addAction(QStringLiteral("Las mediciones de esta sección…"), this, [this] { forgetMeasurementsHere(sectionChoice()); });
        fm->addAction(QStringLiteral("Todas las mediciones (también 1a y «taladrados»)…"), this, [this] { forgetMeasurementsHere(-1); });
        fm->addSeparator();
        fm->addAction(QStringLiteral("El desfase sonda↔fresa…"), this, [this] {
            if (popup::question(this, QStringLiteral("Olvidar el desfase"),
                                QStringLiteral("La sonda se dará por centrada en el husillo (desfase 0). ¿Seguir?"), true))
                saveProbeOffset(0, 0, QString());
        });
        fm->addAction(QStringLiteral("El desfase láser↔husillo…"), this, [this] {
            if (popup::question(this, QStringLiteral("Olvidar el desfase del láser"),
                                QStringLiteral("El láser se dará por centrado en el husillo (desfase 0, sin calibrar). ¿Seguir?"),
                                true))
                saveLaserOffset(0, 0, QString());
        });
        forget->setMenu(fm);
        v->addWidget(forget);
        probeOffsetInfo_ = note(QString());
        probeOffsetInfo_->setObjectName(QStringLiteral("desfaseSonda"));
        v->addWidget(probeOffsetInfo_);
        // Desfase láser↔husillo: un agujero fino taladrado con la broca y el haz centrado en él
        {
            auto *g = new QGroupBox(QStringLiteral("Desfase láser↔husillo"));
            g->setObjectName(QStringLiteral("grupoDesfaseLaser"));
            auto *gv = new QVBoxLayout(g);
            gv->addWidget(note(QStringLiteral(
                "El láser está desplazado del husillo. Para medirlo: <b>1.</b> Taladre un agujero fino con la broca y, sin "
                "mover X Y, pulse «La broca está en el agujero». <b>2.</b> Suba, encienda el puntero, centre el haz en ese "
                "agujero y pulse «El haz está en el agujero». También se calibra solo al marcar con el láser los fiduciales "
                "recién taladrados, sin mover la placa.")));
            auto *gr = new QHBoxLayout;
            auto *bHole = new QPushButton(QStringLiteral("1. La broca está en el agujero"));
            bHole->setObjectName(QStringLiteral("guardarAgujeroLaser"));
            connect(bHole, &QPushButton::clicked, this, [this] { storeLaserCalHole(); });
            laserCalBeam_ = new QPushButton(QStringLiteral("2. El haz está en el agujero"));
            laserCalBeam_->setObjectName(QStringLiteral("calcularDesfaseLaser"));
            laserCalBeam_->setEnabled(false);
            connect(laserCalBeam_, &QPushButton::clicked, this, [this] { finishLaserCalibration(); });
            gr->addWidget(bHole, 1);
            gr->addWidget(laserCalBeam_, 1);
            gv->addLayout(gr);
            laserOffsetInfo_ = note(QString());
            laserOffsetInfo_->setObjectName(QStringLiteral("desfaseLaser"));
            gv->addWidget(laserOffsetInfo_);
            v->addWidget(g);
        }
        auto *bRep = new QPushButton(QStringLiteral("Repetibilidad de la sonda (5 medidas del fiducial elegido)"));
        bRep->setObjectName(QStringLiteral("repetibilidadSonda"));
        bRep->setToolTip(QStringLiteral("Con la sonda sobre un fiducial: lo mide 5 veces sin mover nada y dice cuánto varía el "
                                        "centro (debería ser menos de 0,01 mm)."));
        connect(bRep, &QPushButton::clicked, this, [this] {
            double a, b;
            probeRepeatability(sectionChoice(), secFid_->currentIndex(), 5, a, b);
        });
        v->addWidget(bRep);
        probeOnly_ << bRep;
        includeDone_ = new QCheckBox(QStringLiteral("Incluir lo ya hecho (volver a cortar)"));
        includeDone_->setObjectName(QStringLiteral("incluirHecho"));
        includeDone_->setToolTip(QStringLiteral("Carga también los trozos que constan como cortados (p. ej. para repasar)."));
        v->addWidget(includeDone_);
        auto *bCut = new QPushButton(QStringLiteral("2b. Cargar el corte de la sección"));
        bCut->setObjectName(QStringLiteral("cortarSeccion"));
        connect(bCut, &QPushButton::clicked, this, [this] { emit cutSectionRequested(sectionChoice()); });
        v->addWidget(bCut);
        secFit_ = note(QString());
        secFit_->setObjectName(QStringLiteral("ajusteSeccion"));
        v->addWidget(secFit_);
        v->addStretch();
        sectionsTab_ = tabs->addTab(w, QStringLiteral("Secciones"));
        connect(secChoice_, &QComboBox::currentIndexChanged, this, [this] {
            if (!updating_)
                refreshSectionsTab();
        });
        connect(model_, &ProjectModel::sectionsChanged, this, &CalibrationPage::refreshSectionsTab);
        connect(secChoice_, &QComboBox::currentIndexChanged, this, [this] { emit overlayChanged(); });
        connect(tabs, &QTabWidget::currentChanged, this, [this] { emit overlayChanged(); });
    }
    right->addWidget(tabs, 1);
    result_ = note(QString());
    result_->setObjectName(QStringLiteral("resultadoCalibracion"));
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    right->addWidget(result_);
    // Vista previa de los puntos: contador, motivo si no se puede enviar y botones
    previewBox_ = new QFrame;
    previewBox_->setObjectName(QStringLiteral("vistaPreviaPuntos"));
    previewBox_->setFrameShape(QFrame::StyledPanel);
    {
        auto *pv = new QVBoxLayout(previewBox_);
        pv->setContentsMargins(8, 6, 8, 6);
        previewTitle_ = new QLabel;
        previewTitle_->setWordWrap(true);
        previewCount_ = new QLabel;
        previewCount_->setObjectName(QStringLiteral("puntosActivos"));
        previewWhy_ = note(QString());
        previewWhy_->setObjectName(QStringLiteral("motivoPuntos"));
        auto *hint = note(QStringLiteral("En el visualizador: clic izquierdo desactiva un punto y clic derecho lo reactiva "
                                         "(en 3D, el más cercano a la cámara). Activos en rojo; inactivos en gris con una cruz."));
        auto *cuts = new QPushButton(QStringLiteral("Desactivar los que caen en cortes"));
        cuts->setObjectName(QStringLiteral("desactivarEnCortes"));
        cuts->setToolTip(QStringLiteral("Desactiva los puntos que caen sobre lo que corta el G-code de esta cara (con el "
                                        "radio de la herramienta y el de la sonda de margen). Solo al pulsarlo."));
        auto *offCode = new QPushButton(QStringLiteral("Desactivar los que no están sobre el G-code"));
        offCode->setObjectName(QStringLiteral("desactivarFueraGcode"));
        offCode->setToolTip(QStringLiteral(
            "Desactiva de una vez los puntos lejos de cualquier tramo de corte (fresa bajo Z0; el láser no cuenta), a "
            "más del radio de la herramienta + el margen. Después comprueba que todos los cortes quedan dentro de la "
            "zona medida y, si no, reactiva los puntos mínimos. Solo al pulsarlo; se deshace con Edición → Deshacer o "
            "«Activar todos»."));
        nearMargin_ = spin(0, 200, 0, 1);
        nearMargin_->setObjectName(QStringLiteral("margenSobreGcode"));
        nearMargin_->setSpecialValueText(QStringLiteral("1 espaciado"));
        nearMargin_->setToolTip(QStringLiteral("Margen alrededor de los cortes (además del radio de la herramienta). «1 "
                                               "espaciado» = la separación de la rejilla."));
        auto *all = new QPushButton(QStringLiteral("Activar todos"));
        all->setObjectName(QStringLiteral("activarTodos"));
        previewSend_ = new QPushButton(icons::icon(QStringLiteral("send"), Qt::white), QStringLiteral("Enviar"));
        previewSend_->setObjectName(QStringLiteral("enviarPuntos"));
        theme::setRole(previewSend_, theme::Role::Primary);
        auto *cancel = new QPushButton(QStringLiteral("Cancelar"));
        cancel->setObjectName(QStringLiteral("cancelarPuntos"));
        auto *row = new QHBoxLayout;
        row->addWidget(previewSend_);
        row->addWidget(cancel);
        row->addStretch();
        auto *row2 = new QHBoxLayout;
        row2->addWidget(cuts);
        row2->addWidget(all);
        row2->addStretch();
        auto *row3 = new QHBoxLayout;
        row3->addWidget(offCode);
        row3->addWidget(new QLabel(QStringLiteral("margen:")));
        row3->addWidget(nearMargin_);
        row3->addStretch();
        pv->addWidget(previewTitle_);
        pv->addWidget(previewCount_);
        pv->addWidget(previewWhy_);
        pv->addWidget(hint);
        pv->addLayout(row2);
        pv->addLayout(row3);
        pv->addLayout(row);
        connect(previewSend_, &QPushButton::clicked, this, [this] { sendPreview(); });
        connect(cancel, &QPushButton::clicked, this, &CalibrationPage::cancelPreview);
        connect(cuts, &QPushButton::clicked, this, [this] {
            const int n = deactivatePointsInCuts();
            result_->setText(n ? QStringLiteral("Desactivados %1 puntos que caen en cortes del G-code.").arg(n)
                               : QStringLiteral("Ningún punto activo cae en los cortes del G-code de esta cara."));
        });
        connect(offCode, &QPushButton::clicked, this, [this] { deactivatePointsOffCode(); });
        connect(all, &QPushButton::clicked, this, [this] {
            setMask(preview_, std::vector<char>(previewPoints().size(), 1));
        });
    }
    previewBox_->hide();
    // Encima de las pestañas (no al final): al pulsar «Medir…» el panel con «Enviar» se ve sin desplazarse
    right->insertWidget(std::max(0, right->indexOf(tabs)), previewBox_);
    // Registro de la rutina: cada paso con su orden y la respuesta, mientras se mide
    routineLog_ = new QPlainTextEdit;
    routineLog_->setObjectName(QStringLiteral("registroRutina"));
    routineLog_->setReadOnly(true);
    routineLog_->setMaximumBlockCount(3000);
    routineLog_->setPlaceholderText(QStringLiteral("Registro de la rutina: pasos, órdenes y respuestas de la máquina."));
    routineLog_->setFixedHeight(110);
    {
        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        mono.setPointSizeF(std::max(7.0, font().pointSizeF() - 1));
        routineLog_->setFont(mono);
    }
    right->addWidget(routineLog_);

    // --- Conexiones ----------------------------------------------------------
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
    connect(model_, &ProjectModel::operationsChanged, this, [this] {
        // Modo Sender: el G-code siempre va en la cara superior; el mapa se mide y se aplica ahí
        if ((autoSide_ || model_->isStandardMode()) && sequenceSide() != sideValue_) {
            sideValue_ = sequenceSide();
            resetSimulatedBoard();
            refresh();
        }
        updateSideLabel();
    });
    connect(model_, &ProjectModel::placementChanged, this, [this] { updatePlan(); });
    connect(model_, &ProjectModel::calibrationChanged, this, [this] {
        if (!updating_)
            refresh();
    });
    connect(model_, &ProjectModel::boardChanged, this, &CalibrationPage::onWorkAreaChanged);
    // Modo Sender estándar: el material base hace de placa
    connect(model_, &ProjectModel::materialChanged, this, [this] {
        if (model_->isStandardMode())
            onWorkAreaChanged();
    });
    connect(model_, &ProjectModel::workModeChanged, this, [this] {
        applyWorkMode();
        onWorkAreaChanged();
    });

    connect(probe_, &QComboBox::currentIndexChanged, this, &CalibrationPage::updateRetreatInfo);
    applyWorkMode();
    syncProbes();
    refreshMachineInfo();
    resetSimulatedBoard();
    refresh();
    updateRetreatInfo();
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
    const double W = model_->workBoard().stockWidth, H = model_->workBoard().stockHeight;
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
    // Zona extrapolada del mapa de alturas (fuera de lo medido, dentro de la extensión): rayada
    if (cache_.heightMap.measured() && cache_.heightMap.effectiveExtension() > 0) {
        QPainterPath zone;
        zone.setFillRule(Qt::OddEvenFill);
        for (const auto &path : cache_.heightMap.extrapolatedZone()) {
            QPolygonF poly;
            for (const auto &q : path) {
                QPointF a;
                if (pt(q.x, q.y, a))
                    poly << a;
            }
            if (poly.size() > 2)
                zone.addPolygon(poly), zone.closeSubpath();
        }
        p.setPen(QPen(QColor(230, 150, 40, 200), 1, Qt::DashLine));
        p.setBrush(QBrush(QColor(230, 150, 40, 170), Qt::BDiagPattern));
        p.drawPath(zone);
    }
    // Rastro de la sonda en la última rutina y sus puntos: previstos (rojo), medidos (verde) y
    // fallidos (naranja); el punto donde falló, con una cruz
    if (trace_.trail.size() > 1) {
        QPolygonF line;
        for (const QPointF &a : trace_.trail) {
            QPointF q;
            if (pt(a.x(), a.y(), q))
                line << q;
        }
        p.setPen(QPen(QColor(120, 210, 255, 170), 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(line);
    }
    for (const auto &tp : trace_.points) {
        QPointF a;
        if (!pt(tp.x, tp.y, a))
            continue;
        const QColor col = tp.state == calib::PointState::Measured ? QColor(39, 174, 96)
                           : tp.state == calib::PointState::Failed ? QColor(230, 126, 34)
                                                                   : QColor(231, 76, 60);
        p.setPen(QPen(col.darker(140), 1));
        p.setBrush(col);
        p.drawEllipse(a, 3.2, 3.2);
    }
    if (trace_.failed) {
        QPointF a;
        if (pt(trace_.failAt.x(), trace_.failAt.y(), a)) {
            p.setPen(QPen(QColor(230, 126, 34), 2.2));
            p.setBrush(Qt::NoBrush);
            p.drawLine(a + QPointF(-8, -8), a + QPointF(8, 8));
            p.drawLine(a + QPointF(-8, 8), a + QPointF(8, -8));
            p.drawEllipse(a, 11, 11);
            p.drawText(a + QPointF(14, -10), QStringLiteral("falló aquí"));
        }
    }
    // Corte por secciones: dónde se esperan los fiduciales de la sección elegida (con su ajuste o,
    // sin él, con la esquina en X0 Y0)
    if (methods_ && sectionsTab_ >= 0 && methods_->currentIndex() == sectionsTab_ && model_->sectionPlan().enabled) {
        const int k = sectionChoice();
        const auto &plan = model_->sectionPlan();
        if (k >= 0 && k < static_cast<int>(plan.sections.size())) {
            const bool fitted = plan.sections[static_cast<size_t>(k)].fit.ok;
            for (int f = 0; f < static_cast<int>(plan.fiducials.size()); ++f) {
                const geo::Point q = predictedSectionFiducial(k, f);
                QPointF a;
                if (!pt(q.x, q.y, a))
                    continue;
                const QColor col(255, 120, 200);
                p.setPen(QPen(col, 1.4, fitted ? Qt::SolidLine : Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                circle(q.x, q.y, plan.fiducialDiameter / 2, 4.0);
                p.drawText(a + QPointF(8, -8), QStringLiteral("F%1 %2").arg(f + 1).arg(fitted ? QStringLiteral("(medido)")
                                                                                            : QStringLiteral("(previsto)")));
            }
        }
    }
    // Primera colocación: el tramo elegido de cada cara, en naranja
    if (preview_ == PreviewKind::FirstEdges) {
        const auto s = firstEdgeSettings();
        p.setPen(QPen(QColor(255, 150, 40), 3));
        for (int e : {2, 3}) {
            double a, b;
            calib::edgeRange(s, e, a, b);
            QPointF u, w;
            const bool ok = e == 2 ? pt(a, 0, u) && pt(b, 0, w) : pt(0, a, u) && pt(0, b, w);
            if (ok)
                p.drawLine(u, w);
        }
    }
    // Vista previa: los puntos que se medirán (rojo) y los desactivados (gris con una cruz)
    if (preview_ != PreviewKind::None) {
        const auto pts = previewPoints();
        const auto mask = previewMask();
        for (size_t k = 0; k < pts.size(); ++k) {
            QPointF a;
            if (!pt(pts[k].x, pts[k].y, a))
                continue;
            const bool on = k < mask.size() && mask[k];
            if (on) {
                p.setPen(QPen(QColor(120, 20, 20), 1));
                p.setBrush(QColor(231, 76, 60));
                p.drawEllipse(a, 5, 5);
            } else {
                p.setPen(QPen(QColor(150, 150, 150), 1.4));
                p.setBrush(QColor(90, 90, 90, 150));
                p.drawEllipse(a, 5, 5);
                p.drawLine(a + QPointF(-4, -4), a + QPointF(4, 4));
                p.drawLine(a + QPointF(-4, 4), a + QPointF(4, -4));
            }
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
    g.x0 = hcx_->value() - hw_->value() / 2;
    g.x1 = hcx_->value() + hw_->value() / 2;
    g.y0 = hcy_->value() - hh_->value() / 2;
    g.y1 = hcy_->value() + hh_->value() / 2;
    g.nx = hnx_->value();
    g.ny = hny_->value();
    return g;
}

void CalibrationPage::setHeightMapGrid(const calib::GridSpec &g)
{
    const bool u = updating_;
    updating_ = true;
    hcx_->setValue((g.x0 + g.x1) / 2);
    hcy_->setValue((g.y0 + g.y1) / 2);
    hw_->setValue(std::max(1.0, std::fabs(g.x1 - g.x0)));
    hh_->setValue(std::max(1.0, std::fabs(g.y1 - g.y0)));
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
    const auto T = board::machiningTransform(model_->workBoard(), side());
    const calib::Rigid2D *fit = currentFit();
    auto add = [&](const geo::Point &placed, double d) {
        geo::Point w = T.apply(placed);
        if (fit)
            w = fit->apply(w);   // posición real si la placa ya está alineada
        out.push_back({w.x, w.y, d / 2});
    };
    if (model_->isStandardMode())
        return out;   // sin taladros ni fiduciales de PCB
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

geo::BBox CalibrationPage::boardArea(double offset) const
{
    const auto &b = model_->workBoard();
    const calib::Rigid2D *fit = currentFit();
    geo::BBox bb;
    for (const auto &c : {geo::Point(0.0, 0.0), geo::Point(b.stockWidth, 0.0), geo::Point(b.stockWidth, b.stockHeight),
                          geo::Point(0.0, b.stockHeight)})
        bb.extend(fit ? fit->apply(c) : c);
    // Con la placa girada, la caja que la contiene se recorta lo que sobresale.
    // offset < 0: dentro del borde (la sonda no debe resbalar por el canto)
    const double rot = fit ? std::fabs(std::sin(fit->angleRad)) * std::max(b.stockWidth, b.stockHeight) : 0.0;
    const double inset = -offset + rot;
    geo::BBox r;
    r.extend(geo::Point(bb.minX + inset, bb.minY + inset));
    r.extend(geo::Point(bb.maxX - inset, bb.maxY - inset));
    return r;
}

void CalibrationPage::setWorkAreaOffset(double mm)
{
    hOffset_->setValue(mm);
}

double CalibrationPage::workAreaOffset() const
{
    return hOffset_->value();
}

namespace {
/// Rejilla para `area` con la misma separación entre puntos que `old`.
calib::GridSpec gridFor(const geo::BBox &area, const calib::GridSpec &old)
{
    const double sx = old.nx > 1 ? (old.x1 - old.x0) / (old.nx - 1) : 15, sy = old.ny > 1 ? (old.y1 - old.y0) / (old.ny - 1) : 15;
    calib::GridSpec g;
    g.x0 = area.minX, g.x1 = area.maxX;
    g.y0 = area.minY, g.y1 = area.maxY;
    g.nx = std::clamp(static_cast<int>(std::round((g.x1 - g.x0) / std::max(2.0, sx))) + 1, 2, 40);
    g.ny = std::clamp(static_cast<int>(std::round((g.y1 - g.y0) / std::max(2.0, sy))) + 1, 2, 40);
    return g;
}
} // namespace

void CalibrationPage::fitHeightMapToBoard()
{
    fitHeightMapToWorkArea(hOffset_->value());
}

void CalibrationPage::fitHeightMapToWorkArea(double offset)
{
    if (std::fabs(hOffset_->value() - offset) > 1e-9)
        hOffset_->setValue(offset);
    const calib::Rigid2D *fit = currentFit();
    const calib::GridSpec g = gridFor(boardArea(offset), heightMapGrid());
    setHeightMapGrid(g);
    result_->setText(QStringLiteral("Zona del mapa ajustada al área de trabajo%1 (desfase %2 mm): X %3 a %4, Y %5 a %6 mm "
                                    "(%7 × %8 puntos).%9%10")
                         .arg(fit ? QStringLiteral(" (posición real)") : QString())
                         .arg(num(offset, 1))
                         .arg(num(g.x0, 2), num(g.x1, 2), num(g.y0, 2), num(g.y1, 2))
                         .arg(g.nx)
                         .arg(g.ny)
                         .arg(offset > 0 ? QStringLiteral(" <span style='color:#d35400'>Sale del área de trabajo: los "
                                                          "puntos de fuera deben caer sobre material con cobre.</span>")
                                         : QString())
                         .arg(planConflicts_.empty() ? QString()
                                                     : QStringLiteral(" <span style='color:#d35400'>%1 punto(s) sobre un "
                                                                      "taladro.</span>")
                                                           .arg(planConflicts_.size())));
}

bool CalibrationPage::fitHeightMapToPcb()
{
    // El G-code mayor de la placa: el del contorneado final (corte pasante: vale para
    // las dos caras, cada una con su transformación)
    const auto T = board::machiningTransform(model_->workBoard(), side());
    geo::BBox b;
    QString source = QStringLiteral("el contorneado");
    if (model_->isStandardMode()) {
        // Modo estándar: lo que corta el programa ya colocado (coordenadas de trabajo)
        const StandardJob job = buildStandardJob(*model_, machine_);
        for (const auto &p : job.programs) {
            double x0, y0, x1, y1;
            if (p && gcode::feedBounds(*p, x0, y0, x1, y1)) {
                b.extend(geo::Point(x0, y0));
                b.extend(geo::Point(x1, y1));
            }
        }
        source = QStringLiteral("lo que corta el programa");
        if (!b.valid) {
            popup::info(this, QStringLiteral("Mapa de alturas"),
                        QStringLiteral("No hay programa G-code que corte: ábralo en Preparar → Programa G-code."));
            return false;
        }
    }
    for (const auto &op : model_->operations()) {
        if (model_->isStandardMode())
            break;
        if (!op.spec.enabled || op.spec.type != cam::OperationType::Contour || !op.result)
            continue;
        for (const auto &tp : op.result->toolpaths)
            for (const auto &c : tp.chains)
                for (const auto &q : c.pts)
                    b.extend(T.apply(geo::Point(q.x, q.y)));
    }
    if (!b.valid) {
        // Sin contorneado generado: el contorno de la placa más el radio de una fresa de contorno típica
        const auto in = buildCamContext(*model_, machine_, {});
        if (in.ctx.hasOutline) {
            const auto ob = geo::bounds(in.ctx.outlineRegion);
            for (const auto &c : {geo::Point(ob.minX - 1, ob.minY - 1), geo::Point(ob.maxX + 1, ob.maxY + 1)})
                b.extend(T.apply(c));
            source = QStringLiteral("el contorno de la placa (+1 mm)");
        }
    }
    if (!b.valid) {
        popup::info(this, QStringLiteral("Mapa de alturas"),
                    QStringLiteral("No hay contorno de placa ni contorneado: asigne la capa de contorno o genere la "
                                   "operación de contorneado."));
        return false;
    }
    // Posición real si la placa ya está alineada
    geo::BBox area = b;
    if (const calib::Rigid2D *fit = currentFit()) {
        area = geo::BBox{};
        for (const auto &c : {geo::Point(b.minX, b.minY), geo::Point(b.maxX, b.minY), geo::Point(b.maxX, b.maxY),
                              geo::Point(b.minX, b.maxY)})
            area.extend(fit->apply(c));
    }
    const calib::GridSpec g = gridFor(area, heightMapGrid());
    setHeightMapGrid(g);
    result_->setText((model_->isStandardMode()
                          ? QStringLiteral("Zona del mapa ajustada a %1: X %2 a %3, Y %4 a %5 mm (%6 × %7 puntos).%8")
                          : QStringLiteral("Zona del mapa ajustada al espacio de la PCB (%1): X %2 a %3, Y %4 a %5 mm "
                                           "(%6 × %7 puntos). Los fiduciales y el corte del área de trabajo quedan fuera.%8"))
                         .arg(source)
                         .arg(num(g.x0, 2), num(g.x1, 2), num(g.y0, 2), num(g.y1, 2))
                         .arg(g.nx)
                         .arg(g.ny)
                         .arg(planConflicts_.empty() ? QString()
                                                     : QStringLiteral(" <span style='color:#d35400'>%1 punto(s) sobre un "
                                                                      "taladro.</span>")
                                                           .arg(planConflicts_.size())));
    return true;
}

void CalibrationPage::editHeightMapArea(QWidget *parent)
{
    QDialog dlg(parent ? parent : this);
    dlg.setWindowTitle(QStringLiteral("Zona del mapa de alturas — cara %1")
                           .arg(side() == MachiningSide::Top ? QStringLiteral("superior") : QStringLiteral("inferior")));
    dlg.setObjectName(QStringLiteral("zonaMapaDialogo"));
    auto *v = new QVBoxLayout(&dlg);
    v->addWidget(note(QStringLiteral("La zona se define por su <b>centro</b> y su <b>tamaño</b>: para dejar fuera las "
                                     "orillas, reduzca el ancho o el alto. Se dibuja en la vista de Dispositivo.")));
    auto *f = new QFormLayout;
    auto *cx = spin(-500, 500, hcx_->value(), 2), *cy = spin(-500, 500, hcy_->value(), 2);
    auto *w = spin(1, 1000, hw_->value(), 2), *h = spin(1, 1000, hh_->value(), 2);
    auto *nx = ispin(2, 40, hnx_->value()), *ny = ispin(2, 40, hny_->value());
    auto *off = spin(-20, 30, hOffset_->value(), 1);
    cx->setObjectName(QStringLiteral("zonaCentroX"));
    w->setObjectName(QStringLiteral("zonaAncho"));
    auto *rc = new QHBoxLayout;
    rc->addWidget(cx);
    rc->addWidget(cy);
    auto *rs = new QHBoxLayout;
    rs->addWidget(w);
    rs->addWidget(new QLabel(QStringLiteral("×")));
    rs->addWidget(h);
    auto *rp = new QHBoxLayout;
    rp->addWidget(nx);
    rp->addWidget(new QLabel(QStringLiteral("×")));
    rp->addWidget(ny);
    f->addRow(QStringLiteral("Centro X, Y:"), rc);
    f->addRow(QStringLiteral("Ancho × alto:"), rs);
    f->addRow(QStringLiteral("Puntos:"), rp);
    v->addLayout(f);
    auto *ro = new QHBoxLayout;
    auto *bWork = new QPushButton(QStringLiteral("Ajustar al área de trabajo"));
    auto *bPcb = new QPushButton(QStringLiteral("Ajustar a espacio PCB"));
    bPcb->setObjectName(QStringLiteral("zonaAjustarPcb"));
    ro->addWidget(new QLabel(QStringLiteral("Desfase:")));
    ro->addWidget(off);
    ro->addWidget(bWork, 1);
    v->addLayout(ro);
    v->addWidget(bPcb);
    auto *warn = note(QStringLiteral("<span style='color:#d35400'>El mapa sale del área de trabajo: esos puntos deben "
                                     "caer sobre material con cobre.</span>"));
    warn->setVisible(off->value() > 0);
    v->addWidget(warn);
    auto *info = note(QString());
    v->addWidget(info);
    auto *close = new QPushButton(QStringLiteral("Listo"));
    close->setDefault(true);
    v->addWidget(close, 0, Qt::AlignRight);
    bool syncing = false;
    auto load = [&] {
        syncing = true;
        cx->setValue(hcx_->value());
        cy->setValue(hcy_->value());
        w->setValue(hw_->value());
        h->setValue(hh_->value());
        nx->setValue(hnx_->value());
        ny->setValue(hny_->value());
        syncing = false;
        info->setText(planConflicts_.empty() ? QString()
                                             : QStringLiteral("<span style='color:#d35400'>%1 punto(s) sobre un "
                                                              "taladro.</span>")
                                                   .arg(planConflicts_.size()));
    };
    auto store = [&] {
        if (syncing)
            return;
        calib::GridSpec g;
        g.x0 = cx->value() - w->value() / 2, g.x1 = cx->value() + w->value() / 2;
        g.y0 = cy->value() - h->value() / 2, g.y1 = cy->value() + h->value() / 2;
        g.nx = nx->value(), g.ny = ny->value();
        setHeightMapGrid(g);
        load();
    };
    for (auto *s : {cx, cy, w, h})
        connect(s, &QDoubleSpinBox::valueChanged, &dlg, store);
    for (auto *s : {nx, ny})
        connect(s, &QSpinBox::valueChanged, &dlg, store);
    connect(off, &QDoubleSpinBox::valueChanged, &dlg, [&](double d) { warn->setVisible(d > 0); });
    connect(bWork, &QPushButton::clicked, &dlg, [&] {
        fitHeightMapToWorkArea(off->value());
        load();
    });
    connect(bPcb, &QPushButton::clicked, &dlg, [&] {
        fitHeightMapToPcb();
        load();
    });
    connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
    load();
    if (popup::automaticAnswers())
        return;   // pruebas: sin ventana modal
    dlg.exec();
}

QPointF CalibrationPage::referencePoint(MachiningSide s) const
{
    const auto &h = model_->calibration().side(s).heightMap;
    if (h.measured())
        return {h.refX, h.refY};
    return {refX_->value(), refY_->value()};
}

void CalibrationPage::recoverHeightMap(const calib::HeightGrid &grid, MachiningSide s, const QString &date,
                                       const QString &probe)
{
    // Modo Sender: los programas se ejecutan en la cara superior; un mapa de la inferior no se aplicaría
    if (model_->isStandardMode())
        s = MachiningSide::Top;
    // El mapa actual de esa cara (si lo hay) ya está en el historial: se guardó al medirlo
    auto sc = model_->calibration().side(s);
    if (sc.heightMap.measured())
        HeightMapHistory::save(sc.heightMap, s, QFileInfo(model_->filePath()).fileName(),
                               QString::fromStdString(sc.heightMapProbe));
    sc.fiducials.resize(model_->calibration().fiducials.positions.size());
    sc.heightMap = grid;
    sc.heightMapDate = date.toStdString();
    sc.heightMapProbe = probe.toStdString();
    sc.heightMapRecovered = true;
    // Recuperado: no se sabe en qué colocación ni con qué cero XY se midió
    sc.heightMapSection = -1;
    sc.heightMapWcoKnown = false;
    updating_ = true;
    model_->setSideCalibration(s, sc);
    updating_ = false;
    if (s != sideValue_)
        setSide(s);
    refresh();
    result_->setText(QStringLiteral("Mapa de alturas recuperado del historial (%1, cara %2).")
                         .arg(date, s == MachiningSide::Top ? QStringLiteral("superior") : QStringLiteral("inferior")));
}

// ---------------------------------------------------------------------------
MachiningSide CalibrationPage::side() const
{
    return sideValue_;
}

MachiningSide CalibrationPage::sequenceSide() const
{
    if (model_->isStandardMode())
        return MachiningSide::Top;   // el G-code se ejecuta sobre la cara de arriba del material
    for (const auto &op : model_->operations())
        if (op.spec.enabled && !op.spec.isPause())
            return op.spec.side;
    const auto &b = model_->workBoard();
    return b.sides == board::Sides::Single && b.singleSidedCopper == board::CopperSide::Bottom ? MachiningSide::Bottom
                                                                                               : MachiningSide::Top;
}

void CalibrationPage::updateSideLabel()
{
    if (!sideLabel_)
        return;
    const bool top = sideValue_ == MachiningSide::Top;
    sideLabel_->setText(QStringLiteral("Cara: <b>%1</b> <span style='color:gray'>(%2)</span>")
                            .arg(top ? QStringLiteral("superior") : QStringLiteral("inferior"),
                                 model_->isStandardMode() ? QStringLiteral("la superficie del material")
                                 : autoSide_              ? QStringLiteral("la primera de la secuencia")
                                                          : QStringLiteral("la del archivo en curso")));
}

void CalibrationPage::setSide(MachiningSide s)
{
    autoSide_ = false;
    if (s != sideValue_) {
        sideValue_ = s;
        resetSimulatedBoard();
        refresh();
    }
    updateSideLabel();
}

void CalibrationPage::followSequence()
{
    autoSide_ = true;
    const MachiningSide s = sequenceSide();
    if (s != sideValue_) {
        sideValue_ = s;
        resetSimulatedBoard();
        refresh();
    }
    updateSideLabel();
}

void CalibrationPage::selectProbe(int index)
{
    machine_ = machineFn_();
    syncProbes();
    probe_->setCurrentIndex(index);
}

void CalibrationPage::onWorkAreaChanged()
{
    const auto b = model_->workBoard();
    // Solo si cambió de verdad el tamaño (no al deshacer otra cosa): si no, la zona del mapa y
    // sus puntos que eligió el operador se perderían
    const bool resized = std::fabs(b.stockWidth - lastBoardW_) > 1e-9 || std::fabs(b.stockHeight - lastBoardH_) > 1e-9
                         || std::fabs(b.thickness - lastBoardT_) > 1e-9;
    lastBoardW_ = b.stockWidth, lastBoardH_ = b.stockHeight, lastBoardT_ = b.thickness;
    // El tipo de material (y el modo) cambian la placa simulada: conduce o no
    const int kind = model_->isStandardMode() ? static_cast<int>(model_->material().type) : -1;
    const bool otherMaterial = kind != lastMaterialKind_;
    lastMaterialKind_ = kind;
    if (refCentered_)
        setReferenceCenter();
    if (resized) {
        eW_->setValue(b.stockWidth);
        eH_->setValue(b.stockHeight);
        hcx_->setValue(b.stockWidth / 2);
        hcy_->setValue(b.stockHeight / 2);
        hw_->setValue(std::max(1.0, b.stockWidth - 12));
        hh_->setValue(std::max(1.0, b.stockHeight - 12));
        hnx_->setValue(std::clamp(static_cast<int>(std::round(b.stockWidth / 15)) + 1, 2, 12));
        hny_->setValue(std::clamp(static_cast<int>(std::round(b.stockHeight / 15)) + 1, 2, 12));
    }
    syncProbes();   // el tipo de material decide qué sondas sirven
    if ((autoSide_ || model_->isStandardMode()) && sequenceSide() != sideValue_)
        sideValue_ = sequenceSide();   // al cambiar de modo, la cara también puede cambiar (Sender: siempre la superior)
    updateSideLabel();
    if (resized || otherMaterial)
        resetSimulatedBoard();
    refresh();
}

void CalibrationPage::applyWorkMode()
{
    const bool standard = model_->isStandardMode();
    if (methods_ && sectionsTab_ >= 0) {
        methods_->setTabVisible(sectionsTab_, standard);   // el corte por secciones es del modo estándar
        if (!standard && methods_->currentIndex() == sectionsTab_)
            methods_->setCurrentIndex(0);
    }
    if (methods_ && fiducialTab_ >= 0) {
        methods_->setTabVisible(fiducialTab_, !standard);   // los fiduciales son de la PCB
        if (standard && methods_->currentIndex() == fiducialTab_)
            methods_->setCurrentIndex(0);
    }
    if (fitPcbButton_) {
        fitPcbButton_->setText(standard ? QStringLiteral("Ajustar a lo que corta el programa")
                                        : QStringLiteral("Ajustar a espacio PCB"));
        fitPcbButton_->setToolTip(standard ? QStringLiteral("La zona cubre lo que corta el programa G-code (ya colocado en el "
                                                            "material), sin los desplazamientos en vacío")
                                           : QStringLiteral("La zona cubre solo la placa final: el G-code del contorneado (el "
                                                            "mayor de la placa), sin los fiduciales ni el corte del área de trabajo"));
    }
    auto relabel = [](QWidget *field, const QString &text) {
        if (!field || !field->parentWidget())
            return;
        for (auto *f : field->parentWidget()->findChildren<QFormLayout *>())
            if (auto *l = qobject_cast<QLabel *>(f->labelForField(field)))
                l->setText(text);
    };
    relabel(eW_, standard ? QStringLiteral("Ancho del material:") : QStringLiteral("Ancho de la placa:"));
    relabel(eH_, standard ? QStringLiteral("Largo del material:") : QStringLiteral("Alto de la placa:"));
    if (heightNote_)
        heightNote_->setText(standard
                                 ? QStringLiteral("La sonda toca la superficie del material en una rejilla de puntos y se guarda "
                                                  "la altura de cada uno. Primero mide el <b>punto de referencia</b> (por defecto, "
                                                  "el centro del material): con la <b>3D</b> (cualquier material), fije después el "
                                                  "cero Z de la herramienta en ese punto; con la de <b>continuidad</b> (solo metal) "
                                                  "la propia herramienta es la sonda y el cero Z se fija ahí.<br>"
                                                  "La corrección se activa en la pestaña <b>Correcciones</b>.")
                                 : QStringLiteral("La sonda toca el cobre en una rejilla de puntos y se guarda la altura de cada "
                                                  "uno. Primero mide el <b>punto de referencia</b> (por defecto, el centro de la "
                                                  "placa): con la sonda de <b>continuidad</b> la propia herramienta es la sonda y "
                                                  "el cero Z se fija ahí; con la <b>3D</b>, fije después el cero Z de la "
                                                  "herramienta en ese punto.<br>"
                                                  "La corrección se activa en la pestaña <b>Correcciones</b>."));
    updateSideLabel();
    if (edgesNote_)
        edgesNote_->setText(standard
                                ? QStringLiteral("La sonda 3D busca el <b>borde superior</b> y el <b>derecho</b> del material "
                                                 "(sondea en Z avanzando hasta que ya no hay material, baja junto al canto y lo "
                                                 "toca en horizontal) en varios puntos, lejos de las esquinas (sujeciones). Con "
                                                 "las dos rectas calcula el giro y la esquina, y el programa se corrige para "
                                                 "seguir al material real. Con «Medir los cuatro bordes» mide también el inferior "
                                                 "y el izquierdo, centra el trabajo entre los bordes opuestos y obtiene el tamaño "
                                                 "real del material.")
                                : QStringLiteral("Sin fiduciales: la sonda 3D busca el <b>borde superior</b> y el <b>derecho</b> "
                                                 "de la placa (sondea en Z avanzando hasta que ya no hay placa, baja junto al canto "
                                                 "y lo toca en horizontal) en varios puntos, por el centro de cada borde y lejos de "
                                                 "las esquinas (sujeciones). Con las dos rectas calcula el giro, la esquina y el "
                                                 "centro. Supone una placa rectangular de las medidas indicadas. Con «Medir los "
                                                 "cuatro bordes» mide también el inferior y el izquierdo y centra el diseño entre "
                                                 "los bordes opuestos (más preciso en doble cara)."));
    syncProbes();
}

void CalibrationPage::syncProbes()
{
    // Modo estándar: un material que no conduce (madera, plástico) solo admite la sonda 3D
    const bool standard = model_->isStandardMode();
    const auto use = board::probesFor(model_->material().type);
    auto allowed = [&](const machine::ProbeConfig &p) {
        return !standard || !p.requiresConductiveTarget() || use.continuity;
    };
    QStringList names;
    for (const auto &p : machine_.probes)
        names << QString::fromStdString(p.name) + (p.enabled ? QString() : QStringLiteral(" (no disponible)"))
                     + (allowed(p) ? QString()
                                   : QStringLiteral(" (no sirve: %1 no conduce)")
                                         .arg(QString::fromUtf8(board::materialTypeName(model_->material().type)).toLower()));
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
    // Las sondas que no sirven con el material no se pueden elegir
    if (auto *m = qobject_cast<QStandardItemModel *>(probe_->model()))
        for (int i = 0; i < static_cast<int>(machine_.probes.size()) && i < m->rowCount(); ++i)
            m->item(i)->setEnabled(allowed(machine_.probes[static_cast<size_t>(i)]));
    if (idx >= 0 && idx < static_cast<int>(machine_.probes.size()) && !allowed(machine_.probes[static_cast<size_t>(idx)])) {
        idx = -1;
        for (int i = 0; i < static_cast<int>(machine_.probes.size()); ++i)
            if (allowed(machine_.probes[static_cast<size_t>(i)]) && machine_.probes[static_cast<size_t>(i)].enabled) {
                idx = i;
                break;
            }
    }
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
    if (i < 0 || i >= static_cast<int>(machine_.probes.size()))
        return nullptr;
    const auto &p = machine_.probes[static_cast<size_t>(i)];
    // Modo estándar: la sonda de continuidad no detecta un material que no conduce
    if (model_->isStandardMode() && p.requiresConductiveTarget() && !board::probesFor(model_->material().type).continuity)
        return nullptr;
    return &p;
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
    return calib::nominalFiducials(model_->calibration().fiducials, model_->workBoard(), side());
}

calib::RoutineContext CalibrationPage::context()
{
    calib::RoutineContext c;
    c.probe = probe() ? *probe() : machine::defaultContinuityProbe();
    c.boardThickness = model_->workBoard().thickness;
    c.surfaceSearch = surfSearch_ ? surfSearch_->value() : 40.0;
    beginTrace();
    c.point = [this](int index, calib::PointState st, double x, double y) {
        if (index < 0)
            return;
        if (static_cast<size_t>(index) >= trace_.points.size())
            trace_.points.resize(static_cast<size_t>(index) + 1);
        trace_.points[static_cast<size_t>(index)] = {x, y, st};
        emit overlayChanged();
    };
    c.command = [this](const std::string &step, const std::string &line, const std::string &reply, bool ok) {
        const QString r = QString::fromStdString(reply).simplified();
        appendRoutineLog(QStringLiteral("%1%2  →  %3%4")
                             .arg(step.empty() ? QString() : QString::fromStdString(step) + QStringLiteral(" · "),
                                  QString::fromStdString(line), r, ok ? QString() : QStringLiteral("   ✗")));
    };
    return c;
}

void CalibrationPage::beginTrace()
{
    trace_ = ProbeTrace{};
    trace_.active = true;
    routineLog_->clear();
    QObject::disconnect(traceConn_);
    if (link_) {
        const QVector3D p = link_->workPosition();
        trace_.trail << QPointF(p.x(), p.y());
        // Rastro de la sonda: la posición mientras se mueve (con la máquina simulada en el
        // tiempo, también las intermedias)
        traceConn_ = connect(link_, &MachineLink::positionChanged, this, [this] {
            if (!trace_.active)
                return;
            const QVector3D q = link_->workPosition();
            const QPointF a(q.x(), q.y());
            if (trace_.trail.isEmpty() || QLineF(trace_.trail.back(), a).length() > 0.05) {
                trace_.trail << a;
                emit overlayChanged();
            }
        });
    }
}

void CalibrationPage::endTrace(bool ok)
{
    if (!trace_.active)
        return;
    trace_.active = false;
    QObject::disconnect(traceConn_);
    if (!ok && link_) {
        // La vista se queda donde falló (la máquina no se mueve de ahí)
        const QVector3D q = link_->workPosition();
        trace_.failed = true;
        trace_.failAt = QPointF(q.x(), q.y());
        emit failureAt(q.x(), q.y(), q.z());
    }
    emit overlayChanged();
}

calib::EdgeSettings CalibrationPage::edgeSettingsFromUi() const
{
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
    s.maxAngleDeg = eAngle_->value();
    s.retract = eRetract_->value();
    s.allEdges = eAll_->isChecked();
    s.active = edgeMask();
    return s;
}

std::vector<char> CalibrationPage::heightMapMask() const
{
    const auto g = heightMapGrid();
    return sideData().heightSelection.mask(g.nx, g.ny, g.nx * g.ny);
}

std::vector<char> CalibrationPage::edgeMask() const
{
    const int n = ePts_->value(), edges = eAll_->isChecked() ? 4 : 2;
    return sideData().edgeSelection.mask(n, edges, n * edges);
}

void CalibrationPage::setMask(PreviewKind k, const std::vector<char> &mask)
{
    auto sc = sideData();
    if (k == PreviewKind::HeightMap) {
        const auto g = heightMapGrid();
        sc.heightSelection = calib::PointSelection::fromMask(g.nx, g.ny, mask);
    } else if (k == PreviewKind::Edges) {
        sc.edgeSelection = calib::PointSelection::fromMask(ePts_->value(), eAll_->isChecked() ? 4 : 2, mask);
    } else if (k == PreviewKind::FirstEdges) {
        // Del plan de secciones (no de la cara)
        auto plan = model_->sectionPlan();
        const auto s = firstEdgeSettings();
        plan.firstEdgeSelection = calib::PointSelection::fromMask(calib::edgePointCount(s, 2), calib::edgePointCount(s, 3), mask);
        model_->setSectionPlan(plan);
        updatePreviewPanel();
        emit overlayChanged();
        return;
    } else {
        return;
    }
    commit(sc);   // se guarda con el proyecto (y se puede deshacer)
    updatePreviewPanel();
    emit overlayChanged();
}

calib::EdgeSettings CalibrationPage::firstEdgeSettings() const
{
    calib::EdgeSettings s = edgeSettingsFromUi();
    const auto m = machineFn_();
    const auto &plan = model_->sectionPlan();
    s.bottomLeft = true;
    s.allEdges = false;
    s.cornerX = s.cornerY = 0;
    // Solo lo que alcanza la máquina desde esta colocación
    s.width = std::min(model_->material().width, m.travelX - 10);
    s.height = std::min(model_->material().height, m.travelY - 10);
    s.spans[2] = {plan.firstBottom.from, plan.firstBottom.to > 0 ? plan.firstBottom.to : s.width, plan.firstBottom.points};
    s.spans[3] = {plan.firstLeft.from, plan.firstLeft.to > 0 ? plan.firstLeft.to : s.height, plan.firstLeft.points};
    const int nb = calib::edgePointCount(s, 2), nl = calib::edgePointCount(s, 3);
    s.active = plan.firstEdgeSelection.mask(nb, nl, nb + nl);
    return s;
}

void CalibrationPage::applyFirstSpans()
{
    auto plan = model_->sectionPlan();
    plan.firstBottom = {fbFrom_->value(), fbTo_->value(), fbPts_->value()};
    plan.firstLeft = {flFrom_->value(), flTo_->value(), flPts_->value()};
    model_->setSectionPlan(plan);
    updatePreviewPanel();
    emit overlayChanged();
}

void CalibrationPage::previewFirstEdges()
{
    if (!model_->sectionPlan().enabled) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Active antes el corte por secciones en Preparar."));
        return;
    }
    startPreview(PreviewKind::FirstEdges);
}

std::vector<geo::Point> CalibrationPage::previewPoints() const
{
    std::vector<geo::Point> out;
    if (preview_ == PreviewKind::HeightMap) {
        const auto g = heightMapGrid();
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i)
                out.push_back({g.px(i), g.py(j)});
    } else if (preview_ == PreviewKind::Edges) {
        out = calib::edgePlanPoints(edgeSettingsFromUi());
    } else if (preview_ == PreviewKind::FirstEdges) {
        out = calib::edgePlanPoints(firstEdgeSettings());
    }
    return out;
}

std::vector<char> CalibrationPage::previewMask() const
{
    if (preview_ == PreviewKind::FirstEdges)
        return firstEdgeSettings().active;
    return preview_ == PreviewKind::HeightMap ? heightMapMask() : preview_ == PreviewKind::Edges ? edgeMask()
                                                                                                   : std::vector<char>{};
}

QString CalibrationPage::previewProblem() const
{
    if (preview_ == PreviewKind::HeightMap)
        return QString::fromStdString(calib::heightSelectionProblem(heightMapGrid(), heightMapMask()));
    if (preview_ == PreviewKind::Edges)
        return QString::fromStdString(calib::edgeSelectionProblem(edgeSettingsFromUi()));
    if (preview_ == PreviewKind::FirstEdges)
        return QString::fromStdString(calib::edgeSelectionProblem(firstEdgeSettings()));
    return {};
}

void CalibrationPage::startPreview(PreviewKind k)
{
    preview_ = k;
    previewTitle_->setText(k == PreviewKind::HeightMap ? QStringLiteral("<b>Mapa de alturas: puntos que se medirán</b>")
                           : k == PreviewKind::FirstEdges
                               ? QStringLiteral("<b>Primera colocación: bordes inferior e izquierdo</b> (solo en el tramo "
                                                "elegido de cada cara, marcado en naranja: desactive los que caigan sobre una "
                                                "sujeción; al menos 2 por cara)")
                               : QStringLiteral("<b>Bordes: puntos que se medirán</b> (todo el borde, también cerca de "
                                                "las esquinas: desactive los que caigan sobre una sujeción)"));
    previewBox_->show();
    updatePreviewPanel();
    emit overlayChanged();
    // El panel con «Enviar» queda debajo de las pestañas: en la pestaña Calibración del CNC (con
    // desplazamiento) podía quedar fuera de la vista y parecer que el botón no hacía nada. Se hace
    // sitio para él y se desplaza hasta que se vea
    result_->setText(k == PreviewKind::HeightMap
                         ? QStringLiteral("Revise los puntos en el visualizador y pulse «Enviar» (panel «Mapa de alturas: puntos "
                                          "que se medirán», abajo) para empezar la medición.")
                         : QStringLiteral("Revise los puntos en el visualizador y pulse «Enviar» (abajo) para empezar la medición."));
    if (minimumHeight() > 0 && minimumHeight() < sizeHint().height())
        setMinimumHeight(sizeHint().height());
    QTimer::singleShot(0, this, [this] {
        for (QWidget *p = parentWidget(); p; p = p->parentWidget())
            if (auto *sa = qobject_cast<QScrollArea *>(p)) {
                sa->ensureWidgetVisible(previewSend_, 20, 40);
                break;
            }
        if (previewSend_->isEnabled())
            previewSend_->setFocus();
    });
}

void CalibrationPage::previewHeightMap()
{
    startPreview(PreviewKind::HeightMap);
}

void CalibrationPage::previewEdges()
{
    startPreview(PreviewKind::Edges);
}

void CalibrationPage::cancelPreview()
{
    preview_ = PreviewKind::None;
    previewBox_->hide();
    emit overlayChanged();
}

bool CalibrationPage::sendPreview()
{
    const PreviewKind k = preview_;
    if (k == PreviewKind::None)
        return false;
    const QString why = previewProblem();
    if (!why.isEmpty()) {
        popup::warning(this, QStringLiteral("Puntos de la medición"), why);
        return false;
    }
    cancelPreview();
    if (k == PreviewKind::FirstEdges)
        return measureFirstEdges();
    return k == PreviewKind::HeightMap ? measureHeightMap() : measureEdges();
}

void CalibrationPage::updatePreviewPanel()
{
    if (preview_ == PreviewKind::None)
        return;
    const auto mask = previewMask();
    const int on = static_cast<int>(std::count(mask.begin(), mask.end(), 1));
    previewCount_->setText(QStringLiteral("<b>%1 de %2 activos</b>").arg(on).arg(mask.size()));
    const QString why = previewProblem();
    previewWhy_->setText(why.isEmpty() ? QString()
                                       : QStringLiteral("<span style='color:#c0392b'>No se puede enviar: %1.</span>")
                                             .arg(why.toHtmlEscaped()));
    previewWhy_->setVisible(!why.isEmpty());
    previewSend_->setEnabled(why.isEmpty());
}

void CalibrationPage::setPreviewPointActive(int index, bool on)
{
    auto mask = previewMask();
    if (index < 0 || index >= static_cast<int>(mask.size()) || (mask[static_cast<size_t>(index)] != 0) == on)
        return;
    mask[static_cast<size_t>(index)] = on ? 1 : 0;
    setMask(preview_, mask);
}

bool CalibrationPage::previewClick(const QPointF &pos, bool activate, const ScreenFn &toScreen, const DepthFn &depth)
{
    if (preview_ == PreviewKind::None)
        return false;
    const auto pts = previewPoints();
    constexpr double kPickPx = 12;
    int best = -1;
    double bestKey = 1e300;
    for (size_t k = 0; k < pts.size(); ++k) {
        QPointF s;
        if (!toScreen(pts[k].x, pts[k].y, 0.0, s))
            continue;
        const double d = QLineF(s, pos).length();
        if (d > kPickPx)
            continue;
        // En 3D, de los que hay bajo el cursor, el más cercano a la cámara; en planta, al cursor
        const double dc = depth ? depth(pts[k].x, pts[k].y, 0.0) : 0.0;
        const double key = dc > 0 ? dc : d;
        if (key < bestKey)
            bestKey = key, best = static_cast<int>(k);
    }
    if (best < 0)
        return false;
    setPreviewPointActive(best, activate);
    return true;
}

std::vector<calib::CutSegment> CalibrationPage::cutSegmentsOfSide()
{
    machine_ = machineFn_();
    // Lo que corta el G-code de esta cara (trabajo), con el radio de su herramienta
    std::vector<calib::CutSegment> segs;
    const auto post = buildGcode(*model_, machine_, QStringLiteral("calibracion"));
    for (const auto &f : post.files) {
        if (!model_->isStandardMode() && f.side != side())
            continue;
        if (f.hasTool && f.tool.type == tools::ToolType::Laser)
            continue;   // el láser no retira material donde apoya la sonda
        const auto prog = gcode::parseProgram(f.text, gcode::MotionLimits{});
        for (const auto &mv : prog.moves) {
            if (mv.kind == gcode::MoveKind::Rapid || std::min(mv.from.z, mv.to.z) >= -0.01)
                continue;
            double d = f.hasTool ? f.tool.diameter : 3.175;
            for (const auto &tl : f.toolsByLine)
                if (tl.first <= mv.line)
                    d = tl.second.diameter;
            segs.push_back(calib::CutSegment{mv.from.x, mv.from.y, mv.to.x, mv.to.y, d / 2});
        }
    }
    return segs;
}

int CalibrationPage::deactivatePointsOffCode()
{
    if (preview_ != PreviewKind::HeightMap)
        return 0;
    const auto segs = cutSegmentsOfSide();
    if (segs.empty()) {
        result_->setText(QStringLiteral("No hay cortes con fresa en el G-code de esta cara: no se desactiva nada."));
        return 0;
    }
    const calib::GridSpec g = heightMapGrid();
    const double spacing = std::max(g.nx > 1 ? (g.x1 - g.x0) / (g.nx - 1) : 0.0, g.ny > 1 ? (g.y1 - g.y0) / (g.ny - 1) : 0.0);
    const double margin = nearMargin_ && nearMargin_->value() > 0 ? nearMargin_->value() : spacing;
    auto mask = previewMask();
    const auto before = mask;
    // Los que están apagados por caer en un corte siguen apagados (compatible con «Desactivar los
    // que caen en cortes»)
    const auto *pr = probe();
    const double probeR = pr ? std::max(0.0, pr->tipDiameter / 2) : 0.0;
    std::vector<char> keepOff(mask.size(), 0);
    for (int j = 0; j < g.ny; ++j)
        for (int i = 0; i < g.nx; ++i) {
            const size_t k = static_cast<size_t>(j) * g.nx + i;
            if (k >= mask.size() || mask[k])
                continue;
            for (const auto &s : segs)
                if (calib::distanceToSegment(s, g.px(i), g.py(j)) < s.r + probeR) {
                    keepOff[k] = 1;
                    break;
                }
        }
    const auto r = calib::keepPointsNearCuts(g, mask, segs, margin, keepOff);
    if (mask != before)
        setMask(preview_, mask);   // con deshacer (Edición → Deshacer) y se guarda con el proyecto
    QString text = QStringLiteral("Desactivados %1 puntos lejos de los cortes del G-code (margen %2 mm + radio de la "
                                  "herramienta).")
                       .arg(r.deactivated)
                       .arg(num(margin, 1));
    if (r.reactivated)
        text += QStringLiteral(" Activados %1 para que todos los cortes queden dentro de lo medido.").arg(r.reactivated);
    if (!r.uncovered.empty())
        text += QStringLiteral(" <span style='color:#b9770e'>%1 extremos de cortes quedan fuera de la rejilla (X %2, Y %3…): "
                               "amplíe la zona del mapa.</span>")
                    .arg(r.uncovered.size())
                    .arg(num(r.uncovered.front().x), num(r.uncovered.front().y));
    result_->setText(text);
    return r.deactivated;
}

int CalibrationPage::deactivatePointsInCuts()
{
    if (preview_ == PreviewKind::None)
        return 0;
    const auto segs = cutSegmentsOfSide();
    const auto *pr = probe();
    const double probeR = pr ? std::max(0.0, pr->tipDiameter / 2) : 0.0;
    const auto pts = previewPoints();
    auto mask = previewMask();
    int changed = 0;
    for (size_t k = 0; k < pts.size(); ++k) {
        if (!mask[k])
            continue;
        const double x = pts[k].x, y = pts[k].y;
        for (const auto &s : segs) {
            const double m = s.r + probeR;
            if (x < std::min(s.ax, s.bx) - m || x > std::max(s.ax, s.bx) + m || y < std::min(s.ay, s.by) - m
                || y > std::max(s.ay, s.by) + m)
                continue;
            const double vx = s.bx - s.ax, vy = s.by - s.ay, L2 = vx * vx + vy * vy;
            const double t = L2 > 0 ? std::clamp(((x - s.ax) * vx + (y - s.ay) * vy) / L2, 0.0, 1.0) : 0.0;
            if (std::hypot(x - (s.ax + vx * t), y - (s.ay + vy * t)) < m) {
                mask[k] = 0;
                ++changed;
                break;
            }
        }
    }
    if (changed)
        setMask(preview_, mask);
    return changed;
}

void CalibrationPage::updateExtendInfo()
{
    if (!hExtendInfo_)
        return;
    const auto &h = sideData().heightMap;
    double limit;
    if (h.measured()) {
        limit = h.maxExtension();
    } else {
        const auto g = heightMapGrid();
        limit = std::max(0.0, std::min(20.0, 0.25 * std::min(g.x1 - g.x0, g.y1 - g.y0)));
    }
    const double v = hExtend_->value();
    if (v <= 0) {
        hExtendInfo_->setText(QStringLiteral("Sin extender: fuera de lo medido se usa la altura del borde (como mucho %1 mm).")
                                  .arg(num(limit, 1)));
        return;
    }
    QString t = QStringLiteral("Zona extrapolada (rayada): hasta %1 mm fuera de lo medido.").arg(num(std::min(v, limit), 1));
    if (v > limit + 1e-9)
        t += QStringLiteral(" <span style='color:#b9770e'>Se limita a %1 mm (20 mm o el 25 % del lado menor de lo "
                            "medido).</span>")
                 .arg(num(limit, 1));
    if (h.measured())
        t += h.surfaceFit().quadratic ? QStringLiteral(" Ajuste: cuadrática.") : QStringLiteral(" Ajuste: plano.");
    hExtendInfo_->setText(t);
}

void CalibrationPage::appendRoutineLog(const QString &line)
{
    routineLog_->appendPlainText(line);
}

QString CalibrationPage::routineLog() const
{
    return routineLog_->toPlainText();
}

double CalibrationPage::edgeRetreatNeeded() const
{
    // (redondeado hacia arriba a 0,01 mm, lo que admite el campo)
    calib::EdgeSettings s;
    s.width = eW_->value();
    s.height = eH_->value();
    s.cornerClearance = eCorner_->value();
    s.maxAngleDeg = eAngle_->value();
    const auto *p = probe();
    return std::ceil(calib::edgeRequiredRetreat(s, p ? p->tipDiameter / 2 : 1.0) * 100 - 1e-6) / 100;
}

void CalibrationPage::updateRetreatInfo()
{
    if (!eRetreatInfo_ || !eAngle_)
        return;
    const double need = edgeRetreatNeeded();
    const double used = eRetreat_->value() > 0 ? eRetreat_->value() : need;
    eRetreatInfo_->setText(eRetreat_->value() > 0 && eRetreat_->value() + 1e-9 < need
                               ? QStringLiteral("<span style='color:#c0392b'>La retirada (%1 mm) es menor que el mínimo "
                                                "necesario: %2 mm (radio de la sonda + desviación esperada + 2 mm).</span>")
                                     .arg(num(used, 2), num(need, 2))
                               : QStringLiteral("Se bajará a %1 mm del canto (mínimo %2 mm: radio de la sonda + desviación "
                                                "esperada + 2 mm).")
                                     .arg(num(used, 2), num(need, 2)));
}

bool CalibrationPage::send(const std::string &line)
{
    LinkGrblIO io(link_);
    const calib::GrblReply r = io.send(line);
    emit logText(QStringLiteral("> %1\n< %2").arg(QString::fromStdString(line), QString::fromStdString(r.text)));
    appendRoutineLog(QStringLiteral("%1  →  %2%3")
                         .arg(QString::fromStdString(line), QString::fromStdString(r.text).simplified(),
                              r.ok ? QString() : QStringLiteral("   ✗")));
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
    // Solo sube (nunca baja): sobre la última superficie medida si se conoce y, si no, a la altura
    // segura sobre el cero Z
    const QVector3D p = link_->workPosition();
    double safe = std::max(machine_.safeZ, 3.0) + (probe() && probe()->type == machine::ProbeType::Mechanical3D
                                                       ? std::max(0.0, probe()->zOffset)
                                                       : 0.0);
    if (surfaceKnown_)
        safe = std::max(safe, surfaceWorkZ() + std::max(machine_.safeZ, 3.0));
    if (p.z() < safe && !send("G90 G0 Z" + gcode::formatNumber(safe, 3)))
        return;
    send("G90 G0 X" + gcode::formatNumber(x, 4) + " Y" + gcode::formatNumber(y, 4));
}

void CalibrationPage::noteSurface(const calib::RoutineResult &r)
{
    if (!r.surfaceMeasured || !surfaceInfo_)
        return;
    // En coordenadas de máquina: sigue valiendo aunque después se cambie el cero Z
    surfaceKnown_ = true;
    surfaceMachineZ_ = r.surfaceZ + link_->workOffset().z();
    surfaceInfo_->setText(
        QStringLiteral("Z de superficie medida: <b>%1 mm</b> (trabajo, %2): es la referencia de la medición; el cero Z no "
                       "se usa.%3")
            .arg(num(r.surfaceZ), now())
            .arg(std::fabs(r.surfaceZ) > 1.0
                     ? QStringLiteral(" <span style='color:#b9770e'>El cero Z de trabajo está a %1 mm de la superficie: "
                                      "fíjelo con la herramienta antes de cortar.</span>")
                           .arg(num(std::fabs(r.surfaceZ)))
                     : QString()));
}

double CalibrationPage::surfaceWorkZ() const
{
    return surfaceMachineZ_ - link_->workOffset().z();
}

bool CalibrationPage::liftAboveSurface()
{
    // Nunca baja: sin superficie medida, la sonda se queda a su altura
    if (!surfaceKnown_)
        return true;
    const double z = surfaceWorkZ() + std::max(machine_.safeZ, 3.0);
    if (z <= link_->workPosition().z() + 1e-3)
        return true;
    return send("G90 G0 Z" + gcode::formatNumber(z, 3));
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
        QStringLiteral("Antes de empezar:\n• La zona de trabajo está despejada y %4 bien sujeta.\n"
                       "• Está montada «%1»%2.\n• La sonda está encima de %4, a menos de %3 mm de la superficie: la máquina "
                       "empieza bajando desde ahí, vigilando, hasta tocarla (el cero Z no se usa).\n• El paro de emergencia está a mi alcance.\n\n¿Empezar?")
            .arg(QString::fromStdString(p->name))
            .arg(p->type == machine::ProbeType::Continuity
                     ? (model_->isStandardMode() ? QStringLiteral(" y la pinza conectada al material")
                                                 : QStringLiteral(" y la pinza conectada al cobre"))
                     : QString())
            .arg(num(surfSearch_ ? surfSearch_->value() : 40.0, 1))
            .arg(model_->isStandardMode() ? QStringLiteral("el material") : QStringLiteral("la placa")),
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
    endTrace(r.ok);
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
                {QStringLiteral("No medir esos puntos"), QStringLiteral("Reajustar los puntos"), QStringLiteral("Ignorar"),
                 QStringLiteral("Cancelar")},
                0);
            if (c == 0) {
                // Solo se desactivan los puntos sobre agujeros: el resto se mide y entre ellos se interpola
                auto mask = heightMapMask();
                for (int k : conflicts)
                    if (k >= 0 && k < static_cast<int>(mask.size()))
                        mask[static_cast<size_t>(k)] = 0;
                const std::string why = calib::heightSelectionProblem(heightMapGrid(), mask);
                if (!why.empty()) {
                    popup::warning(this, QStringLiteral("Puntos sobre taladros"),
                                   QStringLiteral("Sin los puntos sobre agujeros no queda un mapa medible (%1). Pruebe «Reajustar "
                                                  "los puntos», cambie la rejilla o elija «Ignorar» si los taladros aún no "
                                                  "están hechos.")
                                       .arg(QString::fromStdString(why)));
                    return false;
                }
                setMask(PreviewKind::HeightMap, mask);
                result_->setText(QStringLiteral("%1 punto(s) sobre taladros no se medirán: entre los demás se interpola.")
                                     .arg(conflicts.size()));
            } else if (c == 1) {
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
            } else if (c != 2) {
                return false;
            }
        }
    }
    // Solo los puntos activos de la vista previa (guardados con el proyecto)
    if (const QString why = QString::fromStdString(calib::heightSelectionProblem(heightMapGrid(), heightMapMask()));
        !why.isEmpty()) {
        popup::warning(this, QStringLiteral("Mapa de alturas"), why);
        return false;
    }
    if (!confirmStart(QStringLiteral("Mapa de alturas"), false))
        return false;
    if (!mountProbe(*probe()))
        return false;
    calib::HeightMapParams p;
    p.active = heightMapMask();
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
    noteSurface(run);
    // Solo un mapa medido hasta el final: uno cancelado o a medias nunca sustituye al vigente
    if (run.ok && !run.grid.incomplete) {
        auto sc = sideData();
        sc.heightMap = run.grid;
        sc.heightMap.extend = hExtend_->value();
        sc.heightMap.simulated = link_->isSimulated();   // superficie inventada: nunca para la máquina real
        sc.heightMapDate = now().toStdString();
        sc.heightMapProbe = probe()->name;
        sc.heightMapRecovered = false;
        // Corte por secciones: el mapa vale solo para esta colocación (y este cero XY)
        const auto &plan = model_->sectionPlan();
        sc.heightMapSection = model_->isStandardMode() && plan.enabled ? sectionChoice() : -1;
        const QVector3D wco = link_->workOffset();
        sc.heightMapWcoX = wco.x(), sc.heightMapWcoY = wco.y();
        sc.heightMapWcoKnown = link_->isConnected();
        // Al historial (los simulados, marcados como tales): si se borra o se mide otro encima por error,
        // se puede recuperar
        HeightMapHistory::save(sc.heightMap, side(), QFileInfo(model_->filePath()).fileName(),
                               QString::fromStdString(probe()->name));
        commit(sc);
    }
    report(run, QStringLiteral("Mapa de alturas"));
    return run.ok;
}

void CalibrationPage::clearHeightMap()
{
    auto sc = sideData();
    if (sc.heightMap.measured())   // queda en el historial (recuperable)
        HeightMapHistory::save(sc.heightMap, side(), QFileInfo(model_->filePath()).fileName(),
                               QString::fromStdString(sc.heightMapProbe));
    sc.heightMapRecovered = false;
    sc.heightMap = calib::HeightGrid{};
    sc.heightMapDate.clear();
    sc.heightMapSection = -1;
    sc.heightMapWcoKnown = false;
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
    const auto &b = model_->workBoard();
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
    f.positions = board::suggestFiducials(model_->workBoard(), n, f.diameter);
    model_->defineFiducials(f);   // borra las mediciones que ya no corresponden
}

void CalibrationPage::setFiducialKind(board::FiducialKind k)
{
    auto f = model_->calibration().fiducials;
    f.kind = k;
    f.diameter = board::defaultFiducialDiameter(k);
    if (f.positions.empty())
        f.positions = board::suggestFiducials(model_->workBoard(), 3, f.diameter);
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
    hp.towardX = model_->workBoard().stockWidth / 2 - nominal[static_cast<size_t>(index)].x;
    hp.towardY = model_->workBoard().stockHeight / 2 - nominal[static_cast<size_t>(index)].y;
    LinkGrblIO io(link_);
    auto ctx = context();
    ctx.io = &io;
    const auto run = runWithProgress<calib::HoleRun>(this, QStringLiteral("Midiendo el fiducial %1").arg(index + 1), ctx,
                                                     [&](calib::RoutineContext &c) { return calib::probeHoleCenter(c, hp); });
    noteSurface(run);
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
    // La distancia de salida junto al canto, antes de empezar: si se puso a mano por debajo del
    // mínimo, se avisa y se ofrece usar el mínimo (la rutina no empezaría con menos)
    const double need = edgeRetreatNeeded();
    if (eRetreat_->value() > 0 && eRetreat_->value() + 1e-9 < need) {
        if (!popup::question(this, QStringLiteral("Bordes de la placa"),
                             QStringLiteral("La retirada del canto (distancia de salida) es de %1 mm y hacen falta al menos "
                                            "%2 mm: radio de la sonda + desviación esperada del canto (giro de hasta %3°) + "
                                            "2 mm. Con menos, en un borde largo la sonda podría bajar sobre el material.\n\n"
                                            "¿Usar %2 mm?")
                                 .arg(num(eRetreat_->value(), 2), num(need, 2), num(eAngle_->value(), 1)),
                             true))
            return false;
        eRetreat_->setValue(need);
    }
    if (const QString why = QString::fromStdString(calib::edgeSelectionProblem(edgeSettingsFromUi())); !why.isEmpty()) {
        popup::warning(this, QStringLiteral("Bordes de la placa"), why);
        return false;
    }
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
    s.maxAngleDeg = eAngle_->value();
    s.retract = eRetract_->value();
    s.allEdges = eAll_->isChecked();
    s.active = edgeMask();
    LinkGrblIO io(link_);
    auto ctx = context();
    ctx.io = &io;
    const auto run = runWithProgress<calib::EdgeRun>(this, QStringLiteral("Midiendo los bordes"), ctx,
                                                     [&](calib::RoutineContext &c) { return calib::probeEdges(c, s); });
    noteSurface(run);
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
    model_->setAllowSimulatedMaps(link->isSimulated());   // un mapa simulado nunca corrige la máquina real
    if (!link->isSimulated() && model_->rehearsal())
        ensureShopMode();   // la máquina real: se descarta el ensayo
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
    const auto &b = model_->workBoard();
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
    if (model_->isStandardMode())
        w.copperOnTop = board::probesFor(model_->material().type).continuity;   // metal: conduce; madera: no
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
    updateSideLabel();
    updating_ = true;
    machine_ = machineFn_();
    syncProbes();
    cache_ = sideData();
    if (cache_.heightMap.measured() && hExtend_)
        hExtend_->setValue(cache_.heightMap.extend);
    refreshSectionsTab();
    updateDrillInfo();
    updateExtendInfo();
    updateSteps();
    const auto &cal = model_->calibration();
    const auto &f = cal.fiducials;
    // Mapa
    if (cache_.heightMap.measured()) {
        const auto &h = cache_.heightMap;
        hInfo_->setText(QStringLiteral("%10<b>Medido</b> %1 con «%2»: %3 × %4 puntos, desnivel <b>%5 mm</b>%6.<br>"
                                       "Punto de referencia: X %7, Y %8.<br>%9")
                            .arg(QString::fromStdString(cache_.heightMapDate), QString::fromStdString(cache_.heightMapProbe))
                            .arg(h.nx)
                            .arg(h.ny)
                            .arg(num(h.maxZ() - h.minZ()))
                            .arg((h.invalidCount() ? QStringLiteral(" (%1 sin contacto, rellenados)").arg(h.invalidCount()) : QString())
                                 + (h.scattered() ? QStringLiteral("; %1 desactivados: entre los medidos se interpola por "
                                                                   "triángulos")
                                                        .arg(std::count(h.active.begin(), h.active.end(), 0))
                                                  : QString()))
                            .arg(num(h.refX, 2), num(h.refY, 2))
                            .arg(cal.settings.heightMap ? QStringLiteral("<span style='color:#1e8449'>Activado en Correcciones.</span>")
                                                        : QStringLiteral("<span style='color:#c0392b'>No está activado en Correcciones.</span>"))
                            .arg(cache_.heightMapRecovered
                                     ? QStringLiteral("<span style='background:#FFF1D6; color:#8A5A00'>&nbsp;<b>Archivo "
                                                      "recuperado</b>&nbsp;</span><br>")
                                     : QString()));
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
                                       "Y %6; escuadra %7°.%8")
                            .arg(QString::fromStdString(cache_.edgeDate), num(e.angleDeg, 3), num(e.corner.x), num(e.corner.y),
                                 num(e.center.x), num(e.center.y), num(90 + e.squarenessDeg, 2))
                            .arg(e.fourEdges() ? QStringLiteral("<br>Cuatro bordes: medida real <b>%1 × %2 mm</b> (indicada "
                                                                "%3 × %4); el diseño se centra en la placa.")
                                                     .arg(num(e.measuredWidth), num(e.measuredHeight),
                                                          num(cache_.edgeSettings.width, 2), num(cache_.edgeSettings.height, 2))
                                               : QString()));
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

// ---------------------------------------------------------------------------
// Corte por secciones
// ---------------------------------------------------------------------------
int CalibrationPage::sectionChoice() const
{
    return secChoice_ ? secChoice_->currentIndex() : -1;
}

void CalibrationPage::setSectionChoice(int k)
{
    if (secChoice_)
        secChoice_->setCurrentIndex(k);
}

void CalibrationPage::refreshSectionsTab()
{
    if (!secChoice_)
        return;
    const auto &plan = model_->sectionPlan();
    const bool wasUpdating = updating_;
    updating_ = true;
    const int keep = std::max(0, secChoice_->currentIndex());
    secChoice_->clear();
    for (size_t k = 0; k < plan.sections.size(); ++k) {
        const auto &s = plan.sections[k];
        secChoice_->addItem(QStringLiteral("Sección %1%2").arg(k + 1).arg(
            s.cut ? QStringLiteral(" (cortada)")
                  : s.fit.ok ? QStringLiteral(" (alineada: %1)").arg(QString::fromStdString(s.fitSource))
                             : QString()));
    }
    secChoice_->setCurrentIndex(std::min(keep, secChoice_->count() - 1));
    if (wallContact_)
        wallContact_->setValue(plan.wallContact);
    if (drillDepth_)
        drillDepth_->setValue(plan.drillDepth);
    if (fbFrom_) {
        fbFrom_->setValue(plan.firstBottom.from);
        fbTo_->setValue(plan.firstBottom.to);
        fbPts_->setValue(std::max(2, plan.firstBottom.points));
        flFrom_->setValue(plan.firstLeft.from);
        flTo_->setValue(plan.firstLeft.to);
        flPts_->setValue(std::max(2, plan.firstLeft.points));
        const auto s = firstEdgeSettings();
        fbTo_->setSpecialValueText(QStringLiteral("alcance (%1)").arg(num(s.width, 0)));
        flTo_->setSpecialValueText(QStringLiteral("alcance (%1)").arg(num(s.height, 0)));
    }
    updating_ = wasUpdating;
    updateProbeOffsetInfo();
    updateLaserOffsetInfo();
    {
        // Fiduciales de sonda o marcados con el láser: cada uno con sus botones
        const bool laser = laserFiducials();
        for (QWidget *w : probeOnly_)
            w->setVisible(!laser);
        for (QWidget *w : laserOnly_)
            w->setVisible(laser);
        if (fidHereLabel_)
            fidHereLabel_->setText(laser ? QStringLiteral("El haz está sobre") : QStringLiteral("La sonda está sobre"));
        if (drillTool_) {
            if (laser && drillTool_->currentIndex() != 0)
                drillTool_->setCurrentIndex(0);   // taladros finos: con broca
            drillTool_->setEnabled(!laser);
        }
    }
    if (assignFit_) {
        const int k = sectionChoice();
        const bool can = canAssignLastMeasurement(k);
        assignFit_->setVisible(can);
        if (can)
            assignFit_->setText(QStringLiteral("Asignar la última medición (fiduciales de la sección %1) a la sección %2")
                                    .arg(plan.lastFitSection + 1)
                                    .arg(k + 1));
        undoAssign_->setVisible(assignUndo_.has_value());
    }
    if (useEdges_) {
        useEdges_->setEnabled(plan.enabled && plan.firstEdges.measured);
        reuseFit_->setEnabled(plan.enabled && plan.lastFit.ok);
        reuseFit_->setText(plan.lastFit.ok ? QStringLiteral("La placa no se ha movido: reutilizar la última alineación (%1)")
                                                 .arg(QString::fromStdString(plan.lastFitSource))
                                           : QStringLiteral("La placa no se ha movido: reutilizar la última alineación medida"));
    }
    if (!plan.enabled) {
        secInfo_->setText(QStringLiteral("<span style='color:#b9770e'>El corte por secciones no está activado (Preparar → "
                                         "Placa por secciones).</span>"));
        secFit_->clear();
        return;
    }
    secInfo_->setText(QStringLiteral("Primera colocación: bordes %1; fiduciales %2.")
                          .arg(plan.firstEdges.measured ? QStringLiteral("<b>medidos</b> (giro %1°)").arg(num(plan.firstEdges.angleDeg, 3))
                                                        : QStringLiteral("<span style='color:#b9770e'>sin medir</span>"),
                               !plan.fiducialsDrilled ? QStringLiteral("<span style='color:#b9770e'>sin taladrar</span>")
                               : plan.fiducialsDrilledNominal
                                   ? QStringLiteral("<b>taladrados sin medir bordes</b> (colocación nominal: mida los "
                                                    "fiduciales de cada sección, también de la 1, antes de cortarla)")
                                   : QStringLiteral("<b>taladrados</b>")));
    const int k = sectionChoice();
    if (k < 0 || k >= static_cast<int>(plan.sections.size())) {
        secFit_->clear();
        return;
    }
    const auto &s = plan.sections[static_cast<size_t>(k)];
    const QString elsewhere =
        canAssignLastMeasurement(k)
            ? QStringLiteral("<br>La última medición de los fiduciales está guardada en la <b>sección %1</b>: si la hizo con "
                             "la sección equivocada elegida, pulse «Asignar la última medición…».")
                  .arg(plan.lastFitSection + 1)
            : QString();
    if (!s.fit.ok) {
        secFit_->setText(QStringLiteral("Sección %1: fiduciales sin medir en esta colocación.%2").arg(k + 1).arg(elsewhere));
        return;
    }
    secFit_->setText(QStringLiteral("Sección %1 (alineación: <b>%8</b>): giro <b>%2°</b>, desplazamiento X %3, Y %4 mm; "
                                    "residuo máximo %5%6 mm%7; error estimado en el extremo de la sección ≈ %9 mm.")
                         .arg(k + 1)
                         .arg(num(s.fit.t.angleDeg(), 3), num(s.fit.t.tx), num(s.fit.t.ty))
                         .arg(s.fit.maxResidual > 0.05 ? QStringLiteral("<span style='color:#c0392b'><b>") : QString())
                         .arg(num(s.fit.maxResidual))
                         .arg(s.fit.maxResidual > 0.05 ? QStringLiteral("</b> (más de 0,05: revise la placa y la sonda)</span>")
                                                       : QString())
                         .arg(QString::fromStdString(s.fitSource.empty() ? std::string("fiduciales") : s.fitSource))
                         .arg(num(calib::sectionEdgeError(s, plan.fiducials, std::max(calib::kFiducialSigma, s.fit.rms)), 3))
                     + elsewhere);
}

double CalibrationPage::fiducialDrillDepthMm() const
{
    const auto m = machineFn_();
    const machine::ProbeConfig *p3 = nullptr;
    for (const auto &pc : m.probes)
        if (pc.type == machine::ProbeType::Mechanical3D)
            p3 = &pc;
    const double r = p3 ? p3->tipDiameter / 2 : 1.0;
    const double manual = drillDepth_ ? drillDepth_->value() : model_->sectionPlan().drillDepth;
    if (manual <= 0 && laserFiducials())
        return calib::fineFiducialDrillDepth(model_->material().thickness);   // pasantes: el haz se ve caer por ellos
    return manual > 0 ? manual : calib::fiducialDrillDepth(model_->material().thickness, r, wallContactDepth());
}

QStringList CalibrationPage::drillDepthWarnings() const
{
    QStringList w;
    const auto m = machineFn_();
    const machine::ProbeConfig *p3 = nullptr;
    for (const auto &pc : m.probes)
        if (pc.type == machine::ProbeType::Mechanical3D)
            p3 = &pc;
    const double r = p3 ? p3->tipDiameter / 2 : 1.0, d = fiducialDrillDepthMm(), T = model_->material().thickness;
    const double need = wallContactDepth() + r + 0.5;
    if (laserFiducials()) {
        if (d + 1e-9 < T)
            w << QStringLiteral("Con %1 mm de profundidad los taladros finos no atraviesan la placa (%2 mm): el haz se centra "
                                "mejor en un agujero pasante.")
                     .arg(num(d, 2), num(T, 1));
    } else if (d + 1e-9 < need)
        w << QStringLiteral("Con %1 mm de profundidad la bola de la sonda no llega a tocar la pared a %2 mm bajo la superficie: "
                            "hacen falta al menos %3 mm (o reduzca «tocar la pared a»).")
                 .arg(num(d, 2), num(wallContactDepth(), 1), num(need, 2));
    if (d > T + 0.3 + 1e-9)
        w << QStringLiteral("La profundidad (%1 mm) atraviesa la placa (%2 mm) y entra en la base más de 0,3 mm.").arg(num(d, 2), num(T, 1));
    return w;
}

namespace {
bool g_rehearsalOnSimulator = true;
int g_probeCalAutoAnswer = -1;   // pruebas: respuesta automática a «¿La placa NO se ha movido?»
}

void CalibrationPage::setProbeCalibrationAutoAnswer(int answer)
{
    g_probeCalAutoAnswer = answer;
}

void CalibrationPage::invalidatePendingProbeCalibration()
{
    pendingProbeCal_.clear();
    pendingLaserCal_.clear();
}

void CalibrationPage::setRehearsalOnSimulator(bool on)
{
    g_rehearsalOnSimulator = on;
}

void CalibrationPage::ensureShopMode()
{
    if (!link_)
        return;
    const bool simulated = link_->isSimulated();
    if (simulated && g_rehearsalOnSimulator && !model_->rehearsal()) {
        const bool copy = popup::question(
            this, QStringLiteral("Ensayo con la máquina simulada"),
            QStringLiteral("Va a trabajar con la máquina simulada. Lo que haga en el ensayo (cortes, mediciones, taladrado) no se "
                           "guarda en el proyecto ni se mezcla con lo real; al conectar la máquina real se descarta.\n\n¿Partir de "
                           "lo cortado y medido hasta ahora? («No» = empezar el ensayo vacío)"),
            true);
        model_->beginRehearsal(copy);
        result_->setText(copy ? QStringLiteral("Ensayo con la máquina simulada, partiendo de lo real. No se guarda.")
                              : QStringLiteral("Ensayo con la máquina simulada, vacío. No se guarda."));
    } else if (!simulated && model_->rehearsal()) {
        model_->endRehearsal();
        result_->setText(QStringLiteral("Máquina real: se descarta el ensayo con la simulada y vuelve lo real."));
    }
    updateRehearsalInfo();
}

void CalibrationPage::updateRehearsalInfo()
{
    if (!rehearsalInfo_)
        return;
    rehearsalInfo_->setVisible(model_->rehearsal());
    rehearsalInfo_->setText(QStringLiteral("<span style='color:#b9770e'><b>Ensayo con la máquina simulada</b>: lo cortado y medido "
                                           "aquí no se guarda ni se mezcla con lo real.</span>"));
}

bool CalibrationPage::forgetCutHere(int k)
{
    auto plan = model_->sectionPlan();
    if (k >= static_cast<int>(plan.sections.size()))
        return false;
    if (!popup::question(this, QStringLiteral("Olvidar lo cortado"),
                         k < 0 ? QStringLiteral("Se vuelve a dar por hacer todo, en todas las secciones. ¿Seguir? (Edición → Deshacer lo "
                                                "recupera)")
                               : QStringLiteral("Se vuelve a dar por hacer lo de la sección %1. ¿Seguir? (Edición → Deshacer lo "
                                                "recupera)")
                                     .arg(k + 1),
                         true))
        return false;
    if (k < 0) {
        calib::forgetCut(plan, -1);
    } else {
        calib::forgetCut(plan, k);
        // Lo hecho es por trozo: los de esta sección
        machine_ = machineFn_();
        const StandardJob job = buildStandardJob(*model_, machine_);
        const SectionsView v = sectionsView(*model_, job, machine_, k, true);
        if (v.doneValid && plan.done.size() == v.assignment.pieces.size())
            for (size_t i = 0; i < v.assignment.pieces.size(); ++i)
                if (v.assignment.pieces[i].section == k)
                    plan.done[i] = 0;
    }
    model_->setSectionPlan(plan);
    result_->setText(k < 0 ? QStringLiteral("Lo cortado, olvidado: todo vuelve a estar por hacer.")
                           : QStringLiteral("Lo cortado de la sección %1, olvidado.").arg(k + 1));
    return true;
}

bool CalibrationPage::forgetMeasurementsHere(int k)
{
    auto plan = model_->sectionPlan();
    if (k >= static_cast<int>(plan.sections.size()))
        return false;
    if (!popup::question(this, QStringLiteral("Olvidar mediciones"),
                         k < 0 ? QStringLiteral("Se olvidan las alineaciones de todas las secciones, la última medición, los bordes "
                                                "(1a) y la marca de «fiduciales taladrados». ¿Seguir? (Edición → Deshacer lo "
                                                "recupera)")
                               : QStringLiteral("Se olvida la alineación de la sección %1 (sus fiduciales medidos). ¿Seguir? "
                                                "(Edición → Deshacer lo recupera)")
                                     .arg(k + 1),
                         true))
        return false;
    calib::forgetMeasurements(plan, k);
    assignUndo_.reset();
    model_->setSectionPlan(plan);
    result_->setText(k < 0 ? QStringLiteral("Mediciones olvidadas: hay que volver a medir.")
                           : QStringLiteral("Alineación de la sección %1 olvidada.").arg(k + 1));
    return true;
}

bool CalibrationPage::includeDone() const
{
    return includeDone_ && includeDone_->isChecked();
}

double CalibrationPage::wallContactDepth() const
{
    return wallContact_ ? wallContact_->value() : model_->sectionPlan().wallContact;
}

bool CalibrationPage::drillWithoutEdges() const
{
    return drillNominal_ && drillNominal_->isChecked();
}

void CalibrationPage::setDrillWithoutEdges(bool on)
{
    if (drillNominal_)
        drillNominal_->setChecked(on);
}

QPointF CalibrationPage::probeOffset() const
{
    const auto *p = probe();
    return p && p->type == machine::ProbeType::Mechanical3D ? QPointF(p->offsetX, p->offsetY) : QPointF();
}

bool CalibrationPage::saveProbeOffset(double dx, double dy, const QString &date)
{
    const auto *p = probe();
    if (!p || p->type != machine::ProbeType::Mechanical3D)
        return false;
    machine::MachineProfile m = machineFn_();
    for (auto &pc : m.probes)
        if (pc.name == p->name) {
            pc.offsetX = dx, pc.offsetY = dy;
            pc.offsetDate = date.toStdString();
        }
    if (machineSaver_)
        machineSaver_(m);
    machine_ = machineFn_();
    if (!machineSaver_)
        machine_ = m;   // (sin quien guarde: al menos en esta página)
    updateProbeOffsetInfo();
    return true;
}

void CalibrationPage::updateProbeOffsetInfo()
{
    if (!probeOffsetInfo_)
        return;
    const auto *p = probe();
    if (!p || p->type != machine::ProbeType::Mechanical3D) {
        probeOffsetInfo_->clear();
        return;
    }
    probeOffsetInfo_->setText(
        p->offsetDate.empty()
            ? QStringLiteral("Desfase sonda↔fresa: <b>sin calibrar</b> (se calibra solo al medir los fiduciales recién "
                             "taladrados, sin mover la placa).")
            : QStringLiteral("Desfase sonda↔fresa: X <b>%1</b> · Y <b>%2</b> mm (calibrado %3; se aplica a 1a y a los "
                             "fiduciales).")
                  .arg(num(p->offsetX, 3), num(p->offsetY, 3), QString::fromStdString(p->offsetDate)));
}

void CalibrationPage::fiducialsDrilled(const std::vector<geo::Point> &workCenters, bool nominal)
{
    // El husillo los hizo aquí (máquina): la primera medición (sin mover la placa) calibra el desfase
    pendingProbeCal_.clear();
    pendingLaserCal_.clear();
    if (link_) {
        const QVector3D wco = link_->workOffset();
        pendingProbeWco_ = wco;
        for (const auto &c : workCenters)
            pendingProbeCal_.push_back(geo::Point(c.x + wco.x(), c.y + wco.y()));
        // (también para el láser: la primera marca de los recién taladrados calibra su desfase)
        pendingLaserCal_ = pendingProbeCal_;
        pendingLaserWco_ = wco;
    }
    if (nominal && sim_) {
        // Máquina simulada: los agujeros quedan donde los hizo la herramienta (la placa no estaba
        // exactamente en X0 Y0 ni recta)
        simDrilled_.clear();
        auto w = sim_->cnc().world();
        w.holes.clear();
        const auto &plan = model_->sectionPlan();
        for (const auto &c : workCenters) {
            double u, v;
            sim_->cnc().machineToBoard(c.x + sim_->cnc().wcoX(), c.y + sim_->cnc().wcoY(), u, v);
            simDrilled_.push_back(geo::Point(u, v));
            w.holes.push_back({u, v, plan.fiducialDiameter});
        }
        sim_->setWorld(w);
    } else if (!nominal) {
        simDrilled_.clear();
    }
    if (!nominal)
        return;
    // A continuación: los fiduciales de la sección 1, sin mover la placa
    setSectionChoice(0);
    if (sectionsTab_ >= 0 && methods_)
        methods_->setCurrentIndex(sectionsTab_);
    result_->setText(QStringLiteral("Fiduciales taladrados sin medir los bordes. <b>Sin mover la placa</b>, mida ahora los "
                                    "fiduciales de la sección 1: acerque la sonda a uno, elíjalo y pulse «medir desde aquí» "
                                    "(o use la medición automática). Sin eso, la sección 1 se cortaría con la colocación "
                                    "nominal."));
}

bool CalibrationPage::probeRepeatability(int k, int f, int n, double &maxDev, double &stdDev)
{
    machine_ = machineFn_();
    const auto &plan = model_->sectionPlan();
    if (k < 0 || k >= static_cast<int>(plan.sections.size()) || f < 0 || f >= static_cast<int>(plan.fiducials.size()) || n < 2)
        return false;
    if (!confirmStart(QStringLiteral("Repetibilidad de la sonda"), true) || !mountProbe(*probe()))
        return false;
    std::vector<geo::Point> c;
    calib::RoutineResult all;
    for (int i = 0; i < n; ++i) {
        const QVector3D here = link_->workPosition();
        calib::FiducialMeasurement m;
        if (!measureOneSectionFiducial(k, static_cast<size_t>(f), here.x(), here.y(), m, all)) {
            report(all, QStringLiteral("Repetibilidad de la sonda"));
            return false;
        }
        c.push_back(geo::Point(m.x, m.y));
        // De vuelta al centro medido para la siguiente
        const QPointF o = probeOffset();
        send("G90 G0 X" + gcode::formatNumber(m.x - o.x(), 4) + " Y" + gcode::formatNumber(m.y - o.y(), 4));
    }
    double mx = 0, my = 0;
    for (const auto &p : c)
        mx += p.x, my += p.y;
    mx /= n, my /= n;
    maxDev = 0;
    double s2 = 0;
    for (const auto &p : c) {
        const double d = std::hypot(p.x - mx, p.y - my);
        maxDev = std::max(maxDev, d);
        s2 += d * d;
    }
    stdDev = std::sqrt(s2 / n);
    result_->setText(QStringLiteral("Repetibilidad del fiducial F%1 (%2 medidas): desviación máxima %3 mm, típica %4 mm%5")
                         .arg(f + 1)
                         .arg(n)
                         .arg(num(maxDev, 4), num(stdDev, 4))
                         .arg(maxDev > 0.02 ? QStringLiteral(" <span style='color:#b9770e'>(más de 0,02: revise la sonda y su "
                                                             "sujeción)</span>")
                                            : QString()));
    return true;
}

void CalibrationPage::placeSimulatedSection(int k)
{
    if (!sim_)
        return;
    pendingProbeCal_.clear();   // la placa se coloca de nuevo: ya no está donde se taladró
    pendingLaserCal_.clear();
    const auto &m = model_->material();
    const auto &plan = model_->sectionPlan();
    sim::VirtualWorld w = sim_->cnc().world();
    w.width = m.width;
    w.height = m.height;
    w.thickness = m.thickness;
    w.copperOnTop = board::probesFor(m.type).continuity;
    w.holes.clear();
    if (plan.fiducialsDrilled && simDrilled_.size() == plan.fiducials.size())
        for (const auto &f : simDrilled_)   // donde cayeron (taladrados sin medir bordes)
            w.holes.push_back({f.x, f.y, plan.fiducialDiameter});
    else if (plan.fiducialsDrilled)
        for (const auto &f : plan.fiducials)
            w.holes.push_back({f.x, f.y, plan.fiducialDiameter});
    // El operador pone la esquina (de la placa o de la sección) cerca del cero de trabajo; nunca
    // queda exacta ni recta
    // El cero de trabajo, de modo que la sección quepa en el recorrido (centrada)
    machine_ = machineFn_();
    double ox = 0, oy = 0, sw = std::min(m.width, machine_.travelX - 10), sh = std::min(m.height, machine_.travelY - 10);
    // Lo que tiene que caber: la sección y los fiduciales (se miden desde ella), centrados
    double bx = 0, by = 0;   // esquina de esa caja respecto a la de la sección
    if (k >= 0 && k < static_cast<int>(plan.sections.size())) {
        const auto &sec = plan.sections[static_cast<size_t>(k)];
        ox = sec.x0, oy = sec.y0, sw = sec.w, sh = sec.h;
        double x0 = sec.x0, y0 = sec.y0, x1 = sec.x0 + sec.w, y1 = sec.y0 + sec.h;
        for (const auto &f : plan.fiducials)
            x0 = std::min(x0, f.x - 5), y0 = std::min(y0, f.y - 5), x1 = std::max(x1, f.x + 5), y1 = std::max(y1, f.y + 5);
        bx = x0 - sec.x0, by = y0 - sec.y0, sw = x1 - x0, sh = y1 - y0;
    }
    const double wx = std::max(2.0, (machine_.travelX - sw) / 2) - bx, wy = std::max(2.0, (machine_.travelY - sh) / 2) - by;
    const double wz = -50 + 0.04 + simZeroError_;
    const double angle = k < 0 ? 0.5 : 0.3 - 0.15 * k;
    const double ex = k < 0 ? 0.6 : 0.7 - 0.3 * k, ey = k < 0 ? -0.45 : -0.5 + 0.25 * k;
    const double a = angle * 3.14159265358979323846 / 180;
    w.angleDeg = angle;
    w.cornerX = wx + ex - (std::cos(a) * ox - std::sin(a) * oy);
    w.cornerY = wy + ey - (std::sin(a) * ox + std::cos(a) * oy);
    w.surfaceZ = -50;
    sim_->setWorld(w);
    sim_->cnc().setWorkOffset(wx, wy, wz);
    sim_->cnc().setMachinePosition(wx + 5, wy + 5, -50 + 10.04);   // 10 mm sobre la superficie
    sim_->cnc().clearAlarm();
    emit sim_->positionChanged();
}

bool CalibrationPage::measureFirstEdges()
{
    machine_ = machineFn_();
    auto plan = model_->sectionPlan();
    if (!plan.enabled) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Active antes el corte por secciones en Preparar."));
        return false;
    }
    if (const QString why = QString::fromStdString(calib::edgeSelectionProblem(firstEdgeSettings())); !why.isEmpty()) {
        popup::warning(this, QStringLiteral("Bordes inferior e izquierdo"), why);
        return false;
    }
    ensureShopMode();
    if (!confirmStart(QStringLiteral("Bordes inferior e izquierdo"), true))
        return false;
    if (!mountProbe(*probe()))
        return false;
    // Tramo y puntos de cada cara (y los desactivados en la vista previa)
    const calib::EdgeSettings s = firstEdgeSettings();
    placeSimulatedSection(-1);
    LinkGrblIO io(link_);
    auto ctx = context();
    ctx.io = &io;
    const auto run = runWithProgress<calib::EdgeRun>(this, QStringLiteral("Bordes inferior e izquierdo"), ctx,
                                                     [&](calib::RoutineContext &c) { return calib::probeEdges(c, s); });
    noteSurface(run);
    if (run.ok) {
        plan = model_->sectionPlan();
        plan.firstEdges = run.edges;
        if (const QPointF o = probeOffset(); !o.isNull()) {
            auto &e = plan.firstEdges;
            e.t.tx += o.x(), e.t.ty += o.y();
            for (auto *v : {&e.top, &e.right, &e.bottom, &e.left})
                for (auto &q : *v)
                    q = geo::Point(q.x + o.x(), q.y + o.y());
            e.corner = geo::Point(e.corner.x + o.x(), e.corner.y + o.y());
            e.center = geo::Point(e.center.x + o.x(), e.center.y + o.y());
        }
        plan.firstEdgesDate = now().toStdString();
        const QVector3D wco = link_->workOffset();
        plan.firstWcoX = wco.x(), plan.firstWcoY = wco.y(), plan.firstWcoKnown = link_->isConnected();
        plan.lastFit = calib::RigidFit{};
        plan.lastFit.ok = true;
        plan.lastFit.t = run.edges.t;
        plan.lastFitSource = "bordes 1a";
        plan.lastFitSection = -1;
        plan.lastWcoX = plan.firstWcoX, plan.lastWcoY = plan.firstWcoY, plan.lastWcoKnown = plan.firstWcoKnown;
        model_->setSectionPlan(plan);
    }
    report(run, QStringLiteral("Bordes inferior e izquierdo"));
    return run.ok;
}

geo::Point CalibrationPage::predictedSectionFiducial(int k, int f) const
{
    const auto &plan = model_->sectionPlan();
    if (k < 0 || k >= static_cast<int>(plan.sections.size()) || f < 0 || f >= static_cast<int>(plan.fiducials.size()))
        return geo::Point(0.0, 0.0);
    const auto &sec = plan.sections[static_cast<size_t>(k)];
    const calib::Rigid2D t = sec.fit.ok ? sec.fit.t : calib::nominalPlacement(sec);
    return t.apply(plan.fiducials[static_cast<size_t>(f)]);
}

void CalibrationPage::goToSectionFiducial(int k, int f)
{
    machine_ = machineFn_();
    const auto &plan = model_->sectionPlan();
    if (k < 0 || k >= static_cast<int>(plan.sections.size()) || f < 0 || f >= static_cast<int>(plan.fiducials.size()))
        return;
    const geo::Point p = predictedSectionFiducial(k, f);
    if (laserFiducials()) {
        // El haz (husillo + desfase) sobre el fiducial; Z no se toca (el láser sigue enfocado)
        const QPointF o = laserOffset();
        if (moveXY(p.x - o.x(), p.y - o.y()))
            emit laserPointerRequested(true);
        emit zoomToToolRequested(true);
        result_->setText(QStringLiteral("Si el haz no queda en el centro del fiducial F%1 (la placa se movió), céntrelo a mano y "
                                        "pulse «marcar con el láser».")
                             .arg(f + 1));
        return;
    }
    goTo(p.x, p.y);
    emit zoomToToolRequested(true);
    result_->setText(QStringLiteral("Si la sonda no queda sobre el fiducial F%1 (la placa se movió), acérquela a mano y pulse "
                                    "«medir desde aquí».")
                         .arg(f + 1));
}

void CalibrationPage::setSectionSearchRadius(double mm)
{
    if (secSearch_)
        secSearch_->setValue(mm);
}

bool CalibrationPage::measureSectionFiducials(int k, int fromFiducial)
{
    machine_ = machineFn_();
    if (laserFiducials()) {
        popup::warning(this, QStringLiteral("Secciones"),
                       QStringLiteral("Los fiduciales de este plan son taladros finos para el láser: márquelos a mano con el "
                                      "puntero («marcar con el láser»)."));
        return false;
    }
    auto plan = model_->sectionPlan();
    if (!plan.enabled || k < 0 || k >= static_cast<int>(plan.sections.size())) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Elija una sección (Preparar → Placa por secciones)."));
        return false;
    }
    if (plan.fiducials.size() != 3) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Hacen falta los tres fiduciales."));
        return false;
    }
    if (!plan.fiducialsDrilled
        && !popup::question(this, QStringLiteral("Secciones"),
                            QStringLiteral("Los fiduciales no constan como taladrados. ¿Están ya hechos en la placa?"), false))
        return false;
    setSectionChoice(k);   // la que se mide queda elegida (su ajuste se ve debajo)
    ensureShopMode();
    if (!confirmReplaceAlignment(k))
        return false;
    if (!confirmStart(QStringLiteral("Fiduciales de la sección %1").arg(k + 1), true))
        return false;
    const bool fromHere = fromFiducial >= 0 && fromFiducial < 3;
    if (!fromHere)
        placeSimulatedSection(k);   // máquina simulada, automático: la placa como la pondría el operador
    // (en «desde aquí» la placa está donde el operador la dejó: no se toca)
    if (!mountProbe(*probe()))
        return false;
    const auto &sec = plan.sections[static_cast<size_t>(k)];
    // Posiciones esperadas en trabajo: en automático, con la esquina de la sección en X0 Y0; desde
    // un fiducial, las de la placa (con uno medido la predicción es un desplazamiento y con dos,
    // el ajuste: el marco de partida da igual)
    const calib::Rigid2D nominal = fromHere ? calib::Rigid2D{} : calib::nominalPlacement(sec);
    std::vector<geo::Point> expected;
    for (const auto &f : plan.fiducials)
        expected.push_back(nominal.apply(f));
    const QVector3D here = link_->workPosition();
    std::vector<size_t> order = {0, 1, 2};
    if (fromHere)
        std::rotate(order.begin(), order.begin() + fromFiducial, order.end());
    std::vector<calib::FiducialMeasurement> meas(3);
    LinkGrblIO io(link_);
    auto ctx = context();
    ctx.io = &io;
    calib::RoutineResult all;
    const double searchR = secSearch_ ? secSearch_->value() : 3.0;
    for (size_t n = 0; n < 3; ++n) {
        const size_t i = order[n];
        geo::Point start = calib::predictFiducial(expected, meas, i);
        if (n == 0 && fromHere)
            start = geo::Point(here.x(), here.y());   // la sonda está sobre él
        else if (n == 0 && std::hypot(here.x() - start.x, here.y() - start.y) < 4.0)
            start = geo::Point(here.x(), here.y());   // el operador ya la acercó
        // Hacia el centro de la placa (para medir la superficie junto al agujero)
        geo::Point center = start;
        {
            const geo::Point c0(model_->material().width / 2, model_->material().height / 2);
            const auto &f = plan.fiducials[i];
            center = geo::Point(start.x + (c0.x - f.x), start.y + (c0.y - f.y));
        }
        calib::HoleParams hp;
        hp.x = start.x, hp.y = start.y;
        hp.diameter = plan.fiducialDiameter;
        hp.searchRadius = searchR;
        hp.towardX = center.x - start.x, hp.towardY = center.y - start.y;
        hp.contactDepth = wallContactDepth();
        const auto run = runWithProgress<calib::HoleRun>(
            this, QStringLiteral("Sección %1: fiducial %2 de 3").arg(k + 1).arg(i + 1), ctx,
            [&](calib::RoutineContext &c) { return calib::probeHoleCenter(c, hp); });
        noteSurface(run);
        all.log.insert(all.log.end(), run.log.begin(), run.log.end());
        all.diagnostics.insert(all.diagnostics.end(), run.diagnostics.begin(), run.diagnostics.end());
        if (!run.ok) {
            all.diagnostics.push_back({Severity::Error, 0,
                                       "No se pudo medir el fiducial F" + std::to_string(i + 1)
                                           + ": acerque la sonda a un fiducial, elíjalo y use «medir desde aquí»"});
            report(all, QStringLiteral("Fiduciales de la sección %1").arg(k + 1));
            return false;
        }
        const QPointF o = probeOffset();   // la bola está en husillo + o
        meas[i] = calib::FiducialMeasurement{true, run.cx + o.x(), run.cy + o.y(), true, run.diameter};
    }
    return finishSectionFit(k, meas, all);
}

// --- Medición guiada de los fiduciales de una sección ----------------------------------

bool CalibrationPage::measureOneSectionFiducial(int k, size_t f, double x, double y, calib::FiducialMeasurement &m,
                                                calib::RoutineResult &all)
{
    const auto &plan = model_->sectionPlan();
    calib::HoleParams hp;
    hp.x = x, hp.y = y;
    hp.diameter = plan.fiducialDiameter;
    hp.searchRadius = secSearch_ ? secSearch_->value() : 3.0;
    hp.contactDepth = wallContactDepth();
    // Hacia el centro de la placa (la superficie se mide junto al agujero)
    const auto &fp = plan.fiducials[f];
    hp.towardX = model_->material().width / 2 - fp.x, hp.towardY = model_->material().height / 2 - fp.y;
    LinkGrblIO io(link_);
    auto ctx = context();
    ctx.io = &io;
    const auto run = runWithProgress<calib::HoleRun>(this, QStringLiteral("Sección %1: fiducial F%2").arg(k + 1).arg(f + 1), ctx,
                                                     [&](calib::RoutineContext &c) { return calib::probeHoleCenter(c, hp); });
    noteSurface(run);
    all.log.insert(all.log.end(), run.log.begin(), run.log.end());
    all.diagnostics.insert(all.diagnostics.end(), run.diagnostics.begin(), run.diagnostics.end());
    if (!run.ok)
        return false;
    const QPointF o = probeOffset();   // la bola está en husillo + o
    m = calib::FiducialMeasurement{true, run.cx + o.x(), run.cy + o.y(), true, run.diameter};
    return true;
}

bool CalibrationPage::startGuidedFiducials(int k, int first)
{
    if (laserFiducials())
        return startLaserMarking(k, first);   // taladros finos: se marcan con el haz
    machine_ = machineFn_();
    const auto &plan = model_->sectionPlan();
    if (!plan.enabled || k < 0 || k >= static_cast<int>(plan.sections.size()) || first < 0 || first > 2) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Elija una sección (Preparar → Placa por secciones)."));
        return false;
    }
    if (plan.fiducials.size() != 3) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Hacen falta los tres fiduciales."));
        return false;
    }
    if (!plan.fiducialsDrilled
        && !popup::question(this, QStringLiteral("Secciones"),
                            QStringLiteral("Los fiduciales no constan como taladrados. ¿Están ya hechos en la placa?"), false))
        return false;
    setSectionChoice(k);
    ensureShopMode();
    if (!confirmReplaceAlignment(k))
        return false;
    if (!confirmStart(QStringLiteral("Fiduciales de la sección %1 (guiado)").arg(k + 1), true))
        return false;
    if (!mountProbe(*probe()))
        return false;
    guide_ = Guide{};
    guide_.active = true;
    guide_.section = k;
    guide_.order = {0, 1, 2};
    std::rotate(guide_.order.begin(), guide_.order.begin() + first, guide_.order.end());
    guide_.meas.assign(3, calib::FiducialMeasurement{});
    // El primero, desde donde el operador dejó la sonda
    return confirmGuidedFiducial();
}

bool CalibrationPage::confirmGuidedFiducial()
{
    if (!guide_.active || guide_.step >= guide_.order.size())
        return false;
    machine_ = machineFn_();
    const int k = guide_.section;
    const size_t f = guide_.order[guide_.step];
    const QVector3D here = link_->workPosition();
    calib::FiducialMeasurement m;
    if (!measureOneSectionFiducial(k, f, here.x(), here.y(), m, guide_.all)) {
        // La guía sigue: el operador acerca la sonda y lo vuelve a intentar (o cancela)
        guide_.all.diagnostics.push_back({Severity::Error, 0,
                                          "No se encontró el fiducial F" + std::to_string(f + 1)
                                              + " desde aquí: acerque la sonda hasta tenerla encima y vuelva a pulsar "
                                                "«La sonda está sobre F" + std::to_string(f + 1) + ": medir» (o cancele)"});
        report(guide_.all, QStringLiteral("Fiduciales de la sección %1").arg(k + 1));
        guide_.all = calib::RoutineResult{};
        guideAdvance();   // sigue esperando el mismo
        return false;
    }
    guide_.meas[f] = m;
    ++guide_.step;
    if (guide_.step >= guide_.order.size()) {
        guide_.active = false;
        guideBox_->hide();
        emit zoomToToolRequested(false);
        auto all = guide_.all;
        const auto meas = guide_.meas;
        return finishSectionFit(k, meas, all);
    }
    // Al siguiente: sube (relativo a la superficie medida en este fiducial; nunca baja) y XY a
    // donde se espera (desplazamiento con uno medido, ajuste con dos)
    const auto &plan = model_->sectionPlan();
    const size_t next = guide_.order[guide_.step];
    const geo::Point p = calib::predictFiducial(plan.fiducials, guide_.meas, next);
    if (!liftAboveSurface() || !send("G90 G0 X" + gcode::formatNumber(p.x, 4) + " Y" + gcode::formatNumber(p.y, 4))) {
        cancelGuidedFiducials();
        return false;
    }
    guideAdvance();
    return true;
}

void CalibrationPage::guideAdvance()
{
    if (!guide_.active || guide_.step >= guide_.order.size()) {
        guideBox_->hide();
        return;
    }
    const size_t f = guide_.order[guide_.step];
    if (guide_.laser) {
        guideText_->setText(QStringLiteral("Sección %1: marcados %2 de 3. El haz está donde se espera el fiducial <b>F%3</b>. "
                                           "Mire el punto del puntero: si no está en el centro del taladro, céntrelo con los "
                                           "botones o el teclado (pasos finos); después confirme.")
                                .arg(guide_.section + 1)
                                .arg(guide_.step)
                                .arg(f + 1));
        guideConfirm_->setText(QStringLiteral("El haz está en el centro de F%1: marcar").arg(f + 1));
        guideBox_->show();
        emit zoomToToolRequested(true);
        emit overlayChanged();
        return;
    }
    guideText_->setText(QStringLiteral("Sección %1: medidos %2 de 3. La máquina está donde se espera el fiducial <b>F%3</b>. "
                                       "Mire la vista ampliada: si la sonda no está encima, acérquela con los botones o el "
                                       "teclado; después confirme.")
                            .arg(guide_.section + 1)
                            .arg(guide_.step)
                            .arg(f + 1));
    guideConfirm_->setText(QStringLiteral("La sonda está sobre F%1: medir").arg(f + 1));
    guideBox_->show();
    emit zoomToToolRequested(true);
    emit overlayChanged();
}

void CalibrationPage::cancelGuidedFiducials()
{
    if (!guide_.active)
        return;
    const bool laser = guide_.laser;
    guide_ = Guide{};
    guideBox_->hide();
    emit zoomToToolRequested(false);
    machine_ = machineFn_();
    if (laser) {
        result_->setText(QStringLiteral("Marcado de los fiduciales con el láser cancelado."));
        return;
    }
    liftAboveSurface();   // sube sobre la superficie medida (nunca baja)
    result_->setText(QStringLiteral("Medición de los fiduciales cancelada: la sonda quedó sobre la superficie medida."));
}

calib::FiducialDrillOptions CalibrationPage::drillOptions() const
{
    calib::FiducialDrillOptions o;
    if (drillTool_ && drillTool_->currentIndex() == 1) {
        o.tool = calib::FiducialDrillOptions::Tool::EndMill;
        o.toolDiameter = drillDia_->value();
        o.helixPitch = drillPitch_->value();
        o.feed = drillFeed_->value();
    } else {
        o.toolDiameter = model_->sectionPlan().fiducialDiameter;
    }
    return o;
}

void CalibrationPage::updateDrillInfo()
{
    if (!drillInfo_)
        return;
    const bool mill = drillTool_->currentIndex() == 1;
    drillDia_->setEnabled(mill);
    drillPitch_->setEnabled(mill);
    drillFeed_->setEnabled(mill);
    const auto &plan = model_->sectionPlan();
    const auto m = machineFn_();
    const machine::ProbeConfig *p3 = nullptr;
    for (const auto &pc : m.probes)
        if (pc.type == machine::ProbeType::Mechanical3D)
            p3 = &pc;
    const double depth = fiducialDrillDepthMm();
    std::vector<geo::Point> centers = plan.fiducials.empty() ? std::vector<geo::Point>{geo::Point(0.0, 0.0)} : plan.fiducials;
    Diagnostics d;
    const std::string g = calib::fiducialDrillProgram(centers, plan.fiducialDiameter, depth, std::max(2.0, m.safeZ), drillOptions(), d);
    QStringList rows;
    if (!g.empty()) {
        gcode::MotionLimits lim;
        lim.maxRateXY = m.maxFeedXY, lim.maxRateZ = m.maxFeedZ, lim.accelXY = m.accelXY, lim.accelZ = m.accelZ;
        const auto prog = gcode::parseProgram(g, lim);
        rows << QStringLiteral("Profundidad %1 mm · tiempo estimado %2 para %3 agujeros.")
                    .arg(num(depth, 2), QString::fromStdString(gcode::formatDuration(prog.totalSeconds)))
                    .arg(centers.size());
    }
    for (const auto &x : d)
        rows << QStringLiteral("<span style='color:%1'>%2</span>")
                    .arg(x.severity == Severity::Error ? QStringLiteral("#c0392b") : QStringLiteral("#b9770e"),
                         QString::fromStdString(x.message).toHtmlEscaped());
    for (const QString &w : drillDepthWarnings())
        rows << QStringLiteral("<span style='color:#b9770e'>%1</span>").arg(w.toHtmlEscaped());
    drillInfo_->setText(rows.join(QStringLiteral("<br>")));
}

bool CalibrationPage::finishSectionFit(int k, const std::vector<calib::FiducialMeasurement> &measIn, calib::RoutineResult &all,
                                       bool laser, const std::vector<geo::Point> &raw)
{
    std::vector<calib::FiducialMeasurement> meas = measIn;
    if (laser) {
        // Marcas del láser: la calibración pendiente de la sonda no aplica (y ya no valdrá)
        pendingProbeCal_.clear();
        if (pendingLaserCal_.size() == meas.size() && raw.size() == meas.size() && link_
            && std::hypot(link_->workOffset().x() - pendingLaserWco_.x(), link_->workOffset().y() - pendingLaserWco_.y())
                   > 0.01) {
            pendingLaserCal_.clear();
            all.diagnostics.push_back(
                {Severity::Info, 0, "No se calibra el desfase del láser: cambió el cero de trabajo XY desde el taladrado"});
        }
        if (pendingLaserCal_.size() == meas.size() && raw.size() == meas.size()) {
            const auto est = calib::estimateToolOffset(pendingLaserCal_, raw);
            pendingLaserCal_.clear();
            if (est.ok) {
                const QPointF o0 = laserOffset();
                if (popup::question(this, QStringLiteral("Desfase láser↔husillo"),
                                    QStringLiteral("Desfase medido: X %1 / Y %2 mm (el haz centrado en los fiduciales recién "
                                                   "taladrados está desplazado eso del husillo; dispersión %3 mm).\n\n¿La "
                                                   "placa NO se ha movido desde que se taladraron los fiduciales?\n\nSí = "
                                                   "guardar ese desfase en el perfil de máquina. No = no calibrar.")
                                        .arg(num(est.dx, 3), num(est.dy, 3), num(est.spread, 3)),
                                    false, g_probeCalAutoAnswer)) {
                    saveLaserOffset(est.dx, est.dy, now());
                    for (auto &m : meas)
                        m.x += est.dx - o0.x(), m.y += est.dy - o0.y();
                    all.diagnostics.push_back({Severity::Info, 0,
                                               "Desfase láser↔husillo calibrado: X " + num(est.dx, 3).toStdString() + ", Y "
                                                   + num(est.dy, 3).toStdString() + " mm"});
                }
            } else {
                all.diagnostics.push_back({Severity::Warning, 0, "No se calibra el desfase del láser: " + est.message});
            }
        }
    }
    // Primera medición tras taladrar (la placa no se movió): el desfase de la sonda es lo que va de
    // donde taladró el husillo a donde la sonda ve el agujero
    if (!laser && pendingProbeCal_.size() == meas.size() && link_
        && std::hypot(link_->workOffset().x() - pendingProbeWco_.x(), link_->workOffset().y() - pendingProbeWco_.y()) > 0.01) {
        pendingProbeCal_.clear();   // se cambió el cero XY entre taladrar y medir: no se calibra
        all.diagnostics.push_back({Severity::Info, 0, "No se calibra el desfase de la sonda: cambió el cero de trabajo XY desde el taladrado"});
    }
    if (!laser && pendingProbeCal_.size() == meas.size() && link_) {
        pendingLaserCal_.clear();   // medidos con la sonda: la calibración del láser ya no tendría sus marcas
        const std::vector<geo::Point> drilled = pendingProbeCal_;
        pendingProbeCal_.clear();
        const QPointF o0 = probeOffset();
        const QVector3D wco = link_->workOffset();
        std::vector<geo::Point> d;
        double mx = 0, my = 0;
        for (size_t i = 0; i < meas.size(); ++i) {
            const double rx = meas[i].x - o0.x() + wco.x(), ry = meas[i].y - o0.y() + wco.y();   // sin corregir, máquina
            d.push_back(geo::Point(drilled[i].x - rx, drilled[i].y - ry));
            mx += d.back().x, my += d.back().y;
        }
        mx /= static_cast<double>(d.size()), my /= static_cast<double>(d.size());
        double spread = 0;
        for (const auto &q : d)
            spread = std::max(spread, std::hypot(q.x - mx, q.y - my));
        // (una sonda bien montada se desvía décimas; más de 2 mm o tres fiduciales que no coinciden
        // = la placa se movió desde el taladrado)
        if (spread <= 0.1 && std::hypot(mx, my) <= 2.0) {
            // La aplicación no puede saber si la placa se movió: lo confirma el operador (por defecto, no)
            if (popup::question(this, QStringLiteral("Desfase sonda↔fresa"),
                                QStringLiteral("Desfase medido: X %1 / Y %2 mm (la sonda ve los fiduciales recién taladrados "
                                               "desplazados eso respecto a donde los hizo la fresa; dispersión %3 mm).\n\n"
                                               "¿La placa NO se ha movido desde que taladraste los fiduciales?\n\nSí = guardar ese "
                                               "desfase en el perfil de la sonda y aplicarlo a las mediciones (1a y fiduciales). "
                                               "No = no calibrar.")
                                    .arg(num(mx, 3), num(my, 3), num(spread, 3)),
                                false, g_probeCalAutoAnswer)) {
                saveProbeOffset(mx, my, now());
                for (auto &m : meas)
                    m.x += mx - o0.x(), m.y += my - o0.y();
                all.diagnostics.push_back({Severity::Info, 0,
                                           "Desfase sonda↔fresa calibrado: X " + num(mx, 3).toStdString() + ", Y "
                                               + num(my, 3).toStdString() + " mm"});
            }
        } else {
            all.diagnostics.push_back({Severity::Warning, 0,
                                       "No se calibra el desfase de la sonda: no coincide con un desfase de la sonda (dispersión "
                                           + num(spread, 3).toStdString()
                                           + " mm). ¿Se movió la placa desde el taladrado o se desvió la broca?"});
        }
    }
    auto plan = model_->sectionPlan();
    std::vector<geo::Point> real;
    for (const auto &m : meas)
        real.push_back({m.x, m.y});
    const auto fit = calib::fitRigid(plan.fiducials, real);
    auto &s = plan.sections[static_cast<size_t>(k)];
    const calib::Section before = s;   // para devolverla a como estaba si se asigna a otra sección
    s.fiducials = meas;
    s.fit = fit;
    s.fitSource = laser ? "fiduciales (láser)" : "fiduciales";
    const QVector3D wco = link_->workOffset();
    s.wcoX = wco.x(), s.wcoY = wco.y(), s.wcoKnown = link_->isConnected();
    if (fit.ok) {
        plan.lastFit = fit;
        plan.lastFitSource = (laser ? "fiduciales (láser) de la sección " : "fiduciales de la sección ") + std::to_string(k + 1);
        plan.lastWcoX = s.wcoX, plan.lastWcoY = s.wcoY, plan.lastWcoKnown = s.wcoKnown;
        plan.lastFitSection = k;
        plan.lastFiducials = meas;
        plan.lastFitPrevious = before;
    }
    assignUndo_.reset();
    model_->setSectionPlan(plan);
    all.ok = fit.ok;
    char buf[200];
    std::snprintf(buf, sizeof buf, "Sección %d: giro %.3f°, desplazamiento X %.3f, Y %.3f mm, residuo máximo %.3f mm", k + 1,
                  fit.t.angleDeg(), fit.t.tx, fit.t.ty, fit.maxResidual);
    all.diagnostics.push_back({Severity::Info, 0, buf});
    // Marcado a ojo con el haz: unas décimas de residuo son normales (el punto del láser mide ~0,1 mm)
    const double maxRes = laser ? 0.15 : 0.05;
    const QString maxResText = laser ? QStringLiteral("0,15") : QStringLiteral("0,05");
    if (fit.ok && fit.maxResidual > maxRes)
        all.diagnostics.push_back({Severity::Warning, 0,
                                   "El residuo del ajuste supera " + maxResText.toStdString()
                                       + " mm: la placa puede haberse movido o deformado, o un fiducial está sucio o mal "
                                         "taladrado" + (laser ? std::string(" o mal centrado con el haz") : std::string())
                                       + ". Revíselo antes de cortar."});
    report(all, QStringLiteral("Fiduciales de la sección %1").arg(k + 1), false);
    if (fit.ok && fit.maxResidual > maxRes)
        popup::warning(this, QStringLiteral("Fiduciales de la sección %1").arg(k + 1),
                       QStringLiteral("El residuo del ajuste es de %1 mm (más de %2 mm). Revise la placa y los fiduciales "
                                      "antes de cortar.")
                           .arg(num(fit.maxResidual), maxResText));
    refreshSectionsTab();
    return fit.ok;
}

// --- Secciones con láser: taladros finos marcados con el puntero --------------------------------

bool CalibrationPage::laserFiducials() const
{
    return model_->sectionPlan().fiducialKind == calib::SectionPlan::FiducialKind::LaserMark;
}

QPointF CalibrationPage::laserOffset() const
{
    const auto m = machineFn_();
    return QPointF(m.laserOffsetX, m.laserOffsetY);
}

bool CalibrationPage::saveLaserOffset(double dx, double dy, const QString &date)
{
    machine::MachineProfile m = machineFn_();
    m.laserOffsetX = dx, m.laserOffsetY = dy;
    m.laserOffsetDate = date.toStdString();
    if (machineSaver_)
        machineSaver_(m);
    machine_ = machineFn_();
    if (!machineSaver_)
        machine_ = m;
    updateLaserOffsetInfo();
    return true;
}

void CalibrationPage::updateLaserOffsetInfo()
{
    if (!laserOffsetInfo_)
        return;
    const auto m = machineFn_();
    QString t = m.laserOffsetKnown()
                    ? QStringLiteral("Desfase láser↔husillo: X <b>%1</b> · Y <b>%2</b> mm (calibrado %3).")
                          .arg(num(m.laserOffsetX, 3), num(m.laserOffsetY, 3), QString::fromStdString(m.laserOffsetDate))
                    : QStringLiteral("Desfase láser↔husillo: <b>sin calibrar</b>. Con los fiduciales marcados con el láser "
                                     "la unión entre secciones no depende de él; sí lo que se haga con el husillo en esa "
                                     "colocación y los archivos de láser con fiduciales medidos con la sonda.");
    if (laserCalHole_)
        t += QStringLiteral("<br>Agujero guardado (máquina X %1, Y %2): centre el haz en él y pulse «El haz está en el agujero».")
                 .arg(num(laserCalHole_->x, 3), num(laserCalHole_->y, 3));
    laserOffsetInfo_->setText(t);
    if (laserCalBeam_)
        laserCalBeam_->setEnabled(laserCalHole_.has_value());
}

bool CalibrationPage::moveXY(double x, double y)
{
    return send("G90 G0 X" + gcode::formatNumber(x, 4) + " Y" + gcode::formatNumber(y, 4));
}

bool CalibrationPage::startLaserMarking(int k, int first)
{
    machine_ = machineFn_();
    const auto &plan = model_->sectionPlan();
    if (!plan.enabled || k < 0 || k >= static_cast<int>(plan.sections.size())) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Elija una sección (Preparar → Placa por secciones)."));
        return false;
    }
    if (plan.fiducials.size() != 3 || first < 0 || first > 2) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Hacen falta los tres fiduciales."));
        return false;
    }
    if (!link_ || !link_->isConnected()) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Conecte la máquina."));
        return false;
    }
    if (!plan.fiducialsDrilled
        && !popup::question(this, QStringLiteral("Secciones"),
                            QStringLiteral("Los fiduciales no constan como taladrados. ¿Están ya hechos en la placa?"), false))
        return false;
    setSectionChoice(k);
    ensureShopMode();
    if (!confirmReplaceAlignment(k))
        return false;
    guide_ = Guide{};
    guide_.active = true;
    guide_.laser = true;
    guide_.section = k;
    guide_.order = {0, 1, 2};
    std::rotate(guide_.order.begin(), guide_.order.begin() + first, guide_.order.end());
    guide_.meas.assign(3, calib::FiducialMeasurement{});
    guide_.raw.assign(3, geo::Point(0.0, 0.0));
    // El primero, donde el operador dejó el haz
    return confirmLaserMark();
}

bool CalibrationPage::confirmLaserMark()
{
    if (!guide_.active || !guide_.laser || guide_.step >= guide_.order.size())
        return false;
    machine_ = machineFn_();
    const int k = guide_.section;
    const size_t f = guide_.order[guide_.step];
    const QVector3D here = link_->workPosition();
    const QVector3D wco = link_->workOffset();
    const QPointF o = laserOffset();
    // El haz está en husillo + desfase: ahí está el fiducial (marco del husillo, como con la sonda)
    guide_.meas[f] = calib::FiducialMeasurement{true, here.x() + o.x(), here.y() + o.y(), false, 0.0};
    guide_.raw[f] = geo::Point(here.x() + wco.x(), here.y() + wco.y());
    guide_.all.log.push_back("Sección " + std::to_string(k + 1) + ": F" + std::to_string(f + 1) + " marcado con el láser en X "
                             + num(here.x(), 3).toStdString() + " Y " + num(here.y(), 3).toStdString() + " (husillo)");
    ++guide_.step;
    if (guide_.step >= guide_.order.size()) {
        guide_.active = false;
        guideBox_->hide();
        emit zoomToToolRequested(false);
        auto all = guide_.all;
        const auto meas = guide_.meas;
        const auto raw = guide_.raw;
        return finishSectionFit(k, meas, all, true, raw);
    }
    // Al siguiente: el haz a donde se espera (desplazamiento con uno marcado, ajuste con dos); sin tocar Z
    const auto &plan = model_->sectionPlan();
    const size_t next = guide_.order[guide_.step];
    const geo::Point p = calib::predictFiducial(plan.fiducials, guide_.meas, next);
    if (!moveXY(p.x - o.x(), p.y - o.y())) {
        cancelGuidedFiducials();
        return false;
    }
    emit laserPointerRequested(true);   // (por si GRBL lo apagó en el G0)
    guideAdvance();
    return true;
}

bool CalibrationPage::storeLaserCalHole()
{
    if (!link_ || !link_->isConnected()) {
        popup::warning(this, QStringLiteral("Desfase láser↔husillo"), QStringLiteral("Conecte la máquina."));
        return false;
    }
    // Posición de máquina: sigue valiendo aunque después se cambie el cero de trabajo
    const QVector3D p = link_->workPosition() + link_->workOffset();
    laserCalHole_ = geo::Point(p.x(), p.y());
    result_->setText(QStringLiteral("Agujero guardado. Suba la herramienta, encienda el puntero, centre el haz en el agujero "
                                    "(sin mover la placa) y pulse «El haz está en el agujero»."));
    updateLaserOffsetInfo();
    return true;
}

bool CalibrationPage::finishLaserCalibration()
{
    if (!laserCalHole_ || !link_ || !link_->isConnected())
        return false;
    const QVector3D p = link_->workPosition() + link_->workOffset();
    const auto est = calib::estimateToolOffset({*laserCalHole_}, {geo::Point(p.x(), p.y())});
    if (!est.ok) {
        popup::warning(this, QStringLiteral("Desfase láser↔husillo"), QString::fromStdString(est.message));
        return false;
    }
    if (!popup::question(this, QStringLiteral("Desfase láser↔husillo"),
                         QStringLiteral("Desfase medido: X %1 / Y %2 mm (el punto del láser está ahí respecto al husillo).\n\n"
                                        "¿Guardarlo en el perfil de máquina?")
                             .arg(num(est.dx, 3), num(est.dy, 3)),
                         true))
        return false;
    laserCalHole_.reset();
    saveLaserOffset(est.dx, est.dy, now());
    result_->setText(QStringLiteral("Desfase láser↔husillo guardado: X %1, Y %2 mm.").arg(num(est.dx, 3), num(est.dy, 3)));
    return true;
}

// --- Reutilizar una alineación (la placa no se movió) ------------------------------------
bool CalibrationPage::applyStoredAlignment(int k, const calib::RigidFit &fit, const std::string &source, double wcoX,
                                           double wcoY, bool wcoKnown)
{
    auto plan = model_->sectionPlan();
    if (!plan.enabled || k < 0 || k >= static_cast<int>(plan.sections.size()) || !fit.ok)
        return false;
    setSectionChoice(k);
    const QVector3D wco = link_->workOffset();
    const bool nowKnown = link_->isConnected();
    if (wcoKnown && nowKnown) {
        const double dx = wco.x() - wcoX, dy = wco.y() - wcoY;
        if (std::hypot(dx, dy) > 0.01) {
            // Se volvió a fijar el cero XY: la alineación medida ya no corresponde
            if (!popup::question(this, QStringLiteral("Alineación de la sección %1").arg(k + 1),
                                 QStringLiteral("El cero de trabajo XY cambió desde que se midió la alineación (%1): se movió "
                                                "%2 mm en X y %3 mm en Y. Así la alineación ya no vale: lo seguro es medir los "
                                                "fiduciales.\n\n¿Usarla igualmente?")
                                     .arg(QString::fromStdString(source), num(dx), num(dy)),
                                 false))
                return false;
        }
    } else if (!assumedStillWarned_) {
        assumedStillWarned_ = true;
        popup::info(this, QStringLiteral("Alineación de la sección %1").arg(k + 1),
                    QStringLiteral("No se puede comprobar el cero de trabajo de entonces: se supone que ni la placa ni el cero "
                                   "XY se movieron desde la medición (%1).")
                        .arg(QString::fromStdString(source)));
    }
    if (!confirmReplaceAlignment(k))
        return false;
    auto &s = plan.sections[static_cast<size_t>(k)];
    s.fit = fit;
    s.fiducials.clear();
    s.fitSource = source;
    s.wcoX = wcoX, s.wcoY = wcoY, s.wcoKnown = wcoKnown;
    model_->setSectionPlan(plan);
    result_->setText(QStringLiteral("Sección %1: alineación «%2» (sin medir los fiduciales). Se supone que la placa no se movió.")
                         .arg(k + 1)
                         .arg(QString::fromStdString(source)));
    refreshSectionsTab();
    return true;
}

bool CalibrationPage::confirmReplaceAlignment(int k)
{
    const auto &plan = model_->sectionPlan();
    if (k < 0 || k >= static_cast<int>(plan.sections.size()))
        return true;
    const auto &s = plan.sections[static_cast<size_t>(k)];
    if (!s.fit.ok || s.cut)
        return true;
    return popup::question(this, QStringLiteral("Sección %1").arg(k + 1),
                           QStringLiteral("La sección %1 ya tiene una alineación (%2). Si sigue, se sustituye; la anterior se "
                                          "puede recuperar con Edición → Deshacer o asignando la nueva medición a otra "
                                          "sección.\n\n¿Seguir?")
                               .arg(k + 1)
                               .arg(QString::fromStdString(s.fitSource.empty() ? std::string("fiduciales") : s.fitSource)),
                           true);
}

bool CalibrationPage::canAssignLastMeasurement(int k) const
{
    const auto &plan = model_->sectionPlan();
    return plan.enabled && plan.lastFit.ok && plan.lastFitSection >= 0
           && plan.lastFitSection < static_cast<int>(plan.sections.size()) && k >= 0
           && k < static_cast<int>(plan.sections.size()) && k != plan.lastFitSection;
}

bool CalibrationPage::assignLastMeasurement(int k)
{
    auto plan = model_->sectionPlan();
    const int from = plan.lastFitSection;
    std::string why;
    const calib::SectionPlan before = plan;
    if (!calib::assignLastMeasurement(plan, k, &why)) {
        popup::warning(this, QStringLiteral("Secciones"), QString::fromStdString(why));
        return false;
    }
    assignUndo_ = before;
    setSectionChoice(k);
    model_->setSectionPlan(plan);
    result_->setText(QStringLiteral("La medición de los fiduciales (guardada en la sección %1) pasa a la sección %2; la "
                                    "sección %1 vuelve a como estaba antes de medir. «Deshacer la asignación» lo revierte.")
                         .arg(from + 1)
                         .arg(k + 1));
    refreshSectionsTab();
    return true;
}

bool CalibrationPage::undoAssignMeasurement()
{
    if (!assignUndo_)
        return false;
    // Solo las alineaciones y la última medición: lo demás del plan (lo cortado, las secciones) se queda
    auto plan = model_->sectionPlan();
    const calib::SectionPlan &b = *assignUndo_;
    if (plan.sections.size() != b.sections.size()) {
        assignUndo_.reset();
        popup::warning(this, QStringLiteral("Secciones"),
                       QStringLiteral("Las secciones cambiaron desde la asignación: use Edición → Deshacer."));
        refreshSectionsTab();
        return false;
    }
    for (size_t i = 0; i < plan.sections.size(); ++i) {
        auto &s = plan.sections[i];
        const auto &o = b.sections[i];
        s.fiducials = o.fiducials, s.fit = o.fit, s.fitSource = o.fitSource;
        s.wcoX = o.wcoX, s.wcoY = o.wcoY, s.wcoKnown = o.wcoKnown;
    }
    plan.lastFitSection = b.lastFitSection, plan.lastFitSource = b.lastFitSource;
    plan.lastFiducials = b.lastFiducials, plan.lastFitPrevious = b.lastFitPrevious;
    const int back = b.lastFitSection;
    assignUndo_.reset();
    if (back >= 0)
        setSectionChoice(back);
    model_->setSectionPlan(plan);
    result_->setText(QStringLiteral("Asignación deshecha: la medición vuelve a la sección %1.").arg(back + 1));
    refreshSectionsTab();
    return true;
}

bool CalibrationPage::useFirstEdgesAlignment(int k)
{
    const auto &plan = model_->sectionPlan();
    if (!plan.firstEdges.measured) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Mida antes los bordes inferior e izquierdo (1a)."));
        return false;
    }
    calib::RigidFit fit;
    fit.ok = true;
    fit.t = plan.firstEdges.t;
    return applyStoredAlignment(k, fit, "bordes 1a", plan.firstWcoX, plan.firstWcoY, plan.firstWcoKnown);
}

bool CalibrationPage::reuseLastAlignment(int k)
{
    const auto plan = model_->sectionPlan();
    if (!plan.lastFit.ok) {
        popup::warning(this, QStringLiteral("Secciones"), QStringLiteral("Todavía no hay ninguna alineación medida."));
        return false;
    }
    return applyStoredAlignment(k, plan.lastFit, "reutilizada (" + plan.lastFitSource + ")", plan.lastWcoX, plan.lastWcoY,
                                plan.lastWcoKnown);
}

} // namespace adza::app
