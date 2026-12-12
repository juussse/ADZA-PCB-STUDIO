// SPDX-License-Identifier: MIT
#include "UpdateDialog.h"
#include "Icons.h"
#include "SafetyDialogs.h"
#include "Theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

namespace adza::app {

UpdateDialog::UpdateDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Actualizar Adza PCB Studio"));
    setObjectName(QStringLiteral("dialogoActualizar"));
    resize(560, 460);
    client_ = new update::Client(this);
    auto *v = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    current_ = new QLabel(installedVersion());
    current_->setObjectName(QStringLiteral("versionInstalada"));
    form->addRow(QStringLiteral("Versión instalada:"), current_);
    repo_ = new QLineEdit(update::repository());
    repo_->setObjectName(QStringLiteral("repositorioActualizaciones"));
    repo_->setPlaceholderText(update::defaultRepository());
    repo_->setToolTip(QStringLiteral("Repositorio de GitHub (propietario/nombre) donde se publican las versiones.\n"
                                     "Cada versión es una «Release» con la etiqueta vX.Y.Z y el ZIP portable adjunto."));
    form->addRow(QStringLiteral("Repositorio:"), repo_);
    v->addLayout(form);
    status_ = new QLabel;
    status_->setObjectName(QStringLiteral("estadoActualizacion"));
    status_->setWordWrap(true);
    v->addWidget(status_);
    notes_ = new QTextBrowser;
    notes_->setObjectName(QStringLiteral("notasActualizacion"));
    notes_->setOpenExternalLinks(true);
    notes_->setPlaceholderText(QStringLiteral("Novedades de la versión nueva"));
    v->addWidget(notes_, 1);
    bar_ = new QProgressBar;
    bar_->setObjectName(QStringLiteral("progresoActualizacion"));
    bar_->hide();
    v->addWidget(bar_);
    atStart_ = new QCheckBox(QStringLiteral("Buscar actualizaciones al abrir el programa"));
    atStart_->setObjectName(QStringLiteral("buscarAlIniciar"));
    atStart_->setChecked(QSettings().value(QStringLiteral("actualizaciones/alIniciar"), true).toBool());
    connect(atStart_, &QCheckBox::toggled, this,
            [](bool on) { QSettings().setValue(QStringLiteral("actualizaciones/alIniciar"), on); });
    v->addWidget(atStart_);
    auto *row = new QHBoxLayout;
    checkBtn_ = new QPushButton(icons::icon(QStringLiteral("refresh")), QStringLiteral("Buscar actualizaciones"));
    checkBtn_->setObjectName(QStringLiteral("buscarActualizacion"));
    installBtn_ = new QPushButton(icons::icon(QStringLiteral("load"), Qt::white), QStringLiteral("Descargar e instalar"));
    installBtn_->setObjectName(QStringLiteral("instalarActualizacion"));
    theme::setRole(installBtn_, theme::Role::Primary);
    installBtn_->setEnabled(false);
    auto *closeBtn = new QPushButton(QStringLiteral("Cerrar"));
    row->addWidget(checkBtn_);
    row->addStretch();
    row->addWidget(installBtn_);
    row->addWidget(closeBtn);
    v->addLayout(row);

    connect(checkBtn_, &QPushButton::clicked, this, &UpdateDialog::check);
    connect(installBtn_, &QPushButton::clicked, this, &UpdateDialog::install);
    connect(closeBtn, &QPushButton::clicked, this, [this] {
        client_->cancel();
        reject();
    });
    connect(repo_, &QLineEdit::editingFinished, this, [this] { update::setRepository(repo_->text()); });
    connect(client_, &update::Client::checked, this, &UpdateDialog::showRelease);
    connect(client_, &update::Client::failed, this, [this](const QString &m) { setBusy(false, m); });
    connect(client_, &update::Client::progress, this, [this](qint64 got, qint64 total) {
        bar_->setRange(0, total > 0 ? 1000 : 0);
        if (total > 0)
            bar_->setValue(static_cast<int>(1000 * got / total));
    });
    connect(client_, &update::Client::downloaded, this, &UpdateDialog::downloaded);
    if (!update::Client::available())
        setBusy(false, QStringLiteral("Esta compilación no incluye Qt Network: no puede buscar actualizaciones."));
}

