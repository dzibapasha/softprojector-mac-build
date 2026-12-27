// Web remote support for the song list (songs added from the tablet).

#include "../headers/songwidget.hpp"
#include "ui_songwidget.h"

void SongWidget::remoteAddSong(const Song &song, bool newSongbook)
{
    if (newSongbook)
    {
        // The songbook did not exist yet: reload the songbook menu and the song list.
        updateSongbooks();
        return;
    }
    // Added to the full list; the songbook filter of the list decides whether it is visible now.
    songs_model->addSong(song);
    allSongs.append(song);
}

bool SongWidget::openSong(int songId)
{
    if (songId <= 0)
        return false;
    int sourceRow = -1;
    for (int i = 0; i < songs_model->song_list.size(); ++i)
        if (songs_model->song_list.at(i).songID == songId)
        {
            sourceRow = i;
            break;
        }
    if (sourceRow < 0)
        return false;

    QModelIndex proxyIndex = proxy_model->mapFromSource(songs_model->index(sourceRow, 0));
    if (!proxyIndex.isValid())
    {
        // hidden by the search text or the songbook choice: show everything
        if (ui->pushButtonClearResults->isVisible())
            on_pushButtonClearResults_clicked();
        ui->lineEditSearch->clear();
        on_lineEditSearch_textEdited(QString());
        if (ui->songbook_menu->currentIndex() != 0)
            ui->songbook_menu->setCurrentIndex(0);
        proxyIndex = proxy_model->mapFromSource(songs_model->index(sourceRow, 0));
        if (!proxyIndex.isValid() && knownOnlyBox && knownOnlyBox->isChecked())
        {
            knownOnlyBox->setChecked(false);   // "only our church's songs" hid it
            proxyIndex = proxy_model->mapFromSource(songs_model->index(sourceRow, 0));
        }
    }
    if (proxyIndex.isValid())
    {
        ui->songs_view->selectRow(proxyIndex.row());
        ui->songs_view->scrollTo(proxyIndex, QAbstractItemView::PositionAtCenter);
    }
    sendToPreview(songs_model->song_list.at(sourceRow));
    isSongFromSchelude = false;
    updateButtonStates();
    return true;
}

void SongWidget::selectPreviewVerse(int row)
{
    if (row < 0 || row >= ui->listPreview->count())
        return;
    ui->listPreview->setCurrentRow(row);
    ui->listPreview->scrollToItem(ui->listPreview->item(row));
}
