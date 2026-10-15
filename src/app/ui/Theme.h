// SPDX-License-Identifier: MIT
// Tema de la interfaz: azul marino, en versión clara y oscura.
//
// La interfaz sigue la estructura de Bambu Studio (pestañas de flujo arriba,
// ajustes en una barra lateral, visor oscuro en el centro) sin logos ni
// símbolos: solo texto. Los colores viven aquí para que el cambio de tema
// afecte a toda la aplicación, también a los visores que se dibujan a mano.
#pragma once

#include <QColor>
#include <QString>

class QApplication;
class QPushButton;
class QWidget;

namespace adza::app::theme {

enum class Mode { Light, Dark };

/// Aplica estilo, paleta y hoja de estilos a la aplicación.
void apply(QApplication &app, Mode m);
Mode current();
/// Tema guardado en la configuración (claro por defecto).
Mode saved();
void save(Mode m);

/// Colores para lo que se dibuja a mano.
QColor viewportBackground();
QColor accent();         ///< azul vivo de los botones de mover
QColor primary();        ///< azul marino de los botones principales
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
