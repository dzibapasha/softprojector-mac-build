/***************************************************************************
//
//    softProjector - an open source media projection software
//    Copyright (C) 2017  Vladislav Kobzar
//
//    This program is free software: you can redistribute it and/or modify
//    it under the terms of the GNU General Public License as published by
//    the Free Software Foundation version 3 of the License.
//
//    This program is distributed in the hope that it will be useful,
//    but WITHOUT ANY WARRANTY; without even the implied warranty of
//    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//    GNU General Public License for more details.
//
//    You should have received a copy of the GNU General Public License
//    along with this program.  If not, see <http://www.gnu.org/licenses/>.
//
***************************************************************************/

#ifndef BIBLEWIDGET_HPP
#define BIBLEWIDGET_HPP

#include <QWidget>
#include <QJsonObject>
#include <QButtonGroup>
#include <QtGui>
#include "bible.hpp"
#include "highlight.hpp"
#include "settings.hpp"

namespace Ui {
class BibleWidget;
}

class BibleWidget : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY(BibleWidget)
public:
    // "Smart search" is the last kind of search in the list (and the one chosen at start)
    int smartSearchIndex() const { return 5; }
    void setSmartSearchLabel(const QString &text);
    explicit BibleWidget(QWidget *parent = 0);
    virtual ~BibleWidget();
    Bible bible;
    QString getCurrentBook();

    // For optimization:
    QString currentBook;
    int currentChapter;
    QStringList currentChapterList;

    int getCurrentChapter();

    // ---- Web remote support (implemented in biblewidget_remote.cpp) ----
    QJsonObject remoteBooksJson();
    QJsonObject remoteChapterJson(const QString &bookName, int chapter);
    QJsonObject remoteSearchJson(const QString &query);
    // Selects verses in the Bible tab (like clicking them); call sendToProjector(true) afterwards to show them.
    bool remoteSelect(const QString &bookName, int chapter, int firstVerse, int lastVerse);

public slots:
    QByteArray getHiddenSplitterState();
    QByteArray getShownSplitterState();
    void setHiddenSplitterState(QByteArray& state);
    void setShownSplitterState(QByteArray& state);
    void loadBibles(QString initialId);
    void sendToProjector(bool add_to_history);
    void setSettings(BibleVersionSettings& sets);
    BibleHistory getCurrentVerse();
    void addToHistory(BibleHistory &b);
    void clearHistory();
    void setSelectedHistory(BibleHistory &b);
    bool isVerseSelected();
    void setBibleBookActive();
    void setBibleSearchActive();

protected:
    virtual void changeEvent(QEvent *e);

signals:
    void setWaitCursor();
    void setArrowCursor();
    void goLive(QStringList chapter_list, QString caption, QItemSelection selectItems);

private slots:
    void on_history_listWidget_doubleClicked(QModelIndex index);
    void on_history_listWidget_currentRowChanged(int currentRow);
    void on_search_results_list_doubleClicked(QModelIndex index);
    void on_search_results_list_currentRowChanged(int currentRow);
    void on_hide_result_button_clicked();
    void on_search_button_clicked();
    void on_chapter_ef_textChanged(QString new_string);
    void on_verse_ef_textChanged(QString new_string);
    void on_btnLive_clicked();
    void on_lineEditBook_textChanged(QString );
    void on_chapter_preview_list_doubleClicked(QModelIndex index);
    void on_chapter_preview_list_currentRowChanged(int currentRow);
    void on_listChapterNum_currentTextChanged(QString currentText);
    void on_listBook_currentTextChanged(QString currentText);
    void addToHistory();

private:
    BibleVersionSettings mySettings;
    Ui::BibleWidget *ui;
    HighlighterDelegate *highlight;
    QList<BibleSearch> search_results;
    QList<BibleHistory> history_items;
    QIntValidator *chapter_validator, *verse_validator;
    QByteArray hidden_splitter_state, shown_splitter_state;
    QButtonGroup search_type_buttongroup;

    // Web remote: a copy of the verse texts, for searching without touching the Bible tab
    struct RemoteBibleVerse
    {
        int book = 0;
        int chapter = 0;
        int verse = 0;
        QString text;
        QString textN;
    };
    QList<RemoteBibleVerse> remoteIndex;
    QString remoteIndexBibleId;
    qint64 remoteIndexChanges = -1;
};

#endif // BIBLEWIDGET_HPP
