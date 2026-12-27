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

#ifndef SOFTPROJECTOR_HPP
#define SOFTPROJECTOR_HPP

#include <QMainWindow>
#include <QJsonObject>
#include <QDateTime>
#include "songwidget.hpp"
#include "biblewidget.hpp"
#include "announcewidget.hpp"
#include "projectordisplayscreen.hpp"
#include "editwidget.hpp"
#include "bible.hpp"
#include "managedatadialog.hpp"
#include "mediacontrol.hpp"
#include "settingsdialog.hpp"
#include "songcounter.hpp"
#include "settings.hpp"
#include "printpreviewdialog.hpp"
#include "helpdialog.hpp"
#include "picturewidget.hpp"
#include "slideshow.hpp"
#include "mediawidget.hpp"
#include "videoinfo.hpp"
#include "slideshoweditor.hpp"
#include "schedule.hpp"

class QActionGroup;
class QAction;
class QMenu;
class QLabel;
class RemoteServer;

namespace Ui
{
class SoftProjectorClass;
}

enum PresentationType
{
    BIBLE,
    SONG,
    ANNOUCEMENT,
    PICTURE,
    VIDEO
};

class SoftProjector : public QMainWindow
{
    Q_OBJECT

public:
    SoftProjector(QWidget *parent = 0);
    ~SoftProjector();
    SongWidget *songWidget;
    BibleWidget *bibleWidget;
    AnnounceWidget *announceWidget;
    ManageDataDialog *manageDialog;
    EditWidget *editWidget;
    ProjectorDisplayScreen *pds1;
    ProjectorDisplayScreen *pds2;
    ProjectorDisplayScreen *pds3;
    ProjectorDisplayScreen *pds4;
    PictureWidget *pictureWidget;
    MediaWidget *mediaPlayer;
    MediaControl *mediaControls;

    bool showing; // whether we are currently showing to the projector
    Song current_song;
    int current_song_verse;
    Verse current_verse;
    Announcement currentAnnounce;
    QString version_string;
    Theme theme;
    Settings mySettings;

    SoftProjector *softProjector;

    // ---- Web remote support (implemented in softprojector_remote.cpp) ----
    // Used by RemoteServer. These call the same functions as the mouse and the keyboard.
    QJsonObject remoteState();
    QJsonObject remoteSongJsonById(int songId);
    QJsonObject remoteSongJsonFromPlan(int index);
    bool remoteShowSongById(int songId, int verse);
    // a song opened on a tablet is opened in the Songs tab too, so the operator sees it in advance
    bool remoteSelectSong(int songId, int verse, const QString &who);
    bool remoteShowPlanSong(int index, int verse);
    bool remoteScheduleAddSong(int songId);
    bool remoteScheduleGo(int index);
    void remoteNext();
    void remotePrev();
    void remoteShow();
    void remoteClear();
    QJsonObject remoteBibleBooks();
    QJsonObject remoteBibleChapter(const QString &book, int chapter);
    QJsonObject remoteBibleSearch(const QString &query);
    bool remoteShowBible(const QString &book, int chapter, int firstVerse, int lastVerse);
    bool remoteScheduleAddBible(const QString &book, int chapter, int firstVerse, int lastVerse);
    QJsonObject remoteSlideShows();
    QByteArray remoteSlideThumb(int showId, int index);
    bool remoteShowSlideShow(int showId, int index);
    bool remoteGoto(int index);
    QString remoteLang() const;   // "ru", "ua" or "en": the language of the program
    QJsonObject remoteAnnouncements();
    bool remoteShowAnnouncement(int id, int slide);
    QJsonObject remoteSongPreview(const QString &title, const QString &text);
    int remoteAddSong(const QString &title, const QString &text, QString *bookName);
    // a song typed or corrected on the tablet: blocks [{kind: verse|chorus|other, label, text}];
    // id 0 = a new song in "New songs", otherwise that song is changed. Returns the song id or 0.
    int remoteSaveSong(int id, const QString &title, const class QJsonArray &blocks, QString *bookName, QString *error);
    int remoteStoreNewSong(const QString &title, const QString &songText, QString *bookName);
    bool remoteDeleteSlideShow(int id, QString *name);
    bool remoteDeleteAnnouncement(int id, QString *title);
    // hints from the broadcast sound, for the tablet
    QJsonObject remoteVoice();
    QJsonObject remoteVoiceState();
    bool remoteVoiceListen(bool on, QString *error);
    void remoteShowQrCode();

public slots:
    void updateSetting(GeneralSettings &g,Theme &t, SlideShowSettings &ssets,
                       BibleVersionSettings &bsets, BibleVersionSettings &bsets2,
                       BibleVersionSettings &bsets3, BibleVersionSettings &bsets4);
    void saveSettings();
    void positionDisplayWindow();
    void updateScreen();

