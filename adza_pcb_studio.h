#ifndef ADZA_PCB_STUDIO_H
#define ADZA_PCB_STUDIO_H
#include "pcbviewer.h"
#include <QMainWindow>

#include <QFrame>
#include <QVBoxLayout>


#include "external/miniz/miniz.h"

QT_BEGIN_NAMESPACE
namespace Ui {
class Adza_pcb_studio;
}
QT_END_NAMESPACE

class Adza_pcb_studio : public QMainWindow
{
    Q_OBJECT

public:
    explicit Adza_pcb_studio(QWidget *parent = nullptr);
    ~Adza_pcb_studio() override;
    PCBViewer *viewer;

private slots:
    void on_actionAbrir_Gerber_triggered();

private:
    Ui::Adza_pcb_studio *ui;
    QStringList archivosAbiertos = {};
    mz_zip_archive zip = {};

    void setToolPanel(QWidget *widget);

    QFrame *toolPanel;
    QVBoxLayout *toolLayout;
    QWidget *currentToolWidget;
};
#endif // ADZA_PCB_STUDIO_H
