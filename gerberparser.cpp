#include "gerberparser.h"
#include "gerber.h"
#include <QTextStream>
#include <QHash>

#include <QDebug>

#include <cmath>

GerberParser::GerberParser() {
    commands["%MO"] = &GerberParser::parseUnits;
    commands["%FS"] = &GerberParser::parseFormat;
    commands["%LP"] = &GerberParser::parsePolarity;
    commands["%IN"] = &GerberParser::parseImageName;
    commands["%ADD"] = &GerberParser::parseAdd;
}

Gerber GerberParser::parse(QTextStream *stream, QString direccion)
{
    Gerber gerber;

    gerber.direccion = direccion;

    while(!stream->atEnd())
    {
        QString line = stream->readLine().trimmed();

        if(line.isEmpty())
            continue;

        parseLine(line, gerber);
    }

    return gerber;
}

void GerberParser::parseLine(const QString &line, Gerber &gerber)
{
    char comm = line.at(0).toLatin1();



    switch(comm){
    case '%':
        for (auto it = commands.begin(); it != commands.end(); ++it)
        {
            if (line.startsWith(it.key()))
            {
                (this->*it.value())(line, gerber);
                break;
            }
        }
        break;

    case 'X':
        if(regionActive)
            parseXRegion(line.mid(1).chopped(1), gerber);
        else
            parseX(line.mid(1).chopped(1), gerber);
        break;

    case 'D':
        parseAperture(line.mid(1).chopped(1), gerber);
        break;

    case 'G':

        parseG(line.mid(1).chopped(1), gerber);
        break;
    case 'M':
        parseM(line.mid(1).chopped(1), gerber);
        break;
    }

    //QString comm = line.left(3);
    //if(commands.contains(comm)) (this->*commands[comm])(line, gerber);
}
double productoPunto(Coordinate a, Coordinate b){
    return a.x*b.x+a.y*b.y;
}
double magnitud(Coordinate a){
    return sqrt(pow(a.x,2)+pow(a.y,2));
}
void GerberParser::parseM(QString n_line, Gerber &gerber){
    Coordinate A;//vector unitario a partir del que sacaré las puntos de los segmentos de recta que unen el trazo en las circunferencias
    double angulo, angulo2;
    double anguloP;
    Coordinate primerPunto, segundoPunto; //punto sobre el cual se va a empezar a generar el trazo tal que el punto en el angulo 0

    for(DrawCommand &c: gerber.Dcomandos){
        Coordinate vPaPc = {c.c.x-gerber.coordenadaActual.x,c.c.y-gerber.coordenadaActual.y}; // vector que va desde el punto actual al punto que indica el comando
        switch(c.operacion){
        case 1:
            //estos angulos son los de las rectas perpendiculares al segmento de recta que forman los dos puntos del trazo
            angulo =  atan((vPaPc.y)/(vPaPc.x)) + pi/2.0;
            angulo2 =  angulo + pi;
            A.x =cos(angulo);
            A.y =sin(angulo);

            anguloP = acos(productoPunto(Coordinate{c.a.diameter/2.0,0}, vPaPc)/(c.a.diameter/2.0 * magnitud(vPaPc))); //utilizamos el teorema del producto
            // punto para calcular el angulo entre el primer punto de la circunferencia y la recta que marca el trazo
            //está dentro de su segmento de circunferencia
            if(anguloP<90){
                primerPunto = c.c;
                segundoPunto = gerber.coordenadaActual;
            }else{
                primerPunto = gerber.coordenadaActual;
                segundoPunto = c.c;

            }
            for(int i=0; i<360; i++){
                qDebug()<<"rodeando trazo";
                Coordinate p = {cos(qDegreesToRadians(i)) * (c.a.diameter/2.0), sin(qDegreesToRadians(i)* (c.a.diameter/2.0)  )};
            }

            // pen.setWidthF(c.a.diameter * px_mm);   // diámetro de la apertura
            // pen.setCapStyle(Qt::RoundCap);         // extremos redondos
            // pen.setJoinStyle(Qt::RoundJoin);
            // painter.setPen(pen);

            // painter.drawLine(gerber.coordenadaActual.x*px_mm+ViewPosition.x(), gerber.coordenadaActual.y*px_mm+ViewPosition.y(), c.c.x*px_mm+ViewPosition.x(), c.c.y*px_mm+ViewPosition.y());
            // gerber.coordenadaActual.x = c.c.x;
            // gerber.coordenadaActual.y = c.c.y;
            break;
        case 2:
            // gerber.coordenadaActual.x = c.c.x;
            // gerber.coordenadaActual.y = c.c.y;
            break;
        case 3:
            // gerber.coordenadaActual.x = c.c.x;
            // gerber.coordenadaActual.y = c.c.y;

            // ancho = qRound(c.a.diameter * px_mm);

            // switch(c.a.type)
            // {
            // case Aperture::Circle:
            //     painter.setPen(Qt::NoPen);
            //     painter.setBrush(gerber.colorGerber);

            //     painter.drawEllipse(
            //         qRound(c.c.x * px_mm + ViewPosition.x() - ancho/2.0),
            //         qRound(c.c.y * px_mm + ViewPosition.y() - ancho/2.0),
            //         ancho,
            //         ancho
            //         );
            //     break;

            // case Aperture::Rectangle:
            //     painter.setPen(Qt::NoPen);
            //     painter.setBrush(gerber.colorGerber);
            //     ancho = qRound(c.a.width * px_mm);
            //     alto = qRound(c.a.height * px_mm);
            //     painter.drawRect(
            //         qRound(c.c.x * px_mm + ViewPosition.x() - ancho / 2.0),
            //         qRound(c.c.y * px_mm + ViewPosition.y() - alto / 2.0),
            //         ancho,
            //         alto
            //         );

            //     break;

            // case Aperture::Obround:
            //     break;

            // case Aperture::Polygon:
            //     QPolygonF polygon;

            //     double radio = c.a.diameter / 2.0 * px_mm;
            //     double anguloInicial = qDegreesToRadians(c.a.rotation);

            //     for (int i = 0; i < c.a.vertices; ++i)
            //     {
            //         double angulo = anguloInicial + i * 2.0 * M_PI / c.a.vertices;

            //         polygon << QPointF(
            //             c.c.x * px_mm + ViewPosition.x() + radio * cos(angulo),
            //             c.c.y * px_mm + ViewPosition.y() + radio * sin(angulo)
            //             );
            //     }

            //     painter.setPen(Qt::NoPen);
            //     painter.setBrush(gerber.colorGerber);
            //     painter.drawPolygon(polygon);
                // break;
            // }
            break;
        }
    }
    QPainterPath p;
    if(n_line == "02"){
        for(const Region &r:gerber.regiones) {
            if (r.p == Dark)
                gerber.regionCompleta = gerber.regionCompleta.united(r.path);
            else
                p = p.united(r.path);
        }
        gerber.regionCompleta = gerber.regionCompleta.subtracted(p);
    }
}
void GerberParser::parseXRegion(QString n_line, Gerber &gerber){
    int command = n_line.mid(n_line.indexOf('D')+1).toInt();
    QStringList coordenadas = n_line.chopped(3).split('Y');
    // 20.12
    while(coordenadas[0].length() <= gerber.xDecimalDigits)
    {
        coordenadas[0].prepend('0');
    }
    while(coordenadas[1].length() <= gerber.yDecimalDigits)
    {
        coordenadas[1].prepend('0');
    }
    double x = coordenadas[0].insert(coordenadas[0].length()-gerber.xDecimalDigits, '.').toDouble();
    double y = -coordenadas[1].insert(coordenadas[1].length()-gerber.yDecimalDigits, '.').toDouble();
    if(command == 1){
        gerber.regiones.last().path.lineTo(
            x,
            y
        );
    }else{
        if (!gerber.regiones.last().path.isEmpty())
            gerber.regiones.last().path.closeSubpath();
        gerber.regiones.last().path.moveTo(
            x,
            y
        );
    }
}
void GerberParser::parseG(QString n_line, Gerber &gerber){
    if(n_line == "36"){
        gerber.regiones.append(Region{});
        gerber.regiones.last().p = gerber.polarity;
        regionActive = true;
    }
    else
        regionActive = false;
}
void GerberParser::parseX(QString n_line, Gerber &gerber){
    int command = n_line.mid(n_line.indexOf('D')+1).toInt();
    QStringList coordenadas = n_line.chopped(3).split('Y');
    while(coordenadas[0].length() <= gerber.xDecimalDigits)
    {
        coordenadas[0].prepend('0');
    }
    while(coordenadas[1].length() <= gerber.yDecimalDigits)
    {
        coordenadas[1].prepend('0');
    }
    DrawCommand d;
    Coordinate c;
    c.x = coordenadas[0].insert(coordenadas[0].length()-gerber.xDecimalDigits, '.').toDouble();
    c.y = -coordenadas[1].insert(coordenadas[1].length()-gerber.yDecimalDigits, '.').toDouble();
    d.a = gerber.current_a;
    d.c = c;
    d.operacion = command;
    d.p = gerber.polarity;
    gerber.Dcomandos.append(d);
}
void GerberParser::parseAperture(QString n_line, Gerber &gerber){
    gerber.current_a = gerber.aperturas[n_line.toInt()];
}
void GerberParser::parseUnits(const QString &line, Gerber &gerber)
{
    if(line.startsWith("%MOMM"))
        gerber.units = Gerber::Millimeters;
    else if(line.startsWith("%MOIN"))
        gerber.units = Gerber::Inches;
}
void GerberParser::parseFormat(const QString &line, Gerber &gerber)
{
    if(line.contains("A"))
        gerber.coordinateMode = Gerber::Absolute;
    else
        gerber.coordinateMode = Gerber::Incremental;

    int x = line.indexOf('X');
    int y = line.indexOf('Y');

    if(x != -1 && y != -1)
    {
        gerber.xIntegerDigits = line[x + 1].digitValue();
        gerber.xDecimalDigits = line[x + 2].digitValue();

        gerber.yIntegerDigits = line[y + 1].digitValue();
        gerber.yDecimalDigits = line[y + 2].digitValue();
    }
}
void GerberParser::parsePolarity(const QString &line, Gerber &gerber)
{
    if(line.contains("LPD"))
        gerber.polarity = Dark;
    else if(line.contains("LPC"))
        gerber.polarity = Clear;
}

