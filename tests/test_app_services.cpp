// SPDX-License-Identifier: MIT
// Pruebas de los servicios de la aplicación (Qt Core/Gui, sin ventanas).
#include <doctest.h>

#include "services/ImportService.h"
#include "services/MachineProfileStore.h"
#include "services/ProjectModel.h"
#include "services/UsageLog.h"

#include <QJsonArray>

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

#include "services/CamContextBuilder.h"

namespace {
// Contorno de 30 × 20 dibujado como 4 trazos sueltos (como lo exporta KiCad)
const char *kEdgeSegments = "%TF.FileFunction,Profile,NP*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10C,0.1*%\nD10*\nG01*\n"
                            "X0Y0D02*\nX30000000Y0D01*\nX30000000Y20000000D02*\nX30000000Y0D01*\n"
                            "X30000000Y20000000D02*\nX0Y20000000D01*\nX0Y0D02*\nX0Y20000000D01*\nM02*\n";
const char *kPads = "%TF.FileFunction,Copper,L2,Bot*%\n%FSLAX26Y26*%\n%MOMM*%\n%ADD10R,2X2*%\nD10*\n"
                    "X10000000Y10000000D03*\nX20000000Y10000000D03*\nM02*\n";
const char *kHoles = "M48\nMETRIC\nT1C0.8\nT2C3.0\n%\nT1\nX10.0Y10.0\nX20.0Y10.0\nT2\nX5.0Y5.0\nM30\n";
} // namespace

TEST_CASE("Contexto CAM: cobre, contorno de trazos sueltos, taladros y rotación del diseño")
{
    QTemporaryDir tmp;
    writeFile(tmp.path() + "/p-Edge_Cuts.gbr", kEdgeSegments);
    writeFile(tmp.path() + "/p-B_Cu.gbr", kPads);
    writeFile(tmp.path() + "/p-PTH.drl", kHoles);
    auto r = importFiles({tmp.path() + "/p-Edge_Cuts.gbr", tmp.path() + "/p-B_Cu.gbr", tmp.path() + "/p-PTH.drl"});
    ProjectModel m;
    m.addLayers(r.layers);
    auto machine = machine::genmitsu3020ProMaxV2();
    auto lib = tools::defaultToolLibrary();

    auto in = buildCamContext(m, machine, lib);
    CHECK(in.ctx.hasOutline);
    CHECK(std::fabs(geo::area(in.ctx.outlineRegion)) == doctest::Approx(600.0));
    CHECK(std::fabs(geo::area(in.ctx.copperBottom)) == doctest::Approx(8.0));
    CHECK(in.ctx.copperTop.empty());
    REQUIRE(in.ctx.holes.size() == 3);
    CHECK(in.ctx.holes[0].plating == 1);

    // Rotar el diseño 90° alrededor de su centro (15,10): el contorno pasa a 20 × 30
    board::DesignPlacement pl;
    pl.pivot = geo::Point(m.unplacedDesignCenter().x(), m.unplacedDesignCenter().y());
    pl.pivotSet = true;
    pl.rotationDeg = 90;
    REQUIRE(m.setPlacement(pl));
    CHECK(m.designBounds().width() == doctest::Approx(20.0));
    CHECK(m.designBounds().height() == doctest::Approx(30.0));
    auto in2 = buildCamContext(m, machine, lib);
    const auto ob = geo::bounds(in2.ctx.outlineRegion);
    CHECK(ob.width() == doctest::Approx(20.0));
    CHECK(ob.height() == doctest::Approx(30.0));
    // El taladro de (5,5) gira alrededor de (15,10) hasta (20,0)
    CHECK(in2.ctx.holes[2].pos.x == doctest::Approx(20.0));
    CHECK(in2.ctx.holes[2].pos.y == doctest::Approx(0.0));

    // Operaciones generadas con el contexto real
    auto b = m.board();
    geo::BBox d;
    d.extend(geo::Point(m.designBounds().left(), m.designBounds().top()));
    d.extend(geo::Point(m.designBounds().right(), m.designBounds().bottom()));
    b.fitStockTo(d);
    m.setBoard(b);
    auto in3 = buildCamContext(m, machine, lib);
    auto contour = cam::defaultSpec(cam::OperationType::Contour, lib, board::MachiningSide::Bottom);
    auto res = cam::generateOperation(contour, in3.ctx);
    CHECK(res.ok());
    auto iso = cam::defaultSpec(cam::OperationType::Isolation, lib, board::MachiningSide::Bottom);
    CHECK(cam::generateOperation(iso, in3.ctx).ok());
}

