// "Our songs": the church's list of known songs (see knownsongs.hpp).
//
// Menu "Shared songbooks > Our church's song list...": paste the shared note (or open a text file),
// choose which songbook of the program is ПС, ПВ, DE, Ц and РЗ, look at the check (songs not found,
// numbers whose title differs) and save. The list is also written to the shared songbook folder
// ("Наш список песен.txt"), so every computer with that folder gets it by itself.

#include "../headers/softprojector.hpp"
#include "../headers/knownsongs.hpp"
#include "../headers/remoteserver.hpp"
#include "../headers/songsync.hpp"
#include "ui_softprojector.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QStatusBar>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

static const char *kKnownFile = "Наш список песен.txt";

static QString sharedKnownPath()
{
    const QString root = SongSync::folder();
    if (root.isEmpty() || !QDir(root).exists())
        return QString();
    return QDir(root).filePath(QString::fromUtf8(kKnownFile));
}

static QString readText(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(f.readAll());
}

// songbook id -> name
static QList<QPair<QString, QString>> songbooks()
{
    QList<QPair<QString, QString>> out;
    QSqlQuery q;
    if (q.exec(QStringLiteral("SELECT id, name FROM Songbooks ORDER BY name")))
        while (q.next())
            out << qMakePair(q.value(0).toString(), q.value(1).toString());
    return out;
}

// for codes not chosen yet: a songbook whose name looks like the code
static QMap<QString, QString> completeMapping(QMap<QString, QString> map, const QStringList &codes)
{
    const auto books = songbooks();
    for (const QString &c : codes)
    {
        if (map.contains(c))
            continue;
        for (const auto &b : books)
            if (KnownSongs::guessCode(b.second) == c)
            {
                map.insert(c, b.first);
                break;
            }
    }
    return map;
}

static QString normWords(QString s)
{
    s = s.toLower();
    s.replace(QChar(0x0451), QChar(0x0435));
    s.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" "));
    return s.simplified();
}

// do the first words of the list title appear in the program's title or first lines?
static bool titleFits(const QString &listTitle, const QString &title, const QString &text)
{
    const QStringList words = normWords(listTitle).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QString hay = normWords(title + QLatin1Char(' ') + text.left(400));
    int checked = 0, found = 0;
    for (const QString &w : words)
    {
        if (w.size() < 3)
            continue;
        if (++checked > 4)
            break;
        if (hay.contains(w.left(qMin(5, int(w.size())))))
            ++found;
    }
    return checked == 0 || found * 2 >= qMin(checked, 4);
}

void SoftProjector::setupKnownSongs()
{
    KnownSongs::instance().load();

    // the list in the shared folder is newer or different: take it (keeping this computer's choice of songbooks)
    auto takeShared = [this](bool quiet) {
        const QString path = sharedKnownPath();
        if (path.isEmpty() || !QFileInfo::exists(path))
            return;
        const QString text = readText(path);
        KnownSongs &k = KnownSongs::instance();
        if (text.trimmed().isEmpty() || text == k.text())
            return;
        const QMap<QString, QString> map = completeMapping(k.mapping(), KnownSongs::codesOf(parseKnownSongs(text)));
        k.save(text, map);
        knownSongsChanged();
        if (!quiet)
            statusBar()->showMessage(remoteText(remoteLang(), "Our church's song list was updated from the shared folder.",
                                                "Список песен церкви обновлён из общей папки.",
                                                "Список пісень церкви оновлено зі спільної папки."), 10000);
    };
    takeShared(true);
    QTimer *t = new QTimer(this);
    t->setInterval(5 * 60 * 1000);
    connect(t, &QTimer::timeout, this, [takeShared]() { takeShared(false); });
    t->start();

    knownSongsAction = new QAction(this);
    knownSongsAction->setMenuRole(QAction::NoRole);
    if (syncMenu)
    {
        syncMenu->addSeparator();
        syncMenu->addAction(knownSongsAction);
    }
    else
        ui->menuSongs->addAction(knownSongsAction);
    connect(knownSongsAction, &QAction::triggered, this, &SoftProjector::openKnownSongs);
    retranslateKnownSongs();
}

void SoftProjector::retranslateKnownSongs()
{
    const QString lang = remoteLang();
    if (knownSongsAction)
        knownSongsAction->setText(remoteText(lang, "Our church's song list...", "Список песен нашей церкви...", "Список пісень нашої церкви..."));
    songWidget->knownLang = lang;
    songWidget->retranslateKnown();
}

