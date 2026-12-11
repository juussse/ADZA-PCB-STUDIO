// SPDX-License-Identifier: MIT
// Tema de la interfaz «grafito y cobre» (v0.13), en versión oscura (por defecto) y clara.
//
// La interfaz sigue la estructura de Bambu Studio (pestañas de flujo arriba,
// ajustes en una barra lateral, visor oscuro en el centro) sin logos ni
// símbolos: solo texto. Los colores viven aquí para que el cambio de tema
// afecte a toda la aplicación, también a los visores que se dibujan a mano.
#pragma once

#include <QColor>
#include <QList>
#include <QPair>
#include <QString>

class QApplication;
class QPushButton;
class QWidget;

namespace adza::app::theme {

enum class Mode { Light, Dark };

/// Aplica estilo, paleta y hoja de estilos a la aplicación.
void apply(QApplication &app, Mode m);
Mode current();
/// Tema guardado en la configuración (oscuro por defecto).
Mode saved();
void save(Mode m);

/// Color complementario (acento): por defecto el cobre. De él salen los botones principales,
/// la selección, la pestaña activa y los resaltes. `setAccent` no repinta: después, `apply`.
QColor defaultAccent();
QColor accentBase();
void setAccent(const QColor &c);
QColor savedAccent();
void saveAccent(const QColor &c);
/// Colores de acento propuestos (nombre, color); el primero es el de fábrica.
QList<QPair<QString, QColor>> accentPresets();

/// Colores para lo que se dibuja a mano.
QColor viewportBackground();
QColor accent();         ///< cobre claro (acento: botones de mover, resaltes)
QColor primary();        ///< cobre de los botones principales
QColor text();
QColor muted();
QColor panel();
QColor border();
QColor track();          ///< fondo de barras de progreso y líneas de tiempo

/// Papel de un botón en la hoja de estilos.
enum class Role { Normal, Primary, TopBar, Danger };
void setRole(QWidget *b, Role r);

/// Marca un elemento como «solo en modo experto».
void markExpert(QWidget *w);
bool isExpertOnly(const QWidget *w);
/// Muestra u oculta los elementos marcados dentro de `root`.
void applyExpertMode(QWidget *root, bool expert);

} // namespace adza::app::theme
