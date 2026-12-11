// SPDX-License-Identifier: MIT
#include "Theme.h"

#include <QApplication>
#include <QPalette>
#include <QPushButton>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>
#include <QWidget>

namespace adza::app::theme {

namespace {

struct Colors {
    QString top, topHover, topText, topMuted, topButton, topBorder, tabLine;
    QString ground, panel, header, input, border, border2, text, muted, disabled, disabledBg;
    QString primary, primaryHover, primaryText, selLight, sel, alt, track, viewport, accent;
};

// Estilo «grafito y cobre» (v0.13): grafito cálido con el cobre de la placa como acento.
// Oscuro por defecto; el claro es la misma idea de día.
Colors light()
{
    Colors c;
    c.top = "#2A2B2F";
    c.topHover = "#3A3C41";
    c.topText = "#FFFFFF";
    c.topMuted = "#B5B8BD";
    c.topButton = "#35373C";
    c.topBorder = "#4A4D53";
    c.tabLine = "#D98A4A";
    c.ground = "#ECEBE9";
    c.panel = "#FFFFFF";
    c.header = "#F4F3F1";
    c.input = "#FAFAF9";
    c.border = "#DCD9D5";
    c.border2 = "#C9C5C0";
    c.text = "#222326";
    c.muted = "#6B6E73";
    c.disabled = "#A5A7AB";
    c.disabledBg = "#F0EFED";
    c.primary = "#B86D36";
    c.primaryHover = "#C97A40";
    c.primaryText = "#9A5A2B";
    c.selLight = "#F6E6D8";
    c.sel = "#C97A40";
    c.alt = "#F7F6F4";
    c.track = "#E3E0DC";
    c.accent = "#B86D36";
    c.viewport = "#222326";
    return c;
}

Colors dark()
{
    Colors c;
    c.top = "#1B1C1F";
    c.topHover = "#303338";
    c.topText = "#FFFFFF";
    c.topMuted = "#9DA1A7";
    c.topButton = "#2E3035";
    c.topBorder = "#484B51";
    c.tabLine = "#D98A4A";
    c.ground = "#222326";
    c.panel = "#2C2E33";
    c.header = "#25272B";
    c.input = "#1B1C1F";
    c.border = "#36393E";
    c.border2 = "#484B51";
    c.text = "#D4D6D9";
    c.muted = "#868A90";
    c.disabled = "#5E6168";
    c.disabledBg = "#26282C";
    c.primary = "#B86D36";
    c.primaryHover = "#C97A40";
    c.primaryText = "#EAA36B";
    c.selLight = "#3D2D20";
    c.sel = "#D98A4A";
    c.alt = "#303237";
    c.track = "#3A3D42";
    c.accent = "#EAA36B";
    c.viewport = "#1F2023";
    return c;
}

Mode g_mode = Mode::Dark;
QColor g_accent;   ///< color complementario elegido (inválido = el cobre de fábrica)

QString hex(const QColor &c) { return c.name(QColor::HexRgb).toUpper(); }
QColor mix(const QColor &a, const QColor &b, double t)
{
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t);
}

/// Los tonos del acento (botones principales, selección, pestaña activa…) salen de un solo color.
void applyAccent(Colors &c, const QColor &a, bool darkMode)
{
    c.tabLine = hex(a);
    c.sel = hex(a);
    c.primary = hex(a.darker(118));
    c.primaryHover = hex(a.darker(106));
    if (darkMode) {
        c.primaryText = hex(mix(a, Qt::white, 0.3));
        c.accent = hex(mix(a, Qt::white, 0.3));
        c.selLight = hex(mix(QColor(c.panel), a, 0.22));
    } else {
        c.primaryText = hex(a.darker(135));
        c.accent = hex(a.darker(118));
        c.selLight = hex(mix(QColor(c.panel), a, 0.18));
    }
}

const Colors &colors()
{
    static Colors l, d;
    static QColor builtFor;
    static bool built = false;
    if (!built || builtFor != g_accent) {
        l = light();
        d = dark();
        if (g_accent.isValid()) {
            applyAccent(l, g_accent, false);
            applyAccent(d, g_accent, true);
        }
        builtFor = g_accent;
        built = true;
    }
    return g_mode == Mode::Dark ? d : l;
}

QString styleSheet(const Colors &c)
{
    QString s = QStringLiteral(R"(
QMenuBar { background: @top; color: @topText; padding: 2px 6px; border: none; }
QMenuBar::item { background: transparent; color: @topMuted; padding: 4px 10px; border-radius: 4px; }
QMenuBar::item:selected { background: @topHover; color: @topText; }
QMenu { background: @panel; color: @text; border: 1px solid @border; padding: 4px; }
QMenu::item { padding: 6px 24px 6px 14px; border-radius: 4px; }
QMenu::item:selected { background: @selLight; color: @text; }
QMenu::item:disabled { color: @disabled; }
QMenu::separator { height: 1px; background: @border; margin: 4px 6px; }

QWidget#barraSuperior { background: @top; }
QWidget#barraAplicacion { background: @top; }
QWidget#filaPestanas { background: @header; }
QToolButton#menuAplicacion { color: @topText; border: none; border-radius: 3px; padding: 1px 9px 3px 9px; font-size: 13pt; }
QToolButton#menuAplicacion:hover, QToolButton[accesoRapido="true"]:hover { background: @topHover; }
QToolButton[accesoRapido="true"] { border: none; border-radius: 3px; padding: 4px; background: transparent; }
QToolButton#selectorModo { color: @text; background: @panel; border: 1px solid @border2; border-radius: 3px;
    padding: 2px 12px; margin: 0; font-weight: 700; font-size: 8.5pt; min-width: 96px; }
QWidget#columnaCinta { background: @header; border-bottom: 1px solid @border; }
QToolButton#selectorModo:hover { border-color: @tabLine; }
QPushButton[pestanaCinta="true"] { background: transparent; color: @topMuted; border: none; border-top: 2px solid transparent;
    border-radius: 0; padding: 5px 14px 6px 14px; min-height: 0; font-weight: 600; }
QPushButton[pestanaCinta="true"]:hover { color: @topText; }
QPushButton[pestanaCinta="true"]:checked { background: @panel; color: @text; border-top: 2px solid @tabLine;
    border-top-left-radius: 3px; border-top-right-radius: 3px; }
QStackedWidget#filaGrupos { background: @header; border-bottom: 1px solid @border; }
QStackedWidget#filaGrupos > QWidget { background: @header; }
QToolButton[botonCinta="true"] { border: 1px solid transparent; border-radius: 3px; padding: 3px; background: transparent; }
QToolButton[botonCinta="true"]:hover { background: @selLight; border-color: @border2; }
QToolButton[botonCinta="true"]:checked { background: @selLight; border-color: @sel; }
QToolButton[botonCinta="true"]:disabled { background: transparent; }
QToolButton#nombreGrupo { color: @muted; border: none; padding: 0 4px 2px 4px; font-size: 7.5pt; font-weight: 600;
    background: transparent; }
QToolButton#nombreGrupo:hover { color: @text; background: transparent; }
QFrame#separadorGrupo { background: @border; border: none; margin: 6px 3px; }
QLabel#nombreAplicacion { color: @topText; font-weight: 700; font-size: 11pt; padding: 0 18px 0 6px; }
QLabel#nombreProyecto { color: @topMuted; padding: 0 10px; }
QTabBar#pestanasDocumentos { background: transparent; }
QTabBar#pestanasDocumentos::tab { background: transparent; color: @topMuted; border: none; border-top: 2px solid transparent;
    padding: 6px 4px 7px 10px; margin: 0 1px 0 0; min-width: 90px; max-width: 220px; }