void SoftProjector::knownSongsChanged()
{
    songWidget->knownLang = remoteLang();
    songWidget->refreshKnown();   // the tablets see the new list through the state (lists.known)
}

void SoftProjector::openKnownSongs()
{
    const QString lang = remoteLang();
    auto tx = [&](const char *en, const char *ru, const char *ua) { return remoteText(lang, en, ru, ua); };
    KnownSongs &k = KnownSongs::instance();

    QDialog dlg(this);
    dlg.setWindowTitle(tx("Our church's song list", "Список песен нашей церкви", "Список пісень нашої церкви"));
    dlg.resize(980, 680);
    QVBoxLayout *v = new QVBoxLayout(&dlg);
    QLabel *help = new QLabel(tx(
        "Paste the shared note with the songs the church knows (Select all, Copy in Notes, then \"Paste\" here). "
        "Each line: number, title, key. The line under it: the same song in ПВ; a German title; \"- [ ]\" marks a song only in ПВ.",
        "Вставьте общую заметку с песнями, которые знает церковь (в Заметках: «Выбрать всё», «Скопировать», здесь «Вставить»). "
        "Строка: номер, название, тональность. Строка под ней — та же песня в ПВ; немецкое название; «- [ ]» — песня только в ПВ.",
        "Вставте спільну нотатку з піснями, які знає церква (у Нотатках: «Вибрати все», «Скопіювати», тут «Вставити»). "
        "Рядок: номер, назва, тональність. Рядок під ним — та сама пісня в ПВ; німецька назва; «- [ ]» — пісня лише в ПВ."));
    help->setWordWrap(true);
    v->addWidget(help);

    QHBoxLayout *top = new QHBoxLayout;
    QPushButton *pasteBtn = new QPushButton(tx("Paste", "Вставить", "Вставити"));
    QPushButton *fileBtn = new QPushButton(tx("Open a text file...", "Открыть текстовый файл...", "Відкрити текстовий файл..."));
    top->addWidget(pasteBtn);
    top->addWidget(fileBtn);
    top->addStretch(1);
    v->addLayout(top);

    QHBoxLayout *mid = new QHBoxLayout;
    QPlainTextEdit *edit = new QPlainTextEdit;
    edit->setPlainText(k.text());
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    mid->addWidget(edit, 3);

    QVBoxLayout *right = new QVBoxLayout;
    QLabel *mapTitle = new QLabel(tx("Which songbook in the program is:", "Какой сборник в программе — это:", "Який збірник у програмі — це:"));
    mapTitle->setWordWrap(true);
    right->addWidget(mapTitle);
    QFormLayout *form = new QFormLayout;
    right->addLayout(form);
    QTextBrowser *report = new QTextBrowser;
    right->addWidget(report, 1);
    mid->addLayout(right, 2);
    v->addLayout(mid, 1);

    QDialogButtonBox *bb = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Save)->setText(tx("Save", "Сохранить", "Зберегти"));
    bb->button(QDialogButtonBox::Cancel)->setText(tx("Cancel", "Отмена", "Скасувати"));
    v->addWidget(bb);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);

    const auto books = songbooks();
    const QStringList allCodes = { QStringLiteral("ПС"), QStringLiteral("ПВ"), QStringLiteral("DE"), QStringLiteral("Ц"), QStringLiteral("РЗ") };
    const QMap<QString, QString> codeNames = {
        { QStringLiteral("ПС"), tx("ПС (Пісні Спасенних)", "ПС (Пісні Спасенних)", "ПС (Пісні Спасенних)") },
        { QStringLiteral("ПВ"), tx("ПВ (Песнь Возрождения)", "ПВ (Песнь Возрождения)", "ПВ (Песнь Возрождения)") },
        { QStringLiteral("DE"), tx("DE (German)", "DE (немецкие)", "DE (німецькі)") },
        { QStringLiteral("Ц"), tx("Ц (Церковні)", "Ц (Церковні)", "Ц (Церковні)") },
        { QStringLiteral("РЗ"), tx("РЗ (Різдвяна зустріч)", "РЗ (Різдвяна зустріч)", "РЗ (Різдвяна зустріч)") } };
    QMap<QString, QComboBox*> boxes;
    const QMap<QString, QString> start = completeMapping(k.mapping(), allCodes);
    for (const QString &c : allCodes)
    {
        QComboBox *b = new QComboBox;
        b->addItem(tx("— not in the program —", "— нет в программе —", "— немає в програмі —"), QString());
        for (const auto &bk : books)
            b->addItem(bk.second, bk.first);
        const int i = b->findData(start.value(c));
        b->setCurrentIndex(i > 0 ? i : 0);
        form->addRow(codeNames.value(c), b);
        boxes.insert(c, b);
    }

    auto mappingNow = [&]() {
        QMap<QString, QString> m;
        for (auto it = boxes.cbegin(); it != boxes.cend(); ++it)
            if (!it.value()->currentData().toString().isEmpty())
                m.insert(it.key(), it.value()->currentData().toString());
        return m;
    };

    // the check: how many songs were found, which are missing, which numbers have another song
    auto check = [&]() {
        const QMap<QString, QString> map = mappingNow();
        QList<KnownGroup> groups = parseKnownSongs(edit->toPlainText());
        resolveKnownTitles(groups, map);
        QHash<QString, QPair<QString, QString>> songs;   // "book:number" -> title, text
        QSqlQuery q;
        if (q.exec(QStringLiteral("SELECT songbook_id, number, title, song_text FROM Songs")))
            while (q.next())
                songs.insert(q.value(0).toString() + QLatin1Char(':') + q.value(1).toString(),
                             qMakePair(q.value(2).toString(), q.value(3).toString()));
        int entries = 0, found = 0;
        QMap<QString, int> perCode;
        QStringList missing, differ, noBook;
        for (const KnownGroup &g : groups)
            for (const KnownEntry &e : g.entries)
            {
                if (e.number <= 0)
                    continue;
                ++entries;
                ++perCode[e.code];
                const QString book = map.value(e.code);
                if (book.isEmpty())
                {
                    if (!noBook.contains(e.code))
                        noBook << e.code;
                    continue;
                }
                const QString key = book + QLatin1Char(':') + QString::number(e.number);
                if (!songs.contains(key))
                {
                    missing << QStringLiteral("%1 %2 %3").arg(e.code).arg(e.number).arg(e.title).toHtmlEscaped();
                    continue;
                }
                ++found;
                const auto &s = songs.value(key);
                if (e.code != QLatin1String("DE") && !e.title.isEmpty() && !titleFits(e.title, s.first, s.second))
                    differ << QStringLiteral("%1 %2: «%3» — %4 «%5»").arg(e.code).arg(e.number).arg(e.title,
                                tx("in the program", "в программе", "у програмі"), s.first).toHtmlEscaped();
            }
        QString html = QStringLiteral("<b>%1</b><br>").arg(tx("Songs in the list: %1", "Песен в списке: %1", "Пісень у списку: %1").arg(groups.size()));
        QStringList pc;
        for (auto it = perCode.cbegin(); it != perCode.cend(); ++it)
            pc << QStringLiteral("%1 %2").arg(it.key()).arg(it.value());
        html += pc.join(QStringLiteral(", ")) + QStringLiteral("<br>");
        html += tx("Found in the program: %1 of %2", "Найдено в программе: %1 из %2", "Знайдено в програмі: %1 з %2").arg(found).arg(entries) + QStringLiteral("<br>");
        if (!noBook.isEmpty())
            html += QStringLiteral("<br><span style='color:#b07d00'>%1 %2</span><br>")
                        .arg(tx("No songbook chosen for:", "Не выбран сборник для:", "Не вибрано збірник для:"), noBook.join(QStringLiteral(", ")));
        if (!differ.isEmpty())
            html += QStringLiteral("<br><b>%1</b> (%2)<br>%3<br>")
                        .arg(tx("Check these numbers", "Проверьте эти номера", "Перевірте ці номери")).arg(differ.size())
                        .arg(differ.mid(0, 40).join(QStringLiteral("<br>")));
        if (!missing.isEmpty())
            html += QStringLiteral("<br><b>%1</b> (%2)<br>%3")
                        .arg(tx("Not found in the program", "Не найдено в программе", "Не знайдено в програмі")).arg(missing.size())
                        .arg(missing.mid(0, 60).join(QStringLiteral("<br>")));
        report->setHtml(html);
    };
    QTimer recheck;
    recheck.setSingleShot(true);
    recheck.setInterval(400);
    connect(&recheck, &QTimer::timeout, &dlg, check);
    connect(edit, &QPlainTextEdit::textChanged, &recheck, qOverload<>(&QTimer::start));
    for (QComboBox *b : std::as_const(boxes))
        connect(b, &QComboBox::currentIndexChanged, &dlg, [&](int) { check(); });
    connect(pasteBtn, &QPushButton::clicked, &dlg, [&]() {
        const QString t = QApplication::clipboard()->text();
        if (!t.trimmed().isEmpty())
            edit->setPlainText(t);
    });
    connect(fileBtn, &QPushButton::clicked, &dlg, [&]() {
        const QString path = QFileDialog::getOpenFileName(&dlg, fileBtn->text(), QString(),
                                                          tx("Text (*.txt *.md);;All files (*)", "Текст (*.txt *.md);;Все файлы (*)", "Текст (*.txt *.md);;Усі файли (*)"));
        if (!path.isEmpty())
            edit->setPlainText(readText(path));
    });
    check();

    if (dlg.exec() != QDialog::Accepted)
        return;
    if (!k.save(edit->toPlainText(), mappingNow()))
    {
        QMessageBox::warning(this, dlg.windowTitle(), tx("The list could not be saved.", "Список не сохранился.", "Список не збережено."));
        return;
    }
    // for the other computers
    const QString shared = sharedKnownPath();
    if (!shared.isEmpty())
    {
        QFile f(shared);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(edit->toPlainText().toUtf8());
    }
    knownSongsChanged();
    statusBar()->showMessage(tx("Our church's song list saved: %1 songs.", "Список песен церкви сохранён: песен %1.",
                                "Список пісень церкви збережено: пісень %1.").arg(k.groups().size()), 10000);
}

