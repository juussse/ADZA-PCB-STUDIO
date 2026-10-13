// SPDX-License-Identifier: MIT
#include "OperationEditor.h"

#include "services/ProjectModel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QVBoxLayout>

namespace adza::app {

using cam::OperationType;

namespace {
const char *kSnapshot = "__copia__";

QDoubleSpinBox *spin(double min, double max, int dec, const QString &suffix, const QString &tip = {})
{
    auto *s = new QDoubleSpinBox;
    s->setRange(min, max);
    s->setDecimals(dec);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    if (!tip.isEmpty())
        s->setToolTip(tip);
    return s;
}
} // namespace

OperationEditor::OperationEditor(ProjectModel *model, LibraryFn library, QWidget *parent)
    : QWidget(parent), model_(model), library_(std::move(library))
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    form_ = new QFormLayout;
    v->addLayout(form_);

    type_ = new QLabel;
    name_ = new QLineEdit;
    name_->setObjectName(QStringLiteral("nombreOperacion"));
    side_ = new QComboBox;
    side_->addItem(QStringLiteral("Inferior"), static_cast<int>(board::MachiningSide::Bottom));
    side_->addItem(QStringLiteral("Superior"), static_cast<int>(board::MachiningSide::Top));
    side_->setToolTip(QStringLiteral("Cara que está hacia arriba en la máquina durante esta operación."));
    side_->setObjectName(QStringLiteral("caraOperacion"));
    tool_ = new QComboBox;
    tool_->setObjectName(QStringLiteral("herramientaOperacion"));
    depth_ = spin(0, 10, 3, QStringLiteral(" mm"), QStringLiteral("Profundidad de corte. «De la herramienta» usa la de la biblioteca."));
    depth_->setSpecialValueText(QStringLiteral("De la herramienta"));
    depth_->setSingleStep(0.01);
    depth_->setObjectName(QStringLiteral("profundidadOperacion"));
    overlap_ = spin(0, 90, 0, QStringLiteral(" %"), QStringLiteral("Solapamiento entre pasadas contiguas."));
    passes_ = new QSpinBox;
    passes_->setRange(1, 20);
    passes_->setToolTip(QStringLiteral("Número de pasadas concéntricas alrededor del cobre (más pasadas = aislamiento más ancho)."));
    passes_->setObjectName(QStringLiteral("pasadas"));
    clearance_ = spin(0, 5, 3, QStringLiteral(" mm"), QStringLiteral("Distancia adicional que se deja alrededor del cobre."));
    boundary_ = new QComboBox;
    boundary_->addItem(QStringLiteral("Contorno de la placa"), static_cast<int>(cam::ClearBoundary::Outline));
    boundary_->addItem(QStringLiteral("Todo el material"), static_cast<int>(cam::ClearBoundary::Stock));
    drillTol_ = spin(0, 0.5, 3, QStringLiteral(" mm"), QStringLiteral("Diferencia admisible entre el diámetro de la broca y el del agujero."));
    breakthrough_ = spin(0, 3, 2, QStringLiteral(" mm"), QStringLiteral("Profundidad extra por debajo de la placa (sobre la base de sacrificio)."));
    plated_ = new QCheckBox(QStringLiteral("Metalizados"));
    nonPlated_ = new QCheckBox(QStringLiteral("No metalizados"));
    contourSide_ = new QComboBox;
    contourSide_->addItem(QStringLiteral("Por fuera de la línea"), static_cast<int>(cam::ContourSide::Outside));
    contourSide_->addItem(QStringLiteral("Por dentro de la línea"), static_cast<int>(cam::ContourSide::Inside));
    tabCount_ = new QSpinBox;
    tabCount_->setRange(0, 20);
    tabCount_->setObjectName(QStringLiteral("pestanas"));
    tabWidth_ = spin(0.5, 20, 2, QStringLiteral(" mm"));
    tabHeight_ = spin(0.05, 5, 2, QStringLiteral(" mm"), QStringLiteral("Material que queda en la pestaña."));
    laserMode_ = new QComboBox;
    laserMode_->addItem(QStringLiteral("Relleno: exponer toda la zona a corroer"), static_cast<int>(cam::LaserMode::Fill));
    laserMode_->addItem(QStringLiteral("Anillos: solo alrededor del cobre"), static_cast<int>(cam::LaserMode::Rings));
    rings_ = new QSpinBox;
    rings_->setRange(1, 30);
    hatch_ = spin(-90, 90, 1, QStringLiteral("°"), QStringLiteral("Dirección de las líneas de relleno."));
    invert_ = new QCheckBox(QStringLiteral("Exponer el cobre (resina de polaridad inversa)"));
    widthInfo_ = new QLabel;
    widthInfo_->setWordWrap(true);
    widthInfo_->setStyleSheet(QStringLiteral("color:#555;"));

