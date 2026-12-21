// "Help > Report a problem...": a work log and one archive with everything needed to find a bug.
//
// The program writes a log (~/Library/Logs/SoftProjector.log): start, web remote actions,
// shared-folder sync, updates, warnings from Qt, notes sent from a tablet.
// A report is a zip on the Desktop with: the description typed by the person, the version, macOS,
// the screens, the log, recent crash reports and the update log. No PIN and no songs are included.

#include "../headers/softprojector.hpp"
#include "../headers/remoteserver.hpp"
#include "../headers/updater.hpp"
#include "../headers/songsync.hpp"
#include "ui_softprojector.h"

#include <QApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMutex>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QStandardPaths>
#include <QStatusBar>
#include <QSysInfo>
#include <QTextStream>
#include <QVBoxLayout>

namespace {

QString logPath()
{
#ifdef Q_OS_MAC
    const QString dir = QDir::homePath() + QStringLiteral("/Library/Logs");
#else
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#endif
    QDir().mkpath(dir);
    return dir + QStringLiteral("/SoftProjector.log");
}

QtMessageHandler g_previous = nullptr;
QMutex g_logMutex;

void logHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    {
        QMutexLocker lock(&g_logMutex);
        QFile f(logPath());
        if (f.size() > 2 * 1024 * 1024)
        {
            // keep the log small: the previous part is kept as SoftProjector.log.1
            QFile::remove(logPath() + QStringLiteral(".1"));
            QFile::rename(logPath(), logPath() + QStringLiteral(".1"));
        }
        if (f.open(QIODevice::Append | QIODevice::Text))
        {
            static const char *names[] = { "debug", "warning", "critical", "fatal", "info" };
            const int t = int(type);
            QTextStream out(&f);
            out << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                << ' ' << (t >= 0 && t <= 4 ? names[t] : "log") << ": " << msg << '\n';
        }
    }
    if (g_previous)
        g_previous(type, ctx, msg);
}

} // namespace

void SoftProjector::setupReports()
{
    g_previous = qInstallMessageHandler(logHandler);
    qInfo().noquote() << "=== SoftProjector started, build" << SpUpdater::currentBuild()
                      << "on" << QSysInfo::prettyProductName();

    reportAction = ui->menuHelp->addAction(QString());
    reportAction->setMenuRole(QAction::NoRole);
    connect(reportAction, &QAction::triggered, this, &SoftProjector::makeProblemReport);

    // web remote actions go to the log too
    connect(remoteServer, &RemoteServer::remoteAction, this, [](const QString &text) {
        qInfo().noquote() << "remote:" << text;
    });
}

void SoftProjector::retranslateReports()
{
    if (!reportAction)
        return;
    reportAction->setText(remoteText(remoteLang(), "Report a problem...", "Сообщить о проблеме...", "Повідомити про проблему..."));
}

void SoftProjector::remoteTabletNote(const QString &ip, const QString &text)
{
    qWarning().noquote() << "TABLET NOTE from" << ip << ":" << text;
    statusBar()->showMessage(remoteText(remoteLang(), "A tablet reported a problem. It is in the log: Help > Report a problem.",
                                        "С планшета сообщили о проблеме. Она записана в журнал: «Справка» > «Сообщить о проблеме».",
                                        "З планшета повідомили про проблему. Її записано в журнал: «Довідка» > «Повідомити про проблему»."), 20000);
}

