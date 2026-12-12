// SPDX-License-Identifier: MIT
#include "NavigatorPanel.h"

#include "services/ProjectModel.h"
#include "layers/LayerClassifier.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/OperationsPage.h"

#include <QEvent>
#include <QLocale>
#include <QSet>
#include <QSignalBlocker>
#include <QTreeWidgetItemIterator>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace adza::app {

namespace {
constexpr int kKeyRole = Qt::UserRole + 1;
QString mm(double v)
{
    return QLocale().toString(v, 'f', v == int(v) ? 0 : 1);
}
} // namespace

NavigatorPanel::NavigatorPanel(ProjectModel *model, QWidget *host) : QFrame(host), model_(model), host_(host)
{
    setObjectName(QStringLiteral("navegador"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto *head = new QWidget;
    head->setObjectName(QStringLiteral("cabeceraNavegador"));
    head->setAttribute(Qt::WA_StyledBackground, true);
    auto *hl = new QHBoxLayout(head);
    hl->setContentsMargins(4, 2, 8, 2);
    collapse_ = new QToolButton;
    collapse_->setObjectName(QStringLiteral("plegarNavegador"));
    collapse_->setIcon(icons::icon(QStringLiteral("collapse")));
    collapse_->setIconSize(QSize(12, 12));
    collapse_->setAutoRaise(true);
    collapse_->setToolTip(QStringLiteral("Plegar o desplegar el navegador"));
    auto *title = new QLabel(QStringLiteral("NAVEGADOR"));
    title->setObjectName(QStringLiteral("tituloNavegador"));
    hl->addWidget(collapse_);
    hl->addWidget(title, 1);
    v->addWidget(head);
    tree_ = new QTreeWidget;
    tree_->setObjectName(QStringLiteral("arbolNavegador"));
    tree_->setHeaderHidden(true);
    tree_->setColumnCount(1);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setIndentation(14);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setFocusPolicy(Qt::NoFocus);
    tree_->setIconSize(QSize(14, 14));
    v->addWidget(tree_, 1);
    connect(collapse_, &QToolButton::clicked, this, [this] { setCollapsed(!isCollapsed()); });
    // Un clic solo elige (y resalta en el visor lo que se ve); el doble clic abre la ventana
    tree_->setExpandsOnDoubleClick(false);
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it) {
        emit itemSelected(it->data(0, kKeyRole).toString());
    });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        const QString key = it->data(0, kKeyRole).toString();
        if (key.startsWith(QLatin1String("operacion_")))
            emit operationRequested(key.mid(10).toInt());
        else if (key.startsWith(QLatin1String("capa_")))
            emit sectionRequested(QStringLiteral("capas"));
        else if (key.startsWith(QLatin1String("programa_"))) {
            emit sectionRequested(QStringLiteral("programa"));
            emit programRequested(key.mid(9).toInt());
        } else if (!key.isEmpty() && key != QLatin1String("operaciones") && key != QLatin1String("proyecto"))
            emit sectionRequested(key);
    });
    connect(tree_, &QTreeWidget::itemExpanded, this, &NavigatorPanel::place);
    connect(tree_, &QTreeWidget::itemCollapsed, this, &NavigatorPanel::place);
    for (auto sig : {&ProjectModel::layersReset, &ProjectModel::operationsChanged, &ProjectModel::boardChanged,
                     &ProjectModel::materialChanged, &ProjectModel::gcodeChanged, &ProjectModel::documentReset})
        connect(model_, sig, this, &NavigatorPanel::rebuild);
    connect(model_, &ProjectModel::workModeChanged, this, &NavigatorPanel::rebuild);
    connect(model_, &ProjectModel::layerChanged, this, [this](int i) {
        // En su sitio (el ojo que lo cambió sigue vivo)
        if (i < 0 || i >= model_->count())
            return;
        const auto &l = model_->at(i);
        // Todos los que tengan ese nombre: tras reconstruir el árbol, los ojos viejos siguen
        // vivos hasta la vuelta del bucle de eventos y findChild podía dar con uno de ellos
        for (auto *eye : tree_->findChildren<QToolButton *>(QStringLiteral("ojoCapa_%1").arg(i))) {
            eye->setIcon(icons::icon(QStringLiteral("eye"), l.visible ? QColor(0xD5, 0xDC, 0xE7) : QColor(0x6B, 0x72, 0x80)));
            eye->setToolTip(l.visible ? QStringLiteral("Ocultar") : QStringLiteral("Mostrar"));
            if (auto *name = eye->parentWidget()->findChild<QLabel *>(QStringLiteral("nombreCapaNavegador")))
                name->setEnabled(l.visible);
        }
    });
    connect(model_, &ProjectModel::operationChanged, this, [this](int i) {
        if (auto *it = item(QStringLiteral("operacion_%1").arg(i)); it && i < model_->operationCount()) {
            const auto &sp = model_->operation(i).spec;
            it->setText(0, QString::fromStdString(sp.isPause() ? std::string("Pausa") : sp.name));
        }
    });
    host->installEventFilter(this);
    rebuild();
    show();
    raise();
}

