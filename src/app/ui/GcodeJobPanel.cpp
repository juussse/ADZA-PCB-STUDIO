// SPDX-License-Identifier: MIT
#include "GcodeJobPanel.h"

#include "Icons.h"
#include "Theme.h"
#include "services/GcodeExport.h"
#include "services/ProjectModel.h"
#include "gcode/Transform.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QSpinBox>
#include <QLineEdit>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace adza::app {

namespace {
int count(const Diagnostics &d, Severity s)
{
    int n = 0;
    for (const auto &x : d)
        n += x.severity == s;
    return n;
}

QColor severityColor(Severity s)
{
    return s == Severity::Error ? QColor(192, 57, 43) : s == Severity::Warning ? QColor(185, 119, 14) : QColor(120, 128, 140);
}
} // namespace

GcodeJobPanel::GcodeJobPanel(ProjectModel *model, QWidget *parent)
    : QGroupBox(QStringLiteral("Programa G-code"), parent), model_(model)
{
    setObjectName(QStringLiteral("panelGcode"));
    auto *v = new QVBoxLayout(this);

    auto *buttons = new QHBoxLayout;
    open_ = new QPushButton(icons::icon(QStringLiteral("plus"), Qt::white), QStringLiteral("Abrir G-code…"));
    open_->setObjectName(QStringLiteral("abrirGcode"));
    open_->setToolTip(QStringLiteral("Añadir programas G-code (Fusion y similares). También puede arrastrarlos a la ventana.\n"
                                     "Si hay varios, se ejecutan en este orden, con una pausa entre uno y otro."));
    theme::setRole(open_, theme::Role::Primary);
    up_ = new QPushButton(icons::icon(QStringLiteral("up")), QString());
    up_->setToolTip(QStringLiteral("Ejecutar antes"));
    down_ = new QPushButton(icons::icon(QStringLiteral("down")), QString());
    down_->setToolTip(QStringLiteral("Ejecutar después"));
    reload_ = new QPushButton(QStringLiteral("Recargar"));
    reload_->setObjectName(QStringLiteral("recargarGcode"));
    reload_->setToolTip(QStringLiteral("Sustituye el programa elegido por una versión nueva del archivo (por defecto, la misma "
                                       "ruta) y conserva la colocación, las secciones, los fiduciales, las mediciones y lo "
                                       "hecho que no cambió."));
    remove_ = new QPushButton(icons::icon(QStringLiteral("x")), QStringLiteral("Quitar"));
    remove_->setObjectName(QStringLiteral("quitarGcode"));
    clear_ = new QPushButton(icons::icon(QStringLiteral("trash"), QColor(192, 57, 43)), QString());
    clear_->setToolTip(QStringLiteral("Quitar todos los programas"));
    theme::setRole(clear_, theme::Role::Danger);
    buttons->addWidget(open_, 2);
    buttons->addWidget(up_);
    buttons->addWidget(down_);
    buttons->addWidget(reload_, 1);
    buttons->addWidget(remove_, 1);
    buttons->addWidget(clear_);
    v->addLayout(buttons);

    files_ = new QTreeWidget;
    files_->setObjectName(QStringLiteral("listaGcode"));
    files_->setHeaderLabels({QStringLiteral("Archivo"), QStringLiteral("Líneas"), QStringLiteral("Tiempo"), QStringLiteral("Estado"),
                             QStringLiteral("Grupo")});
    files_->setRootIsDecorated(false);
    files_->setMinimumHeight(72);
    files_->setMaximumHeight(110);
    files_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c)
        files_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    v->addWidget(files_);

    // --- Colocación en el material -----------------------------------------
    auto *place = new QGroupBox(QStringLiteral("Colocación en el material"));
    place->setObjectName(QStringLiteral("colocacionGcode"));
    auto *pf = new QFormLayout(place);
    auto spin = [](double lo, double hi, int dec, const QString &suffix, const QString &name) {
        auto *sp = new QDoubleSpinBox;
        sp->setRange(lo, hi);
        sp->setDecimals(dec);
        sp->setSuffix(suffix);
        sp->setKeyboardTracking(false);
        sp->setObjectName(name);
        sp->setMinimumWidth(70);   // sin esto pide el ancho de «-2000.000 mm» y desborda el panel
        return sp;
    };
    dx_ = spin(-2000, 2000, 3, QStringLiteral(" mm"), QStringLiteral("desplazarX"));
    dy_ = spin(-2000, 2000, 3, QStringLiteral(" mm"), QStringLiteral("desplazarY"));
    auto *moveRow = new QHBoxLayout;
    moveRow->addWidget(new QLabel(QStringLiteral("X")));
    moveRow->addWidget(dx_, 1);
    moveRow->addWidget(new QLabel(QStringLiteral("Y")));
    moveRow->addWidget(dy_, 1);
    pf->addRow(QStringLiteral("Desplazar:"), moveRow);
    rotation_ = spin(-360, 360, 2, QStringLiteral(" °"), QStringLiteral("girarGrados"));
    rotation_->setSingleStep(90);
    rotation_->setToolTip(QStringLiteral("Giro antihorario alrededor del punto elegido abajo"));
    rotLeft_ = new QPushButton(QStringLiteral("↺ 90°"));
    rotLeft_->setObjectName(QStringLiteral("girarIzquierda"));
    rotLeft_->setToolTip(QStringLiteral("Girar 90° a la izquierda"));
    rotRight_ = new QPushButton(QStringLiteral("↻ 90°"));
    rotRight_->setObjectName(QStringLiteral("girarDerecha"));
    rotRight_->setToolTip(QStringLiteral("Girar 90° a la derecha"));
    auto *rotRow = new QHBoxLayout;
    rotRow->addWidget(rotation_, 1);
    rotRow->addWidget(rotLeft_);
    rotRow->addWidget(rotRight_);
    pf->addRow(QStringLiteral("Girar:"), rotRow);
    pivot_ = new QComboBox;
    pivot_->setObjectName(QStringLiteral("pivoteColocacion"));
    pivot_->addItem(QStringLiteral("X0 Y0 del programa"), static_cast<int>(gcode::JobTransform::Pivot::ProgramOrigin));
    pivot_->addItem(QStringLiteral("Centro de lo que corta"), static_cast<int>(gcode::JobTransform::Pivot::CutCenter));
    pivot_->addItem(QStringLiteral("Centro de todos los programas"), static_cast<int>(gcode::JobTransform::Pivot::GroupCenter));
    pivot_->setToolTip(QStringLiteral("Punto alrededor del que se gira, espeja y escala.\n"
                                      "X0 Y0 del programa: su esquina sigue en la del material si no se desplaza.\n"
                                      "Centro de lo que corta: el programa gira en su sitio.\n"
                                      "Centro de todos los programas: el conjunto gira entero."));
    pf->addRow(QStringLiteral("Alrededor de:"), pivot_);
    mirrorX_ = new QCheckBox(QStringLiteral("Izquierda ↔ derecha"));
    mirrorX_->setObjectName(QStringLiteral("espejoX"));
    mirrorY_ = new QCheckBox(QStringLiteral("Arriba ↔ abajo"));
    mirrorY_->setObjectName(QStringLiteral("espejoY"));
    auto *mirRow = new QHBoxLayout;
    mirRow->addWidget(mirrorX_);
    mirRow->addWidget(mirrorY_);
    mirRow->addStretch(1);
    pf->addRow(QStringLiteral("Espejo:"), mirRow);
    scale_ = spin(1, 1000, 2, QStringLiteral(" %"), QStringLiteral("escalaPorcentaje"));
    scale_->setToolTip(QStringLiteral("Escala en X e Y (la profundidad Z no cambia)"));
    pf->addRow(QStringLiteral("Escala:"), scale_);
    center_ = new QPushButton(icons::icon(QStringLiteral("center")), QStringLiteral("Centrar en el material"));
    center_->setObjectName(QStringLiteral("centrarEnMaterial"));
    toOrigin_ = new QPushButton(icons::icon(QStringLiteral("target")), QStringLiteral("A X0 Y0"));
    toOrigin_->setObjectName(QStringLiteral("llevarAOrigen"));
    toOrigin_->setToolTip(QStringLiteral("Lleva la esquina inferior izquierda de lo que corta a la del material"));
    resetPlace_ = new QPushButton(icons::icon(QStringLiteral("reset")), QString());
    resetPlace_->setObjectName(QStringLiteral("restablecerColocacion"));
    resetPlace_->setToolTip(QStringLiteral("Sin colocación: el programa tal cual"));
    auto *placeButtons = new QHBoxLayout;
    placeButtons->addWidget(center_, 1);
    placeButtons->addWidget(toOrigin_);
    placeButtons->addWidget(resetPlace_);
    pf->addRow(placeButtons);
    // Cada programa tiene su colocación: los campos son los del elegido en la lista
    placeTarget_ = new QLabel;
    placeTarget_->setObjectName(QStringLiteral("colocacionDe"));
    placeTarget_->setWordWrap(true);
    applyAll_ = new QCheckBox(QStringLiteral("Aplicar a todos los programas (mover el conjunto)"));
    applyAll_->setObjectName(QStringLiteral("colocacionTodos"));
    applyAll_->setToolTip(QStringLiteral("Marcado: lo que cambie en los campos se aplica a todos los programas (los desplazamientos "
                                         "se suman a los de cada uno; giro, espejo, escala y punto de giro, iguales para todos)."));
    pf->addRow(placeTarget_);
    onlyProgram_ = new QCheckBox(QStringLiteral("Mover solo este programa (dentro de su grupo)"));
    onlyProgram_->setObjectName(QStringLiteral("colocacionSoloPrograma"));
    onlyProgram_->setToolTip(QStringLiteral("Sin marcar, los campos mueven el grupo entero (todos sus programas juntos)."));
    pf->addRow(onlyProgram_);
    pf->addRow(applyAll_);
    // Fresa o láser (las máquinas que encienden el láser con M3, como el husillo, lo necesitan)
    kind_ = new QComboBox;
    kind_->setObjectName(QStringLiteral("tipoPrograma"));
    kind_->addItems({QStringLiteral("Automático"), QStringLiteral("Fresa / broca"), QStringLiteral("Láser")});
    kind_->setToolTip(QStringLiteral(
        "Automático: láser si usa M4 o si corta con M3 sin bajar nunca de Z0.\nLáser: la máquina pasa a modo láser ($32=1) "
        "para este programa y, en el corte por secciones, cuenta como corte todo avance con el láser encendido (M3 o M4) a "
        "cualquier Z."));
    pf->addRow(QStringLiteral("Programa de:"), kind_);
    connect(kind_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (loading_)
            return;
        model_->setProgramKind(placementTarget(), i == 2   ? GcodeSource::Kind::Laser
                                                  : i == 1 ? GcodeSource::Kind::Mill
                                                           : GcodeSource::Kind::Auto);
    });
    // Lengüetas del programa elegido (contornos que atraviesan)
    tabs_ = new QCheckBox(QStringLiteral("Lengüetas en los contornos que atraviesan la placa"));
    tabs_->setObjectName(QStringLiteral("lenguetas"));
    tabs_->setToolTip(QStringLiteral("La fresa sube y deja material en unos tramos para que la pieza no se suelte antes de acabar "
                                     "(sobre todo en el corte por secciones). Solo en tramos rectos, lejos de las esquinas."));
    tabCount_ = new QSpinBox;
    tabCount_->setObjectName(QStringLiteral("numLenguetas"));
    tabCount_->setRange(1, 50);
    tabCount_->setValue(4);
    tabLength_ = spin(0.5, 100, 1, QStringLiteral(" mm"), QStringLiteral("largoLenguetas"));
    tabLength_->setValue(5);
    tabHeight_ = spin(0.1, 50, 2, QStringLiteral(" mm"), QStringLiteral("altoLenguetas"));
    tabHeight_->setValue(1.5);
    tabHeight_->setToolTip(QStringLiteral("Material que queda sobre el fondo de la placa en cada lengüeta."));
    auto *tabRow = new QHBoxLayout;
    tabRow->addWidget(tabCount_);
    tabRow->addWidget(new QLabel(QStringLiteral("× largo")));
    tabRow->addWidget(tabLength_);
    tabRow->addWidget(new QLabel(QStringLiteral("alto")));
    tabRow->addWidget(tabHeight_);
    pf->addRow(tabs_);
    pf->addRow(QStringLiteral("Lengüetas:"), tabRow);
    connect(tabs_, &QCheckBox::toggled, this, &GcodeJobPanel::applyTabs);
    connect(tabCount_, &QSpinBox::valueChanged, this, &GcodeJobPanel::applyTabs);
    connect(tabLength_, &QDoubleSpinBox::valueChanged, this, &GcodeJobPanel::applyTabs);
    connect(tabHeight_, &QDoubleSpinBox::valueChanged, this, &GcodeJobPanel::applyTabs);
    auto *placeNote = new QLabel(QStringLiteral("<span style='color:gray'>En el visor, Mayús + arrastrar mueve un programa. Z no cambia. La colocación se aplica al simular y "
                                                "al enviar.</span>"));
    placeNote->setWordWrap(true);
    placeNote->hide();   // en la ayuda de la colocación
    pf->addRow(placeNote);
    v->addWidget(place);

    summary_ = new QLabel;
    summary_->setObjectName(QStringLiteral("resumenGcode"));
    summary_->setWordWrap(true);
    summary_->setTextFormat(Qt::RichText);
    v->addWidget(summary_);

    // Lista (no árbol): ajusta el aviso entero en varias líneas y recalcula la altura al estrecharse
    notes_ = new QListWidget;
    notes_->setObjectName(QStringLiteral("avisosGcode"));
    notes_->setWordWrap(true);
    notes_->setTextElideMode(Qt::ElideNone);
    notes_->setResizeMode(QListView::Adjust);
    notes_->setUniformItemSizes(false);
    notes_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    notes_->setMinimumHeight(190);
    v->addWidget(notes_, 1);

    status_ = new QLabel;
    status_->setObjectName(QStringLiteral("estadoGcode"));
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::RichText);
    v->addWidget(status_);

    connect(open_, &QPushButton::clicked, this, &GcodeJobPanel::openRequested);
    connect(remove_, &QPushButton::clicked, this, [this] { model_->removeGcodeProgram(selectedFile()); });
    connect(reload_, &QPushButton::clicked, this, [this] { emit reloadRequested(selectedFile()); });
    files_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(files_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        auto *it = files_->itemAt(pos);
        if (!it)
            return;
        const int i = files_->indexOfTopLevelItem(it);
        QMenu menu(this);
        menu.addAction(QStringLiteral("Recargar G-code…"), this, [this, i] { emit reloadRequested(i); });
        // Grupos de colocación
        auto *mg = menu.addMenu(QStringLiteral("Grupo de colocación"));
        mg->setObjectName(QStringLiteral("menuGrupo"));
        const QString cur = model_->gcodePrograms()[i].group;
        mg->addAction(QStringLiteral("Nuevo grupo con este programa…"), this, [this, i] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, QStringLiteral("Nuevo grupo"), QStringLiteral("Nombre del grupo:"),
                                                       QLineEdit::Normal,
                                                       QStringLiteral("Grupo %1").arg(model_->placementGroups().size() + 1), &ok)
                                     .trimmed();
            if (ok && !name.isEmpty())
                model_->setProgramGroup(i, name);
        });
        for (const QString &g : model_->placementGroups())
            if (g != cur)
                mg->addAction(QStringLiteral("Añadir al grupo «%1»").arg(g), this, [this, i, g] { model_->setProgramGroup(i, g); });
        if (!cur.isEmpty()) {
            mg->addAction(QStringLiteral("Sacar del grupo «%1»").arg(cur), this, [this, i] { model_->setProgramGroup(i, QString()); });
            mg->addAction(QStringLiteral("Renombrar el grupo «%1»…").arg(cur), this, [this, cur] {
                bool ok = false;
                const QString name = QInputDialog::getText(this, QStringLiteral("Renombrar el grupo"), QStringLiteral("Nombre:"),
                                                           QLineEdit::Normal, cur, &ok)
                                         .trimmed();
                if (ok && !name.isEmpty())
                    model_->renamePlacementGroup(cur, name);
            });
        }
        menu.addAction(QStringLiteral("Quitar"), this, [this, i] { model_->removeGcodeProgram(i); });
        menu.exec(files_->viewport()->mapToGlobal(pos));
    });
    connect(up_, &QPushButton::clicked, this, [this] {
        const int i = selectedFile();
        model_->moveGcodeProgram(i, i - 1);
        if (i > 0)
            files_->setCurrentItem(files_->topLevelItem(i - 1));
    });
    connect(down_, &QPushButton::clicked, this, [this] {
        const int i = selectedFile();
        model_->moveGcodeProgram(i, i + 1);
        if (i + 1 < files_->topLevelItemCount())
            files_->setCurrentItem(files_->topLevelItem(i + 1));
    });
    connect(clear_, &QPushButton::clicked, this, [this] {
        if (!model_->gcodePrograms().isEmpty()
            && QMessageBox::question(this, QStringLiteral("Quitar programas"), QStringLiteral("¿Quitar todos los programas G-code?"))
                   == QMessageBox::Yes)
            model_->clearGcodePrograms();
    });
    connect(files_, &QTreeWidget::currentItemChanged, this, [this] { showFile(selectedFile()); });

    for (auto *sp : {dx_, dy_, rotation_, scale_})
        connect(sp, &QDoubleSpinBox::valueChanged, this, &GcodeJobPanel::applyTransform);
    for (auto *cb : {mirrorX_, mirrorY_})
        connect(cb, &QCheckBox::toggled, this, &GcodeJobPanel::applyTransform);
    connect(pivot_, &QComboBox::activated, this, &GcodeJobPanel::applyTransform);
    auto turn = [this](double deg) {
        double r = std::remainder(rotation_->value() + deg, 360.0);   // en (−180, 180]
        if (r <= -180)
            r += 360;
        rotation_->setValue(r);
    };
    connect(rotLeft_, &QPushButton::clicked, this, [turn] { turn(90); });
    connect(rotRight_, &QPushButton::clicked, this, [turn] { turn(-90); });
    auto targetBounds = [this](double &x0, double &y0, double &x1, double &y1) {
        if (editingGroup()) {
            // La caja de todo el grupo
            const QString g = model_->gcodePrograms()[placementTarget()].group;
            bool any = false;
            for (int i = 0; i < model_->gcodePrograms().size(); ++i) {
                double a, b, c, d;
                if (model_->gcodePrograms()[i].group != g || !programBounds(i, a, b, c, d))
                    continue;
                if (!any)
                    x0 = a, y0 = b, x1 = c, y1 = d;
                x0 = std::min(x0, a), y0 = std::min(y0, b), x1 = std::max(x1, c), y1 = std::max(y1, d);
                any = true;
            }
            return any;
        }
        return applyAll_->isChecked() || model_->gcodePrograms().size() < 2 ? placedBounds(x0, y0, x1, y1)
                                                                          : programBounds(placementTarget(), x0, y0, x1, y1);
    };
    connect(center_, &QPushButton::clicked, this, [this, targetBounds] {
        double x0, y0, x1, y1;
        if (targetBounds(x0, y0, x1, y1))
            shiftTargets(model_->material().width / 2 - (x0 + x1) / 2, model_->material().height / 2 - (y0 + y1) / 2);
    });
    connect(toOrigin_, &QPushButton::clicked, this, [this, targetBounds] {
        double x0, y0, x1, y1;
        if (targetBounds(x0, y0, x1, y1))
            shiftTargets(-x0, -y0);
    });
    connect(resetPlace_, &QPushButton::clicked, this, [this] {
        if (editingGroup()) {
            auto g = groupTransforms();
            g[model_->gcodePrograms()[placementTarget()].group] = gcode::JobTransform{};
            commitPlacement(ownTransforms(), g);
            return;
        }
        QList<gcode::JobTransform> ts;
        for (int i = 0; i < model_->gcodePrograms().size(); ++i)
            ts << (applyAll_->isChecked() || i == placementTarget() ? gcode::JobTransform{} : model_->programTransform(i));
        commitTransforms(ts);
    });
    connect(applyAll_, &QCheckBox::toggled, this, &GcodeJobPanel::populateTransform);
    connect(onlyProgram_, &QCheckBox::toggled, this, &GcodeJobPanel::populateTransform);
    connect(model_, &ProjectModel::gcodeChanged, this, &GcodeJobPanel::populateTransform);
    connect(model_, &ProjectModel::jobTransformChanged, this, &GcodeJobPanel::populateTransform);
    populateTransform();
    refreshList();
}

