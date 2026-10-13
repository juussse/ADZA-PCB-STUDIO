#ifndef CENTERFRAMETOOL_H
#define CENTERFRAMETOOL_H

#include <QWidget>

class QLabel;
class QPushButton;
class QDoubleSpinBox;

class CenterFrameTool : public QWidget
{
    Q_OBJECT

public:
    explicit CenterFrameTool(QWidget *parent = nullptr);
    enum LadoAMedir{
        Arriba,
        Abajo,
        Derecha,
        Izquierda
    };
private slots:

    void onBtnMedirClicked();
    void onBtnCentrarClicked();
    void onBtnReiniciarClicked();


private:



    QLabel *lblEstado;

    QLabel *lblSupX;
    QLabel *lblSupY;

    QLabel *lblInfX;
    QLabel *lblInfY;

    QLabel *lblIzqX;
    QLabel *lblIzqY;

    QLabel *lblDerX;
    QLabel *lblDerY;

    QLabel *lblCentroX;
    QLabel *lblCentroY;

    QDoubleSpinBox *spinAncho;
    QDoubleSpinBox *spinAlto;

    QPushButton *btnMedir;
    QPushButton *btnCentrar;
    QPushButton *btnReiniciar;

    LadoAMedir lado = Arriba;
};

#endif