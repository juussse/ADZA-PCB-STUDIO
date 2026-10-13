// SPDX-License-Identifier: MIT
#include "GcodeExport.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

namespace adza::app {

cam::PostResult buildGcode(const ProjectModel &model, const machine::MachineProfile &machine, const QString &programName,
                           bool splitAtPauses)
{
    std::vector<cam::PostStep> steps;
    for (int i = 0; i < model.operationCount(); ++i) {
        const auto &op = model.operation(i);
        cam::PostStep st;
        st.spec = &op.spec;
        st.stepNumber = i + 1;
        if (!op.spec.isPause() && op.status == OpStatus::Ready && op.result)
            st.result = op.result.get();
        steps.push_back(st);
    }
    cam::PostOptions o;
    o.programName = programName.isEmpty() ? std::string("programa") : programName.toStdString();
    o.generatedAt = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")).toStdString();
    o.appVersion = QCoreApplication::applicationVersion().toStdString();
    o.splitAtPauses = splitAtPauses;
    cam::PostResult r = cam::postProcessGrbl(steps, model.board(), machine, o);
    if (model.operationCount() == 0)
        r.diagnostics.push_back({Severity::Error, 0, "La secuencia está vacía: añada operaciones en la pestaña Operaciones"});
    return r;
}

QString defaultProgramName(const ProjectModel &model)
{
    const QString f = model.filePath();
    return f.isEmpty() ? QStringLiteral("programa") : QFileInfo(f).completeBaseName();
}

QStringList writeGcodeFiles(const cam::PostResult &r, const QString &directory, QString *error)
{
    QStringList written;
    QDir dir(directory);
    for (const auto &f : r.files) {
        const QString path = dir.filePath(QString::fromStdString(f.name));
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) {
            if (error)
                *error = QStringLiteral("%1: %2").arg(path, out.errorString());
            return written;
        }
        out.write(QByteArray::fromStdString(f.text));
        if (!out.commit()) {
            if (error)
                *error = QStringLiteral("%1: %2").arg(path, out.errorString());
            return written;
        }
        written << path;
    }
    return written;
}

} // namespace adza::app