void GcodeJobPanel::selectProgram(int index)
{
    if (index >= 0 && index < files_->topLevelItemCount())
        files_->setCurrentItem(files_->topLevelItem(index));
}

int GcodeJobPanel::placementTarget() const
{
    const int i = selectedFile();
    return i >= 0 && i < model_->gcodePrograms().size() ? i : 0;
}

void GcodeJobPanel::commitTransforms(const QList<gcode::JobTransform> &t)
{
    commitPlacement(t, groupTransforms());
}

void GcodeJobPanel::commitPlacement(const QList<gcode::JobTransform> &own, const QHash<QString, gcode::JobTransform> &groups)
{
    if (applier_)
        applier_(own, groups);
    else
        model_->setPlacement(own, groups);
}

QList<gcode::JobTransform> GcodeJobPanel::ownTransforms() const
{
    QList<gcode::JobTransform> t;
    for (int i = 0; i < model_->gcodePrograms().size(); ++i)
        t << model_->programTransform(i);
    return t;
}

QHash<QString, gcode::JobTransform> GcodeJobPanel::groupTransforms() const
{
    QHash<QString, gcode::JobTransform> g;
    for (const QString &n : model_->placementGroups())
        g.insert(n, model_->groupTransform(n));
    return g;
}

bool GcodeJobPanel::editingGroup() const
{
    const auto &progs = model_->gcodePrograms();
    const int t = placementTarget();
    return t >= 0 && t < progs.size() && !progs[t].group.isEmpty() && !onlyProgram_->isChecked();
}

