// SPDX-License-Identifier: MIT
#include "LayerPanel.h"

#include "services/ProjectModel.h"

#include <QColorDialog>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace adza::app {

using layers::LayerFunction;

namespace {
QString fmt(double v, int d = 2) { return QString::number(v, 'f', d); }

QIcon swatch(const QColor &c)
{
    QPixmap pm(14, 14);
    pm.fill(c);
    return QIcon(pm);
}
} // namespace

LayerPanel::LayerPanel(ProjectModel *model, QWidget *parent)
    : QWidget(parent), model_(model)
{
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);

    auto *title = new QLabel(QStringLiteral("<b>Capas</b>"));
    lay->addWidget(title);

    tree_ = new QTreeWidget;
    tree_->setColumnCount(2);
    tree_->setHeaderLabels({QStringLiteral("Archivo"), QStringLiteral("Función")});
    tree_->setRootIsDecorated(false);
    tree_->setUniformRowHeights(true);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    lay->addWidget(tree_, 1);

    props_ = new QGroupBox(QStringLiteral("Propiedades de la capa"));
    auto *form = new QFormLayout(props_);
    function_ = new QComboBox;
    for (auto f : layers::allFunctions())
        function_->addItem(QString::fromUtf8(layers::displayName(f)), static_cast<int>(f));
    function_->setToolTip(QStringLiteral(
        "Función de la capa. Si la detección automática no es fiable (⚠), asígnela manualmente."));
    color_ = new QPushButton;
    opacity_ = new QSlider(Qt::Horizontal);
    opacity_->setRange(5, 100);
    info_ = new QLabel;
    info_->setWordWrap(true);
    info_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(QStringLiteral("Función:"), function_);
    form->addRow(QStringLiteral("Color:"), color_);
    form->addRow(QStringLiteral("Opacidad:"), opacity_);
    form->addRow(info_);
    lay->addWidget(props_);
    props_->setEnabled(false);

    connect(model_, &ProjectModel::layersReset, this, &LayerPanel::rebuild);
    connect(model_, &ProjectModel::layerChanged, this, &LayerPanel::refreshRow);
    connect(model_, &ProjectModel::boardChanged, this, [this] {
        for (int i = 0; i < model_->count(); ++i)
            refreshRow(i);
    });

    connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it, int col) {
        if (updating_ || col != 0)
            return;
        model_->setVisible(tree_->indexOfTopLevelItem(it), it->checkState(0) == Qt::Checked);
    });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *it) {
        const int idx = it ? tree_->indexOfTopLevelItem(it) : -1;
        showProperties(idx);
        emit currentLayerChanged(idx);
    });
    connect(function_, &QComboBox::activated, this, [this](int i) {
        const int idx = currentIndex();
        if (idx >= 0)
            model_->setFunction(idx, static_cast<LayerFunction>(function_->itemData(i).toInt()));
    });
    connect(color_, &QPushButton::clicked, this, [this] {
        const int idx = currentIndex();
        if (idx < 0)
            return;
        const QColor c = QColorDialog::getColor(model_->at(idx).color, this, QStringLiteral("Color de la capa"));
        if (c.isValid())
            model_->setColor(idx, c);
    });
    connect(opacity_, &QSlider::valueChanged, this, [this](int v) {
        if (!updating_ && currentIndex() >= 0)
            model_->setOpacity(currentIndex(), v / 100.0);
    });
}

int LayerPanel::currentIndex() const
{
    auto *it = tree_->currentItem();
    return it ? tree_->indexOfTopLevelItem(it) : -1;
}

void LayerPanel::rebuild()
{
    updating_ = true;
    tree_->clear();
    for (int i = 0; i < model_->count(); ++i) {
        auto *it = new QTreeWidgetItem(tree_);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        tree_->addTopLevelItem(it);
    }
    updating_ = false;
    for (int i = 0; i < model_->count(); ++i)
        refreshRow(i);
    if (model_->count() > 0)
        tree_->setCurrentItem(tree_->topLevelItem(0));
    else
        showProperties(-1);
}

