// SPDX-License-Identifier: MIT
#include "ToolLibraryDialog.h"

#include "services/ToolLibraryStore.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace adza::app {

using namespace adza::tools;

namespace {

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

const ToolType kTypes[] = {ToolType::VBit, ToolType::EndMill, ToolType::Drill, ToolType::Laser};

} // namespace

ToolLibraryDialog::ToolLibraryDialog(ToolLibraryStore *store, const machine::MachineProfile *machine, QWidget *parent)
    : QDialog(parent), store_(store), machine_(machine)
{
    setWindowTitle(QStringLiteral("Biblioteca de herramientas"));
    resize(940, 680);
    auto *root = new QVBoxLayout(this);
    auto *split = new QSplitter;
    root->addWidget(split, 1);

    // --- Lista ---------------------------------------------------------------
    auto *left = new QWidget;
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({QStringLiteral("Herramienta"), QStringLiteral("Ancho")});
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->setObjectName(QStringLiteral("arbolHerramientas"));
    ll->addWidget(tree_, 1);
    auto *lb = new QHBoxLayout;
    auto *btnNew = new QToolButton;
    btnNew->setText(QStringLiteral("Nueva"));
    btnNew->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(btnNew);
    for (ToolType t : kTypes) {
        auto *a = menu->addAction(QString::fromUtf8(toolTypeName(t)), this, [this, t] { addTool(t); });
        a->setObjectName(QStringLiteral("nueva_%1").arg(static_cast<int>(t)));
    }
    btnNew->setMenu(menu);
    auto *btnDup = new QPushButton(QStringLiteral("Duplicar"));
    auto *btnDel = new QPushButton(QStringLiteral("Eliminar"));
    auto *btnReset = new QPushButton(QStringLiteral("Restaurar iniciales"));
    lb->addWidget(btnNew);
    lb->addWidget(btnDup);
    lb->addWidget(btnDel);
    ll->addLayout(lb);
    ll->addWidget(btnReset);
    split->addWidget(left);

    // --- Editor --------------------------------------------------------------
    editor_ = new QWidget;
    auto *el = new QVBoxLayout(editor_);
    auto *g = new QGroupBox(QStringLiteral("Herramienta"));
    form_ = new QFormLayout(g);
    typeLabel_ = new QLabel;
    name_ = new QLineEdit;
    name_->setObjectName(QStringLiteral("nombreHerramienta"));
    diameter_ = spin(0.01, 50, 3, QStringLiteral(" mm"));
    tip_ = spin(0, 10, 3, QStringLiteral(" mm"));
    angle_ = spin(5, 150, 1, QStringLiteral("°"), QStringLiteral("Ángulo incluido de la punta (p. ej. 30°, 60°, 90°)."));
    flute_ = spin(0.1, 100, 2, QStringLiteral(" mm"), QStringLiteral("Longitud útil de corte."));
    depth_ = spin(0.001, 50, 3, QStringLiteral(" mm"), QStringLiteral("Profundidad total por defecto (positiva)."));
    stepDown_ = spin(0.001, 50, 3, QStringLiteral(" mm"), QStringLiteral("Profundidad de cada pasada."));
    feedXY_ = spin(1, 50000, 0, QStringLiteral(" mm/min"));
    feedZ_ = spin(1, 20000, 0, QStringLiteral(" mm/min"));
    rpm_ = spin(1, 100000, 0, QStringLiteral(" RPM"));
    overlap_ = spin(0, 90, 0, QStringLiteral(" %"), QStringLiteral("Solapamiento entre pasadas paralelas (vaciado y aislamiento multipasada)."));
    power_ = spin(1, 100, 0, QStringLiteral(" %"), QStringLiteral("Potencia del láser; se convertirá a S según $30 del controlador."));
    passes_ = new QSpinBox;
    passes_->setRange(1, 50);
    notes_ = new QPlainTextEdit;
    notes_->setMaximumHeight(60);
    diameter_->setObjectName(QStringLiteral("diametro"));
    tip_->setObjectName(QStringLiteral("punta"));
    angle_->setObjectName(QStringLiteral("angulo"));
    depth_->setObjectName(QStringLiteral("profundidad"));
    feedXY_->setObjectName(QStringLiteral("avanceXY"));

    form_->addRow(QStringLiteral("Tipo:"), typeLabel_);
    form_->addRow(QStringLiteral("Nombre:"), name_);
    form_->addRow(QStringLiteral("Diámetro:"), diameter_);
    form_->addRow(QStringLiteral("Punta / punto:"), tip_);
    form_->addRow(QStringLiteral("Ángulo:"), angle_);
    form_->addRow(QStringLiteral("Longitud útil:"), flute_);
    form_->addRow(QStringLiteral("Profundidad:"), depth_);
    form_->addRow(QStringLiteral("Por pasada:"), stepDown_);
    form_->addRow(QStringLiteral("Avance XY:"), feedXY_);
    form_->addRow(QStringLiteral("Avance Z:"), feedZ_);
    form_->addRow(QStringLiteral("Husillo:"), rpm_);
    form_->addRow(QStringLiteral("Solapamiento:"), overlap_);
    form_->addRow(QStringLiteral("Potencia:"), power_);
    form_->addRow(QStringLiteral("Pasadas:"), passes_);
    form_->addRow(QStringLiteral("Notas:"), notes_);
    el->addWidget(g);

    auto *gw = new QGroupBox(QStringLiteral("Ancho de corte"));
    auto *wl = new QVBoxLayout(gw);
    widthInfo_ = new QLabel;
    widthInfo_->setWordWrap(true);
    widthInfo_->setObjectName(QStringLiteral("anchoEfectivo"));
    wl->addWidget(widthInfo_);
    calcRow_ = new QWidget;
    auto *cr = new QHBoxLayout(calcRow_);
    cr->setContentsMargins(0, 0, 0, 0);
    calcWidth_ = spin(0.01, 10, 3, QStringLiteral(" mm"));
    calcWidth_->setValue(0.2);
    calcResult_ = new QLabel;
    cr->addWidget(new QLabel(QStringLiteral("Profundidad necesaria para un ancho de")));
    cr->addWidget(calcWidth_);
    cr->addWidget(calcResult_, 1);
    wl->addWidget(calcRow_);
    el->addWidget(gw);

    auto *gv = new QGroupBox(QStringLiteral("Validación"));
    auto *vl = new QVBoxLayout(gv);
    validation_ = new QLabel;
    validation_->setWordWrap(true);
    validation_->setTextFormat(Qt::RichText);
    validation_->setObjectName(QStringLiteral("validacionHerramienta"));
    vl->addWidget(validation_);
    el->addWidget(gv);
    el->addStretch();
    split->addWidget(editor_);
    split->setStretchFactor(1, 1);
    split->setSizes({300, 640});

    auto *bb = new QHBoxLayout;
    auto *hint = new QLabel(QStringLiteral(
        "<i>Los avances y velocidades iniciales son orientativos: ajústelos con pruebas en su máquina y material.</i>"));
    hint->setWordWrap(true);
    btnSave_ = new QPushButton(QStringLiteral("Guardar biblioteca"));
    btnSave_->setObjectName(QStringLiteral("guardarBiblioteca"));
    auto *btnClose = new QPushButton(QStringLiteral("Cerrar"));
    bb->addWidget(hint, 1);
    bb->addWidget(btnSave_);
    bb->addWidget(btnClose);
    root->addLayout(bb);

    // --- Conexiones ------------------------------------------------------------
    connect(btnClose, &QPushButton::clicked, this, &QDialog::reject);
    connect(btnSave_, &QPushButton::clicked, this, &ToolLibraryDialog::save);
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *it) {
        if (loading_)
            return;
        collect();
        current_ = it ? indexOf(it->data(0, Qt::UserRole).toString().toStdString()) : -1;
        populate();
    });
    connect(btnDup, &QPushButton::clicked, this, [this] {
        if (current_ < 0)
            return;
        collect();
        Tool t = lib_[current_];
        t.id = newToolId();
        t.name += " (copia)";
        lib_.push_back(t);
        rebuildTree(t.id);
        setDirty();
    });
    connect(btnDel, &QPushButton::clicked, this, [this] {
        if (current_ < 0)
            return;
        if (QMessageBox::question(this, QStringLiteral("Eliminar herramienta"),
                                  QStringLiteral("¿Eliminar «%1» de la biblioteca?")
                                      .arg(QString::fromStdString(lib_[current_].name)))
            != QMessageBox::Yes)
            return;
        lib_.erase(lib_.begin() + current_);
        current_ = -1;
        rebuildTree();
        setDirty();
    });
    connect(btnReset, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, QStringLiteral("Restaurar"),
                                  QStringLiteral("¿Sustituir la biblioteca por las herramientas iniciales? "
                                                 "Se perderán las herramientas propias al guardar."))
            != QMessageBox::Yes)
            return;
        lib_ = defaultToolLibrary();
        current_ = -1;
        rebuildTree();
        setDirty();
    });
    for (auto *s : {diameter_, tip_, angle_, flute_, depth_, stepDown_, feedXY_, feedZ_, rpm_, overlap_, power_})
        connect(s, &QDoubleSpinBox::valueChanged, this, [this] {
            if (loading_)
                return;
            collect();
            setDirty();
        });
    connect(passes_, &QSpinBox::valueChanged, this, [this] {
        if (!loading_) {
            collect();
            setDirty();
        }
    });
    connect(name_, &QLineEdit::textEdited, this, [this] {
        collect();
        if (auto *it = tree_->currentItem())
            it->setText(0, name_->text());
        setDirty();
    });
    connect(notes_, &QPlainTextEdit::textChanged, this, [this] {
        if (!loading_) {
            collect();
            setDirty();
        }
    });
    connect(calcWidth_, &QDoubleSpinBox::valueChanged, this, &ToolLibraryDialog::updateDerived);

    QString err;
    lib_ = store_->load(&err);
    if (!err.isEmpty())
        QMessageBox::warning(this, QStringLiteral("Biblioteca de herramientas"), err);
    rebuildTree();
    setDirty(false);
}