void GcodeJobPanel::shiftTargets(double ddx, double ddy)
{
    if (editingGroup()) {
        auto g = groupTransforms();
        const QString name = model_->gcodePrograms()[placementTarget()].group;
        g[name].dx += ddx, g[name].dy += ddy;
        commitPlacement(ownTransforms(), g);
        return;
    }
    QList<gcode::JobTransform> ts;
    for (int i = 0; i < model_->gcodePrograms().size(); ++i) {
        auto t = model_->programTransform(i);
        if (applyAll_->isChecked() || i == placementTarget())
            t.dx += ddx, t.dy += ddy;
        ts << t;
    }
    commitTransforms(ts);
}

bool GcodeJobPanel::programBounds(int index, double &x0, double &y0, double &x1, double &y1) const
{
    return job_ && index >= 0 && index < static_cast<int>(job_->programs.size()) && job_->programs[static_cast<size_t>(index)]
           && gcode::feedBounds(*job_->programs[static_cast<size_t>(index)], x0, y0, x1, y1);
}

QList<int> GcodeJobPanel::affectedPrograms() const
{
    const auto &progs = model_->gcodePrograms();
    const int t = placementTarget();
    QList<int> out;
    if (t < 0 || t >= progs.size())
        return out;
    const bool all = applyAll_->isChecked() && progs.size() > 1 && !editingGroup();
    for (int i = 0; i < progs.size(); ++i)
        if (i == t || all || (editingGroup() && progs[i].group == progs[t].group))
            out << i;
    return out;
}

