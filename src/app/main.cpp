// SPDX-License-Identifier: MIT
// Adza PCB Studio — punto de entrada.
//
// Uso:  Adza_pcb_studio [archivos o ZIP a importar...]
// Opciones de prueba (sin interfaz interactiva, para verificación automática):
//   --captura <archivo.png>   guarda una captura de la ventana tras importar y sale
//   --pestana <n>             pestaña a mostrar en la captura (0 Preparar, 1 Operaciones, 2 Simular,
//                             3 Dispositivo; 8 = herramientas; 9 = máquinas; 10 = ventana de cambio
//                             de herramienta; 11 = lista de seguridad; 12 = diálogo «Enviar a la CNC»;
//                             20 = página de inicio; 21 = atajos de teclado; 22 = buscar actualizaciones)
//   --tema <claro|oscuro>     tema de la captura
//   --modo <simple|experto>   nivel de detalle de la interfaz
//   --vista <s>               superior | inferior | 3d (previsualización)
//   --demo-operaciones <tipos> crea y genera una secuencia antes de la captura,
//                             p. ej. "aislamiento,perforacion,contorno" (también vaciado, laser, pausa)
//   --exportar <carpeta>      con --demo-operaciones: guarda el G-code generado en la carpeta
//   --momento <0..1>          con --pestana 2: instan|te de la simulación para la captura
//   --archivo <n>             con --pestana 2: archivo del trabajo (0 = primero)
//   --seguir                  con --pestana 2: cámara siguiendo la herramienta
//   --trabajo <pcb|estandar>  modo de trabajo (PCB o Sender estándar)
//   --velo <0..1>             con --trabajo estandar: momento de la aparición del degradado
//   --material <AxLxH[:tipo]> con --trabajo estandar: material base en mm (tipo: wood, metal, plastic, other)
//   --colocar <dx,dy,giro>    con --trabajo estandar: colocación del programa (mm, mm, grados)
//   --subpestana <nombre>     pestaña interna que se muestra (p. ej. "Calibración" en Dispositivo)
//   --seccion <clave>         abre con doble clic esa entrada del menú izquierdo (p. ej. programa_1)
//   --todas-las-capas         muestra todas las capas (máscara, serigrafía, pasta…) en la captura
#include "ui/MainWindow.h"
#include "ui/UpdateDialog.h"
#include "ui/kit/NavigatorPanel.h"
#include "ui/kit/ShortcutsDialog.h"
#include "ui/Theme.h"
#include "ui/PcbViewer.h"
#include "services/ProjectModel.h"
#include "ui/OperationsPage.h"
#include "ui/SimulationPage.h"
#include "ui/SimulationView.h"
#include "ui/SafetyDialogs.h"
#include "ui/ToolChangeDialog.h"
#include "ui/Controls.h"
#include "services/MachineLink.h"
#include "services/GcodeExport.h"
#include "services/UsageLog.h"
#include "ui/UsageMonitor.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QComboBox>
#include <QFont>
#include <QGuiApplication>
#include <QPalette>
#include <QPushButton>
#include <QTabWidget>
#include <QStyleFactory>
#include <QTimer>

#include <functional>
#include <memory>


