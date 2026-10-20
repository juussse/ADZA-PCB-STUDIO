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

Colors light()
{
    Colors c;
    c.top = "#0F1B33";
    c.topHover = "#1C2E52";
    c.topText = "#FFFFFF";
    c.topMuted = "#A9B6CC";
    c.topButton = "#1C2E52";
    c.topBorder = "#2E436B";
    c.tabLine = "#7FA6E6";
    c.ground = "#EEF2F7";
    c.panel = "#FFFFFF";
    c.header = "#F4F6FA";
    c.input = "#F8FAFC";
    c.border = "#D5DCE7";
    c.border2 = "#C3CDDC";
    c.text = "#14203A";
    c.muted = "#56637A";
    c.disabled = "#9AA5B8";
    c.disabledBg = "#F1F3F7";
    c.primary = "#1F3864";
    c.primaryHover = "#2A4A80";
    c.primaryText = "#1F3864";
    c.selLight = "#E1E9F6";
    c.sel = "#3A64A8";
    c.alt = "#F7F9FC";
    c.track = "#DFE5EF";
    c.accent = "#1F6FD1";
    c.viewport = "#0E1A2F";
    return c;
}

Colors dark()
{
    Colors c;
    c.top = "#070E1B";
    c.topHover = "#14233F";
    c.topText = "#FFFFFF";
    c.topMuted = "#8D9BB4";
    c.topButton = "#14233F";
    c.topBorder = "#25395E";
    c.tabLine = "#7FA6E6";
    c.ground = "#0B1424";
    c.panel = "#121F36";
    c.header = "#172742";
    c.input = "#0D182B";
    c.border = "#22355A";
    c.border2 = "#2D4470";
    c.text = "#E2E8F2";
    c.muted = "#93A1B8";
    c.disabled = "#5D6C86";
    c.disabledBg = "#101B2F";
    c.primary = "#3A64A8";
    c.primaryHover = "#4A78C2";
    c.primaryText = "#A9C4F0";
    c.selLight = "#1E3358";
    c.sel = "#3A64A8";
    c.alt = "#14223B";
    c.track = "#22355A";
    c.accent = "#7FA6E6";
    c.viewport = "#09111F";
    return c;
}

Mode g_mode = Mode::Light;

const Colors &colors()
{
    static const Colors l = light(), d = dark();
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
QLabel#nombreAplicacion { color: @topText; font-weight: 700; font-size: 11pt; padding: 0 18px 0 6px; }
QLabel#nombreProyecto { color: @topMuted; padding: 0 10px; }
QPushButton[pestana="true"] { background: transparent; color: @topMuted; border: none; border-bottom: 3px solid transparent;
    border-radius: 0; padding: 0 18px; min-height: 44px; font-weight: 600; }
QPushButton[pestana="true"]:hover { color: @topText; }
QPushButton[pestana="true"]:checked { color: @topText; border-bottom: 3px solid @tabLine; background: transparent; }
QPushButton[rol="barra"] { background: @topButton; color: @topText; border: 1px solid @topBorder; }
QPushButton[rol="barra"]:hover { background: @topHover; border-color: @tabLine; }
QPushButton[rol="barra"]:checked { background: @topText; color: @top; border-color: @topText; }
QPushButton[rol="barra"]:disabled { color: @topMuted; background: @top; }
QToolButton#recuperarMapas { background: transparent; border: 1px solid transparent; border-radius: 6px; padding: 4px; }
QToolButton#recuperarMapas:hover { background: @topHover; border-color: @topBorder; }
QToolButton#recuperarMapas::menu-indicator { image: none; width: 0; }

QPushButton { background: @panel; border: 1px solid @border2; border-radius: 6px; padding: 6px 14px; color: @text; }
QPushButton:hover { border-color: @sel; }
QPushButton:pressed { background: @selLight; }
QPushButton:checked { background: @selLight; border-color: @primary; color: @primaryText; font-weight: 600; }
QPushButton:disabled { color: @disabled; background: @disabledBg; border-color: @border; }
QPushButton[rol="primario"] { background: @primary; border-color: @primary; color: #FFFFFF; font-weight: 600; }
QPushButton[rol="primario"]:hover { background: @primaryHover; border-color: @primaryHover; }
QPushButton[rol="primario"]:disabled { background: @disabled; border-color: @disabled; color: @disabledBg; }
QPushButton[rol="peligro"] { color: #C0392B; border-color: #E2B4B0; }
QPushButton[rol="peligro"]:disabled { color: @disabled; border-color: @border; }

QGroupBox { background: @panel; border: 1px solid @border; border-radius: 8px; margin-top: 22px;
    padding: 12px 10px 10px 10px; font-weight: 600; color: @text; }
QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 4px; top: 2px; padding: 0 4px;
    color: @muted; }
QGroupBox QLabel, QGroupBox QCheckBox, QGroupBox QRadioButton { font-weight: normal; }
QFrame#tarjeta { background: @panel; border: 1px solid @border; border-radius: 10px; }
QLabel#tituloTarjeta { color: @muted; font-weight: 700; font-size: 8pt; letter-spacing: 1px; }
QFrame#tarjetaEje { background: @track; border: none; border-radius: 8px; }
QFrame#pieDialogo { background: @header; border: none; border-top: 1px solid @border; }
QLabel#textoSecundario { color: @muted; }
QFrame#ventanaFlotante { background: @panel; border: 1px solid @border2; border-radius: 12px; }
QWidget#cabeceraFlotante { background: @header; border: none; border-bottom: 1px solid @border;
    border-top-left-radius: 12px; border-top-right-radius: 12px; }
QLabel#tituloFlotante { font-weight: 700; }
QFrame#ventanaFlotante QScrollArea > QWidget > QWidget { background: @panel; }
QWidget#rielLateral { background: #16274A; }
QToolButton[riel="true"] { color: @topMuted; border: none; border-radius: 8px; padding: 7px 2px; font-size: 8pt;
    font-weight: 600; min-width: 62px; }
QToolButton[riel="true"]:hover { background: @topHover; color: @topText; }
QToolButton[riel="true"]:checked { background: @sel; color: #FFFFFF; }
QWidget#barraHerramientas { background: @panel; border-bottom: 1px solid @border; }
QToolButton[menuVista="true"] { border: 1px solid @border2; padding: 4px 10px; }
QToolButton::menu-indicator { image: none; width: 0; }
QToolButton#cabeceraSeccion, QToolButton#cabeceraSeccion:checked, QToolButton#cabeceraSeccion:hover {
    background: transparent; color: @text; font-weight: 700; border: none; border-bottom: 1px solid @border;
    border-radius: 0; padding: 7px 2px; text-align: left; }
QWidget#cuerpoFlotante { background: @panel; border-bottom-left-radius: 12px; border-bottom-right-radius: 12px; }
QWidget#columnaMaquinas { background: @panel; border-right: 1px solid @border; }
QFrame#tarjetaMaquina { background: @ground; border: 1px solid @border; border-radius: 10px; }
QFrame#tarjetaMaquina[activa="true"] { border: 2px solid @sel; }
QPlainTextEdit#consola { background: #0B1424; color: #CFE3FF; border: 1px solid #1C2E4F; border-radius: 8px;
    selection-background-color: #3A64A8; }
QLineEdit#ordenConsola { background: #0B1424; color: #E6EEF9; border: 1px solid #1C2E4F; border-radius: 6px;
    padding: 5px 8px; }