void GcodeJobPanel::populateTransform()
{
    QTimer::singleShot(0, this, [this] { emit targetsChanged(affectedPrograms()); });
    loading_ = true;
    const auto &progs = model_->gcodePrograms();
    const bool grp = editingGroup();
    const QString gname = placementTarget() < progs.size() ? progs[placementTarget()].group : QString();
    const gcode::JobTransform t = grp ? model_->groupTransform(gname) : model_->programTransform(placementTarget());
    onlyProgram_->setVisible(!gname.isEmpty());
    applyAll_->setVisible(progs.size() > 1 && !grp);
    placeTarget_->setVisible(progs.size() > 1);
    if (grp) {
        int members = 0;
        for (const auto &g : progs)
            members += g.group == gname;
        placeTarget_->setText(QStringLiteral("Colocación del <b>grupo «%1»</b> (%2 programas que se mueven juntos).")
                                  .arg(gname.toHtmlEscaped())
                                  .arg(members));
    } else if (progs.size() > 1)
        placeTarget_->setText(applyAll_->isChecked()
                                  ? QStringLiteral("Colocación de <b>todos los programas</b> (se muestra la de «%1»).")
                                        .arg(progs[placementTarget()].name.toHtmlEscaped())
                                  : QStringLiteral("Colocación de <b>«%1»</b> (cada programa tiene la suya: elíjalo en la lista).")
                                        .arg(progs[placementTarget()].name.toHtmlEscaped()));
    dx_->setValue(t.dx);
    dy_->setValue(t.dy);
    rotation_->setValue(t.rotationDeg);
    scale_->setValue(t.scale * 100);
    mirrorX_->setChecked(t.mirrorX);
    mirrorY_->setChecked(t.mirrorY);
    pivot_->setCurrentIndex(pivot_->findData(static_cast<int>(t.pivot)));
    loading_ = false;
}