    void setWaitCursor();
    void setArrowCursor();
    void setAppDataDir(QDir d){appDataDir = d;}

private:
    Ui::SoftProjectorClass *ui;
    SettingsDialog *settingsDialog;
    HelpDialog *helpDialog;
    PresentationType pType = SONG;
    bool new_list;
    QActionGroup *languageGroup;
    QString languagePath;
    QTranslator translator;

    //For saving and opening schedule files
    //QString project_file_path;
    QString schedule_file_path;
    bool is_schedule_saved;
    QString cur_locale;
    bool isSingleScreen;
    bool hasDisplayScreen2;
    bool hasDisplayScreen3;
    bool hasDisplayScreen4;

    // shortcuts
    QShortcut *shpgUP;
    QShortcut *shpgDwn;
    QShortcut *shSart1;
    QShortcut *shSart2;

    // Pictures
    QList<SlideShowItem> pictureShowList;

    // video items
//    Phonon::SeekSlider *playerSlider;
//    Phonon::VolumeSlider *volumeSlider;
    VideoInfo currentVideo;
//    Phonon::AudioOutput *playerAudioOutput;

    // Schelude list
    QList<Schedule> schedule;
    QDir appDataDir;

    // Web remote
    bool remoteShowSong(Song song, int verse);
    void remoteGoToSlide(int index);
    void setupRemote();
    void retranslateRemote();
    void updateRemoteStatus();
    void setupPresentations();
    void retranslatePresentations();
    QMenu *presentationMenu = nullptr;
    QAction *presentationImportAction = nullptr;
    QAction *presentationDeleteAction = nullptr;
    RemoteServer *remoteServer = nullptr;
    QMenu *remoteMenu = nullptr;
    QAction *remoteSettingsAction = nullptr;
    QAction *remoteLockAction = nullptr;
    QAction *remoteFollowAction = nullptr;
    QAction *remoteQrAction = nullptr;
    QAction *remoteDevicesAction = nullptr;
    QAction *updateAction = nullptr;
    class QPushButton *updateNotice = nullptr;   // "update available" in the status bar
    int updateOffered = 0;                        // the build already offered in a window this session
    class SpUpdater *updater = nullptr;
    void setupUpdater();
    void retranslateUpdater();
    // shared songbook folder (softprojector_sync.cpp)
    void setupSync();
    void retranslateSync();
    void runSync(bool interactive, bool applyIncoming);
    void chooseSyncFolder();
    QMenu *syncMenu = nullptr;
    QAction *syncInfoAction = nullptr;
    QAction *syncChooseAction = nullptr;
    QAction *syncNowAction = nullptr;
    QAction *syncOffAction = nullptr;
    class QTimer *syncTimer = nullptr;
    int syncPending = 0;
    bool syncBusy = false;
    QString syncLastText;
    // problem reports (softprojector_report.cpp)
    void setupReports();
    void retranslateReports();
    void makeProblemReport();
    QAction *reportAction = nullptr;
public:
    bool remoteImportFiles(const QStringList &files, const QString &title, bool show,
                           int *showId, int *count, QString *error);
    bool remoteShowText(const QString &title, const QString &text, bool save, int *savedId);
    void showRemoteDevices();
    // verses shown on the screen now and just before (double click adds verses to a range)
    // hints from the broadcast sound (softprojector_voice.cpp)
    void setupVoice();
    void retranslateVoice();
    void voiceToggle(bool on);
    void voiceHeard(const QString &text);
    void voiceAddBibleHint(int bookId, int chapter, int verse, int to, bool read);
    void voiceAddSongHint(int songId, const QString &label);
    void voiceShowHint(class QListWidgetItem *item);
    bool voiceEnsureModel();
    void voiceFillDevices();
    class VoiceListener *voice = nullptr;
    class QDockWidget *voiceDock = nullptr;
    class QPushButton *voiceStartBtn = nullptr;
    class QPushButton *voiceShowBtn = nullptr;
    // "find and show": a new hint goes on the screen by itself (separately for the Bible and songs)
    class QCheckBox *voiceAutoBibleBox = nullptr;
    class QCheckBox *voiceAutoSongBox = nullptr;
    QString voiceLastHeard;
    int songVerseForHeard(int songId, const QString &heard);
    bool remoteVoiceAuto(int bible, int songs);
    class QComboBox *voiceDeviceBox = nullptr;
    class QComboBox *voiceLangBox = nullptr;
    class QProgressBar *voiceLevelBar = nullptr;
    class QLabel *voiceHeardLabel = nullptr;
    class QLabel *voiceDevLabel = nullptr;
    class QLabel *voiceLangLabel = nullptr;
    class QListWidget *voiceHintList = nullptr;
    QAction *voiceDockAction = nullptr;
    // service programs in the shared folder (softprojector_plans.cpp)
    void setupPlans();
    void retranslatePlans();
    void checkSharedPlans(bool atStart);
    void openPlanFile(const QString &path);
    QString plansFolder(bool create = false) const;
    QMenu *plansMenu = nullptr;
    QAction *planSaveSharedAction = nullptr;
    QAction *planOpenSharedAction = nullptr;
    QAction *planAutoOpenAction = nullptr;
    QAction *planNewerAction = nullptr;
    QString planNewerPath;
    QDateTime planOpenedTime;   // time stamp of the shared file that is open, as it was when read or written
    class QTimer *planTimer = nullptr;
    // the window opens as it was left (softprojector_layout.cpp)
    // the church's list of known songs (softprojector_known.cpp)
    void setupKnownSongs();
    void openKnownSongs();
    void retranslateKnownSongs();
    void knownSongsChanged();
    QJsonObject knownJson(const QString &songbookId, int number) const;
    QJsonObject remoteKnownSongs();
    class QAction *knownSongsAction = nullptr;
    void setupLayoutMemory();
    void setupDrawingMenu();
    void retranslateDrawingMenu();
    class QMenu *drawingMenu = nullptr;
    QList<class QAction*> drawingActions;
    void restoreLayout();
    void saveLayout();
    QString layoutKey(const QObject *o) const;
    QList<class QSplitter*> layoutSplitters() const;
    class QTimer *layoutSaveTimer = nullptr;
    bool layoutReady = false;
    // song statistics (softprojector_stats.cpp)
    void setupSongStats();
    void songStatsTick();
    void recordSongSung(const Song &song);
    void retranslateSongStats();
    void openSongStats();
    int statsSongId = 0;
    int statsSeconds = 0;
    bool statsWritten = false;
    void setupKeys();
    void retranslateKeys();
    void setOperatorTextSize(int points);
    int operatorNormalSize() const;
    int operatorTextSize = 0;
    QAction *biggerTextAction = nullptr;
    QAction *smallerTextAction = nullptr;
    QAction *normalTextAction = nullptr;
    QList<int> shownBibleRows;
    QList<int> prevShownBibleRows;
    void remoteTabletNote(const QString &ip, const QString &text);
private:
    QLabel *remoteStatusLabel = nullptr;

private slots:
    void showDisplayScreen(bool show);

