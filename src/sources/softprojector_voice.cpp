// "Hints from the broadcast": the program listens to the sound of the service (the input that
// carries the broadcast mix), turns speech into text on this computer and suggests what to show:
//   - a Bible reference that was said ("от Иоанна, третья глава, шестнадцатый стих"),
//   - the verse that is being read, even without a reference, also from a Ukrainian Bible,
//   - a song that was announced ("песня номер 245") or is being sung.
// Nothing goes on the screen by itself: the operator double-clicks a hint (or presses Enter).

#include "../headers/softprojector.hpp"
#include "../headers/remoteserver.hpp"
#include "../headers/voicelistener.hpp"
#include "../headers/voicematch.hpp"
#include "../headers/biblesmartsearch.hpp"
#include <QDateTime>
#include "ui_softprojector.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QJsonArray>
#include <QJsonObject>
#include <QMediaDevices>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>
#include <cstdio>
#include <cmath>
#include <QEventLoop>
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QPermissions>
#endif

enum { HintBible = 1, HintSong = 2 };
enum { RoleKind = Qt::UserRole, RoleBook, RoleChapter, RoleVerse, RoleTo, RoleSong, RoleKey, RoleRead, RoleTime };

static QSettings voiceSettings()
{
    return QSettings(QStringLiteral("SoftProjector"), QStringLiteral("Voice"));
}

