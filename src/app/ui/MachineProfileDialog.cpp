// SPDX-License-Identifier: MIT
#include "MachineProfileDialog.h"

#include "services/MachineProfileStore.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QVBoxLayout>

#include <cmath>

namespace adza::app {

using namespace adza::machine;

namespace {

QDoubleSpinBox *spin(double min, double max, int dec, const QString &suffix, const QString &tip = {})
{
    auto *s = new QDoubleSpinBox;
    s->setRange(min, max);
    s->setDecimals(dec);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    s->setAccelerated(true);
    if (!tip.isEmpty())
        s->setToolTip(tip);
    return s;
}

QString capabilityText(const ProbeConfig &p)
{
    if (p.type == ProbeType::Continuity)
        return QStringLiteral(
            "Mide <b>Z</b> por contacto eléctrico (pinza en la herramienta y cable al cobre o a una placa). "
            "<b>No</b> puede medir bordes ni paredes de agujeros en FR-4, porque no son conductores. "
            "Adecuada para el cero de Z y el mapa de alturas sobre cobre.");
    return QStringLiteral(
        "Mide <b>X, Y y Z</b> sobre cualquier material. Adecuada para centros de fiduciales "
        "(varios toques y ajuste de círculo) y bordes. Requiere el diámetro real de la punta "
        "y el desfase Z respecto a la fresa.");
}

} // namespace

MachineProfileDialog::MachineProfileDialog(MachineProfileStore *store, QWidget *parent)
    : QDialog(parent), store_(store)
{
    setWindowTitle(QStringLiteral("Perfiles de máquina"));
    resize(980, 720);

    auto *root = new QVBoxLayout(this);
    auto *split = new QSplitter;
    root->addWidget(split, 1);

    // --- Lista de perfiles -------------------------------------------------
    auto *left = new QWidget;
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->addWidget(new QLabel(QStringLiteral("<b>Máquinas guardadas</b>")));
    list_ = new QListWidget;
    ll->addWidget(list_, 1);
    auto *lb = new QHBoxLayout;
    btnNew_ = new QPushButton(QStringLiteral("Nueva"));
    btnDuplicate_ = new QPushButton(QStringLiteral("Duplicar"));
    btnDelete_ = new QPushButton(QStringLiteral("Eliminar"));
    lb->addWidget(btnNew_);
    lb->addWidget(btnDuplicate_);
    lb->addWidget(btnDelete_);
    ll->addLayout(lb);
    activeLabel_ = new QLabel;
    activeLabel_->setWordWrap(true);
    ll->addWidget(activeLabel_);
    split->addWidget(left);

    // --- Editor ------------------------------------------------------------
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    editor_ = new QWidget;
    auto *el = new QVBoxLayout(editor_);
    scroll->setWidget(editor_);
    split->addWidget(scroll);
    split->setStretchFactor(1, 1);
    split->setSizes({240, 740});

    auto *gGeneral = new QGroupBox(QStringLiteral("General"));
    auto *fg = new QFormLayout(gGeneral);
    name_ = new QLineEdit;
    model_ = new QLineEdit;
    firmware_ = new QLineEdit;
    controller_ = new QComboBox;
    controller_->addItem(QString::fromUtf8(controllerName(ControllerType::Grbl11)));
    controller_->setToolTip(QStringLiteral("Por ahora solo se admite GRBL 1.1 (incluidas placas de 32 bits compatibles con 1.1h)."));
    baud_ = new QComboBox;
    baud_->setEditable(true);
    baud_->addItems({"115200", "250000", "57600", "38400", "9600"});
    fg->addRow(QStringLiteral("Nombre:"), name_);
    fg->addRow(QStringLiteral("Modelo:"), model_);
    fg->addRow(QStringLiteral("Controlador:"), controller_);
    fg->addRow(QStringLiteral("Notas de firmware:"), firmware_);
    fg->addRow(QStringLiteral("Velocidad serie (baudios):"), baud_);
    el->addWidget(gGeneral);

    auto *gArea = new QGroupBox(QStringLiteral("Área útil (recorrido de los ejes)"));
    auto *fa = new QFormLayout(gArea);
    travelX_ = spin(1, 5000, 2, QStringLiteral(" mm"));
    travelY_ = spin(1, 5000, 2, QStringLiteral(" mm"));
    travelZ_ = spin(1, 1000, 2, QStringLiteral(" mm"));
    homing_ = new QCheckBox(QStringLiteral("La máquina tiene finales de carrera y ciclo de homing ($22=1)"));
    fa->addRow(QStringLiteral("X:"), travelX_);
    fa->addRow(QStringLiteral("Y:"), travelY_);
    fa->addRow(QStringLiteral("Z:"), travelZ_);
    fa->addRow(homing_);
    el->addWidget(gArea);

    auto *gMove = new QGroupBox(QStringLiteral("Movimiento, husillo y seguridad"));
    auto *fm = new QFormLayout(gMove);
    feedXY_ = spin(1, 50000, 0, QStringLiteral(" mm/min"), QStringLiteral("Debe coincidir o ser menor que $110/$111 del controlador."));
    feedZ_ = spin(1, 20000, 0, QStringLiteral(" mm/min"), QStringLiteral("Debe coincidir o ser menor que $112 del controlador."));
    rpmMin_ = spin(0, 100000, 0, QStringLiteral(" RPM"), QStringLiteral("$31 del controlador."));
    rpmMax_ = spin(1, 100000, 0, QStringLiteral(" RPM"), QStringLiteral("$30 del controlador."));
    safeZ_ = spin(0.1, 100, 2, QStringLiteral(" mm"), QStringLiteral("Altura segura por defecto sobre la superficie del material."));
    fm->addRow(QStringLiteral("Avance máximo XY:"), feedXY_);
    fm->addRow(QStringLiteral("Avance máximo Z:"), feedZ_);
    fm->addRow(QStringLiteral("Husillo mínimo:"), rpmMin_);
    fm->addRow(QStringLiteral("Husillo máximo:"), rpmMax_);
    fm->addRow(QStringLiteral("Altura segura:"), safeZ_);
    toolChangeZ_ = spin(0.1, 1000, 2, QStringLiteral(" mm"),
                        QStringLiteral("Altura sobre el cero de trabajo a la que se sube la herramienta en las pausas\n"
                                       "(cambio de herramienta) y al terminar. Debe dejar sitio para sacar la fresa."));
    spinup_ = spin(0, 60, 1, QStringLiteral(" s"), QStringLiteral("Espera (G4) tras encender el husillo, antes de cortar."));
    laserMaxS_ = spin(1, 100000, 0, QString(),
                      QStringLiteral("Valor S de la potencia máxima del láser ($30 con el módulo láser y $32=1).\n"
                                     "La potencia de cada herramienta láser (%) se convierte a S con este valor."));
    fm->addRow(QStringLiteral("Altura de cambio de herramienta:"), toolChangeZ_);
    fm->addRow(QStringLiteral("Espera de arranque del husillo:"), spinup_);
    laserShares_ = new QCheckBox(QStringLiteral("El láser usa la misma escala que el husillo ($30 compartido)"));
    laserShares_->setObjectName(QStringLiteral("laserComparteHusillo"));
    laserShares_->setToolTip(QStringLiteral("La potencia máxima del láser es la S del husillo máximo y $30 no se cambia "
                                            "al pasar de fresa a láser."));
    laserPointerS_ = spin(0, 100000, 0, QString(),
                          QStringLiteral("Valor S del puntero láser: potencia mínima visible para centrar el láser y\n"
                                         "marcar bordes (M3 S…)."));
    laserPointerS_->setObjectName(QStringLiteral("sPunteroLaser"));
    autoLaser_ = new QCheckBox(QStringLiteral("Cambiar el modo láser de GRBL ($32) automáticamente"));
    autoLaser_->setObjectName(QStringLiteral("modoLaserAutomatico"));
    autoLaser_->setToolTip(QStringLiteral("Dispositivo envía $32=1 antes de los archivos de láser y $32=0 antes de los "
                                          "de fresa."));
    fm->addRow(QString(), laserShares_);
    fm->addRow(QStringLiteral("S máximo del láser:"), laserMaxS_);
    fm->addRow(QStringLiteral("S del puntero láser:"), laserPointerS_);
    fm->addRow(QString(), autoLaser_);
    // Desfase láser↔husillo (se calibra en Calibración → Secciones; aquí se puede ver o corregir)
    laserOffX_ = spin(-500, 500, 3, QStringLiteral(" mm"),
                      QStringLiteral("Desfase X del punto del láser respecto al husillo (láser = husillo + desfase).\n"
                                     "Se calibra en Calibración → Secciones → Desfase láser↔husillo."));
    laserOffX_->setObjectName(QStringLiteral("desfaseLaserX"));
    laserOffY_ = spin(-500, 500, 3, QStringLiteral(" mm"), laserOffX_->toolTip().replace(QStringLiteral("Desfase X"),
                                                                                          QStringLiteral("Desfase Y")));
    laserOffY_->setObjectName(QStringLiteral("desfaseLaserY"));
    {
        auto *row = new QHBoxLayout;
        row->addWidget(new QLabel(QStringLiteral("X")));
        row->addWidget(laserOffX_, 1);
        row->addWidget(new QLabel(QStringLiteral("Y")));
        row->addWidget(laserOffY_, 1);
        fm->addRow(QStringLiteral("Desfase láser↔husillo:"), row);
    }
    laserOffInfo_ = new QLabel;
    laserOffInfo_->setObjectName(QStringLiteral("infoDesfaseLaser"));
    laserOffInfo_->setWordWrap(true);
    fm->addRow(QString(), laserOffInfo_);
    connect(laserShares_, &QCheckBox::toggled, this, [this](bool on) {
        laserMaxS_->setEnabled(!on);
        if (on)
            laserMaxS_->setValue(rpmMax_->value());
    });
    connect(rpmMax_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (laserShares_->isChecked())
            laserMaxS_->setValue(v);
    });
    el->addWidget(gMove);

