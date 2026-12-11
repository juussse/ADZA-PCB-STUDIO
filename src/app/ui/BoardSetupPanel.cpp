// SPDX-License-Identifier: MIT
#include "BoardSetupPanel.h"

#include "services/ProjectModel.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace adza::app {

using namespace adza::board;

namespace {
QDoubleSpinBox *spin(double min, double max, int dec, const QString &suffix)
{
    auto *s = new QDoubleSpinBox;
    s->setRange(min, max);
    s->setDecimals(dec);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    return s;
}

geo::BBox toBBox(const QRectF &r)
{
    geo::BBox b;
    if (r.isNull() || r.width() <= 0)
        return b;
    b.extend(geo::Point(r.left(), r.top()));
    b.extend(geo::Point(r.right(), r.bottom()));
    return b;
}
} // namespace

BoardSetupPanel::BoardSetupPanel(ProjectModel *model, QWidget *parent)
    : QGroupBox(QStringLiteral("Placa y material"), parent), model_(model)
{
    auto *v = new QVBoxLayout(this);
    auto *f = new QFormLayout;
    v->addLayout(f);

    sides_ = new QComboBox;
    sides_->addItem(QStringLiteral("Una cara"), static_cast<int>(Sides::Single));
    sides_->addItem(QStringLiteral("Doble cara"), static_cast<int>(Sides::Double));
    sides_->setObjectName(QStringLiteral("tipoPlaca"));
    copperSide_ = new QComboBox;
    copperSide_->addItem(QStringLiteral("Inferior (componentes pasantes)"), static_cast<int>(CopperSide::Bottom));
    copperSide_->addItem(QStringLiteral("Superior (SMD)"), static_cast<int>(CopperSide::Top));
    copperSide_->setToolTip(QStringLiteral("Cara de cobre que se fresa en una placa de una cara."));
    flipAxis_ = new QComboBox;
    flipAxis_->addItem(QStringLiteral("Alrededor del eje Y (izquierda ↔ derecha)"), static_cast<int>(FlipAxis::AroundY));
    flipAxis_->addItem(QStringLiteral("Alrededor del eje X (arriba ↔ abajo)"), static_cast<int>(FlipAxis::AroundX));
    flipAxis_->setToolTip(QStringLiteral("Cómo se volteará físicamente la placa para la segunda cara.\n"
                                         "Se usará en el registro de doble cara (Etapa H)."));
    thickness_ = spin(0.2, 6, 2, QStringLiteral(" mm"));
    thickness_->setObjectName(QStringLiteral("espesor"));
    copper_ = new QComboBox;
    copper_->addItem(QStringLiteral("18 µm (½ oz)"), 0.018);
    copper_->addItem(QStringLiteral("35 µm (1 oz)"), 0.035);
    copper_->addItem(QStringLiteral("70 µm (2 oz)"), 0.070);
    copper_->addItem(QStringLiteral("105 µm (3 oz)"), 0.105);
    width_ = spin(1, 2000, 2, QStringLiteral(" mm"));
    height_ = spin(1, 2000, 2, QStringLiteral(" mm"));
    posX_ = spin(-5000, 5000, 3, QStringLiteral(" mm"));
    posY_ = spin(-5000, 5000, 3, QStringLiteral(" mm"));
    posX_->setToolTip(QStringLiteral("Esquina inferior izquierda del material en coordenadas del diseño.\n"
                                     "Es el origen de trabajo X0 Y0."));
    posY_->setToolTip(posX_->toolTip());
    margin_ = spin(0, 100, 2, QStringLiteral(" mm"));
    margin_->setToolTip(QStringLiteral("Margen entre el diseño y el borde del material usado por «Ajustar al diseño»."));
    fit_ = new QPushButton(QStringLiteral("Ajustar al diseño"));
    fit_->setObjectName(QStringLiteral("ajustarMaterial"));
    fit_->setToolTip(QStringLiteral("Dimensiona y coloca el material alrededor del contorno de la placa\n"
                                    "(o de todas las capas si no hay contorno) con el margen indicado."));
    width_->setObjectName(QStringLiteral("anchoMaterial"));

    f->addRow(QStringLiteral("Tipo:"), sides_);
    f->addRow(QStringLiteral("Cara de cobre:"), copperSide_);
    f->addRow(QStringLiteral("Volteo:"), flipAxis_);
    f->addRow(QStringLiteral("Espesor:"), thickness_);
    f->addRow(QStringLiteral("Cobre:"), copper_);
    auto *size = new QHBoxLayout;
    size->addWidget(width_);
    size->addWidget(new QLabel(QStringLiteral("×")));
    size->addWidget(height_);
    f->addRow(QStringLiteral("Material (X × Y):"), size);
    auto *pos = new QHBoxLayout;
    pos->addWidget(posX_);
    pos->addWidget(posY_);
    f->addRow(QStringLiteral("Origen (X0 Y0):"), pos);
    auto *mrow = new QHBoxLayout;
    mrow->addWidget(margin_);
    mrow->addWidget(fit_);
    f->addRow(QStringLiteral("Margen:"), mrow);

    auto *zinfo = new QLabel(QStringLiteral(
        "<span style='color:gray'>Origen de trabajo: esquina inferior izquierda del material; "
        "Z = 0 en la superficie del cobre.</span>"));
    zinfo->setWordWrap(true);
    zinfo->hide();   // en la ayuda del panel
    setToolTip(QStringLiteral("Origen de trabajo: esquina inferior izquierda del material; Z = 0 en la superficie del cobre."));
    v->addWidget(zinfo);
    validation_ = new QLabel;
    validation_->setWordWrap(true);
    validation_->setTextFormat(Qt::RichText);
    validation_->setObjectName(QStringLiteral("validacionPlaca"));
    v->addWidget(validation_);

    for (auto *c : {sides_, copperSide_, flipAxis_, copper_})
        connect(c, &QComboBox::activated, this, &BoardSetupPanel::apply);
    for (auto *s : {thickness_, width_, height_, posX_, posY_, margin_})
        connect(s, &QDoubleSpinBox::valueChanged, this, &BoardSetupPanel::apply);
    connect(fit_, &QPushButton::clicked, this, [this] {
        auto b = model_->board();
        b.margin = margin_->value();
        b.fitStockTo(toBBox(model_->designBounds()));
        model_->setBoard(b);
    });
    connect(model_, &ProjectModel::boardChanged, this, &BoardSetupPanel::populate);
    connect(model_, &ProjectModel::layersReset, this, [this] {
        // Primera importación: proponer el material alrededor del diseño
        auto b = model_->board();
        if (!b.stockDefined && model_->count() > 0) {
            b.fitStockTo(toBBox(model_->designBounds()));
            model_->setBoard(b);
        }
        validateNow();
    });
    connect(model_, &ProjectModel::layerChanged, this, [this](int) { validateNow(); });
    populate();
}

