#include "adza_pcb_studio.h"
#include "./ui_adza_pcb_studio.h"
#include <QBoxLayout>
#include <QToolBar>
#include <QFrame>
#include "pcbviewer.h"

#include <QFileDialog>
#include <QMessageBox>

#include "external/miniz/miniz.h"

#include <QDebug>

#include <QBuffer>


#include "gerberparser.h"
#include "gerber.h"

#include "centerframetool.h"
Adza_pcb_studio::Adza_pcb_studio(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::Adza_pcb_studio)
{
    ui->setupUi(this);

    QToolBar *toolBar = new QToolBar(this);
    toolBar->setMovable(false);
    addToolBar(toolBar);

    QAction *openAction = toolBar->addAction("Abrir");

    QAction *saveAction = toolBar->addAction("Guardar");

    QAction *zoomAction = toolBar->addAction("Zoom");

    QAction *centrarMarcoAction = toolBar->addAction("Centrar Marco");

    connect(centrarMarcoAction,
            &QAction::triggered,
            this,
            [=]()
            {
                setToolPanel(new CenterFrameTool(this));
            });

    QHBoxLayout *mainLayout = new QHBoxLayout(ui->centralwidget);
    toolPanel = new QFrame(this);

    mainLayout->addWidget(toolPanel);

    toolPanel->setFixedWidth(280);

    toolPanel->setStyleSheet(
        "background:#2F3542;"
        "border-right:1px solid #444;"
        );

    toolLayout = new QVBoxLayout(toolPanel);

    currentToolWidget = nullptr;


    viewer = new PCBViewer(this);

    viewer->setStyleSheet(
        "background:#1E1E1E;"
        );
    mainLayout->addWidget(viewer);

}

Adza_pcb_studio::~Adza_pcb_studio()
{
    delete ui;
}

void Adza_pcb_studio::setToolPanel(QWidget *widget)
{
    if(currentToolWidget)
    {
        toolLayout->removeWidget(currentToolWidget);
        currentToolWidget->deleteLater();
    }

    currentToolWidget = widget;
    toolLayout->addWidget(currentToolWidget);
}

void Adza_pcb_studio::on_actionAbrir_Gerber_triggered()
{
    QString nombreArchivo = QFileDialog::getOpenFileName(this,"abrir gerber en Zip", "", "zip (*.zip);");
    if(nombreArchivo.isEmpty())
        return;
    QFile gerberFile(nombreArchivo);
    if(!gerberFile.open(QIODevice::ReadOnly | QFile::Text)){
        QMessageBox::warning(this, "warning","Cannot open file: " + gerberFile.errorString());
        return;
    }

    if (!mz_zip_reader_init_file(&zip, nombreArchivo.toStdString().c_str(), 0))
    {
        qDebug() << "No se pudo abrir el ZIP";
        return;
    }

    int numArchivos = (int)mz_zip_reader_get_num_files(&zip);

    GerberParser parser;

    // Get and print information about each file in the archive.
    for (int i = 0; i <numArchivos; i++)
    {
        mz_zip_archive_file_stat file_stat;
        if (!mz_zip_reader_file_stat(&zip, i, &file_stat))
        {
            printf("mz_zip_reader_file_stat() failed!\n");
            mz_zip_reader_end(&zip);
        }

        QString nombre = QString::fromUtf8(file_stat.m_filename);
        if(nombre.endsWith(".gbr")){
            size_t tam = 0;

            void* datos = mz_zip_reader_extract_to_heap(&zip, i, &tam, 0);

            if (datos)
            {
                QByteArray contenido(static_cast<const char*>(datos), tam);

                QBuffer buffer(&contenido);
                buffer.open(QIODevice::ReadOnly);

                QTextStream stream(&buffer);

                Gerber gerber = parser.parse(&stream, nombreArchivo);


                if(gerber.layerName.toLower().contains("soldermask"))
                    gerber.colorGerber = QColor(220,210,210, 100);
                else if(gerber.layerName.toLower().contains("silkscreen"))
                    gerber.colorGerber = QColor(220,210,210, 100);
                else if(gerber.layerName.toLower().contains("bottom copper"))
                    gerber.colorGerber = QColor(67,139,232, 100);
                else if(gerber.layerName.toLower().contains("top copper"))
                    gerber.colorGerber = QColor(180,45,30, 100);
                else if(gerber.layerName.toLower().contains("soldermask"))
                    gerber.colorGerber = QColor(220,210,210, 100);

                gerber.visible = true;

                qDebug()<<gerber.layerName << nombre;


                viewer->gerberList.append(gerber);

                buffer.close();

                mz_free(datos);
            }
        }

    }

    qDebug() << "Archivos:" << numArchivos;


    //archivosAbiertos.append(nombreArchivo);

    //QTextStream in(&gerberFile);

    //GerberParser parser;

    //viewer->gerberList.append(parser.parse(&in, nombreArchivo));


    viewer->update();



    gerberFile.close();
    mz_zip_reader_end(&zip);

}