    auto *gDyn = new QGroupBox(QStringLiteral("Dinámica (para estimar el tiempo de mecanizado)"));
    auto *fd = new QFormLayout(gDyn);
    accelXY_ = spin(1, 20000, 0, QStringLiteral(" mm/s²"), QStringLiteral("$120/$121 del controlador."));
    accelZ_ = spin(1, 20000, 0, QStringLiteral(" mm/s²"), QStringLiteral("$122 del controlador."));
    junction_ = spin(0.001, 1, 3, QStringLiteral(" mm"), QStringLiteral("$11 del controlador (desviación de unión)."));
    fd->addRow(QStringLiteral("Aceleración XY:"), accelXY_);
    fd->addRow(QStringLiteral("Aceleración Z:"), accelZ_);
    fd->addRow(QStringLiteral("Desviación de unión:"), junction_);
    el->addWidget(gDyn);

    // --- Sondas ------------------------------------------------------------
    auto *gProbe = new QGroupBox(QStringLiteral("Sondas"));
    auto *pv = new QVBoxLayout(gProbe);
    auto *ph = new QHBoxLayout;
    probes_ = new QListWidget;
    probes_->setMaximumHeight(110);
    ph->addWidget(probes_, 1);
    auto *pbtn = new QVBoxLayout;
    btnAddCont_ = new QPushButton(QStringLiteral("Añadir continuidad"));
    btnAdd3D_ = new QPushButton(QStringLiteral("Añadir sonda 3D"));
    btnRemoveProbe_ = new QPushButton(QStringLiteral("Quitar"));
    pbtn->addWidget(btnAddCont_);
    pbtn->addWidget(btnAdd3D_);
    pbtn->addWidget(btnRemoveProbe_);
    pbtn->addStretch();
    ph->addLayout(pbtn);
    pv->addLayout(ph);
    auto *actRow = new QFormLayout;
    activeProbe_ = new QComboBox;
    activeProbe_->setToolTip(QStringLiteral("Sonda que se usará por defecto en la calibración. Cada operación de medición podrá elegir otra compatible."));
    actRow->addRow(QStringLiteral("Sonda activa:"), activeProbe_);
    pv->addLayout(actRow);