// ---------------------------------------------------------------------------
// for the tablet
// ---------------------------------------------------------------------------

QJsonObject SoftProjector::knownJson(const QString &songbookId, int number) const
{
    QJsonObject o;
    const KnownGroup *g = KnownSongs::instance().find(songbookId, number);
    if (!g)
        return o;
    o.insert(QStringLiteral("key"), g->key);
    o.insert(QStringLiteral("section"), g->section);
    o.insert(QStringLiteral("refs"), KnownSongs::refs(*g));
    return o;
}

// the whole list by sections; each song with the versions found in the program (code, number, song id)
QJsonObject SoftProjector::remoteKnownSongs()
{
    QJsonObject out;
    const KnownSongs &k = KnownSongs::instance();
    QHash<QString, int> ids;   // "book:number" -> song id
    QHash<QString, QString> names;   // "book:number" -> title in the program
    QSqlQuery q;
    if (q.exec(QStringLiteral("SELECT id, songbook_id, number, title FROM Songs")))
        while (q.next())
        {
            const QString key = q.value(1).toString() + QLatin1Char(':') + q.value(2).toString();
            ids.insert(key, q.value(0).toInt());
            names.insert(key, q.value(3).toString());
        }
    QJsonArray sections;
    QJsonObject cur;
    QJsonArray songs;
    QString name;
    bool first = true;
    for (const KnownGroup &g : k.groups())
    {
        if (first || g.section != name)
        {
            if (!first)
            {
                cur.insert(QStringLiteral("songs"), songs);
                sections.append(cur);
            }
            cur = QJsonObject();
            songs = QJsonArray();
            name = g.section;
            cur.insert(QStringLiteral("name"), name);
            first = false;
        }
        QJsonObject s;
        s.insert(QStringLiteral("title"), g.title());
        s.insert(QStringLiteral("key"), g.key);
        QJsonArray versions;
        QString de;
        for (const KnownEntry &e : g.entries)
        {
            if (e.code == QLatin1String("DE"))
                de = e.title;
            if (e.number <= 0)
                continue;
            const QString book = k.songbookFor(e.code);
            QJsonObject ver;
            ver.insert(QStringLiteral("code"), e.code);
            ver.insert(QStringLiteral("number"), e.number);
            ver.insert(QStringLiteral("title"), e.title);
            const QString vkey = book + QLatin1Char(':') + QString::number(e.number);
            ver.insert(QStringLiteral("id"), book.isEmpty() ? 0 : ids.value(vkey, 0));
            if (!book.isEmpty() && names.contains(vkey))
                ver.insert(QStringLiteral("name"), names.value(vkey));
            versions.append(ver);
        }
        s.insert(QStringLiteral("versions"), versions);
        if (!de.isEmpty())
            s.insert(QStringLiteral("de"), de);
        songs.append(s);
    }
    if (!first)
    {
        cur.insert(QStringLiteral("songs"), songs);
        sections.append(cur);
    }
    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("sections"), sections);
    out.insert(QStringLiteral("count"), int(k.groups().size()));
    return out;
}