void NavigatorPanel::setDocumentName(const QString &name)
{
    docName_ = name;
    if (auto *it = item(QStringLiteral("proyecto")))
        it->setText(0, name);
}

void NavigatorPanel::setMachineName(const QString &name)
{
    machine_ = name;
    if (auto *it = item(QStringLiteral("maquina")))
        it->setText(0, QStringLiteral("Máquina: %1").arg(name));
}

void NavigatorPanel::setCollapsed(bool on)
{
    tree_->setVisible(!on);
    collapse_->setIcon(icons::icon(on ? QStringLiteral("expand") : QStringLiteral("collapse")));
    place();
}

bool NavigatorPanel::isCollapsed() const
{
    return tree_->isHidden();
}

QTreeWidgetItem *NavigatorPanel::item(const QString &key) const
{
    QList<QTreeWidgetItem *> stack;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        stack << tree_->topLevelItem(i);
    while (!stack.isEmpty()) {
        auto *it = stack.takeFirst();
        if (it->data(0, kKeyRole).toString() == key)
            return it;
        for (int i = 0; i < it->childCount(); ++i)
            stack << it->child(i);
    }
    return nullptr;
}

void NavigatorPanel::rebuild()
{
    QSet<QString> collapsed;
    for (const char *k : {"capas", "operaciones", "programa"})
        if (auto *it = item(QLatin1String(k)); it && !it->isExpanded())
            collapsed << QLatin1String(k);
    tree_->clear();
    auto add = [](QTreeWidgetItem *parent, const QString &key, const QString &icon, const QString &text) {
        auto *it = new QTreeWidgetItem(parent);
        it->setData(0, kKeyRole, key);
        if (!icon.isEmpty())
            it->setIcon(0, icons::icon(icon));
        it->setText(0, text);
        return it;
    };
    auto *root = new QTreeWidgetItem(tree_);
    root->setData(0, kKeyRole, QStringLiteral("proyecto"));
    root->setIcon(0, icons::icon(QStringLiteral("file")));
    root->setText(0, docName_);
    add(root, QStringLiteral("maquina"), QStringLiteral("cog"), QStringLiteral("Máquina: %1").arg(machine_));
    const bool pcb = !model_->isStandardMode();
    if (pcb) {
        auto *layers = add(root, QStringLiteral("capas"), QStringLiteral("folder"), QStringLiteral("Capas"));
        for (int i = 0; i < model_->count(); ++i) {
            const auto &l = model_->at(i);
            auto *it = add(layers, QStringLiteral("capa_%1").arg(i), QString(), QString());
            auto *w = new QWidget;
            auto *h = new QHBoxLayout(w);
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(5);
            auto *eye = new QToolButton;
            eye->setObjectName(QStringLiteral("ojoCapa_%1").arg(i));
            eye->setAutoRaise(true);
            eye->setProperty("ojoNavegador", true);
            eye->setFixedSize(18, 16);
            eye->setIcon(icons::icon(QStringLiteral("eye"), l.visible ? QColor(0xD5, 0xDC, 0xE7) : QColor(0x6B, 0x72, 0x80)));
            eye->setIconSize(QSize(13, 13));
            eye->setToolTip(l.visible ? QStringLiteral("Ocultar") : QStringLiteral("Mostrar"));
            connect(eye, &QToolButton::clicked, this, [this, i] {
                if (i < model_->count())
                    model_->setVisible(i, !model_->at(i).visible);
            });
            auto *sw = new QLabel;
            sw->setFixedSize(9, 9);
            sw->setStyleSheet(QStringLiteral("background:%1;border-radius:1px;").arg(l.color.name()));
            auto *name = new QLabel(QString::fromUtf8(layers::displayName(l.function)));
            name->setObjectName(QStringLiteral("nombreCapaNavegador"));
            name->setToolTip(l.source.name);
            name->setEnabled(l.visible);
            h->addWidget(eye);
            h->addWidget(sw);
            h->addWidget(name, 1);
            tree_->setItemWidget(it, 0, w);
        }
        layers->setExpanded(!collapsed.contains(QStringLiteral("capas")));
        const auto &b = model_->board();
        add(root, QStringLiteral("placa"), QStringLiteral("board"),
            QStringLiteral("Placa: %1 · %2 mm")
                .arg(b.sides == board::Sides::Double ? QStringLiteral("doble cara") : QStringLiteral("una cara"), mm(b.thickness)));
        add(root, QStringLiteral("placa"), QStringLiteral("cube"),
            QStringLiteral("Material: %1 × %2 mm").arg(mm(b.stockWidth), mm(b.stockHeight)))
            ->setData(0, kKeyRole, QStringLiteral("material_pcb"));
    } else {
        const auto &m = model_->material();
        add(root, QStringLiteral("material"), QStringLiteral("cube"),
            QStringLiteral("Material: %1 × %2 × %3 mm").arg(mm(m.width), mm(m.height), mm(m.thickness)));
        auto *progs = add(root, QStringLiteral("programa"), QStringLiteral("folder"), QStringLiteral("Programas G-code"));
        int k = 0;
        for (const auto &g : model_->gcodePrograms())
            add(progs, QStringLiteral("programa_%1").arg(k++), QStringLiteral("code"), g.name);
        progs->setExpanded(!collapsed.contains(QStringLiteral("programa")));
    }
    if (pcb) {
        auto *ops = add(root, QStringLiteral("operaciones"), QStringLiteral("folder"), QStringLiteral("Operaciones"));
        for (int i = 0; i < model_->operationCount(); ++i) {
            const auto &sp = model_->operation(i).spec;
            add(ops, QStringLiteral("operacion_%1").arg(i), OperationsPage::operationIconName(static_cast<int>(sp.type)),
                sp.isPause() ? QStringLiteral("Pausa") : QString::fromStdString(sp.name));
        }
        ops->setExpanded(!collapsed.contains(QStringLiteral("operaciones")));
        add(root, QStringLiteral("archivos"), QStringLiteral("folder"), QStringLiteral("Archivos importados"));
    }
    root->setExpanded(true);
    applyMarks();
    // «Material» de PCB abre la misma sección que la placa
    if (auto *it = item(QStringLiteral("material_pcb")))
        it->setData(0, kKeyRole, QStringLiteral("placa"));
    place();
}