    form_->addRow(QStringLiteral("Tipo:"), type_);
    form_->addRow(QStringLiteral("Nombre:"), name_);
    form_->addRow(QStringLiteral("Cara:"), side_);
    form_->addRow(QStringLiteral("Herramienta:"), tool_);
    form_->addRow(QString(), widthInfo_);
    form_->addRow(QStringLiteral("Profundidad:"), depth_);
    form_->addRow(QStringLiteral("Solapamiento:"), overlap_);
    form_->addRow(QStringLiteral("Pasadas:"), passes_);
    form_->addRow(QStringLiteral("Distancia al cobre:"), clearance_);
    form_->addRow(QStringLiteral("Límite:"), boundary_);
    form_->addRow(QStringLiteral("Tolerancia de broca:"), drillTol_);
    form_->addRow(QStringLiteral("Exceso bajo la placa:"), breakthrough_);
    form_->addRow(QStringLiteral("Incluir:"), plated_);
    form_->addRow(QString(), nonPlated_);
    form_->addRow(QStringLiteral("Lado del corte:"), contourSide_);
    form_->addRow(QStringLiteral("Pestañas:"), tabCount_);
    form_->addRow(QStringLiteral("Ancho de pestaña:"), tabWidth_);
    form_->addRow(QStringLiteral("Alto de pestaña:"), tabHeight_);
    form_->addRow(QStringLiteral("Modo:"), laserMode_);
    form_->addRow(QStringLiteral("Anillos:"), rings_);
    form_->addRow(QStringLiteral("Ángulo de relleno:"), hatch_);
    form_->addRow(QString(), invert_);

    auto changed = [this] {
        if (!loading_)
            collect();
    };
    connect(name_, &QLineEdit::editingFinished, this, changed);
    for (auto *c : {side_, tool_, boundary_, contourSide_, laserMode_})
        connect(c, &QComboBox::activated, this, changed);
    for (auto *s : {depth_, overlap_, clearance_, drillTol_, breakthrough_, tabWidth_, tabHeight_, hatch_})
        connect(s, &QDoubleSpinBox::valueChanged, this, changed);
    for (auto *s : {passes_, tabCount_, rings_})
        connect(s, &QSpinBox::valueChanged, this, changed);
    for (auto *c : {plated_, nonPlated_, invert_})
        connect(c, &QCheckBox::toggled, this, changed);
    connect(model_, &ProjectModel::operationsChanged, this, [this] {
        if (index_ >= model_->operationCount())
            setOperation(-1);
    });
    setOperation(-1);
}

void OperationEditor::setOperation(int index)
{
    index_ = index;
    populate();
}

void OperationEditor::refreshTools()
{
    populate();
}

