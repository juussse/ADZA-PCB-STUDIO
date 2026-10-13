#include "pcbviewer.h"
#include <QPainter>

#include "gerber.h"

#include <cmath>

PCBViewer::PCBViewer(QWidget *parent)
    : QWidget{parent}
{


}

void PCBViewer::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    r = rect();


    QPainter painter(this);
    QPen penW(QColor(48,48,48));
    penW.setWidth(1);

    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    painter.setPen(penW);

    painter.fillRect(r, QColor(40, 40, 40));

    for (int i = -2; i < r.width()/sizeGrid_px+2; i++) {
        painter.drawLine(i*sizeGrid_px+(ViewPosition.x()%sizeGrid_px), 0, i*sizeGrid_px+(ViewPosition.x()%sizeGrid_px), r.height());
    }
    for (int i = -1; i < r.height()/sizeGrid_px+1; i++) {
        painter.drawLine(0, i*sizeGrid_px+(ViewPosition.y()%sizeGrid_px), r.width(), i*sizeGrid_px+(ViewPosition.y()%sizeGrid_px));
    }

    penW.setColor(QColor(70,24,24));
    painter.setPen(penW);

    painter.drawLine(ViewPosition.x(), 0, ViewPosition.x(), r.height());

    painter.drawLine(0, ViewPosition.y(), r.width(), ViewPosition.y());



    for(Gerber g: gerberList){
        if(g.visible)
            this->renderGerber(painter, g);
    }

}

void PCBViewer::renderGerber(QPainter &painter, Gerber &gerber){
    QPen pen(gerber.colorGerber);

    QTransform transform;
    transform.translate(ViewPosition.x(), ViewPosition.y());
    transform.scale(px_mm,px_mm);

    painter.fillPath(transform.map(gerber.regionCompleta), gerber.colorGerber);

    int ancho = 0;
    int alto = 0;
    /*
    for(DrawCommand &c: gerber.Dcomandos){




        switch(c.operacion){
        case 1:

            pen.setWidthF(c.a.diameter * px_mm);   // diámetro de la apertura
            pen.setCapStyle(Qt::RoundCap);         // extremos redondos
            pen.setJoinStyle(Qt::RoundJoin);
            painter.setPen(pen);

            painter.drawLine(gerber.coordenadaActual.x*px_mm+ViewPosition.x(), gerber.coordenadaActual.y*px_mm+ViewPosition.y(), c.c.x*px_mm+ViewPosition.x(), c.c.y*px_mm+ViewPosition.y());
            gerber.coordenadaActual.x = c.c.x;
            gerber.coordenadaActual.y = c.c.y;
            break;
        case 2:
            gerber.coordenadaActual.x = c.c.x;
            gerber.coordenadaActual.y = c.c.y;
            break;
        case 3:
            gerber.coordenadaActual.x = c.c.x;
            gerber.coordenadaActual.y = c.c.y;

            ancho = qRound(c.a.diameter * px_mm);

            switch(c.a.type)
            {
            case Aperture::Circle:
                painter.setPen(Qt::NoPen);
                painter.setBrush(gerber.colorGerber);

                painter.drawEllipse(
                    qRound(c.c.x * px_mm + ViewPosition.x() - ancho/2.0),
                    qRound(c.c.y * px_mm + ViewPosition.y() - ancho/2.0),
                    ancho,
                    ancho
                    );
                break;

            case Aperture::Rectangle:
                painter.setPen(Qt::NoPen);
                painter.setBrush(gerber.colorGerber);
                ancho = qRound(c.a.width * px_mm);
                alto = qRound(c.a.height * px_mm);
                painter.drawRect(
                    qRound(c.c.x * px_mm + ViewPosition.x() - ancho / 2.0),
                    qRound(c.c.y * px_mm + ViewPosition.y() - alto / 2.0),
                    ancho,
                    alto
                );

                break;

            case Aperture::Obround:
                break;

            case Aperture::Polygon:
                QPolygonF polygon;

                double radio = c.a.diameter / 2.0 * px_mm;
                double anguloInicial = qDegreesToRadians(c.a.rotation);

                for (int i = 0; i < c.a.vertices; ++i)
                {
                    double angulo = anguloInicial + i * 2.0 * M_PI / c.a.vertices;

                    polygon << QPointF(
                        c.c.x * px_mm + ViewPosition.x() + radio * cos(angulo),
                        c.c.y * px_mm + ViewPosition.y() + radio * sin(angulo)
                        );
                }

                painter.setPen(Qt::NoPen);
                painter.setBrush(gerber.colorGerber);
                painter.drawPolygon(polygon);
                break;
            }
            break;

        }
    }
*/
}

void PCBViewer::mousePressEvent(QMouseEvent *event)
{
    if(event->button() == Qt::MiddleButton)
    {
        dragging = true;
        lastMousePos = event->pos();
        setCursor(Qt::SizeAllCursor);
    }
}

void PCBViewer::mouseMoveEvent(QMouseEvent *event)
{
    if(dragging)
    {
        QPoint delta = event->pos() - lastMousePos;


        ViewPosition += delta;

        lastMousePos = event->pos();

        this->update();
    }
}
void PCBViewer::mouseReleaseEvent(QMouseEvent *event)
{
    if(event->button() == Qt::MiddleButton){
        dragging = false;
        unsetCursor();
    }
}
void PCBViewer::wheelEvent(QWheelEvent *event)
{
    QPointF pos = event->position();

    QPointF d = pos-ViewPosition;


    QPointF p1 = (d/sizeGrid_px);

    if(event->angleDelta().y()>0) px_mm*=zoom;
    else px_mm/=zoom;

    px_mm = px_mm<.1?.1:px_mm;

    px_mm = px_mm>1500?1500:px_mm;

    sizeGrid_px = (sizeGrid_mm*px_mm);

    ViewPosition-= ((p1-(d/sizeGrid_px))*sizeGrid_px).toPoint();



    this->update();
}

void PCBViewer::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    ViewPosition = QPoint(width()/2.0, height()/2.0);
}