QPushButton[jog="true"], QToolButton[jog="true"] { background: @panel; color: @accent; border: 1px solid @border2;
    border-radius: 8px; font-size: 9pt; font-weight: 700; padding: 3px; }
QToolButton[jog="true"] { font-size: 7pt; font-weight: 600; padding: 1px 3px; }
QPushButton[jog="true"]:hover, QToolButton[jog="true"]:hover { background: @selLight; border-color: @accent; }
QPushButton[jog="true"]:pressed, QToolButton[jog="true"]:pressed { background: @track; }
QFrame#pildoraVisor { background: @panel; border: 1px solid @border; border-radius: 10px; }
QFrame#notificacion { background: @panel; border: 1px solid @border2; border-radius: 5px; }
QFrame#notificacion QLabel#tituloNotificacion { font-weight: 700; font-size: 8.5pt; }
QFrame#notificacion QLabel#lineaNotificacion { color: @muted; font-size: 8pt; }
QFrame#notificacion QLabel#detalleNotificacion { font-size: 8pt; }
QToolButton#botonNotificaciones { border: none; padding: 0 6px; font-size: 8.5pt; }
QToolButton#botonNotificaciones:hover { background: @selLight; border-radius: 4px; }
QDoubleSpinBox[valorDistinto="true"] { color: #D9901A; font-weight: 700; }
QPushButton[compacto="true"] { padding: 3px 8px; font-size: 8.5pt; min-height: 0; }
QWidget#panelOperacion { background: @panel; border-left: 1px solid @border; }
QLabel#valorGrande { font-size: 13pt; font-weight: 600; }
QLabel#etiquetaEstado { border-radius: 9px; padding: 2px 10px; font-weight: 700; }

QTabWidget::pane { border: 1px solid @border; border-radius: 8px; background: @panel; top: -1px; }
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
QToolButton { border: 1px solid transparent; border-radius: 5px; padding: 4px 10px; color: @text; background: transparent; }
QToolButton:hover { background: @selLight; }
QToolButton:checked { background: @selLight; border-color: @sel; color: @primaryText; font-weight: 600; }
QToolButton[restaurar="true"] { padding: 2px; border-radius: 4px; }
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
QSlider::handle:horizontal { background: @panel; border: 2px solid @primary; width: 14px; margin: -6px 0; border-radius: 8px; }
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
    return QSettings().value(QStringLiteral("interfaz/tema")).toString() == QLatin1String("oscuro") ? Mode::Dark : Mode::Light;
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