void SoftProjector::setupVoice()
{
    voice = new VoiceListener(this);
    voice->setLanguage(voiceSettings().value(QStringLiteral("language"), QStringLiteral("auto")).toString());

    voiceDock = new QDockWidget(this);
    voiceDock->setObjectName(QStringLiteral("voiceDock"));
    voiceDock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);
    QWidget *box = new QWidget(voiceDock);
    QVBoxLayout *v = new QVBoxLayout(box);
    v->setContentsMargins(6, 4, 6, 4);
    QHBoxLayout *row = new QHBoxLayout;
    voiceStartBtn = new QPushButton(box);
    voiceStartBtn->setCheckable(true);
    voiceDevLabel = new QLabel(box);
    voiceDeviceBox = new QComboBox(box);
    voiceDeviceBox->setMinimumWidth(220);
    voiceLangLabel = new QLabel(box);
    voiceLangBox = new QComboBox(box);
    voiceLevelBar = new QProgressBar(box);
    voiceLevelBar->setRange(0, 100);
    voiceLevelBar->setTextVisible(false);
    voiceLevelBar->setMaximumWidth(120);
    voiceLevelBar->setMaximumHeight(12);
    voiceShowBtn = new QPushButton(box);
    row->addWidget(voiceStartBtn);
    row->addWidget(voiceDevLabel);
    row->addWidget(voiceDeviceBox, 1);
    row->addWidget(voiceLangLabel);
    row->addWidget(voiceLangBox);
    row->addWidget(voiceLevelBar);
    row->addStretch();
    row->addWidget(voiceShowBtn);
    v->addLayout(row);
    // only find, or find and put on the screen at once
    QHBoxLayout *autoRow = new QHBoxLayout;
    voiceAutoBibleBox = new QCheckBox(box);
    voiceAutoSongBox = new QCheckBox(box);
    voiceAutoBibleBox->setChecked(voiceSettings().value(QStringLiteral("autoBible"), false).toBool());
    voiceAutoSongBox->setChecked(voiceSettings().value(QStringLiteral("autoSongs"), false).toBool());
    connect(voiceAutoBibleBox, &QCheckBox::toggled, this, [](bool on) { voiceSettings().setValue(QStringLiteral("autoBible"), on); });
    connect(voiceAutoSongBox, &QCheckBox::toggled, this, [](bool on) { voiceSettings().setValue(QStringLiteral("autoSongs"), on); });
    autoRow->addWidget(voiceAutoBibleBox);
    autoRow->addSpacing(16);
    autoRow->addWidget(voiceAutoSongBox);
    autoRow->addStretch();
    v->addLayout(autoRow);
    voiceHeardLabel = new QLabel(box);
    voiceHeardLabel->setStyleSheet(QStringLiteral("color: gray;"));
    voiceHeardLabel->setWordWrap(false);
    voiceHeardLabel->setMinimumWidth(100);
    v->addWidget(voiceHeardLabel);
    voiceHintList = new QListWidget(box);
    voiceHintList->setMinimumHeight(90);
    QFont f = voiceHintList->font();
    f.setPointSize(f.pointSize() + 2);
    voiceHintList->setFont(f);
    v->addWidget(voiceHintList, 1);
    voiceDock->setWidget(box);
    addDockWidget(Qt::BottomDockWidgetArea, voiceDock);
    voiceDock->setVisible(voiceSettings().value(QStringLiteral("dockVisible"), false).toBool());

    voiceDockAction = voiceDock->toggleViewAction();
    voiceDockAction->setMenuRole(QAction::NoRole);
    ui->menuSongs->addSeparator();
    ui->menuSongs->addAction(voiceDockAction);
    connect(voiceDock, &QDockWidget::visibilityChanged, this, [](bool vis) {
        voiceSettings().setValue(QStringLiteral("dockVisible"), vis);
    });

    voiceFillDevices();
    connect(voiceDeviceBox, &QComboBox::activated, this, [this](int) {
        voiceSettings().setValue(QStringLiteral("device"), voiceDeviceBox->currentData().toByteArray());
        if (voice->isRunning())
            voiceToggle(true); // restart on the new input
    });
    connect(voiceLangBox, &QComboBox::activated, this, [this](int) {
        const QString l = voiceLangBox->currentData().toString();
        voice->setLanguage(l);
        voiceSettings().setValue(QStringLiteral("language"), l);
    });
    connect(voiceStartBtn, &QPushButton::toggled, this, &SoftProjector::voiceToggle);
    connect(voiceShowBtn, &QPushButton::clicked, this, [this]() {
        if (voiceHintList->currentItem())
            voiceShowHint(voiceHintList->currentItem());
    });
    connect(voiceHintList, &QListWidget::itemDoubleClicked, this, &SoftProjector::voiceShowHint);
    connect(voiceHintList, &QListWidget::itemActivated, this, &SoftProjector::voiceShowHint);
    // one click: the verse is opened in the Bible tab, the song in the Songs tab (not on the screen yet)
    connect(voiceHintList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        if (it && it->data(RoleKind).toInt() == HintSong)
        {
            ui->projectTab->setCurrentWidget(songWidget);
            songWidget->openSong(it->data(RoleSong).toInt());
        }
        else if (it && it->data(RoleKind).toInt() == HintBible)
        {
            ui->projectTab->setCurrentWidget(bibleWidget);
            const int verse = qMax(1, it->data(RoleVerse).toInt());
            bibleWidget->remoteSelect(it->data(RoleBook).toString(), it->data(RoleChapter).toInt(), verse,
                                      qMax(verse, it->data(RoleTo).toInt()));
        }
    });

    connect(voice, &VoiceListener::level, this, [this](float rms) {
        voiceLevelBar->setValue(qBound(0, int(std::sqrt(double(rms)) * 140), 100));
    });
    connect(voice, &VoiceListener::text, this, &SoftProjector::voiceHeard);
    connect(voice, &VoiceListener::modelLoaded, this, [this](bool ok, const QString &error) {
        const QString lang = remoteLang();
        if (ok)
            voiceHeardLabel->setText(remoteText(lang, "Listening...", "Слушаю...", "Слухаю..."));
        else
        {
            voiceHeardLabel->setText(error);
            voiceStartBtn->setChecked(false);
        }
    });

    // Test hooks for the build server
    const QString testText = qEnvironmentVariable("SOFTPROJECTOR_VOICE_TEST_TEXT");
    const QString testWav = qEnvironmentVariable("SOFTPROJECTOR_VOICE_TEST_WAV");
    auto printHints = [this]() {
        for (int i = voiceHintList->count() - 1; i >= 0; --i)
            std::fprintf(stderr, "VOICE HINT: %s\n", voiceHintList->item(i)->text().toUtf8().constData());
        const QJsonObject live = remoteState().value(QStringLiteral("live")).toObject();
        std::fprintf(stderr, "VOICE LIVE: %s | %s\n", live.value(QStringLiteral("type")).toString().toUtf8().constData(),
                     live.value(QStringLiteral("title")).toString().toUtf8().constData());
        std::fflush(stderr);
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
    };
    if (!testText.isEmpty())
    {
        QTimer::singleShot(2500, this, [this, testText, printHints]() {
            for (const QString &line : testText.split(QLatin1Char('|')))
                voiceHeard(line);
            printHints();
        });
    }
    else if (!testWav.isEmpty())
    {
        connect(voice, &VoiceListener::text, this, [](const QString &t) {
            std::fprintf(stderr, "VOICE HEARD: %s\n", t.toUtf8().constData());
            std::fflush(stderr);
        });
        connect(voice, &VoiceListener::fileDone, this, printHints);
        connect(voice, &VoiceListener::modelLoaded, this, [](bool ok, const QString &e) {
            std::fprintf(stderr, "VOICE MODEL: %s %s\n", ok ? "ok" : "failed", e.toUtf8().constData());
            std::fflush(stderr);
            if (!ok)
                QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        });
        QTimer::singleShot(2500, this, [this, testWav]() {
            QString err;
            if (!voice->startFile(testWav, &err))
            {
                std::fprintf(stderr, "VOICE FILE: %s\n", err.toUtf8().constData());
                QCoreApplication::quit();
            }
        });
    }
}