    void applySetting(GeneralSettings &g, Theme &t, SlideShowSettings &s,
                      BibleVersionSettings &b1, BibleVersionSettings &b2,
                      BibleVersionSettings &b3, BibleVersionSettings &b4);
    void on_actionSong_Counter_triggered();
    void on_projectTab_currentChanged(int index);
    void updateEditActions();
    void on_actionNew_triggered();
    void on_actionEdit_triggered();
    void on_actionCopy_triggered();
    void on_actionDelete_triggered();
    void updateWindowText();
    void showBible();
    void showSong(int currentRow);
    void showAnnounce(int currentRow);
    void showPicture(int currentRow);
    void showVideo();

    void retranslateUis();
    void createLanguageActions();
    void switchLanguage(QAction *action);
    void on_actionDonate_triggered();
    void on_action_Help_triggered();
    void on_actionManage_Database_triggered();
    void on_actionAbout_triggered();
    void on_listShow_doubleClicked(QModelIndex index);
    void on_actionSettings_triggered();
    void newSong();
    void copySong();
    void editSong();
    void deleteSong();
    void newSlideShow();
    void editSlideShow();
    void deleteSlideShow();
    void addMediaToLibrary();
    void removeMediaFromLibrary();
    void newAnnouncement();
    void editAnnouncement();
    void copyAnnouncement();
    void deleteAnnoucement();
    void on_actionShow_triggered();
    void on_actionHide_triggered();
    void on_listShow_currentRowChanged(int currentRow);
    void on_actionClose_triggered();
    void setSongList(Song song, int row);
    void setAnnounceText(Announcement announce, int row);
    void setChapterList(QStringList chapter_list, QString caption, QItemSelection selectedItems);
    void setPictureList(QList<SlideShowItem> &image_list, int row, QString name);
    void setVideo(VideoInfo &video);
    void playVideo();
    void pauseVideo();
    void stopVideo();
    void setVideoPosition(qint64 position);
    void videoStopped();