QTabBar#pestanasDocumentos::tab:selected { background: @header; color: @text; border-top: 2px solid @tabLine; }
QTabBar#pestanasDocumentos::tab:hover:!selected { color: @topText; background: @topHover; }
QToolButton[cerrarDocumento="true"] { border: none; background: transparent; padding: 2px; border-radius: 2px; }
QToolButton[cerrarDocumento="true"]:hover { background: @topHover; }
QPushButton[pestana="true"] { background: transparent; color: @topMuted; border: none; border-bottom: 3px solid transparent;
    border-radius: 0; padding: 0 18px; min-height: 44px; font-weight: 600; }
QPushButton[pestana="true"]:hover { color: @topText; }
QPushButton[pestana="true"]:checked { color: @topText; border-bottom: 3px solid @tabLine; background: transparent; }
QPushButton[rol="barra"] { background: @topButton; color: @topText; border: 1px solid @topBorder; }
QPushButton[rol="barra"]:hover { background: @topHover; border-color: @tabLine; }
QPushButton[rol="barra"]:checked { background: @topText; color: @top; border-color: @topText; }
QPushButton[rol="barra"]:disabled { color: @topMuted; background: @top; }
QToolButton#recuperarMapas { background: transparent; border: 1px solid transparent; border-radius: 0; padding: 4px; }
QToolButton#recuperarMapas:hover { background: @topHover; border-color: @topBorder; }
QToolButton#recuperarMapas::menu-indicator { image: none; width: 0; }

