// SPDX-License-Identifier: MIT
#include "FiducialEditor.h"

#include "services/ProjectModel.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace adza::app {

FiducialEditor::FiducialEditor(ProjectModel *model, QWidget *parent) : QWidget(parent), model_(model)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    auto *note = new QLabel(QStringLiteral(
        "<b>Finos</b>: se alinean poniendo la herramienta encima a ojo. <b>Anchos</b> (≥ 2,2 mm): la bola de la "
        "sonda 3D toca la pared en 3 puntos. Las posiciones son del diseño colocado; en Dispositivo → Calibración "
        "solo se miden."));
    note->setWordWrap(true);
    note->setObjectName(QStringLiteral("textoSecundario"));
    note->hide();   // la explicación va en la ayuda del tipo
    v->addWidget(note);
    auto *f = new QFormLayout;
    kind_ = new QComboBox;
    kind_->setToolTip(QStringLiteral("Finos: se alinean poniendo la herramienta encima a ojo. Anchos (≥ 2,2 mm): la bola de la "
                                     "sonda 3D toca la pared en 3 puntos. Las posiciones son del diseño colocado; en "
                                     "Dispositivo → Calibración solo se miden."));
    kind_->setObjectName(QStringLiteral("tipoFiduciales"));
    kind_->addItem(QString::fromUtf8(board::fiducialKindName(board::FiducialKind::Fine)));
    kind_->addItem(QString::fromUtf8(board::fiducialKindName(board::FiducialKind::Wide)));
    diameter_ = new QDoubleSpinBox;
    diameter_->setObjectName(QStringLiteral("diametroFiduciales"));
    diameter_->setRange(0.3, 6);
    diameter_->setDecimals(2);
    diameter_->setSingleStep(0.1);
    diameter_->setSuffix(QStringLiteral(" mm"));
    count_ = new QSpinBox;
    count_->setObjectName(QStringLiteral("numFiduciales"));
    count_->setRange(board::kMinFiducials, board::kMaxFiducials);
    f->addRow(QStringLiteral("Tipo:"), kind_);
    f->addRow(QStringLiteral("Diámetro:"), diameter_);
    f->addRow(QStringLiteral("Cantidad:"), count_);
    v->addLayout(f);
    table_ = new QTableWidget(0, 2);
    table_->setObjectName(QStringLiteral("tablaFiduciales"));
    table_->setHorizontalHeaderLabels({QStringLiteral("X (mm)"), QStringLiteral("Y (mm)")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->verticalHeader()->setDefaultSectionSize(24);
    table_->setFixedHeight(4 * 24 + table_->horizontalHeader()->sizeHint().height() + 4);
    table_->setToolTip(QStringLiteral("Doble clic para escribir una posición"));
    v->addWidget(table_);
    auto *bSuggest = new QPushButton(QStringLiteral("Sugerir posiciones"));
    bSuggest->setObjectName(QStringLiteral("sugerirFiduciales"));
    bSuggest->setToolTip(QStringLiteral("En las esquinas del material, con una disposición asimétrica: así un volteo "
                                        "equivocado se nota al medir."));
    v->addWidget(bSuggest);
    info_ = new QLabel;
    info_->setWordWrap(true);
    info_->setTextFormat(Qt::RichText);
    v->addWidget(info_);

    connect(bSuggest, &QPushButton::clicked, this, &FiducialEditor::suggest);
    connect(kind_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (!updating_)
            setKind(i);
    });
    connect(diameter_, &QDoubleSpinBox::valueChanged, this, [this] {
        if (!updating_)
            store();
    });
    connect(count_, &QSpinBox::valueChanged, this, [this](int n) {
        if (updating_ || static_cast<int>(model_->calibration().fiducials.positions.size()) == n)
            return;
        suggest();
    });
    connect(table_, &QTableWidget::itemChanged, this, [this] {
        if (!updating_)
            store();
    });
    connect(model_, &ProjectModel::calibrationChanged, this, [this] {
        if (!updating_)
            refresh();
    });
    connect(model_, &ProjectModel::boardChanged, this, &FiducialEditor::refresh);
    refresh();
}