int ToolLibraryDialog::indexOf(const std::string &id) const
{
    for (size_t i = 0; i < lib_.size(); ++i)
        if (lib_[i].id == id)
            return static_cast<int>(i);
    return -1;
}

void ToolLibraryDialog::rebuildTree(const std::string &selectId)
{
    loading_ = true;
    tree_->clear();
    QTreeWidgetItem *select = nullptr;
    for (ToolType t : kTypes) {
        auto *group = new QTreeWidgetItem(tree_, {QString::fromUtf8(toolTypeName(t))});
        QFont f = group->font(0);
        f.setBold(true);
        group->setFont(0, f);
        group->setFlags(Qt::ItemIsEnabled);
        for (const auto &tool : lib_) {
            if (tool.type != t)
                continue;
            auto *it = new QTreeWidgetItem(group, {QString::fromStdString(tool.name),
                                                   QStringLiteral("%1 mm").arg(tool.defaultWidth(), 0, 'f', 3)});
            it->setData(0, Qt::UserRole, QString::fromStdString(tool.id));
            if (hasErrors(validate(tool, machine_)))
                it->setForeground(0, QColor(192, 57, 43));
            if (tool.id == selectId || (!select && selectId.empty()))
                select = it;
        }
        group->setExpanded(true);
    }
    loading_ = false;
    if (select)
        tree_->setCurrentItem(select);
    else {
        current_ = -1;
        populate();
    }
}