QPushButton { background: @panel; border: 1px solid @border2; border-radius: 0; padding: 6px 14px; color: @text; }
QPushButton:hover { border-color: @sel; }
QPushButton:pressed { background: @selLight; }
QPushButton:checked { background: @selLight; border-color: @primary; color: @primaryText; font-weight: 600; }
QPushButton:disabled { color: @disabled; background: @disabledBg; border-color: @border; }
QPushButton[rol="primario"] { background: @primary; border-color: @primary; color: #FFFFFF; font-weight: 600; }
QPushButton[rol="primario"]:hover { background: @primaryHover; border-color: @primaryHover; }
QPushButton[rol="primario"]:disabled { background: @disabled; border-color: @disabled; color: @disabledBg; }
QPushButton[rol="peligro"] { color: #C0392B; border-color: #E2B4B0; }
QPushButton[rol="peligro"]:disabled { color: @disabled; border-color: @border; }

QGroupBox { background: @panel; border: 1px solid @border; border-radius: 4px; margin-top: 22px;
    padding: 12px 10px 10px 10px; font-weight: 600; color: @text; }
QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 4px; top: 2px; padding: 0 4px;
    color: @muted; }
QGroupBox QLabel, QGroupBox QCheckBox, QGroupBox QRadioButton { font-weight: normal; }
QFrame#tarjeta { background: @panel; border: 1px solid @border; border-radius: 5px; }
QLabel#tituloTarjeta { color: @muted; font-weight: 700; font-size: 8pt; letter-spacing: 1px; }
QFrame#tarjetaEje { background: @track; border: none; border-radius: 4px; }
QFrame#pieDialogo { background: @header; border: none; border-top: 1px solid @border; }
QLabel#textoSecundario { color: @muted; }
QFrame#ventanaFlotante { background: @panel; border: 1px solid @border2; border-radius: 6px; }
QWidget#cabeceraFlotante { background: @header; border: none; border-bottom: 1px solid @border;
    border-top-left-radius: 6px; border-top-right-radius: 6px; }
QLabel#tituloFlotante { font-weight: 700; }
QFrame#ventanaFlotante QScrollArea > QWidget > QWidget { background: @panel; }
QWidget#rielLateral { background: @top; }
QToolButton[riel="true"] { color: @topMuted; border: none; border-radius: 0; padding: 7px 2px; font-size: 8pt;
    font-weight: 600; min-width: 62px; }