void FiducialEditor::refresh()
{
    updating_ = true;
    const auto &f = model_->calibration().fiducials;
    kind_->setCurrentIndex(f.kind == board::FiducialKind::Fine ? 0 : 1);
    diameter_->setValue(f.diameter);
    if (!f.positions.empty())
        count_->setValue(static_cast<int>(f.positions.size()));
    table_->setRowCount(static_cast<int>(f.positions.size()));
    for (int r = 0; r < table_->rowCount(); ++r) {
        table_->setItem(r, 0, new QTableWidgetItem(QLocale().toString(f.positions[static_cast<size_t>(r)].x, 'f', 3)));
        table_->setItem(r, 1, new QTableWidgetItem(QLocale().toString(f.positions[static_cast<size_t>(r)].y, 'f', 3)));
    }
    QStringList msgs;
    if (f.positions.size() < static_cast<size_t>(board::kMinFiducials))
        msgs << QStringLiteral("<span style='color:#b9770e'>Defina 3 o 4 fiduciales («Sugerir posiciones»).</span>");
    if (f.kind == board::FiducialKind::Wide && f.diameter < board::kWideFiducialMin - 1e-9)
        msgs << QStringLiteral("<span style='color:#b9770e'>Los fiduciales anchos deben medir al menos %1 mm para que "
                               "entre la bola de la sonda.</span>")
                    .arg(QLocale().toString(board::kWideFiducialMin, 'f', 1));
    const auto &b = model_->workBoard();
    for (size_t i = 0; i < f.positions.size(); ++i) {
        const auto &p = f.positions[i];
        if (b.stockDefined
            && (p.x - f.diameter / 2 < b.stockOrigin.x || p.y - f.diameter / 2 < b.stockOrigin.y
                || p.x + f.diameter / 2 > b.stockOrigin.x + b.stockWidth || p.y + f.diameter / 2 > b.stockOrigin.y + b.stockHeight))
            msgs << QStringLiteral("<span style='color:#c0392b'>El fiducial %1 queda fuera del material.</span>").arg(i + 1);
    }
    msgs << QStringLiteral("<span style='color:gray'>Al mover un fiducial se borran sus mediciones "
                           "en Dispositivo.</span>");
    info_->setText(msgs.join(QStringLiteral("<br>")));
    updating_ = false;
}

void FiducialEditor::suggest()
{
    auto f = model_->calibration().fiducials;
    f.positions = board::suggestFiducials(model_->workBoard(), count_->value(), f.diameter);
    updating_ = true;
    model_->defineFiducials(f);
    updating_ = false;
    refresh();
}

void FiducialEditor::setKind(int index)
{
    auto f = model_->calibration().fiducials;
    f.kind = index == 0 ? board::FiducialKind::Fine : board::FiducialKind::Wide;
    f.diameter = board::defaultFiducialDiameter(f.kind);
    if (f.positions.empty())
        f.positions = board::suggestFiducials(model_->workBoard(), count_->value(), f.diameter);
    updating_ = true;
    model_->defineFiducials(f);
    updating_ = false;
    refresh();
}

void FiducialEditor::store()
{
    auto f = model_->calibration().fiducials;
    f.diameter = diameter_->value();
    auto val = [](const QTableWidgetItem *it, double fallback) {
        if (!it)
            return fallback;
        bool ok = false;
        double v = QLocale().toDouble(it->text(), &ok);
        if (!ok)
            v = it->text().toDouble(&ok);
        return ok ? v : fallback;
    };
    std::vector<geo::Point> pos;
    for (int r = 0; r < table_->rowCount(); ++r) {
        const geo::Point old = r < static_cast<int>(f.positions.size()) ? f.positions[static_cast<size_t>(r)] : geo::Point(0.0, 0.0);
        pos.push_back(geo::Point(val(table_->item(r, 0), old.x), val(table_->item(r, 1), old.y)));
    }
    f.positions = pos;
    updating_ = true;
    model_->defineFiducials(f);
    updating_ = false;
    refresh();
}

} // namespace adza::app