void BoardSetupPanel::setMachine(const machine::MachineProfile &m)
{
    machine_ = m;
    hasMachine_ = true;
    validateNow();
}

void BoardSetupPanel::populate()
{
    loading_ = true;
    const auto &b = model_->board();
    sides_->setCurrentIndex(sides_->findData(static_cast<int>(b.sides)));
    copperSide_->setCurrentIndex(copperSide_->findData(static_cast<int>(b.singleSidedCopper)));
    flipAxis_->setCurrentIndex(flipAxis_->findData(static_cast<int>(b.flipAxis)));
    thickness_->setValue(b.thickness);
    int ci = 1;
    for (int i = 0; i < copper_->count(); ++i)
        if (std::abs(copper_->itemData(i).toDouble() - b.copperThickness) < 1e-6)
            ci = i;
    copper_->setCurrentIndex(ci);
    width_->setValue(b.stockWidth);
    height_->setValue(b.stockHeight);
    posX_->setValue(b.stockOrigin.x);
    posY_->setValue(b.stockOrigin.y);
    margin_->setValue(b.margin);
    const bool single = b.sides == Sides::Single;
    copperSide_->setEnabled(single);
    flipAxis_->setEnabled(!single);
    loading_ = false;
    validateNow();
}

void BoardSetupPanel::apply()
{
    if (loading_)
        return;
    auto b = model_->board();
    b.sides = static_cast<Sides>(sides_->currentData().toInt());
    b.singleSidedCopper = static_cast<CopperSide>(copperSide_->currentData().toInt());
    b.flipAxis = static_cast<FlipAxis>(flipAxis_->currentData().toInt());
    b.thickness = thickness_->value();
    b.copperThickness = copper_->currentData().toDouble();
    const bool geomChanged = b.stockWidth != width_->value() || b.stockHeight != height_->value()
                          || b.stockOrigin.x != posX_->value() || b.stockOrigin.y != posY_->value();
    b.stockWidth = width_->value();
    b.stockHeight = height_->value();
    b.stockOrigin = geo::Point(posX_->value(), posY_->value());
    b.margin = margin_->value();
    if (geomChanged)
        b.stockDefined = true;
    model_->setBoard(b);
}

void BoardSetupPanel::validateNow()
{
    const auto d = validate(model_->board(), toBBox(model_->designBounds()), hasMachine_ ? &machine_ : nullptr);
    QStringList rows;
    for (const auto &x : d) {
        const QString c = x.severity == Severity::Error ? "#c0392b" : x.severity == Severity::Warning ? "#b9770e" : "gray";
        rows << QStringLiteral("<span style='color:%1'>%2</span>")
                    .arg(c, QString::fromStdString(x.message).toHtmlEscaped());
    }
    if (model_->count() > 0 && !model_->hasOutline())
        rows << QStringLiteral("<span style='color:#b9770e'>No hay ninguna capa asignada como «Contorno de placa»: "
                               "se usa la caja de todas las capas.</span>");
    // Solo se muestra si hay algo que corregir
    validation_->setText(rows.isEmpty() ? QStringLiteral("<span style='color:#1e8449'>Placa y material coherentes.</span>")
                                        : rows.join("<br>"));
    validation_->setVisible(!rows.isEmpty());
}

} // namespace adza::app