    probeForm_ = new QWidget;
    auto *pf = new QFormLayout(probeForm_);
    pf->setContentsMargins(0, 6, 0, 0);
    probeName_ = new QLineEdit;
    probeType_ = new QComboBox;
    probeType_->addItem(QString::fromUtf8(probeTypeName(ProbeType::Continuity)), static_cast<int>(ProbeType::Continuity));
    probeType_->addItem(QString::fromUtf8(probeTypeName(ProbeType::Mechanical3D)), static_cast<int>(ProbeType::Mechanical3D));
    probeEnabled_ = new QCheckBox(QStringLiteral("Disponible"));
    tipDia_ = spin(0, 20, 3, QStringLiteral(" mm"), QStringLiteral("3D: diámetro real de la bola (medido). Continuidad: diámetro de la herramienta que hace contacto."));
    plate_ = spin(0, 50, 3, QStringLiteral(" mm"), QStringLiteral("Espesor de la placa de contacto. 0 si se toca directamente el cobre de la PCB."));
    zOffset_ = spin(-100, 100, 3, QStringLiteral(" mm"), QStringLiteral("Diferencia de longitud entre la sonda y la fresa (para la sonda 3D)."));
    seek_ = spin(1, 2000, 0, QStringLiteral(" mm/min"));
    latch_ = spin(1, 1000, 0, QStringLiteral(" mm/min"));
    maxTravel_ = spin(0.1, 200, 2, QStringLiteral(" mm"));
    retract_ = spin(0, 50, 2, QStringLiteral(" mm"));
    repeat_ = spin(0, 1, 4, QStringLiteral(" mm"), QStringLiteral("Repetibilidad medida (desviación típica). 0 = no medida."));
    probeCaps_ = new QLabel;
    probeCaps_->setWordWrap(true);
    probeCaps_->setStyleSheet(QStringLiteral("color:gray;"));
    pf->addRow(QStringLiteral("Nombre:"), probeName_);
    pf->addRow(QStringLiteral("Tipo:"), probeType_);
    pf->addRow(QString(), probeEnabled_);
    pf->addRow(QStringLiteral("Diámetro de la punta:"), tipDia_);
    pf->addRow(QStringLiteral("Espesor de placa:"), plate_);
    pf->addRow(QStringLiteral("Desfase Z:"), zOffset_);
    pf->addRow(QStringLiteral("Avance de búsqueda:"), seek_);
    pf->addRow(QStringLiteral("Avance lento:"), latch_);
    pf->addRow(QStringLiteral("Recorrido máximo:"), maxTravel_);
    pf->addRow(QStringLiteral("Retroceso:"), retract_);
    pf->addRow(QStringLiteral("Repetibilidad:"), repeat_);
    pf->addRow(probeCaps_);
    pv->addWidget(probeForm_);
    el->addWidget(gProbe);