void GerberParser::parseImageName(const QString &line, Gerber &gerber)
{
    gerber.layerName = line;
    gerber.layerName.remove("%IN");
    gerber.layerName.remove("*%");
}

void GerberParser::parseAdd(const QString &line, Gerber &gerber)
{
    QString numeros = "0123456789";
    QString new_line = line.mid(4);
    new_line.remove(new_line.length()-2,2);

    Aperture a;
    int end = 0;

    for(int i=0; i<new_line.length(); i++){
        if(!numeros.contains(new_line[i])){
            end = i;
            break;
        }
    }


    a.code = new_line.left(end).toInt();
    QStringList lista;
    switch(new_line.at(end).toLatin1()){
        case 'C':
            a.type = Aperture::Circle;
            a.diameter = new_line.mid(end+2).toFloat();
            break;
        case 'R':
            a.type = Aperture::Rectangle;
            lista = new_line.mid(end+2).split('X');
            a.width = lista[0].toFloat();
            a.height = lista[1].toFloat();
            break;
        case 'O':
            a.type = Aperture::Obround;
            break;
        case 'P':
            a.type = Aperture::Polygon;
            lista = new_line.mid(end+2).split('X');
            a.diameter = lista[0].toFloat();
            a.vertices = lista[1].toInt();
            a.rotation = lista[2].toFloat();
            break;
        default:
            a.type = Aperture::Macro;
    }

    gerber.aperturas[a.code] = a;
}