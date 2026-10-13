#ifndef GERBER_H
#define GERBER_H
#include <QString>
#include <QHash>
#include <QVector>
#include <QPainterPath>
#include <QColor>

enum Polarity{
    Dark,
    Clear
};

struct Aperture{
    enum Type{
        Circle,
        Rectangle,
        Obround,
        Polygon,
        Macro
    };
    int code=0;
    Type type=Circle;

    double diameter=0;

    double width=0;
    double height=0;
    int vertices=0;
    double rotation=0;

    QString macroName="";
};
struct Region{
    QPainterPath path;
    Polarity p;
};

struct Coordinate{
    double x;
    double y;
};

struct DrawCommand{


    Coordinate c;
    Aperture a;
    int operacion;
    Polarity p;
    int num = 0;
};

class Gerber
{
private:
    double leftc= INFINITY;
    double rightc= INFINITY;
    double topc= INFINITY;
    double bottomc= INFINITY;
public:
    Gerber();

    Coordinate coordenadaActual{0,0};

    bool visible = false;



    enum Unit
    {
        Millimeters,
        Inches
    };

    enum CoordinateMode
    {
        Absolute,
        Incremental
    };



    void printData();

    Unit units = Millimeters;
    CoordinateMode coordinateMode = Absolute;
    Polarity polarity = Dark;

    QString layerName;

    int xIntegerDigits = 0;
    int xDecimalDigits = 0;

    int yIntegerDigits = 0;
    int yDecimalDigits = 0;

    QColor colorGerber=QColor(180,45,30, 255);




    double Width = 0;
    double height = 0;

    Coordinate centro{0,0};

    QString direccion = "";

    QHash<int, Aperture> aperturas;
    Aperture current_a;

    QVector<DrawCommand> Dcomandos;
    QVector<Region> regiones;
    QPainterPath regionPistas;
    QPainterPath regionCompleta;
};

#endif // GERBER_H
