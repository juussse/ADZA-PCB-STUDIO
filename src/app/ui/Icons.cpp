// SPDX-License-Identifier: MIT
#include "Icons.h"

#include "Theme.h"

#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QStringList>

namespace adza::app::icons {

namespace {

// Cada icono: elementos separados por ';'
//   ruta con M L H V C Z (coordenadas absolutas, cuadrícula 24 × 24)
//   "o cx cy r"            círculo
//   "a cx cy r ini barrido" arco (grados, sentido antihorario de Qt)
//   "p x y"                punto relleno
//   "c1" / "c2"            color principal / secundario (iconos de dos tonos: el secundario es
//                          el color de acento del tema, salvo si se pide un color concreto)
const QHash<QString, QString> &defs()
{
    static const QHash<QString, QString> d = {
        {"play", "M7 5L19 12L7 19Z"},
        {"pause", "M9 6V18M15 6V18"},
        {"stop", "M6 6H18V18H6Z"},
        {"prev", "M6 5V19M19 5L9 12L19 19Z"},
        {"next", "M18 5V19M5 5L15 12L5 19Z"},
        {"send", "M4 12L20 4L14 20L12 14Z"},
        {"chev", "M6 9L12 15L18 9"},
        {"left", "M15 6L9 12L15 18"},
        {"right", "M9 6L15 12L9 18"},
        {"collapse", "M11 6L5 12L11 18M19 6L13 12L19 18"},
        {"expand", "M5 6L11 12L5 18M13 6L19 12L13 18"},
        {"plus", "M12 5V19M5 12H19"},
        {"folder", "M3 6H9L11 8H21V19H3Z"},
        {"machine", "M4 16H20V20H4ZM6 16V5H18V16M12 5V12M10 12H14"},
        {"board", "M4 5H20V19H4ZM8 9H12V12H16M8 15H11"},
        {"layers", "M12 4L21 9L12 14L3 9ZM3 14L12 19L21 14"},
        {"move", "M5 12H19M12 5V19M16 8L19 12L16 16M8 8L5 12L8 16M8 8"},
        {"eye", "M2 12C4 8 7.5 5 12 5C16.5 5 20 8 22 12C20 16 16.5 19 12 19C7.5 19 4 16 2 12Z;o 12 12 2.6"},
        {"file", "M6 3H14L18 7V21H6ZM14 3V7H18"},
        {"fit", "M4 9V4H9M15 4H20V9M20 15V20H15M9 20H4V15"},
        {"hand", "M12 3V21M3 12H21M12 3L9 6M12 3L15 6M12 21L9 18M12 21L15 18M3 12L6 9M3 12L6 15M21 12L18 9M21 12L18 15"},
        {"ruler", "M3 17L17 3L21 7L7 21ZM7 13L9 15M10 10L12 12M13 7L15 9"},
        {"grid", "M4 4H20V20H4ZM4 10H20M4 15H20M10 4V20M15 4V20"},
        {"cube", "M12 3L20 7.5V16.5L12 21L4 16.5V7.5ZM12 12L20 7.5M12 12V21M12 12L4 7.5"},
        {"rot", "a 12 12 8 20 290;M20 4V9.5H14.5"},
        {"refresh", "a 12 12 8 20 290;M20 4V9.5H14.5"},
        {"reset", "a 12 12 8 160 -290;M4 4V9.5H9.5"},
        {"history", "a 12 12 8 160 -290;M4 4V9.5H9.5;M12 8V12L15 14"},
        {"flip", "M12 3V21M8 7L4 12L8 17M16 7L20 12L16 17"},
        {"center", "M12 3V8M12 16V21M3 12H8M16 12H21M9 9H15V15H9Z"},
        {"lock", "M6 11H18V20H6ZM8 11V8C8 5.8 9.8 4 12 4C14.2 4 16 5.8 16 8V11"},
        {"unlock", "M6 11H18V20H6ZM8 11V8C8 5.8 9.8 4 12 4C13.6 4 14.9 4.9 15.6 6.2"},
        {"check", "M5 12L10 17L19 7"},
        {"up", "M12 19V5M6 11L12 5L18 11"},
        {"down", "M12 5V19M6 13L12 19L18 13"},
        {"trash", "M4 7H20M9 7V4H15V7M6 7L7 20H17L18 7"},
        {"copy", "M8 8H19V20H8ZM5 16V4H16"},
        {"cog", "o 12 12 3;M12 2V5M12 19V22M2 12H5M19 12H22M5 5L7 7M17 17L19 19M5 19L7 17M17 7L19 5"},
        {"home", "M3 11.5L12 4L21 11.5M5.5 9.5V20H18.5V9.5M10 20V14.5H14V20"},
        {"target", "o 12 12 7;M12 2V8M12 16V22M2 12H8M16 12H22"},
        {"fiducial", "c1;o 12 12 7;M12 2V5M12 19V22M2 12H5M19 12H22;c2;o 12 12 2"},
        {"probe", "M12 3V14M8 14H16L12 20Z"},
        {"term", "M4 6L9 12L4 18M12 18H20"},
        {"pop", "M14 4H20V10M20 4L12 12M10 6H5V19H18V14"},
        {"x", "M6 6L18 18M18 6L6 18"},
        {"min", "M6 12H18"},
        {"grip", "p 9 6;p 15 6;p 9 12;p 15 12;p 9 18;p 15 18"},
        {"follow", "o 12 12 4;M12 2V6M12 18V22M2 12H6M18 12H22"},
        {"code", "M8 7L3 12L8 17M16 7L21 12L16 17"},
        {"warn", "M12 4L2 20H22ZM12 10V14;p 12 17"},
        {"bug", "M9.5 7C9.5 5.6 10.6 4.5 12 4.5C13.4 4.5 14.5 5.6 14.5 7ZM7.5 9H16.5V14C16.5 16.5 14.5 18.5 12 18.5C9.5 18.5 7.5 16.5 7.5 14ZM12 9V18.5M4 12.5H7.5M16.5 12.5H20M5 18.5L7.8 16.3M19 18.5L16.2 16.3M5 6.5L7.6 8.6M19 6.5L16.4 8.6"},
        {"bell", "M6 16V11C6 7.7 8.7 5 12 5C15.3 5 18 7.7 18 11V16L20 18H4ZM10 20H14"},
        {"tool", "M10 3H14V11L12 21L10 11Z"},
        {"plug", "M9 3V8M15 3V8M7 8H17V12C17 14.8 14.8 17 12 17C9.2 17 7 14.8 7 12ZM12 17V21"},
        {"sliders", "M4 7H14M18 7H20M4 17H8M12 17H20M16 5V9M10 15V19"},
        {"load", "M12 4V15M7 10L12 15L17 10M5 20H19"},
        {"export", "M12 15V4M7 9L12 4L17 9M5 20H19"},
        {"dots", "p 5 12;p 12 12;p 19 12"},
        {"search", "o 11 11 7;M20 20L16 16"},
        {"iso", "c1;M7 7H17L21 12L17 17H7L3 12Z;c2;M7 12H17"},
        {"drill", "c1;M10 3H14V11L12 14L10 11ZM10 6L14 8M10 9L14 11;c2;M7 19H17;o 12 19 2"},
        {"contour", "c2;M6 6H18V18H6Z;c1;M12 3V6M12 18V21M3 12H6M18 12H21"},
        {"laser", "c1;M9 3H15V8H9Z;c2;M12 8V17M8 20L12 17L16 20;c1;M5 20H19"},
        {"clear", "c1;M4 4H20V20H4Z;c2;M8 8H16M8 12H16M8 16H16"},
        {"nuevo_gerber", "c1;M6 3H14L18 7V21H6ZM14 3V7H18;c2;M9 17H11L13 13H15;o 9 17 1;o 15 13 1"},
        {"nuevo_zip", "c1;M3 7H9L11 9H21V19H3Z;c2;M12 17V11M9.5 13.5L12 11L14.5 13.5"},
        {"nuevo_gcode", "c1;M6 3H14L18 7V21H6ZM14 3V7H18;c2;M9 11H15M9 14H15M9 17H13"},
        {"nuevo_vacio", "c1;M6 3H14L18 7V21H6ZM14 3V7H18;c2;M12 11V17M9 14H15"},
        {"homing", "c1;M4 9V4H9M15 20H20V15;c2;M5 5L11 11;o 15 15 3"},
        {"vista_sup", "c1;M4 10V13L12 17L20 13V10;c2;M4 10L12 6L20 10L12 14Z"},
        {"vista_inf", "c1;M4 10L12 6L20 10L12 14ZM4 10V13M20 10V13;c2;M4 13L12 17L20 13"},
        {"pin", "M9 4H15L14 10L17 13H7L10 10ZM12 13V20"},
        {"edit", "M4 20H8L20 8L16 4L4 16ZM14 6L18 10"},
        {"bolt", "M13 3L5 14H11L10 21L18 10H12Z"},
        {"clock", "o 12 12 9;M12 7V12L15 14"},
    };
    return d;
}

QList<double> numbers(const QString &s, int &i)
{
    QList<double> out;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == ','))
            ++i;
        if (i >= s.size() || !(s[i].isDigit() || s[i] == '-' || s[i] == '.'))
            break;
        int j = i;
        ++j;
        while (j < s.size() && (s[j].isDigit() || s[j] == '.'))
            ++j;
        out << s.mid(i, j - i).toDouble();
        i = j;
    }
    return out;
}

