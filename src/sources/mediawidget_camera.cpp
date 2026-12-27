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

// Media tab: live sources. The broadcast mix from the ATEM comes into the Mac as a USB camera,
// OBS can give its virtual camera, and any other camera works the same way. The operator picks
// one in the list, sees it in the preview and sends it to the projector with "Go Live".

#include "../headers/mediawidget.hpp"
#include "../headers/remoteserver.hpp"
#include "ui_mediawidget.h"

#include <QMediaDevices>
#include <QCameraDevice>
#include <QSettings>
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QPermissions>
#endif

static const int CamIdRole = Qt::UserRole + 1;

static bool isBroadcastMixer(const QString &name)
{
    return name.contains(QLatin1String("ATEM"), Qt::CaseInsensitive)
        || name.contains(QLatin1String("Blackmagic"), Qt::CaseInsensitive);
}

void MediaWidget::setupSources()
{
    m_lang = QStringLiteral("ru");
    camLabel = new QLabel(this);
    camLabel->setAlignment(Qt::AlignCenter);
    camList = new QListWidget(this);
    camList->setMaximumHeight(110);
    camList->setIconSize(QSize(16, 16));
    camList->setWordWrap(true);
    camList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->verticalLayout_3->insertWidget(0, camLabel);
    ui->verticalLayout_3->insertWidget(1, camList);

    addFileBtn = new QPushButton(this);
    removeFileBtn = new QPushButton(this);
    auto *row = new QHBoxLayout;
    row->addWidget(addFileBtn);
    row->addWidget(removeFileBtn);
    ui->verticalLayout_3->addLayout(row);
    connect(addFileBtn, &QPushButton::clicked, this, [this] {
        const int before = ui->listWidgetMediaFiles->count();
        addToLibrary();
        if (ui->listWidgetMediaFiles->count() > before)
            ui->listWidgetMediaFiles->setCurrentRow(before);   // the first new file, ready to check and show
    });
    connect(removeFileBtn, &QPushButton::clicked, this, &MediaWidget::removeFromLibrary);

    previewSession = new QMediaCaptureSession(this);

    connect(camList, &QListWidget::itemSelectionChanged, this, [this] {
        if (!camList->selectedItems().isEmpty())
            cameraChosen();
    });
    connect(camList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
        if (it && !it->data(CamIdRole).toByteArray().isEmpty())
            prepareForProjection();
    });
    connect(ui->listWidgetMediaFiles, &QListWidget::itemSelectionChanged, this, [this] {
        if (!ui->listWidgetMediaFiles->selectedItems().isEmpty())
            fileChosen();
    });

    auto *devices = new QMediaDevices(this);
    connect(devices, &QMediaDevices::videoInputsChanged, this, &MediaWidget::fillCameras);
    fillCameras();
}

void MediaWidget::retranslateSources(const QString &lang)
{
    m_lang = lang;
    camLabel->setText(remoteText(lang, "- Live: broadcast and cameras -",
                                 "- Трансляция и камеры -", "- Трансляція і камери -"));
    ui->labelMediaLibrary->setText(remoteText(lang, "- Videos and music -", "- Видео и музыка -", "- Відео і музика -"));
    addFileBtn->setText(remoteText(lang, "+ Add video...", "+ Добавить видео...", "+ Додати відео..."));
    removeFileBtn->setText(remoteText(lang, "Remove from list", "Убрать из списка", "Прибрати зі списку"));
    camList->setToolTip(remoteText(lang,
        "The broadcast mix from the ATEM is a USB camera for the Mac. Choose it, check the preview and press Go Live.",
        "Микс трансляции с ATEM приходит в Mac как USB-камера. Выберите её, посмотрите в окне справа и нажмите «Показать».",
        "Мікс трансляції з ATEM приходить у Mac як USB-камера. Виберіть її, перегляньте праворуч і натисніть «Показати»."));
    fillCameras();
}

void MediaWidget::fillCameras()
{
    const QByteArray chosen = selectedCameraId();
    const QByteArray remembered = QByteArray::fromHex(QSettings().value(QStringLiteral("Media/camera")).toString().toLatin1());
    QList<QCameraDevice> inputs = QMediaDevices::videoInputs();
    // the broadcast mixer first, then the camera chosen last time, then the rest
    std::stable_sort(inputs.begin(), inputs.end(), [&](const QCameraDevice &a, const QCameraDevice &b) {
        auto rank = [&](const QCameraDevice &d) {
            return isBroadcastMixer(d.description()) ? 0 : d.id() == remembered ? 1 : 2;
        };
        return rank(a) < rank(b);
    });

    const QSignalBlocker block(camList);
    camList->clear();
    for (const QCameraDevice &d : inputs)
    {
        auto *it = new QListWidgetItem(QStringLiteral("📡 ") + d.description(), camList);
        it->setData(CamIdRole, d.id());
        if (isBroadcastMixer(d.description()))
            it->setToolTip(remoteText(m_lang, "The broadcast mix (Program) from the ATEM",
                                      "Микс трансляции (Program) с ATEM", "Мікс трансляції (Program) з ATEM"));
        if (d.id() == chosen)
            it->setSelected(true);
    }
    if (inputs.isEmpty())
    {
        auto *it = new QListWidgetItem(remoteText(m_lang, "No camera. Connect the ATEM to the Mac with USB-C.",
                                                  "Камер нет. Подключите ATEM к Mac кабелем USB-C.",
                                                  "Камер немає. Підключіть ATEM до Mac кабелем USB-C."), camList);
        it->setFlags(Qt::NoItemFlags);
    }
    if (camSelected && selectedCameraId().isEmpty())
    {
        // the chosen camera was unplugged
        stopCameraPreview();
        camSelected = false;
        ui->pushButtonGoLive->setEnabled(false);
        videoWidget->setVisible(false);
        ui->labelInfo->setVisible(true);
        ui->labelInfo->setText(tr("<center>No media</center>"));
    }
}

