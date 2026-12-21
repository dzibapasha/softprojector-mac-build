// Database management > Songbooks: "Up", "Down" and "Export all...".

#include "../headers/managedatadialog.hpp"
#include "../headers/softprojector.hpp"
#include "../headers/remoteserver.hpp"
#include "../headers/songbookorder.hpp"
#include "../headers/spdirs.hpp"
#include "ui_managedatadialog.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

static QString dialogLang(QWidget *w)
{
    // the dialog's parent is the main window, which knows the language of the program
    for (QWidget *p = w; p; p = p->parentWidget())
    {
        if (SoftProjector *sp = qobject_cast<SoftProjector *>(p))
            return sp->remoteLang();
    }
    return QStringLiteral("en");
}

void ManageDataDialog::setupSongbookExtras()
{
    songbookUpButton = new QPushButton(this);
    songbookDownButton = new QPushButton(this);
    songbookExportAllButton = new QPushButton(this);

    // after "Export..." in the column of songbook buttons
    const int at = ui->verticalLayout->indexOf(ui->export_songbook_pushButton);
    ui->verticalLayout->insertWidget(at + 1, songbookExportAllButton);
    ui->verticalLayout->insertWidget(at + 3, songbookUpButton);
    ui->verticalLayout->insertWidget(at + 4, songbookDownButton);

    connect(songbookUpButton, &QPushButton::clicked, this, [this]() { moveSongbook(-1); });
    connect(songbookDownButton, &QPushButton::clicked, this, [this]() { moveSongbook(+1); });
    connect(songbookExportAllButton, &QPushButton::clicked, this, &ManageDataDialog::exportAllSongbooks);

    // the same Up / Down for Bibles (the order of the lists in Settings and here)
    bibleUpButton = new QPushButton(this);
    bibleDownButton = new QPushButton(this);
    const int b = ui->verticalLayout_3->indexOf(ui->delete_bible_pushButton);
    ui->verticalLayout_3->insertWidget(b + 1, bibleUpButton);
    ui->verticalLayout_3->insertWidget(b + 2, bibleDownButton);
    connect(bibleUpButton, &QPushButton::clicked, this, [this]() { moveBible(-1); });
    connect(bibleDownButton, &QPushButton::clicked, this, [this]() { moveBible(+1); });
    retranslateSongbookExtras();
}

void ManageDataDialog::retranslateSongbookExtras()
{
    if (!songbookUpButton)
        return;
    const QString lang = dialogLang(this);
    songbookUpButton->setText(remoteText(lang, "Move up", "Выше ↑", "Вище ↑"));
    songbookDownButton->setText(remoteText(lang, "Move down", "Ниже ↓", "Нижче ↓"));
    songbookExportAllButton->setText(remoteText(lang, "Export all...", "Экспортировать все...", "Експортувати всі..."));
    songbookUpButton->setToolTip(remoteText(lang, "Move the selected songbook up. The order is used in the program and on the tablet.",
                                            "Поднять выбранный сборник. Этот порядок используется в программе и на планшете.",
                                            "Підняти вибраний збірник. Цей порядок використовується в програмі та на планшеті."));
    if (bibleUpButton)
    {
        bibleUpButton->setText(songbookUpButton->text());
        bibleDownButton->setText(remoteText(lang, "Move down", "Ниже ↓", "Нижче ↓"));
    }
    songbookDownButton->setToolTip(remoteText(lang, "Move the selected songbook down.", "Опустить выбранный сборник.", "Опустити вибраний збірник."));
}

void ManageDataDialog::moveSongbook(int delta)
{
    const int row = ui->songbookTableView->currentIndex().row();
    const int target = row + delta;
    if (row < 0 || target < 0 || target >= songbook_list.size())
        return;

    QStringList ids;
    for (const Songbook &b : std::as_const(songbook_list))
        ids << b.songbookId;
    ids.swapItemsAt(row, target);
    spSetSongbookOrder(ids);

    load_songbooks();
    ui->songbookTableView->selectRow(target);
    ui->songbookTableView->setFocus();
    reload_songbook = true;     // the main window reloads its songbook menu after the dialog closes
}

void ManageDataDialog::moveBible(int delta)
{
    const int row = ui->bibleTableView->currentIndex().row();
    const int target = row + delta;
    if (row < 0 || target < 0 || target >= bible_list.size())
        return;
    QStringList ids;
    for (const Bibles &b : std::as_const(bible_list))
        ids << b.bibleId;
    ids.swapItemsAt(row, target);
    spSetItemOrder(QStringLiteral("bibleOrder"), ids);
    load_bibles();
    ui->bibleTableView->selectRow(target);
    ui->bibleTableView->setFocus();
    reload_bible = true;
}

void ManageDataDialog::exportAllSongbooks()
{
    const QString lang = dialogLang(this);
    if (songbook_list.isEmpty())
        return;
    const QString dir = QFileDialog::getExistingDirectory(this,
        remoteText(lang, "Folder for all songbooks", "Папка для всех сборников", "Тека для всіх збірників"), spLastDir());
    if (dir.isEmpty())
        return;
    spRememberDir(dir);

    QStringList saved;
    QStringList used;
    for (int row = 0; row < songbook_list.size(); ++row)
    {
        QString name = clean(songbook_list.at(row).title);
        if (name.isEmpty())
            name = QStringLiteral("songbook %1").arg(row + 1);
        QString unique = name;
        for (int n = 2; used.contains(unique, Qt::CaseInsensitive); ++n)
            unique = QStringLiteral("%1 (%2)").arg(name).arg(n);
        used << unique;
        const QString path = dir + QLatin1Char('/') + unique + QStringLiteral(".sps");
        exportSongbook(path, row, true);
        saved << unique + QStringLiteral(".sps");
    }

    QMessageBox::information(this, remoteText(lang, "Export complete", "Экспорт завершён", "Експорт завершено"),
        remoteText(lang, "%1 songbooks were saved to:\n%2", "Сохранено сборников: %1\nПапка: %2", "Збережено збірників: %1\nТека: %2")
            .arg(saved.size()).arg(dir));
}
