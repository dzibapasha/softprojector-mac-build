// One-click update (see updater.hpp).

#include "../headers/updater.hpp"
#include "../headers/buildinfo.h"
#include "../headers/remoteserver.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QTimer>
#include <QWidget>

SpUpdater::SpUpdater(QWidget *window, QObject *parent)
    : QObject(parent), m_window(window), m_net(new QNetworkAccessManager(this))
{
}

int SpUpdater::currentBuild()
{
    return SP_BUILD_NUMBER;
}

QString SpUpdater::t(const char *en, const char *ru, const char *ua) const
{
    return remoteText(m_lang, en, ru, ua);
}

void SpUpdater::check(bool interactive)
{
    if (m_busy)
        return;
    m_busy = true;

    QNetworkRequest req(QUrl(QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(QLatin1String(SP_UPDATE_REPO))));
    req.setRawHeader("User-Agent", "SoftProjector-Updater");
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net->get(req);

    connect(reply, &QNetworkReply::finished, this, [this, reply, interactive]() {
        reply->deleteLater();
        m_busy = false;

        bool ok = false;
        if (reply->error() == QNetworkReply::NoError)
        {
            const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
            const QString tag = o.value(QStringLiteral("tag_name")).toString();   // "build-12"
            const int build = tag.section(QLatin1Char('-'), -1).toInt();
            QUrl asset;
            const QJsonArray assets = o.value(QStringLiteral("assets")).toArray();
            for (const QJsonValue &v : assets)
            {
                const QJsonObject a = v.toObject();
                const QString name = a.value(QStringLiteral("name")).toString();
                if (name.endsWith(QLatin1String(".zip")) && name.contains(QLatin1String("SoftProjector")))
                {
                    asset = QUrl(a.value(QStringLiteral("browser_download_url")).toString());
                    break;
                }
            }
            if (build > 0 && asset.isValid())
            {
                ok = true;
                m_latest = build;
                m_asset = asset;
            }
        }
        emit checked(ok, m_latest, m_asset.toString());

        if (!ok)
        {
            if (interactive)
                QMessageBox::warning(m_window, t("Updates", "Обновления", "Оновлення"),
                    t("Could not check for updates. Check the internet connection and try again.",
                      "Не удалось проверить обновления. Проверьте подключение к интернету и попробуйте ещё раз.",
                      "Не вдалося перевірити оновлення. Перевірте підключення до інтернету та спробуйте ще раз."));
            return;
        }

        if (m_latest <= currentBuild())
        {
            if (interactive)
                QMessageBox::information(m_window, t("Updates", "Обновления", "Оновлення"),
                    t("You have the newest version (build %1).",
                      "У вас самая новая версия (сборка %1).",
                      "У вас найновіша версія (збірка %1).").arg(currentBuild()));
            return;
        }

        emit updateAvailable(m_latest);
        if (!interactive)
            return;

        QMessageBox box(m_window);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(t("Updates", "Обновления", "Оновлення"));
        box.setText(t("A new version is available: build %1 (you have build %2).",
                      "Доступна новая версия: сборка %1 (у вас сборка %2).",
                      "Доступна нова версія: збірка %1 (у вас збірка %2).").arg(m_latest).arg(currentBuild()));
        box.setInformativeText(t("The program will close, update itself and open again. Songs, presentations and settings are kept, and a copy of the database is saved. Do not update during a service.",
                                 "Программа закроется, обновится и откроется снова. Песни, презентации и настройки сохранятся, а копия базы будет сохранена отдельно. Не обновляйте во время служения.",
                                 "Програма закриється, оновиться і відкриється знову. Пісні, презентації та налаштування збережуться, а копію бази буде збережено окремо. Не оновлюйте під час служіння."));
        QPushButton *yes = box.addButton(t("Update now", "Обновить сейчас", "Оновити зараз"), QMessageBox::AcceptRole);
        box.addButton(t("Later", "Позже", "Пізніше"), QMessageBox::RejectRole);
        box.setDefaultButton(yes);
        box.exec();
        if (box.clickedButton() == yes)
            install();
    });
}