QPainterPath parsePath(const QString &d)
{
    QPainterPath p;
    QPointF cur, start;
    int i = 0;
    while (i < d.size()) {
        const QChar c = d[i++];
        if (c == ' ')
            continue;
        const QList<double> n = numbers(d, i);
        switch (c.toLatin1()) {
        case 'M':
            for (int k = 0; k + 1 < n.size(); k += 2) {
                cur = {n[k], n[k + 1]};
                if (k == 0) {
                    p.moveTo(cur);
                    start = cur;
                } else {
                    p.lineTo(cur);
                }
            }
            break;
        case 'L':
            for (int k = 0; k + 1 < n.size(); k += 2) {
                cur = {n[k], n[k + 1]};
                p.lineTo(cur);
            }
            break;
        case 'H':
            for (double x : n) {
                cur.setX(x);
                p.lineTo(cur);
            }
            break;
        case 'V':
            for (double y : n) {
                cur.setY(y);
                p.lineTo(cur);
            }
            break;
        case 'C':
            for (int k = 0; k + 5 < n.size(); k += 6) {
                p.cubicTo(n[k], n[k + 1], n[k + 2], n[k + 3], n[k + 4], n[k + 5]);
                cur = {n[k + 4], n[k + 5]};
            }
            break;
        case 'Z':
            p.closeSubpath();
            cur = start;
            break;
        default:
            break;
        }
    }
    return p;
}

} // namespace

