// SPDX-License-Identifier: MIT
#include "OperationEditor.h"
#include "FiducialEditor.h"

#include "services/ProjectFile.h"
#include "services/ProjectModel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QStandardItemModel>
#include <QToolButton>
#include "Icons.h"
#include "Theme.h"
#include <QSpinBox>
#include <QVBoxLayout>
#include <QHash>

#include <algorithm>

namespace adza::app {

using cam::OperationType;

namespace {
const char *kSnapshot = "__copia__";
const char *kGroup = "__grupo__";

QString plain(QString t)
{
    t = t.normalized(QString::NormalizationForm_D);
    QString out;
    for (const QChar c : t)
        if (c.category() != QChar::Mark_NonSpacing)
            out += c.toLower();
    return out;
}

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
    v->setSpacing(6);
    search_ = new QLineEdit;
    search_->setObjectName(QStringLiteral("buscarParametro"));
    search_->setPlaceholderText(QStringLiteral("Buscar parámetro…"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    v->addWidget(search_);
    sectionsLayout_ = new QVBoxLayout;
    sectionsLayout_->setSpacing(4);
    v->addLayout(sectionsLayout_);
    connect(search_, &QLineEdit::textChanged, this, &OperationEditor::setFilter);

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
    depth_ = spin(0, 10, 3, QStringLiteral(" mm"), QStringLiteral("Profundidad total de corte de esta operación."));
    depth_->setSpecialValueText(QStringLiteral("De la herramienta"));
    depth_->setSingleStep(0.01);
    depth_->setObjectName(QStringLiteral("profundidadOperacion"));
    overlap_ = spin(0, 90, 0, QStringLiteral(" %"), QStringLiteral("Solapamiento entre pasadas contiguas."));
    overlap_->setObjectName(QStringLiteral("solapamientoOperacion"));
    travelZ_ = spin(0, 50, 2, QStringLiteral(" mm"),
                    QStringLiteral("Altura sobre la superficie a la que sube la herramienta para ir de un tramo a otro.\n"
                                   "«De la máquina» = la altura segura del perfil de máquina. Menos altura = menos tiempo,\n"
                                   "pero tenga en cuenta las sujeciones y el alabeo de la placa."));
    travelZ_->setSpecialValueText(QStringLiteral("De la máquina"));
    travelZ_->setSingleStep(0.5);
    travelZ_->setObjectName(QStringLiteral("alturaDesplazamiento"));
    linkPaths_ = new QCheckBox(QStringLiteral("Enlazar tramos sin subir"));
    linkPaths_->setObjectName(QStringLiteral("enlazarTramos"));
    linkPaths_->setToolTip(QStringLiteral(
        "Va de un tramo al siguiente sin subir cuando el camino pasa por material que esta operación retira de\n"
        "todos modos (nunca por el cobre que queda) y es más rápido que subir, desplazarse y bajar."));
    skipCleared_ = new QCheckBox(QStringLiteral("Evitar pasadas innecesarias"));
    skipCleared_->setObjectName(QStringLiteral("evitarPasadas"));
    skipCleared_->setToolTip(QStringLiteral(
        "No pasa por donde una operación anterior de fresa (de la misma cara) ya retiró el cobre.\n"
        "Úselo, por ejemplo, tras un vaciado o aislamiento con una fresa gruesa: la fresa fina solo recorre\n"
        "lo que la gruesa no pudo despejar (separaciones estrechas), no las zonas amplias.\n"
        "Si cambia una operación anterior, esta se marca para volver a calcularse."));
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
    cornerRadius_ = spin(0, 50, 2, QStringLiteral(" mm"), QStringLiteral("Radio de las esquinas del área de trabajo (0 = esquinas vivas). Útil para la electrodeposición, que acumula metal en las esquinas vivas."));
    cornerRadius_->setObjectName(QStringLiteral("radioEsquinas"));
    laserPurpose_ = new QComboBox;
    laserPurpose_->setObjectName(QStringLiteral("propositoLaser"));
    laserPurpose_->addItem(QStringLiteral("Corrosión: exponer la resina"), static_cast<int>(cam::LaserPurpose::EtchResist));
    laserPurpose_->addItem(QStringLiteral("Máscara antisoldante: exponer los pads"),
                           static_cast<int>(cam::LaserPurpose::SolderMask));
    laserPurpose_->setToolTip(QStringLiteral(
        "Corrosión: retira la pintura o resina donde el cobre se corroerá.\n"
        "Máscara antisoldante: con la máscara ya aplicada y curada, la retira sobre los pads (las aberturas de la\n"
        "capa de máscara del diseño) para poder soldar."));
    maskExpansion_ = spin(-1, 1, 3, QStringLiteral(" mm"),
                          QStringLiteral("Agranda (+) o reduce (−) las aberturas de la máscara del diseño. 0 = tal cual."));
    maskExpansion_->setSingleStep(0.01);
    maskExpansion_->setObjectName(QStringLiteral("expansionMascara"));
    refHoleX_ = spin(0, 1000, 2, QStringLiteral(" mm"), QStringLiteral("Distancia desde el borde izquierdo del material."));
    refHoleY_ = spin(0, 1000, 2, QStringLiteral(" mm"), QStringLiteral("Distancia desde el borde inferior del material."));
    refHoleX_->setObjectName(QStringLiteral("agujeroLaserX"));
    refHoleY_->setObjectName(QStringLiteral("agujeroLaserY"));
    laserMode_ = new QComboBox;
    laserMode_->addItem(QStringLiteral("Relleno: exponer toda la zona a corroer"), static_cast<int>(cam::LaserMode::Fill));
    laserMode_->addItem(QStringLiteral("Anillos: solo alrededor del cobre"), static_cast<int>(cam::LaserMode::Rings));
    rings_ = new QSpinBox;
    rings_->setRange(1, 30);
    hatch_ = spin(-90, 90, 1, QStringLiteral("°"), QStringLiteral("Dirección de las líneas de relleno."));
    invert_ = new QCheckBox(QStringLiteral("Exponer el cobre (resina de polaridad inversa)"));
    widthInfo_ = new QLabel;
    widthInfo_->setWordWrap(true);
    widthInfo_->setStyleSheet(QStringLiteral("color:gray;"));
    pauseMsg_ = new QLineEdit;
    pauseMsg_->setObjectName(QStringLiteral("mensajePausa"));
    pauseMsg_->setToolTip(QStringLiteral("Texto para el operador: se escribe como comentario junto al M0."));
    pauseInfo_ = new QLabel;
    pauseInfo_->setWordWrap(true);
    pauseInfo_->setTextFormat(Qt::RichText);
    automatic_ = new QCheckBox(QStringLiteral("Automática"));
    automatic_->setObjectName(QStringLiteral("pausaAutomatica"));
    automatic_->setToolTip(QStringLiteral(
        "Insertada por la opción «Pausas automáticas». Se quita sola si deja de haber cambio de herramienta\n"
        "o de cara entre las operaciones vecinas. Desmárquela para conservarla como pausa manual."));
    recal_ = new QCheckBox(QStringLiteral("Volver a fijar el cero Z después de la pausa"));
    recal_->setObjectName(QStringLiteral("recalibrarZ"));
    recal_->setToolTip(QStringLiteral(
        "Necesario tras montar una herramienta nueva (otra longitud). Se marca en el G-code con\n"
        "«(ADZA:RECALIBRAR_Z)»: el asistente de Dispositivo (Etapa G) medirá Z con la sonda en la pausa.\n"
        "Con otros programas de envío, GRBL no permite mover los ejes durante un M0: exporte un archivo\n"
        "por tramo o use fresas con anillo de tope."));

    feedXY_ = spin(1, 20000, 1, QStringLiteral(" mm/min"), QStringLiteral("Avance horizontal de esta operación."));
    feedXY_->setSingleStep(10);
    feedXY_->setObjectName(QStringLiteral("avanceXYOperacion"));
    feedZ_ = spin(1, 10000, 1, QStringLiteral(" mm/min"), QStringLiteral("Avance de bajada de esta operación."));
    feedZ_->setSingleStep(10);
    feedZ_->setObjectName(QStringLiteral("avanceZOperacion"));
    stepDown_ = spin(0, 10, 3, QStringLiteral(" mm"),
                     QStringLiteral("Profundidad por pasada de esta operación. 0 = bajada en una sola pasada."));
    stepDown_->setSingleStep(0.01);
    stepDown_->setObjectName(QStringLiteral("pasadaOperacion"));
    spindle_ = spin(0, 60000, 0, QStringLiteral(" RPM"), QStringLiteral("Velocidad del husillo de esta operación."));
    spindle_->setSingleStep(500);
    spindle_->setObjectName(QStringLiteral("husilloOperacion"));
    // Texto de ayuda de cada casilla (la marca de «distinto del guardado» lo antepone)
    for (auto *b : {depth_, overlap_, feedXY_, feedZ_, stepDown_, spindle_})
        b->setProperty("ayuda", b->toolTip());
    auto *feedNote = new QLabel(QStringLiteral("Estos valores son de esta operación: al elegir otra herramienta "
                                               "se toman los suyos. En naranja, los que difieren de los guardados "
                                               "en la herramienta (Herramientas → Biblioteca)."));
    feedNote->setWordWrap(true);
    feedNote->hide();   // explicación: en la ayuda de los campos
    feedNote->setObjectName(QStringLiteral("textoSecundario"));

    const int sGen = section(QStringLiteral("General"));
    addRow(sGen, QStringLiteral("Tipo"), type_);
    addRow(sGen, QStringLiteral("Nombre"), name_);
    addRow(sGen, QStringLiteral("Cara"), side_);
    // Fiduciales: posiciones, tipo y diámetro (antes en Dispositivo → Calibración)
    fiducials_ = new FiducialEditor(model_);
    fiducials_->setObjectName(QStringLiteral("editorFiduciales"));
    const int sFid = section(QStringLiteral("Fiduciales"));
    addRow(sFid, QString(), fiducials_);
    const int sTool = section(QStringLiteral("Herramienta"));
    addRow(sTool, QStringLiteral("Herramienta"), tool_);
    addRow(sTool, QString(), widthInfo_);
    const int sCut = section(QStringLiteral("Corte"));
    addRow(sCut, QStringLiteral("Profundidad"), withReset(depth_), depth_);
    addRow(sCut, QStringLiteral("Solapamiento"), withReset(overlap_), overlap_);
    addRow(sCut, QStringLiteral("Pasadas"), passes_);
    addRow(sCut, QStringLiteral("Distancia al cobre"), clearance_);
    addRow(sCut, QStringLiteral("Límite"), boundary_);
    addRow(sCut, QStringLiteral("Tolerancia de broca"), drillTol_);
    addRow(sCut, QStringLiteral("Exceso bajo la placa"), breakthrough_);
    addRow(sCut, QStringLiteral("Incluir"), plated_);
    addRow(sCut, QStringLiteral("No metalizados"), nonPlated_);
    addRow(sCut, QStringLiteral("Lado del corte"), contourSide_);
    addRow(sCut, QStringLiteral("Radio de esquinas"), cornerRadius_);
    const int sTabs = section(QStringLiteral("Pestañas de sujeción"));
    addRow(sTabs, QStringLiteral("Pestañas"), tabCount_);
    addRow(sTabs, QStringLiteral("Ancho de pestaña"), tabWidth_);
    addRow(sTabs, QStringLiteral("Alto de pestaña"), tabHeight_);
    const int sRef = section(QStringLiteral("Agujero de referencia"));
    addRow(sRef, QStringLiteral("X desde el borde izquierdo"), refHoleX_);
    addRow(sRef, QStringLiteral("Y desde el borde inferior"), refHoleY_);
    const int sMoves = section(QStringLiteral("Desplazamientos"));
    addRow(sMoves, QStringLiteral("Altura de desplazamiento"), travelZ_);
    addRow(sMoves, QStringLiteral("Enlazar tramos"), linkPaths_);
    addRow(sMoves, QStringLiteral("Pasadas"), skipCleared_);
    const int sLaser = section(QStringLiteral("Láser"));
    addRow(sLaser, QStringLiteral("Uso"), laserPurpose_);
    addRow(sLaser, QStringLiteral("Expansión de las aberturas"), maskExpansion_);
    addRow(sLaser, QStringLiteral("Modo"), laserMode_);
    addRow(sLaser, QStringLiteral("Anillos"), rings_);
    addRow(sLaser, QStringLiteral("Ángulo de relleno"), hatch_);
    addRow(sLaser, QStringLiteral("Polaridad inversa"), invert_);
    const int sFeed = section(QStringLiteral("Avances"), true);
    addRow(sFeed, QStringLiteral("Avance XY"), withReset(feedXY_), feedXY_);
    addRow(sFeed, QStringLiteral("Avance Z"), withReset(feedZ_), feedZ_);
    addRow(sFeed, QStringLiteral("Por pasada"), withReset(stepDown_), stepDown_);
    addRow(sFeed, QStringLiteral("Husillo"), withReset(spindle_), spindle_);
    addRow(sFeed, QString(), feedNote);
    const int sPause = section(QStringLiteral("Pausa"));
    addRow(sPause, QStringLiteral("Mensaje"), pauseMsg_);
    addRow(sPause, QStringLiteral("Automática"), automatic_);
    addRow(sPause, QStringLiteral("Recalibrar Z"), recal_);
    addRow(sPause, QString(), pauseInfo_);

    auto changed = [this] {
        if (!loading_)
            collect();
    };
    connect(name_, &QLineEdit::editingFinished, this, changed);
    connect(pauseMsg_, &QLineEdit::editingFinished, this, changed);
    for (auto *c : {automatic_, recal_})
        connect(c, &QCheckBox::toggled, this, changed);
    for (auto *c : {side_, tool_, boundary_, contourSide_, laserMode_, laserPurpose_})
        connect(c, &QComboBox::activated, this, changed);
    for (auto *s : {depth_, overlap_, clearance_, drillTol_, breakthrough_, tabWidth_, tabHeight_, hatch_, cornerRadius_})
        connect(s, &QDoubleSpinBox::valueChanged, this, changed);
    // Parámetros propios de la operación (no pasan por collect(): no tocan el resto)
    auto toolField = [this] {
        if (!loading_)
            collectToolFields();
    };
    for (auto *s : {feedXY_, feedZ_, stepDown_, spindle_})
        connect(s, &QDoubleSpinBox::valueChanged, this, toolField);
    for (auto *s : {passes_, tabCount_, rings_})
        connect(s, &QSpinBox::valueChanged, this, changed);
    for (auto *c : {plated_, nonPlated_, invert_, linkPaths_, skipCleared_})
        connect(c, &QCheckBox::toggled, this, changed);
    connect(travelZ_, &QDoubleSpinBox::valueChanged, this, changed);
    for (auto *s : {maskExpansion_, refHoleX_, refHoleY_})
        connect(s, &QDoubleSpinBox::valueChanged, this, changed);
    connect(model_, &ProjectModel::operationsChanged, this, [this] {
        const int i = model_->indexOfOperation(id_);
        if (i < 0)
            setOperation(-1);
        else
            index_ = i;
    });
    setOperation(-1);
}

void OperationEditor::setOperation(int index)
{
    id_ = index >= 0 && index < model_->operationCount() ? model_->operation(index).spec.id : std::string();
    index_ = id_.empty() ? -1 : index;
    populate();
}

int OperationEditor::operation() const
{
    return id_.empty() ? -1 : model_->indexOfOperation(id_);
}

void OperationEditor::refreshTools()
{
    populate();
}

void OperationEditor::populate()
{
    index_ = operation();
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
    auto lib = library_();
    std::stable_sort(lib.begin(), lib.end(), [](const tools::Tool &a, const tools::Tool &b) {
        return static_cast<int>(a.type) < static_cast<int>(b.type);
    });
    int lastType = -1;
    auto *model = qobject_cast<QStandardItemModel *>(tool_->model());
    for (const auto &t : lib) {
        if (!cam::isCompatible(s.type, t.type))
            continue;
        if (static_cast<int>(t.type) != lastType) {
            // Encabezado de grupo (no seleccionable)
            lastType = static_cast<int>(t.type);
            tool_->addItem(QString::fromUtf8(tools::toolTypeName(t.type)).toUpper(), QString::fromLatin1(kGroup));
            if (model) {
                auto *it = model->item(tool_->count() - 1);
                it->setFlags(it->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsEnabled));
                QFont f = it->font();
                f.setBold(true);
                f.setPointSizeF(f.pointSizeF() * 0.85);
                it->setFont(f);
            }
        }
        tool_->addItem(QStringLiteral("   %1").arg(QString::fromStdString(t.name)), QString::fromStdString(t.id));
        tool_->setItemData(tool_->count() - 1,
                           QStringLiteral("%1 · %2").arg(QString::fromUtf8(tools::toolTypeName(t.type)),
                                                         QString::fromStdString(t.name)),
                           Qt::ToolTipRole);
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
    if (tool_->currentData().toString() == QLatin1String(kGroup))
        tool_->setCurrentIndex(std::min(tool_->count() - 1, tool_->currentIndex() + 1));

    loadToolFields(s);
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
    cornerRadius_->setValue(s.cornerRadius);
    travelZ_->setValue(s.travelZ);
    linkPaths_->setChecked(s.linkPaths);
    skipCleared_->setChecked(s.skipCleared);
    laserMode_->setCurrentIndex(laserMode_->findData(static_cast<int>(s.laserMode)));
    laserPurpose_->setCurrentIndex(laserPurpose_->findData(static_cast<int>(s.laserPurpose)));
    maskExpansion_->setValue(s.maskExpansion);
    refHoleX_->setValue(s.refHoleX);
    refHoleY_->setValue(s.refHoleY);
    rings_->setValue(s.laserRings);
    hatch_->setValue(s.hatchAngleDeg);
    invert_->setChecked(s.laserInvert);
    pauseMsg_->setText(QString::fromStdString(s.pauseMessage));
    automatic_->setChecked(s.automatic);
    automatic_->setEnabled(s.automatic);   // una pausa manual no se vuelve automática
    recal_->setChecked(s.recalibrateZ);
    pauseInfo_->setText(
        s.isPause()
            ? QStringLiteral("<span style='color:gray'>Motivo: <b>%1</b>. En el G-code: husillo parado (M5), herramienta "
                             "subida a la altura de cambio y <b>M0</b>; el programa sigue al pulsar «Iniciar ciclo».</span>")
                  .arg(QString::fromUtf8(cam::pauseReasonName(s.pauseReason)))
            : QString());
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
               drl = s.type == OperationType::Drilling, cnt = s.type == OperationType::Contour, wac = s.type == OperationType::WorkAreaCut,
               las = s.type == OperationType::LaserExpose, pau = s.isPause(), fid = s.type == OperationType::Fiducials,
               ref = s.type == OperationType::LaserRefHole, mask = las && s.laserPurpose == cam::LaserPurpose::SolderMask;
    const QHash<QWidget *, bool> vis = {
        {side_, !pau},
        {tool_, !pau},
        {widthInfo_, false},   // el dato va en la ayuda de la herramienta
        {pauseMsg_, pau},
        {automatic_, pau},
        {recal_, pau},
        {pauseInfo_, pau},
        {depth_, iso || clr},
        {overlap_, iso || clr || las},
        {passes_, iso},
        {clearance_, clr},
        {boundary_, clr},
        {drillTol_, drl || fid},
        {fiducials_, fid},
        {breakthrough_, drl || cnt || wac || fid || ref},
        {plated_, drl},
        {nonPlated_, drl},
        {contourSide_, cnt},
        {cornerRadius_, wac},
        {tabCount_, cnt || wac},
        {tabWidth_, cnt || wac},
        {tabHeight_, cnt || wac},
        {laserPurpose_, las},
        {maskExpansion_, las && mask},
        {laserMode_, las && !mask},
        {rings_, las && !mask && s.laserMode == cam::LaserMode::Rings},
        {hatch_, las && (mask || s.laserMode == cam::LaserMode::Fill)},
        {invert_, las && !mask && s.laserMode == cam::LaserMode::Fill},
        {refHoleX_, ref},
        {refHoleY_, ref},
        {travelZ_, !pau && !las && s.hasTool},
        {linkPaths_, iso || clr},
        {skipCleared_, iso || clr},
        {feedXY_, !pau && s.hasTool},
        {feedZ_, !pau && s.hasTool && !las},
        {stepDown_, !pau && s.hasTool && !las},
        {spindle_, !pau && s.hasTool},
    };
    for (auto &r : rows_) {
        if (vis.contains(r.key))
            r.typeVisible = vis.value(r.key);
        else if (sections_[r.sec].title == QLatin1String("Avances"))
            r.typeVisible = !pau && s.hasTool;   // la nota acompaña a los avances
    }
    applyVisibility();
}

int OperationEditor::section(const QString &title, bool expanded)
{
    auto *box = new QWidget;
    box->setObjectName(QStringLiteral("seccionParametros"));
    auto *bv = new QVBoxLayout(box);
    bv->setContentsMargins(0, 0, 0, 0);
    bv->setSpacing(2);
    auto *hdr = new QToolButton;
    hdr->setObjectName(QStringLiteral("cabeceraSeccion"));
    hdr->setText(title);
    hdr->setCheckable(true);
    hdr->setChecked(expanded);
    hdr->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    hdr->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    hdr->setIcon(icons::icon(expanded ? QStringLiteral("chev") : QStringLiteral("right")));
    hdr->setIconSize(QSize(14, 14));
    hdr->setCursor(Qt::PointingHandCursor);
    auto *body = new QWidget;
    auto *form = new QFormLayout(body);
    form->setContentsMargins(8, 2, 4, 8);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    body->setVisible(expanded);
    bv->addWidget(hdr);
    bv->addWidget(body);
    sectionsLayout_->addWidget(box);
    connect(hdr, &QToolButton::toggled, this, [hdr, body](bool on) {
        body->setVisible(on);
        hdr->setIcon(icons::icon(on ? QStringLiteral("chev") : QStringLiteral("right")));
    });
    sections_.append({title, hdr, body, form});
    return static_cast<int>(sections_.size()) - 1;
}

void OperationEditor::addRow(int sec, const QString &label, QWidget *field, QWidget *key)
{
    if (label.isEmpty())
        sections_[sec].form->addRow(field);
    else
        sections_[sec].form->addRow(label + QLatin1Char(':'), field);
    Row r{sec, label, field};
    r.key = key ? key : field;
    rows_.append(r);
}

QWidget *OperationEditor::withReset(QDoubleSpinBox *b)
{
    auto *box = new QWidget;
    auto *h = new QHBoxLayout(box);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    h->addWidget(b, 1);
    auto *r = new QToolButton;
    r->setIcon(icons::icon(QStringLiteral("reset")));
    r->setObjectName(QStringLiteral("restaurar_") + b->objectName());
    r->setProperty("restaurar", true);
    r->setIconSize(QSize(16, 16));
    r->setAutoRaise(true);
    r->setFixedSize(24, 24);
    r->setCursor(Qt::PointingHandCursor);
    QSizePolicy sp = r->sizePolicy();
    sp.setRetainSizeWhenHidden(true);   // sin saltos en la fila al aparecer
    r->setSizePolicy(sp);
    r->hide();
    h->addWidget(r);
    connect(r, &QToolButton::clicked, this, [b] {
        // Vuelve al valor de la herramienta: la casilla avisa del cambio como si se escribiera
        b->setValue(b->property("valorGuardado").toDouble());
        emit b->editingFinished();
    });
    resetButtons_.insert(b, r);
    return box;
}

void OperationEditor::addSection(const QString &title, QWidget *content, bool expanded)
{
    const int sec = section(title, expanded);
    sections_[sec].custom = true;
    sections_[sec].form->addRow(content);
    rows_.append({sec, title, content});
    applyVisibility();
}

bool OperationEditor::setSectionExpanded(const QString &title, bool expanded)
{
    for (auto &sec : sections_)
        if (sec.title == title) {
            sec.header->setChecked(expanded);
            return true;
        }
    return false;
}

QStringList OperationEditor::visibleSections() const
{
    QStringList out;
    for (const auto &sec : sections_)
        if (!sec.header->parentWidget()->isHidden())
            out << sec.title;
    return out;
}

void OperationEditor::setFilter(const QString &text)
{
    filter_ = plain(text.trimmed());
    if (search_->text() != text)
        search_->setText(text);
    applyVisibility();
}

void OperationEditor::applyVisibility()
{
    QList<int> shown(sections_.size(), 0);
    for (const auto &r : rows_) {
        const auto &sec = sections_[r.sec];
        bool on = r.typeVisible;
        if (on && !filter_.isEmpty() && !sec.custom)
            on = plain(r.label).contains(filter_) || plain(sec.title).contains(filter_);
        sec.form->setRowVisible(r.field, on);
        if (on && (!r.label.isEmpty() || sec.custom || filter_.isEmpty()))
            ++shown[r.sec];
    }
    for (int i = 0; i < sections_.size(); ++i) {
        auto &sec = sections_[i];
        sec.header->parentWidget()->setVisible(shown[i] > 0);
        if (!filter_.isEmpty() && shown[i] > 0 && !sec.custom)
            sec.header->setChecked(true);
    }
}

void OperationEditor::updateWidthInfo()
{
    if (index_ < 0 || index_ >= model_->operationCount())
        return;
    const auto &s = model_->operation(index_).spec;
    QString txt;
    if (s.isPause()) {
        widthInfo_->clear();
        return;
    }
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
        case OperationType::WorkAreaCut:
            txt = QStringLiteral("Recorta el material bruto (%1 × %2 mm) por fuera; la fresa de %3 mm no reduce el área")
                      .arg(model_->board().stockWidth, 0, 'f', 1).arg(model_->board().stockHeight, 0, 'f', 1).arg(s.tool.diameter, 0, 'f', 2);
            break;
        case OperationType::Drilling:
            txt = QStringLiteral("La fresa se usa para los agujeros sin broca exacta y para las ranuras");
            break;
        case OperationType::LaserExpose:
            txt = QStringLiteral("Punto de %1 mm, potencia %2 %, %3 repetición(es). %4")
                      .arg(s.tool.tipDiameter, 0, 'f', 3)
                      .arg(s.tool.laserPower, 0, 'f', 0)
                      .arg(s.tool.laserPasses)
                      .arg(s.laserPurpose == cam::LaserPurpose::SolderMask
                               ? QStringLiteral("Retira la máscara antisoldante sobre los pads (aberturas de la capa de "
                                                "máscara). Ajuste la potencia para no dañar el cobre.")
                               : QStringLiteral("Solo retira la capa protectora: el cobre se elimina después por corrosión."));
            break;
        case OperationType::LaserRefHole: {
            const auto p = cam::laserRefHolePosition(s, model_->board());
            txt = QStringLiteral("Agujero pasante de %1 mm en X %2, Y %3. Al montar el láser, céntrelo en el agujero y "
                                 "fije el origen en la pausa.")
                      .arg(s.tool.diameter, 0, 'f', 2)
                      .arg(p.x, 0, 'f', 2)
                      .arg(p.y, 0, 'f', 2);
            break;
        }
        case OperationType::Fiducials: {
            const auto &f = model_->calibration().fiducials;
            txt = QStringLiteral("%1 fiducial(es) %2 de Ø %3 mm (se definen en la sección «Fiduciales»)")
                      .arg(f.positions.size())
                      .arg(f.kind == board::FiducialKind::Fine ? QStringLiteral("finos") : QStringLiteral("anchos"))
                      .arg(f.diameter, 0, 'f', 2);
            break;
        }
        case OperationType::Pause:
            break;
        }
    } else {
        txt = QStringLiteral("Se usan las brocas de la biblioteca cuyo diámetro coincide con cada agujero");
    }
    widthInfo_->setText(txt);
    tool_->setToolTip(widthInfo_->text().isEmpty() ? QStringLiteral("Herramienta") : widthInfo_->text());
}

void OperationEditor::collect()
{
    index_ = operation();
    if (index_ < 0 || index_ >= model_->operationCount())
        return;
    auto s = model_->operation(index_).spec;
    s.name = name_->text().trimmed().toStdString();
    if (s.isPause()) {
        const std::string before = model_->operation(index_).spec.pauseMessage;
        const std::string beforeName = model_->operation(index_).spec.name;
        s.pauseMessage = pauseMsg_->text().trimmed().toStdString();
        s.recalibrateZ = recal_->isChecked();
        // Desmarcar «Automática» o editar su texto la convierte en manual (la
        // sincronización automática ya no la toca ni la quita).
        if (s.automatic && (!automatic_->isChecked() || s.pauseMessage != before || s.name != beforeName))
            s.automatic = false;
        if (operationToJson(s) != operationToJson(model_->operation(index_).spec))
            model_->setOperationSpec(index_, s);
        populate();
        return;
    }
    s.side = static_cast<board::MachiningSide>(side_->currentData().toInt());
    const QString id = tool_->currentData().toString();
    bool toolChanged = false;
    if (id == QLatin1String(kGroup)) {
        // encabezado: no cambia la herramienta
    } else if (id.isEmpty()) {
        s.hasTool = false;
    } else if (id != QLatin1String(kSnapshot)) {
        for (const auto &t : library_())
            if (QString::fromStdString(t.id) == id) {
                toolChanged = !s.hasTool || s.tool.id != t.id;
                if (toolChanged) {
                    // Herramienta nueva: sus valores de partida. Después la operación los conserva.
                    s.tool = t;
                    s.hasTool = true;
                    s.overlap = t.overlap;
                    s.depth = t.cutDepth;
                }
            }
    }
    if (!toolChanged) {
        s.depth = depth_->value();
        s.overlap = overlap_->value() / 100.0;
    }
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
    s.cornerRadius = cornerRadius_->value();
    s.travelZ = travelZ_->value();
    s.linkPaths = linkPaths_->isChecked();
    s.skipCleared = skipCleared_->isChecked();
    s.laserMode = static_cast<cam::LaserMode>(laserMode_->currentData().toInt());
    {
        const auto purpose = static_cast<cam::LaserPurpose>(laserPurpose_->currentData().toInt());
        if (s.type == OperationType::LaserExpose && purpose != s.laserPurpose) {
            // Nombre automático según el uso (si no lo cambió el usuario)
            static const QStringList autoNames = {QStringLiteral("Exposición láser"), QStringLiteral("Láser: corrosión"),
                                                  QStringLiteral("Láser: máscara antisoldante"),
                                                  QStringLiteral("Láser: exponer para corrosión")};
            if (autoNames.contains(QString::fromStdString(s.name)))
                s.name = purpose == cam::LaserPurpose::SolderMask ? "Láser: máscara antisoldante" : "Láser: corrosión";
        }
        s.laserPurpose = purpose;
    }
    s.maskExpansion = maskExpansion_->value();
    s.refHoleX = refHoleX_->value();
    s.refHoleY = refHoleY_->value();
    s.laserRings = rings_->value();
    s.hatchAngleDeg = hatch_->value();
    s.laserInvert = invert_->isChecked();
    // Sin cambios reales (p. ej. el campo de nombre pierde el foco): no se toca
    // nada, para no dejar desactualizadas unas trayectorias que siguen siendo válidas.
    if (operationToJson(s) == operationToJson(model_->operation(index_).spec))
        return;
    model_->setOperationSpec(index_, s);
    index_ = operation();                     // las pausas automáticas pueden mover la operación
    if (index_ < 0)
        return;
    // Reflejar la herramienta elegida (sus valores de partida) y las marcas de diferencia
    loadToolFields(model_->operation(index_).spec);
    updateRows();
    updateWidthInfo();
}

std::optional<tools::Tool> OperationEditor::savedTool(const cam::OperationSpec &s) const
{
    if (!s.hasTool)
        return std::nullopt;
    for (const auto &t : library_())
        if (t.id == s.tool.id)
            return t;
    return std::nullopt;
}

void OperationEditor::markDifferent(QDoubleSpinBox *b, bool differs, const QString &savedText, double savedValue)
{
    b->setProperty("valorDistinto", differs);
    b->setProperty("valorGuardado", savedValue);
    if (auto *r = resetButtons_.value(b)) {
        r->setVisible(differs);
        r->setToolTip(QStringLiteral("Volver al valor guardado en la herramienta (%1)").arg(savedText));
    }
    const QString help = b->property("ayuda").toString();
    b->setToolTip(differs ? QStringLiteral("%1\nDistinto del valor guardado en la herramienta (%2).").arg(help, savedText)
                          : help);
    b->style()->unpolish(b);
    b->style()->polish(b);
}

void OperationEditor::loadToolFields(const cam::OperationSpec &s)
{
    const bool wasLoading = loading_;
    loading_ = true;
    constexpr double kEps = 1e-6;
    const auto saved = savedTool(s);
    const tools::Tool &t = s.tool;
    depth_->setValue(s.depth);
    overlap_->setValue(s.overlap * 100);
    if (s.hasTool) {
        feedXY_->setValue(t.feedXY);
        feedZ_->setValue(t.feedZ);
        stepDown_->setValue(t.stepDown);
        if (t.isMechanical()) {
            spindle_->setRange(0, 60000);
            spindle_->setDecimals(0);
            spindle_->setSingleStep(500);
            spindle_->setSuffix(QStringLiteral(" RPM"));
            spindle_->setValue(t.spindleRpm);
        } else {
            spindle_->setRange(0, 100);
            spindle_->setDecimals(0);
            spindle_->setSingleStep(5);
            spindle_->setSuffix(QStringLiteral(" %"));
            spindle_->setValue(t.laserPower);
        }
    }
    // Marcas: solo si hay herramienta guardada en la biblioteca con ese identificador
    const tools::Tool ref = saved.value_or(t);
    const bool has = saved.has_value();
    markDifferent(depth_, has && s.depth > 0 && std::abs(s.depth - ref.cutDepth) > kEps,
                  QString::number(ref.cutDepth, 'f', 3) + QStringLiteral(" mm"), ref.cutDepth);
    markDifferent(overlap_, has && std::abs(s.overlap - ref.overlap) > kEps,
                  QString::number(ref.overlap * 100, 'f', 0) + QStringLiteral(" %"), ref.overlap * 100);
    if (s.hasTool) {
        markDifferent(feedXY_, has && std::abs(t.feedXY - ref.feedXY) > kEps,
                      QString::number(ref.feedXY, 'f', 0) + QStringLiteral(" mm/min"), ref.feedXY);
        markDifferent(feedZ_, has && std::abs(t.feedZ - ref.feedZ) > kEps,
                      QString::number(ref.feedZ, 'f', 0) + QStringLiteral(" mm/min"), ref.feedZ);
        markDifferent(stepDown_, has && std::abs(t.stepDown - ref.stepDown) > kEps,
                      QString::number(ref.stepDown, 'f', 3) + QStringLiteral(" mm"), ref.stepDown);
        const bool mech = t.isMechanical();
        const double current = mech ? t.spindleRpm : t.laserPower, original = mech ? ref.spindleRpm : ref.laserPower;
        markDifferent(spindle_, has && std::abs(current - original) > kEps,
                      QString::number(original, 'f', 0) + (mech ? QStringLiteral(" RPM") : QStringLiteral(" %")), original);
    }
    loading_ = wasLoading;
}

void OperationEditor::collectToolFields()
{
    index_ = operation();
    if (index_ < 0 || index_ >= model_->operationCount())
        return;
    auto s = model_->operation(index_).spec;
    if (!s.hasTool)
        return;
    s.tool.feedXY = feedXY_->value();
    s.tool.feedZ = feedZ_->value();
    s.tool.stepDown = stepDown_->value();
    if (s.tool.isMechanical())
        s.tool.spindleRpm = spindle_->value();
    else
        s.tool.laserPower = spindle_->value();
    if (operationToJson(s) == operationToJson(model_->operation(index_).spec))
        return;
    model_->setOperationSpec(index_, s);
    index_ = operation();
    if (index_ >= 0)
        loadToolFields(model_->operation(index_).spec);
}

} // namespace adza::app
