// "Check for updates" in the Help menu, and a quiet check some time after the start.

#include "../headers/softprojector.hpp"
#include "../headers/updater.hpp"
#include <QPushButton>
#include <QStatusBar>
#include "../headers/remoteserver.hpp"
#include "ui_softprojector.h"

#include <QAction>
#include <QMenu>
#include <QStatusBar>
#include <QTimer>
#include <cstdio>

void SoftProjector::setupUpdater()
{
    updater = new SpUpdater(this, this);
    updater->setLang(remoteLang());

    updateAction = ui->menuHelp->addAction(QString());
    updateAction->setMenuRole(QAction::NoRole);
    connect(updateAction, &QAction::triggered, this, [this]() {
        updater->setLang(remoteLang());
        updater->check(true);
    });

    // A newer build: a bright button in the status bar says so, and when nothing is on the
    // projector the "What's new" window opens by itself once. During a service (something on
    // the screen) no window pops up: only the button shows.
    updateNotice = new QPushButton(this);
    updateNotice->setFlat(true);
    updateNotice->setCursor(Qt::PointingHandCursor);
    updateNotice->setStyleSheet(QStringLiteral("QPushButton { color: #1f7a1f; font-weight: bold; padding: 0 8px; }"));
    updateNotice->hide();
    statusBar()->addPermanentWidget(updateNotice);
    connect(updateNotice, &QPushButton::clicked, this, [this]() {
        updater->setLang(remoteLang());
        updater->check(true);
    });
    connect(updater, &SpUpdater::updateAvailable, this, [this](int latest) {
        retranslateUpdater();
        const bool newer = latest > SpUpdater::currentBuild() && latest > SpUpdater::skippedBuild();
        const bool screenIdle = !showing || ui->listShow->count() == 0;
        if (updater->windowRunning())
            updateOffered = latest;   // shown to the user just now: do not open it again by itself
        // updater->windowRunning(): the user opened the window himself (button or menu), so no second one
        if (newer && screenIdle && updateOffered != latest && !updater->windowRunning()
            && !qEnvironmentVariableIsSet("SOFTPROJECTOR_UPDATE_TEST"))
        {
            updateOffered = latest;
            QTimer::singleShot(0, this, [this]() { updater->setLang(remoteLang()); updater->check(true); });
        }
    });

    // Used by the build server to test the connection to GitHub: prints the result and quits.
    if (qEnvironmentVariableIsSet("SOFTPROJECTOR_UPDATE_TEST"))
    {
        connect(updater, &SpUpdater::checked, this, [](bool ok, int latest, const QString &url) {
            std::fprintf(stderr, "UPDATE CHECK: ok=%d current=%d latest=%d asset=%s\n",
                         ok ? 1 : 0, SpUpdater::currentBuild(), latest, url.toUtf8().constData());
            std::fflush(stderr);
            QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        });
        QTimer::singleShot(500, this, [this]() { updater->check(false); });
        return;
    }

    QTimer::singleShot(20000, this, [this]() { updater->check(false); });
    // the program can stay open for days: look again every 4 hours
    QTimer *again = new QTimer(this);
    again->setInterval(4 * 3600 * 1000);
    connect(again, &QTimer::timeout, this, [this]() { updater->check(false); });
    again->start();
}

void SoftProjector::retranslateUpdater()
{
    if (!updateAction || !updater)
        return;
    const QString lang = remoteLang();
    updater->setLang(lang);
    if (updateNotice)
    {
        const bool newer = updater->latestBuild() > SpUpdater::currentBuild() && updater->latestBuild() > SpUpdater::skippedBuild();
        updateNotice->setVisible(newer);
        if (newer)
            updateNotice->setText(remoteText(lang, "🔔 Update available (build %1): install",
                                             "🔔 Есть обновление (сборка %1): установить",
                                             "🔔 Є оновлення (збірка %1): встановити").arg(updater->latestBuild()));
    }
    if (updater->latestBuild() > SpUpdater::currentBuild() && updater->latestBuild() > SpUpdater::skippedBuild())
        updateAction->setText(remoteText(lang, "Install update (build %1)...",
                                         "Установить обновление (сборка %1)...",
                                         "Встановити оновлення (збірка %1)...").arg(updater->latestBuild()));
    else
        updateAction->setText(remoteText(lang, "Check for updates...",
                                         "Проверить обновления...",
                                         "Перевірити оновлення..."));
}
