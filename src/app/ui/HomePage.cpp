// SPDX-License-Identifier: MIT
#include "HomePage.h"

#include "Icons.h"
#include "Theme.h"
#include "services/RecentProjects.h"

#include <QDateTime>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

namespace adza::app {

namespace {
QLabel *sectionLabel(const QString &t)
{
    auto *l = new QLabel(t);
    l->setObjectName(QStringLiteral("seccionInicio"));
    return l;
}

/// Miniatura de un proyecto, o una placa dibujada si aún no tiene.
QPixmap cardImage(const QString &path, const QSize &size)
{
    QImage img = recent::thumbnail(path);
    QPixmap pm(size);
    pm.fill(theme::viewportBackground());
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    if (!img.isNull()) {
        const QImage s = img.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.drawImage(QPoint((size.width() - s.width()) / 2, (size.height() - s.height()) / 2), s);
    } else {
        // Fondo punteado y una placa genérica
        const bool dark = theme::viewportBackground().lightness() < 128;
        p.setPen(Qt::NoPen);
        p.setBrush(dark ? QColor(255, 255, 255, 40) : QColor(0, 0, 0, 40));
        for (int y = 8; y < size.height(); y += 14)
            for (int x = 8; x < size.width(); x += 14)
                p.drawRect(x, y, 1, 1);
        const QRectF b(size.width() * 0.22, size.height() * 0.24, size.width() * 0.56, size.height() * 0.52);
        p.setBrush(QColor(40, 90, 60, 220));
        p.setPen(QPen(theme::accent(), 1.5));
        p.drawRoundedRect(b, 4, 4);
        p.setPen(QPen(theme::accent(), 2));
        p.drawLine(QPointF(b.left() + 14, b.center().y()), QPointF(b.right() - 14, b.center().y()));
    }
    return pm;
}
} // namespace

HomePage::HomePage(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("paginaInicio"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);

    // --- Lateral: navegación ---------------------------------------------------
    auto *side = new QWidget;
    side->setObjectName(QStringLiteral("inicioLateral"));
    side->setAttribute(Qt::WA_StyledBackground, true);
    side->setFixedWidth(200);
    auto *sv = new QVBoxLayout(side);
    sv->setContentsMargins(12, 16, 12, 12);
    sv->setSpacing(2);
    auto *brand = new QLabel(QStringLiteral("ADZA <span style='font-weight:400'>PCB STUDIO</span>"));
    brand->setObjectName(QStringLiteral("marcaInicio"));
    brand->setTextFormat(Qt::RichText);
    sv->addWidget(brand);
    sv->addSpacing(14);
    auto nav = [sv](const QString &id, const QString &icon, const QString &text, const QString &tip) {
        auto *b = new QToolButton;
        b->setObjectName(id);
        b->setProperty("navInicio", true);
        b->setIcon(icons::icon(icon));
        b->setText(text);
        b->setToolTip(tip);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setAutoRaise(true);
        sv->addWidget(b);
        return b;
    };
    auto *home = nav(QStringLiteral("navInicio"), QStringLiteral("home"), QStringLiteral("Inicio"), QStringLiteral("Inicio (Alt+Inicio)"));
    home->setCheckable(true);
    home->setChecked(true);
    auto *tools = nav(QStringLiteral("navHerramientas"), QStringLiteral("tool"), QStringLiteral("Herramientas"),
                      QStringLiteral("Biblioteca de herramientas (T)"));
    auto *machines = nav(QStringLiteral("navMaquinas"), QStringLiteral("machine"), QStringLiteral("Máquinas"),
                         QStringLiteral("Perfiles de máquina"));
    connect(tools, &QToolButton::clicked, this, &HomePage::toolsRequested);
    connect(machines, &QToolButton::clicked, this, &HomePage::machinesRequested);
    sv->addStretch(1);
    auto *ver = new QLabel(QStringLiteral("v" ADZA_VERSION));
    ver->setObjectName(QStringLiteral("textoSecundario"));
    sv->addWidget(ver);
    h->addWidget(side);

    // --- Principal ---------------------------------------------------------------
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *main = new QWidget;
    main->setObjectName(QStringLiteral("inicioPrincipal"));
    auto *mv = new QVBoxLayout(main);
    mv->setContentsMargins(28, 20, 28, 20);
    mv->setSpacing(10);
    auto *top = new QHBoxLayout;
    search_ = new QLineEdit;
    search_->setObjectName(QStringLiteral("buscarProyectos"));
    search_->setPlaceholderText(QStringLiteral("Buscar proyectos"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    search_->setMaximumWidth(360);
    connect(search_, &QLineEdit::textChanged, this, [this] { rebuildRecents(); });
    top->addWidget(search_, 1);
    top->addStretch(1);
    auto *open = new QPushButton(icons::icon(QStringLiteral("folder")), QStringLiteral("Abrir…"));
    open->setObjectName(QStringLiteral("inicioAbrir"));
    open->setToolTip(QStringLiteral("Abrir proyecto (Ctrl+O)"));
    connect(open, &QPushButton::clicked, this, &HomePage::browseRequested);
    auto *nw = new QPushButton(icons::icon(QStringLiteral("plus"), Qt::white), QStringLiteral("Nuevo"));
    nw->setObjectName(QStringLiteral("inicioNuevo"));
    nw->setToolTip(QStringLiteral("Nuevo PCB desde archivos de fabricación (Ctrl+N)"));
    theme::setRole(nw, theme::Role::Primary);
    connect(nw, &QPushButton::clicked, this, [this] { emit createRequested(QStringLiteral("gerber")); });
    top->addWidget(open);
    top->addWidget(nw);
    mv->addLayout(top);
    mv->addSpacing(10);

    mv->addWidget(sectionLabel(QStringLiteral("NUEVO")));
    auto *quick = new QHBoxLayout;
    quick->setSpacing(10);
    const struct { const char *kind, *icon, *text, *tip; } kinds[] = {
        {"gerber", "nuevo_gerber", "PCB desde Gerber", "Archivos Gerber y de taladros (Ctrl+I)"},
        {"zip", "nuevo_zip", "ZIP de fabricación", "Todo el ZIP de salidas del CAM"},
        {"gcode", "nuevo_gcode", "Programa G-code", "Enviar un G-code existente (modo Sender)"},
        {"vacio", "nuevo_vacio", "Proyecto vacío", "Empezar sin archivos"},
    };
    for (const auto &k : kinds) {
        auto *b = new QToolButton;
        b->setObjectName(QStringLiteral("nuevo_") + QString::fromLatin1(k.kind));
        b->setProperty("tarjetaRapida", true);
        b->setIcon(icons::icon(QString::fromLatin1(k.icon)));
        b->setIconSize(QSize(34, 34));
        b->setText(QString::fromUtf8(k.text));
        b->setToolTip(QString::fromUtf8(k.tip));
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setFixedSize(150, 104);
        const QString kind = QString::fromLatin1(k.kind);
        connect(b, &QToolButton::clicked, this, [this, kind] { emit createRequested(kind); });
        quick->addWidget(b);
    }
    quick->addStretch(1);
    mv->addLayout(quick);
    mv->addSpacing(12);

    mv->addWidget(sectionLabel(QStringLiteral("RECIENTES")));
    recentHost_ = new QWidget;
    recentGrid_ = new QGridLayout(recentHost_);
    recentGrid_->setContentsMargins(0, 0, 0, 0);
    recentGrid_->setSpacing(14);
    recentGrid_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    mv->addWidget(recentHost_);
    empty_ = new QLabel(QStringLiteral("Aún no hay proyectos recientes: los que abra o guarde aparecerán aquí."));
    empty_->setObjectName(QStringLiteral("textoSecundario"));
    mv->addWidget(empty_);
    mv->addStretch(1);
    scroll->setWidget(main);
    h->addWidget(scroll, 1);
    refresh();
}

void HomePage::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    refresh();
}

int HomePage::columns() const
{
    return std::max(1, (width() - 260) / 230);
}

void HomePage::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    if (columns() != lastColumns_) {
        lastColumns_ = columns();
        rebuildRecents();
    }
}

void HomePage::refresh()
{
    rebuildRecents();
}

int HomePage::visibleRecentCount() const
{
    return static_cast<int>(recentCards_.size());
}

void HomePage::rebuildRecents()
{
    for (auto *c : recentCards_) {
        recentGrid_->removeWidget(c);
        c->hide();
        c->deleteLater();
    }
    recentCards_.clear();
    const QString filter = search_->text().trimmed();
    const QStringList paths = recent::list();
    int n = 0;
    for (const QString &p : paths) {
        const QFileInfo fi(p);
        if (!filter.isEmpty() && !fi.fileName().contains(filter, Qt::CaseInsensitive))
            continue;
        auto *b = new QToolButton;
        b->setObjectName(QStringLiteral("reciente_%1").arg(n));
        b->setProperty("tarjetaReciente", true);
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        const QSize img(200, 125);
        b->setIcon(QIcon(cardImage(p, img)));
        b->setIconSize(img);
        const QString when = QLocale().toString(fi.lastModified(), QStringLiteral("d MMM yyyy · HH:mm"));
        b->setText(fi.completeBaseName() + QLatin1Char('\n') + when);
        b->setToolTip(p);
        b->setFixedSize(216, 178);
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(b, &QToolButton::clicked, this, [this, p] { emit openRequested(p); });
        connect(b, &QWidget::customContextMenuRequested, this, [this, b, p](const QPoint &pos) {
            QMenu m;
            m.addAction(icons::icon(QStringLiteral("folder")), QStringLiteral("Abrir"), this, [this, p] { emit openRequested(p); });
            m.addAction(icons::icon(QStringLiteral("x")), QStringLiteral("Quitar de la lista"), this, [this, p] {
                recent::remove(p);
                rebuildRecents();
            });
            m.exec(b->mapToGlobal(pos));
        });
        const int cols = columns();
        recentGrid_->addWidget(b, n / cols, n % cols);
        recentCards_ << b;
        ++n;
    }
    empty_->setVisible(n == 0);
    if (n == 0 && !filter.isEmpty())
        empty_->setText(QStringLiteral("Ningún proyecto reciente contiene «%1».").arg(filter));
    else
        empty_->setText(QStringLiteral("Aún no hay proyectos recientes: los que abra o guarde aparecerán aquí."));
}

} // namespace adza::app
