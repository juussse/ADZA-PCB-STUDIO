// SPDX-License-Identifier: MIT
#include "SafetyDialogs.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace adza::app {

namespace popup {
namespace {
bool g_auto = false;
bool g_criticalAuto = false;
}
void setCriticalAutoAnswer(bool proceed) { g_criticalAuto = proceed; }
int choice(QWidget *parent, const QString &title, const QString &text, const QStringList &options, int autoAnswer)
{
    lastMessages() << title + QStringLiteral(": ") + text;
    if (g_auto)
        return autoAnswer;
    QMessageBox box(QMessageBox::Warning, title, text, QMessageBox::NoButton, parent);
    QList<QAbstractButton *> buttons;
    for (int i = 0; i < options.size(); ++i)
        buttons << box.addButton(options[i], i + 1 == options.size() ? QMessageBox::RejectRole : QMessageBox::AcceptRole);
    if (!buttons.isEmpty())
        box.setDefaultButton(qobject_cast<QPushButton *>(buttons.first()));
    box.exec();
    return static_cast<int>(buttons.indexOf(box.clickedButton()));
}
bool critical(QWidget *parent, const QString &title, const QString &text, int autoAnswer)
{
    lastMessages() << QStringLiteral("CRÍTICO ") + title + QStringLiteral(": ") + text;
    if (g_auto)
        return autoAnswer < 0 ? g_criticalAuto : autoAnswer != 0;
    QMessageBox box(QMessageBox::Critical, title, text, QMessageBox::NoButton, parent);
    auto *go = box.addButton(QStringLiteral("Continuar de todos modos"), QMessageBox::AcceptRole);
    auto *stop = box.addButton(QStringLiteral("Cancelar"), QMessageBox::RejectRole);
    box.setDefaultButton(stop);
    box.setEscapeButton(stop);
    box.exec();
    return box.clickedButton() == go;
}
void setAutomaticAnswers(bool on) { g_auto = on; }
bool automaticAnswers() { return g_auto; }
QStringList &lastMessages()
{
    static QStringList l;
    return l;
}
void info(QWidget *parent, const QString &title, const QString &text)
{
    lastMessages() << title + QStringLiteral(": ") + text;
    if (!g_auto)
        QMessageBox::information(parent, title, text);
}
void warning(QWidget *parent, const QString &title, const QString &text)
{
    lastMessages() << title + QStringLiteral(": ") + text;
    if (!g_auto)
        QMessageBox::warning(parent, title, text);
}
bool question(QWidget *parent, const QString &title, const QString &text, bool defaultYes, int autoAnswer)
{
    lastMessages() << title + QStringLiteral(": ") + text;
    if (g_auto)
        return autoAnswer < 0 ? defaultYes : autoAnswer != 0;
    return QMessageBox::question(parent, title, text, QMessageBox::Yes | QMessageBox::No,
                                 defaultYes ? QMessageBox::Yes : QMessageBox::No)
           == QMessageBox::Yes;
}
} // namespace popup

bool confirmCalibrationNotices(QWidget *parent, const std::vector<calib::Notice> &notices, const QString &action)
{
    for (const auto &n : notices)
        if (n.level == calib::NoticeLevel::Critical
            && !popup::critical(parent, QString::fromStdString(n.title),
                                QString::fromStdString(n.text) + QStringLiteral("\n\n¿%1 de todos modos?").arg(action)))
            return false;
    QStringList w;
    for (const auto &n : notices)
        if (n.level == calib::NoticeLevel::Warning)
            w << QStringLiteral("• %1: %2").arg(QString::fromStdString(n.title), QString::fromStdString(n.text));
    if (w.isEmpty())
        return true;
    return popup::question(parent, QStringLiteral("Avisos de calibración"),
                           w.join(QStringLiteral("\n\n")) + QStringLiteral("\n\n¿%1?").arg(action), true);
}