void SpUpdater::install()
{
#ifndef Q_OS_MAC
    QMessageBox::information(m_window, t("Updates", "Обновления", "Оновлення"),
        t("Automatic update works on macOS only.", "Автоматическое обновление работает только на macOS.", "Автоматичне оновлення працює лише на macOS."));
#else
    // the program's own bundle: .../SoftProjector NEW.app
    QDir dir(QCoreApplication::applicationDirPath());   // .../X.app/Contents/MacOS
    dir.cdUp();
    dir.cdUp();
    const QString bundle = dir.absolutePath();
    const QString title = t("Updates", "Обновления", "Оновлення");
    if (!bundle.endsWith(QLatin1String(".app")))
    {
        QMessageBox::warning(m_window, title, t("The program folder was not found.", "Не найдена папка программы.", "Не знайдено теки програми."));
        return;
    }

    const QString work = QDir::homePath() + QStringLiteral("/Library/Caches/SoftProjectorUpdate");
    QDir(work).removeRecursively();
    QDir().mkpath(work + QStringLiteral("/new"));
    const QString zipPath = work + QStringLiteral("/update.zip");

    // download
    QProgressDialog progress(t("Downloading the update...", "Загрузка обновления...", "Завантаження оновлення..."),
                             t("Cancel", "Отмена", "Скасувати"), 0, 100, m_window);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);

    QNetworkRequest req(m_asset);
    req.setRawHeader("User-Agent", "SoftProjector-Updater");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = m_net->get(req);
    QFile out(zipPath);
    if (!out.open(QIODevice::WriteOnly))
    {
        reply->abort();
        reply->deleteLater();
        QMessageBox::warning(m_window, title, t("Cannot save the update.", "Не удалось сохранить обновление.", "Не вдалося зберегти оновлення."));
        return;
    }
    connect(reply, &QNetworkReply::readyRead, this, [reply, &out]() { out.write(reply->readAll()); });
    connect(reply, &QNetworkReply::downloadProgress, &progress, [&progress](qint64 got, qint64 total) {
        if (total > 0)
            progress.setValue(int(got * 100 / total));
    });
    while (!reply->isFinished())
    {
        QApplication::processEvents(QEventLoop::AllEvents, 100);
        if (progress.wasCanceled())
        {
            reply->abort();
            break;
        }
    }
    out.write(reply->readAll());
    out.close();
    const bool downloaded = reply->error() == QNetworkReply::NoError;
    reply->deleteLater();
    if (progress.wasCanceled())
        return;
    if (!downloaded)
    {
        QMessageBox::warning(m_window, title, t("The download failed. Try again later.", "Загрузка не удалась. Попробуйте позже.", "Завантаження не вдалося. Спробуйте пізніше."));
        return;
    }

    // unpack
    progress.setLabelText(t("Unpacking...", "Распаковка...", "Розпакування..."));
    progress.setValue(100);
    QProcess ditto;
    ditto.start(QStringLiteral("/usr/bin/ditto"), QStringList() << QStringLiteral("-x") << QStringLiteral("-k") << zipPath << work + QStringLiteral("/new"));
    ditto.waitForFinished(120000);
    QString newApp;
    QDirIterator it(work + QStringLiteral("/new"), QStringList() << QStringLiteral("*.app"), QDir::Dirs | QDir::NoDotAndDotDot);
    if (it.hasNext())
        newApp = it.next();
    if (newApp.isEmpty() || !QFileInfo::exists(newApp + QStringLiteral("/Contents/MacOS/SoftProjector")))
    {
        QMessageBox::warning(m_window, title, t("The update file is damaged. Try again later.", "Файл обновления повреждён. Попробуйте позже.", "Файл оновлення пошкоджений. Спробуйте пізніше."));
        return;
    }
    progress.close();

    // The helper waits until the program has closed, moves the user files over and swaps the bundles.
    const QString script = work + QStringLiteral("/install.sh");
    QFile sf(script);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    sf.write(R"SH(#!/bin/bash
PID="$1"; OLD="$2"; NEW="$3"
SUPPORT="$HOME/Library/Application Support/SoftProjector"
mkdir -p "$SUPPORT/backups" "$HOME/Library/Logs"
exec >>"$HOME/Library/Logs/SoftProjector-update.log" 2>&1
echo "=== $(date) updating $OLD"
for i in $(seq 1 600); do kill -0 "$PID" 2>/dev/null || break; sleep 0.2; done
if kill -0 "$PID" 2>/dev/null; then echo "the program is still running: update cancelled"; exit 1; fi
if [ -f "$OLD/Contents/MacOS/spData.sqlite" ]; then
  cp -p "$OLD/Contents/MacOS/spData.sqlite" "$SUPPORT/backups/spData-$(date +%Y%m%d-%H%M%S).sqlite"
fi
ls -1t "$SUPPORT/backups"/spData-*.sqlite 2>/dev/null | tail -n +11 | while read -r f; do rm -f "$f"; done
cd "$OLD/Contents/MacOS" || exit 1
for f in * .[!.]*; do
  [ -e "$f" ] || continue
  if [ "$f" != "spData.sqlite" ] && [ -e "$NEW/Contents/MacOS/$f" ]; then continue; fi
  cp -Rp "$f" "$NEW/Contents/MacOS/"
done
cd /
PREV="$SUPPORT/previous-version.app"
rm -rf "$PREV"
if mv "$OLD" "$PREV"; then
  if mv "$NEW" "$OLD"; then echo "installed"; else echo "could not move the new version: restoring"; mv "$PREV" "$OLD"; fi
else
  echo "could not move the old version"
fi
xattr -dr com.apple.quarantine "$OLD" 2>/dev/null
open "$OLD"
)SH");
    sf.close();

    // Close the main window first (it saves its settings); if the user cancels closing, stop here.
    m_window->close();
    if (m_window->isVisible())
        return;
    if (!QProcess::startDetached(QStringLiteral("/bin/bash"),
                                 QStringList() << script << QString::number(QCoreApplication::applicationPid()) << bundle << newApp))
    {
        QMessageBox::warning(nullptr, title, t("Cannot start the update.", "Не удалось запустить обновление.", "Не вдалося запустити оновлення."));
        return;
    }
    QTimer::singleShot(0, qApp, &QCoreApplication::quit);
#endif
}