void SoftProjector::voiceFillDevices()
{
    const QByteArray saved = voiceSettings().value(QStringLiteral("device")).toByteArray();
    voiceDeviceBox->clear();
    const QList<QAudioDevice> inputs = QMediaDevices::audioInputs();
    int sel = -1;
    for (const QAudioDevice &d : inputs)
    {
        voiceDeviceBox->addItem(d.description(), d.id());
        if (d.id() == saved)
            sel = voiceDeviceBox->count() - 1;
        else if (sel < 0 && saved.isEmpty() && d.isDefault())
            sel = voiceDeviceBox->count() - 1;
    }
    if (sel >= 0)
        voiceDeviceBox->setCurrentIndex(sel);
}

void SoftProjector::retranslateVoice()
{
    if (!voiceDock)
        return;
    const QString lang = remoteLang();
    voiceDock->setWindowTitle(remoteText(lang, "Hints from the broadcast sound", "Подсказки по звуку эфира", "Підказки за звуком ефіру"));
    voiceDockAction->setText(voiceDock->windowTitle());
    voiceStartBtn->setText(voiceStartBtn->isChecked() ? remoteText(lang, "■ Stop listening", "■ Не слушать", "■ Не слухати")
                                                      : remoteText(lang, "● Listen", "● Слушать эфир", "● Слухати ефір"));
    voiceDevLabel->setText(remoteText(lang, "Sound:", "Звук:", "Звук:"));
    voiceLangLabel->setText(remoteText(lang, "Speech:", "Речь:", "Мова:"));
    const QString cur = voice->language();
    voiceLangBox->clear();
    voiceLangBox->addItem(remoteText(lang, "Automatic", "Автоматически", "Автоматично"), QStringLiteral("auto"));
    voiceLangBox->addItem(QStringLiteral("Русский"), QStringLiteral("ru"));
    voiceLangBox->addItem(QStringLiteral("Українська"), QStringLiteral("uk"));
    voiceLangBox->setCurrentIndex(qMax(0, voiceLangBox->findData(cur)));
    voiceShowBtn->setText(remoteText(lang, "Show on screen", "На экран", "На екран"));
    voiceAutoBibleBox->setText(remoteText(lang, "Bible: find and show on the screen", "Библия: найти и сразу на экран",
                                          "Біблія: знайти й одразу на екран"));
    voiceAutoSongBox->setText(remoteText(lang, "Songs: find and show on the screen", "Песни: найти и сразу на экран",
                                         "Пісні: знайти й одразу на екран"));
    const QString autoTip = remoteText(lang, "Off: the hint only appears in the list. On: a new hint goes on the screen by itself.",
                                       "Выключено: подсказка только появляется в списке. Включено: новая подсказка сама выводится на экран.",
                                       "Вимкнено: підказка лише з'являється у списку. Увімкнено: нова підказка сама виводиться на екран.");
    voiceAutoBibleBox->setToolTip(autoTip);
    voiceAutoSongBox->setToolTip(autoTip);
    voiceHintList->setToolTip(remoteText(lang, "One click opens the verse in the Bible tab; double click (or Enter) puts it on the screen.",
                                         "Одно нажатие открывает стих во вкладке «Библия»; двойное нажатие (или Enter) — на экран.",
                                         "Одне натискання відкриває вірш у вкладці «Біблія»; подвійне (або Enter) — на екран."));
    if (!voice->isRunning() && voiceHeardLabel->text().isEmpty())
        voiceHeardLabel->setText(VoiceListener::available()
            ? remoteText(lang, "Choose the input that carries the broadcast sound and press \"Listen\".",
                         "Выберите вход, на который приходит звук эфира, и нажмите «Слушать эфир».",
                         "Виберіть вхід, на який приходить звук ефіру, і натисніть «Слухати ефір».")
            : remoteText(lang, "Speech recognition is not part of this build.",
                         "В этой сборке нет распознавания речи.", "У цій збірці немає розпізнавання мовлення."));
}

