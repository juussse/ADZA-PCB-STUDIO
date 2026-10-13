#include "gerber.h"
#include <QDebug>

Gerber::Gerber() {

}

void Gerber::printData(){
    qDebug() << (units==0?"milimetros":"pulgadas");
    qDebug() << (coordinateMode==0?"Absoluto":"Incremental");
    qDebug() << (polarity==0?"Dark":"Clear");
    qDebug() << layerName;

    qDebug() << "ubicacion" << direccion;
}