    auto *gVal = new QGroupBox(QStringLiteral("Validación"));
    auto *vv = new QVBoxLayout(gVal);
    validation_ = new QLabel;
    validation_->setWordWrap(true);
    validation_->setTextFormat(Qt::RichText);
    vv->addWidget(validation_);
    el->addWidget(gVal);
    el->addStretch();

    // --- Botones -----------------------------------------------------------
    auto *bb = new QHBoxLayout;
    btnSave_ = new QPushButton(QStringLiteral("Guardar"));
    btnSave_->setDefault(true);
    btnActivate_ = new QPushButton(QStringLiteral("Usar como máquina activa"));
    auto *btnClose = new QPushButton(QStringLiteral("Cerrar"));
    bb->addStretch();
    bb->addWidget(btnActivate_);
    bb->addWidget(btnSave_);
    bb->addWidget(btnClose);
    root->addLayout(bb);

    // --- Conexiones ----------------------------------------------------------
    connect(btnClose, &QPushButton::clicked, this, &QDialog::reject);
    connect(btnSave_, &QPushButton::clicked, this, &MachineProfileDialog::save);
    connect(btnActivate_, &QPushButton::clicked, this, [this] {
        if (dirty_ && !save())
            return;
        if (originalName_.isEmpty())
            return;
        store_->setActiveName(originalName_);
        reloadList(originalName_);
        emit profilesChanged();
    });
    connect(list_, &QListWidget::currentTextChanged, this, [this](const QString &name) {
        if (loading_ || name.isEmpty() || name == originalName_)
            return;
        if (!confirmDiscard()) {
            loading_ = true;
            auto items = list_->findItems(originalName_, Qt::MatchExactly);
            if (!items.isEmpty())
                list_->setCurrentItem(items.first());
            loading_ = false;
            return;
        }
        loadProfile(name);
    });
    connect(btnNew_, &QPushButton::clicked, this, [this] {
        if (!confirmDiscard())
            return;
        current_ = MachineProfile{};
        current_.name = uniqueName(QStringLiteral("Nueva máquina")).toStdString();
        current_.probes = {defaultContinuityProbe()};
        current_.activeProbe = 0;
        originalName_.clear();
        populate();
        setDirty(true);
    });
    connect(btnDuplicate_, &QPushButton::clicked, this, [this] {
        if (!confirmDiscard())
            return;
        collect();
        current_.name = uniqueName(QString::fromStdString(current_.name) + QStringLiteral(" (copia)")).toStdString();
        originalName_.clear();
        populate();
        setDirty(true);
    });
    connect(btnDelete_, &QPushButton::clicked, this, [this] {
        if (originalName_.isEmpty())
            return;
        if (QMessageBox::question(this, QStringLiteral("Eliminar perfil"),
                                  QStringLiteral("¿Eliminar el perfil «%1»? No se puede deshacer.").arg(originalName_))
            != QMessageBox::Yes)
            return;
        store_->remove(originalName_);
        store_->ensureDefault();
        dirty_ = false;
        originalName_.clear();
        reloadList();
        emit profilesChanged();
    });

