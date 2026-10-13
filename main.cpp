#include "adza_pcb_studio.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    Adza_pcb_studio w;


    w.showMaximized();
    return QApplication::exec();
}