int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("Adza"));
    QApplication::setApplicationName(QStringLiteral("Adza PCB Studio"));
    QApplication::setApplicationVersion(QStringLiteral(ADZA_VERSION));
    adza::app::theme::setAccent(adza::app::theme::savedAccent());
    adza::app::theme::apply(app, adza::app::theme::saved());

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Preparación y fabricación de PCB por fresado CNC"));
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption shot(QStringLiteral("captura"), QStringLiteral("Guardar captura y salir."), QStringLiteral("png"));
    QCommandLineOption tab(QStringLiteral("pestana"), QStringLiteral("Pestaña para la captura."), QStringLiteral("n"), QStringLiteral("1"));
    QCommandLineOption view(QStringLiteral("vista"), QStringLiteral("Vista de la previsualización."), QStringLiteral("vista"), QStringLiteral("superior"));
    cli.addOption(shot);
    cli.addOption(tab);
    cli.addOption(view);
    QCommandLineOption demo(QStringLiteral("demo-operaciones"), QStringLiteral("Secuencia de demostración."), QStringLiteral("tipos"));
    cli.addOption(demo);
    QCommandLineOption exportDir(QStringLiteral("exportar"), QStringLiteral("Carpeta para el G-code de la demostración."), QStringLiteral("carpeta"));
    QCommandLineOption moment(QStringLiteral("momento"), QStringLiteral("Instante de la simulación (0-1)."), QStringLiteral("f"), QStringLiteral("0.5"));
    cli.addOption(exportDir);
    QCommandLineOption fileOpt(QStringLiteral("archivo"), QStringLiteral("Archivo del trabajo en la simulación (0 = primero)."), QStringLiteral("n"), QStringLiteral("0"));
    QCommandLineOption followOpt(QStringLiteral("seguir"), QStringLiteral("Cámara siguiendo la herramienta."));
    cli.addOption(fileOpt);
    cli.addOption(followOpt);
    cli.addOption(moment);
    QCommandLineOption themeOpt(QStringLiteral("tema"), QStringLiteral("Tema: claro u oscuro."), QStringLiteral("tema"));
    QCommandLineOption modeOpt(QStringLiteral("modo"), QStringLiteral("Interfaz: simple o experto."), QStringLiteral("modo"));
    cli.addOption(themeOpt);
    cli.addOption(modeOpt);
    QCommandLineOption workOpt(QStringLiteral("trabajo"), QStringLiteral("Modo de trabajo: pcb o estandar."), QStringLiteral("modo"));
    QCommandLineOption veilOpt(QStringLiteral("velo"), QStringLiteral("Aparición del degradado (0-1)."), QStringLiteral("f"));
    cli.addOption(workOpt);
    cli.addOption(veilOpt);
    QCommandLineOption materialOpt(QStringLiteral("material"), QStringLiteral("Material base AxLxH[:tipo]."), QStringLiteral("medidas"));
    cli.addOption(materialOpt);
    QCommandLineOption placeOpt(QStringLiteral("colocar"), QStringLiteral("Colocación dx,dy,giro."), QStringLiteral("valores"));
    cli.addOption(placeOpt);
    QCommandLineOption subTabOpt(QStringLiteral("subpestana"), QStringLiteral("Pestaña interna para la captura."), QStringLiteral("nombre"));
    cli.addOption(subTabOpt);
    QCommandLineOption sectionOpt(QStringLiteral("seccion"), QStringLiteral("Entrada del menú izquierdo que se abre."), QStringLiteral("clave"));
    cli.addOption(sectionOpt);
    QCommandLineOption allLayersOpt(QStringLiteral("todas-las-capas"), QStringLiteral("Mostrar todas las capas en la captura."));
    cli.addOption(allLayersOpt);
    cli.addPositionalArgument(QStringLiteral("archivos"), QStringLiteral("Gerber, Excellon o ZIP a importar."));
    cli.process(app);

    if (cli.isSet(themeOpt))
        adza::app::theme::apply(app, cli.value(themeOpt) == QLatin1String("oscuro") ? adza::app::theme::Mode::Dark
                                                                                    : adza::app::theme::Mode::Light);
    // Capturas sin ventana (plataforma «offscreen»): la misma fuente que en Windows (Segoe UI 9),
    // para que se vean como la aplicación real y no con la primera fuente que encuentre
    if (cli.isSet(shot) && QGuiApplication::platformName() == QLatin1String("offscreen"))
        QApplication::setFont(QFont(QStringLiteral("Segoe UI"), 9));
    // Registro de uso (monitoreo del flujo de trabajo): solo en uso interactivo, no en las
    // capturas automáticas. Se desactiva en Ayuda → Registro de uso o con ADZA_SIN_REGISTRO=1.
    std::unique_ptr<adza::app::UsageMonitor> usageMonitor;
    if (!cli.isSet(shot) && adza::app::UsageLog::savedEnabled() && qEnvironmentVariableIntValue("ADZA_SIN_REGISTRO") == 0) {
        auto &usage = adza::app::UsageLog::instance();
        if (usage.start()) {
            usage.installMessageHandler();
            usageMonitor = std::make_unique<adza::app::UsageMonitor>();
            QObject::connect(&app, &QCoreApplication::aboutToQuit, [] { adza::app::UsageLog::instance().stop(); });
        }
    }
    adza::app::MainWindow w;
    if (cli.isSet(modeOpt))
        w.setExpertMode(cli.value(modeOpt) != QLatin1String("simple"));
    w.show();
    if (cli.isSet(workOpt)) {
        w.setWorkMode(cli.value(workOpt) == QLatin1String("estandar") ? adza::board::WorkMode::Standard
                                                                     : adza::board::WorkMode::Pcb,
                      false);
        if (cli.isSet(veilOpt))
            w.modeVeil()->setProgress(cli.value(veilOpt).toDouble());
        if (cli.isSet(materialOpt)) {
            const QStringList kv = cli.value(materialOpt).split(':');
            const QStringList dims = kv.value(0).split('x');
            adza::board::WorkMaterial mat = w.model()->material();
            if (dims.size() == 3) {
                mat.width = dims[0].toDouble();
                mat.height = dims[1].toDouble();
                mat.thickness = dims[2].toDouble();
            }
            if (kv.size() > 1)
                mat.type = adza::board::materialTypeFromKey(kv[1].toUtf8().constData());
            w.model()->setMaterial(mat);
        }
        if (cli.isSet(placeOpt)) {
            const QStringList v = cli.value(placeOpt).split(',');
            adza::gcode::JobTransform t;
            t.dx = v.value(0).toDouble();
            t.dy = v.value(1).toDouble();
            t.rotationDeg = v.value(2).toDouble();
            w.model()->setJobTransform(t);
        }
    }
    const QStringList files = cli.positionalArguments();

    if (cli.isSet(shot)) {
        adza::app::PcbViewer::setAnimationsEnabled(false);   // la captura, sin transiciones
        const QString out = cli.value(shot);
        const int t = cli.value(tab).toInt();
        w.resize(1400, 900);
        const QString v = cli.value(view);
        const double mom = cli.value(moment).toDouble();
        const int fileIdx = cli.value(fileOpt).toInt();
        const bool follow = cli.isSet(followOpt);
        const QString subTab = cli.value(subTabOpt);
        const bool allLayers = cli.isSet(allLayersOpt);
        const QString section = cli.value(sectionOpt);
        auto grab = [&w, out, t, v, mom, fileIdx, follow, subTab, allLayers, section] {
            if (t == 22) {   // buscar actualizaciones
                adza::app::UpdateDialog d(&w);
                d.show();
                QApplication::processEvents();
                QTimer::singleShot(300, &d, [&d, out] { d.grab().save(out); d.reject(); });
                d.exec();
                QApplication::quit();
                return;
            }
            if (t == 21) {   // atajos de teclado
                adza::app::ShortcutsDialog d(w.commands(), &w);
                d.show();
                QApplication::processEvents();
                d.grab().save(out);
                w.model()->setModified(false);
                QApplication::quit();
                return;
            }
            if (t == 20) {   // página de inicio
                w.showHome();
                QApplication::processEvents();
                w.grab().save(out);
                w.model()->setModified(false);
                QApplication::quit();
                return;
            }
            if (t == 8) {
                w.grabToolDialog().save(out);
                w.model()->setModified(false); // modo captura: salir sin preguntar
                QApplication::quit();
                return;
            }
            if (t == 10 || t == 11) {
                const auto r = adza::app::buildGcode(*w.model(), adza::machine::genmitsu3020ProMaxV2(), QStringLiteral("demo"));
                if (r.files.size() > 1) {
                    QWidget *dlg = nullptr;
                    if (t == 10) {
                        auto *sim = w.simulationPage()->simulatedMachine();
                        sim->simulateToolChange(1.37);
                        dlg = new adza::app::ToolChangeDialog(r.files[1], adza::machine::genmitsu3020ProMaxV2(), sim, &w);
                    } else {
                        dlg = new adza::app::SafetyChecklistDialog(r.files[1], false, false, &w);
                    }
                    dlg->show();
                    QApplication::processEvents();
                    dlg->grab().save(out);
                }
                w.model()->setModified(false);
                QApplication::quit();
                return;
            }
            if (t == 9) {
                w.grabMachineDialog().save(out);
                w.model()->setModified(false); // modo captura: salir sin preguntar
                QApplication::quit();
                return;
            }
            w.showTab(static_cast<adza::app::MainWindow::Tab>(t));
            if (t == adza::app::MainWindow::TabSimulation && w.simulationPage()->program()) {
                auto *sim = w.simulationPage();
                if (v == QLatin1String("3d"))
                    if (auto *view = sim->findChild<adza::app::SimulationView *>())
                        view->setMode(adza::app::SimulationView::Mode::ThreeD);
                if (fileIdx > 0)
                    sim->showFile(fileIdx);
                if (follow)
                    if (auto *cb = sim->findChild<QComboBox *>(QStringLiteral("camaraSimulacion")))
                        cb->setCurrentIndex(1);
                sim->seek(sim->totalTime() * mom);
            }
            if (allLayers)
                for (int i = 0; i < w.model()->count(); ++i)
                    w.model()->setVisible(i, true);
            if (t == adza::app::MainWindow::TabPreview) {
                using V = adza::app::MainWindow::View;
                w.setView(v == QLatin1String("3d") ? V::ThreeD : v == QLatin1String("inferior") ? V::Bottom : V::Top);
                w.viewer()->fitToContent();
            }
            if (!subTab.isEmpty())
                for (auto *tw : w.findChildren<QTabWidget *>())
                    for (int i = 0; i < tw->count(); ++i)
                        if (tw->tabText(i) == subTab)
                            tw->setCurrentIndex(i);
            if (!section.isEmpty())
                if (auto *nav = w.navigator(w.currentTab()))
                    if (auto *item = nav->item(section))
                        emit nav->tree()->itemDoubleClicked(item, 0);
            QTimer::singleShot(300, &w, [&w, out] {
                w.grab().save(out);
                w.model()->setModified(false); // modo captura: salir sin preguntar
                QApplication::quit();
            });
        };
        std::function<void()> afterImport = grab;
        if (cli.isSet(demo)) {
            const QStringList kinds = cli.value(demo).split(',', Qt::SkipEmptyParts);
            const QString expDir = cli.value(exportDir);
            afterImport = [&w, kinds, grab, expDir, t] {
                using T = adza::cam::OperationType;
                auto *page = w.operationsPage();
                for (const QString &k : kinds) {
                    if (k == "aislamiento") page->addOperation(T::Isolation);
                    else if (k == "vaciado") page->addOperation(T::Clearing);
                    else if (k == "perforacion") page->addOperation(T::Drilling);
                    else if (k == "contorno") page->addOperation(T::Contour);
                    else if (k == "laser") page->addOperation(T::LaserExpose);
                    else if (k == "pausa") page->addPause();
                }
                QObject::connect(page, &adza::app::OperationsPage::generationFinished, &w, [&w, page, grab, expDir, t] {
                    page->selectOperation(0);
                    page->viewer()->fitToContent();
                    if (!expDir.isEmpty()) {
                        const auto r = adza::app::buildGcode(*w.model(), adza::machine::genmitsu3020ProMaxV2(),
                                                             QStringLiteral("demo"));
                        for (const auto &d : r.diagnostics)
                            qInfo("%s", d.message.c_str());
                        adza::app::writeGcodeFiles(r, expDir, QStringLiteral("demo"));
                        adza::app::writeGcodeZip(r, expDir + QStringLiteral("/demo.zip"), QStringLiteral("demo"));
                    }
                    if (t == adza::app::MainWindow::TabSimulation) {
                        // Sin diálogos en modo captura: los errores van a la salida estándar
                        const auto r = adza::app::buildGcode(*w.model(), adza::machine::genmitsu3020ProMaxV2(),
                                                             QStringLiteral("demo"));
                        for (const auto &d : r.diagnostics)
                            qInfo("G-code: %s", d.message.c_str());
                        w.simulationPage()->loadFiles(r.files);
                    }
                    grab();
                }, Qt::SingleShotConnection);
                page->generateAll();
            };
        }
        if (files.isEmpty())
            QTimer::singleShot(200, &w, afterImport);
        else
            QObject::connect(&w, &adza::app::MainWindow::importFinished, &w, afterImport);
    }
    if (files.isEmpty() && !cli.isSet(shot))
        w.showHome();   // sin archivos: proyectos recientes y creación rápida
    if (!files.isEmpty())
        QTimer::singleShot(0, &w, [&w, files] {
            // Doble clic en un proyecto (.adza, o .adza.zip si se renombró al copiarlo) lo abre;
            // cualquier otro archivo (Gerber, taladros, ZIP de fabricación) se importa
            QStringList other;
            for (const QString &f : files) {
                const QString l = f.toLower();
                if (l.endsWith(QLatin1String(".adza")) || l.endsWith(QLatin1String(".adza.zip")))
                    w.openProject(f);
                else
                    other << f;
            }
            if (!other.isEmpty())
                w.importPaths(other);
        });
    return QApplication::exec();
}