    // Cualquier cambio en el formulario general marca el perfil como modificado
    for (auto *le : {name_, model_, firmware_})
        connect(le, &QLineEdit::textEdited, this, [this] { setDirty(); });
    for (auto *sp : {travelX_, travelY_, travelZ_, feedXY_, feedZ_, rpmMin_, rpmMax_, safeZ_, accelXY_, accelZ_,
                     junction_, toolChangeZ_, spinup_, laserMaxS_, laserPointerS_, laserOffX_, laserOffY_})
        connect(sp, &QDoubleSpinBox::valueChanged, this, [this] { setDirty(); });
    for (auto *c : {laserShares_, autoLaser_})
        connect(c, &QCheckBox::toggled, this, [this] { setDirty(); });
    connect(homing_, &QCheckBox::toggled, this, [this] { setDirty(); });
    connect(baud_, &QComboBox::currentTextChanged, this, [this] { setDirty(); });
    connect(activeProbe_, &QComboBox::currentIndexChanged, this, [this] { setDirty(); });

    // Sondas
    connect(probes_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (loading_)
            return;
        collectProbe();
        probeIndex_ = row;
        populateProbe();
    });
    for (auto *sp : {tipDia_, plate_, zOffset_, seek_, latch_, maxTravel_, retract_, repeat_})
        connect(sp, &QDoubleSpinBox::valueChanged, this, [this] {
            if (!loading_) {
                collectProbe();
                setDirty();
            }
        });
    connect(probeName_, &QLineEdit::textEdited, this, [this] {
        collectProbe();
        refreshProbeList();
        setDirty();
    });
    connect(probeEnabled_, &QCheckBox::toggled, this, [this] {
        if (!loading_) {
            collectProbe();
            setDirty();
        }
    });
    connect(probeType_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_)
            return;
        collectProbe();
        populateProbe();
        setDirty();
    });
    connect(btnAddCont_, &QPushButton::clicked, this, [this] {
        collectProbe();
        current_.probes.push_back(defaultContinuityProbe());
        probeIndex_ = static_cast<int>(current_.probes.size()) - 1;
        refreshProbeList();
        populateProbe();
        setDirty();
    });
    connect(btnAdd3D_, &QPushButton::clicked, this, [this] {
        collectProbe();
        current_.probes.push_back(default3DProbe());
        probeIndex_ = static_cast<int>(current_.probes.size()) - 1;
        refreshProbeList();
        populateProbe();
        setDirty();
    });
    connect(btnRemoveProbe_, &QPushButton::clicked, this, [this] {
        if (probeIndex_ < 0 || probeIndex_ >= static_cast<int>(current_.probes.size()))
            return;
        current_.probes.erase(current_.probes.begin() + probeIndex_);
        if (current_.activeProbe >= static_cast<int>(current_.probes.size()))
            current_.activeProbe = static_cast<int>(current_.probes.size()) - 1;
        probeIndex_ = std::min(probeIndex_, static_cast<int>(current_.probes.size()) - 1);
        refreshProbeList();
        populateProbe();
        setDirty();
    });

    // Nombres de objeto (usados por las pruebas automatizadas de interfaz)
    name_->setObjectName(QStringLiteral("nombre"));
    travelX_->setObjectName(QStringLiteral("recorridoX"));
    rpmMin_->setObjectName(QStringLiteral("rpmMin"));
    rpmMax_->setObjectName(QStringLiteral("rpmMax"));
    btnSave_->setObjectName(QStringLiteral("guardar"));
    btnAdd3D_->setObjectName(QStringLiteral("anadir3d"));
    probes_->setObjectName(QStringLiteral("sondas"));
    tipDia_->setObjectName(QStringLiteral("diametroPunta"));
    validation_->setObjectName(QStringLiteral("validacion"));

    store_->ensureDefault();
    reloadList(store_->activeName());
}

