// Song statistics: which songs were sung, when and how often.
//
// The old counter added one to a song every time it was sent to the screen, so a song shown twice
// in one service, a wrong click or a rehearsal all counted, and only the last date was kept.
// Now every time a song is really sung there is one line in the table SongHistory:
//   - the song must stay on the screen (text visible) for at least 30 seconds in a row of showing,
//   - the same song is written again only after 6 hours (morning and evening service are two times).
// The window "Song statistics" shows the songs of a period (how often, last time, the dates),
// the services day by day, can delete a wrong line and saves everything for Excel / Numbers.

#include "../headers/softprojector.hpp"
#include "../headers/remoteserver.hpp"
#include "ui_softprojector.h"

#include <QComboBox>
#include <QDateEdit>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLocale>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

static const int kStatsTickSec = 5;
static const int kStatsMinSec = 30;     // on the screen at least this long
static const int kStatsGapHours = 6;    // the same song again only after this time

static void ensureSongHistory()
{
    QSqlQuery q;
    q.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS SongHistory ("
                          "id INTEGER PRIMARY KEY AUTOINCREMENT, song_id INTEGER, songbook TEXT, "
                          "number INTEGER, title TEXT, shown_at TEXT)"));
    q.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS SongHistoryTime ON SongHistory (shown_at)"));
}

static QString songbookName(const QString &id)
{
    QSqlQuery q;
    q.prepare(QStringLiteral("SELECT name FROM Songbooks WHERE id = ?"));
    q.addBindValue(id);
    if (q.exec() && q.next())
        return q.value(0).toString();
    return QString();
}

void SoftProjector::setupSongStats()
{
    ensureSongHistory();
    QTimer *t = new QTimer(this);
    t->setInterval(kStatsTickSec * 1000);
    connect(t, &QTimer::timeout, this, &SoftProjector::songStatsTick);
    t->start();
}

// Every few seconds: is a song on the screen, and has it been there long enough to be "sung"?
void SoftProjector::songStatsTick()
{
    const bool visible = showing && pType == SONG && ui->listShow->count() > 0 && !ui->actionShow->isEnabled();
    const int id = visible ? current_song.songID : 0;
    if (id <= 0)
    {
        statsSongId = 0;        // nothing, or something else, is on the screen
        statsSeconds = 0;
        return;
    }
    if (id != statsSongId)
    {
        statsSongId = id;
        statsSeconds = 0;
        statsWritten = false;
    }
    statsSeconds += kStatsTickSec;
    if (statsWritten || statsSeconds < kStatsMinSec)
        return;
    statsWritten = true;
    recordSongSung(current_song);
}

