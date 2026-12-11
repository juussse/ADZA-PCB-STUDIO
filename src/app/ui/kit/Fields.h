// SPDX-License-Identifier: MIT
// Componentes estándar de las ventanas flotantes y diálogos (rediseño v0.13, fase 1).
//
//  * FieldForm: filas «etiqueta corta + control compacto», separadores y un bloque «Más»
//    plegado con lo avanzado (sustituye al modo Simple/Experto).
//  * ValueSpin: número con unidad que puede tener un valor de referencia (p. ej. el de la
//    herramienta); si difiere se resalta con el color de acento y aparece la flecha para volver.
//  * IconToggle: botones de icono exclusivos (como «Tipo» en una ventana de operación).
//
// Las páginas no crean sus propios controles de este tipo: usan estos, para que se vean y se
// comporten igual en todo el programa.
#pragma once

#include <QString>
#include <QWidget>

#include <optional>

class QDoubleSpinBox;
class QGridLayout;
class QToolButton;
class QButtonGroup;
class QFrame;

namespace adza::app {

class FieldForm : public QWidget {
    Q_OBJECT
public:
    explicit FieldForm(QWidget *parent = nullptr);
    /// Fila etiqueta + control. `tip`: ayuda emergente de la fila (en la etiqueta y el control).
    void addRow(const QString &label, QWidget *field, const QString &tip = QString());
    /// Control que ocupa toda la fila (sin etiqueta).
    void addWide(QWidget *field);
    void addSeparator();
    /// Bloque «Más» plegado (se crea la primera vez): filas avanzadas.
    FieldForm *more();
    bool isMoreExpanded() const;
    void setMoreExpanded(bool on);
    int rowCount() const { return rows_; }

private:
    QGridLayout *grid_;
    int rows_ = 0;
    QToolButton *moreButton_ = nullptr;
    FieldForm *more_ = nullptr;
};

class ValueSpin : public QWidget {
    Q_OBJECT
public:
    explicit ValueSpin(QWidget *parent = nullptr);
    ValueSpin(double min, double max, int decimals, const QString &unit, QWidget *parent = nullptr);
    QDoubleSpinBox *spin() const { return spin_; }
    double value() const;
    void setValue(double v);
    void setRange(double min, double max);
    void setDecimals(int d);
    void setUnit(const QString &unit);
    /// Valor de referencia (el de la herramienta): si el actual difiere, se resalta y aparece
    /// el botón para volver a él. Sin referencia, no se resalta nada.
    void setReference(std::optional<double> ref);
    std::optional<double> reference() const { return ref_; }
    bool differsFromReference() const;
    /// Vuelve al valor de referencia (si hay).
    void restore();

signals:
    void valueChanged(double v);

private:
    void refreshState();
    QDoubleSpinBox *spin_;
    QToolButton *restore_;
    std::optional<double> ref_;
};

class IconToggle : public QWidget {
    Q_OBJECT
public:
    explicit IconToggle(QWidget *parent = nullptr);
    /// Añade una opción (icono + ayuda emergente). La primera queda elegida.
    void addOption(const QString &id, const QString &icon, const QString &tip);
    QString current() const;
    void setCurrent(const QString &id);
    int count() const;

signals:
    void currentChanged(const QString &id);

private:
    QButtonGroup *group_;
    QStringList ids_;
};

} // namespace adza::app