QString MachineProfileDialog::uniqueName(const QString &base) const
{
    const QStringList names = store_->names();
    QString n = base;
    for (int i = 2; names.contains(n) || n == QString::fromStdString(current_.name); ++i)
        n = QStringLiteral("%1 %2").arg(base).arg(i);
    return n;
}

void MachineProfileDialog::reloadList(const QString &select)
{
    loading_ = true;
    list_->clear();
    const QString active = store_->activeName();
    for (const QString &n : store_->names()) {
        auto *it = new QListWidgetItem(n, list_);
        if (n == active) {
            QFont f = it->font();
            f.setBold(true);
            it->setFont(f);
            it->setToolTip(QStringLiteral("Máquina activa"));
        }
    }
    activeLabel_->setText(active.isEmpty() ? QStringLiteral("Sin máquina activa")
                                           : QStringLiteral("Activa: <b>%1</b>").arg(active.toHtmlEscaped()));
    loading_ = false;
    QString target = select.isEmpty() ? active : select;
    auto items = list_->findItems(target, Qt::MatchExactly);
    if (items.isEmpty() && list_->count() > 0)
        items = {list_->item(0)};
    if (!items.isEmpty()) {
        loading_ = true;
        list_->setCurrentItem(items.first());
        loading_ = false;
        loadProfile(items.first()->text());
    }
}

void MachineProfileDialog::loadProfile(const QString &name)
{
    QString err;
    MachineProfile p;
    if (!store_->load(name, p, &err)) {
        QMessageBox::warning(this, QStringLiteral("Perfil"), err);
        return;
    }
    if (!err.isEmpty())
        QMessageBox::information(this, QStringLiteral("Perfil"), err);
    current_ = p;
    originalName_ = name;
    populate();
    setDirty(false);
}

void MachineProfileDialog::populate()
{
    loading_ = true;
    name_->setText(QString::fromStdString(current_.name));
    model_->setText(QString::fromStdString(current_.model));
    firmware_->setText(QString::fromStdString(current_.firmwareNotes));
    baud_->setCurrentText(QString::number(current_.baudRate));
    travelX_->setValue(current_.travelX);
    travelY_->setValue(current_.travelY);
    travelZ_->setValue(current_.travelZ);
    homing_->setChecked(current_.homingAvailable);
    feedXY_->setValue(current_.maxFeedXY);
    feedZ_->setValue(current_.maxFeedZ);
    rpmMin_->setValue(current_.spindleMinRpm);
    rpmMax_->setValue(current_.spindleMaxRpm);
    safeZ_->setValue(current_.safeZ);
    accelXY_->setValue(current_.accelXY);
    accelZ_->setValue(current_.accelZ);
    junction_->setValue(current_.junctionDeviation);
    toolChangeZ_->setValue(current_.toolChangeZ);
    spinup_->setValue(current_.spindleSpinup);
    laserMaxS_->setValue(current_.laserMaxS);
    laserShares_->setChecked(current_.laserSharesSpindleMax);
    laserMaxS_->setEnabled(!current_.laserSharesSpindleMax);
    if (current_.laserSharesSpindleMax)
        laserMaxS_->setValue(current_.spindleMaxRpm);
    laserPointerS_->setValue(current_.laserPointerS);
    autoLaser_->setChecked(current_.autoLaserMode);
    laserOffX_->setValue(current_.laserOffsetX);
    laserOffY_->setValue(current_.laserOffsetY);
    laserOffInfo_->setText(current_.laserOffsetKnown()
                               ? QStringLiteral("Calibrado: %1.").arg(QString::fromStdString(current_.laserOffsetDate))
                               : QStringLiteral("Sin calibrar."));
    probeIndex_ = current_.probes.empty() ? -1 : std::max(0, current_.activeProbe);
    loading_ = false;
    refreshProbeList();
    populateProbe();
    validateNow();
}

