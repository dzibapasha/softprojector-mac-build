// Things a song leader can do from a phone besides pressing buttons:
//  - send photos, a PDF or a PowerPoint file, which become a slide show (and are shown at once);
//  - type an announcement and show it at once (optionally keeping it in Announcements).
// And the operator's window "Web remote > Connected devices": who is connected, block one device.

#include "../headers/softprojector.hpp"
#include "../headers/remoteserver.hpp"
#include "../headers/announcement.hpp"
#include "../headers/spfunctions.hpp"
#include "ui_softprojector.h"

#include <QDateTime>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

static bool isPresentationFile(const QString &path)
{
    static const QStringList exts = { QStringLiteral("pdf"), QStringLiteral("pptx"), QStringLiteral("ppt"),
                                      QStringLiteral("ppsx"), QStringLiteral("pps"), QStringLiteral("odp") };
    return exts.contains(QFileInfo(path).suffix().toLower());
}

// The server keeps the files as "001 name.ext"; the slide show is named after "name".
static QString withoutNumber(const QString &fileName)
{
    static const QRegularExpression num(QStringLiteral("^\\d{3} "));
    QString n = fileName;
    n.remove(num);
    return n;
}

bool SoftProjector::remoteImportFiles(const QStringList &files, const QString &title, bool show,
                                      int *showId, int *count, QString *error)
{
    const QString lang = remoteLang();
    QStringList pictures, presentations;
    for (const QString &f : files)
    {
        if (isPresentationFile(f))
            presentations << f;
        else
            pictures << f;
    }

    int firstId = 0;
    int total = 0;
    QString lastError;

    for (const QString &f : std::as_const(presentations))
    {
        // a copy with the original name, so that the slide show is called like the file
        const QFileInfo fi(f);
        const QString named = fi.absolutePath() + QStringLiteral("/named/") + withoutNumber(fi.fileName());
        QDir().mkpath(QFileInfo(named).absolutePath());
        QFile::remove(named);
        const QString use = QFile::copy(f, named) ? named : f;
        QString err;
        if (pictureWidget->importPresentation(use, &err, lang))
        {
            if (!firstId)
                firstId = pictureWidget->lastImportedShowId;
            total += pictureWidget->lastImportedSlides;
        }
        else
            lastError = err.isEmpty() ? remoteText(lang, "Cancelled on the computer.", "Отменено на компьютере.", "Скасовано на комп'ютері.") : err;
    }

    if (!pictures.isEmpty())
    {
        QString name = title;
        if (name.isEmpty())
            name = remoteText(lang, "Photos %1", "Фото %1", "Фото %1")
                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("dd.MM HH:mm")));
        QString err;
        if (pictureWidget->importImages(pictures, name, &err, lang))
        {
            if (!firstId)
                firstId = pictureWidget->lastImportedShowId;
            total += pictureWidget->lastImportedSlides;
        }
        else
            lastError = err;
    }

    *showId = firstId;
    *count = total;
    if (!firstId)
    {
        *error = lastError;
        return false;
    }
    qInfo().noquote() << "REMOTE upload:" << files.size() << "file(s) ->" << total << "slide(s), slide show" << firstId;
    if (show)
        remoteShowSlideShow(firstId, 0);
    return true;
}

bool SoftProjector::remoteShowText(const QString &title, const QString &text, bool save, int *savedId)
{
    QString body = text;
    body.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    body.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    // Slides are separated by a line "---". A line of the text that starts like a slide title
    // ("Объявление ...", "Слайд ...") would be taken for one, so it gets an invisible mark in front.
    static const QRegularExpression sep(QStringLiteral("^\\s*[-—–]{3,}\\s*$"));
    QStringList slides;
    QStringList cur;
    const QStringList lines = body.split(QLatin1Char('\n'));
    for (QString line : lines)
    {
        if (sep.match(line).hasMatch())
        {
            slides << cur.join(QLatin1Char('\n')).trimmed();
            cur.clear();
            continue;
        }
        if (isAnnounceTitle(line))
            line.prepend(QChar(0x200B));
        cur << line;
    }
    slides << cur.join(QLatin1Char('\n')).trimmed();
    slides.removeAll(QString());
    if (slides.isEmpty())
        return false;

    QString full;
    for (int i = 0; i < slides.size(); ++i)
    {
        if (slides.size() > 1)
            full += QStringLiteral("Слайд %1\n").arg(i + 1);
        full += slides.at(i) + QStringLiteral("\n\n");
    }

    Announcement a;
    a.title = title;
    if (a.title.isEmpty())
    {
        a.title = slides.first().section(QLatin1Char('\n'), 0, 0).simplified().remove(QChar(0x200B)).left(40);
    }
    a.text = full.trimmed();
    a.alignmentV = 1; // in the middle of the screen
    a.alignmentH = 1;
    if (save)
    {
        a.saveNew();
        announceWidget->addNewAnnouncement(a);
        if (savedId)
            *savedId = a.idNum;
    }
    setAnnounceText(a, 0);
    return true;
}