QToolButton[riel="true"]:hover { background: @topHover; color: @topText; }
QToolButton[riel="true"]:checked { background: @sel; color: #FFFFFF; }
QWidget#barraHerramientas { background: @panel; border-bottom: 1px solid @border; }
QToolButton[menuVista="true"] { border: 1px solid @border2; padding: 4px 10px; }
QWidget#barraVista { background: @header; border-bottom: 1px solid @border; }
QFrame#navegador, QFrame#navegadorPreparar, QFrame#navegadorOperaciones { background: transparent; border: none; }
QWidget#cabeceraNavegador { background: @panel; border: 1px solid @border2; border-left: 2px solid @tabLine; border-radius: 3px; }
QLabel#tituloNavegador { color: @text; font-weight: 600; font-size: 8pt; letter-spacing: 1px; }
QTreeWidget#arbolNavegador { background: transparent; border: none; color: @text; outline: none; }
QTreeWidget#arbolNavegador::item { padding: 2px 4px; border: none; }
QToolButton[ojoNavegador="true"] { border: none; background: transparent; padding: 0; }
QToolButton[ojoNavegador="true"]:hover { background: @selLight; }
QTreeWidget#arbolNavegador::item:hover { background: @selLight; }
QTreeWidget#arbolNavegador::item:selected { background: @selLight; color: @text; }
QWidget#barraVista[flotante="true"] { background: @panel; border: 1px solid @border2; border-radius: 4px; }
QWidget#paginaInicio, QWidget#inicioPrincipal { background: @ground; }
QWidget#lineaTiempo { background: @header; border-top: 1px solid @border; }
QWidget#pasosHost, QScrollArea#pasosLineaTiempo { background: transparent; }
QToolButton[chipPaso="true"] { background: @panel; border: 1px solid @border; border-radius: 0; padding: 4px 8px; color: @text; }
QToolButton[chipPaso="true"]:hover { border-color: @border2; background: @selLight; }
QToolButton[chipPaso="true"]:checked { border: 1px solid @accent; background: @selLight; }
QToolButton[chipPaso="true"][pausa="true"] { background: transparent; border-color: transparent; padding: 4px 4px; }
QToolButton[chipPaso="true"][desactivado="true"] { background: transparent; }
QFrame#separadorPaso { background: @border2; border: none; }
QToolButton[botonLineaTiempo="true"] { border: none; border-radius: 0; padding: 4px; background: transparent; }
QToolButton[botonLineaTiempo="true"]:hover { background: @selLight; }
QPushButton[botonLineaTiempo="true"] { padding: 0; }
QLabel#totalLineaTiempo { color: @text; padding: 0 8px; }
QWidget#detalleSecuencia { background: @ground; border-top: 1px solid @border; }
QToolButton#inicioPestanas { border: none; padding: 4px 8px; background: transparent; }
QToolButton#inicioPestanas:hover { background: @selLight; }
QKeySequenceEdit[atajoRepetido="true"] QLineEdit { border: 1px solid #D9574A; }
QLabel#estadoAtajos[aviso="true"] { color: #D9574A; }
QWidget#inicioLateral { background: @header; border-right: 1px solid @border; }
QLabel#marcaInicio { color: @text; font-weight: 700; letter-spacing: 1px; }
QToolButton[navInicio="true"] { border: none; border-radius: 4px; padding: 6px 8px; text-align: left; color: @text; background: transparent; }
QToolButton[navInicio="true"]:hover { background: @selLight; }
QToolButton[navInicio="true"]:checked { background: @selLight; border-left: 3px solid @tabLine; }
QLabel#seccionInicio { color: @muted; font-weight: 700; letter-spacing: 1px; padding-top: 6px; }
QToolButton[tarjetaRapida="true"], QToolButton[tarjetaReciente="true"] { background: @panel; border: 1px solid @border; border-radius: 6px; padding: 8px; color: @text; }
QToolButton[tarjetaRapida="true"]:hover, QToolButton[tarjetaReciente="true"]:hover { border-color: @sel; background: @selLight; }
QToolButton[tarjetaReciente="true"] { padding: 6px; }
QWidget#segmentoVista { border: 1px solid @border2; border-radius: 4px; background: @input; }
QToolButton[botonVista="true"] { border: none; border-radius: 0; padding: 3px 7px; background: transparent; }
QToolButton[botonVista="true"]:hover { background: @selLight; }
QToolButton[botonVista="true"]:checked { background: @selLight; border-bottom: 2px solid @tabLine; }
QToolButton[herramientaVista="true"] { border: 1px solid transparent; border-radius: 3px; padding: 3px; background: transparent; }
QToolButton[herramientaVista="true"]:hover { background: @selLight; border-color: @border2; }
QToolButton[herramientaVista="true"]:checked { background: @selLight; border-color: @sel; }
QToolButton#masVista { border: none; padding: 2px 8px; font-size: 15px; background: transparent; }
QToolButton#masVista::menu-indicator { image: none; }
QFrame#separadorVista { color: @border2; }
QLabel#coordenadasVista { color: @muted; }
QToolButton::menu-indicator { image: none; width: 0; }
QToolButton#cabeceraSeccion, QToolButton#cabeceraSeccion:checked, QToolButton#cabeceraSeccion:hover {
    background: transparent; color: @text; font-weight: 700; border: none; border-bottom: 1px solid @border;
    border-radius: 0; padding: 7px 2px; text-align: left; }
QWidget#cuerpoFlotante { background: @panel; border-bottom-left-radius: 6px; border-bottom-right-radius: 6px; }
QWidget#columnaMaquinas { background: @panel; border-right: 1px solid @border; }
QFrame#tarjetaMaquina { background: @ground; border: 1px solid @border; border-radius: 5px; }
QFrame#tarjetaMaquina[activa="true"] { border: 2px solid @sel; }
QPlainTextEdit#consola { background: #141517; color: #E6E1D8; border: 1px solid #2C2E33; border-radius: 4px;
    selection-background-color: #B86D36; }
QLineEdit#ordenConsola { background: #141517; color: #EDE8E0; border: 1px solid #2C2E33; border-radius: 6px;
    padding: 5px 8px; }