void SoftProjector::recordSongSung(const Song &song)
{
    ensureSongHistory();
    const QDateTime now = QDateTime::currentDateTime();
    {
        QSqlQuery q;
        q.prepare(QStringLiteral("SELECT COUNT(*) FROM SongHistory WHERE song_id = ? AND shown_at > ?"));
        q.addBindValue(song.songID);
        q.addBindValue(now.addSecs(-kStatsGapHours * 3600).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        if (q.exec() && q.next() && q.value(0).toInt() > 0)
            return;             // already written for this service
    }
    QString book = song.songbook_name;
    if (book.isEmpty())
        book = songbookName(song.songbook_id);
    QSqlQuery q;
    q.prepare(QStringLiteral("INSERT INTO SongHistory (song_id, songbook, number, title, shown_at) VALUES (?, ?, ?, ?, ?)"));
    q.addBindValue(song.songID);
    q.addBindValue(book);
    q.addBindValue(song.number);
    q.addBindValue(song.title);
    q.addBindValue(now.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    q.exec();
}

void SoftProjector::retranslateSongStats()
{
    const QString lang = remoteLang();
    ui->actionSong_Counter->setText(remoteText(lang, "Song statistics...", "Статистика песен...", "Статистика пісень..."));
    ui->actionSong_Counter->setToolTip(remoteText(lang, "Which songs were sung, when and how often",
                                                  "Какие песни пели, когда и сколько раз",
                                                  "Які пісні співали, коли і скільки разів"));
}

// ---------------------------------------------------------------------------
// The window
// ---------------------------------------------------------------------------

namespace {
struct HistRow { int id; int songId; QString book; int number; QString title; QDateTime at; };

QString csvCell(QString s)
{
    if (s.contains(QLatin1Char(';')) || s.contains(QLatin1Char('"')) || s.contains(QLatin1Char('\n')))
        s = QLatin1Char('"') + s.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"');
    return s;
}
}

void SoftProjector::openSongStats()
{
    ensureSongHistory();
    const QString lang = remoteLang();
    auto tx = [&](const char *en, const char *ru, const char *ua) { return remoteText(lang, en, ru, ua); };
    const QLocale loc = lang == QLatin1String("en") ? QLocale(QLocale::English)
                      : lang == QLatin1String("ua") ? QLocale(QLocale::Ukrainian) : QLocale(QLocale::Russian);
    auto dayText = [&](const QDate &d) {
        return loc.toString(d, QStringLiteral("ddd dd.MM.yyyy"));
    };

    QDialog dlg(this);
    dlg.setWindowTitle(tx("Song statistics", "Статистика песен", "Статистика пісень"));
    dlg.resize(820, 600);
    QVBoxLayout *v = new QVBoxLayout(&dlg);

    // period and songbook
    QHBoxLayout *top = new QHBoxLayout;
    QComboBox *period = new QComboBox;
    period->addItem(tx("Last month", "Последний месяц", "Останній місяць"), 1);
    period->addItem(tx("Last 3 months", "Последние 3 месяца", "Останні 3 місяці"), 3);
    period->addItem(tx("Last 12 months", "Последние 12 месяцев", "Останні 12 місяців"), 12);
    period->addItem(tx("This year", "Этот год", "Цей рік"), -1);
    period->addItem(tx("All time", "Всё время", "Весь час"), 0);
    period->addItem(tx("Own dates", "Свой период", "Свій період"), -2);
    QDateEdit *from = new QDateEdit;
    QDateEdit *to = new QDateEdit(QDate::currentDate());
    from->setCalendarPopup(true);
    to->setCalendarPopup(true);
    from->setDisplayFormat(QStringLiteral("dd.MM.yyyy"));
    to->setDisplayFormat(QStringLiteral("dd.MM.yyyy"));
    QComboBox *bookBox = new QComboBox;
    bookBox->addItem(tx("All songbooks", "Все сборники", "Усі збірники"), QString());
    {
        QSqlQuery q;
        if (q.exec(QStringLiteral("SELECT DISTINCT songbook FROM SongHistory WHERE songbook <> '' ORDER BY songbook")))
            while (q.next())
                bookBox->addItem(q.value(0).toString(), q.value(0).toString());
    }
    top->addWidget(new QLabel(tx("Period:", "Период:", "Період:")));
    top->addWidget(period);
    top->addWidget(from);
    top->addWidget(new QLabel(QStringLiteral("–")));
    top->addWidget(to);
    top->addSpacing(12);
    top->addWidget(bookBox, 1);
    v->addLayout(top);

    QLabel *summary = new QLabel;
    v->addWidget(summary);

    QTabWidget *tabs = new QTabWidget;
    QTableWidget *bySong = new QTableWidget(0, 6);
    bySong->setHorizontalHeaderLabels({ tx("Songbook", "Сборник", "Збірник"), QStringLiteral("№"),
                                        tx("Title", "Название", "Назва"), tx("Times", "Раз", "Разів"),
                                        tx("Last time", "Последний раз", "Останній раз"),
                                        tx("Dates", "Даты", "Дати") });
    bySong->setEditTriggers(QAbstractItemView::NoEditTriggers);
    bySong->setSelectionBehavior(QAbstractItemView::SelectRows);
    bySong->verticalHeader()->setVisible(false);
    bySong->horizontalHeader()->setStretchLastSection(true);
    bySong->setSortingEnabled(true);
    QTreeWidget *byDate = new QTreeWidget;
    byDate->setColumnCount(4);
    byDate->setHeaderLabels({ tx("Date / song", "Дата / песня", "Дата / пісня"), QStringLiteral("№"),
                              tx("Songbook", "Сборник", "Збірник"), tx("Time", "Время", "Час") });
    byDate->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tabs->addTab(bySong, tx("By song", "По песням", "За піснями"));
    tabs->addTab(byDate, tx("By date", "По датам", "За датами"));
    v->addWidget(tabs, 1);

    QLabel *rule = new QLabel(tx("A song counts when it was on the screen for at least 30 seconds; once per service (6 hours).",
                                 "Песня считается, если была на экране не меньше 30 секунд; один раз за служение (6 часов).",
                                 "Пісня рахується, якщо була на екрані не менше 30 секунд; один раз за служіння (6 годин)."));
    rule->setWordWrap(true);
    rule->setStyleSheet(QStringLiteral("color: gray"));
    v->addWidget(rule);

    QHBoxLayout *btns = new QHBoxLayout;
    QPushButton *exportBtn = new QPushButton(tx("Save for Excel...", "Сохранить для Excel...", "Зберегти для Excel..."));
    QPushButton *delBtn = new QPushButton(tx("Delete line", "Удалить запись", "Видалити запис"));
    delBtn->setToolTip(tx("For example a song shown by mistake or at a rehearsal (tab \"By date\")",
                          "Например, песня, показанная по ошибке или на репетиции (вкладка «По датам»)",
                          "Наприклад, пісня, показана помилково або на репетиції (вкладка «За датами»)"));
    QPushButton *closeBtn = new QPushButton(tx("Close", "Закрыть", "Закрити"));
    btns->addWidget(exportBtn);
    btns->addWidget(delBtn);
    btns->addStretch(1);
    btns->addWidget(closeBtn);
    v->addLayout(btns);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    QList<HistRow> rows;   // what is shown now (for saving)

    auto setPeriod = [=]() {
        const int m = period->currentData().toInt();
        const QDate today = QDate::currentDate();
        const bool own = (m == -2);
        from->setEnabled(own);
        to->setEnabled(own);
        if (own)
            return;
        to->setDate(today);
        if (m > 0)
            from->setDate(today.addMonths(-m).addDays(1));
        else if (m == -1)
            from->setDate(QDate(today.year(), 1, 1));
        else
        {
            QSqlQuery q;
            QDate first = today;
            if (q.exec(QStringLiteral("SELECT MIN(shown_at) FROM SongHistory")) && q.next() && !q.value(0).isNull())
                first = QDateTime::fromString(q.value(0).toString(), QStringLiteral("yyyy-MM-dd HH:mm:ss")).date();
            from->setDate(first);
        }
    };

    auto reload = [&]() {
        rows.clear();
        QSqlQuery q;
        q.prepare(QStringLiteral("SELECT id, song_id, songbook, number, title, shown_at FROM SongHistory "
                                 "WHERE shown_at >= ? AND shown_at < ? ORDER BY shown_at"));
        q.addBindValue(from->date().toString(QStringLiteral("yyyy-MM-dd")));
        q.addBindValue(to->date().addDays(1).toString(QStringLiteral("yyyy-MM-dd")));
        const QString book = bookBox->currentData().toString();
        if (q.exec())
            while (q.next())
            {
                if (!book.isEmpty() && q.value(2).toString() != book)
                    continue;
                rows.append({ q.value(0).toInt(), q.value(1).toInt(), q.value(2).toString(), q.value(3).toInt(),
                              q.value(4).toString(),
                              QDateTime::fromString(q.value(5).toString(), QStringLiteral("yyyy-MM-dd HH:mm:ss")) });
            }

        // by song
        struct Agg { HistRow last; int times = 0; QStringList dates; };
        QMap<int, Agg> agg;
        for (const HistRow &r : std::as_const(rows))
        {
            Agg &a = agg[r.songId];
            a.last = r;
            ++a.times;
            a.dates << r.at.date().toString(QStringLiteral("dd.MM.yy"));
        }
        bySong->setSortingEnabled(false);
        bySong->setRowCount(0);
        for (auto it = agg.cbegin(); it != agg.cend(); ++it)
        {
            const int row = bySong->rowCount();
            bySong->insertRow(row);
            auto num = [](int n) { QTableWidgetItem *i = new QTableWidgetItem; i->setData(Qt::DisplayRole, n); return i; };
            bySong->setItem(row, 0, new QTableWidgetItem(it->last.book));
            bySong->setItem(row, 1, num(it->last.number));
            bySong->setItem(row, 2, new QTableWidgetItem(it->last.title));
            bySong->setItem(row, 3, num(it->times));
            QTableWidgetItem *lastItem = new QTableWidgetItem(it->last.at.date().toString(QStringLiteral("dd.MM.yyyy")));
            lastItem->setData(Qt::UserRole, it->last.at);
            bySong->setItem(row, 4, lastItem);
            QStringList newestFirst = it->dates;
            std::reverse(newestFirst.begin(), newestFirst.end());
            QTableWidgetItem *datesItem = new QTableWidgetItem(newestFirst.join(QStringLiteral(", ")));
            datesItem->setToolTip(newestFirst.join(QLatin1Char('\n')));
            bySong->setItem(row, 5, datesItem);
        }
        bySong->setSortingEnabled(true);
        bySong->sortItems(3, Qt::DescendingOrder);
        bySong->resizeColumnsToContents();
        if (bySong->columnWidth(2) > 320)
            bySong->setColumnWidth(2, 320);

        // by date (newest first)
        byDate->clear();
        QMap<QDate, QList<HistRow>> days;
        for (const HistRow &r : std::as_const(rows))
            days[r.at.date()].append(r);
        for (auto it = days.cend(); it != days.cbegin();)
        {
            --it;
            QTreeWidgetItem *day = new QTreeWidgetItem(byDate);
            day->setText(0, QStringLiteral("%1   (%2)").arg(dayText(it.key()))
                         .arg(tx("%1 songs", "песен: %1", "пісень: %1").arg(it->size())));
            QFont f = day->font(0);
            f.setBold(true);
            day->setFont(0, f);
            for (const HistRow &r : *it)
            {
                QTreeWidgetItem *s = new QTreeWidgetItem(day);
                s->setText(0, r.title);
                s->setText(1, r.number > 0 ? QString::number(r.number) : QString());
                s->setText(2, r.book);
                s->setText(3, r.at.time().toString(QStringLiteral("HH:mm")));
                s->setData(0, Qt::UserRole, r.id);
            }
            day->setExpanded(true);
        }
        byDate->resizeColumnToContents(1);
        byDate->resizeColumnToContents(2);

        summary->setText(tx("Songs sung: %1 times, different songs: %2, days: %3",
                            "Спето песен: %1, разных песен: %2, дней: %3",
                            "Заспівано пісень: %1, різних пісень: %2, днів: %3")
                         .arg(rows.size()).arg(agg.size()).arg(days.size()));
    };

    connect(period, &QComboBox::currentIndexChanged, &dlg, [&](int) { setPeriod(); reload(); });
    connect(from, &QDateEdit::dateChanged, &dlg, [&](const QDate &) { if (from->isEnabled()) reload(); });
    connect(to, &QDateEdit::dateChanged, &dlg, [&](const QDate &) { if (to->isEnabled()) reload(); });
    connect(bookBox, &QComboBox::currentIndexChanged, &dlg, [&](int) { reload(); });

    connect(delBtn, &QPushButton::clicked, &dlg, [&]() {
        QTreeWidgetItem *it = byDate->currentItem();
        if (tabs->currentWidget() != byDate || !it || !it->parent())
        {
            QMessageBox::information(&dlg, dlg.windowTitle(),
                tx("Open the tab \"By date\" and select the song line to delete.",
                   "Откройте вкладку «По датам» и выберите строку с песней, которую нужно удалить.",
                   "Відкрийте вкладку «За датами» і виберіть рядок із піснею, який треба видалити."));
            return;
        }
        if (QMessageBox::question(&dlg, dlg.windowTitle(),
                tx("Delete this line from the statistics?\n%1 — %2", "Удалить эту запись из статистики?\n%1 — %2",
                   "Видалити цей запис зі статистики?\n%1 — %2").arg(it->parent()->text(0).section(QStringLiteral("   ("), 0, 0), it->text(0)))
            != QMessageBox::Yes)
            return;
        QSqlQuery q;
        q.prepare(QStringLiteral("DELETE FROM SongHistory WHERE id = ?"));
        q.addBindValue(it->data(0, Qt::UserRole).toInt());
        q.exec();
        reload();
    });

    connect(exportBtn, &QPushButton::clicked, &dlg, [&]() {
        QSettings st(QStringLiteral("SoftProjector"), QStringLiteral("Folders"));
        QString dir = st.value(QStringLiteral("statsExport"),
                               QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
        const QString name = tx("Song statistics", "Статистика песен", "Статистика пісень")
                + QStringLiteral(" %1 - %2.csv").arg(from->date().toString(QStringLiteral("yyyy-MM-dd")),
                                                     to->date().toString(QStringLiteral("yyyy-MM-dd")));
        const QString path = QFileDialog::getSaveFileName(&dlg, exportBtn->text(), dir + QLatin1Char('/') + name,
                                                          QStringLiteral("CSV (*.csv)"));
        if (path.isEmpty())
            return;
        st.setValue(QStringLiteral("statsExport"), QFileInfo(path).absolutePath());
        // Semicolons and a BOM: Excel in Germany / Russia and Numbers open this as a table with Cyrillic text.
        QStringList out;
        out << tx("By song", "По песням", "За піснями");
        out << QStringList({ tx("Songbook", "Сборник", "Збірник"), QStringLiteral("№"), tx("Title", "Название", "Назва"),
                             tx("Times", "Раз", "Разів"), tx("Last time", "Последний раз", "Останній раз"),
                             tx("Dates", "Даты", "Дати") }).join(QLatin1Char(';'));
        for (int r = 0; r < bySong->rowCount(); ++r)
        {
            QStringList cells;
            for (int c = 0; c < bySong->columnCount(); ++c)
                cells << csvCell(bySong->item(r, c) ? bySong->item(r, c)->text() : QString());
            out << cells.join(QLatin1Char(';'));
        }
        out << QString() << tx("Every time", "Каждый раз", "Кожного разу");
        out << QStringList({ tx("Date", "Дата", "Дата"), tx("Time", "Время", "Час"), tx("Songbook", "Сборник", "Збірник"),
                             QStringLiteral("№"), tx("Title", "Название", "Назва") }).join(QLatin1Char(';'));
        for (const HistRow &r : std::as_const(rows))
            out << QStringList({ r.at.date().toString(QStringLiteral("dd.MM.yyyy")), r.at.time().toString(QStringLiteral("HH:mm")),
                                 csvCell(r.book), r.number > 0 ? QString::number(r.number) : QString(), csvCell(r.title) })
                   .join(QLatin1Char(';'));
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        {
            QMessageBox::warning(&dlg, dlg.windowTitle(), tx("The file cannot be written.", "Файл не записывается.", "Файл не записується."));
            return;
        }
        f.write("\xEF\xBB\xBF");
        f.write(out.join(QStringLiteral("\r\n")).toUtf8());
        f.close();
        statusBar()->showMessage(tx("Saved: %1", "Сохранено: %1", "Збережено: %1").arg(path), 8000);
    });

    period->setCurrentIndex(1);   // last 3 months
    setPeriod();
    reload();
    dlg.exec();
}