bool fileUsesLaser(const cam::GcodeFile &f)
{
    // M4 (potencia dinámica) o un programa marcado como de láser (hay máquinas que lo encienden con M3)
    return f.tool.type == tools::ToolType::Laser || f.text.find("\nM4 ") != std::string::npos;
}

QStringList safetyChecklistItems(const cam::GcodeFile &file, bool laser)
{
    QStringList items = {
        QStringLiteral("La zona de trabajo está despejada (sin herramientas, cables ni objetos sueltos)."),
        QStringLiteral("La placa está bien sujeta y plana sobre la base de sacrificio."),
        QStringLiteral("Está montada la herramienta «%1».").arg(QString::fromStdString(file.firstTool)),
        QStringLiteral("El cero X Y está en la esquina inferior izquierda del material."),
        QStringLiteral("El cero Z está en la superficie del cobre%1.").arg(laser ? QStringLiteral(" (láser: en el foco)") : QString()),
        QStringLiteral("Llevo protección ocular y la aspiración está en marcha (polvo de fibra de vidrio)."),
        QStringLiteral("El paro de emergencia físico está a mi alcance."),
    };
    if (laser) {
        items << QStringLiteral("El modo láser está activo ($32=1) y uso gafas para la longitud de onda del láser.");
        items << QStringLiteral("No hay materiales inflamables cerca y no dejaré la máquina sin vigilancia.");
    }
    if (!file.beforeRunning.empty())
        items.prepend(QStringLiteral("Hecho: %1").arg(QString::fromStdString(file.beforeRunning)));
    return items;
}

SafetyChecklistDialog::SafetyChecklistDialog(const cam::GcodeFile &file, bool laser, bool rehearsal, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(rehearsal ? QStringLiteral("Antes de empezar (ensayo)") : QStringLiteral("Antes de enviar el G-code a la CNC"));
    setModal(true);
    auto *v = new QVBoxLayout(this);
    auto *head = new QLabel(QStringLiteral("<h3>Verifique la zona de trabajo</h3>"
                                           "<p><b>%1</b> — %2</p>%3")
                                .arg(QString::fromStdString(file.name).toHtmlEscaped(),
                                     QString::fromStdString(file.title).toHtmlEscaped(),
                                     rehearsal ? QStringLiteral("<p style='color:gray'>Es un ensayo en la simulación: no se "
                                                                "mueve la máquina, pero se repasan los mismos pasos.</p>")
                                               : QString()));
    head->setWordWrap(true);
    v->addWidget(head);
    const QStringList items = safetyChecklistItems(file, laser);
    for (const QString &t : items) {
        auto *c = new QCheckBox(t);
        c->setStyleSheet(QStringLiteral("QCheckBox { padding: 2px; }"));
        checks_.push_back(c);
        v->addWidget(c);
        connect(c, &QCheckBox::toggled, this, &SafetyChecklistDialog::update);
    }
    auto *note = new QLabel(QStringLiteral("<span style='color:#a33'>Una parada por software nunca sustituye al paro de "
                                           "emergencia físico.</span>"));
    note->setWordWrap(true);
    v->addWidget(note);
    auto *bb = new QDialogButtonBox;
    start_ = bb->addButton(rehearsal ? QStringLiteral("Empezar el ensayo") : QStringLiteral("Enviar"), QDialogButtonBox::AcceptRole);
    start_->setObjectName(QStringLiteral("iniciarTrabajo"));
    bb->addButton(QStringLiteral("Cancelar"), QDialogButtonBox::RejectRole);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(bb);
    update();
}

void SafetyChecklistDialog::checkAll()
{
    for (auto *c : checks_)
        c->setChecked(true);
}

bool SafetyChecklistDialog::allChecked() const
{
    for (auto *c : checks_)
        if (!c->isChecked())
            return false;
    return true;
}

void SafetyChecklistDialog::update()
{
    start_->setEnabled(allChecked());
}

} // namespace adza::app