void ToolLibraryDialog::addTool(ToolType type)
{
    collect();
    Tool t;
    t.id = newToolId();
    t.type = type;
    t.name = std::string("Nueva ") + toolTypeName(type);
    switch (type) {
    case ToolType::VBit:
        t.diameter = 3.175;
        t.tipDiameter = 0.1;
        t.angleDeg = 30;
        t.cutDepth = t.stepDown = 0.08;
        break;
    case ToolType::EndMill:
        t.diameter = 1.0;
        break;
    case ToolType::Drill:
        t.diameter = 0.8;
        t.cutDepth = t.stepDown = 1.8;
        t.fluteLength = 8;
        t.feedXY = 300;
        t.feedZ = 40;
        break;
    case ToolType::Laser:
        t.diameter = 0;
        t.tipDiameter = 0.1;
        t.laserPower = 50;
        t.feedXY = 300;
        t.spindleRpm = 0;
        t.notes = "Requiere modo láser de GRBL ($32=1).";
        break;
    }
    lib_.push_back(t);
    rebuildTree(t.id);
    setDirty();
}

void ToolLibraryDialog::populate()
{
    const bool valid = current_ >= 0 && current_ < static_cast<int>(lib_.size());
    editor_->setEnabled(valid);
    if (!valid) {
        widthInfo_->clear();
        validation_->clear();
        return;
    }
    loading_ = true;
    const Tool &t = lib_[current_];
    typeLabel_->setText(QStringLiteral("<b>%1</b>").arg(QString::fromUtf8(toolTypeName(t.type))));
    name_->setText(QString::fromStdString(t.name));
    diameter_->setValue(t.diameter);
    tip_->setValue(t.tipDiameter);
    angle_->setValue(t.angleDeg);
    flute_->setValue(t.fluteLength);
    depth_->setValue(t.cutDepth);
    stepDown_->setValue(t.stepDown);
    feedXY_->setValue(t.feedXY);
    feedZ_->setValue(t.feedZ);
    rpm_->setValue(t.spindleRpm);
    overlap_->setValue(t.overlap * 100);
    power_->setValue(t.laserPower);
    passes_->setValue(t.laserPasses);
    notes_->setPlainText(QString::fromStdString(t.notes));

    const bool v = t.type == ToolType::VBit, e = t.type == ToolType::EndMill, d = t.type == ToolType::Drill,
               l = t.type == ToolType::Laser;
    form_->setRowVisible(diameter_, !l);
    form_->setRowVisible(tip_, v || l);
    form_->setRowVisible(angle_, v);
    form_->setRowVisible(flute_, !l);
    form_->setRowVisible(depth_, !l);
    form_->setRowVisible(stepDown_, v || e || d);
    form_->setRowVisible(feedZ_, !l);
    form_->setRowVisible(rpm_, !l);
    form_->setRowVisible(overlap_, v || e || l);
    form_->setRowVisible(power_, l);
    form_->setRowVisible(passes_, l);
    form_->labelForField(diameter_)->setProperty("text", v ? QStringLiteral("Diámetro del vástago:")
                                                       : QStringLiteral("Diámetro:"));
    if (auto *lbl = qobject_cast<QLabel *>(form_->labelForField(tip_)))
        lbl->setText(l ? QStringLiteral("Diámetro del punto:") : QStringLiteral("Diámetro de la punta:"));
    if (auto *lbl = qobject_cast<QLabel *>(form_->labelForField(feedXY_)))
        lbl->setText(d ? QStringLiteral("Avance entre taladros:") : QStringLiteral("Avance XY:"));
    calcRow_->setVisible(v);
    loading_ = false;
    updateDerived();
}

