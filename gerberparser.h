#ifndef GERBERPARSER_H
#define GERBERPARSER_H
#include "gerber.h"
#include <QTextStream>
#include <QHash>
#include <QStringList>
class GerberParser
{
public:
    GerberParser();
    Gerber parse(QTextStream *stream, QString direccion);
private:
    double pi = acos(-1.0);


    void parseLine(const QString &line, Gerber &gerber);

    void parseUnits(const QString &line, Gerber &gerber);
    void parseFormat(const QString &line, Gerber &gerber);
    void parsePolarity(const QString &line, Gerber &gerber);
    void parseImageName(const QString &line, Gerber &gerber);
    void parseAdd(const QString &line, Gerber &gerber);

    void parseAperture(QString n_line, Gerber &gerber);
    void parseX(QString n_line, Gerber &gerber);

    void parseG(QString n_line, Gerber &gerber);

    void parseXRegion(QString n_line, Gerber &gerber);

    void parseM(QString n_line, Gerber &gerber);

    using ParserFunction = void (GerberParser::*)(const QString&, Gerber&);

    QHash<QString, ParserFunction> commands;

    bool regionActive = false;




};

#endif // GERBERPARSER_H
