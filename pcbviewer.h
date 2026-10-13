#ifndef PCBVIEWER_H
#define PCBVIEWER_H
#include "gerber.h"
#include <QWidget>
#include <QPaintEvent>

class PCBViewer : public QWidget
{
    Q_OBJECT

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
private:
    void renderGerber(QPainter &painter, Gerber &gerber);
    bool dragging = false;
    QPoint lastMousePos;
    int sizeGrid_mm = 10;
    float px_mm = 5;
    int sizeGrid_px = (sizeGrid_mm*px_mm);








    float zoom = 1.14;
public:
    QRect r;
    explicit PCBViewer(QWidget *parent = nullptr);

    QVector<Gerber> gerberList;


    QPoint ViewPosition{0,0};


signals:
};

#endif // PCBVIEWER_H