void ToolLibraryDialog::collect()
{
    if (loading_ || current_ < 0 || current_ >= static_cast<int>(lib_.size()))
        return;
    Tool &t = lib_[current_];
    t.name = name_->text().trimmed().toStdString();
    t.diameter = diameter_->value();
    t.tipDiameter = tip_->value();
    t.angleDeg = angle_->value();
    t.fluteLength = flute_->value();
    t.cutDepth = depth_->value();
    t.stepDown = stepDown_->value();
    t.feedXY = feedXY_->value();
    t.feedZ = feedZ_->value();
    t.spindleRpm = rpm_->value();
    t.overlap = overlap_->value() / 100.0;
    t.laserPower = power_->value();
    t.laserPasses = passes_->value();
    t.notes = notes_->toPlainText().toStdString();
}

void ToolLibraryDialog::updateDerived()
{
    if (current_ < 0 || current_ >= static_cast<int>(lib_.size()))
        return;
    const Tool &t = lib_[current_];
    switch (t.type) {
    case ToolType::VBit:
        widthInfo_->setText(QStringLiteral("A %1 mm de profundidad corta <b>%2 mm</b> de ancho (punta %3 mm, %4°). "
                                           "En una fresa en V el ancho real depende de la profundidad: "
                                           "un error de 0,05 mm en Z cambia el ancho en %5 mm.")
                                .arg(t.cutDepth, 0, 'f', 3)
                                .arg(t.effectiveWidthAt(t.cutDepth), 0, 'f', 3)
                                .arg(t.tipDiameter, 0, 'f', 3)
                                .arg(t.angleDeg, 0, 'f', 0)
                                .arg(t.effectiveWidthAt(t.cutDepth + 0.05) - t.effectiveWidthAt(t.cutDepth), 0, 'f', 3));
        {
            const double dep = t.depthForWidth(calcWidth_->value());
            calcResult_->setText(dep < 0 ? QStringLiteral("→ <span style='color:#c0392b'>inalcanzable</span>")
                                         : QStringLiteral("→ <b>%1 mm</b>").arg(dep, 0, 'f', 3));
        }
        break;
    case ToolType::EndMill:
        widthInfo_->setText(QStringLiteral("Ancho de corte: <b>%1 mm</b> (igual al diámetro).").arg(t.diameter, 0, 'f', 3));
        break;
    case ToolType::Drill:
        widthInfo_->setText(QStringLiteral("Agujero de <b>%1 mm</b>. Para atravesar una placa de 1,6 mm use una "
                                           "profundidad algo mayor que el espesor (con base de sacrificio).")
                                .arg(t.diameter, 0, 'f', 3));
        break;
    case ToolType::Laser:
        widthInfo_->setText(QStringLiteral("Punto de <b>%1 mm</b>. El ancho real depende del enfoque y de la "
                                           "potencia: mídalo con una prueba. Requiere el modo láser de GRBL ($32=1).")
                                .arg(t.tipDiameter, 0, 'f', 3));
        break;
    }
    const auto d = validate(t, machine_);
    QStringList rows;
    for (const auto &x : d) {
        const QString c = x.severity == Severity::Error ? "#c0392b" : x.severity == Severity::Warning ? "#b9770e" : "gray";
        const QString tag = x.severity == Severity::Error ? "Error" : x.severity == Severity::Warning ? "Aviso" : "Nota";
        rows << QStringLiteral("<span style='color:%1'><b>%2:</b> %3</span>")
                    .arg(c, tag, QString::fromStdString(x.message).toHtmlEscaped());
    }
    validation_->setText(rows.isEmpty()
                             ? QStringLiteral("<span style='color:#1e8449'>Herramienta coherente%1.</span>")
                                   .arg(machine_ ? QStringLiteral(" con la máquina activa") : QString())
                             : rows.join("<br>"));
    if (auto *it = tree_->currentItem()) {
        it->setText(1, QStringLiteral("%1 mm").arg(t.defaultWidth(), 0, 'f', 3));
        it->setForeground(0, hasErrors(d) ? QBrush(QColor(192, 57, 43)) : QBrush());
    }
}

