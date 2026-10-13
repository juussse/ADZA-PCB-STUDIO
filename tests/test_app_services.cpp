// SPDX-License-Identifier: MIT
// Pruebas de los servicios de la aplicación (Qt Core/Gui, sin ventanas).
#include <doctest.h>

#include "services/ImportService.h"
#include "services/MachineProfileStore.h"
#include "services/ProjectModel.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>

#include <miniz.h>

using namespace adza;
using namespace adza::app;

namespace {

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(data);
}

const char *kTopCopper = "%TF.FileFunction,Copper,L1,Top*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10R,2X2*%\nD10*\nX0Y0D03*\nX10000000Y0D03*\nM02*\n";
const char *kEdge = "%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0*%\nD10*\nG01*\nX-2000000Y-2000000D02*\nX12000000Y-2000000D01*\nX12000000Y2000000D01*\nX-2000000Y2000000D01*\nX-2000000Y-2000000D01*\nM02*\n";
const char *kDrill = "M48\nMETRIC\nT1C0.8\n%\nT1\nX0.0Y0.0\nX10.0Y0.0\nM30\n";

} // namespace

TEST_CASE("Perfil de máquina: ida y vuelta por JSON")
{
    auto p = machine::genmitsu3020ProMaxV2();
    p.probes[1].repeatability = 0.004;
    p.activeProbe = 1;
    QString err;
    auto q = profileFromJson(QJsonDocument::fromJson(QJsonDocument(toJson(p)).toJson()).object(), &err);
    CHECK(err.isEmpty());
    CHECK(q.name == p.name);
    CHECK(q.travelZ == doctest::Approx(180));
    REQUIRE(q.probes.size() == 2);
    CHECK(q.probes[1].type == machine::ProbeType::Mechanical3D);
    CHECK(q.probes[1].tipDiameter == doctest::Approx(2.0));
    CHECK(q.probes[1].repeatability == doctest::Approx(0.004));
    CHECK(q.activeProbe == 1);
}

TEST_CASE("Almacén de perfiles: crear, listar, renombrar, borrar, activo")
{
    QTemporaryDir tmp;
    REQUIRE(tmp.isValid());
    MachineProfileStore store(tmp.path());
    CHECK(store.names().isEmpty());
    CHECK(store.ensureDefault());
    CHECK_FALSE(store.ensureDefault());
    REQUIRE(store.names().size() == 1);
    CHECK(store.activeName() == "Genmitsu 3020-PRO MAX V2");

    machine::MachineProfile p;
    REQUIRE(store.load(store.activeName(), p));
    CHECK(p.travelX == doctest::Approx(300));

    p.name = "Mi CNC renombrada";
    REQUIRE(store.save(p, nullptr, "Genmitsu 3020-PRO MAX V2"));
    CHECK(store.names() == QStringList{"Mi CNC renombrada"});
    CHECK(store.activeName() == "Mi CNC renombrada");

    CHECK(store.remove("Mi CNC renombrada"));
    CHECK(store.names().isEmpty());
    CHECK(store.activeName().isEmpty());
}

TEST_CASE("Perfil dañado se detecta sin fallar")
{
    QTemporaryDir tmp;
    MachineProfileStore store(tmp.path());
    writeFile(tmp.path() + "/" + MachineProfileStore::fileNameFor("Rota"), "{ esto no es json");
    machine::MachineProfile p;
    QString err;
    CHECK_FALSE(store.load("Rota", p, &err));
    CHECK_FALSE(err.isEmpty());
}

TEST_CASE("Importación de archivos sueltos y ZIP")
{
    QTemporaryDir tmp;
    writeFile(tmp.path() + "/placa-F_Cu.gbr", kTopCopper);
    writeFile(tmp.path() + "/placa-Edge_Cuts.gbr", kEdge);
    writeFile(tmp.path() + "/placa.drl", kDrill);
    writeFile(tmp.path() + "/LEEME.txt", "Instrucciones de fabricación");

    auto r = importFiles({tmp.path() + "/placa-F_Cu.gbr", tmp.path() + "/placa-Edge_Cuts.gbr",
                          tmp.path() + "/placa.drl", tmp.path() + "/LEEME.txt"});
    REQUIRE(r.layers.size() == 3);
    CHECK(r.layers[0].detected.function == layers::LayerFunction::TopCopper);
    CHECK(r.layers[1].detected.function == layers::LayerFunction::BoardOutline);
    CHECK(r.layers[2].detected.function == layers::LayerFunction::Drill);
    CHECK(r.layers[0].bounds.width() == doctest::Approx(12.0));
    CHECK_FALSE(r.layers[1].hairlines.isEmpty()); // contorno de ancho cero

    // Mismo contenido dentro de un ZIP (con una carpeta)
    const QString zipPath = tmp.path() + "/fab.zip";
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_file(&zip, zipPath.toUtf8().constData(), 0));
    mz_zip_writer_add_mem(&zip, "gerbers/", "", 0, MZ_DEFAULT_COMPRESSION);
    mz_zip_writer_add_mem(&zip, "gerbers/placa-F_Cu.gbr", kTopCopper, strlen(kTopCopper), MZ_DEFAULT_COMPRESSION);
    mz_zip_writer_add_mem(&zip, "gerbers/placa.drl", kDrill, strlen(kDrill), MZ_DEFAULT_COMPRESSION);
    mz_zip_writer_finalize_archive(&zip);
    mz_zip_writer_end(&zip);

    auto z = importFiles({zipPath});
    REQUIRE(z.layers.size() == 2);
    CHECK(z.layers[0].name == "gerbers/placa-F_Cu.gbr");
    CHECK(z.layers[1].format == SourceFormat::Excellon);

    // ZIP corrupto: mensaje de error, sin fallo
    writeFile(tmp.path() + "/roto.zip", "PK esto no es un zip");
    auto bad = importFiles({tmp.path() + "/roto.zip"});
    CHECK(bad.layers.isEmpty());
    CHECK_FALSE(bad.messages.isEmpty());
}

TEST_CASE("Modelo de proyecto: función manual, colores y orden de dibujo")
{
    QTemporaryDir tmp;
    writeFile(tmp.path() + "/capa1.gbr", kTopCopper); // X2 => cobre superior
    writeFile(tmp.path() + "/desconocida.gbr", "%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,1*%\nD10*\nX0Y0D03*\nM02*\n");
    writeFile(tmp.path() + "/placa-Edge_Cuts.gbr", kEdge);
    auto r = importFiles({tmp.path() + "/capa1.gbr", tmp.path() + "/desconocida.gbr", tmp.path() + "/placa-Edge_Cuts.gbr"});
    REQUIRE(r.layers.size() == 3);

    ProjectModel m;
    m.addLayers(r.layers);
    CHECK(m.at(1).function == layers::LayerFunction::Unknown);
    m.setFunction(1, layers::LayerFunction::BottomCopper);
    CHECK(m.at(1).functionAssignedManually);
    CHECK(m.at(1).color == defaultColor(layers::LayerFunction::BottomCopper));

    auto order = m.drawingOrder();
    CHECK(order.front() == 1); // cobre inferior debajo
    CHECK(order.back() == 2);  // contorno encima
    CHECK(m.allBounds().width() == doctest::Approx(14.0));
}
