// SPDX-License-Identifier: MIT
// Adza PCB Studio — punto de entrada.
//
// Uso:  Adza_pcb_studio [archivos o ZIP a importar...]
// Opciones de prueba (sin interfaz interactiva, para verificación automática):
//   --captura <archivo.png>   guarda una captura de la ventana tras importar y sale
//   --pestana <n>             pestaña a mostrar en la captura (0-5; 8 = herramientas; 9 = máquinas)
//   --vista <s>               superior | inferior | 3d (previsualización)
//   --demo-operaciones <tipos> crea y genera una secuencia antes de la captura,
//                             p. ej. "aislamiento,perforacion,contorno" (también vaciado, laser)
#include "ui/MainWindow.h"
#include "ui/PcbViewer.h"
#include "services/ProjectModel.h"
#include "ui/OperationsPage.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QPalette>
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
        auto grab = [&w, out, t, v] {
            if (t == 8) {
                w.grabToolDialog().save(out);
                w.model()->setModified(false); // modo captura: salir sin preguntar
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
            afterImport = [&w, kinds, grab] {
                using T = adza::cam::OperationType;
                auto *page = w.operationsPage();
                for (const QString &k : kinds) {
                    if (k == "aislamiento") page->addOperation(T::Isolation);
                    else if (k == "vaciado") page->addOperation(T::Clearing);
                    else if (k == "perforacion") page->addOperation(T::Drilling);
                    else if (k == "contorno") page->addOperation(T::Contour);
                    else if (k == "laser") page->addOperation(T::LaserExpose);
                }
                QObject::connect(page, &adza::app::OperationsPage::generationFinished, &w, [page, grab] {
                    page->selectOperation(0);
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
