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
