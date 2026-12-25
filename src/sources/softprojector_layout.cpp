// The program opens exactly as it was left: window size and place, the dividers between the
// panels (service program | tabs | what is on the screen, the Bible lists and the history below,
// the song list and the preview, ...), docked panels and the open tab.
//
// The original program kept only some dividers, in its database, and only when it closed
// normally; the window size was not kept at all. Now everything is written to the program's
// own settings a moment after each change (and again when it quits), so even after a crash,
// an update or switching the computer off the layout comes back.

#include "../headers/softprojector.hpp"
#include "../headers/remoteserver.hpp"
#include "ui_softprojector.h"

#include <QActionGroup>
#include <QCoreApplication>
#include <QMenu>
#include <QMessageBox>
#include <QEvent>
#include <QSettings>
#include <QSplitter>
#include <QTimer>

namespace {
class LayoutWatcher : public QObject
{
public:
    explicit LayoutWatcher(QTimer *t, QObject *parent) : QObject(parent), m_timer(t) {}
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Move || e->type() == QEvent::Resize || e->type() == QEvent::WindowStateChange)
            m_timer->start();
        return QObject::eventFilter(o, e);
    }
private:
    QTimer *m_timer;
};

const char *kGroup = "Layout";
const int kLayoutVersion = 1;
}

// "SoftProjector/splitter", "SongWidget/splitter", ...: the panel's own name and the names above it
QString SoftProjector::layoutKey(const QObject *o) const
{
    QStringList parts;
    for (const QObject *p = o; p && p != this; p = p->parent())
        if (!p->objectName().isEmpty() && !p->objectName().startsWith(QLatin1String("qt_")))
            parts.prepend(p->objectName());
    return parts.join(QLatin1Char('/'));
}

QList<QSplitter*> SoftProjector::layoutSplitters() const
{
    QList<QSplitter*> list;
    const QList<QSplitter*> all = findChildren<QSplitter*>();
    for (QSplitter *s : all)
        if (s->objectName() != QLatin1String("results_splitter"))   // the Bible keeps two states of its own
            list << s;
    return list;
}

void SoftProjector::setupLayoutMemory()
{
    layoutSaveTimer = new QTimer(this);
    layoutSaveTimer->setSingleShot(true);
    layoutSaveTimer->setInterval(1500);
    connect(layoutSaveTimer, &QTimer::timeout, this, &SoftProjector::saveLayout);

    QSettings st(QStringLiteral("SoftProjector"), QStringLiteral("Layout"));
    st.beginGroup(QLatin1String(kGroup));
    const bool have = st.value(QStringLiteral("version")).toInt() == kLayoutVersion;
    if (have)
    {
        // size and place first, before the window appears (Qt moves it back onto a screen
        // if the monitor it was on is gone)
        const QByteArray geo = st.value(QStringLiteral("window")).toByteArray();
        if (!geo.isEmpty())
            restoreGeometry(geo);
    }
    st.endGroup();

    // the dividers once the window has its final size
    QTimer::singleShot(0, this, [this, have]() {
        if (have)
            restoreLayout();
        const QList<QSplitter*> all = findChildren<QSplitter*>();
        for (QSplitter *s : all)
            connect(s, &QSplitter::splitterMoved, layoutSaveTimer, [this]() { layoutSaveTimer->start(); });
        installEventFilter(new LayoutWatcher(layoutSaveTimer, this));
        connect(ui->projectTab, &QTabWidget::currentChanged, layoutSaveTimer, [this]() { layoutSaveTimer->start(); });
        layoutReady = true;
    });
    connect(qApp, &QCoreApplication::aboutToQuit, this, &SoftProjector::saveLayout);
}

