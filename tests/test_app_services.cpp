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
    REQUIRE(store.save(p));
    machine::MachineProfile q;
    REQUIRE(store.load(p.name.c_str(), q));
    CHECK(q.toolChangeZ == doctest::Approx(35));
    CHECK(q.accelXY == doctest::Approx(321));
    CHECK(q.laserMaxS == doctest::Approx(255));
    CHECK(q.spindleSpinup == doctest::Approx(4.5));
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
    auto g = buildGcode(m, machine, "prueba", false);
    INFO(g.diagnostics.size());
    for (const auto &x : g.diagnostics)
        INFO(x.message);
    REQUIRE(g.ok());
    REQUIRE(g.files.size() == 1);
    // Perforación: 0.8 (dos agujeros) + fresado del de 3 mm con la fresa → pausa interna
    CHECK(g.pauses >= 3);
    auto p = gcode::parseProgram(g.files[0].text, {});
    CHECK(p.ok());
    CHECK(p.pauseCount == g.pauses);
    CHECK(g.files[0].text.find("Revisar las virutas") != std::string::npos);

    // Un archivo por tramo
    auto gs = buildGcode(m, machine, "prueba", true);
    REQUIRE(gs.ok());
    CHECK(static_cast<int>(gs.files.size()) == g.pauses + 1);
    const QStringList written = writeGcodeFiles(gs, tmp.path());
    CHECK(written.size() == static_cast<int>(gs.files.size()));
    CHECK(QFile::exists(tmp.path() + "/" + QString::fromStdString(gs.files[0].name)));

    // Una operación desactualizada impide exportar
    m.setBoard(m.board());
    CHECK_FALSE(buildGcode(m, machine, "prueba", false).ok());

    // Persistencia: pausas y ajustes de la secuencia
    m.setSplitAtPauses(true);
    const QString path = tmp.path() + "/pausas.adza";
    REQUIRE(saveProject(path, m, "x"));
    auto loaded = loadProject(path);
    REQUIRE(loaded.ok);
    CHECK(loaded.sequence.autoPauses);
    CHECK(loaded.sequence.splitAtPauses);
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