void OperationEditor::populate()
{
    const bool valid = index_ >= 0 && index_ < model_->operationCount();
    setEnabled(valid);
    if (!valid) {
        type_->setText(QStringLiteral("<i>Seleccione una operación</i>"));
        return;
    }
    loading_ = true;
    const auto &s = model_->operation(index_).spec;
    type_->setText(QStringLiteral("<b>%1</b>").arg(QString::fromUtf8(cam::operationTypeName(s.type))));
    name_->setText(QString::fromStdString(s.name));
    side_->setCurrentIndex(side_->findData(static_cast<int>(s.side)));

    tool_->clear();
    const auto *gen = cam::generatorFor(s.type);
    if (gen && !gen->requiresTool())
        tool_->addItem(QStringLiteral("(ninguna: solo brocas de la biblioteca)"), QString());
    bool found = false;
    for (const auto &t : library_()) {
        if (!cam::isCompatible(s.type, t.type))
            continue;
        tool_->addItem(QStringLiteral("%1 · %2").arg(QString::fromUtf8(tools::toolTypeName(t.type)),
                                                     QString::fromStdString(t.name)),
                       QString::fromStdString(t.id));
        if (s.hasTool && t.id == s.tool.id)
            found = true;
    }
    if (s.hasTool && !found)
        tool_->addItem(QStringLiteral("%1 (copia guardada en el proyecto)").arg(QString::fromStdString(s.tool.name)),
                       QString::fromLatin1(kSnapshot));
    if (s.hasTool)
        tool_->setCurrentIndex(found ? tool_->findData(QString::fromStdString(s.tool.id))
                                     : tool_->findData(QString::fromLatin1(kSnapshot)));
    else
        tool_->setCurrentIndex(0);

    depth_->setValue(s.depth);
    overlap_->setValue(s.overlap * 100);
    passes_->setValue(s.passes);
    clearance_->setValue(s.clearance);
    boundary_->setCurrentIndex(boundary_->findData(static_cast<int>(s.boundary)));
    drillTol_->setValue(s.drillTolerance);
    breakthrough_->setValue(s.breakthrough);
    plated_->setChecked(s.includePlated);
    nonPlated_->setChecked(s.includeNonPlated);
    contourSide_->setCurrentIndex(contourSide_->findData(static_cast<int>(s.contourSide)));
    tabCount_->setValue(s.tabCount);
    tabWidth_->setValue(s.tabWidth);
    tabHeight_->setValue(s.tabHeight);
    laserMode_->setCurrentIndex(laserMode_->findData(static_cast<int>(s.laserMode)));
    rings_->setValue(s.laserRings);
    hatch_->setValue(s.hatchAngleDeg);
    invert_->setChecked(s.laserInvert);
    loading_ = false;
    updateRows();
    updateWidthInfo();
}

void OperationEditor::updateRows()
{
    if (index_ < 0 || index_ >= model_->operationCount())
        return;
    const auto &s = model_->operation(index_).spec;
    const bool iso = s.type == OperationType::Isolation, clr = s.type == OperationType::Clearing,
               drl = s.type == OperationType::Drilling, cnt = s.type == OperationType::Contour,
               las = s.type == OperationType::LaserExpose;
    form_->setRowVisible(depth_, iso || clr);
    form_->setRowVisible(overlap_, iso || clr || las);
    form_->setRowVisible(passes_, iso);
    form_->setRowVisible(clearance_, clr);
    form_->setRowVisible(boundary_, clr);
    form_->setRowVisible(drillTol_, drl);
    form_->setRowVisible(breakthrough_, drl || cnt);
    form_->setRowVisible(plated_, drl);
    form_->setRowVisible(nonPlated_, drl);
    form_->setRowVisible(contourSide_, cnt);
    form_->setRowVisible(tabCount_, cnt);
    form_->setRowVisible(tabWidth_, cnt);
    form_->setRowVisible(tabHeight_, cnt);
    form_->setRowVisible(laserMode_, las);
    form_->setRowVisible(rings_, las && s.laserMode == cam::LaserMode::Rings);
    form_->setRowVisible(hatch_, las && s.laserMode == cam::LaserMode::Fill);
    form_->setRowVisible(invert_, las && s.laserMode == cam::LaserMode::Fill);
}

