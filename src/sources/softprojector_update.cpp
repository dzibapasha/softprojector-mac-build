// "Check for updates" in the Help menu, and a quiet check some time after the start.

#include "../headers/softprojector.hpp"
#include "../headers/updater.hpp"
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

    // A newer build: the menu item says so (no window pops up, the service is not disturbed).
    connect(updater, &SpUpdater::updateAvailable, this, [this](int) { retranslateUpdater(); });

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
}

void SoftProjector::retranslateUpdater()
{
    if (!updateAction || !updater)
        return;
    const QString lang = remoteLang();
    updater->setLang(lang);
    if (updater->latestBuild() > SpUpdater::currentBuild() && updater->latestBuild() > SpUpdater::skippedBuild())
        updateAction->setText(remoteText(lang, "Install update (build %1)...",
                                         "Установить обновление (сборка %1)...",
                                         "Встановити оновлення (збірка %1)...").arg(updater->latestBuild()));
    else
        updateAction->setText(remoteText(lang, "Check for updates...",
                                         "Проверить обновления...",
                                         "Перевірити оновлення..."));
}
