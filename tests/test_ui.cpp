// SPDX-License-Identifier: MIT
// Pruebas de interfaz con la plataforma "offscreen" (sin pantalla).
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include "services/MachineProfileStore.h"
#include "ui/MachineProfileDialog.h"
#include "ui/MainWindow.h"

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

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QApplication::setOrganizationName("Adza-pruebas");
    QStandardPaths::setTestModeEnabled(true); // no tocar los datos reales del usuario
    doctest::Context ctx(argc, argv);
    return ctx.run();
}
