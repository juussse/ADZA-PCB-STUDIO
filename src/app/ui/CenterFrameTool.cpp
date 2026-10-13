#include "CenterFrameTool.h"

#include <QDebug>

#include <QVBoxLayout>
#include <QFormLayout>
#include <QGroupBox>

#include <QLabel>
#include <QPushButton>
#include <QDoubleSpinBox>

CenterFrameTool::CenterFrameTool(QWidget *parent)
    : QWidget(parent)
{
    QVBoxLayout *mainLayout = new QVBoxLayout(this);

    //-------------------------------------
    // Estado
    //-------------------------------------

    QGroupBox *estadoBox = new QGroupBox("Estado");

    QVBoxLayout *estadoLayout = new QVBoxLayout(estadoBox);

    lblEstado = new QLabel("Esperando medir cara superior...");

    estadoLayout->addWidget(lblEstado);

    mainLayout->addWidget(estadoBox);

    //-------------------------------------
    // Función auxiliar
    //-------------------------------------

    auto crearGrupo = [&](const QString &titulo,
                          QLabel *&x,
                          QLabel *&y)
    {
        QGroupBox *box = new QGroupBox(titulo);

        QFormLayout *layout = new QFormLayout(box);

        x = new QLabel("---");
        y = new QLabel("---");

        layout->addRow("X:", x);
        layout->addRow("Y:", y);

        mainLayout->addWidget(box);
    };

    crearGrupo("Cara superior", lblSupX, lblSupY);
    crearGrupo("Cara inferior", lblInfX, lblInfY);
    crearGrupo("Cara izquierda", lblIzqX, lblIzqY);
    crearGrupo("Cara derecha", lblDerX, lblDerY);
    crearGrupo("Centro", lblCentroX, lblCentroY);

    //-------------------------------------
    // Parámetros
    //-------------------------------------

    QGroupBox *paramBox = new QGroupBox("Tamaño estimado del rectangulo");

    QFormLayout *paramLayout = new QFormLayout(paramBox);

    spinAncho = new QDoubleSpinBox;
    spinAlto = new QDoubleSpinBox;

    spinAncho->setSuffix(" mm");
    spinAlto->setSuffix(" mm");

    spinAncho->setRange(0,1000);
    spinAlto->setRange(0,1000);

    spinAncho->setDecimals(3);
    spinAlto->setDecimals(3);

    paramLayout->addRow("Ancho:", spinAncho);
    paramLayout->addRow("Alto:", spinAlto);

    mainLayout->addWidget(paramBox);

    //-------------------------------------
    // Botones
    //-------------------------------------

    btnMedir = new QPushButton("Medir");
    btnCentrar = new QPushButton("Centrar herramienta");
    btnReiniciar = new QPushButton("Reiniciar");



    QString estiloBoton = R"(
    QPushButton
    {
        background-color:#3A4252;
        color:white;
        border:1px solid #5A6475;
        border-radius:6px;
        padding:8px;
    }

    QPushButton:hover
    {
        background-color:#4B5568;
        border:1px solid #8AB4F8;
    }

    QPushButton:pressed
    {
        background-color:#2D3442;
        padding-left:9px;
        padding-top:9px;
    }
    )";

    btnMedir->setStyleSheet(estiloBoton);
    btnCentrar->setStyleSheet(estiloBoton);
    btnReiniciar->setStyleSheet(estiloBoton);

    btnMedir->setCursor(Qt::PointingHandCursor);
    btnCentrar->setCursor(Qt::PointingHandCursor);
    btnReiniciar->setCursor(Qt::PointingHandCursor);

    btnMedir->setMinimumHeight(35);
    btnCentrar->setMinimumHeight(35);
    btnReiniciar->setMinimumHeight(35);

    mainLayout->addWidget(btnMedir);
    mainLayout->addWidget(btnCentrar);
    mainLayout->addWidget(btnReiniciar);

    connect(btnMedir, &QPushButton::clicked,
            this, &CenterFrameTool::onBtnMedirClicked);
    connect(btnCentrar, &QPushButton::clicked,
            this, &CenterFrameTool::onBtnCentrarClicked);
    connect(btnReiniciar, &QPushButton::clicked,
            this, &CenterFrameTool::onBtnReiniciarClicked);



    mainLayout->addStretch();
}

void CenterFrameTool::onBtnMedirClicked()
{
    qDebug() << "Medir";
}

void CenterFrameTool::onBtnCentrarClicked()
{
    qDebug() << "Centrar";
}

void CenterFrameTool::onBtnReiniciarClicked()
{
    qDebug() << "Reiniciar";
}