void LayerPanel::refreshRow(int index)
{
    auto *it = tree_->topLevelItem(index);
    if (!it)
        return;
    updating_ = true;
    const LayerItem &l = model_->at(index);
    it->setText(0, l.source.name);
    it->setToolTip(0, l.source.origin);
    it->setIcon(0, swatch(l.color));
    it->setCheckState(0, l.visible ? Qt::Checked : Qt::Unchecked);
    QString fn = QString::fromUtf8(layers::displayName(l.function));
    if (l.functionAssignedManually)
        fn += QStringLiteral(" ✎");
    else if (l.source.detected.confidence == layers::Confidence::Low
             || l.function == LayerFunction::Unknown)
        fn += QStringLiteral(" ⚠");
    it->setText(1, fn);
    it->setForeground(1, l.function == LayerFunction::Unknown ? QBrush(QColor(200, 120, 0)) : QBrush());
    // Capas que no se fabrican con la configuración de placa actual
    const QString why = model_->notFabricatedReason(index);
    QFont f = it->font(0);
    f.setItalic(!why.isEmpty());
    it->setFont(0, f);
    it->setFont(1, f);
    it->setForeground(0, why.isEmpty() ? QBrush() : QBrush(QColor(150, 150, 150)));
    it->setToolTip(1, why);
    if (!why.isEmpty())
        it->setText(1, fn + QStringLiteral(" (no se fabrica)"));
    updating_ = false;
    if (index == currentIndex())
        showProperties(index);
}

void LayerPanel::updateColorButton(const QColor &c)
{
    color_->setIcon(swatch(c));
    color_->setText(c.name());
}

void LayerPanel::showProperties(int index)
{
    props_->setEnabled(index >= 0);
    if (index < 0) {
        info_->clear();
        return;
    }
    updating_ = true;
    const LayerItem &l = model_->at(index);
    function_->setCurrentIndex(function_->findData(static_cast<int>(l.function)));
    updateColorButton(l.color);
    opacity_->setValue(static_cast<int>(l.opacity * 100));
    updating_ = false;

    const auto &s = l.source;
    QStringList lines;
    lines << QStringLiteral("<b>Detección:</b> %1 (confianza %2)<br><i>%3</i>")
                 .arg(QString::fromUtf8(layers::displayName(s.detected.function)),
                      QString::fromUtf8(layers::confidenceName(s.detected.confidence)),
                      QString::fromStdString(s.detected.reason).toHtmlEscaped());
    if (s.gerber) {
        const auto &g = *s.gerber;
        lines << QStringLiteral("<b>Gerber</b> · unidades del archivo: %1 · formato %2.%3")
                     .arg(g.sourceUnits == gerber::Units::Inches ? QStringLiteral("pulgadas") : QStringLiteral("mm"))
                     .arg(g.xInteger)
                     .arg(g.xDecimal);
        lines << QStringLiteral("Aperturas %1 · macros %2 · destellos %3 · trazos %4 · arcos %5 · regiones %6")
                     .arg(g.stats.apertures)
                     .arg(g.stats.macros)
                     .arg(g.stats.flashes)
                     .arg(g.stats.linearDraws)
                     .arg(g.stats.arcDraws)
                     .arg(g.stats.regions);
        if (g.stats.clearObjects)
            lines << QStringLiteral("Objetos de polaridad clara: %1").arg(g.stats.clearObjects);
    } else if (s.drill) {
        const auto &d = *s.drill;
        QStringList tools;
        for (const auto &[n, t] : d.tools)
            tools << QStringLiteral("T%1 Ø%2").arg(n).arg(fmt(t.diameter, 3));
        lines << QStringLiteral("<b>Excellon</b> · %1 taladros · %2 ranuras")
                     .arg(d.hits.size())
                     .arg(d.slotPaths.size());
        lines << QStringLiteral("Herramientas: %1").arg(tools.join(QStringLiteral(", ")));
    }
    if (s.bounds.isValid())
        lines << QStringLiteral("Tamaño: %1 × %2 mm").arg(fmt(s.bounds.width()), fmt(s.bounds.height()));
    if (s.errorCount || s.warningCount)
        lines << QStringLiteral("<span style='color:#c0392b'>Errores: %1</span> · <span style='color:#b9770e'>Avisos: %2</span> (ver panel Mensajes)")
                     .arg(s.errorCount)
                     .arg(s.warningCount);
    info_->setText(lines.join(QStringLiteral("<br>")));
}

} // namespace adza::app
