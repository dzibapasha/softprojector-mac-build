// The church's list of known songs in the Songs tab: a line under the song title in the preview
// ("Sung here · key · section · ПС 93 · ПВ 658") and a box "Only our songs" for the list.

#include "../headers/songwidget.hpp"
#include "../headers/knownsongs.hpp"
#include "../headers/remoteserver.hpp"
#include "ui_songwidget.h"

#include <QCheckBox>
#include <QLabel>


void SongWidget::setupKnownUi()
{
    knownLabel = new QLabel(this);
    knownLabel->setWordWrap(true);
    knownLabel->setTextFormat(Qt::PlainText);
    knownLabel->hide();
    const int at = ui->verticalLayout_2->indexOf(ui->preview_label);
    ui->verticalLayout_2->insertWidget(at + 1, knownLabel);

    knownOnlyBox = new QCheckBox(this);
    const int at2 = ui->verticalLayout->indexOf(ui->comboBoxCategory);
    ui->verticalLayout->insertWidget(at2 + 1, knownOnlyBox);
    connect(knownOnlyBox, &QCheckBox::toggled, this, [this](bool on) { proxy_model->setKnownOnly(on); });
    retranslateKnown();
}

void SongWidget::retranslateKnown()
{
    if (!knownOnlyBox)
        return;
    const QString lang = knownLang;
    knownOnlyBox->setText(remoteText(lang, "★ Only the songs sung in our church", "★ Только песни, которые поём в церкви",
                                     "★ Лише пісні, які співаємо в церкві"));
    knownOnlyBox->setVisible(!KnownSongs::instance().isEmpty());
    updateKnownLabel(preview_song);
}

void SongWidget::updateKnownLabel(const Song &song)
{
    if (!knownLabel)
        return;
    const KnownSongs &k = KnownSongs::instance();
    if (k.isEmpty() || song.title.isEmpty())
    {
        knownLabel->hide();
        return;
    }
    const QString lang = knownLang;
    const KnownGroup *g = k.find(song.songbook_id, song.number);
    if (g)
    {
        QStringList t;
        t << remoteText(lang, "★ Sung in our church", "★ Поём в церкви", "★ Співаємо в церкві");
        if (!g->key.isEmpty())
            t << remoteText(lang, "key %1", "тональность %1", "тональність %1").arg(g->key);
        if (!g->section.isEmpty())
            t << g->section;
        const QString refs = KnownSongs::refs(*g);
        if (!refs.isEmpty())
            t << refs;
        knownLabel->setText(t.join(QStringLiteral(" · ")));
        knownLabel->setStyleSheet(QStringLiteral("color: #b07d00; font-weight: bold;"));
    }
    else
    {
        knownLabel->setText(remoteText(lang, "Not in our church's list: people may not know this song.",
                                       "Нет в списке нашей церкви: эту песню могут не знать.",
                                       "Немає у списку нашої церкви: цю пісню можуть не знати."));
        knownLabel->setStyleSheet(QStringLiteral("color: gray;"));
    }
    knownLabel->show();
}

void SongWidget::refreshKnown()
{
    songs_model->emitLayoutChanged();
    proxy_model->setKnownOnly(knownOnlyBox && knownOnlyBox->isChecked());
    retranslateKnown();
}