// ---------------------------------------------------------------------------
// Web remote > Connected devices
// ---------------------------------------------------------------------------

void SoftProjector::showRemoteDevices()
{
    const QString lang = remoteLang();
    QDialog dialog(this);
    dialog.setWindowTitle(remoteText(lang, "Connected devices", "Подключённые устройства", "Підключені пристрої"));
    dialog.resize(760, 420);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);

    QLabel *hint = new QLabel(remoteText(lang,
        "Phones and tablets that opened the web remote since the program started. A blocked device can neither "
        "look nor control anything until you unblock it. The name is the one typed on the device when it connected.",
        "Телефоны и планшеты, которые открывали веб-пульт после запуска программы. Заблокированное устройство "
        "не может ни смотреть, ни управлять, пока вы не откроете доступ. Имя вводится на самом устройстве при входе.",
        "Телефони й планшети, які відкривали веб-пульт після запуску програми. Заблокований пристрій не може "
        "ні дивитися, ні керувати, доки ви не відкриєте доступ. Ім'я вводиться на самому пристрої під час входу."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    QTableWidget *table = new QTableWidget(&dialog);
    table->setColumnCount(6);
    table->setHorizontalHeaderLabels({
        remoteText(lang, "Name", "Имя", "Ім'я"),
        remoteText(lang, "Device", "Устройство", "Пристрій"),
        remoteText(lang, "Address", "Адрес", "Адреса"),
        remoteText(lang, "Last seen", "Активность", "Активність"),
        remoteText(lang, "Commands", "Команд", "Команд"),
        remoteText(lang, "Access", "Доступ", "Доступ") });
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table);

    QLabel *tip = new QLabel(remoteText(lang,
        "If a blocked person clears the browser data, the device appears again as a new one. "
        "To shut out everybody, change the PIN in Web remote settings.",
        "Если заблокированный человек очистит данные браузера, устройство появится снова как новое. "
        "Чтобы закрыть доступ всем сразу, смените PIN-код в настройках веб-пульта.",
        "Якщо заблокована людина очистить дані браузера, пристрій з'явиться знову як новий. "
        "Щоб закрити доступ усім одразу, змініть PIN-код у налаштуваннях веб-пульта."), &dialog);
    tip->setWordWrap(true);
    tip->setStyleSheet(QStringLiteral("color: gray;"));
    layout->addWidget(tip);

    QHBoxLayout *buttons = new QHBoxLayout;
    QPushButton *block = new QPushButton(remoteText(lang, "Block", "Заблокировать", "Заблокувати"), &dialog);
    QPushButton *unblock = new QPushButton(remoteText(lang, "Unblock", "Открыть доступ", "Відкрити доступ"), &dialog);
    QPushButton *forget = new QPushButton(remoteText(lang, "Remove from the list", "Убрать из списка", "Прибрати зі списку"), &dialog);
    QPushButton *close = new QPushButton(remoteText(lang, "Close", "Закрыть", "Закрити"), &dialog);
    buttons->addWidget(block);
    buttons->addWidget(unblock);
    buttons->addWidget(forget);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);

    auto selectedId = [table]() -> QString {
        const int row = table->currentRow();
        if (row < 0 || !table->item(row, 0))
            return QString();
        return table->item(row, 0)->data(Qt::UserRole).toString();
    };

    auto updateButtons = [=]() {
        const int row = table->currentRow();
        const bool has = row >= 0 && table->item(row, 0);
        const bool isBlocked = has && table->item(row, 0)->data(Qt::UserRole + 1).toBool();
        block->setEnabled(has && !isBlocked);
        unblock->setEnabled(has && isBlocked);
        forget->setEnabled(has && !isBlocked);
    };

    auto refresh = [=]() {
        const QString keep = selectedId();
        const QList<RemoteServer::DeviceRow> list = remoteServer->devices();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        table->setRowCount(list.size());
        int select = -1;
        for (int i = 0; i < list.size(); ++i)
        {
            const RemoteServer::DeviceRow &d = list.at(i);
            QString seen;
            if (d.lastSeen == 0)
                seen = QStringLiteral("—");
            else if (now - d.lastSeen < 6000)
                seen = remoteText(lang, "connected now", "на связи сейчас", "на зв'язку зараз");
            else
            {
                const qint64 min = (now - d.lastSeen) / 60000;
                seen = min < 1 ? remoteText(lang, "less than a minute ago", "меньше минуты назад", "менше хвилини тому")
                               : remoteText(lang, "%1 min ago", "%1 мин назад", "%1 хв тому").arg(min);
            }
            QString kind = d.kind;
            if (kind == QLatin1String("Android phone"))
                kind = remoteText(lang, "Android phone", "Android-телефон", "Android-телефон");
            else if (kind == QLatin1String("Android tablet"))
                kind = remoteText(lang, "Android tablet", "Android-планшет", "Android-планшет");
            const QStringList cells = {
                d.name.isEmpty() ? remoteText(lang, "(no name)", "(без имени)", "(без імені)") : d.name,
                kind, d.ip, seen,
                d.lastSeen ? QString::number(d.actions) : QStringLiteral("—"),
                d.blocked ? remoteText(lang, "BLOCKED", "ЗАБЛОКИРОВАН", "ЗАБЛОКОВАНО")
                          : remoteText(lang, "allowed", "открыт", "відкрито") };
            for (int c = 0; c < cells.size(); ++c)
            {
                QTableWidgetItem *it = new QTableWidgetItem(cells.at(c));
                if (d.blocked)
                    it->setForeground(QColor(0xb4, 0x1e, 0x1e));
                table->setItem(i, c, it);
            }
            table->item(i, 0)->setData(Qt::UserRole, d.id);
            table->item(i, 0)->setData(Qt::UserRole + 1, d.blocked);
            if (d.id == keep)
                select = i;
        }
        if (select >= 0)
            table->selectRow(select);
        updateButtons();
    };

    connect(table, &QTableWidget::itemSelectionChanged, &dialog, updateButtons);
    connect(block, &QPushButton::clicked, &dialog, [=, &dialog]() {
        const QString id = selectedId();
        if (id.isEmpty())
            return;
        const QString name = table->item(table->currentRow(), 0)->text();
        if (QMessageBox::question(&dialog, block->text(),
                remoteText(lang, "Block \"%1\"? It will stop working at once.",
                           "Заблокировать «%1»? Пульт на нём сразу перестанет работать.",
                           "Заблокувати «%1»? Пульт на ньому одразу перестане працювати.").arg(name))
            != QMessageBox::Yes)
            return;
        remoteServer->setDeviceBlocked(id, true);
        qInfo().noquote() << "REMOTE device blocked:" << name;
        refresh();
    });
    connect(unblock, &QPushButton::clicked, &dialog, [=]() {
        const QString id = selectedId();
        if (id.isEmpty())
            return;
        remoteServer->setDeviceBlocked(id, false);
        qInfo().noquote() << "REMOTE device unblocked:" << table->item(table->currentRow(), 0)->text();
        refresh();
    });
    connect(forget, &QPushButton::clicked, &dialog, [=]() {
        const QString id = selectedId();
        if (id.isEmpty())
            return;
        remoteServer->forgetDevice(id);
        refresh();
    });
    connect(remoteServer, &RemoteServer::devicesChanged, &dialog, refresh);
    QTimer timer(&dialog);
    connect(&timer, &QTimer::timeout, &dialog, refresh);
    timer.start(3000);

    refresh();
    dialog.exec();
}