void MachineProfileDialog::collect()
{
    current_.name = name_->text().trimmed().toStdString();
    current_.model = model_->text().trimmed().toStdString();
    current_.firmwareNotes = firmware_->text().trimmed().toStdString();
    current_.controller = ControllerType::Grbl11;
    current_.baudRate = baud_->currentText().toInt();
    current_.travelX = travelX_->value();
    current_.travelY = travelY_->value();
    current_.travelZ = travelZ_->value();
    current_.homingAvailable = homing_->isChecked();
    current_.maxFeedXY = feedXY_->value();
    current_.maxFeedZ = feedZ_->value();
    current_.spindleMinRpm = rpmMin_->value();
    current_.spindleMaxRpm = rpmMax_->value();
    current_.safeZ = safeZ_->value();
    current_.accelXY = accelXY_->value();
    current_.accelZ = accelZ_->value();
    current_.junctionDeviation = junction_->value();
    current_.toolChangeZ = toolChangeZ_->value();
    current_.spindleSpinup = spinup_->value();
    current_.laserMaxS = laserMaxS_->value();
    current_.laserSharesSpindleMax = laserShares_->isChecked();
    current_.laserPointerS = laserPointerS_->value();
    current_.autoLaserMode = autoLaser_->isChecked();
    if (std::fabs(laserOffX_->value() - current_.laserOffsetX) > 1e-9 || std::fabs(laserOffY_->value() - current_.laserOffsetY) > 1e-9) {
        // Corregido a mano: vale como calibrado salvo que se deje en 0, 0
        current_.laserOffsetX = laserOffX_->value();
        current_.laserOffsetY = laserOffY_->value();
        current_.laserOffsetDate = std::hypot(current_.laserOffsetX, current_.laserOffsetY) < 1e-9 ? std::string()
                                                                                                    : std::string("introducido a mano");
    }
    current_.activeProbe = activeProbe_->currentIndex();
    collectProbe();
}

void MachineProfileDialog::refreshProbeList()
{
    loading_ = true;
    const int active = current_.activeProbe;
    probes_->clear();
    activeProbe_->clear();
    for (const auto &p : current_.probes) {
        const QString label = QStringLiteral("%1 — %2").arg(QString::fromStdString(p.name),
                                                             QString::fromUtf8(probeTypeName(p.type)));
        probes_->addItem(label);
        activeProbe_->addItem(label);
    }
    activeProbe_->setCurrentIndex(std::min(active, activeProbe_->count() - 1));
    probes_->setCurrentRow(probeIndex_);
    loading_ = false;
}

void MachineProfileDialog::populateProbe()
{
    const bool valid = probeIndex_ >= 0 && probeIndex_ < static_cast<int>(current_.probes.size());
    probeForm_->setEnabled(valid);
    btnRemoveProbe_->setEnabled(valid);
    if (!valid) {
        probeCaps_->clear();
        return;
    }
    loading_ = true;
    const auto &p = current_.probes[probeIndex_];
    probeName_->setText(QString::fromStdString(p.name));
    probeType_->setCurrentIndex(probeType_->findData(static_cast<int>(p.type)));
    probeEnabled_->setChecked(p.enabled);
    tipDia_->setValue(p.tipDiameter);
    plate_->setValue(p.plateThickness);
    zOffset_->setValue(p.zOffset);
    seek_->setValue(p.seekFeed);
    latch_->setValue(p.latchFeed);
    maxTravel_->setValue(p.maxTravel);
    retract_->setValue(p.retract);
    repeat_->setValue(p.repeatability);
    // Campos que no aplican al tipo
    plate_->setEnabled(p.type == ProbeType::Continuity);
    zOffset_->setEnabled(p.type == ProbeType::Mechanical3D);
    probeCaps_->setText(capabilityText(p));
    loading_ = false;
}