void SoftProjector::restoreLayout()
{
    QSettings st(QStringLiteral("SoftProjector"), QStringLiteral("Layout"));
    st.beginGroup(QLatin1String(kGroup));
    const QByteArray state = st.value(QStringLiteral("docks")).toByteArray();
    if (!state.isEmpty())
        restoreState(state, kLayoutVersion);
    for (QSplitter *s : layoutSplitters())
    {
        const QByteArray v = st.value(QStringLiteral("split/") + layoutKey(s)).toByteArray();
        if (!v.isEmpty())
            s->restoreState(v);
    }
    QByteArray hidden = st.value(QStringLiteral("bibleSplit")).toByteArray();
    QByteArray shown = st.value(QStringLiteral("bibleSplitResults")).toByteArray();
    if (!hidden.isEmpty())
        bibleWidget->setHiddenSplitterState(hidden);
    if (!shown.isEmpty())
        bibleWidget->setShownSplitterState(shown);
    const int tab = st.value(QStringLiteral("tab"), -1).toInt();
    if (tab >= 0 && tab < ui->projectTab->count())
        ui->projectTab->setCurrentIndex(tab);
    st.endGroup();
}

void SoftProjector::saveLayout()
{
    if (!layoutReady)
        return;      // not before the saved layout was put back
    QSettings st(QStringLiteral("SoftProjector"), QStringLiteral("Layout"));
    st.beginGroup(QLatin1String(kGroup));
    st.setValue(QStringLiteral("version"), kLayoutVersion);
    st.setValue(QStringLiteral("window"), saveGeometry());
    st.setValue(QStringLiteral("docks"), saveState(kLayoutVersion));
    for (QSplitter *s : layoutSplitters())
        st.setValue(QStringLiteral("split/") + layoutKey(s), s->saveState());
    st.setValue(QStringLiteral("bibleSplit"), bibleWidget->getHiddenSplitterState());
    st.setValue(QStringLiteral("bibleSplitResults"), bibleWidget->getShownSplitterState());
    st.setValue(QStringLiteral("tab"), ui->projectTab->currentIndex());
    st.endGroup();
    st.sync();
}

// ---------------------------------------------------------------------------
// Display Screen > Drawing mode (read at start in main.cpp)
// ---------------------------------------------------------------------------

void SoftProjector::setupDrawingMenu()
{
    drawingMenu = new QMenu(this);
    ui->menuDisplay_Screen->addSeparator();
    ui->menuDisplay_Screen->addMenu(drawingMenu);
    QActionGroup *group = new QActionGroup(this);
    const QString cur = QSettings(QStringLiteral("SoftProjector"), QStringLiteral("Display"))
                            .value(QStringLiteral("drawing"), QStringLiteral("opengl")).toString();
    for (const char *mode : { "opengl", "metal", "software" })
    {
        QAction *a = drawingMenu->addAction(QString());
        a->setCheckable(true);
        a->setData(QString::fromLatin1(mode));
        a->setChecked(cur == QLatin1String(mode));
        group->addAction(a);
        drawingActions << a;
        connect(a, &QAction::triggered, this, [this, a]() {
            QSettings(QStringLiteral("SoftProjector"), QStringLiteral("Display")).setValue(QStringLiteral("drawing"), a->data());
            const QString lang = remoteLang();
            QMessageBox::information(this, drawingMenu->title(),
                remoteText(lang, "The new drawing mode is used after the program is restarted.",
                           "Новый режим отрисовки начнёт работать после перезапуска программы.",
                           "Новий режим малювання запрацює після перезапуску програми."));
        });
    }
    retranslateDrawingMenu();
}

void SoftProjector::retranslateDrawingMenu()
{
    if (!drawingMenu)
        return;
    const QString lang = remoteLang();
    drawingMenu->setTitle(remoteText(lang, "Drawing mode", "Режим отрисовки экрана", "Режим малювання екрана"));
    for (QAction *a : std::as_const(drawingActions))
    {
        const QString m = a->data().toString();
        if (m == QLatin1String("opengl"))
            a->setText(remoteText(lang, "Compatible (OpenGL), recommended", "Совместимый (OpenGL), рекомендуется", "Сумісний (OpenGL), рекомендовано"));
        else if (m == QLatin1String("metal"))
            a->setText(remoteText(lang, "Metal (Qt 6 default)", "Metal (как было в сборках до 37)", "Metal (як було у збірках до 37)"));
        else
            a->setText(remoteText(lang, "Simple (no graphics card)", "Простой (без видеокарты)", "Простий (без відеокарти)"));
    }
}