void GcodeJobPanel::applyTransform()
{
    if (loading_)
        return;
    gcode::JobTransform t;
    t.dx = dx_->value();
    t.dy = dy_->value();
    t.rotationDeg = rotation_->value();
    t.scale = scale_->value() / 100.0;
    t.mirrorX = mirrorX_->isChecked();
    t.mirrorY = mirrorY_->isChecked();
    t.pivot = static_cast<gcode::JobTransform::Pivot>(pivot_->currentData().toInt());
    const int target = placementTarget();
    if (editingGroup()) {
        auto g = groupTransforms();
        g[model_->gcodePrograms()[target].group] = t;
        commitPlacement(ownTransforms(), g);
        return;
    }
    const auto cur = model_->programTransform(target);
    QList<gcode::JobTransform> ts;
    for (int i = 0; i < model_->gcodePrograms().size(); ++i) {
        auto ti = model_->programTransform(i);
        if (i == target) {
            ti = t;
        } else if (applyAll_->isChecked()) {
            // El conjunto: los desplazamientos se suman; lo demás, igual para todos
            ti.dx += t.dx - cur.dx, ti.dy += t.dy - cur.dy;
            ti.rotationDeg = t.rotationDeg, ti.scale = t.scale, ti.mirrorX = t.mirrorX, ti.mirrorY = t.mirrorY, ti.pivot = t.pivot;
        }
        ts << ti;
    }
    if (ts.isEmpty())
        model_->setJobTransform(t);
    else
        commitTransforms(ts);
}