QPushButton[jog="true"], QToolButton[jog="true"] { background: @panel; color: @accent; border: 1px solid @border2;
    border-radius: 4px; font-size: 9pt; font-weight: 700; padding: 3px; }
QToolButton[jog="true"] { font-size: 7pt; font-weight: 600; padding: 1px 3px; }
QPushButton[jog="true"]:hover, QToolButton[jog="true"]:hover { background: @selLight; border-color: @accent; }
QPushButton[jog="true"]:pressed, QToolButton[jog="true"]:pressed { background: @track; }
QFrame#pildoraVisor { background: @panel; border: 1px solid @border; border-radius: 5px; }
QFrame#notificacion { background: @panel; border: 1px solid @border2; border-radius: 5px; }
QFrame#notificacion QLabel#tituloNotificacion { font-weight: 700; font-size: 8.5pt; }
QFrame#notificacion QLabel#lineaNotificacion { color: @muted; font-size: 8pt; }
QFrame#notificacion QLabel#detalleNotificacion { font-size: 8pt; }
QToolButton#botonNotificaciones { border: none; padding: 0 6px; font-size: 8.5pt; }
QToolButton#botonNotificaciones:hover { background: @selLight; border-radius: 0; }
QDoubleSpinBox[valorDistinto="true"] { color: @accent; font-weight: 700; }
QLabel#etiquetaCampo { color: @muted; }
QFrame#separadorCampos { background: @border; border: none; }
QToolButton#botonMas { color: @muted; border: none; padding: 2px 0; font-weight: 600; }
QToolButton#botonMas:hover { color: @text; background: transparent; }
QToolButton[conmutadorIcono="true"] { border: 1px solid @border2; border-radius: 3px; padding: 3px; background: @input; }
QToolButton[conmutadorIcono="true"]:checked { border-color: @sel; background: @selLight; }
QPushButton[compacto="true"] { padding: 3px 8px; font-size: 8.5pt; min-height: 0; }
QWidget#panelOperacion { background: @panel; border-left: 1px solid @border; }
QLabel#valorGrande { font-size: 13pt; font-weight: 600; }
QLabel#etiquetaEstado { border-radius: 9px; padding: 2px 10px; font-weight: 700; }

QTabWidget::pane { border: 1px solid @border; border-radius: 4px; background: @panel; top: -1px; }
QTabBar { qproperty-drawBase: 0; }
QTabBar::tab { background: transparent; padding: 7px 14px; color: @muted; border: none;
    border-bottom: 2px solid transparent; font-weight: 600; }
QTabBar::tab:selected { color: @primaryText; border-bottom: 2px solid @sel; }
QTabBar::tab:hover { color: @text; }

QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit, QTextEdit {
    background: @input; border: 1px solid @border2; border-radius: 5px; padding: 3px 6px; color: @text;
    selection-background-color: @sel; selection-color: #FFFFFF; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus { border-color: @sel; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color: @disabled; }
QComboBox QAbstractItemView { background: @panel; color: @text; border: 1px solid @border;
    selection-background-color: @selLight; selection-color: @text; }

QTreeView, QTableView, QListView, QTreeWidget, QTableWidget, QListWidget {
    background: @panel; color: @text; border: 1px solid @border; border-radius: 6px;
    alternate-background-color: @alt; selection-background-color: @selLight; selection-color: @text; gridline-color: @border; }
QHeaderView { background: @header; border: none; }
QHeaderView::section { background: @header; border: none; border-bottom: 1px solid @border; padding: 5px 6px;
    color: @muted; font-weight: 600; }
QTableCornerButton::section { background: @header; border: none; }

QScrollArea { border: none; background: transparent; }
QScrollArea > QWidget > QWidget { background: transparent; }
QWidget#barraLateral { background: @ground; }
QToolBar { background: @panel; border: none; border-bottom: 1px solid @border; spacing: 4px; padding: 4px; }
QToolButton { border: 1px solid transparent; border-radius: 0; padding: 4px 10px; color: @text; background: transparent; }
QToolButton:hover { background: @selLight; }
QToolButton:checked { background: @selLight; border-color: @sel; color: @primaryText; font-weight: 600; }
QToolButton[restaurar="true"] { padding: 2px; border-radius: 0; }
QToolButton[rol="primario"] { background: @primary; border: 1px solid @primary; color: #FFFFFF; font-weight: 600; padding: 5px 12px; }
QToolButton[rol="primario"]:hover { background: @primaryHover; border-color: @primaryHover; }
QStatusBar { background: @panel; border-top: 1px solid @border; color: @muted; }
QStatusBar QLabel { color: @muted; }
QDockWidget { color: @text; }
QDockWidget::title { background: @header; padding: 5px 8px; border-bottom: 1px solid @border; }
QSplitter::handle { background: @ground; }
QProgressBar { border: none; background: @track; border-radius: 4px; max-height: 8px; min-height: 8px; text-align: center; color: transparent; }
QProgressBar::chunk { background: @primary; border-radius: 4px; }
QCheckBox::indicator, QTreeView::indicator, QListView::indicator, QTableView::indicator, QGroupBox::indicator {
    width: 13px; height: 13px; border: 1px solid @border2; border-radius: 3px; background: @input; }
QCheckBox::indicator:hover, QTreeView::indicator:hover { border-color: @sel; }
QCheckBox::indicator:checked, QTreeView::indicator:checked, QListView::indicator:checked, QTableView::indicator:checked,
QGroupBox::indicator:checked { background: @sel; border-color: @sel; }
QCheckBox::indicator:disabled { background: @disabledBg; border-color: @border; }
QCheckBox::indicator:checked:disabled { background: @disabled; }
QRadioButton::indicator { width: 13px; height: 13px; border: 1px solid @border2; border-radius: 7px; background: @input; }
QRadioButton::indicator:checked { background: @sel; border: 3px solid @input; outline: none; }
QToolTip { background: @panel; color: @text; border: 1px solid @border; padding: 4px; }
QSlider::groove:horizontal { height: 6px; background: @track; border-radius: 3px; }
QSlider::sub-page:horizontal { background: @primary; border-radius: 3px; }
QSlider::handle:horizontal { background: @panel; border: 2px solid @primary; width: 14px; margin: -6px 0; border-radius: 4px; }
)");
    const std::pair<const char *, const QString *> keys[] = {
        {"@topHover", &c.topHover},   {"@topText", &c.topText},     {"@topMuted", &c.topMuted},
        {"@topButton", &c.topButton}, {"@topBorder", &c.topBorder}, {"@tabLine", &c.tabLine},
        {"@top", &c.top},             {"@ground", &c.ground},       {"@panel", &c.panel},
        {"@header", &c.header},       {"@input", &c.input},         {"@border2", &c.border2},
        {"@border", &c.border},       {"@text", &c.text},           {"@muted", &c.muted},
        {"@disabledBg", &c.disabledBg}, {"@disabled", &c.disabled}, {"@primaryHover", &c.primaryHover},
        {"@primaryText", &c.primaryText}, {"@primary", &c.primary}, {"@selLight", &c.selLight},
        {"@sel", &c.sel},             {"@alt", &c.alt},             {"@track", &c.track},       {"@accent", &c.accent},
    };
    // Las claves largas van antes que sus prefijos (@topHover antes que @top…)
    for (const auto &[k, v] : keys)
        s.replace(QLatin1String(k), *v);
    return s;
}

} // namespace

QColor defaultAccent() { return QColor(0xD9, 0x8A, 0x4A); }

QColor accentBase() { return g_accent.isValid() ? g_accent : defaultAccent(); }