TEST_CASE("Secuencia: añadir, mover, invalidar, bloqueo y persistencia")
{
    QTemporaryDir tmp;
    writeFile(tmp.path() + "/p-Edge_Cuts.gbr", kEdgeSegments);
    writeFile(tmp.path() + "/p-B_Cu.gbr", kPads);
    auto r = importFiles({tmp.path() + "/p-Edge_Cuts.gbr", tmp.path() + "/p-B_Cu.gbr"});
    ProjectModel m;
    m.setAutoPauses(false);   // esta prueba trata solo del orden (las pausas tienen la suya)
    m.addLayers(r.layers);
    auto lib = tools::defaultToolLibrary();
    const int a = m.addOperation(cam::defaultSpec(cam::OperationType::Contour, lib, board::MachiningSide::Bottom));
    const int b = m.addOperation(cam::defaultSpec(cam::OperationType::Isolation, lib, board::MachiningSide::Bottom));
    const int c = m.addOperation(cam::defaultSpec(cam::OperationType::Drilling, lib, board::MachiningSide::Bottom));
    CHECK(a == 0);
    CHECK(c == 2);
    // Contorneado primero: aviso
    int w = 0;
    for (const auto &x : m.sequenceDiagnostics())
        w += x.severity == Severity::Warning;
    CHECK(w == 1);
    // Mover el contorneado al final
    m.moveOperation(0, 2);
    CHECK(m.operation(2).spec.type == cam::OperationType::Contour);
    CHECK(m.operation(0).spec.type == cam::OperationType::Isolation);
    w = 0;
    for (const auto &x : m.sequenceDiagnostics())
        w += x.severity == Severity::Warning;
    CHECK(w == 0);
    (void)b;

    // Un resultado se descarta si la especificación cambió mientras se calculaba
    const quint64 rev = m.operation(0).revision;
    auto spec = m.operation(0).spec;
    spec.passes = 3;
    m.setOperationSpec(0, spec);
    CHECK_FALSE(m.setOperationResult(0, rev, std::make_shared<cam::OperationResult>()));
    CHECK(m.setOperationResult(0, m.operation(0).revision, std::make_shared<cam::OperationResult>()));
    CHECK(m.operation(0).status == OpStatus::Ready);
    // «Evitar pasadas innecesarias» depende de las operaciones anteriores: si una cambia, la posterior se recalcula
    {
        auto fine = m.operation(1).spec;
        fine.skipCleared = true;
        m.setOperationSpec(1, fine);
        CHECK(m.setOperationResult(1, m.operation(1).revision, std::make_shared<cam::OperationResult>()));
        CHECK(m.operation(1).status == OpStatus::Ready);
        auto first = m.operation(0).spec;
        first.overlap = 0.55;
        m.setOperationSpec(0, first);
        CHECK(m.operation(1).status == OpStatus::Stale);
        // Y se guarda con el proyecto
        const QString p = QDir::tempPath() + "/evitar-pasadas.adza";
        REQUIRE(saveProject(p, m, "x"));
        auto back = loadProject(p);
        REQUIRE(back.ok);
        bool found = false;
        for (const auto &o : back.operations)
            found |= o.skipCleared;
        CHECK(found);
        QFile::remove(p);
        CHECK(m.setOperationResult(0, m.operation(0).revision, std::make_shared<cam::OperationResult>()));
    }
    // Cambiar la placa invalida las trayectorias
    m.setBoard(m.board());
    CHECK(m.operation(0).status == OpStatus::Stale);

    // Bloqueo de la colocación
    board::DesignPlacement pl = m.placement();
    pl.locked = true;
    REQUIRE(m.setPlacement(pl));
    pl.offsetX = 5;
    CHECK_FALSE(m.setPlacement(pl));
    CHECK(m.placement().offsetX == doctest::Approx(0.0));

    // Persistencia de la secuencia (en orden) y de la colocación
    const QString path = tmp.path() + "/seq.adza";
    REQUIRE(saveProject(path, m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    REQUIRE(loaded.operations.size() == 3);
    CHECK(loaded.operations[0].type == cam::OperationType::Isolation);
    CHECK(loaded.operations[0].passes == 3);
    CHECK(loaded.operations[2].type == cam::OperationType::Contour);
    CHECK(loaded.operations[0].tool.name == m.operation(0).spec.tool.name);
    CHECK(loaded.placement.locked);
}

// ===========================================================================
// Etapa E: pausas en el modelo, persistencia, perfil y exportación de G-code
// ===========================================================================
#include "services/GcodeExport.h"
#include "gcode/GcodeProgram.h"

namespace {
int countPauses(const ProjectModel &m)
{
    int n = 0;
    for (const auto &o : m.operations())
        n += o.spec.isPause();
    return n;
}

/// Genera todas las operaciones del modelo de forma síncrona.
void generateAll(ProjectModel &m, const machine::MachineProfile &machine, const std::vector<tools::Tool> &lib)
{
    for (int i = 0; i < m.operationCount(); ++i) {
        if (m.operation(i).spec.isPause())
            continue;
        auto in = buildCamContext(m, machine, lib);
        auto r = std::make_shared<cam::OperationResult>(cam::generateOperation(m.operation(i).spec, in.ctx));
        const std::string id = m.operation(i).spec.id;
        m.setOperationResult(i, m.operation(i).revision, r);
        i = m.indexOfOperation(id);   // las pausas automáticas pueden mover la operación
    }
}
} // namespace

TEST_CASE("Perfil de máquina: los campos nuevos se guardan y se validan")
{
    QTemporaryDir tmp;
    MachineProfileStore store(tmp.path());
    store.ensureDefault();
    machine::MachineProfile p;
    REQUIRE(store.load(store.activeName(), p));
    CHECK(p.toolChangeZ >= p.safeZ);
    p.toolChangeZ = 35;
    p.accelXY = 321;
    p.laserMaxS = 255;
    p.spindleSpinup = 4.5;
    CHECK(p.laserSharesSpindleMax);   // por defecto, la escala del husillo
    CHECK(p.laserPointerS == doctest::Approx(45));
    CHECK(p.effectiveLaserMaxS() == doctest::Approx(p.spindleMaxRpm));
    p.laserSharesSpindleMax = false;
    p.laserPointerS = 30;
    p.autoLaserMode = false;
    CHECK_FALSE(p.laserOffsetKnown());
    p.laserOffsetX = 32.4, p.laserOffsetY = -18.75, p.laserOffsetDate = "2026-12-05 21:40";
    CHECK(p.effectiveLaserMaxS() == doctest::Approx(255));
    REQUIRE(store.save(p));
    machine::MachineProfile q;
    REQUIRE(store.load(p.name.c_str(), q));
    CHECK(q.toolChangeZ == doctest::Approx(35));
    CHECK(q.accelXY == doctest::Approx(321));
    CHECK(q.laserMaxS == doctest::Approx(255));
    CHECK(q.spindleSpinup == doctest::Approx(4.5));
    CHECK_FALSE(q.laserSharesSpindleMax);
    CHECK(q.laserPointerS == doctest::Approx(30));
    CHECK_FALSE(q.autoLaserMode);
    CHECK(q.laserOffsetKnown());
    CHECK(q.laserOffsetX == doctest::Approx(32.4));
    CHECK(q.laserOffsetY == doctest::Approx(-18.75));
    CHECK(q.laserOffsetDate == "2026-12-05 21:40");
    q.laserPointerS = 300;   // por encima del máximo del láser
    CHECK(hasErrors(machine::validate(q)));
    q.laserPointerS = 30;
    q.toolChangeZ = q.safeZ - 1;
    CHECK(hasErrors(machine::validate(q)));
}

TEST_CASE("Pausas automáticas en el modelo, persistencia y exportación")
{
    QTemporaryDir tmp;
    writeFile(tmp.path() + "/p-Edge_Cuts.gbr", kEdgeSegments);
    writeFile(tmp.path() + "/p-B_Cu.gbr", kPads);
    writeFile(tmp.path() + "/p.drl", kHoles);
    auto r = importFiles({tmp.path() + "/p-Edge_Cuts.gbr", tmp.path() + "/p-B_Cu.gbr", tmp.path() + "/p.drl"});
    ProjectModel m;
    m.addLayers(r.layers);
    auto b = m.board();
    geo::BBox d;
    d.extend(geo::Point(m.designBounds().left(), m.designBounds().top()));
    d.extend(geo::Point(m.designBounds().right(), m.designBounds().bottom()));
    b.fitStockTo(d);
    m.setBoard(b);
    auto lib = tools::defaultToolLibrary();
    const auto machine = machine::genmitsu3020ProMaxV2();
    CHECK(m.sequenceSettings().autoPauses);

    // Aislamiento (fresa en V) y contorneado (fresa de 2 mm): una pausa entre ambos
    m.addOperation(cam::defaultSpec(cam::OperationType::Isolation, lib, board::MachiningSide::Bottom));
    m.addOperation(cam::defaultSpec(cam::OperationType::Contour, lib, board::MachiningSide::Bottom));
    REQUIRE(m.operationCount() == 3);
    REQUIRE(m.operation(1).spec.isPause());
    CHECK(m.operation(1).spec.automatic);
    CHECK(m.operation(1).status == OpStatus::Ready);
    const std::string pauseId = m.operation(1).spec.id;

    // La perforación al principio: sus brocas aún no se conocen, pausa antes del aislamiento
    const int drill = m.addOperation(cam::defaultSpec(cam::OperationType::Drilling, lib, board::MachiningSide::Bottom));
    m.moveOperation(drill, 0);
    CHECK(m.operation(0).spec.type == cam::OperationType::Drilling);
    CHECK(m.operation(1).spec.isPause());
    CHECK(countPauses(m) == 2);
    CHECK(m.indexOfOperation(pauseId) >= 0);   // la pausa existente se conserva

    // Una pausa manual entre dos operaciones sustituye a la automática
    m.setOperationSpec(1, [&] {
        auto s = m.operation(1).spec;
        s.automatic = false;
        s.pauseMessage = "Revisar las virutas";
        return s;
    }());
    CHECK(countPauses(m) == 2);
    CHECK_FALSE(m.operation(1).spec.automatic);

    // Generar todo y exportar
    generateAll(m, machine, lib);
    for (const auto &o : m.operations())
        if (!o.spec.isPause()) {
            INFO(o.spec.name);
            CHECK(o.status == OpStatus::Ready);
            CHECK(o.result->ok());
        }
    auto g = buildGcode(m, machine, "prueba");
    for (const auto &x : g.diagnostics)
        INFO(x.message);
    REQUIRE(g.ok());
    // Perforación: broca 0.8 (dos agujeros) + fresado del de 3 mm → archivo aparte
    CHECK(g.pauses >= 3);
    CHECK(static_cast<int>(g.files.size()) == g.pauses + 1);
    for (const auto &f : g.files) {
        auto p = gcode::parseProgram(f.text, {});
        CHECK(p.ok());
        CHECK(p.pauseCount == 0);                 // ningún M0
    }
    CHECK(std::any_of(g.files.begin(), g.files.end(), [](const cam::GcodeFile &f) {
        return f.beforeRunning.find("Revisar las virutas") != std::string::npos;
    }));

    // Archivos separados en carpeta (+ LEEME) y ZIP con los mismos archivos
    const QStringList written = writeGcodeFiles(g, tmp.path(), "prueba");
    CHECK(written.size() == static_cast<int>(g.files.size()) + 1);
    CHECK(QFile::exists(tmp.path() + "/" + QString::fromStdString(g.files[0].name)));
    CHECK(QFile::exists(tmp.path() + "/prueba_LEEME.txt"));
    const QString zipPath = tmp.path() + "/trabajo.zip";
    REQUIRE(writeGcodeZip(g, zipPath, "prueba"));
    {
        QFile zf(zipPath);
        REQUIRE(zf.open(QIODevice::ReadOnly));
        const QByteArray bytes = zf.readAll();
        mz_zip_archive zip{};
        REQUIRE(mz_zip_reader_init_mem(&zip, bytes.constData(), static_cast<size_t>(bytes.size()), 0));
        CHECK(mz_zip_reader_get_num_files(&zip) == g.files.size() + 1);
        CHECK(mz_zip_reader_locate_file(&zip, "LEEME.txt", nullptr, 0) >= 0);
        size_t sz = 0;
        void *data = mz_zip_reader_extract_file_to_heap(&zip, g.files.back().name.c_str(), &sz, 0);
        REQUIRE(data);
        CHECK(std::string(static_cast<const char *>(data), sz) == g.files.back().text);
        mz_free(data);
        mz_zip_reader_end(&zip);
    }
    CHECK(jobReadme(g, "prueba").contains("EN ESTE ORDEN"));

    // Una operación desactualizada impide exportar
    m.setBoard(m.board());
    CHECK_FALSE(buildGcode(m, machine, "prueba").ok());

    // Persistencia: pausas y ajustes de la secuencia
    const QString path = tmp.path() + "/pausas.adza";
    REQUIRE(saveProject(path, m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.sequence.autoPauses);
    REQUIRE(loaded.operations.size() == static_cast<qsizetype>(m.operationCount()));
    CHECK(loaded.operations[1].isPause());
    CHECK(loaded.operations[1].pauseMessage == "Revisar las virutas");
    CHECK_FALSE(loaded.operations[1].automatic);
    int autoCount = 0;
    for (const auto &s : loaded.operations)
        autoCount += s.isPause() && s.automatic && s.recalibrateZ && s.pauseReason == cam::PauseReason::ToolChange;
    CHECK(autoCount == 1);

    // Desactivar las pausas automáticas las conserva como manuales
    m.setAutoPauses(false);
    for (const auto &o : m.operations())
        CHECK_FALSE(o.spec.automatic);
    CHECK(countPauses(m) == 2);
}

#include "services/MachineLink.h"
#include "machine/GrblCommands.h"

TEST_CASE("Máquina simulada: movimientos, sonda, papel y choques")
{
    SimulatedMachineLink sim;
    int replies = 0;
    QObject::connect(&sim, &MachineLink::response, [&](const QString &, const QString &, bool) { ++replies; });
    // Al principio el cero Z coincide con la superficie
    CHECK(sim.surfaceWorkZ() == doctest::Approx(0));
    // Herramienta nueva 1.5 mm más larga: el cero deja de valer
    sim.simulateToolChange(1.5);
    CHECK(sim.surfaceWorkZ() == doctest::Approx(1.5));
    // Bajar a 3 mm de la superficie y medir con la sonda
    const double gap = sim.tipGap();
    sim.send(QString::fromStdString(machine::grbl::jog(0, 0, -(gap - 3), 300)));
    CHECK(sim.tipGap() == doctest::Approx(3).epsilon(1e-4));
    auto probe = machine::defaultContinuityProbe();
    probe.plateThickness = 0;
    for (const auto &l : machine::grbl::probeZ(probe, 5))
        sim.send(QString::fromStdString(l));
    CHECK_FALSE(sim.inAlarm());
    CHECK(sim.surfaceWorkZ() == doctest::Approx(0).epsilon(1e-4));
    CHECK(sim.workPosition().z() == doctest::Approx(5).epsilon(1e-4));
    // La sonda sin contacto en el recorrido → alarma
    sim.send(QString::fromStdString(machine::grbl::jog(0, 0, 30, 300)));
    sim.send("G21 G91");
    sim.send("G38.2 Z-5 F100");
    CHECK(sim.inAlarm());
    sim.send("$X");
    CHECK_FALSE(sim.inAlarm());
    // Método del papel: la punta a 0.1 mm del cobre
    sim.simulateToolChange(-0.7);
    sim.send(QString::fromStdString(machine::grbl::jog(0, 0, -(sim.tipGap() - 0.1), 300)));
    for (const auto &l : machine::grbl::paperZero(0.1, 5))
        sim.send(QString::fromStdString(l));
    CHECK(sim.surfaceWorkZ() == doctest::Approx(0).epsilon(1e-4));
    // Bajar por debajo de la superficie se detiene (choque)
    bool lastOk = true;
    QObject::connect(&sim, &MachineLink::response, [&](const QString &, const QString &, bool ok) { lastOk = ok; });
    sim.send(QString::fromStdString(machine::grbl::jog(0, 0, -20, 300)));
    CHECK_FALSE(lastOk);
    CHECK(sim.tipGap() == doctest::Approx(0));
    CHECK(replies > 10);
}

TEST_CASE("0.9.8: el corte del área de trabajo se guarda con su radio de esquinas")
{
    QTemporaryDir tmp;
    ProjectModel m;
    auto s = cam::defaultSpec(cam::OperationType::WorkAreaCut, tools::defaultToolLibrary(), board::MachiningSide::Top);
    s.cornerRadius = 7.25;
    m.addOperation(s);
    const QString path = tmp.path() + "/area.adza";
    REQUIRE(saveProject(path, m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    REQUIRE(loaded.operations.size() == 1);
    CHECK(loaded.operations[0].type == cam::OperationType::WorkAreaCut);
    CHECK(loaded.operations[0].cornerRadius == doctest::Approx(7.25));
}

#include "services/UndoHistory.h"

TEST_CASE("0.10.0: modo de trabajo y material base: modelo, deshacer y proyecto")
{
    ProjectModel m;
    UndoHistory h(&m);
    CHECK(m.workMode() == board::WorkMode::Pcb);
    int modeSignals = 0, materialSignals = 0;
    QObject::connect(&m, &ProjectModel::workModeChanged, [&](board::WorkMode) { ++modeSignals; });
    QObject::connect(&m, &ProjectModel::materialChanged, [&] { ++materialSignals; });
    m.setModified(false);
    m.setWorkMode(board::WorkMode::Standard);
    CHECK(m.isStandardMode());
    CHECK(modeSignals == 1);
    CHECK(m.isModified());
    m.setWorkMode(board::WorkMode::Standard);   // sin cambio: sin señal
    CHECK(modeSignals == 1);

    board::WorkMaterial mat;
    mat.type = board::MaterialType::Metal;
    mat.width = 120;
    mat.height = 80;
    mat.thickness = 6;
    m.setMaterial(mat);
    CHECK(materialSignals == 1);
    h.commit();
    // Deshacer devuelve el material anterior
    REQUIRE(h.canUndo());
    h.undo();
    CHECK(m.material() == board::WorkMaterial{});
    h.redo();
    CHECK(m.material() == mat);

    // Se guarda con el proyecto
    QTemporaryDir tmp;
    const QString path = tmp.path() + "/estandar.adza";
    REQUIRE(saveProject(path, m, "x"));
    const auto r = loadProject(path);
    REQUIRE(r.ok);
    CHECK(r.mode == board::WorkMode::Standard);
    CHECK(r.material == mat);
    // Al abrirlo, el modelo recupera el modo y el material sin quedar modificado
    ProjectModel m2;
    int m2Mode = 0;
    QObject::connect(&m2, &ProjectModel::workModeChanged, [&](board::WorkMode) { ++m2Mode; });
    m2.reset(r.layers, r.board, r.placement, r.operations, r.sequence, r.calibration, r.mode, r.material);
    CHECK(m2.isStandardMode());
    CHECK(m2Mode == 1);
    CHECK(m2.material() == mat);
    CHECK_FALSE(m2.isModified());
    // Un material sin datos (proyectos anteriores) toma los valores por defecto
    CHECK(materialFromJson(QJsonObject{}) == board::WorkMaterial{});
}

TEST_CASE("0.10.1: trabajo del modo estándar: programas G-code validados, en el proyecto y con deshacer")
{
    ProjectModel m;
    UndoHistory h(&m);
    m.setWorkMode(board::WorkMode::Standard);
    board::WorkMaterial mat;
    mat.width = 100;
    mat.height = 80;
    mat.thickness = 12;
    m.setMaterial(mat);
    const auto machine = machine::genmitsu3020ProMaxV2();
    // Sin programas: error (no hay nada que enviar)
    CHECK_FALSE(buildGcode(m, machine, "x").ok());

    GcodeSource a;
    a.name = "pieza.nc";
    a.text = "G90 G21\nT1 M6\nS9000 M3\nG0 X10 Y10\nG0 Z5\nG1 Z-2 F300\nG1 X50 F800\nG0 Z15\nM30\n";
    GcodeSource b;
    b.name = "perfil.nc";
    b.text = "G90 G21\nS9000 M3\nG0 X5 Y5\nG1 Z-13 F200\nG1 X130 F800\nG0 Z15\nM30\n";
    m.addGcodePrograms({a, b});
    h.commit();
    const auto job = buildStandardJob(m, machine);
    REQUIRE(job.job.files.size() == 2);
    CHECK(job.job.ok());   // solo advertencias
    CHECK(job.programs.size() == 2);
    CHECK(job.toolChanges == std::vector<int>{1, 0});
    CHECK(job.job.files[0].text.find("M5 M0") != std::string::npos);
    CHECK(job.job.files[0].text.find("M6") == std::string::npos);
    CHECK(job.job.files[1].toolChange);      // el segundo archivo: otra herramienta, cero Z de nuevo
    CHECK(job.job.files[1].recalibrateZ);
    CHECK(job.job.files[0].side == board::MachiningSide::Top);
    bool outside = false, named = false;
    for (const auto &d : job.fileDiagnostics[1])
        outside |= d.message.find("fuera del material") != std::string::npos;
    for (const auto &d : job.job.diagnostics)
        named |= d.message.rfind("«perfil.nc», línea ", 0) == 0;
    CHECK(outside);
    CHECK(named);
    // buildGcode devuelve lo mismo en modo estándar
    CHECK(buildGcode(m, machine, "x").files.size() == 2);

    // Un comando que GRBL no tiene: error, no se puede enviar
    GcodeSource bad;
    bad.name = "malo.nc";
    bad.text = "G21\nG43 H1 Z15\nM30\n";
    m.addGcodePrograms({bad});
    CHECK_FALSE(buildGcode(m, machine, "x").ok());
    h.commit();
    h.undo();   // se quita el último programa
    CHECK(m.gcodePrograms().size() == 2);
    CHECK(buildGcode(m, machine, "x").ok());

    // Se guarda una copia exacta dentro del proyecto
    QTemporaryDir tmp;
    const QString path = tmp.path() + "/programas.adza";
    REQUIRE(saveProject(path, m, "x"));
    const auto r = loadProject(path);
    REQUIRE(r.ok);
    REQUIRE(r.gcode.size() == 2);
    CHECK(r.gcode[0].name == "pieza.nc");
    CHECK(r.gcode[0].text == a.text);
    CHECK(r.gcode[1].text == b.text);
    ProjectModel m2;
    m2.reset(r.layers, r.board, r.placement, r.operations, r.sequence, r.calibration, r.mode, r.material, r.gcode);
    CHECK(m2.gcodePrograms().size() == 2);
    CHECK_FALSE(m2.isModified());

    // Orden de ejecución
    m.moveGcodeProgram(1, 0);
    CHECK(m.gcodePrograms()[0].name == "perfil.nc");
    m.removeGcodeProgram(0);
    CHECK(m.gcodePrograms().size() == 1);
    m.clearGcodePrograms();
    CHECK(m.gcodePrograms().isEmpty());
}

TEST_CASE("0.10.2: colocación del programa: se aplica al trabajo, se guarda y se deshace")
{
    ProjectModel m;
    UndoHistory h(&m);
    m.setWorkMode(board::WorkMode::Standard);
    board::WorkMaterial mat;
    mat.width = 200;
    mat.height = 150;
    mat.thickness = 12;
    m.setMaterial(mat);
    GcodeSource a;
    a.name = "rect.nc";
    a.text = "G90 G21\nS9000 M3\nG0 X10 Y10\nG1 Z-1 F300\nG1 X50 F800\nG1 Y30\nG1 X10\nG1 Y10\nG0 Z5\nM30\n";
    m.addGcodePrograms({a});
    h.commit();
    const auto machine = machine::genmitsu3020ProMaxV2();
    auto job = buildStandardJob(m, machine);
    CHECK_FALSE(job.transformed);
    CHECK(job.job.files[0].text == a.text.toStdString());

    // Girar 90° alrededor del centro de lo que corta (30, 20) y desplazar
    gcode::JobTransform t;
    t.rotationDeg = 90;
    t.dx = 50;
    t.dy = 40;
    t.pivot = gcode::JobTransform::Pivot::CutCenter;
    m.setJobTransform(t);
    h.commit();
    job = buildStandardJob(m, machine);
    REQUIRE(job.transformed);
    CHECK(job.pivotX == doctest::Approx(30));
    CHECK(job.pivotY == doctest::Approx(20));
    REQUIRE(job.job.ok());
    double x0, y0, x1, y1;
    REQUIRE(gcode::feedBounds(*job.programs[0], x0, y0, x1, y1));
    // El rectángulo de 40 × 20 queda de 20 × 40, con el centro en (80, 60)
    CHECK(x1 - x0 == doctest::Approx(20));
    CHECK(y1 - y0 == doctest::Approx(40));
    CHECK((x0 + x1) / 2 == doctest::Approx(80));
    CHECK((y0 + y1) / 2 == doctest::Approx(60));
    CHECK(buildGcode(m, machine, "x").files[0].text == job.job.files[0].text);   // lo que se envía

    // Se guarda con el proyecto
    QTemporaryDir tmp;
    const QString path = tmp.path() + "/colocado.adza";
    REQUIRE(saveProject(path, m, "x"));
    const auto r = loadProject(path);
    REQUIRE(r.ok);
    CHECK(r.jobTransform == t);
    // Por defecto se gira alrededor de X0 Y0 del programa: 90° llevan (10..50, 10..30) a (−30..−10, 10..50)
    {
        gcode::JobTransform o;
        o.rotationDeg = 90;
        CHECK(o.pivot == gcode::JobTransform::Pivot::ProgramOrigin);
        m.setJobTransform(o);
        const auto jo = buildStandardJob(m, machine);
        REQUIRE(gcode::feedBounds(*jo.programs[0], x0, y0, x1, y1));
        CHECK(x0 == doctest::Approx(-30));
        CHECK(x1 == doctest::Approx(-10));
        CHECK(y0 == doctest::Approx(10));
        CHECK(y1 == doctest::Approx(50));
        // Un proyecto anterior sin el campo gira alrededor del centro (como se guardó)
        CHECK(jobTransformFromJson(QJsonObject{{"rotation", 90}}).pivot == gcode::JobTransform::Pivot::CutCenter);
        CHECK(jobTransformFromJson(jobTransformToJson(o)) == o);
        m.setJobTransform(t);
        h.commit();
    }
    // Deshacer vuelve al programa tal cual
    h.undo();
    CHECK(m.jobTransform().identity());
    CHECK_FALSE(buildStandardJob(m, machine).transformed);
}

TEST_CASE("0.11.0: plan de secciones: en el proyecto, con deshacer")
{
    ProjectModel m;
    UndoHistory h(&m);
    int changes = 0;
    QObject::connect(&m, &ProjectModel::sectionsChanged, [&] { ++changes; });
    calib::SectionPlan p;
    p.enabled = true;
    p.sectionW = 260, p.sectionH = 170, p.fiducialDiameter = 5, p.overlap = 0.8;
    p.fiducials = {{100, 90}, {180, 90}, {140, 150}};
    calib::Section s;
    s.x0 = 10, s.y0 = 20, s.w = 260, s.h = 170, s.cut = true;
    s.fiducials = {{true, 90.1, 70.2, true, 5.01}};
    s.fit.ok = true, s.fit.t.angleRad = 0.003, s.fit.t.tx = -9.9, s.fit.t.ty = -20.1, s.fit.maxResidual = 0.012;
    p.sections = {s, calib::Section{}};
    p.done = {1, 0, 1, 1};
    p.programKey = "abc";
    p.fiducialsDrilled = true;
    const std::vector<geo::Point> none, bottom{{20.0, 0.1}, {200.0, 0.4}}, left{{0.2, 20.0}, {0.1, 150.0}};
    p.firstEdges = calib::solveEdges(none, none, bottom, left, 450, 280);
    REQUIRE(p.firstEdges.measured);
    m.setSectionPlan(p);
    CHECK(changes == 1);
    h.commit();
    REQUIRE(h.canUndo());
    h.undo();
    CHECK_FALSE(m.sectionPlan().enabled);
    h.redo();
    CHECK(m.sectionPlan().enabled);
    QTemporaryDir tmp;
    const QString path = tmp.path() + "/secciones.adza";
    REQUIRE(saveProject(path, m, "x"));
    const auto r = loadProject(path);
    REQUIRE(r.ok);
    const auto &q = r.calibration.sections;
    CHECK(q.enabled);
    CHECK(q.sectionW == doctest::Approx(260));
    CHECK(q.fiducialDiameter == doctest::Approx(5));
    CHECK(q.overlap == doctest::Approx(0.8));
    REQUIRE(q.fiducials.size() == 3);
    CHECK(q.fiducials[2].y == doctest::Approx(150));
    REQUIRE(q.sections.size() == 2);
    CHECK(q.sections[0].cut);
    CHECK(q.sections[0].fit.t.tx == doctest::Approx(-9.9));
    CHECK(q.sections[0].fiducials[0].x == doctest::Approx(90.1));
    CHECK(q.done == std::vector<char>{1, 0, 1, 1});
    CHECK(q.programKey == "abc");
    CHECK(q.fiducialsDrilled);
    CHECK(q.firstEdges.measured);
    CHECK(q.firstEdges.angleDeg == doctest::Approx(p.firstEdges.angleDeg));
}

TEST_CASE("0.11.12: colocación por programa: el trabajo, deshacer, el proyecto y los proyectos antiguos")
{
    ProjectModel m;
    UndoHistory h(&m);
    m.setWorkMode(board::WorkMode::Standard);
    board::WorkMaterial mat;
    mat.width = 300;
    mat.height = 200;
    mat.thickness = 12;
    m.setMaterial(mat);
    const auto machine = machine::genmitsu3020ProMaxV2();
    GcodeSource a, b;
    a.name = "a.nc";
    a.text = "G90 G21\nS9000 M3\nG0 X10 Y10\nG0 Z5\nG1 Z-1 F300\nG1 X50 F800\nG0 Z5\nM30\n";
    b.name = "b.nc";
    b.text = "G90 G21\nS9000 M3\nG0 X100 Y50\nG0 Z5\nG1 Z-1 F300\nG1 X120 F800\nG0 Z5\nM30\n";
    m.addGcodePrograms({a, b});
    h.commit();
    auto bounds = [&](int i, double &x0, double &y0, double &x1, double &y1) {
        const auto job = buildStandardJob(m, machine);
        REQUIRE(job.programs.size() == 2);
        return gcode::feedBounds(*job.programs[static_cast<size_t>(i)], x0, y0, x1, y1);
    };
    double x0, y0, x1, y1;
    // Mover solo b: a no se mueve
    gcode::JobTransform tb;
    tb.dx = 30, tb.dy = -20;
    m.setProgramTransform(1, tb);
    h.commit();
    REQUIRE(bounds(0, x0, y0, x1, y1));
    CHECK(x0 == doctest::Approx(10));
    CHECK(y0 == doctest::Approx(10));
    REQUIRE(bounds(1, x0, y0, x1, y1));
    CHECK(x0 == doctest::Approx(130));
    CHECK(y0 == doctest::Approx(30));
    CHECK(m.programTransform(0).identity());
    // Girar a 90° en su sitio (su propio centro)
    gcode::JobTransform ta;
    ta.rotationDeg = 90;
    ta.pivot = gcode::JobTransform::Pivot::CutCenter;
    m.setProgramTransform(0, ta);
    REQUIRE(bounds(0, x0, y0, x1, y1));
    CHECK(x0 == doctest::Approx(30));   // la línea de 10 a 50 en Y = 10, girada sobre (30, 10)
    CHECK(y0 == doctest::Approx(-10));
    CHECK(y1 == doctest::Approx(30));
    h.commit();
    // Deshacer: vuelve a sin girar
    h.undo();
    CHECK(m.programTransform(0).identity());
    CHECK(m.programTransform(1) == tb);
    h.redo();
    CHECK(m.programTransform(0) == ta);
    // En el proyecto, la de cada uno
    QTemporaryDir tmp;
    const QString path = tmp.path() + "/colocaciones.adza";
    REQUIRE(saveProject(path, m, "x"));
    const auto r = loadProject(path);
    REQUIRE(r.ok);
    REQUIRE(r.gcode.size() == 2);
    CHECK(r.gcode[0].transform == ta);
    CHECK(r.gcode[1].transform == tb);
    // Proyecto antiguo (una colocación común con «centro de lo que corta»): cada programa recibe
    // la misma, alrededor del centro del conjunto, y se colocan exactamente como antes
    QList<GcodeSource> old = {a, b};
    for (auto &g : old)
        g.hasOwnTransform = false;
    gcode::JobTransform common;
    common.rotationDeg = 90;
    common.dx = 5;
    common.pivot = gcode::JobTransform::Pivot::CutCenter;
    applyLegacyTransform(old, common);
    CHECK(old[0].transform.pivot == gcode::JobTransform::Pivot::GroupCenter);
    CHECK(old[1].transform.dx == doctest::Approx(5));
    ProjectModel m2;
    m2.setWorkMode(board::WorkMode::Standard);
    m2.setMaterial(mat);
    const board::BoardSetup bs;
    const board::DesignPlacement dp;
    const SequenceSettings ss;
    const calib::ProjectCalibration pc;
    m2.reset(QList<LayerItem>(), bs, dp, QList<cam::OperationSpec>(), ss, pc, board::WorkMode::Standard, mat, old, common);
    const auto job = buildStandardJob(m2, machine);
    REQUIRE(job.programs.size() == 2);
    // Antes: giro de 90° alrededor del centro de lo que cortan los dos (de X 10 a 120, Y 10 a 50 → (65, 30))
    const auto aff = gcode::makeAffine(common, 65, 30);
    double ex, ey;
    aff.apply(100, 50, ex, ey);   // el inicio del corte de b
    REQUIRE(gcode::feedBounds(*job.programs[1], x0, y0, x1, y1));
    CHECK(std::fabs(x0 - ex) < 1e-6);
    CHECK(std::min(y0, y1) == doctest::Approx(std::min(ey, ey + 20)).epsilon(1e-6));
}

TEST_CASE("0.12.1: grupos de colocación: se mueven juntos como un sólido; dos grupos independientes; espejo de grupo")
{
    ProjectModel m;
    UndoHistory h(&m);
    m.setWorkMode(board::WorkMode::Standard);
    board::WorkMaterial mat;
    mat.width = 400;
    mat.height = 300;
    mat.thickness = 18;
    m.setMaterial(mat);
    const auto machine = machine::genmitsu3020ProMaxV2();
    auto src = [](const char *name, double x, double y, bool arc) {
        GcodeSource g;
        g.name = name;
        std::string t = "G90 G21\nS9000 M3\nG0 X" + std::to_string(x) + " Y" + std::to_string(y) + "\nG0 Z5\nG1 Z-1 F300\n";
        t += arc ? "G2 X" + std::to_string(x + 20) + " Y" + std::to_string(y) + " I10 J0 F800\n" : "G1 X" + std::to_string(x + 20) + " F800\n";
        t += "G0 Z5\nM30\n";
        g.text = QByteArray::fromStdString(t);
        return g;
    };
    // Fresado, perforaciones y contorno (en un grupo) y otro fresado (el espejado, en otro)
    m.addGcodePrograms({src("fresado.nc", 50, 50, true), src("perforaciones.nc", 80, 90, false), src("contorno.nc", 40, 40, false),
                        src("fresado2.nc", 200, 50, true)});
    for (int i = 0; i < 3; ++i)
        m.setProgramGroup(i, "Original");
    m.setProgramGroup(3, "Espejado");
    CHECK(m.placementGroups() == QStringList{"Original", "Espejado"});
    h.commit();
    auto start = [&](const StandardJob &j, int i) {
        for (const auto &mv : j.programs[static_cast<size_t>(i)]->moves)
            if (mv.kind != gcode::MoveKind::Rapid && std::min(mv.from.z, mv.to.z) < 0 && std::hypot(mv.to.x - mv.from.x, mv.to.y - mv.from.y) > 1e-6)
                return geo::Point(mv.from.x, mv.from.y);
        return geo::Point(0.0, 0.0);
    };
    const auto before = buildStandardJob(m, machine);
    // Girar 90° el grupo «Original» alrededor de su centro y desplazarlo: los tres con la misma matriz
    gcode::JobTransform g;
    g.rotationDeg = 90, g.dx = 15, g.dy = -5, g.pivot = gcode::JobTransform::Pivot::GroupCenter;
    QHash<QString, gcode::JobTransform> gs{{"Original", g}, {"Espejado", gcode::JobTransform{}}};
    m.setPlacement({{}, {}, {}, {}}, gs);
    h.commit();
    const auto after = buildStandardJob(m, machine);
    // Centro del grupo: caja de lo que cortan los tres (X 40…100, Y 40…90; el arco baja a Y 40)
    double cx = 0, cy = 0;
    {
        geo::BBox b;
        for (int i = 0; i < 3; ++i) {
            double a0, b0, a1, b1;
            REQUIRE(gcode::feedBounds(*before.programs[static_cast<size_t>(i)], a0, b0, a1, b1));
            b.extend(geo::Point(a0, b0));
            b.extend(geo::Point(a1, b1));
        }
        cx = (b.minX + b.maxX) / 2, cy = (b.minY + b.maxY) / 2;
    }
    const auto G = gcode::makeAffine(g, cx, cy);
    for (int i = 0; i < 3; ++i) {
        const auto p0 = start(before, i), p1 = start(after, i);
        double ex, ey;
        G.apply(p0.x, p0.y, ex, ey);
        CHECK(p1.x == doctest::Approx(ex).epsilon(1e-6));
        CHECK(p1.y == doctest::Approx(ey).epsilon(1e-6));
    }
    // El otro grupo no se mueve
    CHECK(start(after, 3).x == doctest::Approx(start(before, 3).x));
    // Espejo del grupo «Espejado»: su arco G2 pasa a G3
    gs["Espejado"].mirrorX = true;
    gs["Espejado"].pivot = gcode::JobTransform::Pivot::CutCenter;
    m.setPlacement({{}, {}, {}, {}}, gs);
    {
        const auto j = buildStandardJob(m, machine);
        CHECK(j.job.files[3].text.find("G3") != std::string::npos);
        CHECK(j.job.files[3].text.find("G2 ") == std::string::npos);
        CHECK(j.job.files[0].text.find("G2") != std::string::npos);   // el del otro grupo, sin espejo
    }
    h.commit();
    // Deshacer: el espejo se va
    h.undo();
    CHECK_FALSE(m.groupTransform("Espejado").mirrorX);
    CHECK(m.groupTransform("Original") == g);
    // Sacar del grupo: vuelve a su colocación propia
    m.setProgramGroup(1, QString());
    CHECK(m.gcodePrograms()[1].group.isEmpty());
    CHECK(start(buildStandardJob(m, machine), 1).x == doctest::Approx(start(before, 1).x));
    // Renombrar y guardar
    m.renamePlacementGroup("Original", "Pieza A");
    CHECK(m.placementGroups().contains("Pieza A"));
    QTemporaryDir tmp;
    const QString path = tmp.path() + "/grupos.adza";
    REQUIRE(saveProject(path, m, "x"));
    const auto r = loadProject(path);
    REQUIRE(r.ok);
    CHECK(r.gcode[0].group == "Pieza A");
    CHECK(r.gcode[0].groupTransform == g);
    CHECK(r.gcode[1].group.isEmpty());
    CHECK(r.gcode[3].group == "Espejado");
}

// ---------------------------------------------------------------------------
// Registro de uso (monitoreo del flujo de trabajo)
namespace {
QList<QJsonObject> usageLines(const QString &path)
{
    QList<QJsonObject> out;
    QFile f(path);
    REQUIRE(f.open(QIODevice::ReadOnly | QIODevice::Text));
    while (!f.atEnd()) {
        const QByteArray l = f.readLine().trimmed();
        if (!l.isEmpty())
            out << QJsonDocument::fromJson(l).object();
    }
    return out;
}
} // namespace

TEST_CASE("Registro de uso: sesión, páginas, eventos y fin")
{
    using adza::app::UsageLog;
    QTemporaryDir tmp;
    auto &log = UsageLog::instance();
    REQUIRE(log.start(tmp.path()));
    CHECK(log.isActive());
    const QString file = log.currentFile();
    log.setPage(QStringLiteral("Preparar"));
    log.log(QStringLiteral("clic"), {{QStringLiteral("texto"), QStringLiteral("Generar")}});
    log.setPage(QStringLiteral("Simular"));
    adza::app::usage(QStringLiteral("atajo"), {{QStringLiteral("teclas"), QStringLiteral("Ctrl+S")}, {QStringLiteral("texto"), QStringLiteral("Guardar")}});
    log.stop();
    CHECK_FALSE(log.isActive());
    log.log(QStringLiteral("clic")); // inactivo: no se escribe

    const auto ev = usageLines(file);
    REQUIRE(ev.size() == 6);
    CHECK(ev[0].value("tipo").toString() == "inicio_sesion");
    CHECK(ev[1].value("tipo").toString() == "pagina");
    CHECK(ev[1].value("a").toString() == "Preparar");
    CHECK(ev[2].value("pag").toString() == "Preparar");
    CHECK(ev[2].value("texto").toString() == "Generar");
    CHECK(ev[3].value("de").toString() == "Preparar");
    CHECK(ev[4].value("pag").toString() == "Simular");
    CHECK(ev[5].value("tipo").toString() == "fin_sesion");
    for (int i = 0; i < ev.size(); ++i) {
        CHECK(ev[i].value("n").toInteger() == i + 1);
        CHECK(ev[i].contains("t"));
        CHECK(ev[i].contains("ms"));
    }
}

TEST_CASE("Registro de uso: sesión anterior sin cerrar, resumen y reporte ZIP")
{
    using adza::app::UsageLog;
    QTemporaryDir tmp;
    // Sesión «interrumpida» (sin fin_sesion), como tras un cierre inesperado
    {
        QFile f(QDir(tmp.path()).filePath("sesion_20260101_100000.jsonl"));
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write(R"({"t":"2026-01-01T10:00:00","ms":0,"n":1,"tipo":"inicio_sesion","version":"0.1"})" "\n");
        f.write(R"({"t":"2026-01-01T10:00:05","ms":5000,"n":2,"tipo":"pagina","de":"","a":"Preparar","previa_ms":0})" "\n");
        f.write(R"({"t":"2026-01-01T10:00:09","ms":9000,"n":3,"tipo":"clic","pag":"Preparar","texto":"Generar"})" "\n");
        f.write(R"({"t":"2026-01-01T10:00:10","ms":10000,"n":4,"tipo":"clic","pag":"Preparar","texto":"Generar"})" "\n");
        f.write(R"({"t":"2026-01-01T10:00:20","ms":20000,"n":5,"tipo":"pagina","pag":"Simular","de":"Preparar","a":"Simular","previa_ms":15000})" "\n");
        f.write(R"({"t":"2026-01-01T10:00:21","ms":21000,"n":6,"tipo":"error","pag":"Simular","titulo":"G-code","texto":"Fuera de límites"})" "\n");
    }
    auto &log = UsageLog::instance();
    REQUIRE(log.start(tmp.path()));
    log.stop();
    const QStringList files = QDir(tmp.path()).entryList({"sesion_*.jsonl"}, QDir::Files, QDir::Name);
    REQUIRE(files.size() == 2);
    const auto ev = usageLines(QDir(tmp.path()).filePath(files.last()));
    REQUIRE(ev.size() >= 2);
    CHECK(ev[1].value("tipo").toString() == "sesion_anterior_interrumpida");
    CHECK(ev[1].value("archivo").toString() == "sesion_20260101_100000.jsonl");

    const QJsonObject sum = UsageLog::summaryJson(tmp.path());
    CHECK(sum.value("sesiones").toInteger() == 2);
    CHECK(sum.value("sesiones_interrumpidas").toInteger() == 1);
    const QJsonArray actions = sum.value("acciones").toArray();
    REQUIRE(!actions.isEmpty());
    CHECK(actions[0].toObject().value("accion").toString() == "clic · Generar [Preparar]");
    CHECK(actions[0].toObject().value("veces").toInteger() == 2);
    const QJsonArray pages = sum.value("tiempo_por_pagina_ms").toArray();
    REQUIRE(!pages.isEmpty());
    CHECK(pages[0].toObject().value("pagina").toString() == "Preparar");
    CHECK(pages[0].toObject().value("ms").toInteger() == 15000);
    CHECK(sum.value("problemas").toArray().size() == 1);
    const QString md = UsageLog::summaryMarkdown(tmp.path());
    CHECK(md.contains("Acciones más usadas"));
    CHECK(md.contains("Fuera de límites"));

    const QString zipPath = QDir(tmp.path()).filePath("reporte.zip");
    QString err;
    REQUIRE(UsageLog::exportReport(tmp.path(), zipPath, &err));
    mz_zip_archive zip{};
    REQUIRE(mz_zip_reader_init_file(&zip, zipPath.toUtf8().constData(), 0));
    QStringList names;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
        char name[256];
        mz_zip_reader_get_filename(&zip, i, name, sizeof name);
        names << QString::fromUtf8(name);
    }
    mz_zip_reader_end(&zip);
    CHECK(names.contains("resumen.md"));
    CHECK(names.contains("resumen.json"));
    CHECK(names.contains("sesiones/sesion_20260101_100000.jsonl"));
    CHECK(names.size() == 4);
}

TEST_CASE("Importación: aviso de capas exportadas en espejo respecto al contorno")
{
    auto layer = [](const char *name, layers::LayerFunction f, QRectF b) {
        ImportedLayer l;
        l.name = QString::fromLatin1(name);
        l.detected.function = f;
        l.bounds = b;
        l.centerlineBounds = b;
        return l;
    };
    using F = layers::LayerFunction;
    QList<ImportedLayer> ls{layer("profile.gbr", F::BoardOutline, QRectF(0, 0, 80, 40)),
                            layer("copper_top.gbr", F::TopCopper, QRectF(1, 1, 75, 37)),
                            layer("copper_bottom.gbr", F::BottomCopper, QRectF(-77, 1, 76.8, 37)),   // reflejada
                            layer("drill.xln", F::Drill, QRectF(-67, 2, 63, 34))};                      // reflejada
    const auto msgs = mirroredLayerMessages(ls);
    REQUIRE(msgs.size() == 2);
    CHECK(msgs[0].file == "copper_bottom.gbr");
    CHECK(msgs[1].file == "drill.xln");
    CHECK(msgs[0].severity == Severity::Warning);
    CHECK(msgs[0].text.contains("espejo"));
    // Sin contorno, o con todo dentro, no avisa
    ls[2].bounds = QRectF(1, 1, 76, 37);
    ls[3].bounds = QRectF(4, 2, 63, 34);
    CHECK(mirroredLayerMessages(ls).isEmpty());
    ls.removeFirst();
    CHECK(mirroredLayerMessages(ls).isEmpty());
}
