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

#include "services/ProjectFile.h"
#include "services/ToolLibraryStore.h"

TEST_CASE("Biblioteca de herramientas: creación inicial, ida y vuelta, archivo dañado")
{
    QTemporaryDir tmp;
    ToolLibraryStore store(tmp.path() + "/tools.json");
    auto lib = store.load();
    REQUIRE(lib.size() == tools::defaultToolLibrary().size());
    CHECK(QFile::exists(store.filePath()));

    tools::Tool laser;
    laser.id = tools::newToolId();
    laser.name = "Láser 5 W";
    laser.type = tools::ToolType::Laser;
    laser.tipDiameter = 0.08;
    laser.laserPower = 65;
    laser.laserPasses = 3;
    lib.push_back(laser);
    REQUIRE(store.save(lib));

    auto again = store.load();
    REQUIRE(again.size() == lib.size());
    const auto &l = again.back();
    CHECK(l.id == laser.id);
    CHECK(l.type == tools::ToolType::Laser);
    CHECK(l.tipDiameter == doctest::Approx(0.08));
    CHECK(l.laserPasses == 3);
    CHECK(QString::fromStdString(l.name) == QString::fromUtf8("Láser 5 W"));

    writeFile(store.filePath(), "{ roto");
    QString err;
    auto fallback = store.load(&err);
    CHECK_FALSE(err.isEmpty());
    CHECK(fallback.size() == tools::defaultToolLibrary().size());
}

TEST_CASE("Proyecto .adza: guardar y abrir conserva capas, estilos y placa")
{
    QTemporaryDir tmp;
    writeFile(tmp.path() + "/placa-F_Cu.gbr", kTopCopper);
    writeFile(tmp.path() + "/rara.gbr", "%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,1*%\nD10*\nX0Y0D03*\nM02*\n");
    writeFile(tmp.path() + "/placa-Edge_Cuts.gbr", kEdge);
    writeFile(tmp.path() + "/placa.drl", kDrill);
    auto r = importFiles({tmp.path() + "/placa-F_Cu.gbr", tmp.path() + "/rara.gbr",
                          tmp.path() + "/placa-Edge_Cuts.gbr", tmp.path() + "/placa.drl"});
    REQUIRE(r.layers.size() == 4);

    ProjectModel m;
    m.addLayers(r.layers);
    m.setFunction(1, layers::LayerFunction::BottomCopper);
    m.setColor(0, QColor(10, 20, 30));
    m.setOpacity(0, 0.5);
    m.setVisible(3, false);
    CHECK(m.designBounds().width() == doctest::Approx(14.0)); // contorno
    board::BoardSetup b = m.board();
    b.sides = board::Sides::Double;
    b.thickness = 0.8;
    b.margin = 3;
    geo::BBox d;
    d.extend(geo::Point(m.designBounds().left(), m.designBounds().top()));
    d.extend(geo::Point(m.designBounds().right(), m.designBounds().bottom()));
    b.fitStockTo(d);
    m.setBoard(b);
    CHECK(m.isModified());

    const QString path = tmp.path() + "/prueba.adza";
    QString err;
    REQUIRE(saveProject(path, m, "Genmitsu", &err));

    // Los archivos originales pueden desaparecer: el proyecto es autocontenido
    QFile::remove(tmp.path() + "/placa-F_Cu.gbr");

    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    REQUIRE(loaded.layers.size() == 4);
    CHECK(loaded.machineName == "Genmitsu");
    CHECK(loaded.layers[1].function == layers::LayerFunction::BottomCopper);
    CHECK(loaded.layers[1].functionAssignedManually);
    CHECK(loaded.layers[0].color == QColor(10, 20, 30));
    CHECK(loaded.layers[0].opacity == doctest::Approx(0.5));
    CHECK_FALSE(loaded.layers[3].visible);
    CHECK(loaded.layers[0].source.bounds.width() == doctest::Approx(12.0));
    CHECK(loaded.board.sides == board::Sides::Double);
    CHECK(loaded.board.thickness == doctest::Approx(0.8));
    CHECK(loaded.board.stockDefined);
    CHECK(loaded.board.stockWidth == doctest::Approx(20.0));

    ProjectModel m2;
    m2.reset(loaded.layers, loaded.board);
    CHECK_FALSE(m2.isModified());

    // Archivo que no es un proyecto
    auto bad = loadProject(tmp.path() + "/placa.drl");
    CHECK_FALSE(bad.ok);
    CHECK_FALSE(bad.error.isEmpty());
}

TEST_CASE("Capas que no se fabrican según la configuración de la placa")
{
    QTemporaryDir tmp;
    writeFile(tmp.path() + "/p-F_Cu.gbr", kTopCopper);
    writeFile(tmp.path() + "/p-B_Cu.gbr", "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,1*%\nD10*\nX0Y0D03*\nM02*\n");
    auto r = importFiles({tmp.path() + "/p-F_Cu.gbr", tmp.path() + "/p-B_Cu.gbr"});
    ProjectModel m;
    m.addLayers(r.layers);
    auto b = m.board();
    b.sides = board::Sides::Single;
    b.singleSidedCopper = board::CopperSide::Bottom;
    m.setBoard(b);
    CHECK_FALSE(m.isFabricated(0));  // cobre superior
    CHECK(m.isFabricated(1));
    b.sides = board::Sides::Double;
    m.setBoard(b);
    CHECK(m.isFabricated(0));
    CHECK(m.isFabricated(1));
}