QByteArray MediaWidget::selectedCameraId() const
{
    const QList<QListWidgetItem *> sel = camList ? camList->selectedItems() : QList<QListWidgetItem *>();
    return sel.isEmpty() ? QByteArray() : sel.first()->data(CamIdRole).toByteArray();
}

QString MediaWidget::selectedCameraName() const
{
    const QList<QListWidgetItem *> sel = camList ? camList->selectedItems() : QList<QListWidgetItem *>();
    if (sel.isEmpty())
        return QString();
    QString name = sel.first()->text();
    name.remove(QStringLiteral("📡 "));
    return name;
}

void MediaWidget::cameraChosen()
{
    {
        const QSignalBlocker block(ui->listWidgetMediaFiles);
        ui->listWidgetMediaFiles->clearSelection();
        ui->listWidgetMediaFiles->setCurrentRow(-1);
    }
    camSelected = true;
    player->stop();
    player->setVideoOutput(nullptr);
    previewSession->setVideoOutput(videoWidget);
    ui->labelInfo->setVisible(false);
    videoWidget->setVisible(true);
    ui->pushButtonGoLive->setEnabled(true);
    startCameraPreview();
}

void MediaWidget::fileChosen()
{
    if (!camSelected)
        return;
    {
        const QSignalBlocker block(camList);
        camList->clearSelection();
    }
    camSelected = false;
    stopCameraPreview();
    previewSession->setVideoOutput(nullptr);
    player->setVideoOutput(videoWidget);
    ui->pushButtonGoLive->setEnabled(player->hasVideo());
    videoWidget->setVisible(player->hasVideo());
    ui->labelInfo->setVisible(!player->hasVideo());
}

void MediaWidget::startCameraPreview()
{
    if (!camSelected || !isVisible())
        return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    QCameraPermission perm;
    switch (qApp->checkPermission(perm))
    {
    case Qt::PermissionStatus::Undetermined:
        qApp->requestPermission(perm, this, [this](const QPermission &p) {
            if (p.status() == Qt::PermissionStatus::Granted)
                startCameraPreview();
            else
                startCameraPreview();   // shows the "not allowed" text
        });
        return;
    case Qt::PermissionStatus::Denied:
        videoWidget->setVisible(false);
        ui->labelInfo->setVisible(true);
        ui->labelInfo->setText(QStringLiteral("<center><font color=#ff5555>%1</font></center>").arg(
            remoteText(m_lang, "The program may not use cameras. Allow it in System Settings > Privacy & Security > Camera, then restart the program.",
                       "Программе запрещено брать картинку с камер. Разрешите в Системных настройках → Конфиденциальность и безопасность → Камера и перезапустите программу.",
                       "Програмі заборонено брати зображення з камер. Дозвольте в Системних параметрах → Конфіденційність і безпека → Камера і перезапустіть програму.")));
        ui->pushButtonGoLive->setEnabled(false);
        return;
    default:
        break;
    }
#endif
    const QByteArray id = selectedCameraId();
    QCameraDevice device;
    for (const QCameraDevice &d : QMediaDevices::videoInputs())
        if (d.id() == id)
            device = d;
    if (device.isNull())
        return;
    if (!previewCamera || previewCamera->cameraDevice().id() != id)
    {
        stopCameraPreview();
        delete previewCamera;
        previewCamera = new QCamera(device, this);
        connect(previewCamera, &QCamera::errorOccurred, this, [this](QCamera::Error e, const QString &text) {
            if (e == QCamera::NoError)
                return;
            videoWidget->setVisible(false);
            ui->labelInfo->setVisible(true);
            ui->labelInfo->setText(QStringLiteral("<center><font color=#ff5555>%1</font><br>%2</center>")
                                       .arg(remoteText(m_lang, "The camera does not open", "Камера не открывается", "Камера не відкривається"), text));
        });
        previewSession->setCamera(previewCamera);
    }
    previewSession->setVideoOutput(videoWidget);
    videoWidget->setVisible(true);
    ui->labelInfo->setVisible(false);
    previewCamera->start();
}

void MediaWidget::stopCameraPreview()
{
    if (previewCamera && previewCamera->isActive())
        previewCamera->stop();
}

void MediaWidget::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    if (camSelected)
        startCameraPreview();
}

void MediaWidget::hideEvent(QHideEvent *e)
{
    QWidget::hideEvent(e);
    stopCameraPreview();   // no need to keep the camera busy while the operator is on another tab
}