void ToolLibraryDialog::setDirty(bool d)
{
    dirty_ = d;
    btnSave_->setEnabled(d);
    setWindowTitle(QStringLiteral("Biblioteca de herramientas") + (d ? QStringLiteral(" — cambios sin guardar") : QString()));
    updateDerived();
}

bool ToolLibraryDialog::save()
{
    collect();
    for (const auto &t : lib_)
        if (hasErrors(validate(t))) {
            QMessageBox::warning(this, QStringLiteral("Herramienta no válida"),
                                 QStringLiteral("«%1» tiene errores. Corríjalos antes de guardar.")
                                     .arg(QString::fromStdString(t.name)));
            const std::string id = t.id;
            rebuildTree(id);
            return false;
        }
    QString err;
    if (!store_->save(lib_, &err)) {
        QMessageBox::warning(this, QStringLiteral("No se pudo guardar"), err);
        return false;
    }
    setDirty(false);
    emit librarySaved();
    return true;
}

void ToolLibraryDialog::reject()
{
    if (dirty_) {
        const auto r = QMessageBox::question(this, QStringLiteral("Cambios sin guardar"),
                                             QStringLiteral("¿Guardar los cambios de la biblioteca?"),
                                             QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        if (r == QMessageBox::Cancel)
            return;
        if (r == QMessageBox::Save && !save())
            return;
    }
    QDialog::reject();
}

} // namespace adza::app