// The speech model (about 550 MB) is downloaded once, the first time listening is switched on.
bool SoftProjector::voiceEnsureModel()
{
    const QString path = VoiceListener::modelPath();
    if (QFileInfo(path).size() >= VoiceListener::modelMinBytes())
        return true;
    const QString lang = remoteLang();
    if (QMessageBox::question(this, voiceDock->windowTitle(),
            remoteText(lang, "To understand speech, the program needs a speech model (about 550 MB). It is downloaded once and then works without the internet. Download it now?",
                       "Чтобы понимать речь, программе нужна модель распознавания (около 550 МБ). Она скачивается один раз и потом работает без интернета. Скачать сейчас?",
                       "Щоб розуміти мовлення, програмі потрібна модель розпізнавання (близько 550 МБ). Вона завантажується один раз і потім працює без інтернету. Завантажити зараз?"))
        != QMessageBox::Yes)
        return false;

    QDir().mkpath(QFileInfo(path).absolutePath());
    const QString part = path + QStringLiteral(".part");
    QFile file(part);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    QNetworkAccessManager net;
    QNetworkRequest req{ QUrl(VoiceListener::modelUrl()) };
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "SoftProjector");
    QNetworkReply *reply = net.get(req);
    QProgressDialog progress(remoteText(lang, "Downloading the speech model...", "Скачивание модели распознавания...", "Завантаження моделі розпізнавання..."),
                             remoteText(lang, "Cancel", "Отмена", "Скасувати"), 0, 100, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    QObject::connect(reply, &QNetworkReply::readyRead, &progress, [&]() { file.write(reply->readAll()); });
    QObject::connect(reply, &QNetworkReply::downloadProgress, &progress, [&](qint64 got, qint64 total) {
        if (total > 0)
            progress.setValue(int(got * 100 / total));
        progress.setLabelText(remoteText(lang, "Downloading the speech model... %1 MB", "Скачивание модели распознавания... %1 МБ",
                                         "Завантаження моделі розпізнавання... %1 МБ").arg(got / (1024 * 1024)));
    });
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
    loop.exec();
    file.write(reply->readAll());
    file.close();
    const bool ok = reply->error() == QNetworkReply::NoError && QFileInfo(part).size() >= VoiceListener::modelMinBytes();
    reply->deleteLater();
    progress.close();
    if (!ok)
    {
        QFile::remove(part);
        if (!progress.wasCanceled())
            QMessageBox::warning(this, voiceDock->windowTitle(),
                remoteText(lang, "The download did not succeed. Check the internet connection and try again.",
                           "Скачать не получилось. Проверьте интернет и попробуйте ещё раз.",
                           "Завантажити не вдалося. Перевірте інтернет і спробуйте ще раз."));
        return false;
    }
    QFile::remove(path);
    return QFile::rename(part, path);
}

