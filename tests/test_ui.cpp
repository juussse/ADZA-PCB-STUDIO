// SPDX-License-Identifier: MIT
// Pruebas de interfaz con la plataforma "offscreen" (sin pantalla).
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include "services/MachineProfileStore.h"
#include "ui/MachineProfileDialog.h"
#include "ui/MainWindow.h"
#include "ui/ToolLibraryDialog.h"
#include "services/ProjectModel.h"
#include "services/ToolLibraryStore.h"

#include <QAction>
#include <QComboBox>
#include <QMenu>
#include <QTreeWidget>

#include <QApplication>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>

using namespace adza;
using namespace adza::app;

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

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QApplication::setOrganizationName("Adza-pruebas");
    QStandardPaths::setTestModeEnabled(true); // no tocar los datos reales del usuario
    doctest::Context ctx(argc, argv);
    return ctx.run();
}