bool GcodeJobPanel::placedBounds(double &x0, double &y0, double &x1, double &y1) const
{
    if (!job_)
        return false;
    bool any = false;
    for (const auto &p : job_->programs) {
        double a, b, c, d;
        if (!p || !gcode::feedBounds(*p, a, b, c, d))
            continue;
        if (!any)
            x0 = a, y0 = b, x1 = c, y1 = d;
        x0 = std::min(x0, a), y0 = std::min(y0, b), x1 = std::max(x1, c), y1 = std::max(y1, d);
        any = true;
    }
    return any;
}


int GcodeJobPanel::selectedFile() const
{
    auto *it = files_->currentItem();
    return it ? files_->indexOfTopLevelItem(it) : -1;
}

void GcodeJobPanel::setJob(std::shared_ptr<const StandardJob> job)
{
    job_ = std::move(job);
    refreshList();
}

void GcodeJobPanel::refreshList()
{
    const int keep = std::max(0, selectedFile());
    files_->clear();
    const auto &srcs = model_->gcodePrograms();
    for (int i = 0; i < srcs.size(); ++i) {
        auto *it = new QTreeWidgetItem;
        it->setText(0, QStringLiteral("%1. %2").arg(i + 1).arg(srcs[i].name));
        it->setToolTip(0, srcs[i].origin.isEmpty() ? srcs[i].name : srcs[i].origin);
        if (job_ && i < static_cast<int>(job_->programs.size())) {
            const auto &p = *job_->programs[static_cast<size_t>(i)];
            const auto &d = job_->fileDiagnostics[static_cast<size_t>(i)];
            it->setText(1, QString::number(p.lineCount));
            it->setText(2, QString::fromStdString(gcode::formatDuration(p.totalSeconds)));
            const int e = count(d, Severity::Error), w = count(d, Severity::Warning);
            it->setText(3, e ? QStringLiteral("%1 error(es)").arg(e)
                             : w ? QStringLiteral("%1 aviso(s)").arg(w) : QStringLiteral("Correcto"));
            it->setForeground(3, e ? severityColor(Severity::Error) : w ? severityColor(Severity::Warning) : QColor(30, 132, 73));
        }
        it->setText(4, srcs[i].group.isEmpty() ? QStringLiteral("—") : srcs[i].group);
        it->setToolTip(4, QStringLiteral("Grupo de colocación: los programas de un grupo se mueven juntos. Clic derecho para "
                                         "cambiarlo."));
        files_->addTopLevelItem(it);
    }
    const bool any = !srcs.isEmpty();
    for (auto *b : {remove_, up_, down_, clear_, center_, toOrigin_})
        b->setEnabled(any);
    if (any)
        files_->setCurrentItem(files_->topLevelItem(std::min(keep, static_cast<int>(srcs.size()) - 1)));
    else
        showFile(-1);

    // Estado general: los errores impiden enviar; las advertencias, no
    if (!any) {
        status_->setText(QStringLiteral("<span style='color:gray'>Abra el programa G-code generado con Fusion u otro CAM. "
                                        "Se valida según GRBL 1.1 y se comprueba contra el material y la máquina.</span>"));
    } else if (job_) {
        const int e = count(job_->job.diagnostics, Severity::Error);
        const int w = count(job_->job.diagnostics, Severity::Warning);
        status_->setText(e ? QStringLiteral("<span style='color:#c0392b'><b>%1 error(es)</b>: GRBL no lo ejecutaría; no se "
                                            "puede enviar hasta corregirlos.</span>").arg(e)
                           : w ? QStringLiteral("<span style='color:#b9770e'>%1 advertencia(s): revíselas; se puede enviar igual.</span>").arg(w)
                               : QStringLiteral("<span style='color:#1e8449'>Listo para enviar: sin errores ni advertencias.</span>"));
    }
}