void SoftProjector::voiceToggle(bool on)
{
    const QString lang = remoteLang();
    if (!on)
    {
        voice->stop();
        voiceLevelBar->setValue(0);
        retranslateVoice();
        return;
    }
    if (!VoiceListener::available())
    {
        voiceStartBtn->setChecked(false);
        retranslateVoice();
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    QMicrophonePermission mic;
    switch (qApp->checkPermission(mic))
    {
    case Qt::PermissionStatus::Undetermined:
        qApp->requestPermission(mic, this, [this](const QPermission &p) {
            if (p.status() == Qt::PermissionStatus::Granted)
                voiceToggle(true);
            else
                voiceStartBtn->setChecked(false);
        });
        return;
    case Qt::PermissionStatus::Denied:
        voiceStartBtn->setChecked(false);
        QMessageBox::information(this, voiceDock->windowTitle(),
            remoteText(lang, "The program may not use sound inputs. Allow it in System Settings > Privacy & Security > Microphone.",
                       "Программе запрещено слушать звук. Разрешите в Системных настройках → Конфиденциальность и безопасность → Микрофон.",
                       "Програмі заборонено слухати звук. Дозвольте в Системних параметрах → Конфіденційність і безпека → Мікрофон."));
        return;
    default:
        break;
    }
#endif
    if (!voiceEnsureModel())
    {
        voiceStartBtn->setChecked(false);
        return;
    }
    QString err;
    voiceHeardLabel->setText(remoteText(lang, "Loading the speech model...", "Загрузка модели распознавания...", "Завантаження моделі розпізнавання..."));
    if (!voice->start(voiceDeviceBox->currentData().toByteArray(), &err))
    {
        voiceStartBtn->setChecked(false);
        voiceHeardLabel->setText(remoteText(lang, "This sound input cannot be opened. Check System Settings > Privacy & Security > Microphone: SoftProjector must be on.",
                                            "Этот звуковой вход не открывается. Проверьте: Системные настройки → Конфиденциальность и безопасность → Микрофон — SoftProjector должен быть включён.",
                                            "Цей звуковий вхід не відкривається. Перевірте: Системні параметри → Конфіденційність і безпека → Мікрофон — SoftProjector має бути увімкнений."));
        voiceHeardLabel->setWordWrap(true);
        return;
    }
    retranslateVoice();
}

void SoftProjector::voiceHeard(const QString &text)
{
    if (text.trimmed().isEmpty())
        return;
    // words whisper is known to invent over music or noise
    static const QStringList junk = { QStringLiteral("субтитры"), QStringLiteral("продолжение следует"), QStringLiteral("dimatorzok"),
                                      QStringLiteral("редактор субтитров"), QStringLiteral("спасибо за просмотр"), QStringLiteral("подписывайтесь") };
    const QString low = text.toLower();
    for (const QString &j : junk)
        if (low.contains(j))
            return;

    QString shown = text;
    if (shown.size() > 160)
        shown = QStringLiteral("…") + shown.right(160);
    voiceHeardLabel->setText(shown);
    voiceLastHeard = text;

    for (const SpokenRef &r : findSpokenRefs(text))
        voiceAddBibleHint(r.bookId, r.chapter, r.verse, r.to, false);
    double score = 0;
    SpokenRef near;
    if (QListWidgetItem *top = voiceHintList->count() ? voiceHintList->item(0) : nullptr)
    {
        if (top->data(RoleKind).toInt() == HintBible)
        {
            for (const BibleBook &b : std::as_const(bibleWidget->bible.books))
                if (b.book == top->data(RoleBook).toString())
                    near.bookId = b.bookId.toInt();
            near.chapter = top->data(RoleChapter).toInt();
            near.verse = qMax(1, top->data(RoleVerse).toInt());
            near.to = qMax(near.verse, top->data(RoleTo).toInt());
        }
    }
    // Following a reading: the place is known, so only the start of the next verse is awaited;
    // as soon as its first words are heard, the hint (and the screen, if switched on) moves on.
    bool followed = false;
    if (near.bookId && near.verse > 0)
    {
        const QListWidgetItem *top = voiceHintList->item(0);
        const qint64 age = QDateTime::currentMSecsSinceEpoch() - top->data(RoleTime).toLongLong();
        if (age < 90000)
        {
            const int next = smartBibleFollow(text, near.bookId, near.chapter, near.to, 3);
            if (next > 0)
            {
                voiceAddBibleHint(near.bookId, near.chapter, next, next, true);
                followed = true;
            }
        }
    }
    const SpokenRef read = followed ? SpokenRef() : findReadVerse(text, &score, near);
    if (read.bookId)
        voiceAddBibleHint(read.bookId, read.chapter, read.verse, read.to, true);
    if (remoteServer)
        for (const auto &s : remoteServer->voiceSongs(text))
            voiceAddSongHint(s.first, s.second);
}

void SoftProjector::voiceAddBibleHint(int bookId, int chapter, int verse, int to, bool read)
{
    QString bookName;
    for (const BibleBook &b : std::as_const(bibleWidget->bible.books))
        if (b.bookId.toInt() == bookId)
            bookName = b.book;
    if (bookName.isEmpty())
        return;
    if (to < verse)
        to = verse;

    // the next verse read aloud extends the hint before it ("3:16" -> "3:16-17")
    QListWidgetItem *top = voiceHintList->count() ? voiceHintList->item(0) : nullptr;
    if (read && top && top->data(RoleKind).toInt() == HintBible && top->data(RoleVerse).toInt() > 0
        && top->data(RoleBook).toString() == bookName && top->data(RoleChapter).toInt() == chapter
        && verse >= top->data(RoleVerse).toInt() && verse <= top->data(RoleTo).toInt() + 1)
    {
        if (verse <= top->data(RoleTo).toInt())
        {
            top->setData(RoleTime, QDateTime::currentMSecsSinceEpoch()); // still being read
            return; // the same verse again
        }
        to = verse;
        verse = top->data(RoleVerse).toInt();
        delete voiceHintList->takeItem(0);
    }

    const QString key = QStringLiteral("b:%1:%2:%3:%4").arg(bookName).arg(chapter).arg(verse).arg(to);
    for (int i = 0; i < voiceHintList->count(); ++i)
    {
        if (voiceHintList->item(i)->data(RoleKey).toString() == key)
        {
            voiceHintList->item(i)->setData(RoleTime, QDateTime::currentMSecsSinceEpoch());
            if (i == 0)
                return;
            voiceHintList->insertItem(0, voiceHintList->takeItem(i)); // heard again: to the top
            return;
        }
    }

    QString ref = verse > 0 ? QStringLiteral("%1 %2:%3").arg(bookName).arg(chapter).arg(verse) : QStringLiteral("%1 %2").arg(bookName).arg(chapter);
    if (to > verse)
        ref += QStringLiteral("-%1").arg(to);
    QString text;
    for (const BibleVerse &bv : std::as_const(bibleWidget->bible.operatorBible))
    {
        if (bv.book == bookId && bv.chapter == chapter && bv.verseNumber == qMax(1, verse))
        {
            text = bv.verseText;
            break;
        }
    }
    if (text.size() > 90)
        text = text.left(90) + QStringLiteral("…");
    const QString lang = remoteLang();
    const QString how = read ? remoteText(lang, "being read", "читают", "читають") : remoteText(lang, "said", "назвали", "назвали");
    QListWidgetItem *it = new QListWidgetItem(QStringLiteral("📖  %1   (%2)   %3").arg(ref, how, text));
    it->setData(RoleKind, HintBible);
    it->setData(RoleBook, bookName);
    it->setData(RoleChapter, chapter);
    it->setData(RoleVerse, verse);
    it->setData(RoleTo, to);
    it->setData(RoleKey, key);
    it->setData(RoleRead, read);
    it->setData(RoleTime, QDateTime::currentMSecsSinceEpoch());
    voiceHintList->insertItem(0, it);
    while (voiceHintList->count() > 8)
        delete voiceHintList->takeItem(voiceHintList->count() - 1);
    voiceHintList->setCurrentRow(0);

    // "find and show": while a passage is read, the verse being read now; when one is named, the named verses.
    // A whole chapter ("Иоанна 3") is only offered: which verse is not known.
    if (voiceAutoBibleBox && voiceAutoBibleBox->isChecked() && verse > 0)
    {
        const int from = read ? to : verse;
        if (remoteShowBible(bookName, chapter, from, to))
            statusBar()->showMessage(remoteText(lang, "Shown by itself from the sound: %1", "Показано само по звуку: %1",
                                                "Показано само за звуком: %1").arg(ref), 8000);
    }
}

void SoftProjector::voiceAddSongHint(int songId, const QString &label)
{
    const QString key = QStringLiteral("s:%1").arg(songId);
    for (int i = 0; i < voiceHintList->count(); ++i)
    {
        if (voiceHintList->item(i)->data(RoleKey).toString() == key)
        {
            if (i > 0)
                voiceHintList->insertItem(0, voiceHintList->takeItem(i));
            return;
        }
    }
    QListWidgetItem *it = new QListWidgetItem(QStringLiteral("🎵  %1").arg(label));
    it->setData(RoleKind, HintSong);
    it->setData(RoleSong, songId);
    it->setData(RoleKey, key);
    voiceHintList->insertItem(0, it);
    while (voiceHintList->count() > 8)
        delete voiceHintList->takeItem(voiceHintList->count() - 1);
    voiceHintList->setCurrentRow(0);

    // "find and show": a song that is not on the screen yet goes there, at the verse being sung
    // (verse 1 when only its number was announced). A song already on the screen is left alone.
    if (voiceAutoSongBox && voiceAutoSongBox->isChecked() && !(pType == SONG && current_song.songID == songId))
    {
        if (remoteShowSongById(songId, songVerseForHeard(songId, voiceLastHeard)))
            statusBar()->showMessage(remoteText(remoteLang(), "Shown by itself from the sound: %1", "Показано само по звуку: %1",
                                                "Показано само за звуком: %1").arg(label), 8000);
    }
}

// Which verse of the song has the most of the words just heard (0 when none clearly does).
static QStringList voiceWords(const QString &t)
{
    QString s = t.toLower();
    s.replace(QChar(0x0451), QChar(0x0435));   // ё -> е
    QString clean;
    clean.reserve(s.size());
    for (const QChar c : std::as_const(s))
        clean += c.isLetter() ? c : QLatin1Char(' ');
    QStringList out;
    for (const QString &w : clean.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (w.size() >= 3)
            out << w;
    return out;
}

int SoftProjector::songVerseForHeard(int songId, const QString &heard)
{
    const QStringList said = voiceWords(heard);
    if (said.size() < 4)
        return 0;
    SongDatabase db;
    Song song = db.getSong(songId);
    const QStringList verses = song.getSongTextList();
    int best = 0, bestScore = 0;
    for (int i = 0; i < verses.size(); ++i)
    {
        const QStringList vw = voiceWords(verses.at(i));
        int score = 0;
        for (const QString &w : said)
            if (vw.contains(w))
                ++score;
        if (score > bestScore)
        {
            bestScore = score;
            best = i;
        }
    }
    return bestScore >= 4 ? best : 0;
}

void SoftProjector::voiceShowHint(QListWidgetItem *item)
{
    if (!item)
        return;
    if (item->data(RoleKind).toInt() == HintBible)
    {
        const int verse = qMax(1, item->data(RoleVerse).toInt());
        remoteShowBible(item->data(RoleBook).toString(), item->data(RoleChapter).toInt(), verse,
                        qMax(verse, item->data(RoleTo).toInt()));
    }
    else if (item->data(RoleKind).toInt() == HintSong)
        remoteShowSongById(item->data(RoleSong).toInt(), 0);
}

// ---------------------------------------------------------------------------
// The same hints on the tablet (web remote)
// ---------------------------------------------------------------------------

QJsonObject SoftProjector::remoteVoiceState()
{
    QJsonObject o;
    o.insert(QStringLiteral("available"), VoiceListener::available());
    o.insert(QStringLiteral("on"), voiceStartBtn && voiceStartBtn->isChecked());
    o.insert(QStringLiteral("autoBible"), voiceAutoBibleBox && voiceAutoBibleBox->isChecked());
    o.insert(QStringLiteral("autoSongs"), voiceAutoSongBox && voiceAutoSongBox->isChecked());
    QStringList keys;
    if (voiceHintList)
        for (int i = 0; i < voiceHintList->count(); ++i)
            keys << voiceHintList->item(i)->data(RoleKey).toString();
    o.insert(QStringLiteral("sig"), QString::number(qHash(keys.join(QLatin1Char('|'))), 36));
    return o;
}

QJsonObject SoftProjector::remoteVoice()
{
    QJsonObject o = remoteVoiceState();
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("model"), QFileInfo(VoiceListener::modelPath()).size() >= VoiceListener::modelMinBytes());
    QJsonArray hints;
    if (voiceHintList)
    {
        for (int i = 0; i < voiceHintList->count(); ++i)
        {
            const QListWidgetItem *it = voiceHintList->item(i);
            QJsonObject h;
            QString text = it->text();
            // the program's list starts each line with a picture (📖 / 🎵): the tablet draws its own
            const int sp = text.indexOf(QLatin1Char(' '));
            if (sp > 0 && sp <= 3)
                text = text.mid(sp).trimmed();
            h.insert(QStringLiteral("text"), text);
            if (it->data(RoleKind).toInt() == HintBible)
            {
                h.insert(QStringLiteral("kind"), QStringLiteral("bible"));
                h.insert(QStringLiteral("book"), it->data(RoleBook).toString());
                h.insert(QStringLiteral("chapter"), it->data(RoleChapter).toInt());
                h.insert(QStringLiteral("verse"), it->data(RoleVerse).toInt());
                h.insert(QStringLiteral("to"), it->data(RoleTo).toInt());
            }
            else
            {
                h.insert(QStringLiteral("kind"), QStringLiteral("song"));
                h.insert(QStringLiteral("songId"), it->data(RoleSong).toInt());
            }
            hints.append(h);
        }
    }
    o.insert(QStringLiteral("hints"), hints);
    return o;
}

bool SoftProjector::remoteVoiceListen(bool on, QString *error)
{
    if (!voiceStartBtn || !VoiceListener::available())
    {
        if (error)
            *error = QStringLiteral("unavailable");
        return false;
    }
    // The 550 MB model is downloaded only on the computer (it asks first).
    if (on && QFileInfo(VoiceListener::modelPath()).size() < VoiceListener::modelMinBytes())
    {
        if (error)
            *error = QStringLiteral("model");
        return false;
    }
    if (voiceStartBtn->isChecked() != on)
        voiceStartBtn->setChecked(on);   // the same as the button in the program
    if (on && voiceDock && !voiceDock->isVisible())
        voiceDock->show();
    return true;
}

// The two switches from the tablet: -1 leaves a switch as it is.
bool SoftProjector::remoteVoiceAuto(int bible, int songs)
{
    if (!voiceAutoBibleBox || !voiceAutoSongBox)
        return false;
    if (bible >= 0)
        voiceAutoBibleBox->setChecked(bible > 0);
    if (songs >= 0)
        voiceAutoSongBox->setChecked(songs > 0);
    return true;
}