void setAccent(const QColor &c)
{
    g_accent = (c.isValid() && c != defaultAccent()) ? c : QColor();
}

QColor savedAccent()
{
    const QColor c(QSettings().value(QStringLiteral("interfaz/acento")).toString());
    return c.isValid() ? c : defaultAccent();
}

void saveAccent(const QColor &c)
{
    QSettings().setValue(QStringLiteral("interfaz/acento"), c.name(QColor::HexRgb));
}

QList<QPair<QString, QColor>> accentPresets()
{
    return {{QStringLiteral("Cobre"), defaultAccent()},         {QStringLiteral("Ámbar"), QColor(0xE0, 0xA8, 0x30)},
            {QStringLiteral("Verde"), QColor(0x3F, 0xB2, 0x7F)},  {QStringLiteral("Cian"), QColor(0x29, 0xB6, 0xD8)},
            {QStringLiteral("Azul"), QColor(0x4A, 0x8F, 0xE7)},   {QStringLiteral("Violeta"), QColor(0x8E, 0x7C, 0xF0)},
            {QStringLiteral("Rojo"), QColor(0xE0, 0x5A, 0x4F)}};
}

void apply(QApplication &app, Mode m)
{
    g_mode = m;
    const Colors &c = colors();
    // Cambiar de estilo vuelve a preparar todos los widgets: solo la primera vez
    if (!app.style() || app.style()->name().compare(QLatin1String("fusion"), Qt::CaseInsensitive) != 0)
        app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette p;
    p.setColor(QPalette::Window, QColor(c.ground));
    p.setColor(QPalette::WindowText, QColor(c.text));
    p.setColor(QPalette::Base, QColor(c.panel));
    p.setColor(QPalette::AlternateBase, QColor(c.alt));
    p.setColor(QPalette::Text, QColor(c.text));
    p.setColor(QPalette::PlaceholderText, QColor(c.muted));
    p.setColor(QPalette::Button, QColor(c.panel));
    p.setColor(QPalette::ButtonText, QColor(c.text));
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Highlight, QColor(c.sel));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::ToolTipBase, QColor(c.panel));
    p.setColor(QPalette::ToolTipText, QColor(c.text));
    p.setColor(QPalette::Link, QColor(c.sel));
    p.setColor(QPalette::Mid, QColor(c.border2));
    p.setColor(QPalette::Midlight, QColor(c.border));
    p.setColor(QPalette::Dark, QColor(c.border2));
    p.setColor(QPalette::Light, QColor(c.panel));
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, QColor(c.disabled));
    app.setPalette(p);
    app.setStyleSheet(styleSheet(c));
}

Mode current()
{
    return g_mode;
}

Mode saved()
{
    return QSettings().value(QStringLiteral("interfaz/tema"), QStringLiteral("oscuro")).toString() == QLatin1String("claro") ? Mode::Light : Mode::Dark;
}

void save(Mode m)
{
    QSettings().setValue(QStringLiteral("interfaz/tema"), m == Mode::Dark ? QStringLiteral("oscuro") : QStringLiteral("claro"));
}

QColor viewportBackground() { return QColor(colors().viewport); }
QColor primary() { return QColor(colors().primary); }
QColor text() { return QColor(colors().text); }
QColor muted() { return QColor(colors().muted); }
QColor panel() { return QColor(colors().panel); }
QColor border() { return QColor(colors().border); }
QColor track() { return QColor(colors().track); }
QColor accent() { return QColor(colors().accent); }

void setRole(QWidget *b, Role r)
{
    const char *v = r == Role::Primary ? "primario" : r == Role::TopBar ? "barra" : r == Role::Danger ? "peligro" : "";
    b->setProperty("rol", QString::fromLatin1(v));
    b->style()->unpolish(b);
    b->style()->polish(b);
}

void markExpert(QWidget *w)
{
    w->setProperty("soloExperto", true);
}

bool isExpertOnly(const QWidget *w)
{
    return w->property("soloExperto").toBool();
}

void applyExpertMode(QWidget *root, bool expert)
{
    for (QWidget *w : root->findChildren<QWidget *>())
        if (isExpertOnly(w))
            w->setVisible(expert);
}

} // namespace adza::app::theme