    void on_listShow_itemSelectionChanged();
    void on_rbMultiVerse_toggled(bool checked);
    void on_actionPrint_triggered();
    void on_actionPrintSchedule_triggered();

    void nextSlide();
    void prevSlide();

    // schedule functions
    void on_actionScheduleAdd_triggered();
    void on_actionScheduleRemove_triggered();
    void on_actionScheduleClear_triggered();
    void addToShcedule(BibleHistory &b);
    void addToShcedule(Song &s);
    void addToShcedule(SlideShow &s);
    void addToShcedule(VideoInfo &v);
    void addToShcedule(Announcement &a);
    void reloadShceduleList();
    void on_listWidgetSchedule_doubleClicked(const QModelIndex &index);
    void on_listWidgetSchedule_itemSelectionChanged();
    void on_actionMoveScheduleTop_triggered();
    void on_actionMoveScheduleUp_triggered();
    void on_actionMoveScheduleDown_triggered();
    void on_actionMoveScheduleBottom_triggered();
    void on_actionNewSchedule_triggered();
    void on_actionOpenSchedule_triggered();
    void on_actionSaveSchedule_triggered();
    void on_actionSaveScheduleAs_triggered();
    void on_actionCloseSchedule_triggered();
    void openSchedule();
    void saveSchedule(bool overWrite);      // also safe for a file in the shared folder
    void saveScheduleFile(bool overWrite);  // writes schedule_file_path itself
    void saveScheduleNew(QSqlQuery &q);
    void saveScheduleItemNew(QSqlQuery &q, int scid, const BibleHistory &b);
    void saveScheduleItemNew(QSqlQuery &q, int scid, const Song &s);
    void saveScheduleItemNew(QSqlQuery &q, int scid, const SlideShow &s);
    void saveScheduleItemNew(QSqlQuery &q, int scid, const VideoInfo &v);
    void saveScheduleItemNew(QSqlQuery &q, int scid, const Announcement &a);
    void saveScheduleUpdate(QSqlQuery &q);
    void saveScheduleItemUpdate(QSqlQuery &q, int scid, const BibleHistory &b);
    void saveScheduleItemUpdate(QSqlQuery &q, int scid, const Song &s);
    void saveScheduleItemUpdate(QSqlQuery &q, int scid, const SlideShow &s);
    void saveScheduleItemUpdate(QSqlQuery &q, int scid, const VideoInfo &v);
    void saveScheduleItemUpdate(QSqlQuery &q, int scid, const Announcement &a);
    void openScheduleItem(QSqlQuery &q, const int scid, BibleHistory &b);
    void openScheduleItem(QSqlQuery &q, const int scid, Song &s);
    void openScheduleItem(QSqlQuery &q, const int scid, SlideShow &s);
    void openScheduleItem(QSqlQuery &q, const int scid, VideoInfo &v);
    void openScheduleItem(QSqlQuery &q, const int scid, Announcement &a);

    void on_actionClear_triggered();

    void on_actionCloseDisplay_triggered();
    void updateCloseDisplayButtons(bool isOn);

protected:
    void closeEvent(QCloseEvent *event);
    void keyPressEvent(QKeyEvent *event);
};

#endif // SOFTPROJECTOR_HPP