void MachineProfileDialog::collectProbe()
{
    if (loading_ || probeIndex_ < 0 || probeIndex_ >= static_cast<int>(current_.probes.size()))
        return;
    auto &p = current_.probes[probeIndex_];
    p.name = probeName_->text().trimmed().toStdString();
    p.type = static_cast<ProbeType>(probeType_->currentData().toInt());
    p.enabled = probeEnabled_->isChecked();
    p.tipDiameter = tipDia_->value();
    p.plateThickness = plate_->value();
    p.zOffset = zOffset_->value();
    p.seekFeed = seek_->value();
    p.latchFeed = latch_->value();
    p.maxTravel = maxTravel_->value();
    p.retract = retract_->value();
    p.repeatability = repeat_->value();
}

void MachineProfileDialog::validateNow()
{
    MachineProfile tmp = current_;
    if (!loading_) {
        collect();
        tmp = current_;
    }
    const auto d = validate(tmp);
    QStringList rows;
    for (const auto &x : d) {
        const QString color = x.severity == Severity::Error ? "#c0392b" : x.severity == Severity::Warning ? "#b9770e" : "gray";
        const QString tag = x.severity == Severity::Error ? "Error" : x.severity == Severity::Warning ? "Aviso" : "Nota";
        rows << QStringLiteral("<span style='color:%1'><b>%2:</b> %3</span>")
                    .arg(color, tag, QString::fromStdString(x.message).toHtmlEscaped());
    }
    validation_->setText(rows.isEmpty() ? QStringLiteral("<span style='color:#1e8449'>Perfil coherente.</span>")
                                        : rows.join(QStringLiteral("<br>")));
    btnSave_->setEnabled(dirty_ && !hasErrors(d));
    btnActivate_->setEnabled(!hasErrors(d));
}

void MachineProfileDialog::setDirty(bool d)
{
    if (loading_)
        return;
    dirty_ = d;
    setWindowTitle(QStringLiteral("Perfiles de máquina") + (dirty_ ? QStringLiteral(" — cambios sin guardar") : QString()));
    validateNow();
}

bool MachineProfileDialog::confirmDiscard()
{
    if (!dirty_)
        return true;
    const auto r = QMessageBox::question(this, QStringLiteral("Cambios sin guardar"),
                                         QStringLiteral("El perfil «%1» tiene cambios sin guardar. ¿Guardarlos?")
                                             .arg(name_->text()),
                                         QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (r == QMessageBox::Cancel)
        return false;
    if (r == QMessageBox::Save)
        return save();
    dirty_ = false;
    return true;
}

bool MachineProfileDialog::save()
{
    collect();
    const auto d = validate(current_);
    if (hasErrors(d)) {
        QMessageBox::warning(this, QStringLiteral("Perfil no válido"),
                             QStringLiteral("Corrija los errores indicados en «Validación» antes de guardar."));
        return false;
    }
    const QString newName = QString::fromStdString(current_.name);
    if (newName != originalName_ && store_->names().contains(newName)) {
        QMessageBox::warning(this, QStringLiteral("Nombre duplicado"),
                             QStringLiteral("Ya existe un perfil llamado «%1».").arg(newName));
        return false;
    }
    QString err;
    if (!store_->save(current_, &err, originalName_)) {
        QMessageBox::warning(this, QStringLiteral("No se pudo guardar"), err);
        return false;
    }
    originalName_ = newName;
    dirty_ = false;
    reloadList(newName);
    emit profilesChanged();
    return true;
}

void MachineProfileDialog::reject()
{
    if (confirmDiscard())
        QDialog::reject();
}

} // namespace adza::app