void NavigatorPanel::place()
{
    if (!host_)
        return;
    int h = 0;
    if (!tree_->isHidden()) {
        // Alto justo para lo desplegado (sin barra de desplazamiento mientras quepa)
        QTreeWidgetItemIterator it(tree_, QTreeWidgetItemIterator::All);
        int rows = 0;
        for (; *it; ++it) {
            bool shown = true;
            for (auto *p = (*it)->parent(); p; p = p->parent())
                shown = shown && p->isExpanded();
            rows += shown ? 1 : 0;
        }
        Q_UNUSED(rows);
        tree_->doItemsLayout();
        QTreeWidgetItemIterator vis(tree_, QTreeWidgetItemIterator::All);
        for (; *vis; ++vis) {
            bool shown = true;
            for (auto *p = (*vis)->parent(); p; p = p->parent())
                shown = shown && p->isExpanded();
            if (shown)
                h += std::max(18, tree_->visualItemRect(*vis).height());
        }
        h += 8;
    }
    const int head = 26;
    const int maxH = std::max(80, host_->height() - 90);
    resize(280, std::min(maxH, head + h));
    move(10, 10);
    raise();
}

bool NavigatorPanel::eventFilter(QObject *o, QEvent *e)
{
    if (o == host_ && (e->type() == QEvent::Resize || e->type() == QEvent::Show))
        place();
    return QFrame::eventFilter(o, e);
}

void NavigatorPanel::setMarked(const QStringList &keys)
{
    if (marked_ == keys)
        return;
    marked_ = keys;
    applyMarks();
}

void NavigatorPanel::applyMarks()
{
    // En naranja (acento) lo que tiene abierta su ventana y lo elegido en ella
    QTreeWidgetItemIterator it(tree_);
    for (; *it; ++it) {
        const QString key = (*it)->data(0, kKeyRole).toString();
        const bool on = !key.isEmpty() && marked_.contains(key);
        (*it)->setForeground(0, on ? QBrush(theme::accent()) : QBrush());
        QFont f = (*it)->font(0);
        f.setBold(on);
        (*it)->setFont(0, f);
    }
}

} // namespace adza::app