void GcodeJobPanel::populateTabs()
{
    const auto &progs = model_->gcodePrograms();
    const int t = placementTarget();
    const bool any = t >= 0 && t < progs.size();
    const bool was = loading_;
    loading_ = true;
    if (any) {
        tabs_->setChecked(progs[t].tabs);
        tabCount_->setValue(progs[t].tabCount);
        tabLength_->setValue(progs[t].tabLength);
        tabHeight_->setValue(progs[t].tabHeight);
        kind_->setCurrentIndex(progs[t].kind == GcodeSource::Kind::Laser ? 2 : progs[t].kind == GcodeSource::Kind::Mill ? 1 : 0);
    }
    for (QWidget *w : std::initializer_list<QWidget *>{tabs_, tabCount_, tabLength_, tabHeight_, kind_})
        w->setEnabled(any);
    loading_ = was;
}

void GcodeJobPanel::applyTabs()
{
    if (loading_)
        return;
    model_->setProgramTabs(placementTarget(), tabs_->isChecked(), tabCount_->value(), tabLength_->value(), tabHeight_->value());
}

void GcodeJobPanel::showFile(int index)
{
    populateTransform();   // los campos de colocación, los de este programa
    populateTabs();
    notes_->clear();
    if (!job_ || index < 0 || index >= static_cast<int>(job_->programs.size())) {
        summary_->clear();
        return;
    }
    const auto &p = *job_->programs[static_cast<size_t>(index)];
    const int changes = job_->toolChanges[static_cast<size_t>(index)];
    QString s = QStringLiteral("<b>%1</b> líneas · %2 movimientos · <b>%3</b><br>")
                    .arg(p.lineCount)
                    .arg(p.moves.size())
                    .arg(QString::fromStdString(gcode::formatDuration(p.totalSeconds)));
    if (p.hasBounds)
        s += QStringLiteral("X %1 … %2 · Y %3 … %4 · Z %5 … %6 mm")
                 .arg(p.minX, 0, 'f', 2)
                 .arg(p.maxX, 0, 'f', 2)
                 .arg(p.minY, 0, 'f', 2)
                 .arg(p.maxY, 0, 'f', 2)
                 .arg(p.minZ, 0, 'f', 2)
                 .arg(p.maxZ, 0, 'f', 2);
    // Herramientas que se simulan (cabecera de Fusion y palabras T)
    if (index < static_cast<int>(job_->job.files.size())) {
        QStringList names;
        for (const auto &bt : job_->job.files[static_cast<size_t>(index)].toolsByLine) {
            const QString n = QString::fromStdString(bt.second.name);
            if (!names.contains(n))
                names << n;
        }
        if (!names.isEmpty())
            s += QStringLiteral("<br>Herramientas: %1").arg(names.join(QStringLiteral(", ")).toHtmlEscaped());
    }
    if (changes > 0)
        s += QStringLiteral("<br>%1 cambio(s) de herramienta → pausa M0").arg(changes);
    if (p.pauseCount > changes)
        s += QStringLiteral("<br>%1 pausa(s) M0 del propio programa").arg(p.pauseCount - changes);
    summary_->setText(s);
    for (const auto &d : job_->fileDiagnostics[static_cast<size_t>(index)]) {
        if (d.severity == Severity::Info)
            continue;
        auto *it = new QListWidgetItem(icons::icon(QStringLiteral("warn"), severityColor(d.severity)),
                                       (d.line > 0 ? QStringLiteral("Línea %1 · ").arg(d.line) : QString())
                                           + QString::fromStdString(d.message));
        it->setForeground(severityColor(d.severity));
        it->setData(Qt::UserRole, d.line);
        notes_->addItem(it);
    }
    if (notes_->count() == 0) {
        auto *it = new QListWidgetItem(QStringLiteral("Sin avisos para GRBL 1.1 ni para el material"));
        it->setForeground(QColor(30, 132, 73));
        notes_->addItem(it);
    }
}

} // namespace adza::app
