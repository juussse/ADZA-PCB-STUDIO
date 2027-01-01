// SPDX-License-Identifier: MIT
// Pruebas de interfaz con la plataforma "offscreen" (sin pantalla).
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include "services/MachineProfileStore.h"
#include "ui/MachineProfileDialog.h"
#include "ui/GcodeJobPanel.h"
#include "ui/MainWindow.h"
#include "ui/ToolLibraryDialog.h"
#include "ui/OperationsPage.h"
#include "ui/DesignTransformPanel.h"
#include "ui/GcodeExportDialog.h"
#include "ui/SimulationPage.h"
#include "ui/SafetyDialogs.h"
#include "ui/ToolChangeDialog.h"
#include "ui/SimulationView.h"
#include "ui/ViewCube.h"
#include "ui/UpdateDialog.h"
#include "services/Updater.h"
#include <miniz.h>
#include "ui/CalibrationPage.h"
#include "ui/CncPage.h"
#include "ui/Controls.h"
#include "ui/SendJobDialog.h"
#include "ui/Theme.h"
#include "ui/PcbViewer.h"
#include "ui/SectionPanel.h"
#include "ui/OperationEditor.h"
#include "ui/BoardSetupPanel.h"
#include "ui/GrblSettingsDialog.h"
#include "ui/JogKeysDialog.h"
#include "ui/FlipDialog.h"
#include "ui/UsageMonitor.h"
#include "ui/kit/CommandRegistry.h"
#include "ui/kit/Fields.h"
#include "ui/kit/ViewBar.h"
#include "ui/kit/Ribbon.h"
#include "ui/kit/ShortcutsDialog.h"
#include "ui/kit/ErrorReportDialog.h"
#include "ui/kit/NavigatorPanel.h"
#include "ui/PcbViewer3D.h"
#include "ui/HomePage.h"
#include "services/RecentProjects.h"
#include "ui/Icons.h"
#include "services/UsageLog.h"
#include "calib/DoubleSide.h"
#include <QKeyEvent>
#include <QWindow>
#include <QKeySequenceEdit>
#include "services/GrblLink.h"
#include "services/JobSender.h"
#include "ui/Render3D.h"
#include "ui/ReliefRender.h"
#include "sim/MaterialSim.h"
#include "services/MachineLink.h"
#include "gcode/GcodeProgram.h"
#include "gcode/StandardJob.h"
#include "services/ProjectModel.h"
#include "services/GcodeExport.h"
#include "services/ToolLibraryStore.h"

#include <QAction>
#include <QDockWidget>
#include <QCheckBox>
#include <QRadioButton>
#include <QTabWidget>
#include <QComboBox>
#include <QMenu>
#include <QTreeWidget>
#include <QTabBar>

#include <QApplication>
#include <QElapsedTimer>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QMouseEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QDir>
#include "services/ImportService.h"
#include "calib/GcodeCorrector.h"
#include <QStandardPaths>
#include <QTableWidget>
#include <QLocale>
#include <QDialogButtonBox>
#include <QScreen>
#include <QDoubleSpinBox>
#include "ui/Notifications.h"
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QVBoxLayout>
#include "services/UndoHistory.h"
#include "services/HeightMapHistory.h"
#include "services/ProjectFile.h"
#include <QTemporaryDir>
#include <QFormLayout>
#include <QFocusEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QToolButton>
#include <QMenuBar>
#include <QWidgetAction>
#include <QWheelEvent>

using namespace adza;
using namespace adza::app;

namespace {
/// Espera procesando eventos hasta que se cumpla la condición.
bool QTest_wait(const std::function<bool()> &cond, int ms = 15000)
{
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        if (t.elapsed() > ms)
            return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 10);
    }
    return true;
}
} // namespace

TEST_CASE("Diálogo de máquinas: editar, validar y guardar")
{
    QTemporaryDir tmp;
    MachineProfileStore store(tmp.path());
    MachineProfileDialog dlg(&store);
    dlg.show();

    auto *save = dlg.findChild<QPushButton *>("guardar");
    auto *tx = dlg.findChild<QDoubleSpinBox *>("recorridoX");
    auto *rpmMin = dlg.findChild<QDoubleSpinBox *>("rpmMin");
    auto *val = dlg.findChild<QLabel *>("validacion");
    REQUIRE(save);
    REQUIRE(tx);
    CHECK(tx->value() == doctest::Approx(300));
    CHECK_FALSE(save->isEnabled()); // sin cambios

    tx->setValue(310);
    CHECK(save->isEnabled());

    // Valor incoherente: el botón se desactiva y se explica el error
    rpmMin->setValue(20000);
    CHECK_FALSE(save->isEnabled());
    CHECK(val->text().contains("husillo"));
    rpmMin->setValue(0);
    CHECK(save->isEnabled());

    // Añadir una tercera sonda 3D y cambiar su diámetro
    dlg.findChild<QPushButton *>("anadir3d")->click();
    CHECK(dlg.findChild<QListWidget *>("sondas")->count() == 3);
    dlg.findChild<QDoubleSpinBox *>("diametroPunta")->setValue(1.5);

    save->click();
    CHECK_FALSE(save->isEnabled());

    machine::MachineProfile p;
    REQUIRE(store.load("Genmitsu 3020-PRO MAX V2", p));
    CHECK(p.travelX == doctest::Approx(310));
    REQUIRE(p.probes.size() == 3);
    CHECK(p.probes[2].type == machine::ProbeType::Mechanical3D);
    CHECK(p.probes[2].tipDiameter == doctest::Approx(1.5));

    // Renombrar: el archivo antiguo desaparece y el perfil sigue activo
    auto *name = dlg.findChild<QLineEdit *>("nombre");
    name->setText("Genmitsu taller");
    emit name->textEdited(name->text());
    save->click();
    CHECK(store.names() == QStringList{"Genmitsu taller"});
    CHECK(store.activeName() == "Genmitsu taller");
}

TEST_CASE("Ventana principal: importar en segundo plano y listar capas")
{
    QTemporaryDir tmp;
    const QString f = tmp.path() + "/placa-F_Cu.gbr";
    {
        QFile out(f);
        REQUIRE(out.open(QIODevice::WriteOnly));
        out.write("%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,1*%\nD10*\nX0Y0D03*\nM02*\n");
    }
    const QString bad = tmp.path() + "/no-existe.gbr";

    MainWindow w;
    w.show();
    QEventLoop loop;
    QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
    QTimer::singleShot(10000, &loop, &QEventLoop::quit); // límite de seguridad
    w.importPaths({f, bad});
    loop.exec();
    CHECK_FALSE(w.isImporting());
    auto *table = w.findChild<QTableWidget *>("tablaArchivos");
    REQUIRE(table);
    CHECK(table->rowCount() == 1);
    CHECK(table->item(0, 2)->text() == QString::fromUtf8("Cobre superior"));
}

TEST_CASE("Biblioteca de herramientas: crear un láser y guardar")
{
    QTemporaryDir tmp;
    ToolLibraryStore store(tmp.path() + "/tools.json");
    auto machine = machine::genmitsu3020ProMaxV2();
    ToolLibraryDialog dlg(&store, &machine);
    dlg.show();
    const size_t before = dlg.tools().size();

    auto *laserAction = dlg.findChild<QAction *>(QStringLiteral("nueva_%1").arg(static_cast<int>(tools::ToolType::Laser)));
    REQUIRE(laserAction);
    laserAction->trigger();
    REQUIRE(dlg.tools().size() == before + 1);
    auto *name = dlg.findChild<QLineEdit *>("nombreHerramienta");
    name->setText("Láser azul");
    emit name->textEdited(name->text());
    auto *tip = dlg.findChild<QDoubleSpinBox *>("punta");
    tip->setValue(0.08);
    auto *save = dlg.findChild<QPushButton *>("guardarBiblioteca");
    REQUIRE(save->isEnabled());
    save->click();
    CHECK_FALSE(save->isEnabled());

    auto lib = store.load();
    REQUIRE(lib.size() == before + 1);
    CHECK(lib.back().type == tools::ToolType::Laser);
    CHECK(lib.back().tipDiameter == doctest::Approx(0.08));
    CHECK(QString::fromStdString(lib.back().name) == QString::fromUtf8("Láser azul"));

    // Una fresa en V con ángulo imposible no se guarda
    dlg.findChild<QAction *>(QStringLiteral("nueva_%1").arg(static_cast<int>(tools::ToolType::VBit)))->trigger();
    dlg.findChild<QDoubleSpinBox *>("angulo")->setValue(5);   // válido (límite)
    dlg.findChild<QDoubleSpinBox *>("punta")->setValue(5.0);  // mayor que el vástago: error
    CHECK(dlg.findChild<QLabel *>("validacionHerramienta")->text().contains("punta"));
}

TEST_CASE("Ventana principal: placa, vistas y proyecto .adza")
{
    QTemporaryDir tmp;
    const QString top = tmp.path() + "/p-F_Cu.gbr", bot = tmp.path() + "/p-B_Cu.gbr", edge = tmp.path() + "/p-Edge_Cuts.gbr";
    auto write = [](const QString &f, const char *c) {
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    write(top, "%TF.FileFunction,Copper,L1,Top*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,1*%\nD10*\nX5000000Y5000000D03*\nM02*\n");
    write(bot, "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,1*%\nD10*\nX5000000Y5000000D03*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\nX30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");

    MainWindow w;
    w.show();
    QEventLoop loop;
    QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    w.importPaths({top, bot, edge});
    loop.exec();

    auto *m = w.model();
    REQUIRE(m->count() == 3);
    // Material propuesto automáticamente alrededor del contorno (30 × 20 + 2 × 5 mm)
    CHECK(m->board().stockDefined);
    CHECK(m->board().stockWidth == doctest::Approx(40.0).epsilon(1e-3));
    // Una cara (inferior) por defecto: el cobre superior no se fabrica
    CHECK_FALSE(m->isFabricated(0));

    auto *sides = w.findChild<QComboBox *>("tipoPlaca");
    REQUIRE(sides);
    sides->setCurrentIndex(1);
    emit sides->activated(1);
    CHECK(m->board().sides == board::Sides::Double);
    CHECK(m->isFabricated(0));
    auto *th = w.findChild<QDoubleSpinBox *>("espesor");
    th->setValue(0.8);
    CHECK(m->board().thickness == doctest::Approx(0.8));

    // Cambiar de vista no falla y conserva el modelo
    w.setView(MainWindow::View::Bottom);
    w.setView(MainWindow::View::ThreeD);
    w.grab();
    w.setView(MainWindow::View::Top);

    const QString proj = tmp.path() + "/placa.adza";
    REQUIRE(w.saveProjectAs(proj));
    CHECK_FALSE(m->isModified());

    MainWindow w2;
    REQUIRE(w2.openProject(proj));
    CHECK(w2.model()->count() == 3);
    CHECK(w2.model()->board().sides == board::Sides::Double);
    CHECK(w2.model()->board().thickness == doctest::Approx(0.8));
    CHECK_FALSE(w2.model()->isModified());
    m->setModified(false);
}

TEST_CASE("Operaciones: secuencia ordenada, generación en segundo plano y proyecto")
{
    QTemporaryDir tmp;
    auto write = [](const QString &f, const char *c) {
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    const QString bot = tmp.path() + "/p-B_Cu.gbr", edge = tmp.path() + "/p-Edge_Cuts.gbr", drl = tmp.path() + "/p-PTH.drl";
    write(bot, "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10R,2X2*%\n%ADD11C,0.4*%\nD10*\n"
               "X8000000Y10000000D03*\nX22000000Y10000000D03*\nD11*\nX8000000Y10000000D02*\nX22000000Y10000000D01*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\n"
                "X30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");
    write(drl, "M48\nMETRIC\nT1C0.8\n%\nT1\nX8.0Y10.0\nX22.0Y10.0\nM30\n");

    MainWindow w;
    w.show();
    QEventLoop loop;
    QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    w.importPaths({bot, edge, drl});
    loop.exec();
    auto *m = w.model();
    REQUIRE(m->count() == 3);

    // Transformación del diseño: girar 90° (no crea ninguna operación)
    auto *rot = w.findChild<QPushButton *>("rotarIzquierda");
    REQUIRE(rot);
    rot->click();
    CHECK(m->placement().rotationDeg == doctest::Approx(90));
    CHECK(m->operationCount() == 0);
    CHECK(m->designBounds().width() == doctest::Approx(20.0));
    // El material se reajusta al diseño girado
    auto b = m->board();
    geo::BBox d;
    d.extend(geo::Point(m->designBounds().left(), m->designBounds().top()));
    d.extend(geo::Point(m->designBounds().right(), m->designBounds().bottom()));
    b.fitStockTo(d);
    m->setBoard(b);

    auto *page = w.operationsPage();
    REQUIRE(page);
    // Esta prueba trata del orden; las pausas automáticas tienen la suya
    auto *autoP = w.findChild<QCheckBox *>("pausasAutomaticas");
    REQUIRE(autoP);
    autoP->setChecked(false);
    CHECK_FALSE(m->sequenceSettings().autoPauses);
    page->addOperation(cam::OperationType::Contour);
    page->addOperation(cam::OperationType::Isolation);
    page->addOperation(cam::OperationType::Drilling);
    REQUIRE(m->operationCount() == 3);
    // El contorneado va primero: la revisión de la secuencia lo advierte
    auto *info = w.findChild<QLabel *>("revisionSecuencia");
    CHECK(info->text().contains("contorneado"));
    // Subir la perforación dos veces y bajar el contorneado al final
    page->selectOperation(2);
    page->moveSelected(-1);
    page->moveSelected(-1);
    CHECK(m->operation(0).spec.type == cam::OperationType::Drilling);
    page->selectOperation(1);
    page->moveSelected(+1);
    CHECK(m->operation(2).spec.type == cam::OperationType::Contour);
    CHECK(info->text().contains("sin observaciones"));
    auto *tree = w.findChild<QTreeWidget *>("secuencia");
    CHECK(tree->topLevelItem(0)->text(0) == "1");
    CHECK(tree->topLevelItem(2)->text(1).contains("Contorneado"));

    QEventLoop gen;
    QObject::connect(page, &OperationsPage::generationFinished, &gen, &QEventLoop::quit);
    QTimer::singleShot(30000, &gen, &QEventLoop::quit);
    page->generateAll();
    gen.exec();
    CHECK_FALSE(page->isBusy());
    for (int i = 0; i < 3; ++i) {
        INFO(m->operation(i).spec.name);
        CHECK(m->operation(i).status == OpStatus::Ready);
        REQUIRE(m->operation(i).result);
        CHECK(m->operation(i).graphics);
    }
    CHECK(m->operation(1).result->ok());   // aislamiento
    CHECK(m->operation(2).result->ok());   // contorneado
    // Cambiar la colocación invalida las trayectorias
    rot->click();
    CHECK(m->operation(1).status == OpStatus::Stale);

    // Captura de la pestaña (sin fallos al dibujar las trayectorias)
    w.showTab(MainWindow::TabOperations);
    w.grab();

    const QString proj = tmp.path() + "/ops.adza";
    REQUIRE(w.saveProjectAs(proj));
    MainWindow w2;
    REQUIRE(w2.openProject(proj));
    REQUIRE(w2.model()->operationCount() == 3);
    CHECK(w2.model()->operation(0).spec.type == cam::OperationType::Drilling);
    CHECK(w2.model()->operation(2).spec.type == cam::OperationType::Contour);
    CHECK(w2.model()->placement().rotationDeg == doctest::Approx(180));
    m->setModified(false);
}

TEST_CASE("Etapa E: transformaciones en Previsualización, pausas, exportación y simulación")
{
    QTemporaryDir tmp;
    auto write = [](const QString &f, const char *c) {
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    const QString bot = tmp.path() + "/p-B_Cu.gbr", edge = tmp.path() + "/p-Edge_Cuts.gbr", drl = tmp.path() + "/p-PTH.drl";
    write(bot, "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10R,2X2*%\n%ADD11C,0.4*%\nD10*\n"
               "X8000000Y10000000D03*\nX22000000Y10000000D03*\nD11*\nX8000000Y10000000D02*\nX22000000Y10000000D01*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\n"
                "X30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");
    write(drl, "M48\nMETRIC\nT1C0.8\nT2C1.0\n%\nT1\nX8.0Y10.0\nX22.0Y10.0\nT2\nX15.0Y15.0\nM30\n");

    MainWindow w;
    w.show();
    QEventLoop loop;
    QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    w.importPaths({bot, edge, drl});
    loop.exec();
    auto *m = w.model();
    REQUIRE(m->count() == 3);

    // Las transformaciones del diseño están en la pestaña Preparar, junto al visor
    auto *panel = w.findChild<DesignTransformPanel *>();
    REQUIRE(panel);
    CHECK(w.page(MainWindow::TabPrepare)->isAncestorOf(panel));
    CHECK(w.page(MainWindow::TabPrepare)->isAncestorOf(w.viewer()));
    CHECK_FALSE(w.page(MainWindow::TabOperations)->isAncestorOf(panel));
    const double x0 = m->designBounds().left();
    panel->nudge(2.0, 0);
    CHECK(m->designBounds().left() == doctest::Approx(x0 + 2.0));
    panel->nudge(-2.0, 0);
    auto b = m->board();
    geo::BBox d;
    d.extend(geo::Point(m->designBounds().left(), m->designBounds().top()));
    d.extend(geo::Point(m->designBounds().right(), m->designBounds().bottom()));
    b.fitStockTo(d);
    m->setBoard(b);

    // Secuencia con pausas automáticas
    auto *page = w.operationsPage();
    CHECK(w.findChild<QCheckBox *>("pausasAutomaticas")->isChecked());
    page->addOperation(cam::OperationType::Isolation);
    page->addOperation(cam::OperationType::Drilling);
    page->addOperation(cam::OperationType::Contour);
    // aislamiento · pausa · perforación · pausa · contorneado
    REQUIRE(m->operationCount() == 5);
    CHECK(m->operation(1).spec.isPause());
    CHECK(m->operation(3).spec.isPause());
    auto *tree = w.findChild<QTreeWidget *>("secuencia");
    CHECK(tree->topLevelItem(1)->text(1) == QString::fromStdString(m->operation(1).spec.name));
    CHECK(tree->topLevelItem(1)->text(4) == "Automática");
    // Regresión (cierre inesperado): desmarcar la casilla de una operación con
    // el ratón reconstruye la secuencia (la pausa automática deja de hacer falta)
    // mientras Qt aún procesa el clic.
    {
        auto clickCheck = [&](int row) {
            w.showTab(MainWindow::TabOperations);
            QApplication::processEvents();
            const QRect r = tree->visualItemRect(tree->topLevelItem(row));
            const int x = tree->header()->sectionPosition(1) + 10 - tree->header()->offset();
            const QPoint p(x, r.center().y());
            for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent ev(type, p, tree->viewport()->mapToGlobal(p), Qt::LeftButton,
                               type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(tree->viewport(), &ev);
            }
            QApplication::processEvents();
        };
        const std::string drillId = m->operation(2).spec.id;
        clickCheck(2);                              // desactiva la perforación
        const int d = m->indexOfOperation(drillId);
        REQUIRE(d >= 0);
        CHECK_FALSE(m->operation(d).spec.enabled);
        CHECK(m->operationCount() == 4);            // queda una sola pausa entre aislamiento y contorno
        clickCheck(d);                              // y la vuelve a activar
        REQUIRE(m->operationCount() == 5);
        CHECK(m->operation(m->indexOfOperation(drillId)).spec.enabled);
        CHECK(m->operation(1).spec.isPause());
        CHECK(m->operation(2).spec.id == drillId);
    }
    // Pausa manual después del aislamiento → sustituye a la automática
    page->selectOperation(0);
    const int manual = page->addPause();
    CHECK(manual == 1);
    CHECK(m->operationCount() == 5);
    CHECK_FALSE(m->operation(1).spec.automatic);
    // Se edita su mensaje desde el editor
    auto *msg = w.findChild<QLineEdit *>("mensajePausa");
    REQUIRE(msg);
    msg->setText("Aspirar las virutas");
    emit msg->editingFinished();
    CHECK(m->operation(1).spec.pauseMessage == "Aspirar las virutas");

    QEventLoop gen;
    QObject::connect(page, &OperationsPage::generationFinished, &gen, &QEventLoop::quit);
    QTimer::singleShot(30000, &gen, &QEventLoop::quit);
    page->generateAll();
    gen.exec();
    CHECK_FALSE(page->isBusy());
    // La perforación usa dos brocas: sus subelementos muestran la pausa interna
    const int drillIdx = 2;
    REQUIRE(m->operation(drillIdx).spec.type == cam::OperationType::Drilling);
    auto *drillRow = tree->topLevelItem(drillIdx);
    REQUIRE(drillRow->childCount() == 3);
    CHECK(drillRow->child(1)->text(1).contains(QStringLiteral("Cambio a")));

    // Diálogo de exportación: siempre un archivo por herramienta, en carpeta o en ZIP
    popup::setAutomaticAnswers(true);
    GcodeExportDialog dlg(m, machine::genmitsu3020ProMaxV2(), &w);
    for (const auto &dg : dlg.result().diagnostics)
        MESSAGE(dg.message);
    REQUIRE(dlg.result().ok());
    // aislamiento | broca 0.8 | broca 1.0 | contorno
    CHECK(dlg.result().files.size() == 4);
    CHECK(dlg.result().pauses == 3);
    for (const auto &f : dlg.result().files)
        CHECK(f.text.find("\nM0") == std::string::npos);
    QString err;
    CHECK(dlg.saveTo(tmp.path(), &err).size() == 5);    // 4 + LEEME
    CHECK(err.isEmpty());
    dlg.findChild<QRadioButton *>("exportarZip")->setChecked(true);
    CHECK(dlg.zipSelected());
    CHECK(dlg.saveZip(tmp.path() + "/trabajo.zip", &err));
    CHECK(QFile::exists(tmp.path() + "/trabajo.zip"));
    dlg.findChild<QRadioButton *>("exportarZip")->setChecked(false);

    // Simulación: archivos en orden y ensayo del trabajo completo
    page->simulate();
    auto *sim = w.simulationPage();
    REQUIRE(sim->program());
    CHECK(w.currentTab() == MainWindow::TabSimulation);
    CHECK(sim->fileCount() == 4);
    CHECK(sim->program()->ok());
    CHECK(sim->program()->pauseCount == 0);
    auto *speed = sim->findChild<QComboBox *>("velocidadSimulacion");
    speed->setCurrentIndex(speed->findData(1000));
    popup::lastMessages().clear();
    sim->startRehearsal();
    for (int k = 0; k < 200 && sim->rehearsing(); ++k) {
        QEventLoop run;
        QTimer::singleShot(20, &run, &QEventLoop::quit);
        run.exec();
    }
    CHECK_FALSE(sim->rehearsing());
    CHECK(sim->currentFile() == 3);
    CHECK(sim->stopMessage().contains("terminado"));
    // Sin ventanas entre archivos: solo la lista de seguridad al empezar el ensayo
    const QString msgs = popup::lastMessages().join("\n");
    CHECK(popup::lastMessages().filter("Lista de seguridad").size() == 1);
    CHECK_FALSE(msgs.contains("Fin del archivo"));
    CHECK_FALSE(msgs.contains("Trabajo terminado"));

    // Arranque de material: al final del último archivo la placa está mecanizada
    {
        auto *view = sim->findChild<SimulationView *>();
        REQUIRE(view);
        CHECK(view->materialRemoval());
        sim->showFile(3);
        sim->seek(sim->totalTime());
        view->grab();                               // dibuja y aplica los cortes
        const auto side = dlg.result().files[3].side;
        const auto &hm = view->heightMap(side);
        int cut = 0, through = 0;
        for (int j = 0; j < hm.ny(); ++j)
            for (int i = 0; i < hm.nx(); ++i) {
                cut += hm.at(i, j) < -0.01f;
                through += hm.through(i, j);
            }
        CHECK(cut > 0);                             // aislamiento de los archivos anteriores
        CHECK(through > 0);                         // taladros y contorno atraviesan
        // Volver atrás restaura el estado anterior al archivo
        sim->seek(0);
        view->grab();
        int through0 = 0;
        for (int j = 0; j < hm.ny(); ++j)
            for (int i = 0; i < hm.nx(); ++i)
                through0 += view->heightMap(side).through(i, j);
        CHECK(through0 < through);
        // De cerca, la zona a la vista se simula con celdas más finas; de lejos, no
        sim->seek(sim->totalTime());
        view->resize(800, 600);
        view->setCameraMode(SimulationView::CameraMode::FollowTool);    // acerca la planta
        auto zoomIn = [&] {
            QWheelEvent wheel(QPointF(400, 300), view->mapToGlobal(QPointF(400, 300)), QPoint(), QPoint(0, 720), Qt::NoButton,
                              Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(view, &wheel);
            view->grab();
            view->refreshDetail();
            view->waitForDetail();
            return view->detailFactor();
        };
        const int k1 = zoomIn();
        CHECK(k1 >= 2);
        CHECK(zoomIn() > k1);
        view->setCameraMode(SimulationView::CameraMode::Standard);
        view->refreshDetail();
        CHECK(view->detailFactor() == 1);
        // Vistas 3D, cámara que sigue a la herramienta y cubo de orientación
        view->setMode(SimulationView::Mode::ThreeD);
        view->setCameraMode(SimulationView::CameraMode::FollowTool);
        sim->seek(sim->totalTime() / 2);
        view->grab();
        view->refreshDetail();
        view->waitForDetail();
        view->grab();
        double yaw = 0, pitch = 0;
        CHECK_FALSE(viewcube::pick(view->camera(), viewcube::area(view->size()), QPointF(500, 500), yaw, pitch));
        CHECK(viewcube::pick(view->camera(), viewcube::area(view->size()), viewcube::area(view->size()).center(), yaw, pitch));
        view->setCameraMode(SimulationView::CameraMode::Standard);
        view->setMode(SimulationView::Mode::Plan);
    }

    // Sin fijar Z, continuar exige confirmación (la respuesta automática es «no»)
    ToolChangeDialog noZ(dlg.result().files[1], machine::genmitsu3020ProMaxV2(), nullptr, &w);
    CHECK_FALSE(noZ.tryContinue());
    popup::setAutomaticAnswers(false);
    w.grab();
    m->setModified(false);
}


TEST_CASE("Render3D: la placa tapa la herramienta píxel a píxel")
{
    using namespace adza::app;
    auto render = [&](double pitch, QPointF &toolPx) {
        OrbitCamera cam;
        cam.target = {20, 15, 0};
        cam.distance = 120;
        cam.yawDeg = -30;
        cam.pitchDeg = pitch;
        Render3D r;
        r.begin(400, 300, cam, QRect(0, 0, 400, 300));
        r.addOccluderBox(0, 0, 40, 30, -16, 0);     // placa de 1,6 mm con profundidad ×10
        r.addFrustum({20, 15, 2}, 0, 15, 1.5, 1.5, qRgb(255, 0, 0), 0.6f);
        Render3D::RV v;
        REQUIRE(r.project({20, 15, 6}, v));
        toolPx = {v.sx, v.sy};
        return r.finish().copy();
    };
    QPointF px;
    // Desde abajo: la herramienta queda detrás de la placa → no se dibuja nada
    const QImage below = render(-40, px);
    CHECK(qAlpha(below.pixel(px.toPoint())) == 0);
    // Desde arriba: la herramienta se ve, translúcida
    const QImage above = render(40, px);
    const QRgb c = above.pixel(px.toPoint());
    CHECK(qAlpha(c) > 0);
    CHECK(qAlpha(c) < 255);
    // Cámara muy cerca, con la placa detrás de ella: la caja se recorta en el
    // plano cercano y sigue tapando lo que hay debajo de la superficie
    {
        OrbitCamera cam;
        cam.target = {20, 15, 0};
        cam.distance = 8;
        cam.yawDeg = 0;
        cam.pitchDeg = 20;
        Render3D r;
        r.begin(400, 300, cam, QRect(0, 0, 400, 300));
        r.addOccluderBox(-500, -500, 500, 500, -16, 0);
        r.addFrustum({20, 15, 0}, -10, -1, 1.0, 1.0, qRgb(255, 0, 0), 0.6f);   // enterrada
        Render3D::RV v;
        REQUIRE(r.project({20, 15, -5}, v));
        CHECK(qAlpha(r.finish().pixel(QPointF(v.sx, v.sy).toPoint())) == 0);
    }
}


TEST_CASE("Etapa F: calibración en la máquina simulada y correcciones del G-code")
{
    QTemporaryDir tmp;
    auto write = [](const QString &f, const char *c) {
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    const QString bot = tmp.path() + "/f-B_Cu.gbr", edge = tmp.path() + "/f-Edge_Cuts.gbr";
    write(bot, "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10R,2X2*%\n%ADD11C,0.4*%\nD10*\n"
               "X8000000Y10000000D03*\nX22000000Y10000000D03*\nD11*\nX8000000Y10000000D02*\nX22000000Y10000000D01*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\n"
                "X30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");
    popup::setAutomaticAnswers(true);
    popup::setCriticalAutoAnswer(false);
    MainWindow w;
    w.show();
    {
        QEventLoop loop;
        QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        w.importPaths({bot, edge});
        loop.exec();
    }
    auto *m = w.model();
    auto b = m->board();
    geo::BBox d;
    d.extend(geo::Point(m->designBounds().left(), m->designBounds().top()));
    d.extend(geo::Point(m->designBounds().right(), m->designBounds().bottom()));
    b.margin = 6;
    b.fitStockTo(d);
    m->setBoard(b);
    REQUIRE(m->board().stockWidth == doctest::Approx(42));

    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    REQUIRE(cal);
    REQUIRE(cnc);
    // La calibración está dentro de la pestaña Dispositivo (como Candle: una sola vista de la máquina)
    CHECK(w.page(MainWindow::TabCnc) == cnc);
    CHECK(cnc->isAncestorOf(cal));
    cal->setSide(board::MachiningSide::Bottom);

    // Fiduciales anchos sugeridos y su operación, al principio de la secuencia
    cal->suggestFiducials();
    REQUIRE(m->calibration().fiducials.positions.size() == 3);
    auto *page = w.operationsPage();
    page->addOperation(cam::OperationType::Isolation);
    cal->addFiducialOperation();
    REQUIRE(m->operation(0).spec.type == cam::OperationType::Fiducials);
    {
        QEventLoop gen;
        QObject::connect(page, &OperationsPage::generationFinished, &gen, &QEventLoop::quit);
        QTimer::singleShot(30000, &gen, &QEventLoop::quit);
        page->generateAll();
        gen.exec();
    }
    REQUIRE(m->operation(0).result);
    CHECK(m->operation(0).result->ok());

    // 1) Mapa de alturas con la sonda de continuidad
    cal->selectProbe(0);
    // «Ajustar a la placa»: la zona cubre la placa completa (1 mm dentro del borde)
    cal->fitHeightMapToBoard();
    {
        const auto g = cal->heightMapGrid();
        CHECK(g.x0 == doctest::Approx(1));
        CHECK(g.y0 == doctest::Approx(1));
        CHECK(g.x1 == doctest::Approx(m->board().stockWidth - 1));
        CHECK(g.y1 == doctest::Approx(m->board().stockHeight - 1));
    }
    // Rejilla con tres esquinas sobre los fiduciales: aviso y reajuste automático
    {
        calib::GridSpec g;
        g.x0 = 3, g.y0 = 3, g.x1 = m->board().stockWidth - 3, g.y1 = m->board().stockHeight - 3;
        g.nx = 5, g.ny = 4;
        cal->setHeightMapGrid(g);
        CHECK(cal->heightMapHoleConflicts().size() == 3);
    }
    popup::lastMessages().clear();
    REQUIRE(cal->measureHeightMap());
    CHECK(popup::lastMessages().join("\n").contains("Puntos sobre taladros"));
    // Por defecto solo se dejan de medir los puntos sobre agujeros (el resto, interpolado)
    CHECK(cal->heightMapHoleConflicts().size() == 3);
    CHECK(m->calibration().side(board::MachiningSide::Bottom).heightMap.scattered());
    // Vistas del mapa: colores, relieve exagerado (planta y 3D) y solo puntos
    cal->setHeightMapView(CalibrationPage::HeightView::Relief);
    cnc->visualizer()->grab();
    cnc->visualizer()->setMode(SimulationView::Mode::ThreeD);
    cnc->visualizer()->grab();
    cnc->visualizer()->setMode(SimulationView::Mode::Plan);
    cal->setHeightMapView(CalibrationPage::HeightView::Points);
    cnc->visualizer()->grab();
    cal->setHeightMapView(CalibrationPage::HeightView::Colors);
    const auto &hm = m->calibration().side(board::MachiningSide::Bottom).heightMap;
    REQUIRE(hm.measured());
    CHECK(hm.maxZ() - hm.minZ() > 0.01);          // la placa simulada no es plana
    CHECK(hm.invalidCount() == 0);
    // 2) Fiduciales anchos con la sonda 3D: la placa real está girada 0,5°
    cal->selectProbe(1);
    for (int i = 0; i < 3; ++i)
        REQUIRE(cal->probeFiducial(i));
    const auto &fit = m->calibration().side(board::MachiningSide::Bottom).fiducialFit;
    REQUIRE(fit.ok);
    CHECK(fit.t.angleDeg() == doctest::Approx(0.5).epsilon(0.01));
    CHECK(fit.t.tx == doctest::Approx(0.6).epsilon(0.02));
    CHECK(fit.t.ty == doctest::Approx(-0.45).epsilon(0.02));
    CHECK(fit.maxResidual < 0.01);
    // 3) Bordes de la placa con la sonda 3D
    REQUIRE(cal->measureEdges());
    const auto &ed = m->calibration().side(board::MachiningSide::Bottom).edges;
    REQUIRE(ed.measured);
    CHECK(ed.angleDeg == doctest::Approx(0.5).epsilon(0.02));
    // 4) Fiduciales finos a ojo: la herramienta va a la predicción (vista
    //    ampliada) y se asigna la posición actual
    cal->setFiducialKind(board::FiducialKind::Fine);
    CHECK(m->calibration().fiducials.diameter == doctest::Approx(0.8));
    cal->clearFiducial(0);
    cal->goToFiducial(0);
    CHECK(w.findChild<QAbstractButton *>("ampliarHerramienta")->isChecked());
    REQUIRE(cal->assignFiducial(0));
    CHECK(m->calibration().side(board::MachiningSide::Bottom).fiducialFit.maxResidual < 0.05);
    cnc->visualizer()->grab();
    // De vuelta a los anchos: la operación de taladrado queda desactualizada y se regenera
    cal->setFiducialKind(board::FiducialKind::Wide);
    CHECK(m->operation(0).status == OpStatus::Stale);
    {
        QEventLoop gen;
        QObject::connect(page, &OperationsPage::generationFinished, &gen, &QEventLoop::quit);
        QTimer::singleShot(30000, &gen, &QEventLoop::quit);
        page->generateAll();
        gen.exec();
    }

    // Pestaña CNC: sin mapa activado hay un aviso crítico
    auto hasCritical = [](const std::vector<calib::Notice> &v) {
        for (const auto &n : v)
            if (n.level == calib::NoticeLevel::Critical)
                return true;
        return false;
    };
    CHECK(hasCritical(cnc->currentNotices()));
    cnc->setHeightMapEnabled(true);
    cnc->setAlignMethod(calib::AlignMethod::Fiducials);
    CHECK(m->calibration().settings.heightMap);
    CHECK(m->calibration().settings.align == calib::AlignMethod::Fiducials);
    CHECK_FALSE(hasCritical(cnc->currentNotices()));
    // La cara superior (sin medir) usa la alineación medida en la inferior: ejes de sujeción fijos
    {
        auto *share = w.findChild<QCheckBox *>("alineacionCompartida");
        REQUIRE(share);
        CHECK(share->isChecked());
        bool shared = false;
        CHECK(calib::alignmentFor(m->calibration(), board::MachiningSide::Top, &shared));
        CHECK(shared);
        share->setChecked(false);
        CHECK_FALSE(calib::alignmentFor(m->calibration(), board::MachiningSide::Top));
        share->setChecked(true);
    }
    // Exportar: los archivos de la cara inferior llevan las correcciones
    {
        GcodeExportDialog dlg(m, machine::genmitsu3020ProMaxV2(), &w);
        for (const auto &dg : dlg.result().diagnostics)
            if (dg.severity == Severity::Error)
                MESSAGE(dg.message);
        REQUIRE(dlg.result().ok());
        int corrected = 0;
        for (const auto &f : dlg.result().files)
            corrected += f.text.find("ADZA CORRECCIONES APLICADAS") != std::string::npos;
        CHECK(corrected == static_cast<int>(dlg.result().files.size()));
        CHECK_FALSE(hasCritical(dlg.notices()));
        CHECK(dlg.confirmNotices());
        // Sin aplicar las correcciones: aviso crítico y, por defecto, se cancela
        dlg.setApplyCorrections(false);
        CHECK(hasCritical(dlg.notices()));
        CHECK_FALSE(dlg.confirmNotices());
        CHECK(dlg.result().files.front().text.find("ADZA CORRECCIONES") == std::string::npos);
    }
    // Desactivar el mapa pide confirmación crítica: «Cancelar» lo deja activado
    cnc->setHeightMapEnabled(false);
    CHECK(m->calibration().settings.heightMap);
    popup::setCriticalAutoAnswer(true);
    cnc->setHeightMapEnabled(false);
    CHECK_FALSE(m->calibration().settings.heightMap);
    popup::setCriticalAutoAnswer(false);
    cnc->setHeightMapEnabled(true);
    w.grab();

    // Envío del trabajo (corregido) a la máquina simulada, línea a línea
    REQUIRE(cnc->loadProjectJob());
    auto *sender = cnc->sender();
    REQUIRE(sender->fileCount() == 2);                    // fiduciales (fresa) + aislamiento (fresa en V)
    CHECK(sender->file(0).text.find("ADZA CORRECCIONES APLICADAS") != std::string::npos);
    CHECK(sender->rows().size() > 20);
    int changes = 0;
    cnc->setToolChangeHandler([&](ToolChangeDialog &d) {
        ++changes;
        d.raiseToToolChange();
        d.jog(6, 6, 0);                                    // al punto de referencia del mapa (sobre el cobre)
        auto *link = cnc->machineLink();
        d.setJogStep(1.0);
        while (link->tipGap() > 4.0)
            d.jog(0, 0, -d.jogStep());
        CHECK(d.probeZ());
        return d.tryContinue();
    });
    cnc->setSimulationSpeed(1000);
    REQUIRE(cnc->startJob());
    CHECK(sender->busy());
    for (int k = 0; k < 600 && sender->state() != JobSender::State::Finished && sender->state() != JobSender::State::Error; ++k) {
        QEventLoop run;
        QTimer::singleShot(20, &run, &QEventLoop::quit);
        run.exec();
    }
    INFO(sender->lastError().toStdString());
    REQUIRE(sender->state() == JobSender::State::Finished);
    CHECK(changes == 1);
    CHECK(sender->currentFile() == 1);
    for (const auto &r : sender->rows())
        CHECK(r.state == SenderRow::Done);
    // El visualizador muestra la herramienta donde terminó el programa
    const auto end = sender->position();
    CHECK(cnc->visualizer()->livePosition().x == doctest::Approx(end.x));
    CHECK(cnc->visualizer()->isLive());
    cnc->visualizer()->grab();
    // Consola: una orden manual y su respuesta
    cnc->sendConsole("$#");
    CHECK(cnc->consoleText().contains("[G54:"));
    // Pausa y detención a mitad de un archivo
    sender->showFile(0);
    cnc->setSimulationSpeed(1);
    REQUIRE(cnc->startJob());
    cnc->pauseOrResume();
    CHECK(sender->state() == JobSender::State::Paused);
    cnc->pauseOrResume();
    CHECK(sender->state() == JobSender::State::Running);
    cnc->stopJob();
    CHECK(sender->state() == JobSender::State::Stopped);

    // Diálogo «Enviar a la CNC»: comprobaciones obligatorias y avisos críticos aceptados expresamente
    {
        int calls = 0;
        bool critical = true;
        cnc->setSimulationSpeed(1);
        cnc->setSendDialogHandler([&](SendJobDialog &d) {
            ++calls;
            critical = d.hasCritical();
            CHECK_FALSE(d.canSend());          // nada marcado todavía
            d.checkAll();
            return d.canSend();
        });
        REQUIRE(cnc->openSendDialog());
        CHECK(calls == 1);
        CHECK_FALSE(critical);
        CHECK(sender->busy());
        CHECK(sender->currentFile() == 0);
        cnc->stopJob();
        // Sin mapa de alturas: aviso crítico; con las casillas marcadas aún no se puede enviar
        popup::setCriticalAutoAnswer(true);
        cnc->setHeightMapEnabled(false);
        popup::setCriticalAutoAnswer(false);
        cnc->setSendDialogHandler([&](SendJobDialog &d) {
            critical = d.hasCritical();
            d.checkAll();
            CHECK_FALSE(d.canSend());
            d.acceptRisk(true);
            return d.canSend();
        });
        REQUIRE(cnc->openSendDialog());
        CHECK(critical);
        cnc->stopJob();
        // Volver a activarlo desde el propio diálogo regenera el trabajo sin el aviso
        cnc->setSendDialogHandler([&](SendJobDialog &d) {
            CHECK(d.hasCritical());
            auto *hmBox = d.findChild<QCheckBox *>("envioMapa");
            REQUIRE(hmBox);
            hmBox->setChecked(true);
            CHECK_FALSE(d.hasCritical());
            CHECK(d.job().files.front().text.find("ADZA CORRECCIONES APLICADAS") != std::string::npos);
            return false;                       // cancelar
        });
        CHECK_FALSE(cnc->openSendDialog());
        CHECK(m->calibration().settings.heightMap);
        CHECK_FALSE(sender->busy());
        cnc->setSendDialogHandler({});
    }

    // El proyecto guarda la calibración
    const QString path = tmp.path() + "/calib.adza";
    REQUIRE(w.saveProjectAs(path));
    MainWindow w2;
    REQUIRE(w2.openProject(path));
    const auto &c2 = w2.model()->calibration();
    CHECK(c2.settings.heightMap);
    CHECK(c2.settings.align == calib::AlignMethod::Fiducials);
    CHECK(c2.settings.shareAlignment);
    CHECK(c2.fiducials.positions.size() == 3);
    CHECK(c2.side(board::MachiningSide::Bottom).heightMap.nx == hm.nx);
    CHECK(c2.side(board::MachiningSide::Bottom).fiducialFit.ok);
    CHECK(c2.side(board::MachiningSide::Bottom).edges.angleDeg == doctest::Approx(ed.angleDeg));
    m->setModified(false);
    w2.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}


TEST_CASE("Interfaz 0.7: barra superior, tema azul marino, modo simple, asistente, resumen y línea de tiempo")
{
    QTemporaryDir tmp;
    auto write = [](const QString &f, const char *c) {
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    const QString bot = tmp.path() + "/g-B_Cu.gbr", edge = tmp.path() + "/g-Edge_Cuts.gbr", drl = tmp.path() + "/g.drl";
    write(bot, "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,2*%\n%ADD11C,0.4*%\nD10*\n"
               "X8000000Y10000000D03*\nX22000000Y10000000D03*\nD11*\nX8000000Y10000000D02*\nX22000000Y10000000D01*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\n"
                "X30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");
    write(drl, "M48\nMETRIC\nT1C0.8\n%\nT1\nX8.0Y10.0\nX22.0Y10.0\nM30\n");
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.show();
    {
        QEventLoop loop;
        QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        w.importPaths({bot, edge, drl});
        loop.exec();
    }
    auto *m = w.model();
    REQUIRE(m->count() == 3);
    auto b = m->board();
    geo::BBox d;
    d.extend(geo::Point(m->designBounds().left(), m->designBounds().top()));
    d.extend(geo::Point(m->designBounds().right(), m->designBounds().bottom()));
    b.margin = 6;
    b.fitStockTo(d);
    m->setBoard(b);

    // Barra superior: cuatro pestañas de flujo, solo texto
    QStringList titles;
    for (int i = 0; i < 4; ++i) {
        auto *tb = w.findChild<QPushButton *>(QStringLiteral("pestana%1").arg(i));
        REQUIRE(tb);
        titles << tb->text();
    }
    CHECK(titles == QStringList({"Preparar", "Operaciones", "Simular", "Dispositivo"}));
    w.findChild<QPushButton *>("pestana2")->click();
    CHECK(w.currentTab() == MainWindow::TabSimulation);
    w.showTab(MainWindow::TabCnc);
    CHECK(w.findChild<QPushButton *>("pestana3")->isChecked());
    w.showTab(MainWindow::TabPrepare);

    // Tema grafito y cobre, oscuro o claro (también el fondo de los visores)
    w.setThemeMode(false);
    const QColor lightBg = theme::viewportBackground();
    CHECK(theme::current() == theme::Mode::Light);
    CHECK(qApp->styleSheet().contains("#ECEBE9"));     // fondo claro
    w.setThemeMode(true);
    CHECK(theme::current() == theme::Mode::Dark);
    CHECK(theme::viewportBackground() != lightBg);
    CHECK(qApp->styleSheet().contains("#1B1C1F"));     // grafito de la barra
    CHECK(qApp->styleSheet().contains("#D98A4A"));     // cobre (acento de fábrica)
    w.setThemeMode(false);

    // Modo simple: sin los ajustes avanzados y con el asistente rápido
    auto *panel = w.findChild<DesignTransformPanel *>();
    auto *quick = w.findChild<QWidget *>("asistenteRapido");
    REQUIRE(quick);
    w.setExpertMode(false);
    CHECK(panel->isHidden());
    CHECK_FALSE(quick->isHidden());
    CHECK_FALSE(w.commands()->action("vista.modoExperto")->isChecked());
    w.setExpertMode(true);
    CHECK_FALSE(panel->isHidden());
    CHECK(quick->isHidden());
    w.setExpertMode(false);

    // Asistente rápido: placa de una cara, calidad fina (3 pasadas), generada al momento
    auto *page = w.operationsPage();
    {
        QEventLoop loop;
        QObject::connect(page, &OperationsPage::generationFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(20000, &loop, &QEventLoop::quit);
        CHECK(page->createQuickSequence(OperationsPage::QuickPlan::SingleSide, 2) == 3);
        loop.exec();
    }
    int iso = -1;
    for (int i = 0; i < m->operationCount(); ++i)
        if (m->operation(i).spec.type == cam::OperationType::Isolation)
            iso = i;
    REQUIRE(iso >= 0);
    CHECK(m->operation(iso).spec.passes == 3);
    CHECK(m->operation(iso).spec.side == board::MachiningSide::Bottom);   // el cobre está abajo
    // Resumen del trabajo: una fila por operación, cambios de herramienta y aviso del mapa
    auto *table = w.findChild<QTableWidget *>("tablaResumen");
    REQUIRE(table);
    CHECK(table->rowCount() == 3);
    CHECK_FALSE(table->item(0, 2)->text().contains("sin generar"));
    const QString changes = w.findChild<QLabel *>("cambiosHerramienta")->text();
    CHECK(changes.contains("al inicio"));
    CHECK(changes.contains("antes de"));
    CHECK(w.findChild<QLabel *>("avisoResumen")->text().contains("Mapa de alturas desactivado"));
    // Sustituir la secuencia pide confirmación (aquí: no)
    CHECK(page->createQuickSequence(OperationsPage::QuickPlan::DrillOnly, 1) == 0);
    CHECK(m->operation(iso).spec.type == cam::OperationType::Isolation);

    // Simulación: línea de tiempo con un tramo por archivo y cambios marcados
    page->simulate();
    auto *sim = w.simulationPage();
    REQUIRE(sim->fileCount() >= 2);
    auto *tl = sim->findChild<JobTimeline *>("lineaTiempo");
    REQUIRE(tl);
    CHECK(tl->totalSeconds() > 0);
    emit tl->seekRequested(1, 0.0);
    CHECK(sim->currentFile() == 1);
    CHECK(tl->fraction() > 0.0);
    sim->grab();

    // Dispositivo: control circular y pasos de la calibración
    auto *cnc = w.cncPage();
    auto *link = cnc->machineLink();
    const double x0 = link->workPosition().x();
    cnc->findChild<QPushButton *>("moverXmas")->click();
    CHECK(link->workPosition().x() == doctest::Approx(x0 + 1.0));
    auto *steps = cnc->findChild<StepIndicator *>("pasosCalibracion");
    REQUIRE(steps);
    auto *cal = w.calibrationPage();
    cal->selectProbe(0);
    CHECK(steps->state(0) == StepIndicator::State::Done);       // hay sonda
    CHECK(steps->state(1) == StepIndicator::State::Current);
    CHECK(steps->state(2) == StepIndicator::State::Pending);
    cal->goTo(15, 10);
    for (int k = 0; k < 200 && link->tipGap() > 1.0; ++k)
        cal->jog(0, 0, -0.5);
    REQUIRE(cal->zeroZWithContinuity());
    CHECK(steps->state(1) == StepIndicator::State::Done);
    CHECK(steps->state(2) == StepIndicator::State::Current);
    w.showTab(MainWindow::TabCnc);
    w.grab();

    // --- 0.7.1 Dispositivo: cero de trabajo por eje, máquinas y «Conectar» -----------
    cal->jog(3, 4, 0);
    REQUIRE(cnc->findChild<QPushButton *>("ceroX"));
    cnc->findChild<QPushButton *>("ceroX")->click();
    CHECK(link->workPosition().x() == doctest::Approx(0.0));
    CHECK(link->workPosition().y() != doctest::Approx(0.0));
    cal->jog(2, 0, 0);
    cnc->findChild<QPushButton *>("ceroXY")->click();
    CHECK(link->workPosition().x() == doctest::Approx(0.0));
    CHECK(link->workPosition().y() == doctest::Approx(0.0));
    CHECK(cnc->consoleText().contains("G10 L20 P1 X0 Y0"));
    cal->jog(0, 0, 1);
    cnc->findChild<QPushButton *>("ceroZ")->click();
    CHECK(link->workPosition().z() == doctest::Approx(0.0));
    CHECK(cnc->findChild<QLabel *>("maquinaReal")->text().contains(QString::fromUtf8("Sin conexión")));
    CHECK(cnc->findChild<QLabel *>("maquinaSimulada")->text().contains("Activa"));
    REQUIRE(cnc->findChild<QPushButton *>("conectarMaquina"));
    cnc->findChild<QPushButton *>("conectarMaquina")->click();   // aviso: llega en la Etapa G
    CHECK(cnc->findChild<QLabel *>("resumenCorrecciones")->text().contains("Mapa de alturas"));

    // --- 0.7.1 Simular: datos de la línea en la ventana del G-code y colores --------
    w.showTab(MainWindow::TabSimulation);
    sim->seek(sim->totalTime() * 0.5);
    auto *lineNo = sim->findChild<QLabel *>("dato_0");
    REQUIRE(lineNo);
    CHECK(lineNo->text().toInt() > 0);
    CHECK_FALSE(sim->findChild<QLabel *>("dato_6")->text().isEmpty());
    REQUIRE(tl->segments().size() >= 2);
    CHECK(tl->segments().front().color.isValid());
    CHECK(tl->segments().front().color != tl->segments().back().color);   // aislamiento ≠ contorno
    auto *codeBtn = sim->findChild<QToolButton *>("mostrarGcode");
    REQUIRE(codeBtn);
    auto *codePanel = sim->findChild<FloatingPanel *>();
    REQUIRE(codePanel);
    CHECK_FALSE(codePanel->isHidden());
    codeBtn->click();
    CHECK(codePanel->isHidden());
    codeBtn->click();
    CHECK_FALSE(codePanel->isHidden());
    codePanel->setDetached(true);
    CHECK(codePanel->isDetached());
    codePanel->setDetached(false);
    CHECK_FALSE(codePanel->isDetached());

    // --- 0.7.1 Operaciones: menú «Añadir», panel derecho con búsqueda y herramientas --
    w.setExpertMode(true);
    w.showTab(MainWindow::TabOperations);
    page->selectOperation(iso);
    auto *editor = page->findChild<OperationEditor *>();
    REQUIRE(editor);
    // Como en A1: lista corta de parámetros principales y el resto en «Más» (plegado)
    CHECK(editor->visibleSections() == QStringList({"Principal", "Más", "Resultado"}));
    editor->setFilter("altura");
    CHECK(editor->visibleSections() == QStringList({"Más", "Resultado"}));
    editor->setFilter(QString());
    CHECK(editor->visibleSections().contains("Principal"));
    auto *toolCombo = page->findChild<QComboBox *>("herramientaOperacion");
    REQUIRE(toolCombo);
    int groups = 0;
    for (int i = 0; i < toolCombo->count(); ++i)
        groups += toolCombo->itemData(i).toString() == "__grupo__";
    CHECK(groups >= 1);
    CHECK(toolCombo->currentData().toString() != "__grupo__");
    CHECK(toolCombo->currentData().toString() == QString::fromStdString(m->operation(iso).spec.tool.id));
    const int before = m->operationCount();
    auto *addContour = page->findChild<QWidgetAction *>(
        QStringLiteral("anadirOp_%1").arg(static_cast<int>(cam::OperationType::Contour)));
    REQUIRE(addContour);
    addContour->trigger();
    CHECK(m->operationCount() >= before + 1);
    CHECK(page->findChild<QLabel *>("cabeceraOperacion")->text().contains("Paso"));

    // --- 0.7.1 Preparar: panel lateral contraído en riel y secciones flotantes ------
    w.showTab(MainWindow::TabPrepare);
    auto *boardPanel = w.findChild<BoardSetupPanel *>();
    REQUIRE(boardPanel);
    auto inFloating = [](QWidget *wd) {
        for (QWidget *p = wd->parentWidget(); p; p = p->parentWidget())
            if (qobject_cast<FloatingPanel *>(p))
                return true;
        return false;
    };
    w.setSidebarCollapsed(true);
    CHECK(w.isSidebarCollapsed());
    w.toggleFloatingSection("placa");
    CHECK(w.floatingSection() == "placa");
    CHECK(inFloating(boardPanel));
    CHECK(boardPanel->title().isEmpty());          // el título va en la cabecera de la ventana
    w.toggleFloatingSection("capas");               // cambia de sección: la anterior vuelve a su sitio
    CHECK(w.floatingSection() == "capas");
    CHECK_FALSE(inFloating(boardPanel));
    CHECK_FALSE(boardPanel->title().isEmpty());
    w.setSidebarCollapsed(false);                   // al desplegar, todo vuelve al panel
    CHECK_FALSE(w.isSidebarCollapsed());
    CHECK(w.floatingSection().isEmpty());

    w.setExpertMode(true);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}


TEST_CASE("Etapa G: conexión con GRBL (emulador) en Dispositivo: mover, ceros, sonda, $$ y envío completo")
{
    QTemporaryDir tmp;
    auto write = [](const QString &f, const char *c) {
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    const QString bot = tmp.path() + "/g-B_Cu.gbr", edge = tmp.path() + "/g-Edge_Cuts.gbr", drl = tmp.path() + "/g.drl";
    write(bot, "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,2*%\n%ADD11C,0.4*%\nD10*\n"
               "X8000000Y10000000D03*\nX22000000Y10000000D03*\nD11*\nX8000000Y10000000D02*\nX22000000Y10000000D01*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\n"
                "X30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");
    write(drl, "M48\nMETRIC\nT1C0.8\n%\nT1\nX8.0Y10.0\nX22.0Y10.0\nM30\n");
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.show();
    {
        QEventLoop loop;
        QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        w.importPaths({bot, edge, drl});
        loop.exec();
    }
    auto *m = w.model();
    REQUIRE(m->count() == 3);
    auto b = m->board();
    geo::BBox d;
    d.extend(geo::Point(m->designBounds().left(), m->designBounds().top()));
    d.extend(geo::Point(m->designBounds().right(), m->designBounds().bottom()));
    b.margin = 6;
    b.fitStockTo(d);
    m->setBoard(b);
    auto *page = w.operationsPage();
    {
        QEventLoop loop;
        QObject::connect(page, &OperationsPage::generationFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(20000, &loop, &QEventLoop::quit);
        REQUIRE(page->createQuickSequence(OperationsPage::QuickPlan::SingleSide, 1) == 3);
        loop.exec();
    }

    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    CHECK(cnc->activeLink() == cnc->machineLink());   // al empezar: la máquina simulada
    // El emulador aparece siempre como puerto
    auto *ports = cnc->findChild<QComboBox *>("puertoCnc");
    REQUIRE(ports);
    CHECK(ports->findData(QString::fromLatin1(CncPage::kEmulatorPort)) >= 0);
    // Puerto vacío: no hay nada que conectar
    CHECK_FALSE(cnc->connectMachine(QString()));

    cnc->setEmulatorTimeScale(300);
    REQUIRE(cnc->connectMachine(QString::fromLatin1(CncPage::kEmulatorPort)));
    auto *grbl = cnc->grblLink();
    REQUIRE(grbl);
    auto *emu = qobject_cast<EmulatorTransport *>(grbl->transport());
    REQUIRE(emu);
    CHECK(cnc->activeLink() == grbl);
    CHECK(w.calibrationPage()->link() == grbl);
    CHECK(w.calibrationPage()->simulatedMachine() == nullptr);
    CHECK(cnc->consoleText().contains("Conectado"));
    CHECK(cnc->findChild<QLabel *>("maquinaReal")->text().contains("En reposo"));
    CHECK(cnc->findChild<QLabel *>("maquinaSimulada")->text().contains("clic para usarla"));
    CHECK(cnc->findChild<QPushButton *>("conectarMaquina")->text() == "Desconectar");
    CHECK_FALSE(cnc->findChild<QWidget *>("tiempoReal")->isHidden());
    CHECK(cnc->findChild<QLabel *>("estadoCnc")->text().contains("emulador"));

    // Mover con la rejilla (orden $J= y espera a que termine)
    const QVector3D p0 = grbl->workPosition();
    cnc->findChild<QPushButton *>("moverXmas")->click();
    CHECK(grbl->workPosition().x() == doctest::Approx(p0.x() + 1.0f));
    cnc->findChild<QPushButton *>("moverYmenos")->click();
    CHECK(grbl->workPosition().y() == doctest::Approx(p0.y() - 1.0f));
    // Ceros de trabajo
    w.calibrationPage()->jog(20, 20, 0);
    cnc->findChild<QPushButton *>("ceroXY")->click();
    REQUIRE(QTest_wait([&] { return std::abs(grbl->workPosition().x()) < 1e-3 && std::abs(grbl->workPosition().y()) < 1e-3; }));
    // Cero Z con la sonda de continuidad (con la máquina real se pregunta si la sonda está puesta)
    while (emu->emulator().cnc().tipGap() > 4.0)
        w.calibrationPage()->jog(0, 0, -1);
    popup::lastMessages().clear();
    REQUIRE(w.calibrationPage()->zeroZWithContinuity());
    CHECK(grbl->workPosition().z() == doctest::Approx(std::max(2.0, w.machine().safeZ)).epsilon(0.01));
    CHECK(emu->emulator().cnc().wcoZ() == doctest::Approx(-50.0).epsilon(0.001));

    // Husillo a mano: con confirmación (respuesta automática «sí»), M3 y M5
    {
        auto *spBtn = cnc->findChild<QPushButton *>("encenderHusillo");
        REQUIRE(spBtn);
        CHECK(spBtn->isEnabled());
        CHECK(cnc->findChild<QSpinBox *>("rpmHusillo")->maximum() == static_cast<int>(w.machine().spindleMaxRpm));
        spBtn->click();
        REQUIRE(QTest_wait([&] { return grbl->spindleRunning(); }));
        CHECK(popup::lastMessages().join("\n").contains("Seguro"));
        spBtn->click();
        REQUIRE(QTest_wait([&] { return !grbl->spindleRunning(); }));
        // Avance manual (solo los movimientos manuales)
        auto *feed = cnc->findChild<QSpinBox *>("avanceManual");
        REQUIRE(feed);
        CHECK(feed->value() == 1000);
        feed->setValue(800);
        CHECK(w.calibrationPage()->manualFeed() == doctest::Approx(800));
    }

    // Ajustes $$: escribir con confirmación y copiar al perfil
    {
        GrblSettingsDialog dlg(grbl, w.machine());
        CHECK(dlg.findChild<QTableWidget *>("tablaAjustesGrbl")->rowCount() >= 30);
        dlg.setPendingValue(112, 444);
        CHECK(dlg.pendingChanges() == QList<int>({112}));
        CHECK(dlg.writeChanges() == 1);
        CHECK(emu->emulator().settings()[112] == doctest::Approx(444));
        CHECK(dlg.pendingChanges().isEmpty());
        CHECK(dlg.profileFromMachine().maxFeedZ == doctest::Approx(444));
        dlg.setPendingValue(112, w.machine().maxFeedZ);   // se deja como estaba
        CHECK(dlg.writeChanges() == 1);
    }

    // Envío completo: diálogo de envío, archivos por conteo de caracteres y cambios de herramienta
    int changes = 0;
    cnc->setToolChangeHandler([&](ToolChangeDialog &dlg) {
        ++changes;
        dlg.raiseToToolChange();
        dlg.setJogStep(1.0);
        while (emu->emulator().cnc().tipGap() > 4.0)
            dlg.jog(0, 0, -dlg.jogStep());
        CHECK(dlg.probeZ());
        return dlg.tryContinue();
    });
    cnc->setSendDialogHandler([&](SendJobDialog &dlg) {
        CHECK(dlg.job().machine.contains("GRBL"));
        dlg.checkAll();
        dlg.acceptRisk(true);
        return dlg.canSend();
    });
    REQUIRE(cnc->openSendDialog());
    auto *sender = cnc->sender();
    const int files = sender->fileCount();
    REQUIRE(files >= 2);
    REQUIRE(QTest_wait([&] { return sender->state() == JobSender::State::Finished; }, 60000));
    CHECK(changes == files - 1);
    CHECK_FALSE(emu->emulator().rxOverflowed());
    CHECK(emu->emulator().linesExecuted() > 50);
    CHECK_FALSE(grbl->inAlarm());
    CHECK(cnc->consoleText().contains("Trabajo terminado"));

    // Detener a mitad: retención y reinicio sin alarma
    REQUIRE(cnc->openSendDialog());
    REQUIRE(QTest_wait([&] { return sender->sentRows() > 10; }));
    cnc->stopJob();
    CHECK(sender->state() == JobSender::State::Stopped);
    REQUIRE(QTest_wait([&] { return grbl->isIdle(); }));
    CHECK_FALSE(grbl->inAlarm());

    // Modo láser en GRBL (emulador): $32 se escribe y se lee de los ajustes
    // (tras detener a mitad, el husillo puede seguir encendido hasta el M5: con él encendido no se cambia)
    QString r5;
    grbl->sendSync("M5", &r5);
    REQUIRE(QTest_wait([&] { return !grbl->spindleRunning() && grbl->isIdle(); }));
    REQUIRE(cnc->setLaserMode(true, false));
    CHECK(grbl->settings().at(32) == doctest::Approx(1));
    CHECK(cnc->laserMode());
    REQUIRE(cnc->setLaserMode(false, false));
    CHECK(grbl->settings().at(32) == doctest::Approx(0));

    // Volver a la máquina simulada (desconecta)
    cnc->useSimulatedMachine();
    CHECK(cnc->activeLink() == cnc->machineLink());
    CHECK_FALSE(grbl->isConnected());
    CHECK(w.calibrationPage()->simulatedMachine() == cnc->machineLink());
    CHECK(cnc->findChild<QWidget *>("tiempoReal")->isHidden());
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}


TEST_CASE("Teclas de movimiento: mantener pulsada mueve, soltar para; configuración")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.show();
    w.activateWindow();
    w.showTab(MainWindow::TabCnc);
    auto *cnc = w.cncPage();
    auto *link = cnc->machineLink();
    // Configuración: teclas repetidas no se aceptan
    {
        JogKeysDialog dlg(cnc->jogKeys(), 1000, 500);
        CHECK(dlg.validationError().isEmpty());
        dlg.setKey(JogKeys::XMinus, Qt::Key_Right);
        CHECK(dlg.validationError().contains("repetida"));
        dlg.setKey(JogKeys::XMinus, Qt::Key_A);
        CHECK(dlg.validationError().isEmpty());
        CHECK(dlg.keys().keys[JogKeys::XMinus] == Qt::Key_A);
        CHECK(JogKeysDialog::keyName(Qt::Key_PageUp) == "Re Pág");
    }
    JogKeys k;   // por defecto: flechas y Re Pág / Av Pág
    k.feedXY = 600;
    cnc->setJogKeys(k);

    auto press = [&](int key, QEvent::Type type, bool repeat = false) {
        QKeyEvent e(type, key, Qt::NoModifier, QString(), repeat);
        QWidget *target = QApplication::focusWidget() ? QApplication::focusWidget() : cnc;
        QApplication::sendEvent(target, &e);
    };
    // Desactivado: las flechas no mueven
    cnc->setKeyboardJog(false);
    QVector3D p0 = link->workPosition();
    press(Qt::Key_Right, QEvent::KeyPress);
    QTest_wait([] { return false; }, 200);
    press(Qt::Key_Right, QEvent::KeyRelease);
    CHECK(link->workPosition().x() == doctest::Approx(p0.x()));

    cnc->setKeyboardJog(true);
    CHECK(cnc->findChild<QPushButton *>("moverConTeclado")->isChecked());
    cnc->setFocus();
    p0 = link->workPosition();
    press(Qt::Key_Right, QEvent::KeyPress);
    CHECK(cnc->jogController()->active());
    QTest_wait([] { return false; }, 300);
    press(Qt::Key_Right, QEvent::KeyPress, true);   // repetición del teclado: no cuenta
    QTest_wait([] { return false; }, 200);
    press(Qt::Key_Right, QEvent::KeyRelease);
    CHECK_FALSE(cnc->jogController()->active());
    const float x1 = link->workPosition().x();
    CHECK(x1 > p0.x() + 2.0f);                       // ~0,5 s a 10 mm/s
    QTest_wait([] { return false; }, 200);
    CHECK(link->workPosition().x() == doctest::Approx(x1));   // soltar = parar

    // Dos teclas: diagonal; al soltar una sigue con la otra
    press(Qt::Key_Up, QEvent::KeyPress);
    press(Qt::Key_PageUp, QEvent::KeyPress);
    QTest_wait([] { return false; }, 200);
    CHECK(cnc->jogController()->direction() == QVector3D(0, 1, 1));
    press(Qt::Key_PageUp, QEvent::KeyRelease);
    CHECK(cnc->jogController()->direction() == QVector3D(0, 1, 0));
    press(Qt::Key_Up, QEvent::KeyRelease);
    CHECK_FALSE(cnc->jogController()->active());

    // Escribiendo en la consola, las flechas son del campo de texto
    auto *console = cnc->findChild<QLineEdit *>("ordenConsola");
    console->setFocus();
    p0 = link->workPosition();
    press(Qt::Key_Left, QEvent::KeyPress);
    CHECK_FALSE(cnc->jogController()->active());
    press(Qt::Key_Left, QEvent::KeyRelease);
    CHECK(link->workPosition().x() == doctest::Approx(p0.x()));

    // Cambiar de pestaña con una tecla pulsada: se detiene
    cnc->setFocus();
    press(Qt::Key_Left, QEvent::KeyPress);
    CHECK(cnc->jogController()->active());
    w.showTab(MainWindow::TabPrepare);
    CHECK_FALSE(cnc->jogController()->active());
    press(Qt::Key_Left, QEvent::KeyRelease);
    cnc->setKeyboardJog(false);
    popup::setAutomaticAnswers(false);
}


TEST_CASE("Etapa H: doble cara con volteo guiado, fiduciales desde abajo y cara inferior realineada")
{
    QTemporaryDir tmp;
    auto write = [](const QString &f, const char *c) {
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    const QString top = tmp.path() + "/h-F_Cu.gbr", bot = tmp.path() + "/h-B_Cu.gbr", edge = tmp.path() + "/h-Edge_Cuts.gbr",
                  drl = tmp.path() + "/h.drl";
    write(top, "%TF.FileFunction,Copper,L1,Top*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,2*%\n%ADD11C,0.4*%\nD10*\n"
               "X8000000Y10000000D03*\nX22000000Y10000000D03*\nD11*\nX8000000Y10000000D02*\nX15000000Y16000000D01*\n"
               "X22000000Y10000000D01*\nM02*\n");
    write(bot, "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,2*%\n%ADD11C,0.4*%\nD10*\n"
               "X8000000Y10000000D03*\nX22000000Y10000000D03*\nD11*\nX8000000Y10000000D02*\nX22000000Y10000000D01*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\n"
                "X30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");
    write(drl, "M48\nMETRIC\nT1C0.8\n%\nT1\nX8.0Y10.0\nX22.0Y10.0\nM30\n");
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.show();
    {
        QEventLoop loop;
        QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        w.importPaths({top, bot, edge, drl});
        loop.exec();
    }
    auto *m = w.model();
    REQUIRE(m->count() == 4);
    auto b = m->board();
    geo::BBox d;
    d.extend(geo::Point(m->designBounds().left(), m->designBounds().top()));
    d.extend(geo::Point(m->designBounds().right(), m->designBounds().bottom()));
    b.margin = 8;
    b.fitStockTo(d);
    m->setBoard(b);
    auto *page = w.operationsPage();
    {
        QEventLoop loop;
        QObject::connect(page, &OperationsPage::generationFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(30000, &loop, &QEventLoop::quit);
        REQUIRE(page->createQuickSequence(OperationsPage::QuickPlan::DoubleSide, 1) > 3);
        loop.exec();
    }
    REQUIRE(m->board().sides == board::Sides::Double);
    REQUIRE(m->calibration().fiducials.positions.size() == 4);
    CHECK_FALSE(calib::fiducialPatternSymmetric(m->calibration().fiducials, m->board()));

    auto *cnc = w.cncPage();
    auto *cal = w.calibrationPage();
    auto *sim = cnc->machineLink();
    w.showTab(MainWindow::TabCnc);
    cal->setSide(board::MachiningSide::Top);
    cal->selectProbe(0);
    cnc->setSimulationSpeed(1000);

    // Avisos del envío: volteo guiado
    bool sawFlipNotice = false;
    cnc->setSendDialogHandler([&](SendJobDialog &dlg) {
        for (const auto &t : dlg.noticeTexts())
            sawFlipNotice = sawFlipNotice || t.contains("volteo guiado") || t.contains("soportes fijos");
        dlg.checkAll();
        dlg.acceptRisk(true);
        return dlg.canSend();
    });
    int changes = 0;
    int flips = 0;
    cnc->setToolChangeHandler([&](ToolChangeDialog &dlg) {
        ++changes;
        dlg.raiseToToolChange();
        cal->goTo(6, 6);                                   // sobre el cobre
        dlg.setJogStep(1.0);
        while (sim->tipGap() > 4.0)
            dlg.jog(0, 0, -dlg.jogStep());
        INFO("cambio ", changes, " volteos ", flips);
        CHECK(dlg.probeZ());
        return dlg.tryContinue();
    });
    calib::FlipCheck flipResult;
    cnc->setFlipHandler([&](FlipDialog &dlg) {
        ++flips;
        CHECK(cal->side() == board::MachiningSide::Bottom);
        // Las medidas viejas de la cara inferior se borraron
        for (const auto &f : m->calibration().side(board::MachiningSide::Bottom).fiducials)
            CHECK_FALSE(f.measured);
        CHECK_FALSE(dlg.check().ok());
        CHECK_FALSE(dlg.findChild<QLabel *>("resultadoVolteo")->text().isEmpty());
        // Por defecto, soportes fijos (alineación compartida); aquí se miden de nuevo los fiduciales
        CHECK(dlg.mode() == FlipDialog::Mode::FixedSupports);
        dlg.setMode(FlipDialog::Mode::Remeasure);
        // Sin comprobar la esquina marcada no se continúa
        CHECK_FALSE(dlg.tryContinue());
        dlg.setOrientationConfirmed(true);
        // Centrar cada fiducial donde está de verdad (placa simulada desplazada y girada)
        dlg.raiseToChangeHeight();
        const auto &cnc0 = sim->cnc();
        const auto &holes = cnc0.world().holes;
        REQUIRE(holes.size() == 4);
        for (int i = 0; i < 4; ++i) {
            double mx, my;
            cnc0.boardToMachine(holes[static_cast<size_t>(i)].u, holes[static_cast<size_t>(i)].v, mx, my);
            cal->goTo(mx - cnc0.wcoX(), my - cnc0.wcoY());
            dlg.selectFiducial(i);
            REQUIRE(dlg.assignSelected());
        }
        flipResult = dlg.check();
        return dlg.tryContinue();
    });
    REQUIRE(cnc->openSendDialog());
    CHECK(sawFlipNotice);
    auto *sender = cnc->sender();
    const bool finished = QTest_wait([&] { return sender->state() == JobSender::State::Finished; }, 120000);
    INFO("estado ", static_cast<int>(sender->state()), " archivo ", sender->currentFile(), " volteos ", flips, " cambios ",
         changes, "\n", cnc->consoleText().right(1500).toStdString(), "\n", popup::lastMessages().join(" | ").toStdString());
    REQUIRE(finished);
    CHECK(flips == 1);
    CHECK(changes == sender->fileCount() - 1);
    REQUIRE(flipResult.ok());
    CHECK(flipResult.measured == 4);
    CHECK_FALSE(flipResult.wrongAxisSuspected);
    CHECK(std::abs(flipResult.fit.t.angleDeg()) == doctest::Approx(0.5).epsilon(0.2));   // la placa simulada está girada
    CHECK(flipResult.fit.maxResidual < 0.05);
    CHECK(m->calibration().settings.align == calib::AlignMethod::Fiducials);
    CHECK(cnc->consoleText().contains("regenerados con las correcciones actuales"));
    // Los archivos de la cara inferior se enviaron con la alineación medida tras el volteo
    bool bottomCorrected = true;
    for (int i = 0; i < sender->fileCount(); ++i) {
        const auto &f = sender->file(i);
        if (f.side == board::MachiningSide::Bottom)
            bottomCorrected = bottomCorrected && f.text.find("ADZA CORRECCIONES APLICADAS") != std::string::npos;
    }
    CHECK(bottomCorrected);

    // --- Soportes fijos: la alineación medida arriba (fiduciales) vale abajo; comprobación con 2 fiduciales
    cal->setSide(board::MachiningSide::Top);
    {
        const auto &cn = sim->cnc();
        const auto &holes = cn.world().holes;
        REQUIRE(holes.size() == 4);
        cal->jog(0, 0, 5);
        for (int i = 0; i < 4; ++i) {
            double mx, my;
            cn.boardToMachine(holes[static_cast<size_t>(i)].u, holes[static_cast<size_t>(i)].v, mx, my);
            cal->goTo(mx - cn.wcoX(), my - cn.wcoY());
            REQUIRE(cal->assignFiducial(i));
        }
    }
    REQUIRE(m->calibration().side(board::MachiningSide::Top).fiducialFit.ok);
    {
        auto st = m->calibration().settings;
        st.align = calib::AlignMethod::Fiducials;
        st.shareAlignment = true;
        m->setCorrectionSettings(st);
    }
    double verifyShown = -1;
    cnc->setFlipHandler([&](FlipDialog &dlg) {
        CHECK(dlg.mode() == FlipDialog::Mode::FixedSupports);
        dlg.setOrientationConfirmed(true);
        // Comprobación opcional: dos fiduciales desde abajo, donde están de verdad
        const auto &cn = sim->cnc();
        const auto &holes = cn.world().holes;
        dlg.raiseToChangeHeight();
        for (int i = 0; i < 2; ++i) {
            double mx, my;
            cn.boardToMachine(holes[static_cast<size_t>(i)].u, holes[static_cast<size_t>(i)].v, mx, my);
            cal->goTo(mx - cn.wcoX(), my - cn.wcoY());
            dlg.selectFiducial(i);
            REQUIRE(dlg.assignSelected());
        }
        const QString txt = dlg.findChild<QLabel *>("resultadoVolteo")->text();
        CHECK(txt.contains("volvió a su sitio"));
        verifyShown = 1;
        return dlg.tryContinue();
    });
    REQUIRE(cnc->openSendDialog());
    REQUIRE(QTest_wait([&] { return sender->state() == JobSender::State::Finished; }, 120000));
    CHECK(verifyShown == 1);
    CHECK(cnc->consoleText().contains("soportes fijos"));
    // Abajo no queda medida propia: se usa la de arriba, y la cara inferior va corregida
    CHECK_FALSE(m->calibration().side(board::MachiningSide::Bottom).fiducialFit.ok);
    bool sharedBottom = false;
    CHECK(calib::alignmentFor(m->calibration(), board::MachiningSide::Bottom, &sharedBottom) != nullptr);
    CHECK(sharedBottom);
    for (int i = 0; i < sender->fileCount(); ++i)
        if (sender->file(i).side == board::MachiningSide::Bottom)
            CHECK(sender->file(i).text.find("ADZA CORRECCIONES APLICADAS") != std::string::npos);

    // Volteo rechazado: el trabajo se detiene ahí
    cal->setSide(board::MachiningSide::Top);
    cnc->setFlipHandler([&](FlipDialog &) { return false; });
    m->setCorrectionSettings([&] {
        auto s = m->calibration().settings;
        s.align = calib::AlignMethod::None;
        return s;
    }());
    REQUIRE(cnc->openSendDialog());
    REQUIRE(QTest_wait([&] { return cnc->consoleText().contains("Trabajo detenido antes del archivo"); }, 120000));
    CHECK(sender->state() == JobSender::State::FileDone);
    CHECK(cnc->pendingFile() == -1);

    // Volteo cerrado a medias (Esc): al reanudar no se empieza de cero, lo medido sigue ahí
    int flipOpens = 0;
    cnc->setFlipHandler([&](FlipDialog &dlg) {
        ++flipOpens;
        const auto &cn = sim->cnc();
        const auto &holes = cn.world().holes;
        if (flipOpens == 1) {
            CHECK(dlg.findChild<QPushButton *>("zonaMapaVolteo"));
            CHECK(dlg.keyboardCheck());
            dlg.raiseToChangeHeight();
            double mx, my;
            cn.boardToMachine(holes[0].u, holes[0].v, mx, my);
            cal->goTo(mx - cn.wcoX(), my - cn.wcoY());
            dlg.selectFiducial(0);
            REQUIRE(dlg.assignSelected());
            dlg.closeLater();
            return false;
        }
        REQUIRE_FALSE(m->calibration().side(board::MachiningSide::Bottom).fiducials.empty());
        CHECK(m->calibration().side(board::MachiningSide::Bottom).fiducials[0].measured);
        dlg.setOrientationConfirmed(true);
        return dlg.tryContinue();
    });
    REQUIRE(cnc->openSendDialog());
    REQUIRE(QTest_wait([&] { return cnc->pendingFile() > 0; }, 120000));
    CHECK(flipOpens == 1);
    CHECK(cnc->consoleText().contains("ventana cerrada sin perder lo hecho"));
    REQUIRE(cnc->resumePending());
    REQUIRE(QTest_wait([&] { return sender->state() == JobSender::State::Finished; }, 120000));
    CHECK(flipOpens == 2);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

// ---------------------------------------------------------------------------
// Monitoreo del flujo de trabajo
namespace {
QList<QJsonObject> usageEvents(const QString &path, const QString &type = QString())
{
    QList<QJsonObject> out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    while (!f.atEnd()) {
        const QJsonObject o = QJsonDocument::fromJson(f.readLine().trimmed()).object();
        if (type.isEmpty() || o.value("tipo").toString() == type)
            out << o;
    }
    return out;
}
} // namespace

TEST_CASE("Monitoreo: clics, listas, valores, menús, ventanas y página")
{
    QTemporaryDir tmp;
    auto &log = UsageLog::instance();
    REQUIRE(log.start(tmp.path()));
    const QString file = log.currentFile();
    {
        UsageMonitor monitor;
        QWidget w;
        w.setWindowTitle(QStringLiteral("Prueba"));
        auto *form = new QFormLayout(&w);
        auto *button = new QPushButton(QStringLiteral("&Generar…"));
        button->setObjectName(QStringLiteral("botonGenerar"));
        auto *check = new QCheckBox(QStringLiteral("Seguir"));
        auto *combo = new QComboBox;
        combo->addItems({QStringLiteral("Superior"), QStringLiteral("3D")});
        auto *spin = new QDoubleSpinBox;
        form->addRow(button);
        form->addRow(check);
        form->addRow(QStringLiteral("Vista:"), combo);
        form->addRow(QStringLiteral("Profundidad:"), spin);
        w.show();
        QApplication::processEvents();

        button->click();
        check->click();
        combo->setCurrentIndex(1);
        emit combo->activated(1);
        spin->setFocus();
        QFocusEvent focusIn(QEvent::FocusIn);
        QApplication::sendEvent(spin, &focusIn); // en offscreen el foco puede no llegar
        spin->setValue(0.25);
        emit spin->editingFinished();
        emit spin->editingFinished(); // sin cambio: no se repite

        QMenu menu(QStringLiteral("Archivo"));
        QAction *act = menu.addAction(QStringLiteral("Guardar proyecto"));
        menu.popup(QPoint(0, 0));
        QApplication::processEvents();
        act->trigger();
        menu.hide();

        QDialog dlg;
        dlg.setWindowTitle(QStringLiteral("Biblioteca de herramientas"));
        dlg.show();
        QApplication::processEvents();
        dlg.accept();
        QApplication::processEvents();
    }
    log.stop();

    const auto clicks = usageEvents(file, "clic");
    REQUIRE(clicks.size() == 2);
    CHECK(clicks[0].value("texto").toString() == "Generar");
    CHECK(clicks[0].value("obj").toString() == "botonGenerar");
    CHECK(clicks[1].value("activo").toBool());
    const auto choices = usageEvents(file, "eleccion");
    REQUIRE(choices.size() == 1);
    CHECK(choices[0].value("texto").toString() == "3D");
    CHECK(choices[0].value("control").toString() == "Vista");
    const auto edits = usageEvents(file, "edicion");
    REQUIRE(edits.size() == 1);
    CHECK(edits[0].value("control").toString() == "Profundidad");
    const auto menus = usageEvents(file, "menu");
    REQUIRE(menus.size() == 1);
    CHECK(menus[0].value("texto").toString() == "Guardar proyecto");
    CHECK(menus[0].value("menu").toString() == "Archivo");
    const auto opened = usageEvents(file, "ventana_abre");
    const auto closed = usageEvents(file, "ventana_cierra");
    REQUIRE(opened.size() == 2); // la ventana de prueba y el diálogo
    REQUIRE(closed.size() == 2); // el diálogo y, al destruirse, la ventana de prueba
    CHECK(opened[1].value("titulo").toString() == "Biblioteca de herramientas");
    CHECK(closed[0].value("titulo").toString() == "Biblioteca de herramientas");
    CHECK(closed[0].value("resultado").toString() == "aceptada");
}

TEST_CASE("Monitoreo: la ventana principal anota las páginas y ofrece exportar el reporte")
{
    QTemporaryDir tmp;
    auto &log = UsageLog::instance();
    REQUIRE(log.start(tmp.path()));
    const QString file = log.currentFile();
    {
        MainWindow w;
        w.show();
        QApplication::processEvents();
        w.showTab(MainWindow::TabSimulation);
        w.showTab(MainWindow::TabCnc);
        CHECK(w.findChild<QAction *>(QStringLiteral("ayuda.exportarReporteUso")) != nullptr);
        CHECK(w.findChild<QAction *>(QStringLiteral("registrarUso")) != nullptr);
        w.model()->setModified(false);
    }
    log.stop();
    const auto pages = usageEvents(file, "pagina");
    REQUIRE(pages.size() >= 2);
    CHECK(pages[pages.size() - 2].value("a").toString() == "Simular");
    CHECK(pages.last().value("de").toString() == "Simular");
    CHECK(pages.last().value("a").toString() == "Dispositivo");
    CHECK(pages.last().value("pag").toString() == "Dispositivo");
    log.setPage(QString());
}

// ---------------------------------------------------------------------------
// Rediseño v0.13, fase 1: registro de comandos, color de acento y componentes del kit
TEST_CASE("Registro de comandos: acciones, atajos guardados, conflictos y ayuda")
{
    QWidget host;
    CommandRegistry reg(&host);
    int runs = 0;
    QAction *a = reg.add({QStringLiteral("prueba.uno"), QStringLiteral("Uno"), QStringLiteral("iso"), QKeySequence(Qt::CTRL | Qt::Key_9),
                          QStringLiteral("operaciones"), QStringLiteral("CREAR"), QStringLiteral("Primera línea")},
                         [&runs] { ++runs; });
    REQUIRE(a);
    CHECK(a->objectName() == "prueba.uno");
    CHECK(host.actions().contains(a));
    CHECK(a->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_9));
    CHECK(a->toolTip().startsWith("Uno ("));
    CHECK(a->toolTip().contains("Primera línea"));
    a->trigger();
    CHECK(runs == 1);
    CHECK(reg.add({QStringLiteral("prueba.uno"), QStringLiteral("Otro")}) == a);   // id repetido: la misma
    reg.add({QStringLiteral("prueba.dos"), QStringLiteral("Dos"), QString(), QKeySequence(Qt::CTRL | Qt::Key_8),
             QStringLiteral("operaciones"), QStringLiteral("GENERAR")});
    CHECK(reg.ids() == QStringList{"prueba.uno", "prueba.dos"});
    CHECK(reg.ids("operaciones", "CREAR") == QStringList{"prueba.uno"});
    CHECK(reg.conflicts().isEmpty());

    // Cambiar un atajo: se guarda y gana al de omisión; volver al de omisión lo borra
    reg.setShortcut("prueba.dos", QKeySequence(Qt::CTRL | Qt::Key_9));
    CHECK(reg.action("prueba.dos")->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_9));
    CHECK(reg.conflicts().size() == 1);
    CHECK(reg.conflicts().begin().value() == QStringList{"prueba.uno", "prueba.dos"});
    {
        QWidget host2;
        CommandRegistry reg2(&host2);
        reg2.add({QStringLiteral("prueba.dos"), QStringLiteral("Dos"), QString(), QKeySequence(Qt::CTRL | Qt::Key_8)});
        CHECK(reg2.shortcut("prueba.dos") == QKeySequence(Qt::CTRL | Qt::Key_9));   // recordado
    }
    reg.resetShortcut("prueba.dos");
    CHECK(reg.shortcut("prueba.dos") == QKeySequence(Qt::CTRL | Qt::Key_8));
    CHECK(reg.conflicts().isEmpty());

    // Adoptar una acción existente
    auto *old = new QAction(QStringLiteral("x"), &host);
    reg.adopt(old, {QStringLiteral("prueba.tres"), QStringLiteral("Tres"), QString(), QKeySequence(Qt::Key_F7)});
    CHECK(old->objectName() == "prueba.tres");
    CHECK(old->text() == "Tres");
    CHECK(old->shortcut() == QKeySequence(Qt::Key_F7));
}

TEST_CASE("Registro de comandos de la ventana principal: menús, operaciones y sin atajos repetidos")
{
    MainWindow w;
    auto *c = w.commands();
    REQUIRE(c);
    for (const char *id : {"proyecto.nuevo", "proyecto.abrir", "proyecto.guardar", "archivos.importar", "edicion.deshacer",
                           "edicion.rehacer", "vista.superior", "vista.inferior", "vista.3d", "vista.ajustar", "vista.medir",
                           "pestana.preparar", "pestana.dispositivo", "operacion.aislamiento", "operacion.perforacion",
                           "operacion.contorno", "operacion.laser", "operacion.pausa", "operaciones.generar",
                           "operaciones.exportar", "operaciones.simular", "dispositivo.enviar", "herramientas.biblioteca",
                           "ayuda.exportarReporteUso"})
        CHECK_MESSAGE(c->action(QLatin1String(id)) != nullptr, id);
    CHECK(c->conflicts().isEmpty());
    // Todos los comandos de crear operaciones tienen icono, y los menús usan las mismas acciones
    for (const QString &id : c->ids("operaciones", "CREAR"))
        CHECK_MESSAGE(!c->action(id)->icon().isNull(), id.toStdString());
    bool inMenu = false;
    for (auto *m : w.menuBar()->findChildren<QMenu *>())
        inMenu = inMenu || m->actions().contains(c->action("proyecto.guardar"));
    CHECK(inMenu);
    // El comando crea la operación y lleva a Operaciones
    const int before = w.model()->operations().size();
    c->action("operacion.aislamiento")->trigger();
    CHECK(w.currentTab() == MainWindow::TabOperations);
    CHECK(w.model()->operations().size() == before + 1);
    c->action("pestana.simular")->trigger();
    CHECK(w.currentTab() == MainWindow::TabSimulation);
    w.model()->setModified(false);
}

TEST_CASE("Color de acento: cambia la interfaz entera y se recuerda")
{
    MainWindow w;
    const QColor green(0x3F, 0xB2, 0x7F);
    w.setAccentColor(green);
    CHECK(theme::accentBase() == green);
    CHECK(theme::savedAccent() == green);
    CHECK(qApp->styleSheet().contains("#3FB27F"));
    CHECK_FALSE(qApp->styleSheet().contains("#D98A4A"));
    auto *menu = w.findChild<QMenu *>("menuAcento");
    REQUIRE(menu);
    int checked = 0;
    for (QAction *a : menu->actions())
        if (a->isChecked()) {
            ++checked;
            CHECK(a->text() == "Verde");
        }
    CHECK(checked == 1);
    // Icono de dos tonos: el detalle va en el color de acento
    const QImage img = icons::pixmap(QStringLiteral("iso"), 48).toImage();
    bool hasAccent = false;
    for (int y = 0; y < img.height() && !hasAccent; ++y)
        for (int x = 0; x < img.width() && !hasAccent; ++x) {
            const QColor px = img.pixelColor(x, y);
            hasAccent = px.alpha() > 200 && px.green() > px.red() + 40;
        }
    CHECK(hasAccent);
    w.setAccentColor(theme::defaultAccent());
    CHECK(qApp->styleSheet().contains("#D98A4A"));
    w.model()->setModified(false);
}

TEST_CASE("Kit: formulario de campos, número con referencia y conmutador de iconos")
{
    FieldForm form;
    auto *spin = new ValueSpin(0, 10, 3, QStringLiteral("mm"));
    form.addRow(QStringLiteral("Profundidad"), spin, QStringLiteral("Profundidad de corte"));
    form.addSeparator();
    auto *adv = form.more();
    adv->addRow(QStringLiteral("Avance"), new ValueSpin(1, 5000, 0, QStringLiteral("mm/min")));
    CHECK(form.more() == adv);
    CHECK_FALSE(form.isMoreExpanded());
    CHECK(adv->isHidden());
    form.setMoreExpanded(true);
    CHECK(form.isMoreExpanded());
    CHECK_FALSE(adv->isHidden());
    CHECK(spin->toolTip() == "Profundidad de corte");

    spin->setValue(0.1);
    spin->setReference(0.1);
    CHECK_FALSE(spin->differsFromReference());
    CHECK_FALSE(spin->spin()->property("valorDistinto").toBool());
    spin->setValue(0.15);
    CHECK(spin->differsFromReference());
    CHECK(spin->spin()->property("valorDistinto").toBool());
    auto *restoreBtn = spin->findChild<QToolButton *>("restaurarValor");
    REQUIRE(restoreBtn);
    CHECK_FALSE(restoreBtn->isHidden());
    restoreBtn->click();
    CHECK(spin->value() == doctest::Approx(0.1));
    CHECK(restoreBtn->isHidden());
    spin->setReference(std::nullopt);
    spin->setValue(5);
    CHECK_FALSE(spin->differsFromReference());

    IconToggle t;
    QString last;
    QObject::connect(&t, &IconToggle::currentChanged, [&last](const QString &id) { last = id; });
    t.addOption(QStringLiteral("un_lado"), QStringLiteral("right"), QStringLiteral("Un lado"));
    t.addOption(QStringLiteral("dos_lados"), QStringLiteral("expand"), QStringLiteral("Dos lados"));
    CHECK(t.count() == 2);
    CHECK(t.current() == "un_lado");
    t.findChild<QToolButton *>("opcion_dos_lados")->click();
    CHECK(t.current() == "dos_lados");
    CHECK(last == "dos_lados");
    t.setCurrent("un_lado");
    CHECK(last == "un_lado");
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QApplication::setOrganizationName("Adza-pruebas");
    QStandardPaths::setTestModeEnabled(true); // no tocar los datos reales del usuario
    // La máquina simulada responde al instante (el factor «Simulación: ×N» de Dispositivo
    // haría durar las calibraciones lo que en la máquina): las pruebas, a la velocidad máxima
    SimulatedMachineLink::setForceInstant(true);
    // Las pruebas de antes de la v0.12.2 miden y cortan con la simulada sobre lo real (el ensayo
    // separado se prueba en la suya)
    CalibrationPage::setRehearsalOnSimulator(false);
    doctest::Context ctx(argc, argv);
    return ctx.run();
}

TEST_CASE("Pantallas bajas: Dispositivo no encima los botones y el panel de mensajes no desaparece")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1920, 1000);
    w.show();
    w.showTab(MainWindow::TabCnc);
    QApplication::processEvents();
    // La ventana entera cabe en una pantalla de 1080 px (antes pedía más de 1000 px solo el centro)
    CHECK(w.centralWidget()->minimumSizeHint().height() < 600);
    // Con la ventana baja, los controles se desplazan pero ningún botón queda aplastado
    w.resize(1920, 700);
    QApplication::processEvents();
    auto *cnc = w.cncPage();
    auto *mover = cnc->findChild<QWidget *>(QStringLiteral("moverXmas"))->parentWidget();
    for (auto *b : mover->parentWidget()->findChildren<QPushButton *>()) {
        if (!b->isVisible())
            continue;
        INFO(b->text().toStdString());
        CHECK(b->height() >= b->minimumSizeHint().height());
    }
    for (const char *n : {"ceroX", "ceroY", "ceroXY", "ceroZ", "ceroZSonda"}) {
        auto *b = cnc->findChild<QPushButton *>(QString::fromLatin1(n));
        REQUIRE(b);
        CHECK(b->height() >= b->minimumSizeHint().height());
    }
    CHECK(cnc->findChild<QPushButton *>("ceroZSonda")->text() == "Z-probe");
    // Panel de mensajes: fijo abajo, con altura mínima, y se recupera desde Ver
    auto *dock = w.findChild<QDockWidget *>(QStringLiteral("dockMensajes"));
    REQUIRE(dock);
    CHECK_FALSE(dock->features().testFlag(QDockWidget::DockWidgetMovable));
    CHECK_FALSE(dock->features().testFlag(QDockWidget::DockWidgetFloatable));
    CHECK(dock->widget()->minimumHeight() >= 90);
    auto *act = w.findChild<QAction *>(QStringLiteral("verMensajes"));
    REQUIRE(act);
    dock->close();
    CHECK_FALSE(dock->isVisible());
    act->trigger();
    CHECK(dock->isVisible());
}

TEST_CASE("0.9.4: rueda sin clic, deshacer, fiduciales en Operaciones, sondas y vista de Dispositivo")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1600, 1000);
    w.show();
    QApplication::processEvents();
    auto *m = w.model();

    // --- La rueda no cambia un campo sin hacer clic antes: desplaza el panel ----------
    {
        QScrollArea area;
        auto *content = new QWidget;
        auto *lay = new QVBoxLayout(content);
        auto *other = new QLineEdit;
        lay->addWidget(other);
        auto *spin = new QSpinBox;
        spin->setRange(0, 100);
        spin->setValue(50);
        lay->addWidget(spin);
        lay->addSpacing(2000);
        area.setWidget(content);
        area.resize(300, 200);
        area.show();
        QApplication::processEvents();
        other->setFocus();
        spin->clearFocus();
        CHECK_FALSE(spin->hasFocus());
        CHECK(spin->focusPolicy() == Qt::StrongFocus);
        auto wheel = [&] {
            const QPointF at = spin->rect().center();
            QWheelEvent e(at, spin->mapToGlobal(at), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
            QApplication::sendEvent(spin, &e);
        };
        const int scroll0 = area.verticalScrollBar()->value();
        wheel();
        CHECK(spin->value() == 50);                                  // sin foco: no cambia
        CHECK(area.verticalScrollBar()->value() > scroll0);          // y el panel se desplaza
        spin->setFocus();
        QApplication::processEvents();
        if (spin->hasFocus()) {   // (sin ventana activa en offscreen puede no tener foco)
            wheel();
            CHECK(spin->value() != 50);
        }
    }

    // --- Deshacer / rehacer ----------------------------------------------------------
    auto *hist = w.history();
    REQUIRE(hist);
    hist->clear();
    CHECK_FALSE(hist->canUndo());
    auto b = m->board();
    b.stockDefined = true;
    b.stockOrigin = {0, 0};
    b.stockWidth = 60;
    b.stockHeight = 40;
    b.thickness = 1.6;
    m->setBoard(b);
    hist->commit();
    b.thickness = 1.0;
    m->setBoard(b);
    CHECK(hist->canUndo());
    hist->undo();
    CHECK(m->board().thickness == doctest::Approx(1.6));
    CHECK(hist->canRedo());
    hist->redo();
    CHECK(m->board().thickness == doctest::Approx(1.0));
    hist->undo();
    // Añadir una operación y deshacerlo la quita
    const int nOps = m->operationCount();
    hist->commit();
    w.operationsPage()->addOperation(cam::OperationType::Contour);
    CHECK(m->operationCount() == nOps + 1);
    hist->undo();
    CHECK(m->operationCount() == nOps);
    auto *undoAct = w.findChild<QAction *>(QStringLiteral("edicion.deshacer"));
    REQUIRE(undoAct);
    CHECK(undoAct->shortcut() == QKeySequence(QKeySequence::Undo));

    // --- Fiduciales: se definen en la operación, en Operaciones -------------------------
    w.showTab(MainWindow::TabOperations);
    auto *ops = w.operationsPage();
    const int fi = ops->addOperation(cam::OperationType::Fiducials);
    CHECK(m->calibration().fiducials.positions.size() == 4);          // posiciones de partida
    QApplication::processEvents();
    auto *fed = ops->findChild<QWidget *>(QStringLiteral("editorFiduciales"));
    REQUIRE(fed);
    CHECK(fed->isVisibleTo(ops));
    auto *count = fed->findChild<QSpinBox *>(QStringLiteral("numFiduciales"));
    REQUIRE(count);
    count->setValue(3);
    CHECK(m->calibration().fiducials.positions.size() == 3);
    auto *table = fed->findChild<QTableWidget *>(QStringLiteral("tablaFiduciales"));
    REQUIRE(table);
    CHECK(table->rowCount() == 3);
    table->item(0, 0)->setText(QLocale().toString(7.5, 'f', 3));
    CHECK(m->calibration().fiducials.positions[0].x == doctest::Approx(7.5));
    // En Dispositivo solo se resumen (y un botón lleva de vuelta a la operación)
    auto *cal = w.calibrationPage();
    auto *summary = cal->findChild<QLabel *>(QStringLiteral("definicionFiduciales"));
    REQUIRE(summary);
    CHECK(summary->text().contains(QStringLiteral("3 fiduciales")));
    CHECK_FALSE(cal->findChild<QTableWidget *>(QStringLiteral("tablaFiduciales")));
    w.showTab(MainWindow::TabCnc);
    cal->findChild<QPushButton *>(QStringLiteral("editarFiduciales"))->click();
    CHECK(w.currentTab() == MainWindow::TabOperations);
    (void)fi;

    // --- Sondas del perfil en Calibración ------------------------------------------------
    auto *probe = cal->findChild<QComboBox *>(QStringLiteral("sondaCalibracion"));
    REQUIRE(probe);
    CHECK(probe->count() >= 1);
    CHECK(probe->currentIndex() >= 0);

    // --- Dispositivo: barra de vista como en Simular ------------------------------------
    w.showTab(MainWindow::TabCnc);
    QApplication::processEvents();
    auto *cnc = w.cncPage();
    for (const char *n : {"vistaPlantaCnc", "vista3DCnc", "seguirHerramientaCnc", "ampliarHerramienta", "ajustarVistaCnc"})
        CHECK(cnc->findChild<QToolButton *>(QString::fromLatin1(n)));
    CHECK_FALSE(cnc->findChild<QComboBox *>(QStringLiteral("vistaCnc")));
    cnc->findChild<QToolButton *>(QStringLiteral("vista3DCnc"))->click();
    CHECK(cnc->visualizer()->mode() == SimulationView::Mode::ThreeD);
    cnc->findChild<QToolButton *>(QStringLiteral("ampliarHerramienta"))->click();
    CHECK(cnc->visualizer()->mode() == SimulationView::Mode::Plan);
    m->setModified(false);
}

TEST_CASE("0.9.5: Dispositivo compacto, home de máquina y de trabajo, referencia del mapa, notificaciones y ventanas que caben")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1366, 740);   // pantalla de portátil
    w.show();
    w.showTab(MainWindow::TabCnc);
    QApplication::processEvents();
    auto *cnc = w.cncPage();
    auto *cal = w.calibrationPage();
    auto *link = cal->simulatedMachine();
    REQUIRE(link);
    // Quitados: montar sonda/herramienta, «Teclas…», rótulo de ceros, ajustes en marcha −10/100/+10
    for (auto *b : cnc->findChildren<QPushButton *>()) {
        CHECK(b->text() != QStringLiteral("Montar sonda"));
        CHECK(b->text() != QStringLiteral("Montar herramienta"));
    }
    CHECK_FALSE(cnc->findChild<QPushButton *>("configurarTeclas"));
    CHECK_FALSE(cnc->findChild<QPushButton *>("avanceMas"));
    for (auto *l : cnc->findChildren<QLabel *>())
        CHECK(l->text() != QStringLiteral("CERO DE TRABAJO AQUÍ"));
    // Paso en una lista
    auto *step = cnc->findChild<QComboBox *>("pasoMover");
    REQUIRE(step);
    step->setCurrentIndex(step->findData(10.0));
    const QVector3D p0 = link->workPosition();
    cnc->findChild<QPushButton *>("moverXmas")->click();
    CHECK(link->workPosition().x() == doctest::Approx(p0.x() + 10.0f));
    // Home de trabajo («work») y de la máquina ($H)
    cnc->findChild<QToolButton *>("irOrigen")->click();
    CHECK(link->workPosition().x() == doctest::Approx(0.0f).epsilon(1e-3));
    CHECK(link->workPosition().y() == doctest::Approx(0.0f).epsilon(1e-3));
    cnc->findChild<QPushButton *>("origenMaquina")->click();
    CHECK(link->cnc().mx() == doctest::Approx(1.0));
    CHECK(link->cnc().my() == doctest::Approx(1.0));
    // Husillo: el máximo es el de la máquina
    CHECK(cnc->findChild<QSpinBox *>("rpmHusillo")->maximum() == static_cast<int>(w.machine().spindleMaxRpm));

    // Punto de referencia del mapa: centro de la placa por defecto, «aquí» y «central»
    auto *m = w.model();
    auto b = m->board();
    b.stockDefined = true;
    b.stockOrigin = {0, 0};
    b.stockWidth = 60;
    b.stockHeight = 40;
    m->setBoard(b);
    auto *rx = cal->findChild<QDoubleSpinBox *>("referenciaX");
    auto *ry = cal->findChild<QDoubleSpinBox *>("referenciaY");
    REQUIRE(rx);
    CHECK(rx->value() == doctest::Approx(30));
    CHECK(ry->value() == doctest::Approx(20));
    cal->jog(5, 7, 0);
    cal->setReferenceHere();
    CHECK(rx->value() == doctest::Approx(link->workPosition().x()));
    CHECK(ry->value() == doctest::Approx(link->workPosition().y()));
    cal->setReferenceCenter();
    CHECK(rx->value() == doctest::Approx(30));

    // Notificaciones en burbuja (el panel de mensajes queda como historial oculto)
    auto *dock = w.findChild<QDockWidget *>(QStringLiteral("dockMensajes"));
    REQUIRE(dock);
    CHECK_FALSE(dock->isVisible());
    auto *nc = w.notifications();
    REQUIRE(nc);
    nc->clearAll();
    nc->notifyMessages({ImportMessage{Severity::Error, QStringLiteral("a.gbr"), 3, QStringLiteral("Comando desconocido")},
                        ImportMessage{Severity::Warning, QStringLiteral("b.drl"), 0, QStringLiteral("Sin unidades")},
                        ImportMessage{Severity::Info, QString(), 0, QStringLiteral("Uno")},
                        ImportMessage{Severity::Info, QString(), 0, QStringLiteral("Dos")},
                        ImportMessage{Severity::Info, QString(), 0, QStringLiteral("Tres")}});
    auto shown = nc->visibleNotifications();
    REQUIRE(shown.size() == 2);   // error y aviso (las informativas de un lote quedan en el historial)
    CHECK(shown.front()->severity() == Severity::Error);   // la más grave, abajo (la más reciente)
    // Estilo Qt Creator: abajo a la derecha, compactas, título centrado
    CHECK(nc->geometry().bottom() > w.centralWidget()->height() - 40);
    CHECK(nc->geometry().right() > w.centralWidget()->width() - 40);
    CHECK(shown.front()->width() <= 260);
    CHECK(bool(shown.front()->findChild<QLabel *>(QStringLiteral("tituloNotificacion"))->alignment() & Qt::AlignHCenter));
    auto *bell = w.findChild<QToolButton *>(QStringLiteral("botonNotificaciones"));
    REQUIRE(bell);
    CHECK(bell->text() == QStringLiteral("2"));
    bell->click();
    CHECK_FALSE(nc->isVisible());
    CHECK(nc->count() == 2);
    bell->click();
    CHECK(nc->isVisible());
    nc->notifyMessages({ImportMessage{Severity::Warning, QStringLiteral("c"), 0, QStringLiteral("1")},
                        ImportMessage{Severity::Warning, QStringLiteral("c"), 0, QStringLiteral("2")},
                        ImportMessage{Severity::Warning, QStringLiteral("c"), 0, QStringLiteral("3")},
                        ImportMessage{Severity::Warning, QStringLiteral("c"), 0, QStringLiteral("4")}});
    shown = nc->visibleNotifications();
    CHECK(shown.front()->title().contains("más"));
    CHECK(shown.front()->width() > shown.front()->height());   // más anchas que altas
    shown.front()->setExpanded(true);
    CHECK(shown.front()->expanded());
    emit nc->historyRequested();
    CHECK(dock->isVisible());
    nc->clearAll();

    // Una ventana más alta que la pantalla: cabe y su contenido se desplaza
    {
        QDialog dlg(&w);
        auto *v = new QVBoxLayout(&dlg);
        auto *tall = new QWidget;
        tall->setMinimumSize(400, 3000);
        v->addWidget(tall);
        v->addWidget(new QDialogButtonBox(QDialogButtonBox::Ok));
        dlg.show();
        QApplication::processEvents();
        const QRect avail = dlg.screen()->availableGeometry();
        CHECK(dlg.height() <= avail.height());
        CHECK(dlg.findChild<QScrollArea *>(QStringLiteral("contenidoDesplazable")));
        CHECK(dlg.findChild<QDialogButtonBox *>()->isVisible());
    }

    // Cubo 3D proporcional a la vista
    auto *view = cnc->visualizer();
    view->setMode(SimulationView::Mode::ThreeD);
    CHECK(view->cubeArea().width() <= 88);
    CHECK(view->cubeArea().width() >= 52);
    view->setMode(SimulationView::Mode::Plan);
    w.model()->setModified(false);
}

TEST_CASE("0.9.6: parámetros de cada operación propios, marcados si difieren de la herramienta")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1366, 740);
    w.show();
    w.showTab(MainWindow::TabOperations);
    QApplication::processEvents();
    auto *m = w.model();
    auto *ops = w.operationsPage();
    REQUIRE(m);
    REQUIRE(ops);
    const int a = ops->addOperation(cam::OperationType::Isolation);
    const int b = ops->addOperation(cam::OperationType::Isolation);
    REQUIRE(a >= 0);
    REQUIRE(b >= 0);
    auto *editor = w.findChild<OperationEditor *>();
    REQUIRE(editor);
    editor->setOperation(a);
    auto *feed = w.findChild<QDoubleSpinBox *>("avanceXYOperacion");
    auto *rpm = w.findChild<QDoubleSpinBox *>("husilloOperacion");
    REQUIRE(feed);
    REQUIRE(rpm);
    const std::string toolId = m->operation(a).spec.tool.id;
    tools::Tool saved;
    for (const auto &t : w.toolLibraryStore()->load())   // herramientas guardadas en la biblioteca
        if (t.id == toolId)
            saved = t;
    REQUIRE(saved.id == toolId);
    // Al crear la operación, sus valores son los de la herramienta: sin marcas
    CHECK(feed->value() == doctest::Approx(saved.feedXY));
    CHECK_FALSE(feed->property("valorDistinto").toBool());
    // Cambiar el avance de esta operación no toca la herramienta guardada
    feed->setValue(saved.feedXY * 0.5);
    feed->editingFinished();
    CHECK(m->operation(a).spec.tool.feedXY == doctest::Approx(saved.feedXY * 0.5));
    CHECK(feed->property("valorDistinto").toBool());
    bool stillSaved = false;
    for (const auto &t : w.toolLibraryStore()->load())
        stillSaved = stillSaved || (t.id == toolId && t.feedXY == doctest::Approx(saved.feedXY));
    CHECK(stillSaved);
    // Otra operación con la misma herramienta conserva sus valores propios
    editor->setOperation(b);
    CHECK(feed->value() == doctest::Approx(saved.feedXY));
    CHECK_FALSE(feed->property("valorDistinto").toBool());
    // Volver a la primera: el valor cambiado sigue ahí
    editor->setOperation(a);
    CHECK(feed->value() == doctest::Approx(saved.feedXY * 0.5));
    // Editar otro campo (husillo) no vuelve a poner el avance de la herramienta
    rpm->setValue(saved.spindleRpm * 0.8);
    rpm->editingFinished();
    CHECK(m->operation(a).spec.tool.feedXY == doctest::Approx(saved.feedXY * 0.5));
    CHECK(m->operation(a).spec.tool.spindleRpm == doctest::Approx(saved.spindleRpm * 0.8));
}

TEST_CASE("0.9.8: corte del área de trabajo con radio de esquinas, editable y guardado")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1366, 740);
    w.show();
    w.showTab(MainWindow::TabOperations);
    QApplication::processEvents();
    auto *m = w.model();
    auto *ops = w.operationsPage();
    REQUIRE(m);
    REQUIRE(ops);
    // Aparece en el menú de «Añadir»
    CHECK(w.findChild<QAction *>(QStringLiteral("anadirOp_%1").arg(static_cast<int>(cam::OperationType::WorkAreaCut))));
    const int i = ops->addOperation(cam::OperationType::WorkAreaCut);
    REQUIRE(i >= 0);
    auto *editor = w.findChild<OperationEditor *>();
    REQUIRE(editor);
    editor->setOperation(i);
    QApplication::processEvents();
    auto *rad = w.findChild<QDoubleSpinBox *>("radioEsquinas");
    REQUIRE(rad);
    CHECK_FALSE(rad->isVisibleTo(editor));   // en «Más», plegado
    editor->setSectionExpanded("Más", true);
    CHECK(rad->isVisibleTo(editor));
    rad->setValue(4.5);
    rad->editingFinished();
    CHECK(m->operation(i).spec.cornerRadius == doctest::Approx(4.5));
    // En otras operaciones no se muestra
    const int j = ops->addOperation(cam::OperationType::Isolation);
    editor->setOperation(j);
    QApplication::processEvents();
    CHECK_FALSE(rad->isVisibleTo(editor));
}

namespace {
/// Diseño sencillo de una cara (cobre, contorno y dos taladros) con la secuencia rápida.
void loadSimpleJob(MainWindow &w, QTemporaryDir &tmp)
{
    auto write = [](const QString &f, const char *c) {
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    const QString top = tmp.path() + "/s-F_Cu.gbr", edge = tmp.path() + "/s-Edge_Cuts.gbr", drl = tmp.path() + "/s.drl";
    write(top, "%TF.FileFunction,Copper,L1,Top*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,2*%\n%ADD11C,0.4*%\nD10*\n"
               "X8000000Y10000000D03*\nX22000000Y10000000D03*\nD11*\nX8000000Y10000000D02*\nX15000000Y16000000D01*\n"
               "X22000000Y10000000D01*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\n"
                "X30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");
    write(drl, "M48\nMETRIC\nT1C0.8\n%\nT1\nX8.0Y10.0\nX22.0Y10.0\nM30\n");
    {
        QEventLoop loop;
        QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        w.importPaths({top, edge, drl});
        loop.exec();
    }
    auto *m = w.model();
    auto b = m->board();
    geo::BBox d;
    d.extend(geo::Point(m->designBounds().left(), m->designBounds().top()));
    d.extend(geo::Point(m->designBounds().right(), m->designBounds().bottom()));
    b.margin = 8;
    b.fitStockTo(d);
    b.sides = board::Sides::Single;
    b.singleSidedCopper = board::CopperSide::Top;
    m->setBoard(b);
    auto *page = w.operationsPage();
    QEventLoop loop;
    QObject::connect(page, &OperationsPage::generationFinished, &loop, &QEventLoop::quit);
    QTimer::singleShot(30000, &loop, &QEventLoop::quit);
    REQUIRE(page->createQuickSequence(OperationsPage::QuickPlan::SingleSide, 1) >= 3);
    loop.exec();
}
} // namespace

TEST_CASE("0.9.9: pausa entre archivos: punto de referencia, teclado, cerrar y reanudar sin perder lo hecho")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.show();
    loadSimpleJob(w, tmp);
    auto *m = w.model();
    auto *cnc = w.cncPage();
    auto *cal = w.calibrationPage();
    auto *sim = cnc->machineLink();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(0);
    cnc->setSimulationSpeed(1000);
    cnc->setSendDialogHandler([&](SendJobDialog &dlg) {
        dlg.checkAll();
        dlg.acceptRisk(true);
        return dlg.canSend();
    });
    const QPointF ref = cal->referencePoint(board::MachiningSide::Top);
    CHECK(ref.x() == doctest::Approx(m->board().stockWidth / 2));
    int calls = 0;
    bool keyboardMoved = false;
    cnc->setToolChangeHandler([&](ToolChangeDialog &dlg) {
        ++calls;
        if (calls == 1) {
            // Al abrirse, la herramienta va sola al punto de referencia
            CHECK(dlg.hasReferencePoint());
            CHECK(sim->workPosition().x() == doctest::Approx(ref.x()).epsilon(1e-3));
            CHECK(sim->workPosition().y() == doctest::Approx(ref.y()).epsilon(1e-3));
            CHECK(dlg.findChild<QPushButton *>("volverReferencia")->isEnabled());
            // Teclado: la casilla refleja Dispositivo y las teclas mueven con la ventana activa
            REQUIRE(dlg.keyboardCheck());
            dlg.keyboardCheck()->setChecked(true);
            CHECK(cnc->keyboardJog());
            dlg.show();
            dlg.activateWindow();
            QTest_wait([&] { return QApplication::activeWindow() == &dlg; }, 2000);
            if (QApplication::activeWindow() == &dlg) {
                const float x0 = sim->workPosition().x();
                QKeyEvent press(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
                QApplication::sendEvent(&dlg, &press);
                QTest_wait([] { return false; }, 300);
                QKeyEvent release(QEvent::KeyRelease, Qt::Key_Right, Qt::NoModifier);
                QApplication::sendEvent(&dlg, &release);
                keyboardMoved = sim->workPosition().x() > x0 + 0.5f;
            }
            dlg.hide();
            // Se cierra sin continuar (Esc / «Cerrar y seguir después»)
            dlg.closeLater();
            return false;
        }
        if (calls == 2) {
            // Movido de lado por error: «Volver al punto de referencia»
            dlg.jog(7, 3, 0);
            CHECK(sim->workPosition().x() != doctest::Approx(ref.x()));
            REQUIRE(dlg.goToReference());
            CHECK(sim->workPosition().x() == doctest::Approx(ref.x()).epsilon(1e-3));
            CHECK(sim->workPosition().y() == doctest::Approx(ref.y()).epsilon(1e-3));
            dlg.setJogStep(1.0);
            while (sim->tipGap() > 4.0)
                dlg.jog(0, 0, -dlg.jogStep());
            CHECK(dlg.probeZ());
            dlg.closeLater();   // otra vez: el cero Z fijado no se pierde
            return false;
        }
        if (calls == 3) {
            CHECK(dlg.zCalibrated());
            return dlg.tryContinue();
        }
        // Resto de cambios: normal
        dlg.raiseToToolChange();
        dlg.goToReference();
        dlg.setJogStep(1.0);
        while (sim->tipGap() > 4.0)
            dlg.jog(0, 0, -dlg.jogStep());
        CHECK(dlg.probeZ());
        return dlg.tryContinue();
    });
    REQUIRE(cnc->openSendDialog());
    auto *sender = cnc->sender();
    REQUIRE(QTest_wait([&] { return cnc->pendingFile() == 1; }, 120000));
    CHECK(calls == 1);
    CHECK(keyboardMoved);
    cnc->setKeyboardJog(false);
    CHECK(sender->state() == JobSender::State::FileDone);
    CHECK(cnc->findChild<QPushButton *>("enviarPrograma")->text().contains("Reanudar"));
    CHECK(cnc->consoleText().contains("ventana cerrada sin perder lo hecho"));
    // «Reanudar»: vuelve a la ventana (no empieza de cero)
    REQUIRE(cnc->openSendDialog());
    CHECK(calls == 2);
    CHECK(cnc->pendingFile() == 1);
    REQUIRE(cnc->resumePending());
    CHECK(calls >= 3);
    REQUIRE(QTest_wait([&] { return sender->state() == JobSender::State::Finished; }, 120000));
    CHECK(cnc->pendingFile() == -1);
    CHECK(cnc->findChild<QPushButton *>("enviarPrograma")->text() == "Enviar…");
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.9.9: mapa de alturas: cara automática, zona por centro y tamaño, ajustes y recuperación")
{
    QTemporaryDir tmp, hist;
    HeightMapHistory::setDirectory(hist.path());
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.show();
    loadSimpleJob(w, tmp);
    auto *m = w.model();
    auto *cal = w.calibrationPage();
    w.showTab(MainWindow::TabCnc);
    // Sin selector de cara: la primera de la secuencia
    auto *sideLabel = cal->findChild<QLabel *>("caraCalibracion");
    REQUIRE(sideLabel);
    CHECK(sideLabel->text().contains("superior"));
    CHECK(cal->side() == board::MachiningSide::Top);
    CHECK_FALSE(cal->findChild<QComboBox *>("caraCalibracion"));
    // Zona por centro y tamaño: reducir el ancho deja el mapa centrado
    auto *cx = cal->findChild<QDoubleSpinBox *>("mapaCentroX");
    auto *wd = cal->findChild<QDoubleSpinBox *>("mapaAncho");
    REQUIRE(cx);
    REQUIRE(wd);
    cal->fitHeightMapToWorkArea(-1);
    const auto g0 = cal->heightMapGrid();
    CHECK(g0.x0 == doctest::Approx(1));
    CHECK(g0.x1 == doctest::Approx(m->board().stockWidth - 1));
    wd->setValue(wd->value() - 10);
    const auto g1 = cal->heightMapGrid();
    CHECK(g1.x0 == doctest::Approx(g0.x0 + 5));
    CHECK(g1.x1 == doctest::Approx(g0.x1 - 5));
    CHECK((g1.x0 + g1.x1) / 2 == doctest::Approx(cx->value()));
    // Desfase positivo: por fuera del área de trabajo, con aviso
    auto *warn = cal->findChild<QLabel *>("avisoDesfaseMapa");
    REQUIRE(warn);
    cal->fitHeightMapToWorkArea(3);
    CHECK(cal->workAreaOffset() == doctest::Approx(3));
    CHECK(cal->heightMapGrid().x0 == doctest::Approx(-3));
    CHECK(cal->heightMapGrid().x1 == doctest::Approx(m->board().stockWidth + 3));
    CHECK(warn->isVisibleTo(cal));
    CHECK(cal->lastResult().contains("Sale del área de trabajo"));
    cal->fitHeightMapToWorkArea(-1);
    CHECK_FALSE(warn->isVisibleTo(cal));
    // «Ajustar a espacio PCB»: cubre el contorneado (la placa de 30 × 20 más la fresa), no el material
    REQUIRE(cal->fitHeightMapToPcb());
    const auto gp = cal->heightMapGrid();
    CHECK(gp.x1 - gp.x0 == doctest::Approx(30 + 2.0).epsilon(0.02));   // contorneado: fresa de 2 mm por fuera
    CHECK(gp.y1 - gp.y0 == doctest::Approx(20 + 2.0).epsilon(0.02));
    CHECK(gp.x0 > 1);
    // La ventana de la zona (volteo) no se queda abierta en las pruebas
    cal->editHeightMapArea(&w);

    // Medir: se guarda en el historial; borrar y recuperar
    cal->selectProbe(0);
    REQUIRE(cal->measureHeightMap());
    const auto measured = m->calibration().side(board::MachiningSide::Top).heightMap;
    REQUIRE(measured.measured());
    auto recs = HeightMapHistory::list();
    REQUIRE(recs.size() == 1);
    CHECK(recs[0].side == board::MachiningSide::Top);
    cal->clearHeightMap();
    CHECK_FALSE(m->calibration().side(board::MachiningSide::Top).heightMap.measured());
    CHECK(HeightMapHistory::list().size() == 1);   // ya estaba guardado: no se repite
    // Barra superior: botón pequeño con el menú de recuperación
    auto *rec = w.findChild<QToolButton *>("recuperarMapas");
    REQUIRE(rec);
    auto *menu = rec->menu();
    REQUIRE(menu);
    emit menu->aboutToShow();
    bool listed = false;
    for (auto *a : menu->actions())
        listed = listed || a->text().contains("cara superior");
    CHECK(listed);
    REQUIRE(w.recoverHeightMap(recs[0].id));
    const auto &sc = m->calibration().side(board::MachiningSide::Top);
    REQUIRE(sc.heightMap.measured());
    CHECK(sc.heightMapRecovered);
    CHECK(sc.heightMap.z == measured.z);
    CHECK(cal->findChild<QLabel *>("infoMapa")->text().contains("Archivo recuperado"));
    // Se guarda con el proyecto
    const QString path = tmp.path() + "/rec.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.calibration.side(board::MachiningSide::Top).heightMapRecovered);
    // Medir de nuevo quita la marca
    REQUIRE(cal->measureHeightMap());
    CHECK_FALSE(m->calibration().side(board::MachiningSide::Top).heightMapRecovered);
    CHECK_FALSE(cal->findChild<QLabel *>("infoMapa")->text().contains("Archivo recuperado"));
    // Bordes: casilla de los cuatro bordes
    CHECK(cal->findChild<QCheckBox *>("cuatroBordes"));
    HeightMapHistory::setDirectory(QString());
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.9.9: parámetros de operación: restaurar el valor de la herramienta y altura de desplazamiento")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1366, 740);
    w.show();
    w.showTab(MainWindow::TabOperations);
    QApplication::processEvents();
    auto *m = w.model();
    auto *ops = w.operationsPage();
    const int a = ops->addOperation(cam::OperationType::Clearing);
    REQUIRE(a >= 0);
    auto *editor = w.findChild<OperationEditor *>();
    REQUIRE(editor);
    editor->setOperation(a);
    QApplication::processEvents();
    auto *feed = w.findChild<QDoubleSpinBox *>("avanceXYOperacion");
    auto *reset = w.findChild<QToolButton *>("restaurar_avanceXYOperacion");
    REQUIRE(feed);
    REQUIRE(reset);
    const double saved = feed->value();
    CHECK_FALSE(reset->isVisibleTo(editor));
    feed->setValue(saved + 50);
    CHECK(feed->property("valorDistinto").toBool());
    CHECK(reset->isVisibleTo(editor));
    reset->click();
    CHECK(feed->value() == doctest::Approx(saved));
    CHECK(m->operation(a).spec.tool.feedXY == doctest::Approx(saved));
    CHECK_FALSE(feed->property("valorDistinto").toBool());
    CHECK_FALSE(reset->isVisibleTo(editor));
    // También la profundidad y el solapamiento
    auto *ov = w.findChild<QDoubleSpinBox *>("solapamientoOperacion");
    auto *ovReset = w.findChild<QToolButton *>("restaurar_solapamientoOperacion");
    REQUIRE(ov);
    REQUIRE(ovReset);
    const double ov0 = ov->value();
    ov->setValue(ov0 + 10);
    CHECK(ovReset->isVisibleTo(editor));
    ovReset->click();
    CHECK(ov->value() == doctest::Approx(ov0));
    CHECK(m->operation(a).spec.overlap == doctest::Approx(ov0 / 100));
    // Altura de desplazamiento y enlace de tramos (vaciado)
    auto *travel = w.findChild<QDoubleSpinBox *>("alturaDesplazamiento");
    auto *link = w.findChild<QCheckBox *>("enlazarTramos");
    REQUIRE(travel);
    REQUIRE(link);
    editor->setSectionExpanded("Más", true);
    CHECK(travel->isVisibleTo(editor));
    CHECK(link->isVisibleTo(editor));
    CHECK(link->isChecked());
    travel->setValue(2.0);
    CHECK(m->operation(a).spec.travelZ == doctest::Approx(2.0));
    link->setChecked(false);
    CHECK_FALSE(m->operation(a).spec.linkPaths);
    // En una perforación no hay enlace de tramos (pero sí altura)
    const int d = ops->addOperation(cam::OperationType::Drilling);
    editor->setOperation(d);
    QApplication::processEvents();
    CHECK_FALSE(link->isVisibleTo(editor));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.9.10: láser: máscara antisoldante, origen con el agujero de referencia y bordes marcados con el haz")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.show();
    loadSimpleJob(w, tmp);
    auto *m = w.model();
    auto *ops = w.operationsPage();
    auto *cnc = w.cncPage();
    auto *cal = w.calibrationPage();
    auto *sim = cnc->machineLink();
    // Editor: uso del láser y agujero de referencia
    w.showTab(MainWindow::TabOperations);
    const int ref = ops->addOperation(cam::OperationType::LaserRefHole);
    const int las = ops->addOperation(cam::OperationType::LaserExpose);
    REQUIRE(ref >= 0);
    REQUIRE(las >= 0);
    auto *editor = w.findChild<OperationEditor *>();
    editor->setOperation(las);
    QApplication::processEvents();
    auto *purpose = w.findChild<QComboBox *>("propositoLaser");
    auto *expansion = w.findChild<QDoubleSpinBox *>("expansionMascara");
    REQUIRE(purpose);
    REQUIRE(expansion);
    CHECK(purpose->isVisibleTo(editor));
    CHECK_FALSE(expansion->isVisibleTo(editor));
    purpose->setCurrentIndex(purpose->findData(static_cast<int>(cam::LaserPurpose::SolderMask)));
    emit purpose->activated(purpose->currentIndex());
    CHECK(m->operation(m->indexOfOperation(m->operation(las).spec.id)).spec.laserPurpose == cam::LaserPurpose::SolderMask);
    CHECK(m->operation(las).spec.name == "Láser: máscara antisoldante");
    CHECK(expansion->isVisibleTo(editor));
    // Sin capa de máscara, la operación da un error que lo explica; se vuelve a corrosión para el envío
    purpose->setCurrentIndex(purpose->findData(static_cast<int>(cam::LaserPurpose::EtchResist)));
    emit purpose->activated(purpose->currentIndex());
    CHECK(m->operation(las).spec.name == "Láser: corrosión");
    editor->setOperation(ref);
    QApplication::processEvents();
    REQUIRE(w.findChild<QDoubleSpinBox *>("agujeroLaserX"));
    CHECK(w.findChild<QDoubleSpinBox *>("agujeroLaserX")->isVisibleTo(editor));
    {
        QEventLoop loop;
        QObject::connect(ops, &OperationsPage::generationFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(30000, &loop, &QEventLoop::quit);
        ops->generateAll();
        loop.exec();
    }
    for (int i = 0; i < m->operationCount(); ++i)
        if (!m->operation(i).spec.isPause()) {
            INFO(m->operation(i).spec.name);
            REQUIRE(m->operation(i).result);
        }

    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(0);
    cnc->setSimulationSpeed(1000);
    cnc->setSendDialogHandler([&](SendJobDialog &dlg) {
        dlg.checkAll();
        dlg.acceptRisk(true);
        return dlg.canSend();
    });
    double hx = 0, hy = 0;
    REQUIRE(cnc->laserRefHoleWork(board::MachiningSide::Top, hx, hy));
    CHECK(hx == doctest::Approx(3));
    CHECK(hy == doctest::Approx(3));
    int laserPauses = 0;
    calib::EdgeResult measured;
    cnc->setToolChangeHandler([&](ToolChangeDialog &dlg) {
        if (dlg.hasLaserEdges()) {
            ++laserPauses;
            REQUIRE(dlg.hasLaserOrigin());
            // Va solo al agujero de referencia
            CHECK(sim->workPosition().x() == doctest::Approx(hx).epsilon(1e-3));
            CHECK(sim->workPosition().y() == doctest::Approx(hy).epsilon(1e-3));
            // El láser está desplazado del husillo: se centra el haz en el agujero y se fija el origen
            dlg.jog(1.3, -0.7, 0);
            REQUIRE(dlg.assignLaserOrigin());
            CHECK(dlg.laserOriginSet());
            CHECK(sim->workPosition().x() == doctest::Approx(hx).epsilon(1e-3));
            CHECK(sim->workPosition().y() == doctest::Approx(hy).epsilon(1e-3));
            // Bordes inferior e izquierdo marcados donde el punto sale de la placa (simulada)
            const auto &cn = sim->cnc();
            const double half = 0.1 / 2;   // láser de 0,1 mm
            dlg.setLaserEdgePointsPerEdge(2);
            for (int k = 0; k < 4; ++k) {
                REQUIRE(dlg.goToNextLaserEdgePoint());
                const QPointF s = dlg.nextLaserEdgeTarget();
                const bool bottom = k < 2;
                double mx, my;
                cn.boardToMachine(bottom ? s.x() : -half, bottom ? -half : s.y(), mx, my);
                cal->goTo(mx - cn.wcoX(), my - cn.wcoY());
                REQUIRE(dlg.markLaserEdgePoint());
            }
            REQUIRE(dlg.laserEdgesDone());
            measured = dlg.laserEdgeResult();
            // Verdad: dónde está de verdad un punto de la placa en coordenadas de trabajo
            double mx, my;
            cn.boardToMachine(20, 10, mx, my);
            const auto p = measured.t.apply(geo::Point(20.0, 10.0));
            CHECK(std::hypot(p.x - (mx - cn.wcoX()), p.y - (my - cn.wcoY())) < 0.02);
            CHECK(measured.angleDeg == doctest::Approx(0.5).epsilon(0.02));
        }
        dlg.raiseToToolChange();
        dlg.goToReference();
        dlg.setJogStep(1.0);
        while (sim->tipGap() > 4.0)
            dlg.jog(0, 0, -dlg.jogStep());
        CHECK(dlg.probeZ());
        return dlg.tryContinue();
    });
    REQUIRE(cnc->openSendDialog());
    auto *sender = cnc->sender();
    REQUIRE(QTest_wait([&] { return sender->state() == JobSender::State::Finished; }, 120000));
    CHECK(laserPauses == 1);
    REQUIRE(m->calibration().side(board::MachiningSide::Top).laserEdges.measured);
    // El archivo del láser lleva su alineación propia
    bool laserCorrected = false;
    for (int i = 0; i < sender->fileCount(); ++i)
        if (sender->file(i).tool.type == tools::ToolType::Laser)
            laserCorrected = sender->file(i).text.find("alineacion del laser") != std::string::npos;
    CHECK(laserCorrected);
    // Se guarda con el proyecto
    const QString path = tmp.path() + "/laser.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.calibration.side(board::MachiningSide::Top).laserEdges.measured);
    CHECK(loaded.calibration.side(board::MachiningSide::Top).laserEdges.t.tx
          == doctest::Approx(m->calibration().side(board::MachiningSide::Top).laserEdges.t.tx));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.9.11: modo láser: interfaz adaptada, puntero y cambio automático por archivo")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.show();
    w.showTab(MainWindow::TabCnc);
    QApplication::processEvents();
    auto *cnc = w.cncPage();
    auto *sim = cnc->machineLink();
    auto *label = cnc->findChild<QLabel *>("etiquetaHusillo");
    auto *value = cnc->findChild<QSpinBox *>("rpmHusillo");
    auto *pointer = cnc->findChild<QPushButton *>("punteroLaser");
    auto *mode = cnc->findChild<QPushButton *>("modoLaser");
    REQUIRE(label);
    REQUIRE(value);
    REQUIRE(pointer);
    REQUIRE(mode);
    // Fresa: RPM, sin puntero
    CHECK_FALSE(cnc->laserMode());
    CHECK(label->text() == "Husillo:");
    CHECK(value->suffix() == " RPM");
    CHECK_FALSE(pointer->isVisibleTo(cnc));
    CHECK_FALSE(cnc->setLaserPointer(true));   // sin modo láser, M3 haría girar el husillo
    // Modo láser: potencia en %, puntero visible
    REQUIRE(cnc->setLaserMode(true));
    CHECK(cnc->laserMode());
    CHECK(mode->isChecked());
    CHECK(label->text() == "Láser:");
    CHECK(value->suffix() == " %");
    CHECK(value->maximum() == 100);
    CHECK(pointer->isVisibleTo(cnc));
    REQUIRE(cnc->setLaserPointer(true));
    CHECK(cnc->laserPointerOn());
    CHECK(sim->spindleRunning());
    CHECK(cnc->consoleText().contains("M3 S45"));
    REQUIRE(cnc->setLaserPointer(false));
    CHECK_FALSE(sim->spindleRunning());
    // Encender a mano en modo láser: S = % de la S máxima (la del husillo), nunca RPM
    value->setValue(10);
    cnc->toggleSpindle();
    CHECK(sim->spindleRunning());
    const auto m = machine::genmitsu3020ProMaxV2();
    CHECK(cnc->consoleText().contains(QStringLiteral("M3 S%1").arg(std::lround(0.1 * m.spindleMaxRpm))));
    cnc->toggleSpindle();
    CHECK_FALSE(sim->spindleRunning());
    // Cambio automático según el archivo
    cam::GcodeFile mill, laser;
    mill.text = "G21 G90\nM3 S10000\nG1 X1 F100\nM5\n";
    laser.text = "G21 G90\nM4 S0\nG1 X1 S800 F300\nM5\n";
    laser.tool.type = tools::ToolType::Laser;
    REQUIRE(cnc->ensureModeFor(mill));
    CHECK_FALSE(cnc->laserMode());
    CHECK(label->text() == "Husillo:");
    REQUIRE(cnc->ensureModeFor(laser));
    CHECK(cnc->laserMode());
    CHECK(cnc->consoleText().contains("Modo láser activado"));
    // Desde la consola ($32=0) la interfaz también se adapta
    cnc->sendConsole("$32=0");
    CHECK_FALSE(cnc->laserMode());
    CHECK(label->text() == "Husillo:");
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.10.0: interruptor PCB / Sender estándar, degradado verde y botones sin redondeo")
{
    QTemporaryDir tmp;
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    QApplication::processEvents();
    auto *m = w.model();
    auto *veil = w.modeVeil();
    REQUIRE(veil);
    auto *opsTab = w.findChild<QPushButton *>("pestana1");
    QAction *gen = w.commands()->action("operaciones.generar");
    QAction *pcbBtn = w.commands()->action("modo.pcb");
    QAction *stdBtn = w.commands()->action("modo.sender");
    REQUIRE(opsTab);
    REQUIRE(gen);
    REQUIRE(pcbBtn);
    REQUIRE(stdBtn);
    auto *material = w.findChild<QWidget *>("panelMaterial");
    auto *boardPanel = w.findChild<BoardSetupPanel *>();
    REQUIRE(material);
    REQUIRE(boardPanel);
    // Las secciones viven en el panel lateral oculto (se abren flotantes desde el navegador):
    // cuenta si cada una está marcada como oculta por el modo
    // Modo PCB (por defecto): sin velo, con Operaciones y la placa
    CHECK(m->workMode() == board::WorkMode::Pcb);
    CHECK(pcbBtn->isChecked());
    CHECK_FALSE(veil->isVisible());
    CHECK(opsTab->isVisible());
    CHECK(gen->isEnabled());
    CHECK_FALSE(boardPanel->isHidden());
    CHECK(material->isHidden());

    // Al pasar a Sender estándar el degradado aparece poco a poco
    w.showTab(MainWindow::TabOperations);
    stdBtn->trigger();
    CHECK(m->isStandardMode());
    CHECK(stdBtn->isChecked());
    CHECK(veil->isVisible());
    CHECK(veil->isAnimating());
    CHECK(veil->progress() < 0.5);
    REQUIRE(QTest_wait([&] { return !veil->isAnimating(); }, 3000));
    CHECK(veil->progress() == doctest::Approx(1.0));
    // Cubre la sexta parte superior de la ventana, sin tapar el ratón
    CHECK(veil->geometry().top() == 0);
    CHECK(veil->height() == doctest::Approx(w.height() / 6.0).epsilon(0.02));
    CHECK(veil->width() == w.width());
    CHECK(veil->testAttribute(Qt::WA_TransparentForMouseEvents));
    // Sin Operaciones ni Generar; Preparar muestra el material y no la placa
    REQUIRE(QTest_wait([&] { return !opsTab->isVisible() && !gen->isEnabled(); }, 3000));
    CHECK(w.currentTab() == MainWindow::TabPrepare);
    CHECK_FALSE(material->isHidden());
    CHECK(boardPanel->isHidden());
    // El modo experto no vuelve a mostrar las secciones de PCB
    w.setExpertMode(false);
    w.setExpertMode(true);
    CHECK(boardPanel->isHidden());
    CHECK_FALSE(material->isHidden());
    // El panel cambia el material del proyecto y la simulación lo usa
    auto *type = w.findChild<QComboBox *>("tipoMaterial");
    auto *thick = w.findChild<QDoubleSpinBox *>("alturaMaterialBase");
    REQUIRE(type);
    REQUIRE(thick);
    type->setCurrentIndex(type->findData(static_cast<int>(board::MaterialType::Metal)));
    emit type->activated(type->currentIndex());
    thick->setValue(6.35);
    CHECK(m->material().type == board::MaterialType::Metal);
    CHECK(m->material().thickness == doctest::Approx(6.35));
    CHECK(w.findChild<QLabel *>("sondasMaterial")->text().contains("continuidad"));
    // La resize de la ventana mantiene la sexta parte
    w.resize(1200, 720);
    QApplication::processEvents();
    CHECK(veil->height() == doctest::Approx(720 / 6.0).epsilon(0.03));

    // De vuelta a PCB: el degradado se apaga y todo vuelve
    pcbBtn->trigger();
    CHECK(pcbBtn->isChecked());
    CHECK(veil->isAnimating());
    REQUIRE(QTest_wait([&] { return !veil->isVisible(); }, 3000));
    REQUIRE(QTest_wait([&] { return opsTab->isVisible() && gen->isEnabled(); }, 3000));
    CHECK_FALSE(boardPanel->isHidden());
    CHECK(material->isHidden());

    // Botones sin redondeo
    theme::apply(*qApp, theme::current());
    const QString qss = qApp->styleSheet();
    CHECK(qss.contains(QRegularExpression(QStringLiteral(R"(QPushButton \{[^}]*border-radius: 0;)"))));
    CHECK(qss.contains(QRegularExpression(QStringLiteral(R"(QToolButton \{[^}]*border-radius: 0;)"))));
    CHECK_FALSE(qss.contains(QRegularExpression(QStringLiteral(R"(QPushButton \{[^}]*border-radius: [1-9])"))));
    m->setModified(false);
}

TEST_CASE("0.10.1: modo estándar: abrir G-code, verlo en Preparar y Simular, y bloquear el envío con errores de GRBL")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.width = 120;
    mat.height = 80;
    mat.thickness = 12;
    m->setMaterial(mat);
    auto write = [&](const QString &name, const QByteArray &text) {
        QFile f(tmp.path() + "/" + name);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(text);
        return f.fileName();
    };
    const QString good = write("pieza.nc", "%\n(T1 D=6)\nG90 G94\nG21\nT1 M6\nS9000 M3\nG0 X20 Y20\nG0 Z5\nG1 Z-2 F300\n"
                                           "G1 X80 F800\nG2 X90 Y30 I0 J10\nG0 Z15\nM30\n%\n");
    // Arrastrar o abrir en modo estándar: son programas G-code (no capas Gerber)
    w.importPaths({good});
    REQUIRE(m->gcodePrograms().size() == 1);
    CHECK(m->count() == 0);
    auto job = w.standardJob();
    REQUIRE(job);
    CHECK(job->job.ok());
    auto *list = w.findChild<QTreeWidget *>("listaGcode");
    auto *notes = w.findChild<QListWidget *>("avisosGcode");
    REQUIRE(list);
    REQUIRE(notes);
    CHECK(list->topLevelItemCount() == 1);
    CHECK(list->topLevelItem(0)->text(3).contains("aviso"));   // el M6 convertido
    bool m6 = false;
    for (int i = 0; i < notes->count(); ++i)
        m6 |= notes->item(i)->text().contains("M6");
    CHECK(m6);
    CHECK(w.findChild<QLabel *>("estadoGcode")->text().contains("se puede enviar igual"));
    // Simular tiene el programa (con la pausa del cambio de herramienta)
    REQUIRE(w.simulationPage()->fileCount() == 1);
    REQUIRE(w.simulationPage()->program());
    CHECK(w.simulationPage()->program()->pauseCount == 1);
    // Dispositivo carga el trabajo del proyecto desde los programas
    auto *cnc = w.cncPage();
    CHECK(cnc->loadProjectJob());
    CHECK(cnc->sender()->fileCount() == 1);
    CHECK(QString::fromStdString(cnc->sender()->file(0).text).contains("M5 M0"));

    // Con un comando que GRBL no tiene, no se puede cargar para enviar
    w.importGcode({write("malo.nc", "G21\nG0 Z5\nG81 X10 Y10 Z-3 R2 F100\nM30\n")});
    REQUIRE(m->gcodePrograms().size() == 2);
    CHECK_FALSE(w.standardJob()->job.ok());
    CHECK(w.findChild<QLabel *>("estadoGcode")->text().contains("no se puede enviar"));
    popup::lastMessages().clear();
    CHECK_FALSE(cnc->loadProjectJob());
    CHECK(popup::lastMessages().join("\n").contains("No se puede enviar el programa G-code"));
    CHECK(popup::lastMessages().join("\n").contains("línea 3: Ciclo fijo"));

    // En modo PCB, el visor y Simular dejan los programas
    w.setWorkMode(board::WorkMode::Pcb, false);
    CHECK_FALSE(w.standardJob());
    CHECK(w.simulationPage()->fileCount() == 0);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.10.2: colocar el programa en el material desde Preparar y recuperarlo al abrir el proyecto")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.width = 200;
    mat.height = 150;
    mat.thickness = 12;
    m->setMaterial(mat);
    QFile f(tmp.path() + "/rect.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("G90 G21\nS9000 M3\nG0 X-30 Y-10\nG1 Z-1 F300\nG1 X30 F800\nG1 Y10\nG1 X-30\nG1 Y-10\nG0 Z5\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    REQUIRE(w.standardJob());
    // Programa centrado en el origen (como suele dejarlo Fusion): corta fuera del material
    bool outside = false;
    for (const auto &d : w.standardJob()->job.diagnostics)
        outside |= d.message.find("fuera del material") != std::string::npos;
    CHECK(outside);
    auto bounds = [&](double &x0, double &y0, double &x1, double &y1) {
        return gcode::feedBounds(*w.standardJob()->programs[0], x0, y0, x1, y1);
    };
    double x0, y0, x1, y1;
    // «A X0 Y0»: la esquina de lo que corta, a la del material
    w.findChild<QPushButton *>("llevarAOrigen")->click();
    REQUIRE(bounds(x0, y0, x1, y1));
    CHECK(x0 == doctest::Approx(0).scale(1));
    CHECK(y0 == doctest::Approx(0).scale(1));
    // «Centrar en el material»
    w.findChild<QPushButton *>("centrarEnMaterial")->click();
    REQUIRE(bounds(x0, y0, x1, y1));
    CHECK((x0 + x1) / 2 == doctest::Approx(100));
    CHECK((y0 + y1) / 2 == doctest::Approx(75));
    for (const auto &d : w.standardJob()->job.diagnostics)
        CHECK(d.message.find("fuera del material") == std::string::npos);
    // Girar 90° con el botón alrededor del centro de lo que corta: sigue centrado y pasa a ser alto
    auto *pivot = w.findChild<QComboBox *>("pivoteColocacion");
    REQUIRE(pivot);
    CHECK(pivot->currentData().toInt() == static_cast<int>(gcode::JobTransform::Pivot::ProgramOrigin));   // por defecto
    pivot->setCurrentIndex(pivot->findData(static_cast<int>(gcode::JobTransform::Pivot::CutCenter)));
    emit pivot->activated(pivot->currentIndex());
    w.findChild<QPushButton *>("girarIzquierda")->click();
    CHECK(m->jobTransform().rotationDeg == doctest::Approx(90));
    REQUIRE(bounds(x0, y0, x1, y1));
    CHECK(x1 - x0 == doctest::Approx(20));
    CHECK(y1 - y0 == doctest::Approx(60));
    CHECK((x0 + x1) / 2 == doctest::Approx(100));
    // Los campos muestran la colocación del proyecto
    CHECK(w.findChild<QDoubleSpinBox *>("girarGrados")->value() == doctest::Approx(90));
    w.findChild<QCheckBox *>("espejoX")->setChecked(true);
    CHECK(m->jobTransform().mirrorX);
    // Simular usa el programa colocado
    REQUIRE(w.simulationPage()->program());
    CHECK(w.simulationPage()->program()->maxX < 120);

    // Guardar y volver a abrir: vuelven los programas, el material y la colocación
    const QString path = tmp.path() + "/trabajo.adza";
    REQUIRE(w.saveProjectAs(path));
    MainWindow w2;
    w2.show();
    REQUIRE(w2.openProject(path));
    CHECK(w2.model()->isStandardMode());
    REQUIRE(w2.model()->gcodePrograms().size() == 1);
    CHECK(w2.model()->jobTransform() == m->jobTransform());
    REQUIRE(w2.standardJob());
    CHECK(w2.standardJob()->transformed);
    w2.model()->setModified(false);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.10.3: calibración del material en modo estándar: sondas según el material, bordes, mapa y correcciones")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 120;
    mat.height = 80;
    mat.thickness = 12;
    m->setMaterial(mat);
    QFile f(tmp.path() + "/hueco.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("G90 G21\nS9000 M3\nG0 X30 Y20\nG0 Z5\nG1 Z-2 F300\nG1 X90 F800\nG1 Y60\nG1 X30\nG1 Y20\nG0 Z15\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    // La placa de trabajo es el material: una cara (la superior), origen en su esquina
    const auto wb = m->workBoard();
    CHECK(wb.stockWidth == doctest::Approx(120));
    CHECK(wb.stockHeight == doctest::Approx(80));
    CHECK(wb.thickness == doctest::Approx(12));
    CHECK(w.findChild<QDoubleSpinBox *>("anchoBordes")->value() == doctest::Approx(120));
    CHECK(w.findChild<QDoubleSpinBox *>("altoBordes")->value() == doctest::Approx(80));

    // Madera: la sonda de continuidad no detecta nada, no se puede usar
    cal->selectProbe(0);
    popup::lastMessages().clear();
    CHECK_FALSE(cal->measureHeightMap());
    CHECK(popup::lastMessages().join("\n").contains("Elija una sonda"));
    cal->selectProbe(1);   // sonda 3D

    // Bordes del material: el real está desplazado y girado 0,5° (máquina simulada)
    REQUIRE(cal->measureEdges());
    const auto &ed = m->calibration().side(board::MachiningSide::Top).edges;
    REQUIRE(ed.measured);
    CHECK(ed.angleDeg == doctest::Approx(0.5).epsilon(0.02));

    // Mapa de alturas ajustado a lo que corta el programa, medido con la sonda 3D
    REQUIRE(cal->fitHeightMapToPcb());
    {
        const auto g = cal->heightMapGrid();
        CHECK(g.x0 > 25);
        CHECK(g.x1 < 95);
        CHECK(g.y0 > 15);
        CHECK(g.y1 < 65);
    }
    REQUIRE(cal->measureHeightMap());
    const auto &hm = m->calibration().side(board::MachiningSide::Top).heightMap;
    REQUIRE(hm.measured());
    CHECK(hm.maxZ() - hm.minZ() > 0.005);   // el material simulado no es plano

    // Dispositivo: el programa se envía con las correcciones (mapa y alineación de los bordes)
    cnc->setHeightMapEnabled(true);
    REQUIRE(cnc->loadProjectJob());
    const QString text = QString::fromStdString(cnc->sender()->file(0).text);
    CHECK(text.contains("ADZA CORRECCIONES APLICADAS"));

    // Metal: también vale la sonda de continuidad (el material conduce)
    mat.type = board::MaterialType::Metal;
    m->setMaterial(mat);
    cal->selectProbe(0);
    REQUIRE(cal->measureHeightMap());
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.10.4: simulación del modo estándar con la herramienta real de cada tramo y el material")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.width = 120;
    mat.height = 80;
    mat.thickness = 12;
    m->setMaterial(mat);
    // Dos herramientas en el mismo archivo: una ranura con la de 6 mm y otra con la de 2 mm
    QFile f(tmp.path() + "/dos.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("(T1  D=6 CR=0 - flat end mill)\n(T2  D=2 CR=0 - flat end mill)\nG90 G21\n"
            "T1 M6\nS9000 M3\nG0 X20 Y50\nG1 Z-1 F300\nG1 X100 F800\nG0 Z5\n"
            "T2 M6\nS9000 M3\nG0 X20 Y20\nG1 Z-1 F300\nG1 X100 F800\nG0 Z5\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    auto *sim = w.simulationPage();
    REQUIRE(sim->program());
    REQUIRE(w.standardJob());
    CHECK(w.standardJob()->job.files[0].toolsByLine.size() == 3);
    CHECK(w.findChild<QLabel *>("resumenGcode")->text().contains("Ø6"));
    auto *view = sim->findChild<SimulationView *>();
    REQUIRE(view);
    sim->seek(sim->totalTime());
    view->grab();
    const auto &hm = view->heightMap(board::MachiningSide::Top);
    // Ancho cortado en X = 60 alrededor de cada ranura
    auto widthAt = [&](double y0, double y1) {
        int cut = 0;
        const int i = static_cast<int>(60.0 / hm.cell());
        for (int j = 0; j < hm.ny(); ++j) {
            const double y = (j + 0.5) * hm.cell();
            if (y >= y0 && y <= y1 && hm.at(i, j) < -0.5)
                ++cut;
        }
        return cut * hm.cell();
    };
    CHECK(widthAt(40, 60) == doctest::Approx(6).epsilon(0.1));
    CHECK(widthAt(10, 30) == doctest::Approx(2).epsilon(0.2));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.10.6: relieve 3D de la simulación: sólido con huecos a su profundidad, mesa en lo atravesado y caras laterales")
{
    sim::HeightMap m;
    m.reset(60, 40, 10, 0.1);
    tools::Tool mill;
    mill.type = tools::ToolType::EndMill;
    mill.diameter = 6;
    for (double y = 14; y <= 26; y += 2)
        m.cut({15, y, -5}, {30, y, -5}, mill);      // hueco de 5 mm
    tools::Tool drill = mill;
    drill.diameter = 8;
    m.cut({45, 20, -11}, {45, 20, -11}, drill);      // agujero pasante
    QImage tex(m.nx(), m.ny(), QImage::Format_ARGB32_Premultiplied);
    tex.fill(qRgb(200, 160, 110));
    for (int j = 0; j < m.ny(); ++j)
        for (int i = 0; i < m.nx(); ++i)
            if (m.through(i, j))
                tex.setPixel(i, m.ny() - 1 - j, 0);   // como la textura de la vista
    OrbitCamera cam;
    cam.target = {30, 20, -2};
    cam.yawDeg = 0;
    cam.pitchDeg = 70;
    cam.distance = 120;
    ReliefRenderer r;
    ReliefRenderer::Params p;
    p.map = &m;
    p.colors = &tex;
    p.zScale = 1;
    const int W = 800, H = 600;
    r.render(p, cam, W, H);
    REQUIRE(r.depth().size() == static_cast<size_t>(W) * H);
    CHECK(r.gridX() > 50);
    auto pixel = [&](double x, double y, double z) {
        QPointF q;
        REQUIRE(cam.project({x, y, z}, W, H, q));
        return QPoint(static_cast<int>(q.x()), static_cast<int>(q.y()));
    };
    auto depthAt = [&](QPoint q) { return r.depth()[static_cast<size_t>(q.y()) * W + q.x()]; };
    // En el centro del hueco, la profundidad dibujada es la del fondo (Z −5), no la de la superficie
    auto viewDistance = [&](Vec3 q) {
        const Vec3 pos = cam.position();
        Vec3 f{cam.target.x - pos.x, cam.target.y - pos.y, cam.target.z - pos.z};
        const double l = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z);
        return ((q.x - pos.x) * f.x + (q.y - pos.y) * f.y + (q.z - pos.z) * f.z) / l;
    };
    const QPoint bottom = pixel(22.5, 20, -5), surface = pixel(22.5, 34, 0);
    REQUIRE(depthAt(bottom) > 0);
    REQUIRE(depthAt(surface) > 0);
    CHECK(1 / depthAt(bottom) == doctest::Approx(viewDistance({22.5, 20, -5})).epsilon(0.01));
    CHECK(1 / depthAt(bottom) > viewDistance({22.5, 20, 0}) + 3);
    CHECK(1 / depthAt(surface) == doctest::Approx(viewDistance({22.5, 34, 0})).epsilon(0.01));
    // En el agujero pasante se ve la mesa, al fondo de la pieza (no un hueco sin dibujar)
    const QPoint hole = pixel(45, 20, -10);
    REQUIRE(depthAt(hole) > 0);
    CHECK(1 / depthAt(hole) == doctest::Approx(viewDistance({45, 20, -10})).epsilon(0.01));
    const QRgb bedPx = r.image().pixel(hole);
    CHECK(qAlpha(bedPx) == 255);
    CHECK(std::abs(qBlue(bedPx) - qRed(bedPx)) < 40);   // gris azulado de la mesa, no negro
    CHECK(qGray(bedPx) > 40);
    // Sin huecos sin dibujar dentro de la pieza (paredes completas)
    int empty = 0;
    for (double x = 2; x < 58; x += 0.5)
        for (double y = 2; y < 38; y += 0.5) {
            QPointF q;
            if (cam.project({x, y, 0}, W, H, q) && q.x() >= 0 && q.y() >= 0 && q.x() < W && q.y() < H
                && qAlpha(r.image().pixel(q.toPoint())) == 0)
                ++empty;
        }
    CHECK(empty == 0);
    // Fuera de la pieza, nada
    CHECK(depthAt(QPoint(2, 2)) == 0);
    // Las paredes reciben menos luz que la superficie plana
    CHECK(qGray(r.image().pixel(surface)) > 0);
    // Cámara baja (por debajo de la superficie, por encima del fondo): se ve la cara lateral
    OrbitCamera low = cam;
    low.target = {30, 20, -5};
    low.pitchDeg = 2;
    REQUIRE(low.position().z < 0);
    REQUIRE(low.position().z > -10);
    r.render(p, low, W, H);
    int sideHits = 0;
    const Vec3 mids[] = {{30, 0, -5}, {60, 20, -5}, {30, 40, -5}, {0, 20, -5}};
    for (const auto &q : mids) {
        QPointF sp;
        if (!low.project(q, W, H, sp) || sp.x() < 0 || sp.y() < 0 || sp.x() >= W || sp.y() >= H)
            continue;
        const float d = r.depth()[static_cast<size_t>(sp.y()) * W + static_cast<int>(sp.x())];
        const Vec3 pos = low.position();
        const Vec3 f{low.target.x - pos.x, low.target.y - pos.y, low.target.z - pos.z};
        const double l = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z);
        const double dist = ((q.x - pos.x) * f.x + (q.y - pos.y) * f.y + (q.z - pos.z) * f.z) / l;
        if (d > 0 && std::fabs(1 / d - dist) < 0.02 * dist)
            ++sideHits;
    }
    CHECK(sideHits >= 1);
}

TEST_CASE("0.10.6: girar 90° un programa con arcos G18 y el material del Dispositivo como prisma translúcido")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.width = 120;
    mat.height = 80;
    mat.thickness = 12;
    m->setMaterial(mat);
    // Un arco en el plano XZ (como los de un redondeo de canto en Fusion)
    QFile f(tmp.path() + "/xz.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("G21 G90\nS9000 M3\nG0 X50 Y10 Z5\nG1 Z0 F300\nG18\nG2 X60 Z0 I5 K0 F600\nG17\nG0 Z5\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    REQUIRE(w.standardJob());
    CHECK(w.standardJob()->job.ok());
    // Simular usa el programa ya interpretado al preparar el trabajo (no lo vuelve a leer)
    CHECK(w.simulationPage()->program() == w.standardJob()->programs[0].get());
    // Girar 90° para alinear con otra cara: ya no es un error, el arco se escribe en tramos rectos
    w.findChild<QPushButton *>("girarIzquierda")->click();
    CHECK(m->jobTransform().rotationDeg == doctest::Approx(90));
    auto job = w.standardJob();
    REQUIRE(job);
    CHECK(job->job.ok());
    bool info = false;
    for (const auto &d : job->job.diagnostics) {
        CHECK(d.severity != Severity::Error);
        info |= d.message.find("tramos rectos") != std::string::npos;
    }
    CHECK(info);
    // El recorrido girado: el arco baja hasta Z −5 en Y = 50…60, con X = −10 fija
    const auto *prog = w.simulationPage()->program();
    REQUIRE(prog);
    double minZ = 0, maxDx = 0;
    for (const auto &mv : prog->moves)
        if (mv.kind == gcode::MoveKind::Feed && mv.to.z < -0.01) {
            minZ = std::min(minZ, mv.to.z);
            maxDx = std::max(maxDx, std::fabs(mv.to.x + 10));
        }
    CHECK(minZ == doctest::Approx(-5).epsilon(0.01));
    CHECK(maxDx < 1e-3);
    // Dispositivo: el material es solo un prisma translúcido (sin relieve ni arranque de material)
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    CHECK(cnc->loadProjectJob());
    auto *view = cnc->findChild<SimulationView *>("visualizadorCnc");
    REQUIRE(view);
    CHECK(view->simpleStock());
    CHECK_FALSE(view->materialRemoval());
    view->setMode(SimulationView::Mode::ThreeD);
    view->setCameraAngles(-60, 35);
    view->fit();
    const QImage img = view->grab().toImage();
    // Se ve el fondo a través del material (color medio de una zona sin marcas de calibración)
    QPointF c;
    REQUIRE(view->camera().project({25, 55, 0}, view->width(), view->height(), c));
    auto patch = [&](const QImage &im) {
        int r = 0, g = 0, b = 0, n = 0;
        for (int dy = -4; dy <= 4; ++dy)
            for (int dx = -4; dx <= 4; ++dx) {
                const QColor q = im.pixelColor(c.toPoint() + QPoint(dx, dy));
                r += q.red(), g += q.green(), b += q.blue(), ++n;
            }
        return QColor(r / n, g / n, b / n);
    };
    const QColor px = patch(img);
    const QColor bg = theme::viewportBackground();
    auto dist = [](QColor a, QColor b) {
        return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
    };
    // Con el material completo (opaco) la misma zona queda mucho más lejos del color del fondo
    view->setSimpleStock(false);
    const QColor opaque = patch(view->grab().toImage());
    view->setSimpleStock(true);
    CHECK(dist(px, bg) > 0);
    CHECK(dist(px, bg) < 0.6 * dist(opaque, bg));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.10.6: Preparar: arrastrar y hacer zoom con un G-code grande no dibuja en el hilo de la interfaz")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    board::WorkMaterial mat;
    mat.width = 200;
    mat.height = 150;
    mat.thickness = 18;
    w.model()->setMaterial(mat);
    // 40 000 tramos cortos en zigzag
    std::string g = "G21 G90\nG0 X10 Y10 Z1\nG1 Z-1 F900\n";
    for (int i = 0; i < 40000; ++i) {
        const int row = i / 400, col = i % 400;
        const double x = 10 + (row % 2 ? 399 - col : col) * 0.4;
        g += "G1 X" + std::to_string(x) + " Y" + std::to_string(10 + row * 1.2 + (col % 2) * 0.3) + "\n";
    }
    g += "G0 Z5\nM30\n";
    QFile f(tmp.path() + "/grande.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(g.c_str());
    f.close();
    w.importGcode({f.fileName()});
    w.showTab(MainWindow::TabPrepare);
    auto *viewer = w.viewer();
    viewer->grab();
    const int sync0 = viewer->standardRenders(false);
    CHECK(sync0 >= 1);   // la primera vez, en el acto
    const QImage before = viewer->grab().toImage();
    CHECK(viewer->standardRenders(false) == sync0);   // sin cambios: la imagen guardada
    // Rueda del ratón: se pinta la imagen anterior escalada y la nueva se dibuja en otro hilo
    const QPointF c(viewer->width() / 2.0, viewer->height() / 2.0);
    QWheelEvent wheel(c, viewer->mapToGlobal(c), QPoint(), QPoint(0, 360), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                      false);
    QApplication::sendEvent(viewer, &wheel);
    viewer->grab();
    CHECK(viewer->standardRenders(false) == sync0);
    // Arrastrar con el botón central, varias veces seguidas
    QMouseEvent press(QEvent::MouseButtonPress, c, viewer->mapToGlobal(c), Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
    QApplication::sendEvent(viewer, &press);
    for (int k = 1; k <= 5; ++k) {
        const QPointF q = c + QPointF(15 * k, 8 * k);
        QMouseEvent move(QEvent::MouseMove, q, viewer->mapToGlobal(q), Qt::NoButton, Qt::MiddleButton, Qt::NoModifier);
        QApplication::sendEvent(viewer, &move);
        viewer->grab();
    }
    QMouseEvent release(QEvent::MouseButtonRelease, c, viewer->mapToGlobal(c), Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(viewer, &release);
    CHECK(viewer->standardRenders(false) == sync0);
    // El dibujo en segundo plano termina y queda la imagen nítida de la vista final
    REQUIRE(QTest_wait([&] {
        QApplication::processEvents();
        return !viewer->standardRenderRunning() && viewer->standardRenders(true) >= 1;
    }));
    QApplication::processEvents();
    const QImage after = viewer->grab().toImage();
    CHECK(viewer->standardRenders(false) == sync0);
    CHECK(after != before);
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

namespace {
/// Programa de prueba lleno de arcos pequeños (filas cada 1,5 mm con un semicírculo de
/// 0,75 mm cada 7,5 mm) que cubre el material de 300 × 200 mm: unos 126 000 tramos una vez
/// interpretado, como «hembra v3.nc».
QString writeArcsProgram(const QString &dir)
{
    std::string g = "G21 G90\nG0 X0 Y0 Z1\nG1 Z-0.5 F900\n";
    char buf[96];
    for (int row = 0; row <= 133; ++row) {
        const double y = row * 1.5;
        const bool fwd = row % 2 == 0;
        std::snprintf(buf, sizeof buf, "G1 X%.3f Y%.3f\n", fwd ? 0.0 : 300.0, y);
        g += buf;
        for (int k = 0; k < 40; ++k) {
            const double x0 = fwd ? k * 7.5 : 300 - k * 7.5;
            const double d = fwd ? 1.5 : -1.5;
            std::snprintf(buf, sizeof buf, "G%d X%.3f Y%.3f R0.75\nG1 X%.3f\n", k % 2 ? 3 : 2, x0 + d, y, x0 + 5 * d);
            g += buf;
        }
    }
    g += "G0 Z5\nM30\n";
    QFile f(dir + "/arcos.nc");
    if (f.open(QIODevice::WriteOnly))
        f.write(g.c_str());
    return f.fileName();
}

/// ¿Hay trazo de avance (azul claro) en cada bloque de `block` px de la imagen?
int emptyBlocks(const QImage &img, int block)
{
    int empty = 0;
    for (int by = 0; by + block <= img.height(); by += block)
        for (int bx = 0; bx + block <= img.width(); bx += block) {
            bool hit = false;
            for (int y = by; y < by + block && !hit; ++y)
                for (int x = bx; x < bx + block && !hit; ++x) {
                    const QColor c = img.pixelColor(x, y);
                    hit = c.blue() > 190 && c.green() > 140 && c.red() < 150;
                }
            empty += !hit;
        }
    return empty;
}

void spinFor(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
}
} // namespace

TEST_CASE("0.10.7: Preparar: caché con margen, franja al instante al salir de ella, renders cancelados y zoom del menú")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    board::WorkMaterial mat;
    mat.width = 300;
    mat.height = 200;
    mat.thickness = 18;
    w.model()->setMaterial(mat);
    const QString arcs = writeArcsProgram(tmp.path());
    {
        QFile f(arcs);
        REQUIRE(f.open(QIODevice::ReadOnly));
        const auto prog = gcode::parseProgram(f.readAll().toStdString(), gcode::MotionLimits{});
        MESSAGE("programa de prueba: " << f.size() / 1024 << " KB, " << prog.moves.size() << " tramos");
        CHECK(prog.moves.size() > 110000);
    }
    w.importGcode({arcs});
    w.showTab(MainWindow::TabPrepare);
    auto *viewer = w.viewer();
    // Encuadre centrado en todo el visor (sin descontar el navegador flotante): las cuentas de
    // los arrastres de abajo suponen que el programa sobra por los cuatro lados
    viewer->setFitInsets(QMargins());
    viewer->fitToContent();
    viewer->grab();
    MESSAGE("primer dibujo en el acto (solo lo visible): " << viewer->standardDragStats().lastSyncMs << " ms");
    REQUIRE(QTest_wait([&] { QApplication::processEvents(); return !viewer->standardRenderRunning(); }));
    QApplication::processEvents();
    MESSAGE("vista + margen en otro hilo: " << viewer->standardDragStats().lastBackgroundMs << " ms");
    const int sync0 = viewer->standardRenders(false);
    CHECK(sync0 >= 1);
    // (e) El zoom del menú Ver (y de las teclas) va por el camino rápido, como la rueda; (d) al
    // cambiar otra vez de escala, el dibujo anterior se cancela
    viewer->resetStandardDragStats();
    viewer->zoomBy(2.0);
    viewer->grab();
    viewer->zoomBy(2.0);
    viewer->grab();
    CHECK(viewer->standardRenders(false) == sync0);
    CHECK(viewer->standardDragStats().canceled >= 1);
    REQUIRE(QTest_wait([&] { QApplication::processEvents(); return !viewer->standardRenderRunning(); }));
    QApplication::processEvents();
    viewer->grab();
    REQUIRE(QTest_wait([&] { QApplication::processEvents(); return !viewer->standardRenderRunning(); }));
    QApplication::processEvents();
    CHECK(viewer->standardDragStats().cachedFraction == doctest::Approx(1.0));
    // La vista queda dentro del programa: cada bloque de 64 px tiene trazo
    const QImage still = viewer->grab().toImage();
    CHECK(emptyBlocks(still, 64) == 0);
    // (a) Arrastre dentro del margen: lo que entra ya está en la caché, sin franja
    viewer->resetStandardDragStats();
    const QPointF c(viewer->width() / 2.0, viewer->height() / 2.0);
    QMouseEvent press(QEvent::MouseButtonPress, c, viewer->mapToGlobal(c), Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
    QApplication::sendEvent(viewer, &press);
    QPointF q = c;
    auto moveBy = [&](QPointF d) {
        q += d;
        QMouseEvent move(QEvent::MouseMove, q, viewer->mapToGlobal(q), Qt::NoButton, Qt::MiddleButton, Qt::NoModifier);
        QApplication::sendEvent(viewer, &move);
        return viewer->grab().toImage();
    };
    for (int k = 0; k < 5; ++k) {
        const QImage f = moveBy(QPointF(30, 0));
        CHECK(emptyBlocks(f, 64) == 0);
    }
    CHECK(viewer->standardDragStats().strips == 0);
    CHECK(viewer->standardRenders(false) == sync0);
    // (b) Arrastre largo y rápido (sin dar tiempo al otro hilo): la vista sale de la caché y la
    // franja nueva se dibuja al instante; ningún fotograma con una zona vacía
    int worstEmpty = 0;
    for (int k = 0; k < 8; ++k) {
        const QImage f = moveBy(QPointF(110, 0));
        worstEmpty = std::max(worstEmpty, emptyBlocks(f, 64));
        CHECK(viewer->standardDragStats().uncovered == 0);
    }
    CHECK(worstEmpty == 0);
    const auto st = viewer->standardDragStats();
    CHECK(st.strips >= 1);
    MESSAGE("franjas: " << st.strips << ", última " << st.lastStripMs << " ms, máx. " << st.maxStripMs
                        << " ms, cancelados " << st.canceled << "; en el acto " << st.lastSyncMs
                        << " ms; en otro hilo (vista + margen) " << st.lastBackgroundMs << " ms");
    CHECK(st.maxStripMs < 16.0);
    CHECK(viewer->standardRenders(false) == sync0);
    // Al soltar, llega la imagen nítida con su margen y deja de hacer falta la franja
    QMouseEvent release(QEvent::MouseButtonRelease, q, viewer->mapToGlobal(q), Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(viewer, &release);
    REQUIRE(QTest_wait([&] { QApplication::processEvents(); return !viewer->standardRenderRunning(); }));
    QApplication::processEvents();
    MESSAGE("vista + margen en otro hilo, ampliado ×4: " << viewer->standardDragStats().lastBackgroundMs << " ms");
    viewer->resetStandardDragStats();
    const QImage settled = viewer->grab().toImage();
    CHECK(viewer->standardDragStats().strips == 0);
    CHECK(viewer->standardDragStats().cachedFraction == doctest::Approx(1.0));
    CHECK(emptyBlocks(settled, 64) == 0);
    // Arrastre a ritmo de pantalla (16 ms entre fotogramas): la caché casi siempre basta
    viewer->resetStandardDragStats();
    QMouseEvent press2(QEvent::MouseButtonPress, q, viewer->mapToGlobal(q), Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
    QApplication::sendEvent(viewer, &press2);
    worstEmpty = 0;
    for (int k = 0; k < 40; ++k) {
        const QImage f = moveBy(QPointF(-20, -4));
        worstEmpty = std::max(worstEmpty, emptyBlocks(f, 64));
        spinFor(16);
    }
    CHECK(worstEmpty == 0);
    MESSAGE("a 60 Hz: franjas " << viewer->standardDragStats().strips << ", máx. " << viewer->standardDragStats().maxStripMs
                                << " ms");
    CHECK(viewer->standardDragStats().maxStripMs < 16.0);
    QMouseEvent release2(QEvent::MouseButtonRelease, q, viewer->mapToGlobal(q), Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(viewer, &release2);
    CHECK(viewer->standardRenders(false) == sync0);
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.10.8: máquina simulada en el tiempo: avanza a su F por el factor y da las posiciones intermedias")
{
    SimulatedMachineLink::setForceInstant(false);
    SimulatedMachineLink link;
    link.setTimeFactor(5);                  // ×5: G1 de 10 mm a F600 = 1 s → 200 ms
    link.setRapidRates(1000, 300);
    QString reply;
    REQUIRE(link.sendSync("G90 G0 Z5", &reply));   // por encima de la placa simulada
    const double x0 = link.workPosition().x();
    int moves = 0;
    QObject::connect(&link, &MachineLink::positionChanged, [&] { ++moves; });
    double midX = -1e9;
    QString midStatus, midState;
    bool midIdle = true;
    QTimer::singleShot(90, [&] {
        midX = link.workPosition().x();
        midIdle = link.isIdle();
        midState = link.stateText();
        QObject::connect(&link, &MachineLink::response, [&](const QString &l, const QString &r, bool) {
            if (l == "?")
                midStatus = r;
        });
        link.send("?");
    });
    QElapsedTimer t;
    t.start();
    REQUIRE(link.sendSync(QStringLiteral("G1 X%1 F600").arg(x0 + 10), &reply));
    const double ms = t.elapsed();
    CHECK(ms > 150);
    CHECK(ms < 600);
    CHECK(link.lastMotionMs() == doctest::Approx(200).epsilon(0.25));
    CHECK(moves >= 5);   // el visualizador recibe las posiciones intermedias
    CHECK(midX > x0 + 1);
    CHECK(midX < x0 + 9);
    CHECK_FALSE(midIdle);
    CHECK(midState == "En movimiento");
    CHECK(midStatus.startsWith("<Run|MPos:"));
    CHECK(link.workPosition().x() == doctest::Approx(x0 + 10).epsilon(1e-4));
    CHECK(link.isIdle());
    // G0 a la velocidad máxima (el eje más lento manda) y G38.3 a la suya
    REQUIRE(link.sendSync(QStringLiteral("G0 X%1").arg(x0), &reply));
    CHECK(link.lastMotionMs() == doctest::Approx(10.0 / 1000 * 60000 / 5).epsilon(0.3));
    REQUIRE(link.sendSync("G91 G38.3 Z-2 F120", &reply));
    CHECK(link.lastMotionMs() == doctest::Approx(2.0 / 120 * 60000 / 5).epsilon(0.25));
    link.sendSync("G90", &reply);
    // Detener en mitad de un movimiento: se queda donde estaba
    QTimer::singleShot(60, [&] { link.stopMotion(); });
    CHECK_FALSE(link.sendSync(QStringLiteral("G1 X%1 F600").arg(x0 + 10), &reply));
    CHECK(reply.contains("detenido"));
    CHECK(link.workPosition().x() > x0 + 0.5);
    CHECK(link.workPosition().x() < x0 + 9);
    // Con el factor 0 (y en las pruebas), al instante
    link.setTimeFactor(0);
    t.restart();
    REQUIRE(link.sendSync(QStringLiteral("G1 X%1 F10").arg(x0 + 20), &reply));
    CHECK(t.elapsed() < 50);
    SimulatedMachineLink::setForceInstant(true);
    CHECK(link.timeFactor() == 0);
}

TEST_CASE("0.10.8: bordes de un material grande: sin choque, rastro y puntos de la sonda, registro y vista en el fallo")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 300;
    mat.height = 200;
    mat.thickness = 18;
    m->setMaterial(mat);
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);   // sonda 3D
    // Como en el error del usuario: puntos a 15 mm de las esquinas (hoy, por defecto, 5 mm)
    w.findChild<QDoubleSpinBox *>("distanciaEsquinas")->setValue(15);
    // La retirada automática ya cubre el radio + la desviación + 2 mm
    auto *retreat = w.findChild<QDoubleSpinBox *>("retiradaCanto");
    REQUIRE(retreat);
    CHECK(retreat->value() == 0);   // automática
    CHECK(cal->edgeRetreatNeeded() == doctest::Approx(7.72));   // 1 + 270·tan 1° + 2 = 7,713 → 7,72
    CHECK(w.findChild<QLabel *>("infoRetiradaCanto")->text().contains(QRegularExpression("7[.,]72")));
    // El caso del error: material de 300 × 200 × 18 girado 0,5° en la máquina simulada
    REQUIRE(cal->measureEdges());
    const auto &ed = m->calibration().side(board::MachiningSide::Top).edges;
    REQUIRE(ed.measured);
    CHECK(ed.angleDeg == doctest::Approx(0.5).epsilon(0.02));
    const QString log = cal->routineLog();
    CHECK(log.contains("Borde superior: punto 3 de 3 · G91"));
    CHECK(log.contains("G38.3"));
    CHECK(log.contains("[PRB:"));
    CHECK_FALSE(log.contains("choque"));
    const auto &tr = cal->probeTrace();
    REQUIRE(tr.points.size() == 6);
    for (const auto &p : tr.points)
        CHECK(p.state == calib::PointState::Measured);
    CHECK(tr.trail.size() > 10);
    CHECK_FALSE(tr.failed);
    // Retirada puesta a mano por debajo del mínimo: aviso antes de empezar y se usa el mínimo
    retreat->setValue(1.0);
    CHECK(w.findChild<QLabel *>("infoRetiradaCanto")->text().contains("menor que el mínimo"));
    popup::lastMessages().clear();
    REQUIRE(cal->measureEdges());
    CHECK(popup::lastMessages().join("\n").contains(QRegularExpression("hacen falta al menos 7[.,]72 mm")));
    CHECK(retreat->value() == doctest::Approx(cal->edgeRetreatNeeded()));
    // Pieza más girada de lo previsto: la bajada vigilada toca, se detiene sin choque, el punto
    // queda en naranja y la vista en la posición del fallo
    {
        auto *sim = cal->simulatedMachine();
        REQUIRE(sim);
        auto world = sim->cnc().world();
        world.angleDeg = 3.0;
        sim->setWorld(world);
    }
    int failedSignals = 0;
    QObject::connect(cal, &CalibrationPage::failureAt, [&] { ++failedSignals; });
    popup::lastMessages().clear();
    CHECK_FALSE(cal->measureEdges());
    CHECK(failedSignals == 1);
    CHECK_FALSE(cal->simulatedMachine()->inAlarm());
    const QString msg = popup::lastMessages().join("\n");
    INFO(msg.toStdString());
    CHECK(msg.contains("Borde superior, punto "));
    CHECK(msg.contains("bajo la superficie"));
    const auto &tf = cal->probeTrace();
    CHECK(tf.failed);
    bool orange = false;
    for (const auto &p : tf.points)
        orange = orange || p.state == calib::PointState::Failed;
    CHECK(orange);
    bool pendingLeft = false;
    for (const auto &p : tf.points)
        pendingLeft = pendingLeft || p.state == calib::PointState::Pending;
    CHECK(pendingLeft);   // los que no llegó a medir siguen en rojo
    const QVector3D here = cal->link()->workPosition();
    CHECK(tf.failAt.x() == doctest::Approx(here.x()));
    auto *view = cnc->findChild<SimulationView *>("visualizadorCnc");
    REQUIRE(view);
    QPointF sp;
    REQUIRE(view->toScreen(here.x(), here.y(), 0, sp));
    CHECK(std::abs(sp.x() - view->width() / 2.0) < 2);
    CHECK(std::abs(sp.y() - view->height() / 2.0) < 2);
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.10.8: el mapa de alturas y el Z-probe se ven moverse con la máquina simulada en el tiempo")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 60;
    mat.height = 40;
    mat.thickness = 10;
    m->setMaterial(mat);
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    REQUIRE(speed);
    speed->setCurrentIndex(speed->findData(20));
    auto *sim = cal->simulatedMachine();
    CHECK(sim->timeFactor() == 0);   // en las pruebas, siempre al instante…
    SimulatedMachineLink::setForceInstant(false);
    CHECK(sim->timeFactor() == 20);   // …salvo aquí: el factor de «Simulación» de Dispositivo
    auto *view = cnc->findChild<SimulationView *>("visualizadorCnc");
    std::vector<double> seenX;
    auto conn = QObject::connect(sim, &MachineLink::positionChanged,
                                 [&] { seenX.push_back(view->livePosition().x * 1000 + view->livePosition().z); });
    calib::GridSpec g = cal->heightMapGrid();
    g.x0 = 10, g.x1 = 50, g.y0 = 10, g.y1 = 30, g.nx = 3, g.ny = 2;
    cal->setHeightMapGrid(g);
    REQUIRE(cal->measureHeightMap());
    SimulatedMachineLink::setForceInstant(true);
    QObject::disconnect(conn);
    // Posiciones intermedias: muchas más que las órdenes, y distintas
    const auto &tr = cal->probeTrace();
    CHECK(seenX.size() > 20);
    std::sort(seenX.begin(), seenX.end());
    CHECK(std::unique(seenX.begin(), seenX.end(), [](double a, double b) { return std::abs(a - b) < 1e-3; }) - seenX.begin()
          > 20);
    REQUIRE(tr.points.size() == 6);
    for (const auto &p : tr.points)
        CHECK(p.state == calib::PointState::Measured);
    CHECK(tr.trail.size() > 6);
    CHECK(cal->routineLog().contains("Punto 6 de 6 · "));
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

namespace {
/// Clic sin arrastrar en la vista (izquierdo o derecho).
void clickView(QWidget *view, QPointF at, Qt::MouseButton b)
{
    QMouseEvent press(QEvent::MouseButtonPress, at, view->mapToGlobal(at), b, b, Qt::NoModifier);
    QApplication::sendEvent(view, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, view->mapToGlobal(at), b, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(view, &release);
}
} // namespace

TEST_CASE("0.10.9: vista previa de los puntos: clic para desactivar o reactivar, reglas, cortes y se guarda en el proyecto")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 120;
    mat.height = 80;
    mat.thickness = 12;
    m->setMaterial(mat);
    // Una ranura a lo largo de Y = 40 (fresa de 3,175 mm)
    QFile f(tmp.path() + "/ranura.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("G90 G21\nS9000 M3\nG0 X5 Y40\nG0 Z5\nG1 Z-2 F300\nG1 X115 F800\nG0 Z15\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    calib::GridSpec g = cal->heightMapGrid();
    g.x0 = 10, g.x1 = 110, g.y0 = 10, g.y1 = 70, g.nx = 5, g.ny = 5;   // la fila j = 2 cae en Y = 40
    cal->setHeightMapGrid(g);
    auto *view = cnc->findChild<SimulationView *>("visualizadorCnc");
    REQUIRE(view);
    auto *box = cal->findChild<QFrame *>("vistaPreviaPuntos");
    REQUIRE(box);
    CHECK(box->isHidden());
    // «Medir el mapa» abre la vista previa (no mide todavía)
    cal->findChild<QPushButton *>("medirMapa")->click();
    REQUIRE(cal->previewKind() == CalibrationPage::PreviewKind::HeightMap);
    CHECK_FALSE(box->isHidden());
    CHECK_FALSE(m->calibration().side(board::MachiningSide::Top).heightMap.measured());
    auto *count = cal->findChild<QLabel *>("puntosActivos");
    CHECK(count->text().contains("25 de 25 activos"));
    // Ninguno se desactiva solo (tampoco las esquinas ni los que caen en la ranura)
    for (char c : cal->previewMask())
        CHECK(c == 1);
    // Clic izquierdo sobre un punto: inactivo; clic derecho: activo otra vez
    const auto pts = cal->previewPoints();
    QPointF s0;
    REQUIRE(view->toScreen(pts[6].x, pts[6].y, 0, s0));
    clickView(view, s0 + QPointF(3, -2), Qt::LeftButton);
    CHECK(cal->previewMask()[6] == 0);
    CHECK(count->text().contains("24 de 25 activos"));
    clickView(view, s0, Qt::RightButton);
    CHECK(cal->previewMask()[6] == 1);
    // Lejos de cualquier punto, el clic no cambia nada
    clickView(view, QPointF(3, 3), Qt::LeftButton);
    CHECK(count->text().contains("25 de 25 activos"));
    // En 3D, de los que quedan bajo el cursor, el más cercano a la cámara
    {
        const auto before = cal->previewMask();
        const bool picked = cal->previewClick(
            QPointF(100, 100), false,
            [](double, double, double, QPointF &o) {
                o = QPointF(100, 100);   // todos bajo el cursor
                return true;
            },
            [&](double x, double y, double) { return std::hypot(x - pts[18].x, y - pts[18].y) + 50; });
        CHECK(picked);
        const auto after = cal->previewMask();
        CHECK(after[18] == 0);
        CHECK(std::count(after.begin(), after.end(), 0) == 1);
        cal->setPreviewPointActive(18, true);
        CHECK(cal->previewMask() == before);
    }
    // «Desactivar los que caen en cortes»: solo al pulsarlo, la fila de la ranura (radio de la
    // fresa 1,59 + el de la sonda 1)
    cal->findChild<QPushButton *>("desactivarEnCortes")->click();
    {
        const auto mk = cal->previewMask();
        for (int j = 0; j < 5; ++j)
            for (int i = 0; i < 5; ++i)
                CHECK(mk[static_cast<size_t>(j * 5 + i)] == (j == 2 ? 0 : 1));
    }
    CHECK(count->text().contains("20 de 25 activos"));
    // Reglas: con todos menos dos en línea desactivados no se puede enviar, y dice por qué
    {
        std::vector<char> bad(25, 0);
        bad[0] = bad[1] = bad[2] = 1;   // tres en la misma fila
        for (int k = 0; k < 25; ++k)
            cal->setPreviewPointActive(k, bad[static_cast<size_t>(k)] != 0);
        auto *send = cal->findChild<QPushButton *>("enviarPuntos");
        CHECK_FALSE(send->isEnabled());
        CHECK(cal->findChild<QLabel *>("motivoPuntos")->text().contains("en línea"));
        popup::lastMessages().clear();
        CHECK_FALSE(cal->sendPreview());
        CHECK(popup::lastMessages().join("\n").contains("en línea"));
        // Otra vez: todos menos la fila de la ranura
        cal->findChild<QPushButton *>("activarTodos")->click();
        cal->findChild<QPushButton *>("desactivarEnCortes")->click();
        CHECK(send->isEnabled());
    }
    // «Enviar»: se miden solo los activos y el mapa sale de su triangulación
    REQUIRE(cal->sendPreview());
    CHECK(box->isHidden());
    const auto &hm = m->calibration().side(board::MachiningSide::Top).heightMap;
    REQUIRE(hm.measured());
    CHECK(hm.scattered());
    CHECK(cal->routineLog().contains("Punto 20 de 20"));
    CHECK_FALSE(cal->routineLog().contains("Punto 21"));
    // La selección y los puntos activos del mapa se guardan con el proyecto
    const QString path = tmp.path() + "/seleccion.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    const auto &ls = loaded.calibration.side(board::MachiningSide::Top);
    CHECK(ls.heightSelection.a == 5);
    CHECK(ls.heightSelection.off == std::vector<int>{10, 11, 12, 13, 14});
    CHECK(ls.heightMap.scattered());
    CHECK(ls.heightMap.interpolate(60, 40) == doctest::Approx(hm.interpolate(60, 40)));

    // Bordes: 3 puntos por borde, por todo el borde (cerca de las esquinas también)
    cal->previewEdges();
    REQUIRE(cal->previewKind() == CalibrationPage::PreviewKind::Edges);
    const auto ep = cal->previewPoints();
    REQUIRE(ep.size() == 6);
    CHECK(ep[0].x == doctest::Approx(5));   // a 5 mm de la esquina (antes 15 mm y sin elegir)
    // Dos del borde superior fuera: bloqueado
    cal->setPreviewPointActive(0, false);
    cal->setPreviewPointActive(1, false);
    CHECK(cal->findChild<QLabel *>("motivoPuntos")->text().contains("superior tiene 1"));
    CHECK_FALSE(cal->findChild<QPushButton *>("enviarPuntos")->isEnabled());
    cal->setPreviewPointActive(1, true);
    cal->setPreviewPointActive(5, false);
    REQUIRE(cal->sendPreview());
    const auto &ed = m->calibration().side(board::MachiningSide::Top).edges;
    REQUIRE(ed.measured);
    CHECK(ed.top.size() == 2);
    CHECK(ed.right.size() == 2);
    CHECK(m->calibration().side(board::MachiningSide::Top).edgeSelection.off == std::vector<int>{0, 5});
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.10.10: «Extender mapa»: límite, zona rayada, aviso si el programa corta en ella y se guarda")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 120;
    mat.height = 80;
    mat.thickness = 12;
    m->setMaterial(mat);
    QFile f(tmp.path() + "/marco.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("G90 G21\nS9000 M3\nG0 X30 Y20\nG0 Z5\nG1 Z-1 F300\nG1 X90 F800\nG1 Y60\nG1 X30\nG1 Y20\nG0 Z15\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    // El mapa mide 5 mm por dentro del marco que corta el programa
    calib::GridSpec g = cal->heightMapGrid();
    g.x0 = 35, g.x1 = 85, g.y0 = 25, g.y1 = 55, g.nx = 5, g.ny = 4;
    cal->setHeightMapGrid(g);
    auto *ext = cal->findChild<QDoubleSpinBox *>("extenderMapa");
    REQUIRE(ext);
    CHECK(ext->value() == 0);   // por defecto, sin extender
    REQUIRE(cal->measureHeightMap());
    const auto &hm = m->calibration().side(board::MachiningSide::Top).heightMap;
    REQUIRE(hm.measured());
    CHECK(hm.extend == 0);
    CHECK(hm.maxExtension() == doctest::Approx(7.5));   // 25 % de 30 mm
    cnc->setHeightMapEnabled(true);
    machine::MachineProfile prof = machine::genmitsu3020ProMaxV2();
    auto notices = [&] {
        QStringList t;
        for (const auto &n : calibrationNotices(buildGcode(*m, prof, "x"), *m))
            t << QString::fromStdString(n.title);
        return t.join("\n");
    };
    CHECK(notices().contains("no cubre"));
    CHECK_FALSE(notices().contains("zona extrapolada"));
    auto *view = cnc->findChild<SimulationView *>("visualizadorCnc");
    const QImage before = view->grab().toImage();
    // Extender 7,2 mm (las esquinas del marco quedan a 7,07 mm de las de lo medido): el marco cae
    // en la zona extrapolada → aviso propio, sin bloquear
    ext->setValue(7.2);
    CHECK(hm.extend == doctest::Approx(7.2));
    CHECK(hm.inExtrapolated(30, 20));
    CHECK(hm.inExtrapolated(30, 40));
    const QString n6 = notices();
    INFO(n6.toStdString());
    CHECK(n6.contains("zona extrapolada"));
    CHECK_FALSE(n6.contains("no cubre"));
    CHECK(cal->findChild<QLabel *>("infoExtenderMapa")->text().contains("rayada"));
    QApplication::processEvents();
    const QImage after = view->grab().toImage();
    CHECK(before != after);   // la zona rayada se ve
    // Más de lo permitido: se limita a 7,5 mm y se dice
    ext->setValue(15);
    CHECK(hm.effectiveExtension() == doctest::Approx(7.5));
    CHECK(cal->findChild<QLabel *>("infoExtenderMapa")->text().contains(QRegularExpression("Se limita a 7[.,]5 mm")));
    // Se puede enviar igual: los avisos no bloquean
    REQUIRE(cnc->loadProjectJob());
    // Se guarda con el proyecto
    const QString path = tmp.path() + "/extension.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.calibration.side(board::MachiningSide::Top).heightMap.extend == doctest::Approx(15));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

namespace {
/// Programa grande para las secciones: rejilla de 6 × 4 cuadrados de 24 mm en 450 × 280 mm.
QString writeBigBoardProgram(const QString &dir)
{
    std::string g = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
    char b[160];
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 6; ++i) {
            const double x = 20 + i * 72, y = 20 + j * 66;
            std::snprintf(b, sizeof b, "G0 X%.3f Y%.3f\nG1 Z-1 F300\nG1 X%.3f F900\nG1 Y%.3f\nG1 X%.3f\nG1 Y%.3f\nG0 Z5\n", x, y,
                          x + 24, y + 24, x, y);
            g += b;
        }
    g += "M5\nM30\n";
    QFile f(dir + "/placa_grande.nc");
    if (f.open(QIODevice::WriteOnly))
        f.write(g.c_str());
    return f.fileName();
}

void dragView(QWidget *v, QPointF from, QPointF to)
{
    QMouseEvent press(QEvent::MouseButtonPress, from, v->mapToGlobal(from), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(v, &press);
    for (int k = 1; k <= 4; ++k) {
        const QPointF q = from + (to - from) * (k / 4.0);
        QMouseEvent move(QEvent::MouseMove, q, v->mapToGlobal(q), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(v, &move);
    }
    QMouseEvent release(QEvent::MouseButtonRelease, to, v->mapToGlobal(to), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(v, &release);
}
} // namespace

TEST_CASE("0.10.12: Preparar: placa por secciones, rectángulos y fiduciales en el visor, hechas y sin sección")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 280;
    mat.thickness = 18;
    m->setMaterial(mat);
    w.importGcode({writeBigBoardProgram(tmp.path())});
    w.showTab(MainWindow::TabPrepare);
    auto *panel = w.sectionPanel();
    REQUIRE(panel);
    CHECK_FALSE(w.sectionsView());
    {
        // Los cuadrados (tramos rectos horizontales y verticales) se dibujan: en la 0.10.7, al partir las
        // trayectorias en trozos, los trozos rectos tenían una caja sin área y se descartaban
        w.viewer()->fitToContent();
        const QImage img = w.viewer()->grab().toImage();
        const QTransform t = w.viewer()->worldToScreen();
        int cyan = 0;
        const QRect sq = t.mapRect(QRectF(20, 20, 24, 24)).toAlignedRect().adjusted(-2, -2, 2, 2);
        for (int y = sq.top(); y <= sq.bottom(); ++y)
            for (int x = sq.left(); x <= sq.right(); ++x) {
                const QColor c = img.pixelColor(x, y);
                cyan += c.blue() > 190 && c.green() > 140 && c.red() < 150;
            }
        CHECK(cyan > 20);
        if (qEnvironmentVariableIsSet("ADZA_CAPTURAS"))
            img.save(qEnvironmentVariable("ADZA_CAPTURAS") + "/secciones_antes.png");
    }
    // Activar: secciones del recorrido menos 20 mm (280 × 180), la placa repartida y fiduciales sugeridos
    panel->setEnabledPlan(true);
    const auto &plan = m->sectionPlan();
    CHECK(plan.enabled);
    CHECK(plan.sectionW == doctest::Approx(280));
    CHECK(plan.sectionH == doctest::Approx(180));
    REQUIRE(plan.sections.size() == 4);
    CHECK(plan.sections[3].x0 == doctest::Approx(170));
    CHECK(plan.sections[3].y0 == doctest::Approx(100));
    REQUIRE(plan.fiducials.size() == 3);
    auto v = w.sectionsView();
    REQUIRE(v);
    CHECK(v->trajectories.size() == 24);
    CHECK(v->assignment.unplaceable.empty());
    CHECK_FALSE(hasErrors(v->planDiagnostics));
    CHECK(panel->findChild<QLabel *>("avisosSecciones")->text().contains("válido"));
    CHECK(panel->findChild<QLabel *>("resumenSecciones")->text().contains("24 trayectorias"));
    // La sección no puede ser mayor que el recorrido
    auto *secW = panel->findChild<QDoubleSpinBox *>("anchoSeccion");
    CHECK(secW->maximum() == doctest::Approx(300));
    // Arrastrar la sección 2 en el visor la mueve (y se recalcula el reparto)
    auto *viewer = w.viewer();
    viewer->fitToContent();
    const QTransform t = viewer->worldToScreen();
    const auto s1 = plan.sections[1];
    const QPointF in = t.map(QPointF(300, 20));   // solo en la sección 2 (la 1 llega hasta X 280)
    dragView(viewer, in, in + QPointF(-40, 0));
    CHECK(m->sectionPlan().sections[1].x0 < s1.x0 - 1);
    CHECK(panel->selectedSection() == 1);
    CHECK(viewer->selectedSection() == 1);
    // Arrastrar un fiducial
    const auto f0 = m->sectionPlan().fiducials[0];
    const QPointF fp = viewer->worldToScreen().map(QPointF(f0.x, f0.y));
    dragView(viewer, fp, fp + QPointF(0, 25));   // hacia abajo en pantalla = Y menor
    CHECK(m->sectionPlan().fiducials[0].y < f0.y - 1);
    CHECK(m->sectionPlan().fiducials[0].x == doctest::Approx(f0.x));
    // Colocar los tres con el cursor
    panel->findChild<QPushButton *>("colocarFiduciales")->click();
    REQUIRE(viewer->placingFiducials());
    const QPointF targets[3] = {{190, 120}, {260, 120}, {225, 175}};
    for (const auto &q : targets) {
        const QPointF sp = viewer->worldToScreen().map(q);
        QMouseEvent press(QEvent::MouseButtonPress, sp, viewer->mapToGlobal(sp), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(viewer, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, sp, viewer->mapToGlobal(sp), Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(viewer, &release);
    }
    CHECK_FALSE(viewer->placingFiducials());
    CHECK_FALSE(panel->findChild<QPushButton *>("colocarFiduciales")->isChecked());
    for (int i = 0; i < 3; ++i) {
        CHECK(m->sectionPlan().fiducials[static_cast<size_t>(i)].x == doctest::Approx(targets[i].x()).epsilon(0.01));
        CHECK(m->sectionPlan().fiducials[static_cast<size_t>(i)].y == doctest::Approx(targets[i].y()).epsilon(0.01));
    }
    // Hechas en gris: estado 1 en los movimientos de las trayectorias hechas
    {
        auto p = m->sectionPlan();
        p.done.assign(w.sectionsView()->assignment.pieces.size(), 0);
        p.done[0] = p.done[5] = 1;
        p.programKey = w.sectionsView()->programKey;
        m->setSectionPlan(p);
        const auto vv = w.sectionsView();
        CHECK(vv->assignment.doneCount == 2);
        const auto &tr0 = vv->trajectories[0];
        CHECK(vv->moveState[0][tr0.firstMove] == 1);
        CHECK(panel->findChild<QLabel *>("resumenSecciones")->text().contains("2 hechos"));
    }
    // Una sola sección pequeña: las que no caben, señaladas (violeta) con su aviso
    {
        auto p = m->sectionPlan();
        p.sections.resize(1);
        m->setSectionPlan(p);
        const auto vv = w.sectionsView();
        CHECK_FALSE(vv->assignment.unplaceable.empty());
        const auto &tr = vv->assignment.pieces[static_cast<size_t>(vv->assignment.unplaceable.front())];
        CHECK(vv->moveState[0][tr.firstMove] == 2);
        CHECK(panel->findChild<QLabel *>("avisosSecciones")->text().contains("fuera de todas las secciones"));
    }
    // Si cambia el programa, lo hecho ya no vale (aviso)
    {
        auto p = m->sectionPlan();
        p.programKey = "otro";
        m->setSectionPlan(p);
        CHECK_FALSE(w.sectionsView()->doneValid);
        CHECK(panel->findChild<QLabel *>("avisosSecciones")->text().contains("Los programas, las secciones o los fiduciales cambiaron"));
    }
    // Captura opcional para revisar el dibujo a ojo (ADZA_CAPTURAS=carpeta)
    if (qEnvironmentVariableIsSet("ADZA_CAPTURAS")) {
        auto p = m->sectionPlan();
        p.sections.clear();
        m->setSectionPlan(p);
        panel->tileSections();
        auto q = m->sectionPlan();
        q.done.assign(w.sectionsView()->assignment.pieces.size(), 0);
        q.done[0] = q.done[1] = 1;
        q.programKey = w.sectionsView()->programKey;
        q.sections[1].x0 += 60;
        m->setSectionPlan(q);
        panel->setSelectedSection(2);
        viewer->fitToContent();
        viewer->grab();
        QTest_wait([&] { QApplication::processEvents(); return !viewer->standardRenderRunning(); });
        QApplication::processEvents();
        w.grab().save(qEnvironmentVariable("ADZA_CAPTURAS") + "/secciones_preparar.png");
    }
    // Desactivar: el visor vuelve a los colores normales
    panel->setEnabledPlan(false);
    CHECK_FALSE(w.sectionsView());
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

namespace {
struct CutSeg {
    double ax, ay, bx, by;
};

/// Tramos dentro del material de las líneas 1…`upToLine` de un programa (0 = todas), llevados a la placa.
template <class F>
std::vector<CutSeg> cutSegments(const std::string &text, int upToLine, F toBoard)
{
    std::vector<CutSeg> out;
    const auto p = gcode::parseProgram(text, gcode::MotionLimits{});
    for (const auto &m : p.moves) {
        if (upToLine > 0 && m.line > upToLine)
            break;
        if (std::min(m.from.z, m.to.z) >= -1e-4)
            continue;
        double ax, ay, bx, by;
        toBoard(m.from.x, m.from.y, ax, ay);
        toBoard(m.to.x, m.to.y, bx, by);
        out.push_back({ax, ay, bx, by});
    }
    return out;
}

bool covers(const std::vector<CutSeg> &a, const std::vector<CutSeg> &b, double tol)
{
    for (const auto &x : a) {
        bool found = false;
        for (const auto &y : b)
            if (std::hypot(x.ax - y.ax, x.ay - y.ay) < tol && std::hypot(x.bx - y.bx, x.by - y.by) < tol) {
                found = true;
                break;
            }
        if (!found)
            return false;
    }
    return true;
}
} // namespace

TEST_CASE("0.11.0: Dispositivo: placa de 450 × 280 en 4 secciones con la máquina simulada; la unión de lo cortado es el programa")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 280;
    mat.thickness = 18;
    m->setMaterial(mat);
    w.importGcode({writeBigBoardProgram(tmp.path())});
    auto *panel = w.sectionPanel();
    panel->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.fiducials = {{212.0, 131.0}, {284.0, 131.0}, {248.0, 190.0}};   // entre los cuadrados
        m->setSectionPlan(p);
    }
    REQUIRE(m->sectionPlan().sections.size() == 4);
    REQUIRE_FALSE(hasErrors(w.sectionsView()->planDiagnostics));
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);   // sonda 3D
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    auto *sim = cal->simulatedMachine();
    REQUIRE(sim);
    // Sin medir: no se puede cortar ni taladrar
    CHECK_FALSE(cnc->loadSectionJob(0));
    CHECK_FALSE(cnc->loadFiducialDrillJob());
    // 1a. Primera colocación: bordes inferior e izquierdo
    REQUIRE(cal->measureFirstEdges());
    const auto fe = m->sectionPlan().firstEdges;
    REQUIRE(fe.measured);
    CHECK(fe.angleDeg == doctest::Approx(0.5).epsilon(0.03));
    // 1b. Taladrar los fiduciales: en la posición real de la placa
    REQUIRE(cnc->loadFiducialDrillJob());
    CHECK(cnc->sectionJob() == -2);
    {
        const auto drilled = cutSegments(cnc->sender()->file(0).text, 0, [&](double x, double y, double &u, double &v) {
            sim->cnc().machineToBoard(x + sim->cnc().wcoX(), y + sim->cnc().wcoY(), u, v);
        });
        REQUIRE(drilled.size() == 6);   // bajada y subida de cada agujero
        for (size_t i = 0; i < 3; ++i) {
            CHECK(drilled[2 * i].bx == doctest::Approx(m->sectionPlan().fiducials[i].x).epsilon(0.0002));
            CHECK(drilled[2 * i].by == doctest::Approx(m->sectionPlan().fiducials[i].y).epsilon(0.0002));
        }
    }
    REQUIRE(cnc->startJob());
    REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished; }, 30000));
    CHECK(m->sectionPlan().fiducialsDrilled);
    // Lo original (en la placa) y lo cortado en cada colocación (visto en la placa real)
    const auto job = w.standardJob();
    REQUIRE(job);
    const auto original = cutSegments(job->job.files[0].text, 0, [](double x, double y, double &u, double &v) { u = x, v = y; });
    std::vector<CutSeg> cut;
    auto toBoard = [&](double x, double y, double &u, double &v) {
        sim->cnc().machineToBoard(x + sim->cnc().wcoX(), y + sim->cnc().wcoY(), u, v);
    };
    for (int k = 0; k < 4; ++k) {
        INFO("sección ", k + 1);
        // 2a. Fiduciales de la sección (la máquina simulada coloca la placa girada y desplazada)
        REQUIRE(cal->measureSectionFiducials(k));
        const auto &fit = m->sectionPlan().sections[static_cast<size_t>(k)].fit;
        REQUIRE(fit.ok);
        CHECK(fit.maxResidual < 0.05);
        CHECK(cal->findChild<QLabel *>("ajusteSeccion")->text().contains(QStringLiteral("Sección %1").arg(k + 1)));
        // 2b. Cortar
        REQUIRE(cnc->loadSectionJob(k));
        CHECK(cnc->sectionJob() == k);
        if (k == 1) {
            // Interrumpido a mitad: se marcan hechas solo las trayectorias confirmadas enteras
            speed->setCurrentIndex(speed->findData(5));
            const int rows = static_cast<int>(cnc->sender()->rows().size());
            REQUIRE(cnc->startJob());
            REQUIRE(QTest_wait([&] { return cnc->sender()->sentRows() > rows / 2; }, 60000));
            cnc->stopJob();
            QTest_wait([&] { return !cnc->sender()->busy(); }, 10000);
            int lastDone = 0;
            for (const auto &r : cnc->sender()->rows())
                if (r.state == SenderRow::Done)
                    lastDone = std::max(lastDone, r.line);
            const auto part = cutSegments(cnc->sender()->file(0).text, lastDone, toBoard);
            cut.insert(cut.end(), part.begin(), part.end());
            const auto &pl = m->sectionPlan();
            const int doneNow = static_cast<int>(std::count(pl.done.begin(), pl.done.end(), 1));
            CHECK(doneNow > 0);
            CHECK_FALSE(pl.sections[1].cut);
            speed->setCurrentIndex(speed->findData(1000));
            // Se vuelve a cargar: solo lo que falta
            REQUIRE(cnc->loadSectionJob(1));
        }
        REQUIRE(cnc->startJob());
        REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished; }, 30000));
        for (int f = 0; f < cnc->sender()->fileCount(); ++f) {
            const auto c = cutSegments(cnc->sender()->file(f).text, 0, toBoard);
            cut.insert(cut.end(), c.begin(), c.end());
        }
        CHECK(m->sectionPlan().sections[static_cast<size_t>(k)].cut);
    }
    // Todo hecho; nada más por cortar
    const auto &pl = m->sectionPlan();
    CHECK(std::count(pl.done.begin(), pl.done.end(), 1) == static_cast<long>(w.sectionsView()->assignment.pieces.size()));
    CHECK_FALSE(cnc->loadSectionJob(3));
    // La unión de lo cortado (en la placa real) = el programa original, a menos de 0,02 mm
    CHECK(covers(original, cut, 0.02));   // todo lo del programa se cortó
    CHECK(covers(cut, original, 0.02));   // y nada fuera de él
    // En Preparar, todo en gris
    const auto v = w.sectionsView();
    for (const auto &st : v->moveState[0])
        CHECK((st == 0 || st == 1));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.1: el caso de la captura: programa de 306 mm en dos secciones de 280 se corta entero, en trozos")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 300;
    mat.height = 50;
    mat.thickness = 18;
    m->setMaterial(mat);
    QFile f(tmp.path() + "/tira.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n"
            "G0 X-3 Y6.6\nG1 Z-1 F200\nG1 X303 F800\nG0 Z5\n"
            "G0 X-3 Y25\nG1 Z-0.2 F200\nG1 X303 Z-1.5 F700\nG0 Z5\n"
            "G0 X-3 Y43.4\nG1 Z-0.8 F200\nG1 X260 F800\nG2 X276 Y43.4 I8 J0\nG1 X303\nG0 Z5\nM5\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    auto *panel = w.sectionPanel();
    panel->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {-10.0, 30.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -10, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{60.0, 15.8}, {200.0, 15.8}, {130.0, 34.2}};
        m->setSectionPlan(p);
    }
    CHECK(panel->findChild<QDoubleSpinBox *>("traslapeSecciones")->value() == doctest::Approx(0.5));
    const auto v = w.sectionsView();
    REQUIRE(v);
    CHECK(v->assignment.unplaceable.empty());
    CHECK(v->assignment.splitTrajectories.size() == 3);
    CHECK(v->assignment.pieces.size() == 6);
    const QString notes = panel->findChild<QLabel *>("avisosSecciones")->text();
    INFO(notes.toStdString());
    CHECK_FALSE(notes.contains("sale de la placa"));
    CHECK_FALSE(notes.contains("fuera de todas las secciones"));
    CHECK(panel->findChild<QLabel *>("resumenSecciones")->text().contains("3 trayectorias en 6 trozos (3 partidas"));
    // Nada en violeta
    for (const auto &st : v->moveState[0])
        CHECK(st != 2);
    // Cambiar el traslape rehace los trozos
    panel->findChild<QDoubleSpinBox *>("traslapeSecciones")->setValue(0);
    CHECK(m->sectionPlan().overlap == 0);
    CHECK(w.sectionsView()->assignment.pieces[1].overlapLength == 0);
    // Ningún aviso del panel bloquea: con solo dos fiduciales (un error del plan) la sección se carga igual
    auto *cnc = w.cncPage();
    {
        auto p = m->sectionPlan();
        p.fiducials.pop_back();
        for (auto &s : p.sections) {
            s.fit.ok = true;
            s.fit.t = calib::nominalPlacement(s);
        }
        m->setSectionPlan(p);
    }
    REQUIRE(hasErrors(w.sectionsView()->planDiagnostics));
    // (cero de trabajo de la máquina simulada donde la sección cabe en el recorrido)
    w.calibrationPage()->simulatedMachine()->cnc().setWorkOffset(5, 15, -49.96);
    REQUIRE(cnc->loadSectionJob(1));
    CHECK(cnc->sender()->fileCount() == 1);
    const std::string text = cnc->sender()->file(0).text;
    CHECK(text.find("seccion con 3 trozos") != std::string::npos);
    // La sección 2 (en X 30): sus trozos empiezan en el corte, en X 270 − r − 30 de trabajo
    const auto prog = gcode::parseProgram(text, gcode::MotionLimits{});
    REQUIRE(prog.ok());
    double minX = 1e9;
    for (const auto &mv : prog.moves)
        if (std::min(mv.from.z, mv.to.z) < -1e-4)
            minX = std::min(minX, std::min(mv.from.x, mv.to.x));
    CHECK(minX == doctest::Approx(270 - 3.175 / 2 - 30).epsilon(1e-4));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.2: «Enviar…» tras «Cargar trabajo» envía la sección o el taladrado cargados, no el trabajo completo")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 300;
    mat.height = 50;
    mat.thickness = 18;
    m->setMaterial(mat);
    QFile f(tmp.path() + "/tira.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n"
            "G0 X-3 Y6.6\nG1 Z-1 F200\nG1 X303 F800\nG0 Z5\n"
            "G0 X-3 Y25\nG1 Z-0.2 F200\nG1 X303 Z-1.5 F700\nG0 Z5\nM5\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {-10.0, 30.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -10, s.w = 280, s.h = 180;
            s.fit.ok = true;
            s.fit.t = calib::nominalPlacement(s);
            p.sections.push_back(s);
        }
        p.fiducials = {{60.0, 15.8}, {200.0, 15.8}, {130.0, 34.2}};
        const std::vector<geo::Point> none, bottom{{20.0, 0.0}, {200.0, 0.0}}, left{{0.0, 10.0}, {0.0, 40.0}};
        p.firstEdges = calib::solveEdges(none, none, bottom, left, 300, 50);
        m->setSectionPlan(p);
    }
    REQUIRE(m->sectionPlan().firstEdges.measured);
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    auto waitDone = [&] {
        return QTest_wait([&] {
            const auto st = cnc->sender()->state();
            return st == JobSender::State::Finished || st == JobSender::State::FileDone || st == JobSender::State::Error
                   || st == JobSender::State::Stopped;
        }, 30000);
    };
    // Primero el trabajo completo del proyecto (antes, esto dejaba la marca puesta)
    REQUIRE(cnc->loadProjectJob());
    // Sección 2 y «Enviar…»: se envía la sección (sus 2 trozos), no el programa completo
    w.calibrationPage()->simulatedMachine()->cnc().setWorkOffset(5, 15, -49.96);   // donde cabe en el recorrido
    REQUIRE(cnc->loadSectionJob(1));
    REQUIRE(cnc->openSendDialog());
    CHECK(cnc->sectionJob() == 1);
    REQUIRE(cnc->sender()->fileCount() == 1);
    CHECK(cnc->sender()->file(0).text.find("seccion con 2 trozos") != std::string::npos);
    CHECK(cnc->sender()->source().startsWith("Sección 2 de 2"));
    REQUIRE(waitDone());
    CHECK(cnc->sender()->state() == JobSender::State::Finished);
    CHECK(m->sectionPlan().sections[1].cut);   // y se marca hecha la sección (no el proyecto)
    // Otra vez el proyecto y luego el taladrado de los fiduciales
    REQUIRE(cnc->loadProjectJob());
    REQUIRE(cnc->loadFiducialDrillJob());
    REQUIRE(cnc->openSendDialog());
    CHECK(cnc->sectionJob() == -2);
    REQUIRE(cnc->sender()->fileCount() == 1);
    CHECK(cnc->sender()->file(0).text.find("taladrar los fiduciales") != std::string::npos);
    REQUIRE(waitDone());
    CHECK(m->sectionPlan().fiducialsDrilled);
    // Volver a cargar el trabajo del proyecto lo deja como antes (ya no es una sección)
    REQUIRE(cnc->loadProjectJob());
    CHECK(cnc->sectionJob() == -1);
    CHECK(cnc->sender()->source().startsWith("Trabajo del proyecto"));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.3: medir desde un fiducial con la placa corrida y X0 Y0 sin tocar; alcance comprobado; la unión es el programa")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    {
        std::string g = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
        char b[160];
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 6; ++i) {
                const double x = 20 + i * 72, y = 20 + j * 66;
                std::snprintf(b, sizeof b, "G0 X%.3f Y%.3f\nG1 Z-1 F300\nG1 X%.3f F900\nG1 Y%.3f\nG1 X%.3f\nG1 Y%.3f\nG0 Z5\n", x, y,
                              x + 24, y + 24, x, y);
                g += b;
            }
        g += "M5\nM30\n";
        QFile f(tmp.path() + "/larga.nc");
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        w.importGcode({f.fileName()});
    }
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 170.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{212.0, 65.0}, {284.0, 65.0}, {248.0, 130.0}};
        p.fiducialsDrilled = true;
        m->setSectionPlan(p);
    }
    REQUIRE_FALSE(hasErrors(w.sectionsView()->planDiagnostics));
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    auto *sim = cal->simulatedMachine();
    REQUIRE(sim);
    CHECK(cal->findChild<QDoubleSpinBox *>("radioBusquedaSecciones")->value() == doctest::Approx(3.0));
    REQUIRE(cal->findChild<QPushButton *>("medirDesdeAqui"));
    REQUIRE(cal->findChild<QPushButton *>("irFiducialPrevisto"));
    const auto job = w.standardJob();
    const auto original = cutSegments(job->job.files[0].text, 0, [](double x, double y, double &u, double &v) { u = x, v = y; });
    std::vector<CutSeg> cut;
    auto toBoard = [&](double x, double y, double &u, double &v) {
        sim->cnc().machineToBoard(x + sim->cnc().wcoX(), y + sim->cnc().wcoY(), u, v);
    };
    auto cutSection = [&](int k) {
        REQUIRE(cnc->startJob());
        REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished; }, 30000));
        for (int f = 0; f < cnc->sender()->fileCount(); ++f) {
            const auto c = cutSegments(cnc->sender()->file(f).text, 0, toBoard);
            cut.insert(cut.end(), c.begin(), c.end());
        }
        CHECK(m->sectionPlan().sections[static_cast<size_t>(k)].cut);
    };
    // Sección 1: automático (la esquina de la sección en X0 Y0, como la primera colocación)
    REQUIRE(cal->measureSectionFiducials(0));
    CHECK(m->sectionPlan().sections[0].fit.maxResidual < 0.05);
    REQUIRE(cnc->loadSectionJob(0));
    cutSection(0);
    const double wcoX = sim->cnc().wcoX(), wcoY = sim->cnc().wcoY();
    // El operador corre la placa a la izquierda (67,4 mm), 8 mm en Y y la deja girada 0,6°, sin tocar
    // X0 Y0. Así la sección 2 aún se sale por la derecha
    auto world = sim->cnc().world();
    world.cornerX -= 67.4;
    world.cornerY -= 8;
    world.angleDeg = 0.6;
    sim->setWorld(world);
    // Acerca la sonda a F2 (a ojo: 0,9 mm de error) y mide desde ahí
    auto jogTo = [&](int fid, double ex, double ey) {
        double x, y;
        sim->cnc().boardToMachine(m->sectionPlan().fiducials[static_cast<size_t>(fid)].x,
                                  m->sectionPlan().fiducials[static_cast<size_t>(fid)].y, x, y);
        sim->cnc().setMachinePosition(x + ex, y + ey, -30);
    };
    // Lejos del fiducial (8 mm): no lo encuentra y dice cómo seguir
    jogTo(1, 8, 0);
    popup::lastMessages().clear();
    CHECK_FALSE(cal->measureSectionFiducials(1, 1));
    CHECK(popup::lastMessages().join("\n").contains("medir desde aquí"));
    // Ahora sí, encima de F2
    jogTo(1, 0.9, -0.7);
    REQUIRE(cal->measureSectionFiducials(1, 1));
    {
        const auto &fit = m->sectionPlan().sections[1].fit;
        REQUIRE(fit.ok);
        CHECK(fit.maxResidual < 0.05);
        CHECK(fit.t.angleDeg() == doctest::Approx(0.6).epsilon(0.03));
        // X0 Y0 no se tocó
        CHECK(sim->cnc().wcoX() == doctest::Approx(wcoX));
        CHECK(sim->cnc().wcoY() == doctest::Approx(wcoY));
        // Lo previsto (dibujado) coincide con donde están los agujeros de verdad
        for (int f = 0; f < 3; ++f) {
            double x, y;
            sim->cnc().boardToMachine(m->sectionPlan().fiducials[static_cast<size_t>(f)].x,
                                      m->sectionPlan().fiducials[static_cast<size_t>(f)].y, x, y);
            const geo::Point q = cal->predictedSectionFiducial(1, f);
            CHECK(std::hypot(q.x - (x - wcoX), q.y - (y - wcoY)) < 0.05);
        }
    }
    // La sección 2 se sale del recorrido por la derecha: se avisa y no se carga
    popup::lastMessages().clear();
    CHECK_FALSE(cnc->loadSectionJob(1));
    CHECK(popup::lastMessages().join("\n").contains("se sale del recorrido"));
    CHECK(popup::lastMessages().join("\n").contains("por la derecha (X)"));
    // La corre 70 mm más (137,4 en total), vuelve a acercar la sonda (ahora a F3) y mide: ya cabe
    world = sim->cnc().world();
    world.cornerX -= 70;
    sim->setWorld(world);
    jogTo(2, -0.6, 1.1);
    REQUIRE(cal->measureSectionFiducials(1, 2));
    CHECK(m->sectionPlan().sections[1].fit.maxResidual < 0.05);
    REQUIRE(cnc->loadSectionJob(1));
    cutSection(1);
    // Todo cortado y la unión de lo cortado (en la placa real) = el programa
    CHECK(covers(original, cut, 0.02));
    CHECK(covers(cut, original, 0.02));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.4: «Cargar el corte de la sección» con un programa de Fusion (G28 G91 Z0 en la cabecera y el pie)")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 300;
    mat.height = 50;
    mat.thickness = 18;
    m->setMaterial(mat);
    QFile f(tmp.path() + "/fusion.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("%\n(1001)\n(T5  D=3.175 CR=0 - ZMIN=-1 - flat end mill)\nG90 G94\nG17\nG21\nG28 G91 Z0\nG90\n"
            "(2D Contour1)\nT5 M6\nS10000 M3\nG0 X10 Y10\nG0 Z5\nG1 Z-1 F300\nG1 X290 F800\nG91 G1 Y8\nG90 G1 X10\nG1 Y10\n"
            "G0 Z5\nG28 G91 Z0\nG90\nG28 G91 X0 Y0\nG90\nM30\n%\n");
    f.close();
    w.importGcode({f.fileName()});
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {-10.0, 30.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -10, s.w = 280, s.h = 180;
            s.fit.ok = true;
            s.fit.t = calib::nominalPlacement(s);
            p.sections.push_back(s);
        }
        p.fiducials = {{60.0, 30.0}, {200.0, 30.0}, {130.0, 42.0}};
        m->setSectionPlan(p);
    }
    auto *cnc = w.cncPage();
    w.calibrationPage()->simulatedMachine()->cnc().setWorkOffset(5, 15, -49.96);
    popup::lastMessages().clear();
    for (int k = 0; k < 2; ++k) {
        INFO(popup::lastMessages().join("\n").toStdString());
        REQUIRE(cnc->loadSectionJob(k));   // antes: «necesita coordenadas absolutas (G90), no incrementales (G91)»
        const std::string text = cnc->sender()->file(0).text;
        CHECK(text.find("G91") == std::string::npos);
        CHECK(text.find("G28") == std::string::npos);
    }
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.5: fiduciales guiados (la máquina espera sobre el previsto y el operador confirma) y taladrado con fresa")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    QFile f(tmp.path() + "/p.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("G21 G90\nS10000 M3\nG0 X300 Y20 Z5\nG1 Z-1 F300\nG1 X330 F800\nG0 Z5\nM5\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 170.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{212.0, 65.0}, {284.0, 65.0}, {248.0, 130.0}};
        p.fiducialsDrilled = true;
        m->setSectionPlan(p);
    }
    auto *cal = w.calibrationPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    auto *sim = cal->simulatedMachine();
    // La placa colocada para la sección 2 pero girada 2°: con solo F2 medido, F3 (a 74 mm) se
    // estima con un error de unos 2,6 mm
    cal->placeSimulatedSection(1);
    auto world = sim->cnc().world();
    world.angleDeg = 2.0;
    sim->setWorld(world);
    auto truthWork = [&](int fid) {
        double x, y;
        sim->cnc().boardToMachine(m->sectionPlan().fiducials[static_cast<size_t>(fid)].x,
                                  m->sectionPlan().fiducials[static_cast<size_t>(fid)].y, x, y);
        return QPointF(x - sim->cnc().wcoX(), y - sim->cnc().wcoY());
    };
    auto jogTo = [&](int fid, double ex, double ey) {
        const QPointF t = truthWork(fid);
        sim->cnc().setMachinePosition(t.x() + sim->cnc().wcoX() + ex, t.y() + sim->cnc().wcoY() + ey, sim->cnc().mz());
    };
    sim->cnc().setMachinePosition(sim->cnc().mx(), sim->cnc().my(), -30);
    jogTo(1, 0.6, -0.4);   // el operador deja la sonda sobre F2
    auto *box = cal->findChild<QFrame *>("guiaFiducial");
    REQUIRE(box);
    CHECK(box->isHidden());
    REQUIRE(cal->startGuidedFiducials(1, 1));
    // F2 medido; la máquina se paró donde espera F3 (que no está ahí: ~2,6 mm)
    CHECK(cal->guidedNext() == 2);
    CHECK_FALSE(box->isHidden());
    CHECK(cal->findChild<QPushButton *>("confirmarFiducial")->text() == "La sonda está sobre F3: medir");
    {
        const QVector3D here = sim->workPosition();
        const double miss = QLineF(QPointF(here.x(), here.y()), truthWork(2)).length();
        MESSAGE("F3 estimado a " << miss << " mm del agujero");
        CHECK(miss > 1.5);
        CHECK(miss < 3.5);
        CHECK(here.z() > 2.9);   // fue en Z seguro
    }
    // El operador acerca la sonda (0,3 mm de error) y confirma
    jogTo(2, 0.3, -0.2);
    REQUIRE(cal->confirmGuidedFiducial());
    // F1 se estima ya con F2 y F3: la máquina queda casi encima
    CHECK(cal->guidedNext() == 0);
    {
        const QVector3D here = sim->workPosition();
        CHECK(QLineF(QPointF(here.x(), here.y()), truthWork(0)).length() < 0.3);
    }
    REQUIRE(cal->confirmGuidedFiducial());   // sin mover: ya está encima
    CHECK(cal->guidedNext() == -1);
    CHECK(box->isHidden());
    const auto &fit = m->sectionPlan().sections[1].fit;
    REQUIRE(fit.ok);
    CHECK(fit.maxResidual < 0.05);
    CHECK(fit.t.angleDeg() == doctest::Approx(2.0).epsilon(0.01));
    // Cancelar en cualquier paso: la sonda queda en Z seguro y la guía se cierra
    jogTo(1, 0.2, 0.2);
    REQUIRE(cal->startGuidedFiducials(1, 1));
    REQUIRE(cal->guidedNext() == 2);
    sim->cnc().setMachinePosition(sim->cnc().mx(), sim->cnc().my(), sim->cnc().wcoZ() + 0.5);   // bajó a mano
    cal->cancelGuidedFiducials();
    CHECK(cal->guidedNext() == -1);
    CHECK(box->isHidden());
    CHECK(sim->workPosition().z() > 2.9);
    // Taladrado con fresa: tiempo estimado y aviso de fresa fina
    auto *tool = cal->findChild<QComboBox *>("herramientaTaladro");
    auto *dia = cal->findChild<QDoubleSpinBox *>("diametroHerramientaTaladro");
    REQUIRE(tool);
    REQUIRE(dia);
    tool->setCurrentIndex(1);
    dia->setValue(3.175);
    auto *info = cal->findChild<QLabel *>("infoTaladrado");
    CHECK(info->text().contains("tiempo estimado"));
    CHECK_FALSE(info->text().contains("fina para la profundidad"));
    dia->setValue(0.5);   // desde la v0.12.0 el agujero es de 3,2 mm: con 1 mm ya no es «fina» (L/D 3,2)
    CHECK(info->text().contains("fina para la profundidad"));
    dia->setValue(3.175);
    {
        auto p = m->sectionPlan();
        const std::vector<geo::Point> none, bottom{{20.0, 0.0}, {200.0, 0.0}}, left{{0.0, 10.0}, {0.0, 120.0}};
        p.firstEdges = calib::solveEdges(none, none, bottom, left, 450, 150);
        m->setSectionPlan(p);
    }
    auto *cnc = w.cncPage();
    REQUIRE(cnc->loadFiducialDrillJob());
    const std::string g = cnc->sender()->file(0).text;
    CHECK(g.find("fresa de 3.175 mm") != std::string::npos);
    CHECK(g.find("G2 ") != std::string::npos);
    CHECK(g.find("G91") == std::string::npos);
    CHECK(cnc->sender()->file(0).tool.type == tools::ToolType::EndMill);
    // Fresa mayor que el fiducial: no se carga
    dia->setValue(6.5);
    popup::lastMessages().clear();
    CHECK_FALSE(cnc->loadFiducialDrillJob());
    CHECK(popup::lastMessages().join("\n").contains("mayor que los fiduciales"));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.6: Secciones 1a: tramo y puntos de cada cara, vista previa con el tramo, y se guarda en el proyecto")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    w.sectionPanel()->setEnabledPlan(true);
    auto *cal = w.calibrationPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    // Por defecto: desde 5 mm hasta el alcance (inferior: 290 = recorrido − 10; izquierda: 150 = la placa), 3 puntos
    {
        const auto s = cal->firstEdgeSettings();
        double a, b;
        calib::edgeRange(s, 2, a, b);
        CHECK(a == doctest::Approx(5));
        CHECK(b == doctest::Approx(290));
        calib::edgeRange(s, 3, a, b);
        CHECK(b == doctest::Approx(150));
        CHECK(calib::edgePointCount(s, 3) == 3);
    }
    // Clamp en la cara izquierda: solo de 5 a 60 mm
    auto *to = cal->findChild<QDoubleSpinBox *>("bordeIzqHasta");
    REQUIRE(to);
    to->setValue(60);
    cal->findChild<QSpinBox *>("bordeInfPuntos")->setValue(4);
    CHECK(m->sectionPlan().firstLeft.to == doctest::Approx(60));
    CHECK(m->sectionPlan().firstBottom.points == 4);
    // «1a» abre la vista previa de los puntos (no mide todavía)
    cal->findChild<QPushButton *>("medirBordesSecciones")->click();
    REQUIRE(cal->previewKind() == CalibrationPage::PreviewKind::FirstEdges);
    CHECK_FALSE(m->sectionPlan().firstEdges.measured);
    const auto pts = cal->previewPoints();
    REQUIRE(pts.size() == 7);
    CHECK(pts[4].x == doctest::Approx(0));
    CHECK(pts[6].y == doctest::Approx(60));
    // Un punto de la izquierda desactivado (el del medio); con dos menos, no deja enviar
    cal->setPreviewPointActive(5, false);
    CHECK(cal->findChild<QLabel *>("puntosActivos")->text().contains("6 de 7"));
    cal->setPreviewPointActive(4, false);
    CHECK_FALSE(cal->findChild<QPushButton *>("enviarPuntos")->isEnabled());
    CHECK(cal->findChild<QLabel *>("motivoPuntos")->text().contains("izquierdo tiene 1"));
    cal->setPreviewPointActive(4, true);
    REQUIRE(cal->sendPreview());
    const auto &fe = m->sectionPlan().firstEdges;
    REQUIRE(fe.measured);
    CHECK(fe.bottom.size() == 4);
    REQUIRE(fe.left.size() == 2);
    for (const auto &q : fe.left)
        CHECK(q.y < 61);
    // Se guarda con el proyecto
    const QString path = tmp.path() + "/tramos.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    const auto &lp = loaded.calibration.sections;
    CHECK(lp.firstLeft.to == doctest::Approx(60));
    CHECK(lp.firstLeft.from == doctest::Approx(5));
    CHECK(lp.firstBottom.points == 4);
    CHECK(lp.firstEdgeSelection.off == std::vector<int>{5});
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.7: sección 1 con la alineación de los bordes (sin medir fiduciales), reutilizar tras interrumpir y cero XY cambiado")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    {
        std::string g = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
        char b[160];
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 6; ++i) {
                const double x = 20 + i * 72, y = 20 + j * 66;
                std::snprintf(b, sizeof b, "G0 X%.3f Y%.3f\nG1 Z-1 F300\nG1 X%.3f F900\nG1 Y%.3f\nG1 X%.3f\nG1 Y%.3f\nG0 Z5\n", x, y,
                              x + 24, y + 24, x, y);
                g += b;
            }
        g += "M5\nM30\n";
        QFile f(tmp.path() + "/larga.nc");
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        w.importGcode({f.fileName()});
    }
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 170.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{212.0, 65.0}, {284.0, 65.0}, {248.0, 130.0}};
        m->setSectionPlan(p);
    }
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    auto *sim = cal->simulatedMachine();
    // Antes de 1a no hay alineación que usar
    CHECK_FALSE(cal->findChild<QPushButton *>("usarBordes1a")->isEnabled());
    CHECK_FALSE(cal->useFirstEdgesAlignment(0));
    // 1a y taladrado de los fiduciales
    REQUIRE(cal->measureFirstEdges());
    CHECK(cal->findChild<QPushButton *>("usarBordes1a")->isEnabled());
    REQUIRE(cnc->loadFiducialDrillJob());
    REQUIRE(cnc->startJob());
    REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished; }, 30000));
    const auto job = w.standardJob();
    const auto original = cutSegments(job->job.files[0].text, 0, [](double x, double y, double &u, double &v) { u = x, v = y; });
    std::vector<CutSeg> cut;
    auto toBoard = [&](double x, double y, double &u, double &v) {
        sim->cnc().machineToBoard(x + sim->cnc().wcoX(), y + sim->cnc().wcoY(), u, v);
    };
    auto finish = [&] {
        REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished; }, 30000));
        for (int f = 0; f < cnc->sender()->fileCount(); ++f) {
            const auto c = cutSegments(cnc->sender()->file(f).text, 0, toBoard);
            cut.insert(cut.end(), c.begin(), c.end());
        }
    };
    // Sección 1: la placa no se movió desde 1a → la alineación de los bordes, sin medir fiduciales
    REQUIRE(cal->useFirstEdgesAlignment(0));
    {
        const auto &s = m->sectionPlan().sections[0];
        CHECK(s.fit.ok);
        CHECK(s.fiducials.empty());
        CHECK(s.fitSource == "bordes 1a");
        CHECK(cal->findChild<QLabel *>("ajusteSeccion")->text().contains("bordes 1a"));
    }
    // (la alineación por bordes es menos precisa que la de fiduciales: aquí ~0,06 mm)
    {
        const auto &t = m->sectionPlan().sections[0].fit.t;
        double worst = 0;
        for (auto q : {geo::Point(0.0, 0.0), geo::Point(280.0, 0.0), geo::Point(0.0, 150.0), geo::Point(280.0, 150.0)}) {
            double x, y;
            sim->cnc().boardToMachine(q.x, q.y, x, y);
            const auto e = t.apply(q);
            worst = std::max(worst, std::hypot(e.x - (x - sim->cnc().wcoX()), e.y - (y - sim->cnc().wcoY())));
        }
        MESSAGE("error de la alineación por bordes en la sección 1: " << worst << " mm");
        CHECK(worst < 0.1);
    }
    REQUIRE(cnc->loadSectionJob(0));
    REQUIRE(cnc->startJob());
    finish();
    CHECK(m->sectionPlan().sections[0].cut);
    // Sección 2: se corre la placa y se miden los fiduciales (automático: la simulación la coloca)
    REQUIRE(cal->measureSectionFiducials(1));
    CHECK(m->sectionPlan().sections[1].fitSource == "fiduciales");
    CHECK(m->sectionPlan().lastFitSource == "fiduciales de la sección 2");
    // Se interrumpe a mitad...
    REQUIRE(cnc->loadSectionJob(1));
    speed->setCurrentIndex(speed->findData(5));
    const int rows = static_cast<int>(cnc->sender()->rows().size());
    REQUIRE(cnc->startJob());
    REQUIRE(QTest_wait([&] { return cnc->sender()->sentRows() > rows / 2; }, 60000));
    cnc->stopJob();
    QTest_wait([&] { return !cnc->sender()->busy(); }, 10000);
    int lastDone = 0;
    for (const auto &r : cnc->sender()->rows())
        if (r.state == SenderRow::Done)
            lastDone = std::max(lastDone, r.line);
    {
        const auto part = cutSegments(cnc->sender()->file(0).text, lastDone, toBoard);
        cut.insert(cut.end(), part.begin(), part.end());
    }
    speed->setCurrentIndex(speed->findData(1000));
    // ...y se vuelve a cargar reutilizando la alineación (sin medir otra vez)
    REQUIRE(cal->reuseLastAlignment(1));
    CHECK(m->sectionPlan().sections[1].fitSource == "reutilizada (fiduciales de la sección 2)");
    REQUIRE(cnc->loadSectionJob(1));
    REQUIRE(cnc->startJob());
    finish();
    CHECK(m->sectionPlan().sections[1].cut);
    // La unión de lo cortado (en la placa real) = el programa (con la precisión de los bordes)
    CHECK(covers(original, cut, 0.1));
    CHECK(covers(cut, original, 0.1));
    // Si se cambió el cero XY entre la medición y la reutilización: aviso claro y no se usa (salvo confirmar)
    sim->cnc().setWorkOffset(sim->cnc().wcoX() + 3.0, sim->cnc().wcoY(), sim->cnc().wcoZ());
    popup::lastMessages().clear();
    CHECK_FALSE(cal->reuseLastAlignment(1));
    CHECK(popup::lastMessages().join("\n").contains("El cero de trabajo XY cambió"));
    CHECK_FALSE(cal->useFirstEdgesAlignment(0));
    // Se guarda con el proyecto: de dónde viene cada alineación y el cero de entonces
    const QString path = tmp.path() + "/alineaciones.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    const auto &lp = loaded.calibration.sections;
    CHECK(lp.sections[0].fitSource == "bordes 1a");
    CHECK(lp.firstWcoKnown);
    CHECK(lp.lastFit.ok);
    CHECK(lp.lastFitSource == "fiduciales de la sección 2");
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

namespace {
/// Placa larga con dos secciones y los fiduciales ya taladrados (para las pruebas de 0.11.8).
void setupTwoSections(MainWindow &w, QTemporaryDir &tmp)
{
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    QFile f(tmp.path() + "/p.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("G21 G90\nS10000 M3\nG0 X300 Y20 Z5\nG1 Z-1 F300\nG1 X330 F800\nG0 Z5\nM5\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    w.sectionPanel()->setEnabledPlan(true);
    auto p = m->sectionPlan();
    p.sections.clear();
    for (double x0 : {0.0, 170.0}) {
        calib::Section s;
        s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
        p.sections.push_back(s);
    }
    p.fiducials = {{212.0, 65.0}, {284.0, 65.0}, {248.0, 130.0}};
    p.fiducialsDrilled = true;
    m->setSectionPlan(p);
    w.showTab(MainWindow::TabCnc);
    w.calibrationPage()->selectProbe(1);
}
} // namespace

TEST_CASE("0.11.8: medir con la sección equivocada elegida y cambiar de sección no borra nada; asignar con deshacer")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    setupTwoSections(w, tmp);
    auto *m = w.model();
    auto *cal = w.calibrationPage();
    auto *sim = cal->simulatedMachine();
    // La placa está colocada para la sección 2, pero el operador tiene elegida la sección 1
    cal->placeSimulatedSection(1);
    auto jogTo = [&](int fid) {
        double x, y;
        sim->cnc().boardToMachine(m->sectionPlan().fiducials[static_cast<size_t>(fid)].x,
                                  m->sectionPlan().fiducials[static_cast<size_t>(fid)].y, x, y);
        sim->cnc().setMachinePosition(x + 0.3, y - 0.2, sim->cnc().mz());
    };
    auto *choice = cal->findChild<QComboBox *>("seccionDispositivo");
    REQUIRE(choice);
    choice->setCurrentIndex(0);
    jogTo(0);
    REQUIRE(cal->startGuidedFiducials(0, 0));
    REQUIRE(cal->confirmGuidedFiducial());
    REQUIRE(cal->confirmGuidedFiducial());
    REQUIRE(m->sectionPlan().sections[0].fit.ok);
    const calib::RigidFit measured = m->sectionPlan().sections[0].fit;
    CHECK(measured.maxResidual < 0.05);
    // Cambiar a la sección 2 no borra la medición (sigue en la 1) y ofrece asignarla
    auto *assign = cal->findChild<QPushButton *>("asignarMedicion");
    auto *undo = cal->findChild<QPushButton *>("deshacerAsignacion");
    REQUIRE(assign);
    REQUIRE(undo);
    CHECK(assign->isHidden());
    choice->setCurrentIndex(1);
    CHECK(m->sectionPlan().sections[0].fit.ok);
    CHECK(m->sectionPlan().sections[0].fiducials.size() == 3);
    CHECK_FALSE(assign->isHidden());
    CHECK(assign->text() == "Asignar la última medición (fiduciales de la sección 1) a la sección 2");
    CHECK(cal->findChild<QLabel *>("ajusteSeccion")->text().contains("está guardada en la <b>sección 1</b>"));
    // Ida y vuelta por las secciones (y por la lista de Preparar): nada cambia
    choice->setCurrentIndex(0);
    choice->setCurrentIndex(1);
    w.sectionPanel()->setSelectedSection(1);
    w.sectionPanel()->setSelectedSection(0);
    CHECK(m->sectionPlan().sections[0].fit.ok);
    // Asignar: pasa a la 2 con su residuo y la 1 vuelve a como estaba (sin medir)
    choice->setCurrentIndex(1);
    assign->click();
    {
        const auto &p = m->sectionPlan();
        CHECK_FALSE(p.sections[0].fit.ok);
        REQUIRE(p.sections[1].fit.ok);
        CHECK(p.sections[1].fit.maxResidual == doctest::Approx(measured.maxResidual));
        CHECK(p.sections[1].fit.t.tx == doctest::Approx(measured.t.tx));
        CHECK(p.sections[1].fitSource == "fiduciales");
        CHECK(p.sections[1].fiducials.size() == 3);
        CHECK(p.lastFitSource == "fiduciales de la sección 2");
    }
    CHECK(assign->isHidden());
    CHECK_FALSE(undo->isHidden());
    // Deshacer la asignación
    undo->click();
    CHECK(m->sectionPlan().sections[0].fit.ok);
    CHECK_FALSE(m->sectionPlan().sections[1].fit.ok);
    CHECK(undo->isHidden());
    CHECK(cal->sectionChoice() == 0);
    // Otra vez, y también con Edición → Deshacer
    w.history()->commit();
    REQUIRE(cal->assignLastMeasurement(1));
    w.history()->commit();
    w.findChild<QAction *>("edicion.deshacer")->trigger();
    CHECK(m->sectionPlan().sections[0].fit.ok);
    CHECK_FALSE(m->sectionPlan().sections[1].fit.ok);
    w.findChild<QAction *>("edicion.rehacer")->trigger();
    REQUIRE(m->sectionPlan().sections[1].fit.ok);
    // La alineación asignada vale: el corte de la sección 2 se carga
    REQUIRE(w.cncPage()->loadSectionJob(1));
    // Volver a medir una sección ya alineada pide confirmación; repartir o quitar con alineaciones también
    popup::lastMessages().clear();
    cal->placeSimulatedSection(1);
    jogTo(0);
    REQUIRE(cal->startGuidedFiducials(1, 0));
    CHECK(popup::lastMessages().join("\n").contains("ya tiene una alineación"));
    cal->cancelGuidedFiducials();
    popup::lastMessages().clear();
    w.sectionPanel()->tileSections();   // respuesta por defecto: no
    CHECK(popup::lastMessages().join("\n").contains("se pierden"));
    CHECK(m->sectionPlan().sections[1].fit.ok);
    w.sectionPanel()->setSelectedSection(1);
    w.sectionPanel()->findChild<QPushButton *>("quitarSeccion")->click();
    CHECK(m->sectionPlan().sections.size() == 2);
    // Se guarda con el proyecto (y se puede asignar después de abrirlo)
    const QString path = tmp.path() + "/asignar.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.calibration.sections.lastFitSection == m->sectionPlan().lastFitSection);
    CHECK(loaded.calibration.sections.lastFiducials.size() == 3);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.8: medir sin suponer el cero Z: cero de trabajo 15 mm por debajo y 20 mm por encima de la superficie")
{
    for (double err : {-15.0, 20.0}) {
        CAPTURE(err);
        QTemporaryDir tmp;
        popup::setAutomaticAnswers(true);
        MainWindow w;
        setupTwoSections(w, tmp);
        auto *m = w.model();
        auto *cal = w.calibrationPage();
        auto *sim = cal->simulatedMachine();
        auto *surface = cal->findChild<QLabel *>("superficieMedida");
        REQUIRE(surface);
        CHECK(cal->findChild<QDoubleSpinBox *>("busquedaSuperficie")->value() == doctest::Approx(40));
        cal->setSimulatedZeroError(err);
        const double surfaceWork = -0.04 - err;   // Z de trabajo de la superficie real
        // 1a: bordes inferior e izquierdo
        REQUIRE(cal->measureFirstEdges());
        CHECK_FALSE(sim->cnc().alarm());
        CHECK(surface->text().contains("Z de superficie medida"));
        CHECK(surface->text().contains("fíjelo con la herramienta"));
        CHECK(sim->workPosition().z() > surfaceWork);
        // Sección 2, automático
        REQUIRE(cal->measureSectionFiducials(1));
        CHECK(m->sectionPlan().sections[1].fit.maxResidual < 0.05);
        CHECK(sim->workPosition().z() > surfaceWork);
        // Sección 1, guiado («medir desde aquí»): al pasar al siguiente sube sobre la superficie medida
        cal->placeSimulatedSection(0);
        double x, y;
        sim->cnc().boardToMachine(m->sectionPlan().fiducials[0].x, m->sectionPlan().fiducials[0].y, x, y);
        sim->cnc().setMachinePosition(x + 0.3, y - 0.2, sim->cnc().mz());
        REQUIRE(cal->startGuidedFiducials(0, 0));
        CHECK(sim->workPosition().z() - surfaceWork > 2.9);
        REQUIRE(cal->confirmGuidedFiducial());
        CHECK(sim->workPosition().z() - surfaceWork > 2.9);
        REQUIRE(cal->confirmGuidedFiducial());
        CHECK(m->sectionPlan().sections[0].fit.maxResidual < 0.05);
        CHECK_FALSE(sim->cnc().alarm());
        // «Ir al fiducial» y cancelar nunca bajan
        const double before = sim->workPosition().z();
        cal->goToSectionFiducial(0, 1);
        CHECK(sim->workPosition().z() >= before - 1e-6);
        // Si la sonda está demasiado alta, se detiene sin chocar y con el motivo
        cal->placeSimulatedSection(1);
        sim->cnc().setMachinePosition(sim->cnc().mx(), sim->cnc().my(), -50 + 45);
        popup::lastMessages().clear();
        CHECK_FALSE(cal->measureSectionFiducials(1, 0));
        CHECK(cal->findChild<QLabel *>("resultadoCalibracion")->text().contains("sin tocar nada"));
        CHECK_FALSE(sim->cnc().alarm());
        m->setModified(false);
        popup::setAutomaticAnswers(false);
    }
}

TEST_CASE("0.11.8: mapa de alturas: «Desactivar los que no están sobre el G-code» con un G-code en L, medición y deshacer")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 300;
    mat.height = 200;
    mat.thickness = 12;
    m->setMaterial(mat);
    // Una L: a lo largo de Y = 30 y de X = 30 (fresa de 3,175 mm), y un grabado con láser lejos
    QFile f(tmp.path() + "/ele.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("G90 G21\nS9000 M3\nG0 Z5\nG0 X270 Y30\nG1 Z-1 F300\nG1 X150 F800\nG1 X30\nG1 Y100\nG1 Y170\nG0 Z5\nM5\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    auto *cal = w.calibrationPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    calib::GridSpec g = cal->heightMapGrid();
    g.x0 = 10, g.x1 = 290, g.y0 = 10, g.y1 = 190, g.nx = 29, g.ny = 19;   // cada 10 mm
    cal->setHeightMapGrid(g);
    cal->findChild<QPushButton *>("medirMapa")->click();
    REQUIRE(cal->previewKind() == CalibrationPage::PreviewKind::HeightMap);
    auto *count = cal->findChild<QLabel *>("puntosActivos");
    CHECK(count->text().contains("551 de 551 activos"));
    auto *margin = cal->findChild<QDoubleSpinBox *>("margenSobreGcode");
    REQUIRE(margin);
    CHECK(margin->value() == 0);   // «1 espaciado» = 10 mm
    // Nunca automático: hasta pulsar, todos activos
    for (char c : cal->previewMask())
        CHECK(c == 1);
    auto activeCount = [&] {
        const auto v = cal->previewMask();
        return std::count(v.begin(), v.end(), 1);
    };
    w.history()->commit();
    cal->findChild<QPushButton *>("desactivarFueraGcode")->click();
    const auto mk = cal->previewMask();
    const auto pts = cal->previewPoints();
    const int active = static_cast<int>(std::count(mk.begin(), mk.end(), 1));
    MESSAGE("Activos tras desactivar: " << active);
    CHECK(active < 200);
    CHECK(active > 60);
    CHECK(cal->findChild<QLabel *>("resultadoCalibracion")->text().contains("lejos de los cortes"));
    // Lejos de la L: apagados; junto a ella: activos
    for (size_t k = 0; k < pts.size(); ++k) {
        const double dx = std::max(0.0, std::max(30.0 - pts[k].x, pts[k].x - 270.0));
        const double dh = std::hypot(dx, pts[k].y - 30), dv = std::hypot(pts[k].x - 30, std::max(0.0, std::max(30.0 - pts[k].y, pts[k].y - 170.0)));
        const double d = std::min(dh, dv);
        if (d > 10 + 1.6 + 10.5)
            CHECK(mk[k] == 0);
        if (d < 10)
            CHECK(mk[k] == 1);
    }
    // Se puede deshacer (Edición → Deshacer) y «Activar todos» también lo revierte
    w.history()->commit();
    w.findChild<QAction *>("edicion.deshacer")->trigger();
    CHECK(activeCount() == 551);
    w.findChild<QAction *>("edicion.rehacer")->trigger();
    CHECK(cal->previewMask() == mk);
    cal->findChild<QPushButton *>("activarTodos")->click();
    CHECK(activeCount() == 551);
    // Compatible con «Desactivar los que caen en cortes»: esos siguen apagados
    cal->findChild<QPushButton *>("desactivarEnCortes")->click();
    const auto inCuts = cal->previewMask();
    cal->findChild<QPushButton *>("desactivarFueraGcode")->click();
    {
        const auto both = cal->previewMask();
        for (size_t k = 0; k < both.size(); ++k)
            if (!inCuts[k])
                CHECK(both[k] == 0);
    }
    // Se mide así (con los que no están sobre los cortes) y el mapa sobre la L coincide con la superficie
    cal->findChild<QPushButton *>("activarTodos")->click();
    cal->findChild<QPushButton *>("desactivarFueraGcode")->click();
    REQUIRE(cal->sendPreview());
    const auto &hm = m->calibration().side(board::MachiningSide::Top).heightMap;
    REQUIRE(hm.measured());
    CHECK(hm.scattered());
    auto *sim = cal->simulatedMachine();
    auto truth = [&](double x, double y) { return sim->cnc().copperZ(x + sim->cnc().wcoX(), y + sim->cnc().wcoY()); };
    double worst = 0;
    auto check = [&](double x, double y) {
        CHECK(hm.inMeasured(x, y));
        const double e = (hm.interpolate(x, y) - hm.interpolate(30, 30)) - (truth(x, y) - truth(30, 30));
        worst = std::max(worst, std::fabs(e));
    };
    for (int k = 0; k <= 48; ++k)
        check(30 + 5.0 * k, 30);
    for (int k = 0; k <= 28; ++k)
        check(30, 30 + 5.0 * k);
    MESSAGE("Diferencia máxima sobre la L: " << worst << " mm");
    CHECK(worst < 0.03);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.9: taladrar los fiduciales sin medir bordes (placa girada 0,3° y desplazada), medir la sección 1 y la 2 y cortar")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    {
        std::string g = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
        char b[160];
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 6; ++i) {
                const double x = 20 + i * 72, y = 20 + j * 66;
                std::snprintf(b, sizeof b, "G0 X%.3f Y%.3f\nG1 Z-1 F300\nG1 X%.3f F900\nG1 Y%.3f\nG1 X%.3f\nG1 Y%.3f\nG0 Z5\n", x, y,
                              x + 24, y + 24, x, y);
                g += b;
            }
        g += "M5\nM30\n";
        QFile f(tmp.path() + "/larga.nc");
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        w.importGcode({f.fileName()});
    }
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 170.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{212.0, 65.0}, {284.0, 65.0}, {248.0, 130.0}};
        m->setSectionPlan(p);
    }
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    auto *sim = cal->simulatedMachine();
    // El operador pone la placa con la esquina cerca de X0 Y0, girada 0,3° (no mide los bordes)
    cal->placeSimulatedSection(-1);
    {
        auto world = sim->cnc().world();
        world.angleDeg = 0.3;
        sim->setWorld(world);
    }
    REQUIRE_FALSE(m->sectionPlan().firstEdges.measured);
    // Sin 1a y sin la opción: bloqueado, y dice cómo
    popup::lastMessages().clear();
    CHECK_FALSE(cnc->loadFiducialDrillJob());
    CHECK(popup::lastMessages().join("\n").contains("Taladrar sin medir bordes"));
    auto *opt = cal->findChild<QCheckBox *>("taladrarSinBordes");
    REQUIRE(opt);
    opt->setChecked(true);
    // Con la opción: confirmación clara (y aviso si un fiducial queda junto al borde)
    {
        auto p = m->sectionPlan();
        p.fiducials[2] = geo::Point(248.0, 147.0);
        m->setSectionPlan(p);
        popup::lastMessages().clear();
        REQUIRE(cnc->loadFiducialDrillJob());
        CHECK(popup::lastMessages().join("\n").contains("F3 queda a"));
        p.fiducials[2] = geo::Point(248.0, 130.0);
        m->setSectionPlan(p);
    }
    popup::lastMessages().clear();
    REQUIRE(cnc->loadFiducialDrillJob());
    {
        const QString all = popup::lastMessages().join("\n");
        CHECK(all.contains("esquina inferior izquierda de la placa está en X0 Y0 y sin giro"));
        CHECK(all.contains("medir los fiduciales de la sección 1"));
        CHECK_FALSE(all.contains("F3 queda a"));
        CHECK_FALSE(all.contains("fuera del recorrido"));
    }
    REQUIRE(cnc->startJob());
    REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished; }, 30000));
    CHECK(m->sectionPlan().fiducialsDrilled);
    CHECK(m->sectionPlan().fiducialsDrilledNominal);
    // Los agujeros quedaron donde cayeron: desplazados y girados respecto a los previstos
    const auto holes = sim->cnc().world().holes;
    REQUIRE(holes.size() == 3);
    CHECK(std::hypot(holes[0].u - 212.0, holes[0].v - 65.0) > 0.3);
    // Guía: sección 1 elegida y el aviso de medir sus fiduciales sin mover la placa
    CHECK(cal->sectionChoice() == 0);
    CHECK(cal->findChild<QLabel *>("resultadoCalibracion")->text().contains("Sin mover la placa"));
    CHECK_FALSE(cal->findChild<QPushButton *>("usarBordes1a")->isEnabled());
    // Cortar la sección 1 sin medir: pide confirmación expresa (por defecto no) y se bloquea
    popup::lastMessages().clear();
    CHECK_FALSE(cnc->loadSectionJob(0));
    CHECK(popup::lastMessages().join("\n").contains("colocación nominal"));
    CHECK(popup::lastMessages().join("\n").contains("Mida antes los fiduciales de la sección 1"));
    // Sección 1: guiado, sin mover la placa (la sonda junto al agujero F1 real)
    {
        double x, y;
        sim->cnc().boardToMachine(holes[0].u, holes[0].v, x, y);
        sim->cnc().setMachinePosition(x + 0.3, y - 0.2, sim->cnc().mz());
    }
    REQUIRE(cal->startGuidedFiducials(0, 0));
    REQUIRE(cal->confirmGuidedFiducial());
    REQUIRE(cal->confirmGuidedFiducial());
    REQUIRE(m->sectionPlan().sections[0].fit.ok);
    CHECK(m->sectionPlan().sections[0].fit.maxResidual < 0.05);
    std::vector<CutSeg> cut;
    auto toBoard = [&](double x, double y, double &u, double &v) {
        sim->cnc().machineToBoard(x + sim->cnc().wcoX(), y + sim->cnc().wcoY(), u, v);
    };
    auto finish = [&] {
        REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished; }, 30000));
        for (int f = 0; f < cnc->sender()->fileCount(); ++f) {
            const auto c = cutSegments(cnc->sender()->file(f).text, 0, toBoard);
            cut.insert(cut.end(), c.begin(), c.end());
        }
    };
    REQUIRE(cnc->loadSectionJob(0));
    REQUIRE(cnc->startJob());
    finish();
    // Sección 2: la placa se corre y se miden sus fiduciales (automático)
    REQUIRE(cal->measureSectionFiducials(1));
    CHECK(m->sectionPlan().sections[1].fit.maxResidual < 0.05);
    REQUIRE(cnc->loadSectionJob(1));
    REQUIRE(cnc->startJob());
    finish();
    // La unión de lo cortado es el programa, colocado donde quedaron los fiduciales en la placa
    // (todo el trabajo se desplaza y gira igual que el error de X0 Y0 al taladrar)
    std::vector<geo::Point> nominalF, realF;
    for (size_t i = 0; i < 3; ++i) {
        nominalF.push_back(m->sectionPlan().fiducials[i]);
        realF.push_back(geo::Point(holes[i].u, holes[i].v));
    }
    const auto T = calib::fitRigid(nominalF, realF);
    REQUIRE(T.ok);
    CHECK(T.t.angleDeg() == doctest::Approx(-0.3).epsilon(0.05));
    const auto job = w.standardJob();
    const auto original = cutSegments(job->job.files[0].text, 0, [&](double x, double y, double &u, double &v) {
        const auto q = T.t.apply(geo::Point(x, y));
        u = q.x, v = q.y;
    });
    CHECK(covers(original, cut, 0.02));
    CHECK(covers(cut, original, 0.02));
    // Se guarda con el proyecto
    const QString path = tmp.path() + "/nominal.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.calibration.sections.fiducialsDrilledNominal);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.10: «Recargar G-code»: idéntico, un tramo cambiado, una trayectoria fuera de las secciones, más grande, deshacer y proyecto")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    // 12 cuadrados; `change` mueve el 3.º; `extra` añade uno; `big` uno enorme
    auto program = [&](const QString &name, double change, bool extra, bool big) {
        std::string g = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
        char b[200];
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 6; ++i) {
                const double x = 20 + i * 72 + (j == 0 && i == 2 ? change : 0.0), y = 20 + j * 66;
                std::snprintf(b, sizeof b, "G0 X%.3f Y%.3f\nG1 Z-1 F300\nG1 X%.3f F900\nG1 Y%.3f\nG1 X%.3f\nG1 Y%.3f\nG0 Z5\n", x, y,
                              x + 24, y + 24, x, y);
                g += b;
            }
        if (extra)
            g += "G0 X200 Y168\nG1 Z-1 F300\nG1 X230 F900\nG0 Z5\n";   // fuera de las secciones (y de la placa)
        if (big)
            g += "G0 X-20 Y-20\nG1 Z-1 F300\nG1 X480 F900\nG0 Z5\n";
        g += "M5\nM30\n";
        QFile f(tmp.path() + "/" + name);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        return f.fileName();
    };
    const QString path = program("placa.nc", 0, false, false);
    w.importGcode({path});
    // Colocación, secciones, fiduciales, alineaciones, 1a y lo hecho
    gcode::JobTransform jt;
    jt.dx = 0.5, jt.dy = -0.25;
    m->setJobTransform(jt);
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 170.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{212.0, 65.0}, {284.0, 65.0}, {248.0, 130.0}};
        p.fiducialsDrilled = true;
        p.sections[0].fit.ok = true, p.sections[0].fit.t.tx = 1.25, p.sections[0].fitSource = "fiduciales";
        p.sections[0].fiducials = {{true, 1, 2, true, 6}, {true, 3, 4, true, 6}, {true, 5, 6, true, 6}};
        const std::vector<geo::Point> none, bottom{{20.0, 0.0}, {200.0, 0.0}}, left{{0.0, 10.0}, {0.0, 120.0}};
        p.firstEdges = calib::solveEdges(none, none, bottom, left, 450, 150);
        m->setSectionPlan(p);
    }
    QTest_wait([&] { return w.sectionsView() != nullptr; });
    REQUIRE(w.sectionsView());
    const size_t pieces = w.sectionsView()->assignment.pieces.size();
    REQUIRE(pieces == 12);
    {
        auto p = m->sectionPlan();
        p.done.assign(pieces, 0);
        for (size_t i = 0; i < 6; ++i)
            p.done[i] = 1;   // la fila de abajo, hecha
        p.programKey = w.sectionsView()->programKey;
        m->setSectionPlan(p);
    }
    QTest_wait([&] { return w.sectionsView() && w.sectionsView()->assignment.doneCount == 6; });
    REQUIRE(w.sectionsView()->assignment.doneCount == 6);
    const auto before = m->sectionPlan();
    auto doneCount = [&] {
        QTest_wait([&] { return w.sectionsView() != nullptr; });
        return w.sectionsView() && w.sectionsView()->doneValid ? w.sectionsView()->assignment.doneCount : -1;
    };
    auto keepsEverything = [&] {
        const auto &p = m->sectionPlan();
        CHECK(m->jobTransform() == jt);
        CHECK(p.sections.size() == 2);
        CHECK(p.sections[1].x0 == doctest::Approx(170));
        CHECK(p.fiducials[2].y == doctest::Approx(130));
        CHECK(p.sections[0].fit.ok);
        CHECK(p.sections[0].fit.t.tx == doctest::Approx(1.25));
        CHECK(p.sections[0].fiducials.size() == 3);
        CHECK(p.firstEdges.measured);
        CHECK(p.fiducialsDrilled);
        CHECK(m->material().width == doctest::Approx(450));
    };
    auto *reload = w.findChild<QPushButton *>("recargarGcode");
    REQUIRE(reload);
    REQUIRE(w.findChild<QAction *>("archivos.recargarGcode"));
    // 1) Idéntico: todo igual y lo hecho se conserva
    w.history()->commit();
    REQUIRE(w.reloadGcode(0, path));
    CHECK(w.lastReloadSummary().contains("12 trayectorias iguales (se conservan 6 hechas), 0 nuevas o cambiadas, 0 eliminadas"));
    CHECK_FALSE(w.lastReloadSummary().contains("Avisos"));
    keepsEverything();
    CHECK(doneCount() == 6);
    // 2) Un tramo cambiado (el 3.º de abajo, hecho): solo ese queda pendiente
    w.history()->commit();
    const QString changed = program("placa_v2.nc", 0.8, false, false);
    REQUIRE(w.reloadGcode(0, changed));
    CHECK(w.lastReloadSummary().contains("11 trayectorias iguales (se conservan 5 hechas), 1 nuevas o cambiadas, 1 eliminadas"));
    CHECK(w.lastReloadSummary().contains("cambiaron o ya no están"));
    keepsEverything();
    CHECK(doneCount() == 5);
    CHECK(m->gcodePrograms()[0].name == "placa_v2.nc");
    // Deshacer: vuelve el programa anterior con sus 6 hechas
    w.history()->commit();
    w.findChild<QAction *>("edicion.deshacer")->trigger();
    CHECK(m->gcodePrograms()[0].name == "placa.nc");
    CHECK(doneCount() == 6);
    keepsEverything();
    // 3) Una trayectoria añadida fuera de las secciones: aviso violeta (y fuera de la placa)
    REQUIRE(w.reloadGcode(0, program("placa_extra.nc", 0, true, false)));
    CHECK(w.lastReloadSummary().contains("12 trayectorias iguales (se conservan 6 hechas), 1 nuevas o cambiadas"));
    CHECK(w.lastReloadSummary().contains("violeta"));
    CHECK(w.lastReloadSummary().contains("Se sale de la placa"));
    CHECK(doneCount() == 6);
    // 4) Más grande: cambio de tamaño y fuera de la placa
    REQUIRE(w.reloadGcode(0, program("placa_grande.nc", 0, false, true)));
    CHECK(w.lastReloadSummary().contains("Cambia de tamaño"));
    CHECK(w.lastReloadSummary().contains("Se sale de la placa"));
    keepsEverything();
    // 5) Guardar y reabrir conserva todo (también lo hecho del programa recargado)
    REQUIRE(w.reloadGcode(0, changed));
    const int doneNow = doneCount();
    CHECK(doneNow == 5);
    const QString proj = tmp.path() + "/recargado.adza";
    REQUIRE(saveProject(proj, *m, "x"));
    auto loaded = loadProject(proj);
    REQUIRE(loaded.ok);
    CHECK(loaded.gcode.size() == 1);
    CHECK(loaded.gcode[0].name == "placa_v2.nc");
    CHECK(loaded.jobTransform == jt);
    const auto &lp = loaded.calibration.sections;
    CHECK(lp.done == m->sectionPlan().done);
    CHECK(lp.programKey == m->sectionPlan().programKey);
    CHECK(lp.sections[0].fit.ok);
    CHECK(lp.firstEdges.measured);
    // Con el pivote «Centro de lo que corta», se avisa de que el centro cambió
    jt.pivot = gcode::JobTransform::Pivot::CutCenter;
    jt.rotationDeg = 0.5;
    m->setJobTransform(jt);
    REQUIRE(w.reloadGcode(0, program("placa_grande2.nc", 0, false, true)));
    CHECK(w.lastReloadSummary().contains("Centro de lo que corta"));
    CHECK(m->jobTransform() == jt);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.11: corte por secciones con dos programas (broca y fresa) en 3 secciones: orden, cambio con Z0, «No mezclar» e interrupción")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    auto write = [&](const QString &name, const std::string &g) {
        QFile f(tmp.path() + "/" + name);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        return f.fileName();
    };
    // «Taladros»: ranuras cortas con Ø 1; fresa: cuadrados con Ø 3,175
    std::string drill = "(T2 D=1 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n", mill = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
    char b[200];
    for (int i = 0; i < 9; ++i) {
        const double x = 20 + i * 48;
        std::snprintf(b, sizeof b, "G0 X%.3f Y60\nG1 Z-1 F300\nG1 X%.3f F600\nG0 Z5\n", x, x + 3);
        drill += b;
        std::snprintf(b, sizeof b, "G0 X%.3f Y20\nG1 Z-1 F300\nG1 X%.3f F900\nG1 Y%.3f\nG1 X%.3f\nG1 Y20\nG0 Z5\n", x, x + 20, 40.0, x);
        mill += b;
    }
    drill += "M5\nM30\n";
    mill += "M5\nM30\n";
    w.importGcode({write("taladros.nc", drill), write("fresado.nc", mill)});
    REQUIRE(m->gcodePrograms().size() == 2);
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 150.0, 300.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 160, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{200.0, 95.0}, {250.0, 95.0}, {225.0, 135.0}};
        p.fiducialsDrilled = true;
        m->setSectionPlan(p);
    }
    QTest_wait([&] { return w.sectionsView() != nullptr; });
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    auto *sim = cal->simulatedMachine();
    // Preparar: opción por defecto y el orden previsto (alternando: 3 cambios de herramienta en vez de 5)
    auto *order = w.sectionPanel()->findChild<QComboBox *>("ordenProgramas");
    REQUIRE(order);
    CHECK(order->currentText().startsWith("Automático"));
    auto *cutOrder = w.sectionPanel()->findChild<QLabel *>("ordenCorte");
    REQUIRE(cutOrder);
    CHECK(cutOrder->text().contains("3 cambios de herramienta"));
    CHECK(cutOrder->text().contains("1. Sección 1 · taladros.nc · Ø 1"));
    CHECK(cutOrder->text().contains("3. Sección 2 · fresado.nc"));
    // En cada pausa entre archivos: Z0 con la herramienta nueva (obligatorio)
    int changes = 0;
    cnc->setToolChangeHandler([&](ToolChangeDialog &d) {
        ++changes;
        d.raiseToToolChange();
        CHECK_FALSE(d.tryContinue());   // sin fijar el Z0 con la herramienta nueva no se sigue
        // Madera: el Z0 con el papel (la punta rozándolo)
        for (double step : {1.0, 0.1, 0.01}) {
            d.setJogStep(step);
            while (cnc->machineLink()->tipGap() > 0.1 + step)
                d.jog(0, 0, -d.jogStep());
        }
        d.setZWithPaper();
        return d.tryContinue();
    });
    std::vector<CutSeg> cutDrill, cutMill;
    auto toBoard = [&](double x, double y, double &u, double &v) {
        sim->cnc().machineToBoard(x + sim->cnc().wcoX(), y + sim->cnc().wcoY(), u, v);
    };
    auto collect = [&](int fromFile, int fromLine) {
        for (int f = fromFile; f < cnc->sender()->fileCount(); ++f) {
            const auto &file = cnc->sender()->file(f);
            const auto c = cutSegments(file.text, f == fromFile ? fromLine : 0, toBoard);
            auto &dst = file.name.find("taladros") != std::string::npos ? cutDrill : cutMill;
            dst.insert(dst.end(), c.begin(), c.end());
        }
    };
    auto runSection = [&](int k, std::vector<std::string> expect) {
        REQUIRE(cal->measureSectionFiducials(k));
        popup::lastMessages().clear();
        const bool loaded = cnc->loadSectionJob(k);
        if (!loaded)
            MESSAGE("sección " << k + 1 << ": " << popup::lastMessages().join(" | ").toStdString());
        REQUIRE(loaded);
        REQUIRE(cnc->sender()->fileCount() == static_cast<int>(expect.size()));
        for (size_t i = 0; i < expect.size(); ++i) {
            CHECK(cnc->sender()->file(static_cast<int>(i)).name.find(expect[i]) != std::string::npos);
            if (i > 0) {
                CHECK(cnc->sender()->file(static_cast<int>(i)).recalibrateZ);
                CHECK(cnc->sender()->file(static_cast<int>(i)).beforeRunning.find("y fije el Z0 con ella") != std::string::npos);
            }
        }
        REQUIRE(cnc->startJob());
        const bool ok = QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished && !cnc->sender()->busy(); }, 60000);
        if (!ok)
            MESSAGE("estado " << static_cast<int>(cnc->sender()->state()) << " cambios " << changes << " consola: "
                              << cnc->findChild<QPlainTextEdit *>("consola")->toPlainText().right(1500).toStdString());
        REQUIRE(ok);
        collect(0, 0);
    };
    // Sección 1: taladros y fresado; sección 2 empieza con la fresa (la última); la 3, con la broca
    runSection(0, {"taladros", "fresado"});
    CHECK(changes == 1);
    CHECK(m->sectionPlan().lastCutProgram == 1);
    // Sección 2: se interrumpe a mitad del primero (fresado) y se vuelve a cargar: sigue con la fresa
    REQUIRE(cal->measureSectionFiducials(1));
    REQUIRE(cnc->loadSectionJob(1));
    CHECK(cnc->sender()->file(0).name.find("fresado") != std::string::npos);
    speed->setCurrentIndex(speed->findData(5));
    const int rows = static_cast<int>(cnc->sender()->rows().size());
    REQUIRE(cnc->startJob());
    REQUIRE(QTest_wait([&] { return cnc->sender()->sentRows() > rows / 4; }, 60000));
    cnc->stopJob();
    QTest_wait([&] { return !cnc->sender()->busy(); }, 10000);
    int lastDone = 0;
    for (const auto &r : cnc->sender()->rows())
        if (r.state == SenderRow::Done)
            lastDone = std::max(lastDone, r.line);
    {
        const auto part = cutSegments(cnc->sender()->file(0).text, lastDone, toBoard);
        cutMill.insert(cutMill.end(), part.begin(), part.end());
    }
    speed->setCurrentIndex(speed->findData(1000));
    CHECK(m->sectionPlan().lastCutProgram == 1);
    REQUIRE(cnc->loadSectionJob(1));
    REQUIRE(cnc->sender()->fileCount() == 2);
    CHECK(cnc->sender()->file(0).name.find("fresado") != std::string::npos);
    REQUIRE(cnc->startJob());
    REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished && !cnc->sender()->busy(); }, 60000));
    collect(0, 0);
    CHECK(m->sectionPlan().lastCutProgram == 0);
    runSection(2, {"taladros", "fresado"});
    // La unión de lo cortado = cada programa original
    const auto job = w.standardJob();
    auto identity = [](double x, double y, double &u, double &v) { u = x, v = y; };
    const auto origDrill = cutSegments(job->job.files[0].text, 0, identity), origMill = cutSegments(job->job.files[1].text, 0, identity);
    CHECK(covers(origDrill, cutDrill, 0.02));
    CHECK(covers(cutDrill, origDrill, 0.02));
    CHECK(covers(origMill, cutMill, 0.02));
    CHECK(covers(cutMill, origMill, 0.02));

    // «No mezclar» la broca: todos los taladros primero, en las tres secciones
    {
        auto p = m->sectionPlan();
        p.done.clear();
        p.programKey.clear();
        p.lastCutProgram = -1;
        p.lastCutTool = 0;
        for (auto &s : p.sections)
            s.cut = false;
        m->setSectionPlan(p);
    }
    // (desde la v0.12.4, «No mezclar» es la estrategia «Por operación»)
    auto *strategy = w.sectionPanel()->findChild<QComboBox *>("estrategiaCorte");
    REQUIRE(strategy);
    strategy->setCurrentIndex(1);
    CHECK(m->sectionPlan().strategy == calib::SectionPlan::Strategy::ByOperation);
    QTest_wait([&] { return w.sectionPanel()->findChild<QLabel *>("ordenCorte")->text().contains("3. Sección 3 · taladros.nc"); });
    CHECK(cutOrder->text().contains("1. Sección 1 · taladros.nc"));
    CHECK(cutOrder->text().contains("3. Sección 3 · taladros.nc"));
    CHECK(cutOrder->text().contains("4. Sección 1 · fresado.nc"));
    runSection(0, {"taladros"});
    // La fresa en la sección 1 antes de acabar los taladros de las otras: pide confirmación (por defecto, no)
    // (desde la v0.12.4 se avisa en la consola y no se bloquea)
    REQUIRE(cnc->loadSectionJob(0));
    CHECK(cnc->sender()->file(0).name.find("fresado") != std::string::npos);
    CHECK(cnc->findChild<QPlainTextEdit *>("consola")->toPlainText().contains("según el plan de corte, lo siguiente era la sección 2"));
    // La sección 2: solo los taladros
    REQUIRE(cal->measureSectionFiducials(1));
    REQUIRE(cnc->loadSectionJob(1));
    CHECK(cnc->sender()->fileCount() == 1);
    CHECK(cnc->sender()->file(0).name.find("taladros") != std::string::npos);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.12: colocación por programa en Preparar: mover uno no mueve el otro ni invalida lo hecho del otro; Recargar la conserva")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    auto write = [&](const QString &name, double y) {
        std::string g = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
        char b[200];
        for (int i = 0; i < 5; ++i) {
            const double x = 20 + i * 80;
            std::snprintf(b, sizeof b, "G0 X%.3f Y%.3f\nG1 Z-1 F300\nG1 X%.3f F900\nG0 Z5\n", x, y, x + 30);
            g += b;
        }
        g += "M5\nM30\n";
        QFile f(tmp.path() + "/" + name);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        return f.fileName();
    };
    const QString pa = write("a.nc", 20), pb = write("b.nc", 60);
    w.importGcode({pa, pb});
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 170.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{212.0, 95.0}, {284.0, 95.0}, {248.0, 130.0}};
        m->setSectionPlan(p);
    }
    auto *panel = w.findChild<GcodeJobPanel *>();
    REQUIRE(panel);
    auto *list = panel->findChild<QTreeWidget *>("listaGcode");
    auto *dx = panel->findChild<QDoubleSpinBox *>("desplazarX");
    auto *dy = panel->findChild<QDoubleSpinBox *>("desplazarY");
    auto *all = panel->findChild<QCheckBox *>("colocacionTodos");
    REQUIRE(list);
    REQUIRE(dx);
    REQUIRE(all);
    CHECK_FALSE(all->isHidden());
    // Lo hecho: los 10 trozos (5 de cada programa)
    QTest_wait([&] { return w.sectionsView() != nullptr; });
    REQUIRE(w.sectionsView()->assignment.pieces.size() == 10);
    {
        auto p = m->sectionPlan();
        p.done.assign(10, 1);
        p.programKey = w.sectionsView()->programKey;
        m->setSectionPlan(p);
    }
    auto doneOf = [&](int program) {
        QTest_wait([&] { return w.sectionsView() != nullptr; });
        const auto &v = *w.sectionsView();
        if (!v.doneValid)
            return -1;
        int n = 0;
        for (size_t i = 0; i < v.assignment.pieces.size(); ++i)
            n += v.assignment.pieces[i].program == program && m->sectionPlan().done.size() > i && m->sectionPlan().done[i];
        return n;
    };
    REQUIRE(doneOf(0) == 5);
    REQUIRE(doneOf(1) == 5);
    // b, elegido en la lista: se mueve 12 mm en X; a no se mueve
    list->setCurrentItem(list->topLevelItem(1));
    CHECK(panel->findChild<QLabel *>("colocacionDe")->text().contains("b.nc"));
    w.history()->commit();
    dx->setValue(12);
    CHECK(m->programTransform(1).dx == doctest::Approx(12));
    CHECK(m->programTransform(0).identity());
    {
        const auto job = w.standardJob();
        double x0, y0, x1, y1;
        REQUIRE(gcode::feedBounds(*job->programs[0], x0, y0, x1, y1));
        CHECK(x0 == doctest::Approx(20));
        REQUIRE(gcode::feedBounds(*job->programs[1], x0, y0, x1, y1));
        CHECK(x0 == doctest::Approx(32));
    }
    // Lo hecho de a se conserva; lo de b (se movió) queda por hacer
    CHECK(doneOf(0) == 5);
    CHECK(doneOf(1) == 0);
    // Las secciones lo cortan donde está: el corte de la sección 1 lleva b desplazado
    {
        auto p = m->sectionPlan();
        p.sections[0].fit.ok = true;   // colocación nominal de la placa (giro 0, desplazamiento 0)
        m->setSectionPlan(p);
    }
    REQUIRE(w.cncPage()->loadSectionJob(0));
    bool sawB = false;
    for (int f = 0; f < w.cncPage()->sender()->fileCount(); ++f)
        sawB = sawB || QString::fromStdString(w.cncPage()->sender()->file(f).text).contains("X32");
    CHECK(sawB);
    // Deshacer: b vuelve y lo hecho de b también
    w.history()->commit();
    w.findChild<QAction *>("edicion.deshacer")->trigger();
    CHECK(m->programTransform(1).identity());
    CHECK(doneOf(1) == 5);
    w.findChild<QAction *>("edicion.rehacer")->trigger();
    CHECK(m->programTransform(1).dx == doctest::Approx(12));
    // «Aplicar a todos»: el desplazamiento se suma a cada uno
    all->setChecked(true);
    dy->setValue(4);
    CHECK(m->programTransform(0).dy == doctest::Approx(4));
    CHECK(m->programTransform(1).dy == doctest::Approx(4));
    CHECK(m->programTransform(1).dx == doctest::Approx(12));
    CHECK(m->programTransform(0).dx == doctest::Approx(0));
    all->setChecked(false);
    // En el visor: Mayús + arrastrar el programa a (y = 20) lo mueve 10 mm a la derecha; b no se mueve
    {
        w.showTab(MainWindow::TabPrepare);
        auto *v = w.viewer();
        const QTransform t = v->worldToScreen();
        const QPointF from = t.map(QPointF(35, 24)), to = t.map(QPointF(45, 24));
        const double before0 = m->programTransform(0).dx, before1 = m->programTransform(1).dx;
        w.history()->commit();
        QMouseEvent press(QEvent::MouseButtonPress, from, v->mapToGlobal(from), Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(v, &press);
        for (int k = 1; k <= 4; ++k) {
            const QPointF q = from + (to - from) * (k / 4.0);
            QMouseEvent move(QEvent::MouseMove, q, v->mapToGlobal(q), Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
            QApplication::sendEvent(v, &move);
        }
        QMouseEvent release(QEvent::MouseButtonRelease, to, v->mapToGlobal(to), Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
        QApplication::sendEvent(v, &release);
        CHECK(m->programTransform(0).dx == doctest::Approx(before0 + 10).epsilon(0.01));
        CHECK(m->programTransform(1).dx == doctest::Approx(before1));
        CHECK(panel->placementTarget() == 0);   // queda elegido en la lista
        w.history()->commit();
        w.findChild<QAction *>("edicion.deshacer")->trigger();
        CHECK(m->programTransform(0).dx == doctest::Approx(before0));
    }
    // Recargar b conserva su colocación
    REQUIRE(w.reloadGcode(1, pb));
    CHECK(m->programTransform(1).dx == doctest::Approx(12));
    CHECK(m->programTransform(1).dy == doctest::Approx(4));
    // Se guarda con el proyecto
    const QString path = tmp.path() + "/dos.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.gcode[1].transform.dx == doctest::Approx(12));
    CHECK(loaded.gcode[0].transform.dx == doctest::Approx(0));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.11.13: corte largo con los 3 fiduciales en línea en la franja de cruce de dos secciones (giro 0,4°)")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 540;
    mat.height = 190;
    mat.thickness = 18;
    m->setMaterial(mat);
    {
        std::string g = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
        char b[200];
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 7; ++i) {
                const double x = 20 + i * 72 + (i >= 3 ? 50 : 0), y = 30 + j * 100;   // cada uno entero en una sección
                std::snprintf(b, sizeof b, "G0 X%.3f Y%.3f\nG1 Z-1 F300\nG1 X%.3f F900\nG1 Y%.3f\nG1 X%.3f\nG1 Y%.3f\nG0 Z5\n", x, y,
                              x + 24, y + 24, x, y);
                g += b;
            }
        g += "M5\nM30\n";
        QFile f(tmp.path() + "/larga.nc");
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        w.importGcode({f.fileName()});
    }
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 260.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -5, s.w = 280, s.h = 200;
            p.sections.push_back(s);
        }
        p.fiducialDiameter = 6;
        p.fiducialsDrilled = true;
        m->setSectionPlan(p);
    }
    // «Sugerir»: a lo largo de la franja de 20 mm donde se cruzan las dos secciones
    w.sectionPanel()->findChild<QPushButton *>("sugerirFiduciales")->click();
    const auto fids = m->sectionPlan().fiducials;
    REQUIRE(fids.size() == 3);
    for (const auto &f : fids)
        CHECK(f.x == doctest::Approx(270));
    CHECK(fids[2].y - fids[0].y > 150);
    // El plan es válido (sin «casi alineados») y el panel dice la precisión
    QTest_wait([&] { return w.sectionsView() != nullptr; });
    REQUIRE(w.sectionsView());
    for (const auto &d : w.sectionsView()->planDiagnostics)
        CHECK_MESSAGE(d.severity != Severity::Error, d.message);
    CHECK(w.sectionPanel()->findChild<QLabel *>("precisionFiduciales")->text().contains("error estimado en el extremo"));
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    auto *sim = cal->simulatedMachine();
    std::vector<CutSeg> cut;
    auto toBoard = [&](double x, double y, double &u, double &v) {
        sim->cnc().machineToBoard(x + sim->cnc().wcoX(), y + sim->cnc().wcoY(), u, v);
    };
    for (int k = 0; k < 2; ++k) {
        // La placa colocada para la sección, girada 0,4°; guiado desde F1
        cal->placeSimulatedSection(k);
        auto world = sim->cnc().world();
        world.angleDeg = 0.4;
        sim->setWorld(world);
        double x, y;
        sim->cnc().boardToMachine(fids[0].x, fids[0].y, x, y);
        sim->cnc().setMachinePosition(x + 0.3, y - 0.2, sim->cnc().mz());
        REQUIRE(cal->startGuidedFiducials(k, 0));
        REQUIRE(cal->confirmGuidedFiducial());
        REQUIRE(cal->confirmGuidedFiducial());
        const auto &fit = m->sectionPlan().sections[static_cast<size_t>(k)].fit;
        REQUIRE(fit.ok);
        CHECK(fit.maxResidual < 0.05);
        CHECK(fit.t.angleDeg() == doctest::Approx(0.4).epsilon(0.02));
        CHECK(cal->findChild<QLabel *>("ajusteSeccion")->text().contains("error estimado en el extremo"));
        REQUIRE(cnc->loadSectionJob(k));
        REQUIRE(cnc->startJob());
        REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished && !cnc->sender()->busy(); }, 60000));
        for (int f = 0; f < cnc->sender()->fileCount(); ++f) {
            const auto c = cutSegments(cnc->sender()->file(f).text, 0, toBoard);
            cut.insert(cut.end(), c.begin(), c.end());
        }
    }
    const auto job = w.standardJob();
    const auto original = cutSegments(job->job.files[0].text, 0, [](double x, double y, double &u, double &v) { u = x, v = y; });
    CHECK(covers(original, cut, 0.03));
    CHECK(covers(cut, original, 0.03));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.12.0: secciones: taladros antes que el fresado, sin pausa con la misma herramienta y volver a cortar lo hecho")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 250;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    auto write = [&](const QString &name, const std::string &g) {
        QFile f(tmp.path() + "/" + name);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        return f.fileName();
    };
    // Como el del usuario: primero el fresado (T5 Ø3), después las perforaciones con picoteo (T33 Ø3,5),
    // y otro fresado con la misma fresa
    const std::string head = "G90 G94\nG17\nG21\nG28 G91 Z0\nG90\n";
    std::string fres = "(T5 D=3 CR=0 - ZMIN=-1 - fresa con punta plana)\n" + head + "T5\nS5000 M3\nG0 X20 Y20\nZ15\nG0 Z5\n"
                       "G1 Z-1 F300\nX80 F1000\nY60\nX20\nY20\nG0 Z5\nM5\nM30\n";
    std::string perf = "(T33 D=3.5 CR=0 TAPER=118deg - ZMIN=-3 - taladrar)\n" + head + "T33\nS3000 M3\nG0 X40 Y100\nZ15\nG0 Z5\n";
    for (double x : {40.0, 70.0, 100.0})
        perf += "G0 X" + std::to_string(x) + " Y100\nG1 Z-1 F500\nG0 Z-0.5\nG1 Z-2 F500\nG0 Z-1.5\nG1 Z-3 F500\nG0 Z5\n";
    perf += "M5\nM30\n";
    std::string fres2 = "(T5 D=3 CR=0 - ZMIN=-1 - fresa con punta plana)\n" + head + "T5\nS5000 M3\nG0 X120 Y20\nZ15\nG0 Z5\n"
                        "G1 Z-1 F300\nX180 F1000\nY60\nX120\nY20\nG0 Z5\nM5\nM30\n";
    w.importGcode({write("fresado.nc", fres), write("perforaciones.nc", perf), write("fresado2.nc", fres2)});
    REQUIRE(m->gcodePrograms().size() == 3);
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        calib::Section s;
        s.x0 = 0, s.y0 = -15, s.w = 250, s.h = 180;
        p.sections.push_back(s);
        p.fiducials = {{60.0, 130.0}, {150.0, 130.0}, {210.0, 90.0}};
        p.fiducialsDrilled = true;
        m->setSectionPlan(p);
    }
    QTest_wait([&] { return w.sectionsView() != nullptr; });
    auto *order = w.sectionPanel()->findChild<QComboBox *>("ordenProgramas");
    CHECK(order->currentText().startsWith("Automático"));
    auto *cutOrder = w.sectionPanel()->findChild<QLabel *>("ordenCorte");
    CHECK(cutOrder->text().contains("1 cambios de herramienta"));
    CHECK(cutOrder->text().contains("1. Sección 1 · perforaciones.nc · Ø 3.500 mm · taladros"));
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    // Contacto en la pared a 1,2 mm y taladrado de los fiduciales a 1,2 + 1 + 1 = 3,2 mm
    auto *contact = cal->findChild<QDoubleSpinBox *>("contactoPared");
    REQUIRE(contact);
    CHECK(contact->value() == doctest::Approx(1.2));
    CHECK(cal->findChild<QLabel *>("infoTaladrado")->text().contains("Profundidad 3.20 mm"));
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    int changes = 0;
    cnc->setToolChangeHandler([&](ToolChangeDialog &d) {
        ++changes;
        d.raiseToToolChange();
        for (double step : {1.0, 0.1, 0.01}) {
            d.setJogStep(step);
            while (cnc->machineLink()->tipGap() > 0.1 + step)
                d.jog(0, 0, -d.jogStep());
        }
        d.setZWithPaper();
        return d.tryContinue();
    });
    REQUIRE(cal->measureSectionFiducials(0));
    REQUIRE(cnc->loadSectionJob(0));
    // Taladros primero; después los dos fresados seguidos (misma fresa: sin cambio ni Z0)
    REQUIRE(cnc->sender()->fileCount() == 3);
    CHECK(cnc->sender()->file(0).name.find("perforaciones") != std::string::npos);
    CHECK(cnc->sender()->file(1).name.find("fresado") != std::string::npos);
    CHECK(cnc->sender()->file(1).toolChange);
    CHECK_FALSE(cnc->sender()->file(2).toolChange);
    CHECK_FALSE(cnc->sender()->file(2).recalibrateZ);
    REQUIRE(cnc->startJob());
    REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished && !cnc->sender()->busy(); }, 60000));
    CHECK(changes == 1);   // solo broca → fresa
    CHECK(m->sectionPlan().sections[0].cut);
    // Volver a mandarla: se avisa y se pregunta (por defecto no), nunca se bloquea sin preguntar
    popup::lastMessages().clear();
    CHECK_FALSE(cnc->loadSectionJob(0));
    CHECK(popup::lastMessages().join("\n").contains("ya está cortada"));
    CHECK(popup::lastMessages().join("\n").contains("¿Volver a cortarla entera?"));
    // «Incluir lo ya hecho»: se carga entera
    auto *redo = cal->findChild<QCheckBox *>("incluirHecho");
    REQUIRE(redo);
    redo->setChecked(true);
    REQUIRE(cnc->loadSectionJob(0));
    CHECK(cnc->sender()->fileCount() == 3);
    redo->setChecked(false);
    // El contacto se guarda con el proyecto
    contact->setValue(1.5);
    const QString path = tmp.path() + "/v0120.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.calibration.sections.wallContact == doctest::Approx(1.5));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.12.1: grupos en Preparar (campos, Mayús + arrastrar, lo hecho del otro grupo) y profundidad de los fiduciales")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    auto write = [&](const QString &name, double x0, double y) {
        std::string g = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
        char b[200];
        for (int i = 0; i < 3; ++i) {
            const double x = x0 + i * 40;
            std::snprintf(b, sizeof b, "G0 X%.3f Y%.3f\nG1 Z-1 F300\nG1 X%.3f F900\nG0 Z5\n", x, y, x + 20);
            g += b;
        }
        g += "M5\nM30\n";
        QFile f(tmp.path() + "/" + name);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        return f.fileName();
    };
    w.importGcode({write("fresado.nc", 20, 30), write("perforaciones.nc", 20, 60), write("fresado_espejo.nc", 260, 30)});
    m->setProgramGroup(0, "Original");
    m->setProgramGroup(1, "Original");
    m->setProgramGroup(2, "Espejado");
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 170.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{212.0, 110.0}, {284.0, 110.0}, {248.0, 135.0}};
        m->setSectionPlan(p);
    }
    QTest_wait([&] { return w.sectionsView() != nullptr; });
    const size_t pieces = w.sectionsView()->assignment.pieces.size();
    REQUIRE(pieces == 9);
    {
        auto p = m->sectionPlan();
        p.done.assign(pieces, 1);
        p.programKey = w.sectionsView()->programKey;
        m->setSectionPlan(p);
    }
    auto doneOf = [&](int program) {
        QTest_wait([&] { return w.sectionsView() != nullptr; });
        const auto &v = *w.sectionsView();
        if (!v.doneValid)
            return -1;
        int n = 0;
        for (size_t i = 0; i < v.assignment.pieces.size(); ++i)
            n += v.assignment.pieces[i].program == program && m->sectionPlan().done.size() > i && m->sectionPlan().done[i];
        return n;
    };
    auto *panel = w.findChild<GcodeJobPanel *>();
    auto *list = panel->findChild<QTreeWidget *>("listaGcode");
    auto *dx = panel->findChild<QDoubleSpinBox *>("desplazarX");
    auto *only = panel->findChild<QCheckBox *>("colocacionSoloPrograma");
    REQUIRE(only);
    CHECK(list->topLevelItem(0)->text(4) == "Original");
    CHECK(list->topLevelItem(2)->text(4) == "Espejado");
    // Elegido un programa del grupo: los campos mueven el grupo entero
    list->setCurrentItem(list->topLevelItem(1));
    CHECK(panel->findChild<QLabel *>("colocacionDe")->text().contains("grupo «Original»"));
    CHECK_FALSE(only->isHidden());
    w.history()->commit();
    dx->setValue(7);
    CHECK(m->groupTransform("Original").dx == doctest::Approx(7));
    CHECK(m->programTransform(0).identity());
    CHECK(m->programTransform(1).identity());
    {
        const auto job = w.standardJob();
        double x0, y0, x1, y1;
        REQUIRE(gcode::feedBounds(*job->programs[0], x0, y0, x1, y1));
        CHECK(x0 == doctest::Approx(27));
        REQUIRE(gcode::feedBounds(*job->programs[1], x0, y0, x1, y1));
        CHECK(x0 == doctest::Approx(27));
        REQUIRE(gcode::feedBounds(*job->programs[2], x0, y0, x1, y1));
        CHECK(x0 == doctest::Approx(260));
    }
    // Lo hecho del grupo movido queda por hacer; el del otro grupo se conserva
    CHECK(doneOf(0) == 0);
    CHECK(doneOf(1) == 0);
    CHECK(doneOf(2) == 3);
    // «Mover solo este programa»: solo el suyo
    only->setChecked(true);
    dx->setValue(2);
    CHECK(m->programTransform(1).dx == doctest::Approx(2));
    CHECK(m->programTransform(0).identity());
    only->setChecked(false);
    // Mayús + arrastrar uno del grupo mueve el grupo entero
    {
        w.history()->commit();
        w.showTab(MainWindow::TabPrepare);
        auto *v = w.viewer();
        const QTransform t = v->worldToScreen();
        const QPointF from = t.map(QPointF(37, 30)), to = t.map(QPointF(47, 30));
        const double g0 = m->groupTransform("Original").dx;
        QMouseEvent press(QEvent::MouseButtonPress, from, v->mapToGlobal(from), Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(v, &press);
        for (int k = 1; k <= 4; ++k) {
            const QPointF q = from + (to - from) * (k / 4.0);
            QMouseEvent move(QEvent::MouseMove, q, v->mapToGlobal(q), Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
            QApplication::sendEvent(v, &move);
        }
        QMouseEvent release(QEvent::MouseButtonRelease, to, v->mapToGlobal(to), Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
        QApplication::sendEvent(v, &release);
        CHECK(m->groupTransform("Original").dx == doctest::Approx(g0 + 10).epsilon(0.01));
        CHECK(m->programTransform(0).identity());
        CHECK(m->groupTransform("Espejado").identity());
    }
    // Profundidad de los fiduciales: automática (3,2), a mano, y avisos
    auto *cal = w.calibrationPage();
    w.showTab(MainWindow::TabCnc);
    cal->selectProbe(1);
    auto *depth = cal->findChild<QDoubleSpinBox *>("profundidadFiduciales");
    REQUIRE(depth);
    CHECK(depth->value() == 0);
    CHECK(depth->specialValueText() == "automática");
    CHECK(cal->fiducialDrillDepthMm() == doctest::Approx(3.2));
    depth->setValue(2.0);
    CHECK(cal->fiducialDrillDepthMm() == doctest::Approx(2.0));
    CHECK(cal->findChild<QLabel *>("infoTaladrado")->text().contains("no llega a tocar la pared"));
    depth->setValue(25);
    CHECK(cal->findChild<QLabel *>("infoTaladrado")->text().contains("atraviesa la placa"));
    depth->setValue(4.5);
    CHECK_FALSE(cal->findChild<QLabel *>("infoTaladrado")->text().contains("no llega"));
    {
        auto p = m->sectionPlan();
        const std::vector<geo::Point> none, bottom{{20.0, 0.0}, {200.0, 0.0}}, left{{0.0, 10.0}, {0.0, 120.0}};
        p.firstEdges = calib::solveEdges(none, none, bottom, left, 450, 150);
        m->setSectionPlan(p);
    }
    REQUIRE(w.cncPage()->loadFiducialDrillJob());
    CHECK(QString::fromStdString(w.cncPage()->sender()->file(0).text).contains("Z-4.5"));
    CHECK(m->sectionPlan().drillDepth == doctest::Approx(4.5));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.12.2: ensayo con la máquina simulada separado de lo real (no se guarda) y «Olvidar» en Dispositivo")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    CalibrationPage::setRehearsalOnSimulator(true);
    MainWindow w;
    setupTwoSections(w, tmp);
    auto *m = w.model();
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    // Lo real: la sección 1 alineada (medida antes en la máquina real)
    {
        auto p = m->sectionPlan();
        p.sections[0].fit.ok = true;
        p.sections[0].fit.t.tx = 1.5;
        p.sections[0].fitSource = "real";
        m->setSectionPlan(p);
    }
    const QString realPath = tmp.path() + "/real.adza";
    REQUIRE(saveProject(realPath, *m, "x"));
    CHECK_FALSE(m->rehearsal());
    auto *info = cal->findChild<QLabel *>("estadoEnsayo");
    REQUIRE(info);
    CHECK(info->isHidden());
    // Primera medición con la simulada: pregunta (por defecto, partir de lo real) y empieza el ensayo
    popup::lastMessages().clear();
    REQUIRE(cal->measureSectionFiducials(1));
    CHECK(popup::lastMessages().join("\n").contains("Va a trabajar con la máquina simulada"));
    CHECK(m->rehearsal());
    CHECK_FALSE(info->isHidden());
    CHECK(m->sectionPlan().sections[0].fitSource == "real");        // copiado de lo real
    CHECK(m->sectionPlan().sections[1].fitSource == "fiduciales");  // medido en el ensayo
    // Cortar en el ensayo
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    REQUIRE(cnc->loadSectionJob(1));
    REQUIRE(cnc->startJob());
    REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished && !cnc->sender()->busy(); }, 60000));
    CHECK(m->sectionPlan().sections[1].cut);
    // Guardar durante el ensayo: se guarda lo real, nada del ensayo
    const QString path = tmp.path() + "/durante.adza";
    REQUIRE(saveProject(path, *m, "x"));
    {
        auto r = loadProject(path);
        REQUIRE(r.ok);
        const auto &s = r.calibration.sections;
        CHECK_FALSE(s.sections[1].cut);
        CHECK_FALSE(s.sections[1].fit.ok);
        CHECK(s.done.empty());
        CHECK(s.sections[0].fitSource == "real");
        CHECK(s.lastFitSource.empty());
    }
    // Al acabar el ensayo (máquina real): vuelve lo real tal cual
    m->endRehearsal();
    CHECK_FALSE(m->rehearsal());
    CHECK(info->isHidden());
    CHECK_FALSE(m->sectionPlan().sections[1].cut);
    CHECK_FALSE(m->sectionPlan().sections[1].fit.ok);
    CHECK(m->sectionPlan().sections[0].fitSource == "real");
    // Un ensayo vacío: no ve lo real, y al acabar vuelve
    m->beginRehearsal(false);
    CHECK_FALSE(m->sectionPlan().sections[0].fit.ok);
    m->endRehearsal();
    CHECK(m->sectionPlan().sections[0].fit.ok);
    // «Olvidar» en Dispositivo (con deshacer)
    CalibrationPage::setRehearsalOnSimulator(false);
    {
        auto p = m->sectionPlan();
        p.sections[1].cut = true;
        p.fiducialsDrilled = true;
        m->setSectionPlan(p);
    }
    REQUIRE(cal->findChild<QToolButton *>("menuOlvidar"));
    w.history()->commit();
    REQUIRE(cal->forgetCutHere(-1));
    CHECK_FALSE(m->sectionPlan().sections[1].cut);
    w.history()->commit();
    REQUIRE(cal->forgetMeasurementsHere(0));
    CHECK_FALSE(m->sectionPlan().sections[0].fit.ok);
    CHECK(m->sectionPlan().fiducialsDrilled);   // de una sección: la marca de taladrados se queda
    w.history()->commit();
    w.findChild<QAction *>("edicion.deshacer")->trigger();
    CHECK(m->sectionPlan().sections[0].fitSource == "real");
    REQUIRE(cal->forgetMeasurementsHere(-1));
    CHECK_FALSE(m->sectionPlan().sections[0].fit.ok);
    CHECK_FALSE(m->sectionPlan().fiducialsDrilled);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.12.3: desfase sonda↔fresa: se calibra solo con los fiduciales recién taladrados y se aplica; repetibilidad")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    setupTwoSections(w, tmp);
    auto *m = w.model();
    {
        auto p = m->sectionPlan();
        p.fiducialsDrilled = false;
        m->setSectionPlan(p);
    }
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    auto *sim = cal->simulatedMachine();
    auto *speed = cnc->findChild<QComboBox *>("velocidadEnvio");
    speed->setCurrentIndex(speed->findData(1000));
    CHECK(cal->probeOffset().isNull());
    CHECK(cal->findChild<QLabel *>("desfaseSonda")->text().contains("sin calibrar"));
    // La sonda está descentrada 0,8 mm en X y −0,3 en Y respecto a la fresa
    sim->cnc().setProbeOffset(0.8, -0.3);
    cal->placeSimulatedSection(-1);
    cal->setDrillWithoutEdges(true);
    REQUIRE(cnc->loadFiducialDrillJob());
    REQUIRE(cnc->startJob());
    REQUIRE(QTest_wait([&] { return cnc->sender()->state() == JobSender::State::Finished && !cnc->sender()->busy(); }, 60000));
    const auto holes = sim->cnc().world().holes;
    REQUIRE(holes.size() == 3);
    auto holeWork = [&](int i) {
        double x, y;
        sim->cnc().boardToMachine(holes[static_cast<size_t>(i)].u, holes[static_cast<size_t>(i)].v, x, y);
        return QPointF(x - sim->cnc().wcoX(), y - sim->cnc().wcoY());
    };
    // Sin mover la placa: la sonda sobre F1 (el husillo, desplazado lo que está la bola)
    {
        double x, y;
        sim->cnc().boardToMachine(holes[0].u, holes[0].v, x, y);
        sim->cnc().setMachinePosition(x - 0.8 + 0.2, y + 0.3 - 0.1, sim->cnc().mz());
    }
    popup::lastMessages().clear();
    CalibrationPage::setProbeCalibrationAutoAnswer(1);   // el operador responde que la placa NO se movió
    REQUIRE(cal->startGuidedFiducials(0, 0));
    REQUIRE(cal->confirmGuidedFiducial());
    REQUIRE(cal->confirmGuidedFiducial());
    CalibrationPage::setProbeCalibrationAutoAnswer(-1);
    CHECK(popup::lastMessages().join("\n").contains("¿La placa NO se ha movido desde que taladraste los fiduciales?"));
    CHECK(popup::lastMessages().join("\n").contains("Desfase medido: X 0.8"));
    // Calibrado y guardado en el perfil
    CHECK(cal->probeOffset().x() == doctest::Approx(0.8).epsilon(0.02));
    CHECK(cal->probeOffset().y() == doctest::Approx(-0.3).epsilon(0.05));
    CHECK(cal->findChild<QLabel *>("desfaseSonda")->text().contains("calibrado"));
    // La alineación ya va corregida: lleva cada fiducial de la placa a donde está de verdad el agujero
    const auto &s0 = m->sectionPlan().sections[0];
    REQUIRE(s0.fit.ok);
    CHECK(s0.fit.maxResidual < 0.05);
    for (int i = 0; i < 3; ++i) {
        const auto pr = s0.fit.t.apply(m->sectionPlan().fiducials[static_cast<size_t>(i)]);
        const QPointF h = holeWork(i);
        // (los fiduciales taladrados sin medir bordes caen donde cayeron: el ajuste los lleva a ellos)
        CHECK(std::hypot(s0.fiducials[static_cast<size_t>(i)].x - h.x(), s0.fiducials[static_cast<size_t>(i)].y - h.y()) < 0.02);
        (void)pr;
    }
    // Una segunda medición (otra sección) ya no vuelve a calibrar: se aplica lo guardado
    popup::lastMessages().clear();
    REQUIRE(cal->measureSectionFiducials(1));
    CHECK_FALSE(popup::lastMessages().join("\n").contains("Desfase medido"));
    for (int i = 0; i < 3; ++i) {
        const auto &f = m->sectionPlan().sections[1].fiducials[static_cast<size_t>(i)];
        const QPointF h = holeWork(i);
        CHECK(std::hypot(f.x - h.x(), f.y - h.y()) < 0.03);
    }
    // Repetibilidad: 5 medidas del F1 sin mover nada
    {
        double x, y;
        sim->cnc().boardToMachine(holes[0].u, holes[0].v, x, y);
        sim->cnc().setMachinePosition(x - 0.8, y + 0.3, sim->cnc().mz());
    }
    double maxDev = 1, stdDev = 1;
    REQUIRE(cal->probeRepeatability(1, 0, 5, maxDev, stdDev));
    CHECK(maxDev < 0.01);
    CHECK(cal->findChild<QLabel *>("resultadoCalibracion")->text().contains("Repetibilidad"));
    // Olvidar el desfase
    REQUIRE(cal->saveProbeOffset(0, 0, QString()));
    CHECK(cal->probeOffset().isNull());
    // Sin confirmar (por defecto «No»): no se calibra
    auto guided = [&] {
        double x, y;
        sim->cnc().boardToMachine(holes[0].u, holes[0].v, x, y);
        sim->cnc().setMachinePosition(x - 0.8, y + 0.3, sim->cnc().mz());
        REQUIRE(cal->startGuidedFiducials(1, 0));
        REQUIRE(cal->confirmGuidedFiducial());
        REQUIRE(cal->confirmGuidedFiducial());
    };
    std::vector<geo::Point> drilled;
    for (int i = 0; i < 3; ++i)
        drilled.push_back(geo::Point(holeWork(i).x(), holeWork(i).y()));
    cal->fiducialsDrilled(drilled, false);
    popup::lastMessages().clear();
    guided();
    CHECK(popup::lastMessages().join("\n").contains("Desfase medido"));
    CHECK(cal->probeOffset().isNull());
    // Con el cero XY cambiado entre taladrar y medir: ni se pregunta
    cal->fiducialsDrilled(drilled, false);
    sim->cnc().setWorkOffset(sim->cnc().wcoX() + 2, sim->cnc().wcoY(), sim->cnc().wcoZ());
    popup::lastMessages().clear();
    CalibrationPage::setProbeCalibrationAutoAnswer(1);
    guided();
    CalibrationPage::setProbeCalibrationAutoAnswer(-1);
    CHECK_FALSE(popup::lastMessages().join("\n").contains("Desfase medido"));
    CHECK(cal->probeOffset().isNull());
    sim->cnc().setProbeOffset(0, 0);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.12.4: plan de corte en Preparar: tabla, flechas, orden automático, estrategia y el corte lo sigue")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 250;
    mat.height = 150;
    mat.thickness = 18;
    m->setMaterial(mat);
    auto write = [&](const QString &name, const std::string &g) {
        QFile f(tmp.path() + "/" + name);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        return f.fileName();
    };
    const std::string fres = "(T5 D=3 CR=0 - ZMIN=-1 - fresa)\nG21 G90\nT5\nS5000 M3\nG0 X20 Y20\nG0 Z5\nG1 Z-1 F300\nX80 F1000\nG0 Z5\nM5\nM30\n";
    const std::string perf = "(T33 D=3.5 CR=0 - ZMIN=-3 - taladrar)\nG21 G90\nT33\nS3000 M3\nG0 X40 Y100\nG0 Z5\nG1 Z-3 F500\nG0 Z5\nM5\nM30\n";
    w.importGcode({write("fresado.nc", fres), write("perforaciones.nc", perf)});
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        calib::Section s;
        s.x0 = 0, s.y0 = -15, s.w = 250, s.h = 180;
        p.sections.push_back(s);
        p.fiducials = {{60.0, 130.0}, {150.0, 130.0}, {210.0, 90.0}};
        p.fiducialsDrilled = true;
        p.sections[0].fit.ok = true;
        m->setSectionPlan(p);
    }
    QTest_wait([&] { return w.sectionsView() != nullptr; });
    auto *panel = w.sectionPanel();
    auto *tree = panel->findChild<QTreeWidget *>("planCorte");
    REQUIRE(tree);
    REQUIRE(tree->topLevelItemCount() == 2);
    CHECK(tree->topLevelItem(0)->text(2) == "perforaciones.nc");   // automático: taladros primero
    CHECK(tree->topLevelItem(0)->text(4) == "taladros");
    auto *summary = panel->findChild<QLabel *>("ordenCorte");
    CHECK(summary->text().contains("1 colocaciones de la placa"));
    // ↓ sobre el primero: el fresado pasa delante (a mano)
    tree->setCurrentItem(tree->topLevelItem(0));
    panel->findChild<QPushButton *>("bajarPaso")->click();
    CHECK_FALSE(m->sectionPlan().manualOrder.empty());
    CHECK(tree->topLevelItem(0)->text(2) == "fresado.nc");
    CHECK(summary->text().contains("orden a mano"));
    // El corte sigue el plan
    REQUIRE(w.cncPage()->loadSectionJob(0));
    REQUIRE(w.cncPage()->sender()->fileCount() == 2);
    CHECK(w.cncPage()->sender()->file(0).name.find("fresado") != std::string::npos);
    // Se guarda con el proyecto
    const QString path = tmp.path() + "/plan.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.calibration.sections.manualOrder == m->sectionPlan().manualOrder);
    // «Orden automático» lo devuelve; otra estrategia también olvida el orden a mano
    panel->findChild<QPushButton *>("ordenAutomatico")->click();
    CHECK(m->sectionPlan().manualOrder.empty());
    CHECK(tree->topLevelItem(0)->text(2) == "perforaciones.nc");
    REQUIRE(w.cncPage()->loadSectionJob(0));
    CHECK(w.cncPage()->sender()->file(0).name.find("perforaciones") != std::string::npos);
    auto *strategy = panel->findChild<QComboBox *>("estrategiaCorte");
    strategy->setCurrentIndex(1);
    CHECK(m->sectionPlan().strategy == calib::SectionPlan::Strategy::ByOperation);
    CHECK(loaded.calibration.sections.strategy == calib::SectionPlan::Strategy::BySection);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("0.12.5: lengüetas en Preparar: por programa, en el G-code y en el visor; sin ellas, igual que antes")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 200;
    mat.height = 120;
    mat.thickness = 18;
    m->setMaterial(mat);
    QFile f(tmp.path() + "/contorno.nc");
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("(T1 D=3 CR=0 - ZMIN=-18.5 - fresa)\nG21 G90\nS9000 M3\nG0 X10 Y10 Z5\nG1 Z-18.5 F300\nX150 F800\nY90\nX10\nY10\nG0 Z5\nM5\nM30\n");
    f.close();
    w.importGcode({f.fileName()});
    auto before = w.standardJob()->job.files[0].text;
    auto *panel = w.findChild<GcodeJobPanel *>();
    auto *tabs = panel->findChild<QCheckBox *>("lenguetas");
    REQUIRE(tabs);
    panel->findChild<QSpinBox *>("numLenguetas")->setValue(6);
    panel->findChild<QDoubleSpinBox *>("altoLenguetas")->setValue(2.0);
    CHECK(w.standardJob()->job.files[0].text == before);   // sin activar, nada
    tabs->setChecked(true);
    QTest_wait([&] { return w.standardJob() && !w.standardJob()->tabs.empty() && !w.standardJob()->tabs[0].empty(); });
    const auto job = w.standardJob();
    CHECK(job->tabs[0].size() == 6);
    CHECK(job->job.files[0].text.find("Z-16") != std::string::npos);   // −18 + 2
    CHECK(m->gcodePrograms()[0].tabs);
    CHECK(m->gcodePrograms()[0].tabCount == 6);
    // Se guarda con el proyecto
    const QString path = tmp.path() + "/lenguetas.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.gcode[0].tabs);
    CHECK(loaded.gcode[0].tabHeight == doctest::Approx(2.0));
    // Desactivarlas: el programa, como antes
    tabs->setChecked(false);
    QTest_wait([&] { return w.standardJob() && w.standardJob()->job.files[0].text == before; });
    CHECK(w.standardJob()->job.files[0].text == before);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Secciones con láser: taladros finos marcados con el haz, desfase láser↔husillo y la unión de lo cortado")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 6;
    m->setMaterial(mat);
    // Programa de láser (M4, en Z0 = foco): un contorno que cruza las dos secciones y cuadrados
    std::string g = "G21 G90 G94\nG0 Z0\nM4 S0\n";
    g += "G0 X15 Y15\nG1 X435 Y15 S800 F600\nG1 Y135\nG1 X15\nG1 Y15\nG0 X0 Y0 S0\n";
    for (int i = 0; i < 5; ++i) {
        char b[200];
        const double x = 40 + i * 80;
        std::snprintf(b, sizeof b, "G0 X%.3f Y40\nG1 X%.3f Y40 S700 F900\nG1 Y70\nG1 X%.3f\nG1 Y40\nG0 X0 Y0 S0\n", x, x + 30, x);
        g += b;
    }
    g += "M5\nM30\n";
    {
        QFile f(tmp.path() + "/mdf_laser.nc");
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        w.importGcode({f.fileName()});
    }
    w.sectionPanel()->setEnabledPlan(true);
    // Tipo de fiduciales en Preparar: al elegir «láser» el Ø pasa a uno fino
    auto *kind = w.sectionPanel()->findChild<QComboBox *>("tipoFiducialesSecciones");
    REQUIRE(kind);
    kind->setCurrentIndex(1);
    CHECK(m->sectionPlan().fiducialKind == calib::SectionPlan::FiducialKind::LaserMark);
    CHECK(m->sectionPlan().fiducialDiameter == doctest::Approx(1.0));
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 170.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{212.0, 30.0}, {284.0, 30.0}, {248.0, 125.0}};
        p.fiducialsDrilled = true;
        m->setSectionPlan(p);
    }
    auto *cal = w.calibrationPage();
    auto *cnc = w.cncPage();
    w.showTab(MainWindow::TabCnc);
    // Con fiduciales de láser: se ven los botones de marcar con el haz, no los de la sonda
    CHECK_FALSE(cal->findChild<QPushButton *>("marcarConLaser")->isHidden());
    CHECK(cal->findChild<QPushButton *>("medirDesdeAqui")->isHidden());
    CHECK(cal->findChild<QPushButton *>("medirFiducialesSeccion")->isHidden());
    // Taladros finos: con broca, pasantes (espesor + 0,3)
    CHECK(cal->fiducialDrillDepthMm() == doctest::Approx(6.3));
    CHECK_FALSE(cal->findChild<QComboBox *>("herramientaTaladro")->isEnabled());
    // «Automático» con la sonda no vale con taladros finos
    popup::lastMessages().clear();
    CHECK_FALSE(cal->measureSectionFiducials(0));
    CHECK(popup::lastMessages().join("\n").contains("márquelos a mano"));

    auto *sim = cal->simulatedMachine();
    // El láser real está a (+30, −15) del husillo
    const double trueX = 30.0, trueY = -15.0;

    // Calibración del desfase con un agujero: la broca en el agujero, después el haz centrado en él
    const double hz = sim->cnc().mz();
    sim->cnc().setMachinePosition(120.0, 80.0, hz);
    REQUIRE(cal->storeLaserCalHole());
    CHECK(cal->laserCalHoleStored());
    sim->cnc().setMachinePosition(120.0 - trueX + 0.02, 80.0 - trueY - 0.03, hz);   // centrado a ojo
    REQUIRE(cal->finishLaserCalibration());
    CHECK_FALSE(cal->laserCalHoleStored());
    CHECK(cal->laserOffset().x() == doctest::Approx(trueX - 0.02).epsilon(1e-6));
    CHECK(cal->laserOffset().y() == doctest::Approx(trueY + 0.03).epsilon(1e-6));
    CHECK(cal->findChild<QLabel *>("desfaseLaser")->text().contains("calibrado"));

    // El operador centra el haz en cada fiducial (con algo de error al centrar) y lo marca
    const double jitter[3][2] = {{0.03, -0.02}, {-0.02, 0.01}, {0.0, 0.03}};
    auto beamOn = [&](int f) {
        double x, y;
        const auto &fp = m->sectionPlan().fiducials[static_cast<size_t>(f)];
        sim->cnc().boardToMachine(fp.x, fp.y, x, y);
        sim->cnc().setMachinePosition(x - trueX + jitter[f][0], y - trueY + jitter[f][1], sim->cnc().mz());
    };
    auto mark = [&](int k) {
        beamOn(0);
        REQUIRE(cal->startLaserMarking(k, 0));
        // la máquina lleva el haz cerca del siguiente; el operador lo centra y confirma
        for (int f = 1; f < 3; ++f) {
            beamOn(f);
            REQUIRE(cal->confirmLaserMark());
        }
        const auto &s = m->sectionPlan().sections[static_cast<size_t>(k)];
        REQUIRE(s.fit.ok);
        CHECK(s.fitSource == "fiduciales (láser)");
        CHECK(s.fit.maxResidual < 0.06);
    };
    // Dónde cae el haz (placa) con cada movimiento de corte del archivo cargado
    std::vector<CutSeg> cut;
    auto collect = [&] {
        for (int f = 0; f < cnc->sender()->fileCount(); ++f) {
            const auto p = gcode::parseProgram(cnc->sender()->file(f).text, gcode::MotionLimits{});
            CHECK(cnc->sender()->file(f).text.find("G10") == std::string::npos);
            for (const auto &mv : p.moves) {
                if (mv.kind == gcode::MoveKind::Rapid || mv.spindle <= 0)
                    continue;
                CHECK(std::fabs(mv.to.z) < 1e-6);   // a la Z del foco
                double ax, ay, bx, by;
                sim->cnc().machineToBoard(mv.from.x + sim->cnc().wcoX() + trueX, mv.from.y + sim->cnc().wcoY() + trueY, ax, ay);
                sim->cnc().machineToBoard(mv.to.x + sim->cnc().wcoX() + trueX, mv.to.y + sim->cnc().wcoY() + trueY, bx, by);
                cut.push_back({ax, ay, bx, by});
            }
        }
    };
    for (int k = 0; k < 2; ++k) {
        cal->placeSimulatedSection(k);   // la placa se coloca (girada y desplazada) para la sección
        {
            // (35 mm más a la derecha: el husillo va 30 mm a la izquierda del haz y tiene que alcanzar)
            auto world = sim->cnc().world();
            world.cornerX += 35;
            sim->setWorld(world);
        }
        mark(k);
        popup::lastMessages().clear();
        const bool loaded = cnc->loadSectionJob(k);
        INFO(popup::lastMessages().join("\n").toStdString());
        REQUIRE(loaded);
        collect();
    }
    // La unión de lo que corta el haz en las dos colocaciones es el programa: el error del desfase
    // guardado (0,02 / 0,03 mm) no se nota porque marcas y corte usan el mismo
    const auto job = w.standardJob();
    std::vector<CutSeg> original;
    for (const auto &mv : gcode::parseProgram(job->job.files[0].text, gcode::MotionLimits{}).moves)
        if (mv.kind != gcode::MoveKind::Rapid && mv.spindle > 0)
            original.push_back({mv.from.x, mv.from.y, mv.to.x, mv.to.y});
    REQUIRE_FALSE(original.empty());
    // (los trozos partidos cubren cada tramo con varios: se compara por puntos de los tramos)
    auto nearSeg = [&](double x, double y, const std::vector<CutSeg> &segs, double tol) {
        for (const auto &s : segs) {
            const double vx = s.bx - s.ax, vy = s.by - s.ay, L2 = vx * vx + vy * vy;
            const double t = L2 > 0 ? std::clamp(((x - s.ax) * vx + (y - s.ay) * vy) / L2, 0.0, 1.0) : 0.0;
            if (std::hypot(s.ax + t * vx - x, s.ay + t * vy - y) < tol)
                return true;
        }
        return false;
    };
    double worst = 0;
    for (const auto &s : original)
        for (int i = 0; i <= 20; ++i) {
            const double x = s.ax + (s.bx - s.ax) * i / 20.0, y = s.ay + (s.by - s.ay) * i / 20.0;
            CHECK(nearSeg(x, y, cut, 0.06));
        }
    for (const auto &s : cut)
        CHECK(nearSeg(0.5 * (s.ax + s.bx), 0.5 * (s.ay + s.by), original, 0.06));
    (void)worst;

    // Se guarda con el proyecto
    const QString path = tmp.path() + "/laser.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.calibration.sections.fiducialKind == calib::SectionPlan::FiducialKind::LaserMark);
    CHECK(loaded.calibration.sections.sections[0].fitSource == "fiduciales (láser)");
    // Olvidar el desfase (deja el perfil como estaba)
    cal->saveLaserOffset(0, 0, QString());
    CHECK(cal->findChild<QLabel *>("desfaseLaser")->text().contains("sin calibrar"));
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Programa de láser que se enciende con M3: se reconoce, se puede elegir fresa o láser y se guarda")
{
    QTemporaryDir tmp;
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    auto *m = w.model();
    board::WorkMaterial mat;
    mat.type = board::MaterialType::Wood;
    mat.width = 450;
    mat.height = 150;
    mat.thickness = 6;
    m->setMaterial(mat);
    const std::string g = "G21 G90 G94\nG0 Z0\nM3 S0\nG0 X15 Y15\nG1 X435 Y15 S1000 F600\nG1 Y135\nG1 X15\nG1 Y15\nG0 X0 Y0 S0\nM5\nM30\n";
    {
        QFile f(tmp.path() + "/mdf_m3.nc");
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(g.c_str());
        f.close();
        w.importGcode({f.fileName()});
    }
    REQUIRE(m->gcodePrograms().size() == 1);
    CHECK(m->gcodePrograms()[0].kind == GcodeSource::Kind::Auto);
    // Automático: láser (corta con M3 sin bajar de Z0) → modo láser al enviarlo
    auto job = w.standardJob();
    REQUIRE(job);
    CHECK(job->programs[0]->laser);
    CHECK(job->job.files[0].tool.type == tools::ToolType::Laser);
    CHECK(fileUsesLaser(job->job.files[0]));
    // Elegido «Fresa / broca» en el panel: ya no
    auto *kind = w.findChild<QComboBox *>("tipoPrograma");
    REQUIRE(kind);
    kind->setCurrentIndex(1);
    CHECK(m->gcodePrograms()[0].kind == GcodeSource::Kind::Mill);
    job = w.standardJob();
    CHECK_FALSE(job->programs[0]->laser);
    CHECK_FALSE(fileUsesLaser(job->job.files[0]));
    kind->setCurrentIndex(2);
    CHECK(m->gcodePrograms()[0].kind == GcodeSource::Kind::Laser);
    // Con secciones: el contorno cuenta como corte y se parte entre las dos
    w.sectionPanel()->setEnabledPlan(true);
    {
        auto p = m->sectionPlan();
        p.sections.clear();
        for (double x0 : {0.0, 170.0}) {
            calib::Section s;
            s.x0 = x0, s.y0 = -15, s.w = 280, s.h = 180;
            p.sections.push_back(s);
        }
        p.fiducials = {{212.0, 30.0}, {284.0, 30.0}, {248.0, 125.0}};
        m->setSectionPlan(p);
    }
    job = w.standardJob();
    const auto v = sectionsView(*m, *job, machine::MachineProfile{}, 0, false);
    CHECK(v.trajectories.size() == 1);
    CHECK_FALSE(v.assignment.splitTrajectories.empty());
    // Se guarda con el proyecto
    const QString path = tmp.path() + "/m3.adza";
    REQUIRE(saveProject(path, *m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    REQUIRE(loaded.gcode.size() == 1);
    CHECK(loaded.gcode[0].kind == GcodeSource::Kind::Laser);
    m->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Rediseño fase 3: barra de vista estándar, fondo punteado con viñeta y giro entre caras")
{
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    QApplication::processEvents();
    w.setThemeMode(true);
    // La misma barra de vista en Preparar y en Operaciones
    const auto bars = w.findChildren<ViewBar *>();
    REQUIRE(bars.size() >= 2);
    for (auto *b : bars) {
        REQUIRE(b->viewButton(ViewBar::Top));
        REQUIRE(b->viewButton(ViewBar::Bottom));
        CHECK(b->viewButton(ViewBar::Top)->iconSize() == bars.first()->viewButton(ViewBar::Top)->iconSize());
        CHECK_FALSE(b->viewButton(ViewBar::Top)->accessibleName().isEmpty());   // nombre accesible, sin etiqueta visible
        CHECK(b->viewButton(ViewBar::Top)->toolButtonStyle() == Qt::ToolButtonIconOnly);
    }
    ViewBar *prep = nullptr;
    for (auto *b : bars)
        if (b->viewButton(ViewBar::ThreeD))
            prep = b;
    REQUIRE(prep);
    CHECK(prep->viewButton(ViewBar::Bottom)->toolTip().contains("Alt+2"));

    // Clic en «cara inferior»: la vista gira (transición animada) y la acción del registro se marca
    auto *viewer = w.viewer();
    w.showTab(MainWindow::TabPrepare);
    QApplication::processEvents();
    REQUIRE(QTest_wait([&] { viewer->repaint(); return viewer->isVisible(); }, 2000));
    viewer->repaint();
    PcbViewer::setAnimationsEnabled(true);
    prep->viewButton(ViewBar::Bottom)->click();
    CHECK(viewer->viewSide() == PcbViewer::ViewSide::Bottom);
    CHECK(w.commands()->action("vista.inferior")->isChecked());
    CHECK(viewer->isFlipping());
    if (qEnvironmentVariableIsSet("ADZA_CAPTURAS")) {
        QTest_wait([] { return false; }, 120);
        w.grab().save(qEnvironmentVariable("ADZA_CAPTURAS") + "/fase3_giro.png");
    }
    REQUIRE(QTest_wait([&] { return !viewer->isFlipping(); }, 3000));
    // El atajo (acción del registro) mueve también la barra
    w.commands()->action("vista.superior")->trigger();
    CHECK(prep->view() == ViewBar::Top);
    CHECK(viewer->viewSide() == PcbViewer::ViewSide::Top);
    REQUIRE(QTest_wait([&] { return !viewer->isFlipping(); }, 3000));
    // Sin animaciones el cambio es inmediato
    PcbViewer::setAnimationsEnabled(false);
    w.commands()->action("vista.inferior")->trigger();
    CHECK_FALSE(viewer->isFlipping());
    w.commands()->action("vista.superior")->trigger();
    PcbViewer::setAnimationsEnabled(true);

    // Fondo: viñeta (esquinas más oscuras que el centro) y puntos de la rejilla
    viewer->setShowGrid(false);
    QImage img = viewer->grab().toImage();
    const QColor center = img.pixelColor(img.width() / 2, img.height() / 2 + 40);
    const QColor corner = img.pixelColor(img.width() - 3, img.height() - 3);
    CHECK(corner.lightness() < center.lightness());
    viewer->setShowGrid(true);
    img = viewer->grab().toImage();
    int bright = 0;
    for (int y = img.height() / 3; y < img.height() * 2 / 3; ++y)
        for (int x = img.width() / 3; x < img.width() * 2 / 3; ++x)
            if (img.pixelColor(x, y).lightness() > center.lightness() + 12)
                ++bright;
    CHECK(bright > 20);   // hay puntos
    CHECK(bright < img.width() * img.height() / 30);   // y no líneas continuas
    w.setThemeMode(false);
}

TEST_CASE("Rediseño fase 4: ventana flotante por operación sobre el visor")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setExpertMode(true);
    w.showTab(MainWindow::TabOperations);
    QApplication::processEvents();
    auto *page = w.operationsPage();
    auto *win = qobject_cast<FloatingPanel *>(page->operationWindow());
    REQUIRE(win);
    CHECK_FALSE(win->isVisible());   // sin operación seleccionada, sin ventana
    // Crear una operación con el comando (atajo A) abre su ventana con su nombre
    w.commands()->action("operacion.aislamiento")->trigger();
    QApplication::processEvents();
    REQUIRE(page->selectedOperation() >= 0);
    CHECK(win->isVisible());
    CHECK(win->windowTitle() == QString::fromStdString(w.model()->operation(page->selectedOperation()).spec.name));
    CHECK(win->findChild<OperationEditor *>());
    CHECK(win->parentWidget() != nullptr);
    CHECK(win->geometry().right() <= win->parentWidget()->width());   // dentro del visor, a la derecha
    CHECK(win->height() > win->parentWidget()->height() / 2);          // ocupa el alto del visor
    CHECK(page->findChild<QLabel *>("cabeceraOperacion")->text().contains("Paso 1"));
    // Cerrar (✕) deja la secuencia sin selección
    auto *close = win->findChild<QToolButton *>("cerrarFlotante");
    REQUIRE(close);
    close->click();
    CHECK(page->selectedOperation() == -1);
    CHECK_FALSE(win->isVisible());
    // Volver a elegirla la abre; en modo simple no hay ventana
    page->selectOperation(0);
    CHECK(win->isVisible());
    w.setExpertMode(false);
    CHECK_FALSE(win->isVisible());
    w.setExpertMode(true);
    CHECK(win->isVisible());
    CHECK(OperationsPage::operationIconName(static_cast<int>(cam::OperationType::Drilling)) == "drill");
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

// ---------------------------------------------------------------------------
TEST_CASE("Vista 3D como una placa real: verde, dorada en las aberturas, con plano punteado y cubo arriba a la derecha")
{
    QTemporaryDir tmp;
    const QString top = tmp.path() + "/r-F_Cu.gbr", mask = tmp.path() + "/r-F_Mask.gbr", edge = tmp.path() + "/r-Edge_Cuts.gbr";
    auto write = [](const QString &f, const char *c) {
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    // Cobre: una zona de 4..26 × 4..16 mm; máscara: una abertura de 4 mm en (8, 8); placa 30 × 20 mm
    write(top, "%TF.FileFunction,Copper,L1,Top*%\n%FSLAX26Y26*%\n%MOMM*%\nG36*\nX4000000Y4000000D02*\nG01*\n"
               "X26000000Y4000000D01*\nX26000000Y16000000D01*\nX4000000Y16000000D01*\nX4000000Y4000000D01*\nG37*\nM02*\n");
    write(mask, "%TF.FileFunction,Soldermask,Top*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,4*%\nD10*\nX8000000Y8000000D03*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\n"
                "X30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    {
        QEventLoop loop;
        QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        w.importPaths({top, mask, edge});
        loop.exec();
    }
    REQUIRE(w.model()->count() == 3);
    for (int i = 0; i < w.model()->count(); ++i)
        w.model()->setVisible(i, true);   // la máscara viene oculta: aquí se quiere ver la placa terminada
    w.setView(MainWindow::View::ThreeD);
    QApplication::processEvents();
    auto *v3 = w.findChild<PcbViewer3D *>();
    REQUIRE(v3);
    v3->viewFromTop();
    const QImage img = v3->grab().toImage().convertToFormat(QImage::Format_RGB32);
    const double dpr = img.devicePixelRatio();
    auto at = [&](double x, double y, double z) {
        QPointF s;
        REQUIRE(v3->camera().project({x, y, z}, v3->width(), v3->height(), s));
        return QColor(img.pixel(QPoint(int(s.x() * dpr), int(s.y() * dpr))));
    };
    // Máscara verde sobre el cobre y fuera de él
    const QColor overCopper = at(20, 12, 0), bare = at(2, 2, 0);
    CHECK(overCopper.green() > overCopper.red() + 30);
    CHECK(overCopper.green() > overCopper.blue() + 30);
    CHECK(bare.green() > bare.red() + 30);
    CHECK(overCopper.green() > bare.green());   // el cobre bajo la máscara se ve más claro
    // En la abertura de la máscara el cobre queda al descubierto: dorado
    const QColor pad = at(8, 8, 0);
    CHECK(pad.red() > 150);
    CHECK(pad.red() > pad.blue() + 60);
    // Al ocultar la máscara, el cobre se ve de color cobre
    w.model()->setVisible(1, false);
    const QImage noMask = v3->grab().toImage().convertToFormat(QImage::Format_RGB32);
    {
        QPointF s;
        REQUIRE(v3->camera().project({20, 12, 0}, v3->width(), v3->height(), s));
        const QColor c(noMask.pixel(QPoint(int(s.x() * dpr), int(s.y() * dpr))));
        CHECK(c.red() > c.green() + 30);
    }
    // Plano punteado alrededor de la placa (en vista isométrica)
    v3->viewIsometric();
    const QImage iso = v3->grab().toImage().convertToFormat(QImage::Format_RGB32);
    const QRgb bg = theme::viewportBackground().rgb();
    int dots = 0;
    for (int y = iso.height() * 3 / 4; y < iso.height(); ++y)
        for (int x = 0; x < iso.width(); ++x)
            dots += iso.pixel(x, y) != bg;
    CHECK(dots > 50);
    // Cubo de orientación arriba a la derecha, no encima del navegador
    const QRectF cube = viewcube::area(v3->size());
    CHECK(cube.right() == doctest::Approx(v3->width() - 8));
    CHECK(cube.top() < 20);
    auto click = [v3](QPointF q) {
        QMouseEvent pr(QEvent::MouseButtonPress, q, v3->mapToGlobal(q), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(v3, &pr);
        QMouseEvent rl(QEvent::MouseButtonRelease, q, v3->mapToGlobal(q), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(v3, &rl);
    };
    const double yaw = v3->camera().yawDeg;
    click(QPointF(40, 40));
    CHECK(v3->camera().yawDeg == doctest::Approx(yaw));   // arriba a la izquierda ya no hay cubo
    const double pitch = v3->camera().pitchDeg;
    click(cube.center());                                 // allí sí: el cubo coloca la cámara
    const bool moved = v3->camera().yawDeg != doctest::Approx(yaw) || v3->camera().pitchDeg != doctest::Approx(pitch);
    CHECK(moved);
    // Sin textos largos encima de la vista: la ayuda va en la ayuda emergente
    CHECK(v3->toolTip().contains("girar"));
    // Vista desde abajo: la otra cara también es verde
    v3->viewFromBottom();
    const QImage below = v3->grab().toImage().convertToFormat(QImage::Format_RGB32);
    {
        QPointF s;
        REQUIRE(v3->camera().project({15, 10, -w.model()->board().thickness}, v3->width(), v3->height(), s));
        const QColor c(below.pixel(QPoint(int(s.x() * dpr), int(s.y() * dpr))));
        CHECK(c.green() > c.red() + 30);
    }
    w.model()->setModified(false);
}

TEST_CASE("Ronda 5: programas G-code marcados en el navegador, material del Sender en 3D y cambio de modo con trabajo")
{
    popup::setAutomaticAnswers(true);
    QTemporaryDir tmp;
    auto write = [&](const QString &name, const char *c) {
        const QString f = tmp.path() + "/" + name;
        QFile o(f);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
        return f;
    };
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.setWorkMode(board::WorkMode::Standard, false);
    w.importGcode({write("a.nc", "G21 G90\nM3 S1000\nG0 Z5\nG0 X10 Y10\nG1 Z-1 F200\nG1 X40 Y10 F600\nG0 Z5\nM30\n"),
                   write("b.nc", "G21 G90\nM3 S1000\nG0 Z5\nG0 X60 Y60\nG1 Z-1 F200\nG1 X90 Y60 F600\nG0 Z5\nM30\n")});
    auto *m = w.model();
    REQUIRE(m->gcodePrograms().size() == 2);
    QApplication::processEvents();
    auto *nav = w.navigator(MainWindow::TabPrepare);
    REQUIRE(nav->item("programa_0"));
    REQUIRE(nav->item("programa_1"));
    // Un clic en un programa lo resalta en el visor; el doble clic abre la ventana de programas,
    // con ese programa elegido y marcado en naranja (y el grupo «Programas G-code» también)
    emit nav->tree()->itemClicked(nav->item("programa_1"), 0);
    REQUIRE(w.viewer()->highlight().size() == 1);
    CHECK(w.viewer()->highlight()[0] == w.viewer()->programBounds(1));
    CHECK(w.viewer()->programBounds(1) != w.viewer()->programBounds(0));
    CHECK(w.floatingSection().isEmpty());
    emit nav->tree()->itemDoubleClicked(nav->item("programa_1"), 0);
    QApplication::processEvents();
    CHECK(w.floatingSection() == "programa");
    CHECK(nav->marked().contains("programa"));
    CHECK(nav->marked().contains("programa_1"));
    CHECK_FALSE(nav->marked().contains("programa_0"));
    CHECK(nav->item("programa_1")->foreground(0).color() == theme::accent());
    // «Aplicar a todos»: se marcan los dos
    auto *all = w.findChild<QCheckBox *>("colocacionTodos");
    REQUIRE(all);
    all->setChecked(true);
    QApplication::processEvents();
    CHECK(nav->marked().contains("programa_0"));
    all->setChecked(false);
    // Esc cierra la ventana y quita las marcas y el resaltado de los programas
    CHECK(w.handleEscape());
    QApplication::processEvents();
    CHECK(nav->marked().isEmpty());
    CHECK(w.viewer()->highlight().isEmpty());

    // 3D del Sender: el material con su color (madera), no verde de PCB
    w.setView(MainWindow::View::ThreeD);
    QApplication::processEvents();
    auto *v3 = w.findChild<PcbViewer3D *>();
    REQUIRE(v3);
    v3->viewFromTop();
    const QImage img = v3->grab().toImage().convertToFormat(QImage::Format_RGB32);
    QPointF sp;
    REQUIRE(v3->camera().project({m->material().width * 0.8, m->material().height * 0.8, 0}, v3->width(), v3->height(), sp));
    const QColor c(img.pixel(QPoint(int(sp.x() * img.devicePixelRatio()), int(sp.y() * img.devicePixelRatio()))));
    const QColor wood = materialColor(board::MaterialType::Wood);
    CHECK(std::abs(c.red() - wood.red()) < 30);
    CHECK(std::abs(c.green() - wood.green()) < 30);
    CHECK(c.red() > c.green());   // no es verde
    w.setView(MainWindow::View::Top);

    // Cambiar de modo con trabajo: avisa; «Cancelar» no cambia nada
    popup::lastMessages().clear();
    CHECK_FALSE(w.requestWorkMode(board::WorkMode::Pcb, 2));
    CHECK(m->isStandardMode());
    CHECK(m->gcodePrograms().size() == 2);
    CHECK(popup::lastMessages().join("\n").contains("se borrará"));
    CHECK(w.commands()->action("modo.sender")->isChecked());
    // «Continuar y borrar» pide confirmación: si se responde que no, tampoco cambia
    CHECK_FALSE(w.requestWorkMode(board::WorkMode::Pcb, 1, false));
    CHECK(m->gcodePrograms().size() == 2);
    // «Crear un archivo nuevo»: pestaña nueva en el otro modo; este archivo queda intacto
    const int docs = w.documentCount();
    CHECK(w.requestWorkMode(board::WorkMode::Pcb, 0));
    CHECK(w.documentCount() == docs + 1);
    CHECK_FALSE(m->isStandardMode());
    CHECK(m->isEmptyDocument());
    REQUIRE(w.switchDocument(0));
    CHECK(m->isStandardMode());
    CHECK(m->gcodePrograms().size() == 2);
    // Confirmado: se borra lo hecho y cambia de modo
    CHECK(w.requestWorkMode(board::WorkMode::Pcb, 1, true));
    CHECK_FALSE(m->isStandardMode());
    CHECK(m->gcodePrograms().isEmpty());
    // Sin trabajo, cambia sin preguntar
    popup::lastMessages().clear();
    CHECK(w.requestWorkMode(board::WorkMode::Standard));
    CHECK(popup::lastMessages().isEmpty());
    for (int i = w.documentCount() - 1; i >= 0; --i) {
        w.switchDocument(i);
        m->setModified(false);
    }
    popup::setAutomaticAnswers(false);
}

namespace {
QString writeTestZip(const QString &path, const QList<QPair<QString, QByteArray>> &entries)
{
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_heap(&zip, 0, 0));
    for (const auto &e : entries)
        REQUIRE(mz_zip_writer_add_mem(&zip, e.first.toUtf8().constData(), e.second.constData(),
                                      static_cast<size_t>(e.second.size()), MZ_DEFAULT_COMPRESSION));
    void *buf = nullptr;
    size_t size = 0;
    REQUIRE(mz_zip_writer_finalize_heap_archive(&zip, &buf, &size));
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(static_cast<const char *>(buf), static_cast<qsizetype>(size));
    mz_zip_writer_end(&zip);
    mz_free(buf);
    return path;
}
} // namespace

TEST_CASE("Actualizador: versiones, publicación de GitHub, paquete e instalación")
{
    using namespace adza::app::update;
    // Versiones
    CHECK(compareVersions("0.14.8", "0.14.7") > 0);
    CHECK(compareVersions("v0.14.10", "0.14.9") > 0);
    CHECK(compareVersions("0.15", "0.14.99") > 0);
    CHECK(compareVersions("v1.0.0", "1.0") == 0);
    CHECK(compareVersions("0.14.7", "0.14.8") < 0);
    // Publicación: elige el ZIP portable y su .sha256
    const QByteArray json = R"({"tag_name":"v0.15.0","name":"Adza 0.15","body":"- Novedad","html_url":"https://github.com/x/y/releases/v0.15.0",
        "assets":[{"name":"notas.txt","browser_download_url":"https://e/notas.txt","size":10},
                  {"name":"fuente.zip","browser_download_url":"https://e/fuente.zip","size":5},
                  {"name":"AdzaPCB_portable.zip","browser_download_url":"https://e/AdzaPCB_portable.zip","size":52428800},
                  {"name":"AdzaPCB_portable.zip.sha256","browser_download_url":"https://e/AdzaPCB_portable.zip.sha256","size":90}]})";
    QString err;
    const auto r = parseRelease(json, err);
    REQUIRE(r);
    CHECK(r->version == "0.15.0");
    CHECK(r->assetName == "AdzaPCB_portable.zip");
    CHECK(r->assetUrl.toString() == "https://e/AdzaPCB_portable.zip");
    CHECK(r->checksumUrl.toString() == "https://e/AdzaPCB_portable.zip.sha256");
    CHECK_FALSE(parseRelease(R"({"tag_name":"v1.0.0","assets":[]})", err));
    CHECK(err.contains(".zip"));
    CHECK_FALSE(parseRelease("no es json", err));
    CHECK(parseChecksum("ABCDEF0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789  AdzaPCB_portable.zip\n")
          == "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
    CHECK(parseChecksum("nada").isEmpty());
    // Paquete: se quita la carpeta común y debe traer el ejecutable
    QTemporaryDir tmp;
    const QString zip = writeTestZip(tmp.path() + "/p.zip", {{"AdzaPCB_portable/Adza_pcb_studio.exe", "EXE"},
                                                             {"AdzaPCB_portable/platforms/qwindows.dll", "DLL"},
                                                             {"AdzaPCB_portable/VERSION.txt", "0.15.0"}});
    const QString ready = extractPackage(zip, tmp.path() + "/prep", "Adza_pcb_studio.exe", err);
    INFO(err.toStdString());
    REQUIRE_FALSE(ready.isEmpty());
    CHECK(QFile::exists(ready + "/Adza_pcb_studio.exe"));
    CHECK(QFile::exists(ready + "/platforms/qwindows.dll"));
    const QString noExe = writeTestZip(tmp.path() + "/n.zip", {{"otra/cosa.txt", "x"}});
    CHECK(extractPackage(noExe, tmp.path() + "/prep2", "Adza_pcb_studio.exe", err).isEmpty());
    CHECK(err.contains("Adza_pcb_studio.exe"));
    // Script: espera al proceso, copia, vuelve a abrir
    const QString script = installScript("C:/Temp/AdzaActualizacion/nueva_version", "C:/Apps/AdzaPCB_portable", 4242, "Adza_pcb_studio.exe");
    CHECK(script.contains("PID eq 4242"));
    CHECK(script.contains("robocopy"));
    const bool startsExe = script.contains("C:\\Apps\\AdzaPCB_portable\\Adza_pcb_studio.exe")
                           || script.contains("C:/Apps/AdzaPCB_portable\\Adza_pcb_studio.exe");
    CHECK(startsExe);
    // Ventana: con una versión más nueva se puede instalar; con la misma, no
    UpdateDialog dlg;
    Release newer = *r;
    dlg.showRelease(newer);
    CHECK(dlg.findChild<QPushButton *>("instalarActualizacion")->isEnabled());
    CHECK(dlg.findChild<QLabel *>("estadoActualizacion")->text().contains("0.15.0"));
    Release same = *r;
    same.version = dlg.installedVersion();
    dlg.showRelease(same);
    CHECK_FALSE(dlg.findChild<QPushButton *>("instalarActualizacion")->isEnabled());
    CHECK(dlg.findChild<QLabel *>("estadoActualizacion")->text().contains("última versión"));
    // Configuración (engrane) → Buscar actualizaciones
    MainWindow w;
    auto *menu = w.findChild<QMenu *>("menuConfiguracion");
    REQUIRE(menu);
    emit menu->aboutToShow();
    bool found = false;
    for (QAction *a : menu->actions())
        found = found || a == w.commands()->action("ayuda.actualizar");
    CHECK(found);
}

// PCB reales (opcional): ADZA_PCB_REALES=<carpeta> con subcarpetas de salidas de CAM
// (Gerber + Excellon). Cada placa se importa, se genera la secuencia rápida (una o dos
// caras), se comprueba que el G-code cabe en el material, que la doble cara lleva el
// volteo, el láser y la nivelación con un mapa de alturas inclinado.
namespace {
struct RealBoard {
    QString dir;
    QStringList files;
    bool mirroredExport = false;
};

QList<RealBoard> realBoards()
{
    QList<RealBoard> out;
    const QString root = qEnvironmentVariable("ADZA_PCB_REALES");
    if (root.isEmpty())
        return out;
    for (const QFileInfo &d : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        RealBoard b;
        b.dir = d.absoluteFilePath();
        for (const QFileInfo &f : QDir(b.dir).entryInfoList(QDir::Files, QDir::Name)) {
            const QString n = f.fileName().toLower();
            if (n.startsWith("copper_") || n.startsWith("profile") || n.endsWith(".xln") || n.endsWith(".drl"))
                b.files << f.absoluteFilePath();
        }
        if (!b.files.isEmpty())
            out << b;
    }
    return out;
}

/// X/Y extremos de los movimientos de corte (G1/G2/G3 por debajo de Z 0,5) de un G-code.
QRectF cuttingBounds(const std::string &text)
{
    QRectF r;
    double x = 0, y = 0, z = 10;
    int mode = 0;
    const QRegularExpression word(QStringLiteral("([GXYZ])(-?[0-9.]+)"));
    for (const QString &raw : QString::fromStdString(text).split('\n')) {
        const QString line = raw.section(';', 0, 0).section('(', 0, 0).toUpper();
        auto it = word.globalMatch(line);
        bool moved = false;
        while (it.hasNext()) {
            const auto m = it.next();
            const double v = m.captured(2).toDouble();
            switch (m.captured(1)[0].toLatin1()) {
            case 'G': if (v <= 3) mode = static_cast<int>(v); break;
            case 'X': x = v; moved = true; break;
            case 'Y': y = v; moved = true; break;
            case 'Z': z = v; break;
            }
        }
        if (moved && mode >= 1 && z < 0.5) {
            const QRectF p(x, y, 0, 0);
            r = r.isNull() ? QRectF(x, y, 1e-6, 1e-6) : r.united(QRectF(x, y, 1e-6, 1e-6));
        }
    }
    return r;
}
} // namespace

TEST_CASE("PCB reales: una cara, doble cara, láser y nivelación (ADZA_PCB_REALES)")
{
    const auto boards = realBoards();
    if (boards.isEmpty()) {
        MESSAGE("ADZA_PCB_REALES no definido: prueba omitida");
        return;
    }
    popup::setAutomaticAnswers(true);
    for (const RealBoard &rb : boards) {
        CAPTURE(rb.dir.toStdString());
        // Importación: aviso de capas en espejo solo si las hay
        const ImportResult imp = importFiles(rb.files);
        int mirrorWarnings = 0;
        for (const auto &msg : imp.messages)
            if (msg.text.contains("espejo"))
                ++mirrorWarnings;
        const bool mirrored = mirrorWarnings > 0;
        MESSAGE(QFileInfo(rb.dir).fileName().toStdString() << ": " << mirrorWarnings << " capa(s) en espejo");

        for (const bool twoSides : {false, true}) {
            if (mirrored && twoSides)
                continue;   // las capas inferiores no encajan: solo se comprueba el aviso
            MainWindow w;
            w.resize(1400, 900);
            w.show();
            {
                QEventLoop loop;
                QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
                QTimer::singleShot(30000, &loop, &QEventLoop::quit);
                w.importPaths(rb.files);
                loop.exec();
            }
            auto *m = w.model();
            REQUIRE(m->count() == rb.files.size());
            auto b = m->board();
            b.sides = twoSides ? board::Sides::Double : board::Sides::Single;
            b.singleSidedCopper = board::CopperSide::Bottom;
            geo::BBox d;
            d.extend(geo::Point(m->designBounds().left(), m->designBounds().top()));
            d.extend(geo::Point(m->designBounds().right(), m->designBounds().bottom()));
            b.margin = 5;
            b.fitStockTo(d);
            m->setBoard(b);
            auto *page = w.operationsPage();
            {
                QEventLoop loop;
                QObject::connect(page, &OperationsPage::generationFinished, &loop, &QEventLoop::quit);
                QTimer::singleShot(120000, &loop, &QEventLoop::quit);
                CHECK(page->createQuickSequence(twoSides ? OperationsPage::QuickPlan::DoubleSide
                                                         : OperationsPage::QuickPlan::SingleSide, 1) > 0);
                loop.exec();
            }
            // Broca que falta en la biblioteca (p. ej. vías de 0,508 mm): se añade como haría el
            // operador y se vuelve a generar
            {
                std::vector<double> missing;
                const QRegularExpression rx(QStringLiteral("No hay broca para Ø ([0-9.]+) mm"));
                for (int i = 0; i < m->operationCount(); ++i)
                    if (m->operation(i).result)
                        for (const auto &dg : m->operation(i).result->diagnostics) {
                            const auto mm = rx.match(QString::fromStdString(dg.message));
                            if (mm.hasMatch())
                                missing.push_back(mm.captured(1).toDouble());
                        }
                if (!missing.empty()) {
                    ToolLibraryStore store;
                    auto lib = store.load();
                    tools::Tool base;
                    for (const auto &t : lib)
                        if (t.type == tools::ToolType::Drill)
                            base = t;
                    for (double dia : missing) {
                        MESSAGE("falta la broca de " << dia << " mm: se añade a la biblioteca");
                        tools::Tool t = base;
                        t.type = tools::ToolType::Drill;
                        t.id = "prueba_broca_" + std::to_string(static_cast<int>(dia * 1000));
                        t.name = "Broca " + std::to_string(dia) + " mm (prueba)";
                        t.diameter = dia;
                        lib.push_back(t);
                    }
                    REQUIRE(store.save(lib));
                    QEventLoop loop;
                    QObject::connect(page, &OperationsPage::generationFinished, &loop, &QEventLoop::quit);
                    QTimer::singleShot(120000, &loop, &QEventLoop::quit);
                    page->generateAll();
                    loop.exec();
                }
            }
            const auto r = buildGcode(*m, machine::genmitsu3020ProMaxV2(), QStringLiteral("real"));
            for (const auto &dg : r.diagnostics)
                if (dg.severity == Severity::Error)
                    MESSAGE("error: " << dg.message);
            for (int i = 0; i < m->operationCount(); ++i)
                if (m->operation(i).result)
                    for (const auto &dg : m->operation(i).result->diagnostics)
                        if (dg.severity == Severity::Error)
                            MESSAGE("  paso " << i + 1 << ": " << dg.message);
            if (mirrored) {
                // Con el cobre inferior en espejo, el aislamiento cae fuera del material
                bool outside = false;
                for (const auto &f : r.files) {
                    const QRectF cb = cuttingBounds(f.text);
                    outside = outside || (!cb.isNull() && (cb.left() < -1 || cb.right() > b.stockWidth + 1));
                }
                CHECK((outside || !r.ok()));
                continue;
            }
            REQUIRE(r.ok());
            bool top = false, bottom = false;
            for (const auto &f : r.files) {
                CAPTURE(f.name);
                const QRectF cb = cuttingBounds(f.text);
                if (cb.isNull())
                    continue;
                CHECK(cb.left() >= -1.0);
                CHECK(cb.bottom() <= b.stockHeight + 1.0);
                CHECK(cb.right() <= b.stockWidth + 1.0);
                CHECK(cb.top() >= -1.0);
                (f.side == board::MachiningSide::Top ? top : bottom) = true;
            }
            CHECK(bottom);
            CHECK(top == twoSides);
            if (twoSides)
                CHECK(r.pauses >= 1);   // volteo

            // Nivelación: mapa inclinado 0,2 mm a lo largo de X sobre el material
            calib::HeightGrid g;
            g.x0 = 0;
            g.y0 = 0;
            g.nx = 4;
            g.ny = 3;
            g.dx = b.stockWidth / 3;
            g.dy = b.stockHeight / 2;
            for (int j = 0; j < g.ny; ++j)
                for (int i = 0; i < g.nx; ++i)
                    g.z.push_back(0.2 * i / 3.0);
            g.valid.assign(g.z.size(), 1);
            calib::Corrections c;
            c.heightMap = &g;
            const auto cp = calib::applyCorrections(r.files.front().text, c);
            CHECK(cp.ok());
            CHECK(cp.maxDz - cp.minDz > 0.05);
            CHECK(cp.maxDz <= 0.2 + 1e-6);

            // Láser sobre la cara del cobre: archivo propio con el láser encendido (M3/M4 con S)
            if (!twoSides) {
                QEventLoop loop;
                QObject::connect(page, &OperationsPage::generationFinished, &loop, &QEventLoop::quit);
                QTimer::singleShot(120000, &loop, &QEventLoop::quit);
                const int li = page->addOperation(cam::OperationType::LaserExpose);
                REQUIRE(li >= 0);
                page->generateAll();
                loop.exec();
                const auto rl = buildGcode(*m, machine::genmitsu3020ProMaxV2(), QStringLiteral("real"));
                bool laser = false;
                for (const auto &f : rl.files)
                    if (f.hasOperation && f.operation == cam::OperationType::LaserExpose) {
                        laser = true;
                        CHECK(QString::fromStdString(f.text).contains(QRegularExpression(QStringLiteral("M[34][^\\n]*S[0-9]|S[0-9][^\\n]*M[34]"))));
                        const QRectF cb = cuttingBounds(f.text);
                        Q_UNUSED(cb);
                    }
                CHECK(laser);
            }
            if (qEnvironmentVariableIsSet("ADZA_CAPTURAS")) {
                w.showTab(MainWindow::TabOperations);
                page->selectOperation(0);
                page->viewer()->fitToContent();
                QTest_wait([] { return false; }, 1500);
                w.grab().save(qEnvironmentVariable("ADZA_CAPTURAS") + "/real_" + QFileInfo(rb.dir).fileName()
                              + (twoSides ? "_doble" : "_una") + ".png");
            }
            m->setModified(false);
        }
    }
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Rediseño fase 6: página de inicio con recientes y creación rápida; atajos reasignables")
{
    popup::setAutomaticAnswers(true);
    QTemporaryDir tmp;
    recent::clear();
    // Dos proyectos guardados → aparecen en Recientes (el último, primero)
    {
        MainWindow w;
        w.show();
        for (const char *n : {"uno.adza", "dos.adza"})
            REQUIRE(w.saveProjectAs(tmp.path() + "/" + n));
    }
    REQUIRE(recent::list().size() == 2);
    CHECK(QFileInfo(recent::list().first()).fileName() == "dos.adza");
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    CHECK_FALSE(w.isHomeVisible());   // por omisión, el espacio de trabajo (main.cpp abre el inicio sin archivos)
    w.commands()->action("aplicacion.inicio")->trigger();
    REQUIRE(w.isHomeVisible());
    auto *home = w.homePage();
    REQUIRE(home);
    QApplication::processEvents();
    CHECK(home->visibleRecentCount() == 2);
    for (const char *k : {"nuevo_gerber", "nuevo_zip", "nuevo_gcode", "nuevo_vacio"})
        CHECK(home->findChild<QToolButton *>(k));
    // Buscar filtra las tarjetas
    home->searchBox()->setText("uno");
    CHECK(home->visibleRecentCount() == 1);
    home->searchBox()->clear();
    // Abrir un reciente vuelve al espacio de trabajo con ese proyecto
    auto *card = home->findChild<QToolButton *>("reciente_1");
    REQUIRE(card);
    card->click();
    CHECK_FALSE(w.isHomeVisible());
    CHECK(QFileInfo(w.model()->filePath()).fileName() == "uno.adza");
    CHECK(QFileInfo(recent::list().first()).fileName() == "uno.adza");
    // «Proyecto vacío» desde el inicio: proyecto nuevo y espacio de trabajo
    w.showHome();
    home->findChild<QToolButton *>("nuevo_vacio")->click();
    CHECK_FALSE(w.isHomeVisible());
    CHECK(w.model()->filePath().isEmpty());
    CHECK(w.model()->count() == 0);
    // Un archivo que ya no existe no aparece; «quitar» lo borra de la lista
    QFile::remove(tmp.path() + "/dos.adza");
    CHECK(recent::list().size() == 1);
    recent::remove(tmp.path() + "/uno.adza");
    CHECK(recent::list().isEmpty());

    // Atajos reasignables: cambiar, repetido detectado, restablecer
    ShortcutsDialog dlg(w.commands(), &w);
    const int row = dlg.rowOf("operacion.aislamiento");
    REQUIRE(row >= 0);
    auto *edit = dlg.findChild<QKeySequenceEdit *>("atajo_operacion.aislamiento");
    REQUIRE(edit);
    CHECK(edit->keySequence() == QKeySequence(Qt::Key_A));
    // Uno que ya existe (V = vaciado): aviso y se queda como estaba
    popup::lastMessages().clear();
    edit->setKeySequence(QKeySequence(Qt::Key_V));
    emit edit->editingFinished();
    CHECK(w.commands()->action("operacion.aislamiento")->shortcut() == QKeySequence(Qt::Key_A));
    CHECK(edit->keySequence() == QKeySequence(Qt::Key_A));
    CHECK(popup::lastMessages().join(' ').contains("ya es el atajo"));
    // Uno libre se acepta; restablecer vuelve al de fábrica
    edit->setKeySequence(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_9));
    emit edit->editingFinished();
    CHECK(w.commands()->action("operacion.aislamiento")->shortcut() == QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_9));
    dlg.findChild<QToolButton *>("restablecer_operacion.aislamiento")->click();
    CHECK(w.commands()->action("operacion.aislamiento")->shortcut() == QKeySequence(Qt::Key_A));
    // El buscador filtra por nombre o por atajo
    dlg.findChild<QLineEdit *>("buscarAtajo")->setText("Ctrl+G");
    CHECK(dlg.rowOf("operaciones.generar") >= 0);
    CHECK(dlg.rowOf("operacion.aislamiento") == -1);
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Rediseño fase 5: Dispositivo en la cinta (trabajo, mover, calibrar, máquina)")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    auto *ribbon = w.ribbon();
    REQUIRE(ribbon);
    for (const char *id : {"dispositivo.cargarTrabajo", "dispositivo.enviar", "maquina.home", "maquina.teclasMovimiento",
                           "calibracion.mapa", "calibracion.fiduciales", "calibracion.bordes", "maquina.perfiles"})
        CHECK(ribbon->commandButton(QString::fromLatin1(id)));
    for (const char *id : {"calibracion.mapa", "calibracion.fiduciales", "calibracion.bordes", "maquina.teclasMovimiento"})
        CHECK_FALSE(w.commands()->action(QString::fromLatin1(id))->icon().isNull());
    // «Fiduciales» abre Dispositivo → Calibración → Fiduciales
    w.commands()->action("calibracion.fiduciales")->trigger();
    CHECK(w.currentTab() == MainWindow::TabCnc);
    bool calOpen = false, fidOpen = false;
    for (auto *tw : w.cncPage()->findChildren<QTabWidget *>()) {
        if (tw->isVisibleTo(w.cncPage()) && tw->tabText(tw->currentIndex()).remove('&') == "Calibración")
            calOpen = true;
        if (tw->tabText(tw->currentIndex()).remove('&') == "Fiduciales")
            fidOpen = true;
    }
    CHECK(calOpen);
    CHECK(fidOpen);
    w.commands()->action("dispositivo.consola")->trigger();
    bool console = false;
    for (auto *tw : w.cncPage()->findChildren<QTabWidget *>())
        console = console || tw->tabText(tw->currentIndex()).remove('&') == "Consola";
    CHECK(console);
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Rediseño ronda 2: secuencia abajo, avisos en notificaciones, inicio junto a las pestañas")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.showTab(MainWindow::TabOperations);
    QApplication::processEvents();
    auto *page = w.operationsPage();
    using T = adza::cam::OperationType;
    page->addOperation(T::Isolation);
    page->addOperation(T::Isolation);
    page->addOperation(T::Isolation);
    QApplication::processEvents();
    // Línea de tiempo abajo: un chip por paso; el detalle de la secuencia oculto hasta pedirlo
    auto *strip = page->findChild<QWidget *>("lineaTiempo");
    REQUIRE(strip);
    CHECK(strip->isVisible());
    auto *chip1 = page->findChild<QToolButton *>("paso_1");
    REQUIRE(chip1);
    CHECK(page->findChild<QToolButton *>("paso_2"));
    chip1->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    CHECK(page->selectedOperation() == 1);
    CHECK(page->findChild<QToolButton *>("paso_1")->isChecked());
    auto *drawer = page->findChild<QWidget *>("detalleSecuencia");
    REQUIRE(drawer);
    CHECK_FALSE(drawer->isVisible());
    page->findChild<QToolButton *>("verDetalleSecuencia")->click();
    CHECK(drawer->isVisible());
    // La línea de tiempo queda debajo del visor, que ocupa todo el ancho de la página
    CHECK(strip->mapTo(page, QPoint(0, 0)).y() > page->viewer()->mapTo(page, QPoint(0, 0)).y());
    CHECK(page->viewer()->width() > page->width() * 0.9);
    // Sin leyenda de colores ni avisos de texto: las advertencias van a la esquina (notificaciones)
    w.notifications()->clearAll();
    const int before = w.notifications()->count();
    auto flip = [&](int i, adza::board::MachiningSide s) {
        auto spec = w.model()->operation(i).spec;
        spec.side = s;
        w.model()->setOperationSpec(i, spec);
    };
    // Superior, inferior, superior: dos cambios de cara → advertencia
    int k = 0;
    for (int i = 0; i < w.model()->operationCount(); ++i)
        if (!w.model()->operation(i).spec.isPause())
            flip(i, (k++ % 2) ? adza::board::MachiningSide::Bottom : adza::board::MachiningSide::Top);
    QApplication::processEvents();
    CHECK(w.notifications()->count() > before);
    bool flipMsg = false;
    for (auto *n : w.notifications()->visibleNotifications())
        flipMsg = flipMsg || n->findChildren<QLabel *>().size() > 0;
    CHECK(flipMsg);
    // Botón de inicio junto a las pestañas
    auto *home = w.findChild<QToolButton *>("inicioPestanas");
    REQUIRE(home);
    CHECK(home->isVisible());
    home->click();
    CHECK(w.isHomeVisible());
    w.showWork();
    CHECK_FALSE(w.isHomeVisible());
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Rediseño ronda 2: «Reportar error» guarda la hora, la captura y lo que se hizo justo antes")
{
    QTemporaryDir tmp;
    auto &log = UsageLog::instance();
    REQUIRE(log.start(tmp.path()));
    popup::setAutomaticAnswers(true);
    {
        MainWindow w;
        w.resize(1200, 800);
        w.show();
        QApplication::processEvents();
        // Botón en la barra de estado, comando con atajo e ícono
        auto *btn = w.findChild<QToolButton *>("reportarError");
        REQUIRE(btn);
        CHECK(btn->isVisible());
        auto *act = w.commands()->action("ayuda.reportarError");
        CHECK(act->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
        CHECK_FALSE(act->icon().isNull());
        log.setPage(QStringLiteral("Operaciones"));
        log.log(QStringLiteral("clic"), {{QStringLiteral("texto"), QStringLiteral("Generar trayectorias")}});
        const QJsonObject r = w.reportError(QStringLiteral("Se quedó congelado al generar"));
        CHECK(r.value("descripcion").toString() == "Se quedó congelado al generar");
        CHECK(r.value("pag").toString() == "Operaciones");
        CHECK(r.contains("t"));
        CHECK(QFileInfo::exists(QDir(tmp.path()).filePath(r.value("captura").toString())));
        // Los eventos previos terminan en el clic de justo antes (el reporte mismo va después)
        const QJsonArray prev = UsageLog::eventsBefore(tmp.path(), r);
        REQUIRE_FALSE(prev.isEmpty());
        CHECK(prev.last().toObject().value("texto").toString() == "Generar trayectorias");
        CHECK(UsageLog::errorReports(tmp.path()).size() == 1);
        // El diálogo: guardar solo con descripción
        ErrorReportDialog dlg(QDateTime::currentDateTime(), QImage(10, 10, QImage::Format_RGB32), &w);
        auto *save = dlg.findChild<QPushButton *>("guardarReporte");
        CHECK_FALSE(save->isEnabled());
        dlg.findChild<QPlainTextEdit *>("descripcionReporte")->setPlainText("Falla");
        CHECK(save->isEnabled());
        CHECK(dlg.attachScreenshot());
        w.model()->setModified(false);
    }
    log.stop();
    // En el resumen del reporte de uso, con la tabla de lo que se hizo antes
    const QString md = UsageLog::summaryMarkdown(tmp.path());
    CHECK(md.contains("## Reportes de error"));
    CHECK(md.contains("Se quedó congelado al generar"));
    CHECK(md.contains("Generar trayectorias"));
    const QString zip = QDir(tmp.path()).filePath("r.zip");
    REQUIRE(UsageLog::exportReport(tmp.path(), zip));
    QFile z(zip);
    REQUIRE(z.open(QIODevice::ReadOnly));
    const QByteArray bytes = z.readAll();
    CHECK(bytes.contains("reportes_error.jsonl"));
    CHECK(bytes.contains("reportes/"));
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Rediseño ronda 2: pestañas de proyectos, navegador flotante y cinta como A1")
{
    popup::setAutomaticAnswers(true);
    QTemporaryDir tmp;
    auto write = [](const QString &p, const QByteArray &c) {
        QFile o(p);
        REQUIRE(o.open(QIODevice::WriteOnly));
        o.write(c);
    };
    const QString bot = tmp.path() + "/p-B_Cu.gbr", edge = tmp.path() + "/p-Edge_Cuts.gbr";
    write(bot, "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10R,2X2*%\n%ADD11C,0.4*%\nD10*\n"
               "X8000000Y10000000D03*\nX22000000Y10000000D03*\nD11*\nX8000000Y10000000D02*\nX22000000Y10000000D01*\nM02*\n");
    write(edge, "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\n"
                "X30000000Y0D01*\nX30000000Y20000000D01*\nX0Y20000000D01*\nX0Y0D01*\nM02*\n");
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    QEventLoop loop;
    QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    w.importPaths({bot, edge});
    loop.exec();
    auto *m = w.model();
    REQUIRE(m->count() == 2);
    auto *tabs = w.documentTabs();
    REQUIRE(tabs);
    CHECK(tabs->count() == 1);
    CHECK(tabs->tabText(0).endsWith(" *"));   // sin guardar
    // Navegador: capas con ojo; el ojo oculta la capa
    auto *nav = w.navigator(MainWindow::TabPrepare);
    REQUIRE(nav);
    CHECK(nav->isVisible());
    CHECK(nav->item("maquina"));
    REQUIRE(nav->item("capa_0"));
    auto *eye = nav->tree()->findChild<QToolButton *>("ojoCapa_0");
    REQUIRE(eye);
    eye->click();
    CHECK_FALSE(m->at(0).visible);
    eye->click();
    CHECK(m->at(0).visible);
    // Un clic en «Placa» solo la resalta en el visor; el doble clic abre su ventana (marcada
    // en naranja en el navegador)
    emit nav->tree()->itemClicked(nav->item("placa"), 0);
    CHECK(w.floatingSection().isEmpty());
    CHECK(w.viewer()->highlight().size() == 1);
    emit nav->tree()->itemDoubleClicked(nav->item("placa"), 0);
    CHECK(w.floatingSection() == "placa");
    CHECK(nav->marked().contains("placa"));
    CHECK(nav->item("placa")->foreground(0).color() == theme::accent());
    // Esc escalonado: «Medir» → vuelve a «Desplazar»; luego cierra la ventana; luego quita el resaltado
    w.commands()->action("vista.medir")->trigger();
    CHECK(w.viewer()->tool() == PcbViewer::Tool::Measure);
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(w.viewer(), &esc);
    CHECK(w.viewer()->tool() == PcbViewer::Tool::Pan);
    CHECK(w.findChild<QAction *>("desplazar")->isChecked());
    CHECK(w.floatingSection() == "placa");
    QApplication::processEvents();
    QKeyEvent esc2(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(w.viewer(), &esc2);
    CHECK(w.floatingSection().isEmpty());
    CHECK_FALSE(nav->marked().contains("placa"));
    CHECK(w.handleEscape());
    CHECK(w.viewer()->highlight().isEmpty());
    CHECK_FALSE(w.handleEscape());   // ya no queda nada
    // Operación: un clic la elige sin abrir su ventana; el doble clic la abre; Esc la cierra
    w.operationsPage()->addOperation(adza::cam::OperationType::Contour);
    QApplication::processEvents();
    auto *navOps = w.navigator(MainWindow::TabOperations);
    REQUIRE(navOps->item("operacion_0"));
    w.operationsPage()->selectOperation(-1);
    w.showTab(MainWindow::TabOperations);
    auto *opWin = w.operationsPage()->findChild<FloatingPanel *>();
    REQUIRE(opWin);
    emit navOps->tree()->itemClicked(navOps->item("operacion_0"), 0);
    CHECK(w.operationsPage()->selectedOperation() == 0);
    bool anyOpWindow = false;
    for (auto *f : w.operationsPage()->findChildren<FloatingPanel *>())
        anyOpWindow = anyOpWindow || (f->property("ventanaOperacion").toBool() && f->isVisible());
    CHECK_FALSE(anyOpWindow);
    emit navOps->tree()->itemDoubleClicked(navOps->item("operacion_0"), 0);
    CHECK(w.currentTab() == MainWindow::TabOperations);
    CHECK(w.operationsPage()->selectedOperation() == 0);
    anyOpWindow = false;
    for (auto *f : w.operationsPage()->findChildren<FloatingPanel *>())
        anyOpWindow = anyOpWindow || (f->property("ventanaOperacion").toBool() && f->isVisible());
    CHECK(anyOpWindow);
    CHECK(w.handleEscape());
    anyOpWindow = false;
    for (auto *f : w.operationsPage()->findChildren<FloatingPanel *>())
        anyOpWindow = anyOpWindow || (f->property("ventanaOperacion").toBool() && f->isVisible());
    CHECK_FALSE(anyOpWindow);
    w.operationsPage()->selectOperation(0);
    // Pestaña nueva: proyecto vacío; al volver, el primero sigue con sus capas y su operación
    const int opsBefore = m->operationCount();
    CHECK(w.addDocument() == 1);
    CHECK(tabs->count() == 2);
    CHECK(w.currentDocument() == 1);
    CHECK(m->count() == 0);
    CHECK(tabs->tabText(1) == "Sin título");
    CHECK(w.switchDocument(0));
    CHECK(m->count() == 2);
    CHECK(m->operationCount() == opsBefore);
    CHECK(m->isModified());
    // Guardar: el asterisco desaparece y el nombre es el del archivo
    const QString path = tmp.path() + "/placa_demo.adza";
    REQUIRE(w.saveProjectAs(path));
    CHECK(tabs->tabText(0) == "placa_demo");
    // Abrir el mismo archivo pasa a su pestaña en vez de duplicarla
    CHECK(w.switchDocument(1));
    CHECK(w.openProject(path));
    CHECK(w.currentDocument() == 0);
    CHECK(tabs->count() == 2);
    // Cerrar la vacía deja una sola pestaña con el proyecto guardado
    CHECK(w.closeDocument(1));
    CHECK(tabs->count() == 1);
    CHECK(m->filePath() == path);
    // Cinta de Preparar con los grupos de A1 y el selector de modo en su columna
    for (const char *g : {"IMPORTAR", "CAPAS", "MÁQUINA", "PLACA", "COLOCAR", "INSPECCIONAR"})
        CHECK(w.ribbon()->groupButton("preparar", QString::fromUtf8(g)));
    CHECK(w.findChild<QWidget *>("columnaCinta")->isAncestorOf(w.findChild<QToolButton *>("selectorModo")));
    // Barra de vista flotante (sin fila propia) y línea de tiempo solo con iconos
    auto *vbar = w.findChild<ViewBar *>();
    REQUIRE(vbar);
    CHECK(vbar->isFloating());
    w.showTab(MainWindow::TabOperations);
    QApplication::processEvents();
    auto *chip = w.operationsPage()->findChild<QToolButton *>("paso_0");
    REQUIRE(chip);
    CHECK(chip->toolButtonStyle() == Qt::ToolButtonIconOnly);
    CHECK_FALSE(w.operationsPage()->findChild<QWidget *>("anadirOperacion")->isVisible());
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Rediseño ronda 2: Dispositivo como A1 (visor grande, CONTROL flotante, máquinas en CONEXIÓN)")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    w.showTab(MainWindow::TabCnc);
    QApplication::processEvents();
    auto *cnc = w.cncPage();
    auto *control = cnc->controlWindow();
    REQUIRE(control);
    CHECK(control->isVisible());
    // Estado, mover y trabajo dentro de CONTROL
    CHECK(control->isAncestorOf(cnc->findChild<QWidget *>("estadoCnc")));
    CHECK(control->isAncestorOf(cnc->findChild<QWidget *>("enviarPrograma")));
    // El visor ocupa el ancho que deja CONTROL
    auto *view = cnc->findChild<QWidget *>("visualizadorCnc");
    REQUIRE(view);
    CHECK(view->width() > cnc->width() - control->width() - 120);
    // Máquinas: oculta hasta pedirla desde CONEXIÓN
    CHECK_FALSE(cnc->machinesWindow()->isVisible());
    w.commands()->action("dispositivo.conexion")->trigger();
    CHECK(cnc->machinesWindow()->isVisible());
    // Programa, consola, calibración y correcciones abajo, plegados a sus pestañas al empezar
    // (el visor ocupa la página); pedir una pestaña lo abre y la flecha lo vuelve a plegar
    auto *tabs = cnc->findChild<QTabWidget *>("panelCnc");
    REQUIRE(tabs);
    CHECK(cnc->isPanelCollapsed());
    CHECK(tabs->height() < 60);
    w.commands()->action("dispositivo.correcciones")->trigger();
    QApplication::processEvents();
    CHECK_FALSE(cnc->isPanelCollapsed());
    CHECK(tabs->height() >= 150);
    cnc->findChild<QToolButton *>("plegarPanelCnc")->click();
    QApplication::processEvents();
    CHECK(cnc->isPanelCollapsed());
    emit tabs->tabBar()->tabBarClicked(1);
    CHECK_FALSE(cnc->isPanelCollapsed());
    w.commands()->action("dispositivo.correcciones")->trigger();
    CHECK(tabs->tabText(tabs->currentIndex()).remove('&') == "Correcciones");
    CHECK(tabs->tabText(0).remove('&') == "Programa");
    // Cerrar CONTROL devuelve el sitio al visor; «Control» de la cinta lo vuelve a abrir
    const int before = view->width();
    control->hide();
    QApplication::processEvents();
    CHECK(view->width() > before);
    w.commands()->action("dispositivo.control")->trigger();
    CHECK(control->isVisible());
    for (const char *g : {"CONEXIÓN", "MOVER", "CALIBRAR", "TRABAJO", "CONSOLA"})
        CHECK(w.ribbon()->groupButton("dispositivo", QString::fromUtf8(g)));
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Rediseño ronda 2: explicaciones fijas pasadas a la ayuda emergente")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    // Placa: sin la nota del origen ni el «coherentes» cuando todo está bien
    auto *board = w.findChild<BoardSetupPanel *>();
    REQUIRE(board);
    CHECK(board->toolTip().contains("Origen de trabajo"));
    // Operación de aislamiento: el ancho de corte va en la ayuda de la herramienta, no en un texto fijo
    w.showTab(MainWindow::TabOperations);
    w.operationsPage()->addOperation(adza::cam::OperationType::Isolation);
    QApplication::processEvents();
    auto *tool = w.operationsPage()->findChild<QComboBox *>("herramientaOperacion");
    REQUIRE(tool);
    CHECK(tool->toolTip().contains("Ancho de corte"));
    bool fixedWidthText = false;
    for (auto *l : w.operationsPage()->findChildren<QLabel *>())
        fixedWidthText = fixedWidthText || (l->isVisible() && l->text().startsWith("Ancho de corte"));
    CHECK_FALSE(fixedWidthText);
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Rendimiento de los visores con PCB reales: ms por fotograma (ADZA_PCB_REALES)")
{
    const auto boards = realBoards();
    if (boards.isEmpty()) {
        MESSAGE("ADZA_PCB_REALES no definido: prueba omitida");
        return;
    }
    popup::setAutomaticAnswers(true);
    for (const RealBoard &rb : boards) {
        MainWindow w;
        w.resize(1600, 950);
        w.show();
        {
            QEventLoop loop;
            QObject::connect(&w, &MainWindow::importFinished, &loop, &QEventLoop::quit);
            QTimer::singleShot(30000, &loop, &QEventLoop::quit);
            QStringList all;   // todas las capas (máscara, serigrafía…), como las vería el usuario
            for (const QFileInfo &f : QDir(rb.dir).entryInfoList(QDir::Files, QDir::Name))
                all << f.absoluteFilePath();
            w.importPaths(all);
            loop.exec();
        }
        for (int i = 0; i < w.model()->count(); ++i)
            w.model()->setVisible(i, true);
        QApplication::processEvents();
        auto timeFrames = [](QWidget *v, const std::function<void(int)> &step) {
            QElapsedTimer t;
            t.start();
            constexpr int n = 20;
            for (int k = 0; k < n; ++k) {
                step(k);
                v->grab();
            }
            return t.elapsed() / double(n);
        };
        auto *v2 = w.viewer();
        w.setView(MainWindow::View::Top);
        QApplication::processEvents();
        const double still2d = timeFrames(v2, [](int) {});
        const QPointF c(v2->width() / 2.0, v2->height() / 2.0);
        QMouseEvent press(QEvent::MouseButtonPress, c, v2->mapToGlobal(c), Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
        QApplication::sendEvent(v2, &press);
        const double pan2d = timeFrames(v2, [&](int k) {
            const QPointF q = c + QPointF(6.0 * (k + 1), 3.0 * (k + 1));
            QMouseEvent mv(QEvent::MouseMove, q, v2->mapToGlobal(q), Qt::NoButton, Qt::MiddleButton, Qt::NoModifier);
            QApplication::sendEvent(v2, &mv);
        });
        QMouseEvent rel(QEvent::MouseButtonRelease, c, v2->mapToGlobal(c), Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(v2, &rel);
        w.setView(MainWindow::View::ThreeD);
        QApplication::processEvents();
        auto *v3 = w.findChild<PcbViewer3D *>();
        REQUIRE(v3);
        // Primer fotograma tras cambiar una capa: se recompone la textura de la cara
        QElapsedTimer rt;
        rt.start();
        w.model()->setVisible(0, false);
        w.model()->setVisible(0, true);
        v3->grab();
        const double rebuild3d = static_cast<double>(rt.elapsed());
        const double still3d = timeFrames(v3, [](int) {});
        const QPointF c3(v3->width() / 2.0, v3->height() / 2.0);
        QMouseEvent p3(QEvent::MouseButtonPress, c3, v3->mapToGlobal(c3), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(v3, &p3);
        const double orbit3d = timeFrames(v3, [&](int k) {
            const QPointF q = c3 + QPointF(5.0 * (k + 1), 0);
            QMouseEvent mv(QEvent::MouseMove, q, v3->mapToGlobal(q), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(v3, &mv);
        });
        QMouseEvent r3(QEvent::MouseButtonRelease, c3, v3->mapToGlobal(c3), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(v3, &r3);
        MESSAGE(QFileInfo(rb.dir).fileName().toStdString() << ": 2D quieto " << still2d << " ms, 2D arrastre " << pan2d
                << " ms, 3D quieto " << still3d << " ms, 3D girando " << orbit3d
                << " ms por fotograma; 3D tras cambiar una capa " << rebuild3d << " ms");
        CHECK(still3d < 40);
        CHECK(rebuild3d < 1000);
        CHECK(orbit3d < 40);   // 25 fps o más girando en 3D
        CHECK(pan2d < 40);
        w.model()->setModified(false);
    }
    popup::setAutomaticAnswers(false);
}

TEST_CASE("Reportes de uso 0.14.8: Esc real, Ctrl+2 en el Sender, selección al cambiar herramienta, Supr y reordenar")
{
    popup::setAutomaticAnswers(true);
    MainWindow w;
    w.resize(1400, 900);
    w.show();
    QApplication::processEvents();

    // Esc como lo entrega el sistema: primero a la QWindow nativa y luego al widget con el
    // foco (antes el paso por la QWindow hacía que se ignorara y no cerraba nada)
    w.toggleFloatingSection("placa");
    QApplication::processEvents();
    REQUIRE(w.floatingSection() == "placa");
    REQUIRE(w.windowHandle());
    QKeyEvent escPress(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(w.windowHandle(), &escPress);
    QApplication::processEvents();
    CHECK(w.floatingSection().isEmpty());

    // Las ventanas de la izquierda/derecha tienen «Aceptar», que las cierra
    w.toggleFloatingSection("placa");
    QApplication::processEvents();
    QPushButton *accept = nullptr;
    for (auto *bt : w.findChildren<QPushButton *>("aceptarFlotante"))
        if (bt->isVisible())
            accept = bt;
    REQUIRE(accept);
    accept->click();
    QApplication::processEvents();
    CHECK(w.floatingSection().isEmpty());

    // Selección por id: una pausa automática nueva antes de la operación no cambia la ventana
    w.showTab(MainWindow::TabOperations);
    auto *ops = w.operationsPage();
    const int a = ops->addOperation(cam::OperationType::Isolation);
    const int b = ops->addOperation(cam::OperationType::Isolation);
    REQUIRE(a >= 0);
    REQUIRE(b > a);
    const std::string idB = w.model()->operation(b).spec.id;
    const int before = w.model()->operationCount();
    auto spec = w.model()->operation(b).spec;
    spec.tool.id = "otra_fresa_de_prueba";
    spec.tool.name = "Otra fresa";
    w.model()->setOperationSpec(b, spec);   // cambio de herramienta: se añade una pausa automática
    QApplication::processEvents();
    CHECK(w.model()->operationCount() == before + 1);
    REQUIRE(ops->selectedOperation() >= 0);
    CHECK(w.model()->operation(ops->selectedOperation()).spec.id == idB);

    // Supr (con advertencia; en las pruebas se responde «Sí») y Deshacer
    const int n = w.model()->operationCount();
    CHECK(ops->deleteOperation(w.model()->indexOfOperation(idB)));
    CHECK(w.model()->indexOfOperation(idB) < 0);
    CHECK(w.model()->operationCount() < n);

    // Menú del paso con eliminar; reordenar con «Mover después»
    const int c = ops->addOperation(cam::OperationType::Clearing);
    const std::string idC = w.model()->operation(c).spec.id;
    QMenu *m = ops->stepMenu(0);
    CHECK(m->findChild<QAction *>("eliminarPaso"));
    delete m;
    const std::string first = w.model()->operation(0).spec.id;
    ops->moveOperationAnimated(0, w.model()->operationCount() - 1);
    CHECK(w.model()->operation(0).spec.id != first);
    CHECK(w.model()->indexOfOperation(idC) >= 0);

    // Sender G-code: Ctrl+2 no entra en Operaciones (oculta) y avisa
    w.showTab(MainWindow::TabPrepare);
    w.setWorkMode(board::WorkMode::Standard, false);
    QApplication::processEvents();
    w.commands()->action("pestana.operaciones")->trigger();
    CHECK(w.currentTab() != MainWindow::TabOperations);

    // «Placa por secciones» se abre ya marcada
    w.toggleFloatingSection("secciones");
    QApplication::processEvents();
    CHECK(w.model()->sectionPlan().enabled);
    auto *chk = w.findChild<QCheckBox *>("cortePorSecciones");
    REQUIRE(chk);
    CHECK(chk->isChecked());

    // Inicio: las pestañas de los proyectos abiertos siguen a la vista
    w.showHome();
    QApplication::processEvents();
    CHECK(w.isHomeVisible());
    CHECK(w.documentTabs()->isVisible());
    w.showWork();
    w.model()->setModified(false);
    popup::setAutomaticAnswers(false);
}
