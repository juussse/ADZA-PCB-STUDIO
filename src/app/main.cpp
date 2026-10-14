// SPDX-License-Identifier: MIT
// Adza PCB Studio — punto de entrada.
//
// Uso:  Adza_pcb_studio [archivos o ZIP a importar...]
// Opciones de prueba (sin interfaz interactiva, para verificación automática):
//   --captura <archivo.png>   guarda una captura de la ventana tras importar y sale
//   --pestana <n>             pestaña a mostrar en la captura (0-4; 8 = herramientas; 9 = máquinas;
//                             10 = ventana de cambio de herramienta; 11 = lista de seguridad)
//   --vista <s>               superior | inferior | 3d (previsualización)
//   --demo-operaciones <tipos> crea y genera una secuencia antes de la captura,
//                             p. ej. "aislamiento,perforacion,contorno" (también vaciado, laser, pausa)
//   --exportar <carpeta>      con --demo-operaciones: guarda el G-code generado en la carpeta
//   --momento <0..1>          con --pestana 3: instante de la simulación para la captura
//   --archivo <n>             con --pestana 3: archivo del trabajo (0 = primero)
//   --seguir                  con --pestana 3: cámara siguiendo la herramienta
#include "ui/MainWindow.h"
#include "ui/PcbViewer.h"
#include "services/ProjectModel.h"
#include "ui/OperationsPage.h"
#include "ui/SimulationPage.h"
#include "ui/SafetyDialogs.h"
#include "ui/ToolChangeDialog.h"
#include "services/MachineLink.h"
#include "services/GcodeExport.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QComboBox>
#include <QPalette>
#include <QPushButton>
#include <QStyleFactory>
#include <QTimer>

#include <functional>

namespace {

void applyTheme(QApplication &app)
{
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette p;
    const QColor window(244, 245, 247), base(255, 255, 255), text(33, 37, 41);
    const QColor accent(0, 166, 81); // verde de acento
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, QColor(248, 249, 250));
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, QColor(250, 250, 251));
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::Highlight, accent);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::ToolTipBase, QColor(255, 255, 240));
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::Link, accent.darker(110));
    p.setColor(QPalette::Disabled, QPalette::Text, QColor(150, 150, 150));
    p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(150, 150, 150));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(150, 150, 150));
    app.setPalette(p);
    app.setStyleSheet(QStringLiteral(
        "QTabBar::tab { padding: 7px 18px; font-weight: 600; }"
        "QTabBar::tab:selected { color: #00a651; border-bottom: 2px solid #00a651; }"
        "QGroupBox { font-weight: 600; border: 1px solid #dde1e6; border-radius: 6px; margin-top: 12px; padding-top: 6px; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; }"
        "QPushButton { padding: 5px 12px; }"
        "QToolBar { spacing: 4px; padding: 2px; }"));
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("Adza"));
    QApplication::setApplicationName(QStringLiteral("Adza PCB Studio"));
    QApplication::setApplicationVersion(QStringLiteral(ADZA_VERSION));
    applyTheme(app);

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
    cli.addPositionalArgument(QStringLiteral("archivos"), QStringLiteral("Gerber, Excellon o ZIP a importar."));
    cli.process(app);

    adza::app::MainWindow w;
    w.show();
    const QStringList files = cli.positionalArguments();

    if (cli.isSet(shot)) {
        const QString out = cli.value(shot);
        const int t = cli.value(tab).toInt();
        w.resize(1400, 900);
        const QString v = cli.value(view);
        const double mom = cli.value(moment).toDouble();
        const int fileIdx = cli.value(fileOpt).toInt();
        const bool follow = cli.isSet(followOpt);
        auto grab = [&w, out, t, v, mom, fileIdx, follow] {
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
                if (v == QLatin1String("3d")) {
                    for (auto *b : sim->findChildren<QPushButton *>())
                        if (b->text() == QLatin1String("3D"))
                            b->click();
                }
                if (fileIdx > 0)
                    sim->showFile(fileIdx);
                if (follow)
                    if (auto *cb = sim->findChild<QComboBox *>(QStringLiteral("camaraSimulacion")))
                        cb->setCurrentIndex(1);
                sim->seek(sim->totalTime() * mom);
            }
            if (t == adza::app::MainWindow::TabPreview) {
                using V = adza::app::MainWindow::View;
                w.setView(v == QLatin1String("3d") ? V::ThreeD : v == QLatin1String("inferior") ? V::Bottom : V::Top);
                w.viewer()->fitToContent();
            }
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
    if (!files.isEmpty())
        QTimer::singleShot(0, &w, [&w, files] { w.importPaths(files); });
    return QApplication::exec();
}