void OperationEditor::updateWidthInfo()
{
    if (index_ < 0 || index_ >= model_->operationCount())
        return;
    const auto &s = model_->operation(index_).spec;
    QString txt;
    if (s.hasTool) {
        const double d = s.depth > 0 ? s.depth : s.tool.cutDepth;
        switch (s.type) {
        case OperationType::Isolation:
        case OperationType::Clearing: {
            const double w = s.tool.effectiveWidthAt(d);
            const double step = w * (1 - s.overlap);
            txt = QStringLiteral("Ancho de corte %1 mm a %2 mm de profundidad").arg(w, 0, 'f', 3).arg(d, 0, 'f', 3);
            if (s.type == OperationType::Isolation)
                txt += QStringLiteral("; aislamiento por lado ≈ %1 mm").arg(w + (s.passes - 1) * step, 0, 'f', 3);
            break;
        }
        case OperationType::Contour:
            txt = QStringLiteral("Fresa de %1 mm; profundidad total = espesor de la placa + exceso").arg(s.tool.diameter, 0, 'f', 2);
            break;
        case OperationType::Drilling:
            txt = QStringLiteral("La fresa se usa para los agujeros sin broca exacta y para las ranuras");
            break;
        case OperationType::LaserExpose:
            txt = QStringLiteral("Punto de %1 mm, potencia %2 %, %3 repetición(es). Solo retira la capa protectora: "
                                 "el cobre se elimina después por corrosión.")
                      .arg(s.tool.tipDiameter, 0, 'f', 3)
                      .arg(s.tool.laserPower, 0, 'f', 0)
                      .arg(s.tool.laserPasses);
            break;
        }
    } else {
        txt = QStringLiteral("Se usan las brocas de la biblioteca cuyo diámetro coincide con cada agujero");
    }
    widthInfo_->setText(txt);
}

void OperationEditor::collect()
{
    if (index_ < 0 || index_ >= model_->operationCount())
        return;
    auto s = model_->operation(index_).spec;
    s.name = name_->text().trimmed().toStdString();
    s.side = static_cast<board::MachiningSide>(side_->currentData().toInt());
    const QString id = tool_->currentData().toString();
    bool toolChanged = false;
    if (id.isEmpty()) {
        s.hasTool = false;
    } else if (id != QLatin1String(kSnapshot)) {
        for (const auto &t : library_())
            if (QString::fromStdString(t.id) == id) {
                toolChanged = !s.hasTool || s.tool.id != t.id;
                s.tool = t;
                s.hasTool = true;
                if (toolChanged)
                    s.overlap = t.overlap; // al cambiar de herramienta se toma su solapamiento
            }
    }
    s.depth = depth_->value();
    if (!toolChanged)
        s.overlap = overlap_->value() / 100.0;
    s.passes = passes_->value();
    s.clearance = clearance_->value();
    s.boundary = static_cast<cam::ClearBoundary>(boundary_->currentData().toInt());
    s.drillTolerance = drillTol_->value();
    s.breakthrough = breakthrough_->value();
    s.includePlated = plated_->isChecked();
    s.includeNonPlated = nonPlated_->isChecked();
    s.contourSide = static_cast<cam::ContourSide>(contourSide_->currentData().toInt());
    s.tabCount = tabCount_->value();
    s.tabWidth = tabWidth_->value();
    s.tabHeight = tabHeight_->value();
    s.laserMode = static_cast<cam::LaserMode>(laserMode_->currentData().toInt());
    s.laserRings = rings_->value();
    s.hatchAngleDeg = hatch_->value();
    s.laserInvert = invert_->isChecked();
    model_->setOperationSpec(index_, s);
    // Reflejar el posible cambio de solapamiento por herramienta
    loading_ = true;
    overlap_->setValue(s.overlap * 100);
    loading_ = false;
    updateRows();
    updateWidthInfo();
}

} // namespace adza::app