void SoftProjector::makeProblemReport()
{
    const QString lang = remoteLang();
    QDialog dlg(this);
    dlg.setWindowTitle(reportAction->text().remove(QStringLiteral("...")));
    QVBoxLayout *lay = new QVBoxLayout(&dlg);
    QLabel *hint = new QLabel(remoteText(lang,
        "Describe what happened: what you did, what you expected and what went wrong, and about when.",
        "Опишите, что случилось: что вы делали, что ожидали и что пошло не так, и примерно когда.",
        "Опишіть, що сталося: що ви робили, чого очікували і що пішло не так, і приблизно коли."), &dlg);
    hint->setWordWrap(true);
    QPlainTextEdit *text = new QPlainTextEdit(&dlg);
    text->setMinimumSize(460, 180);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText(remoteText(lang, "Save report", "Сохранить отчёт", "Зберегти звіт"));
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(hint);
    lay->addWidget(text);
    lay->addWidget(buttons);
    if (dlg.exec() != QDialog::Accepted)
        return;

    qWarning().noquote() << "PROBLEM REPORT:" << text->toPlainText();

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmm"));
    const QString name = QStringLiteral("SoftProjector-report-") + stamp;
    const QString work = QDir::tempPath() + QLatin1Char('/') + name;
    QDir(work).removeRecursively();
    QDir().mkpath(work);

    // report.txt
    {
        QFile f(work + QStringLiteral("/report.txt"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            QTextStream out(&f);
            out << "Problem description:\n" << text->toPlainText() << "\n\n";
            out << "Time: " << QDateTime::currentDateTime().toString(Qt::ISODate) << '\n';
            out << "Build: " << SpUpdater::currentBuild() << '\n';
            out << "System: " << QSysInfo::prettyProductName() << " (" << QSysInfo::currentCpuArchitecture() << ")\n";
            out << "Program: " << QCoreApplication::applicationFilePath() << '\n';
            out << "Language: " << lang << '\n';
            out << "Web remote: " << (remoteServer->isEnabled() ? "on" : "off") << ", port " << remoteServer->port()
                << ", tablets " << remoteServer->activeClients() << ", locked " << remoteServer->isLocked() << '\n';
            out << "Shared folder: " << (SongSync::folder().isEmpty() ? QStringLiteral("not set") : SongSync::folder()) << '\n';
            const QList<QScreen *> screens = QGuiApplication::screens();
            for (int i = 0; i < screens.size(); ++i)
                out << "Screen " << i + 1 << ": " << screens.at(i)->name() << ' ' << screens.at(i)->geometry().width()
                    << 'x' << screens.at(i)->geometry().height() << '\n';
        }
    }
    // logs
    QFile::copy(logPath(), work + QStringLiteral("/SoftProjector.log"));
    QFile::copy(logPath() + QStringLiteral(".1"), work + QStringLiteral("/SoftProjector.log.1"));
#ifdef Q_OS_MAC
    QFile::copy(QDir::homePath() + QStringLiteral("/Library/Logs/SoftProjector-update.log"), work + QStringLiteral("/update.log"));
    // the 5 newest crash reports
    QDir crashes(QDir::homePath() + QStringLiteral("/Library/Logs/DiagnosticReports"));
    const QFileInfoList list = crashes.entryInfoList(QStringList() << QStringLiteral("SoftProjector*"), QDir::Files, QDir::Time);
    for (int i = 0; i < list.size() && i < 5; ++i)
        QFile::copy(list.at(i).absoluteFilePath(), work + QLatin1Char('/') + list.at(i).fileName());
#endif

    QString result = work;
#ifdef Q_OS_MAC
    const QString zip = QDir::homePath() + QStringLiteral("/Desktop/") + name + QStringLiteral(".zip");
    QProcess::execute(QStringLiteral("/usr/bin/ditto"), QStringList() << QStringLiteral("-c") << QStringLiteral("-k")
                      << QStringLiteral("--keepParent") << work << zip);
    if (QFileInfo::exists(zip))
    {
        result = zip;
        QDir(work).removeRecursively();
        QProcess::startDetached(QStringLiteral("/usr/bin/open"), QStringList() << QStringLiteral("-R") << zip);
    }
#endif
    QMessageBox::information(this, dlg.windowTitle(),
        remoteText(lang, "The report is saved:\n%1\n\nSend this file to the person who fixes the program.",
                   "Отчёт сохранён:\n%1\n\nОтправьте этот файл тому, кто исправляет программу.",
                   "Звіт збережено:\n%1\n\nНадішліть цей файл тому, хто виправляє програму.").arg(result));
}