QString UpdateDialog::installedVersion() const
{
    return QApplication::applicationVersion();
}

void UpdateDialog::setBusy(bool busy, const QString &status)
{
    status_->setText(status);
    checkBtn_->setEnabled(!busy && update::Client::available());
    installBtn_->setEnabled(!busy && release_ && update::compareVersions(release_->version, installedVersion()) > 0);
    bar_->setVisible(busy && bar_->maximum() != bar_->minimum() ? true : busy);
}

void UpdateDialog::check()
{
    update::setRepository(repo_->text());
    release_.reset();
    notes_->clear();
    bar_->setRange(0, 0);
    setBusy(true, QStringLiteral("Buscando la última versión en %1…").arg(update::repository()));
    client_->checkLatest(update::repository());
}

void UpdateDialog::showRelease(const update::Release &r)
{
    release_ = r;
    const bool newer = update::compareVersions(r.version, installedVersion()) > 0;
    notes_->setMarkdown(QStringLiteral("### %1\n\n%2").arg(r.name.isEmpty() ? QStringLiteral("Versión ") + r.version : r.name,
                                                           r.notes.isEmpty() ? QStringLiteral("(sin notas)") : r.notes));
    setBusy(false, newer ? QStringLiteral("Hay una versión nueva: <b>%1</b> (paquete %2, %3 MB).")
                               .arg(r.version, r.assetName)
                               .arg(r.assetSize / 1048576.0, 0, 'f', 1)
                         : QStringLiteral("Ya tiene la última versión (%1).").arg(installedVersion()));
}

void UpdateDialog::install()
{
    if (!release_)
        return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/AdzaActualizacion");
    QDir().mkpath(dir);
    bar_->setRange(0, 1000);
    bar_->setValue(0);
    setBusy(true, QStringLiteral("Descargando %1…").arg(release_->assetName));
    bar_->show();
    client_->download(*release_, dir + QLatin1Char('/') + release_->assetName);
}

void UpdateDialog::downloaded(const QString &zip)
{
    setBusy(true, QStringLiteral("Preparando la instalación…"));
    const QString exe = QFileInfo(QApplication::applicationFilePath()).fileName();
    const QString staging = QFileInfo(zip).absolutePath() + QStringLiteral("/nueva_version");
    QString err;
    const QString ready = update::extractPackage(zip, staging, exe, err);
    QFile::remove(zip);
    if (ready.isEmpty()) {
        setBusy(false, QStringLiteral("No se pudo preparar la actualización: %1").arg(err));
        return;
    }
#ifdef Q_OS_WIN
    const QString script = QFileInfo(zip).absolutePath() + QStringLiteral("/instalar_actualizacion.cmd");
    QFile f(script);
    if (!f.open(QIODevice::WriteOnly)) {
        setBusy(false, QStringLiteral("No se pudo escribir el instalador en %1").arg(script));
        return;
    }
    f.write(update::installScript(ready, QApplication::applicationDirPath(), QApplication::applicationPid(), exe).toUtf8());
    f.close();
    setBusy(false, QStringLiteral("Lista para instalar la versión %1.").arg(release_->version));
    if (popup::question(this, QStringLiteral("Instalar actualización"),
                        QStringLiteral("Adza PCB Studio se cerrará (se le pedirá guardar lo pendiente), se copiará la "
                                       "versión %1 y se volverá a abrir. ¿Continuar?")
                            .arg(release_->version),
                        true)) {
        accept();
        emit installReady(script);
    }
#else
    // Fuera de Windows: los archivos quedan preparados para copiarlos a mano
    setBusy(false, QStringLiteral("Versión %1 preparada en %2: copie su contenido sobre la carpeta del programa.")
                       .arg(release_->version, QDir::toNativeSeparators(ready)));
    QDesktopServices::openUrl(QUrl::fromLocalFile(ready));
#endif
}

} // namespace adza::app