bool exists(const QString &name)
{
    return defs().contains(name);
}

QPixmap pixmap(const QString &name, int size, const QColor &color)
{
    const qreal dpr = 2.0;
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    const QString def = defs().value(name);
    if (def.isEmpty())
        return pm;
    const QColor primaryCol = color.isValid() ? color : theme::text();
    const QColor secondaryCol = color.isValid() ? color : theme::accent();
    QColor col = primaryCol;
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size / 24.0, size / 24.0);
    QPen pen(col, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    for (const QString &part : def.split(';', Qt::SkipEmptyParts)) {
        const QString t = part.trimmed();
        const QStringList w = t.split(' ', Qt::SkipEmptyParts);
        if (w.first() == QLatin1String("c1") || w.first() == QLatin1String("c2")) {
            col = w.first() == QLatin1String("c1") ? primaryCol : secondaryCol;
            pen.setColor(col);
            p.setPen(pen);
        } else if (w.first() == QLatin1String("o") && w.size() == 4) {
            p.drawEllipse(QPointF(w[1].toDouble(), w[2].toDouble()), w[3].toDouble(), w[3].toDouble());
        } else if (w.first() == QLatin1String("a") && w.size() == 6) {
            const double r = w[3].toDouble();
            const QRectF rc(w[1].toDouble() - r, w[2].toDouble() - r, 2 * r, 2 * r);
            p.drawArc(rc, static_cast<int>(w[4].toDouble() * 16), static_cast<int>(w[5].toDouble() * 16));
        } else if (w.first() == QLatin1String("p") && w.size() == 3) {
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(QPointF(w[1].toDouble(), w[2].toDouble()), 1.5, 1.5);
            p.setBrush(Qt::NoBrush);
            p.setPen(pen);
        } else {
            p.drawPath(parsePath(t));
        }
    }
    return pm;
}

QIcon icon(const QString &name, const QColor &color)
{
    QIcon ic;
    for (int s : {16, 20, 24, 32})
        ic.addPixmap(pixmap(name, s, color));
    // Deshabilitado: el mismo dibujo, apagado
    QColor off = color.isValid() ? color : theme::text();
    off.setAlphaF(0.35);
    for (int s : {16, 20, 24})
        ic.addPixmap(pixmap(name, s, off), QIcon::Disabled);
    return ic;
}

} // namespace adza::app::icons
