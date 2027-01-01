/***************************************************************************
//
//  SoftProjector - an open source media projection software
//  Import of presentations (PDF, PowerPoint) as slide shows.
//
//  A presentation is turned into pictures, one per page/slide, and saved as an
//  ordinary slide show. From then on it works like any other slide show:
//  it is shown on the projector without closing SoftProjector and without any
//  other program taking over the screen.
//
//  PDF files are drawn with the macOS built-in PDF engine. PowerPoint files are
//  first converted to PDF by LibreOffice (if installed) or by Microsoft PowerPoint.
//  Animations, transitions and embedded videos are not kept: every slide is a still picture.
//
***************************************************************************/

#include "../headers/picturewidget.hpp"
#include "../headers/pdfrender.hpp"
#include "../headers/remoteserver.hpp"
#include "ui_picturewidget.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QDateTime>
#include <QDirIterator>
#include <QProcess>
#include <QProgressDialog>
#include <QImageReader>
#include <QTemporaryDir>
#include <QTextStream>

#ifndef Q_OS_MAC
// Other systems: PDF import is not available.
extern "C" {
void *spPdfOpen(const char *) { return nullptr; }
int spPdfPageCount(void *) { return 0; }
int spPdfPageSize(void *, int, double *, double *) { return 0; }
int spPdfRenderPage(void *, int, int, int, unsigned char *) { return 0; }
void spPdfClose(void *) {}
}
#endif

// Messages are shown in the language selected in the program (en / ru / ua).
static QString s_lang = QStringLiteral("en");
static QString L(const char *en, const char *ru, const char *ua)
{
    return remoteText(s_lang, en, ru, ua);
}

// Starts a program and waits for it, keeping the window alive. False on failure, timeout or cancel.
static bool runAndWait(QProcess &process, const QString &program, const QStringList &args,
                       int timeoutMs, QProgressDialog &dialog, QString *errorText)
{
    process.start(program, args);
    if (!process.waitForStarted(8000))
    {
        *errorText = L("Cannot start %1", "Не удалось запустить %1", "Не вдалося запустити %1").arg(program);
        return false;
    }

    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning)
    {
        process.waitForFinished(100);
        QApplication::processEvents();
        if (dialog.wasCanceled())
        {
            process.kill();
            process.waitForFinished(3000);
            errorText->clear(); // cancelled by the user: no message
            return false;
        }
        if (timer.elapsed() > timeoutMs)
        {
            process.kill();
            process.waitForFinished(3000);
            *errorText = L("The conversion took too long.", "Преобразование заняло слишком много времени.", "Перетворення тривало надто довго.");
            return false;
        }
    }
    return true;
}

static QString findLibreOffice()
{
    const QStringList candidates = {
        QStringLiteral("/Applications/LibreOffice.app/Contents/MacOS/soffice"),
        QDir::homePath() + QStringLiteral("/Applications/LibreOffice.app/Contents/MacOS/soffice")
    };
    for (const QString &c : candidates)
    {
        if (QFileInfo::exists(c))
            return c;
    }
    return QString();
}

static bool convertWithLibreOffice(const QString &soffice, const QString &input, const QString &workDir,
                                   QProgressDialog &dialog, QString *pdfPath, QString *errorText)
{
    const QString profile = workDir + QStringLiteral("/lo-profile");
    QStringList args;
    args << QStringLiteral("--headless") << QStringLiteral("--norestore")
         << (QStringLiteral("-env:UserInstallation=file://") + profile)
         << QStringLiteral("--convert-to") << QStringLiteral("pdf")
         << QStringLiteral("--outdir") << workDir << input;

    QProcess process;
    if (!runAndWait(process, soffice, args, 240000, dialog, errorText))
        return false;

    const QString out = workDir + QLatin1Char('/') + QFileInfo(input).completeBaseName() + QStringLiteral(".pdf");
    if (!QFileInfo::exists(out))
    {
        *errorText = L("LibreOffice could not convert the file.", "LibreOffice не смог преобразовать файл.", "LibreOffice не зміг перетворити файл.");
        return false;
    }
    *pdfPath = out;
    return true;
}

static bool convertWithPowerPoint(const QString &input, const QString &fallbackDir,
                                  QProgressDialog &dialog, QString *pdfPath, QString *errorText)
{
    // PowerPoint is a sandboxed program: it can read and write without questions only inside its own
    // folder, so the file is copied there and the PDF is made there.
    const QString container = QDir::homePath() + QStringLiteral("/Library/Containers/com.microsoft.Powerpoint/Data");
    QString workDir = fallbackDir;
    if (QFileInfo(container).isDir())
    {
        workDir = container + QStringLiteral("/SoftProjectorImport");
        QDir().mkpath(workDir);
    }

    const QString inCopy = workDir + QStringLiteral("/import.") + QFileInfo(input).suffix();
    QString outPdf = workDir + QStringLiteral("/import.pdf");
    QFile::remove(inCopy);
    QFile::remove(outPdf);
    if (!QFile::copy(input, inCopy))
    {
        *errorText = L("Cannot copy the file for PowerPoint.", "Не удалось скопировать файл для PowerPoint.", "Не вдалося скопіювати файл для PowerPoint.");
        return false;
    }

    const QString scriptPath = workDir + QStringLiteral("/import.applescript");
    QFile script(scriptPath);
    if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
    {
        *errorText = L("Cannot write the conversion script.", "Не удалось создать сценарий преобразования.", "Не вдалося створити сценарій перетворення.");
        return false;
    }
    QTextStream out(&script);
    // Paths are handed to PowerPoint as file references (POSIX file). Given a plain text path,
    // PowerPoint may treat it as a name in its own folder and save the PDF somewhere else.
    out << "on run argv\n"
           "  set inFile to POSIX file (item 1 of argv)\n"
           "  set outFile to POSIX file (item 2 of argv)\n"
           "  with timeout of 200 seconds\n"
           "    tell application \"Microsoft PowerPoint\"\n"
           "      launch\n"
           "      open inFile\n"
           "      set waited to 0\n"
           "      repeat while (count of presentations) = 0 and waited < 40\n"
           "        delay 0.5\n"
           "        set waited to waited + 1\n"
           "      end repeat\n"
           "      set thePres to active presentation\n"
           "      try\n"
           "        save thePres in outFile as save as PDF\n"
           "      on error\n"
           "        save thePres in (outFile as text) as save as PDF\n"
           "      end try\n"
           "      close thePres saving no\n"
           "    end tell\n"
           "  end timeout\n"
           "  return \"ok\"\n"
           "end run\n";
    script.close();

    const QDateTime started = QDateTime::currentDateTime().addSecs(-2);
    QProcess process;
    QString runError;
    const bool ran = runAndWait(process, QStringLiteral("/usr/bin/osascript"),
                                QStringList() << scriptPath << inCopy << outPdf, 240000, dialog, &runError);

    QFile::remove(inCopy);
    QFile::remove(scriptPath);

    if (!ran)
    {
        *errorText = runError;
        return false;
    }

    // Some PowerPoint versions put the PDF next to the presentation or in their Documents folder:
    // a PDF that appeared in PowerPoint's folder during the conversion is accepted too.
    QString found = QFileInfo::exists(outPdf) ? outPdf : QString();
    if (found.isEmpty() && QFileInfo(container).isDir())
    {
        QDirIterator it(container, QStringList() << QStringLiteral("*.pdf"), QDir::Files, QDirIterator::Subdirectories);
        QDateTime newest;
        while (it.hasNext())
        {
            const QFileInfo fi(it.next());
            if (fi.lastModified() >= started && (newest.isNull() || fi.lastModified() > newest))
            {
                newest = fi.lastModified();
                found = fi.absoluteFilePath();
            }
        }
    }

    if (found.isEmpty())
    {
        QString details = QString::fromUtf8(process.readAllStandardError()).trimmed();
        if (details.contains(QLatin1String("-1743")))
            details = L("macOS did not allow SoftProjector to control PowerPoint. Open System Settings > Privacy & Security > Automation and turn on Microsoft PowerPoint under SoftProjector.",
                        "macOS не разрешил SoftProjector управлять PowerPoint. Откройте Системные настройки > Конфиденциальность и безопасность > Автоматизация и включите Microsoft PowerPoint у SoftProjector.",
                        "macOS не дозволив SoftProjector керувати PowerPoint. Відкрийте Системні параметри > Конфіденційність і безпека > Автоматизація та увімкніть Microsoft PowerPoint у SoftProjector.");
        *errorText = L("PowerPoint did not create the PDF. If macOS or PowerPoint asked for permission to access files, allow it and try again.",
                       "PowerPoint не создал PDF. Если macOS или PowerPoint спросили разрешение на доступ к файлам, разрешите и повторите.",
                       "PowerPoint не створив PDF. Якщо macOS або PowerPoint запитали дозвіл на доступ до файлів, дозвольте і повторіть.")
                + (details.isEmpty() ? QString() : QStringLiteral("\n\n") + details);
        return false;
    }
    outPdf = found;
    *pdfPath = outPdf;
    return true;
}

bool PictureWidget::importPresentation(const QString &filePath, QString *errorText, const QString &lang)
{
    s_lang = lang;
    QString dummy;
    if (!errorText)
        errorText = &dummy;

    const QFileInfo info(filePath);
    const QString ext = info.suffix().toLower();
    const bool isPdf = (ext == QLatin1String("pdf"));
    const bool isOffice = (ext == QLatin1String("pptx") || ext == QLatin1String("ppt")
                           || ext == QLatin1String("ppsx") || ext == QLatin1String("pps")
                           || ext == QLatin1String("odp"));
    if (!info.exists() || (!isPdf && !isOffice))
    {
        *errorText = L("This file type is not supported. Use PDF or PowerPoint (PPTX).", "Этот тип файла не поддерживается. Используйте PDF или PowerPoint (PPTX).", "Цей тип файлу не підтримується. Використовуйте PDF або PowerPoint (PPTX).");
        return false;
    }

    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        *errorText = L("Cannot create a temporary folder.", "Не удалось создать временную папку.", "Не вдалося створити тимчасову папку.");
        return false;
    }

    QProgressDialog dialog(L("Preparing the presentation...", "Подготовка презентации...", "Підготовка презентації..."),
                           L("Cancel", "Отмена", "Скасувати"), 0, 0, this);
    dialog.setWindowModality(Qt::WindowModal);
    dialog.setMinimumDuration(0);
    dialog.show();
    QApplication::processEvents();

    // 1) get a PDF
    QString pdfPath;
    if (isPdf)
    {
        pdfPath = filePath;
    }
    else
    {
        const QString soffice = findLibreOffice();
        QString error;
        bool done = false;
        if (!soffice.isEmpty())
            done = convertWithLibreOffice(soffice, filePath, tmp.path(), dialog, &pdfPath, &error);
        if (!done && QFileInfo(QStringLiteral("/Applications/Microsoft PowerPoint.app")).isDir() && !dialog.wasCanceled())
        {
            error.clear();
            done = convertWithPowerPoint(filePath, tmp.path(), dialog, &pdfPath, &error);
        }
        if (!done)
        {
            if (dialog.wasCanceled())
            {
                errorText->clear();
                return false;
            }
            if (error.isEmpty())
                error = L("Neither Microsoft PowerPoint nor LibreOffice was found.",
                          "Не найдены ни Microsoft PowerPoint, ни LibreOffice.",
                          "Не знайдено ні Microsoft PowerPoint, ні LibreOffice.");
            *errorText = error + QLatin1Char('\n')
                    + L("Tip: in PowerPoint choose File > Save As > PDF, then import the PDF file.",
                        "Совет: в PowerPoint выберите Файл > Сохранить как > PDF, затем импортируйте этот PDF.",
                        "Порада: у PowerPoint оберіть Файл > Зберегти як > PDF, потім імпортуйте цей PDF.");
            return false;
        }
    }

    // 2) draw the pages
    void *doc = spPdfOpen(pdfPath.toUtf8().constData());
    if (!doc)
    {
        *errorText = L("Cannot open the PDF. It may be damaged or protected by a password.", "Не удалось открыть PDF. Возможно, файл повреждён или защищён паролем.", "Не вдалося відкрити PDF. Можливо, файл пошкоджений або захищений паролем.");
        return false;
    }
    const int pages = spPdfPageCount(doc);
    if (pages <= 0)
    {
        spPdfClose(doc);
        *errorText = L("The file has no pages.", "В файле нет страниц.", "У файлі немає сторінок.");
        return false;
    }

    dialog.setLabelText(L("Drawing the slides...", "Рисую слайды...", "Малюю слайди..."));
    dialog.setMaximum(pages);
    dialog.setValue(0);

    int longSide = mySettings.resize ? mySettings.boundWidth : 1920;
    if (longSide < 1280)
        longSide = 1280;
    if (longSide > 2560)
        longSide = 2560;

    QList<SlideShowItem> items;
    for (int i = 0; i < pages; ++i)
    {
        QApplication::processEvents();
        if (dialog.wasCanceled())
        {
            spPdfClose(doc);
            errorText->clear(); // cancelled by the user: no message
            return false;
        }

        double pw = 0;
        double ph = 0;
        if (!spPdfPageSize(doc, i, &pw, &ph))
            continue;
        const double scale = longSide / qMax(pw, ph);
        const int w = qMax(1, int(pw * scale + 0.5));
        const int h = qMax(1, int(ph * scale + 0.5));

        QImage img(w, h, QImage::Format_RGBA8888_Premultiplied);
        img.fill(Qt::white);
        if (!spPdfRenderPage(doc, i, w, h, img.bits()))
            continue;

        const QPixmap full = QPixmap::fromImage(img.convertToFormat(QImage::Format_RGB32));

        SlideShowItem sd;
        sd.image = full;
        sd.imagePreview = full.scaled(400, 400, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        sd.imageSmall = full.scaled(100, 100, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        sd.name = QStringLiteral("%1 - %2").arg(info.completeBaseName()).arg(i + 1);
        sd.path = info.filePath();
        items.append(sd);

        dialog.setValue(i + 1);
    }
    spPdfClose(doc);

    if (items.isEmpty())
    {
        *errorText = L("The pages could not be drawn.", "Не удалось нарисовать страницы.", "Не вдалося намалювати сторінки.");
        return false;
    }

    // 3) save as an ordinary slide show
    dialog.close();
    SlideShow show;
    show.name = info.completeBaseName();
    show.info = L("Imported from %1", "Импортировано из %1", "Імпортовано з %1").arg(info.fileName());
    show.slides = items;
    show.saveSideShow(L("Saving the slide show...", "Сохранение слайд-шоу...", "Збереження слайд-шоу..."), this, QList<int>());

    // 4) show it in the list and select it
    loadSlideShows();
    for (int i = 0; i < slideShows.size(); ++i)
    {
        if (slideShows.at(i).slideSwId == show.slideShowId)
        {
            ui->listWidgetSlideShow->setCurrentRow(i);
            break;
        }
    }
    lastImportedSlides = items.size();
    lastImportedShowId = show.slideShowId;
    return true;
}

bool PictureWidget::importImages(const QStringList &files, const QString &title, QString *errorText, const QString &lang)
{
    s_lang = lang;
    QString dummy;
    if (!errorText)
        errorText = &dummy;

    int longSide = mySettings.resize ? mySettings.boundWidth : 1920;
    if (longSide < 1280)
        longSide = 1280;
    if (longSide > 2560)
        longSide = 2560;

    QList<SlideShowItem> items;
    for (const QString &f : files)
    {
        QImageReader reader(f);
        reader.setAutoTransform(true); // photos turned on their side by the phone are put upright
        QImage img = reader.read();
        if (img.isNull())
            continue;
        if (qMax(img.width(), img.height()) > longSide)
            img = img.scaled(longSide, longSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const QPixmap full = QPixmap::fromImage(img.convertToFormat(QImage::Format_RGB32));
        SlideShowItem sd;
        sd.image = full;
        sd.imagePreview = full.scaled(400, 400, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        sd.imageSmall = full.scaled(100, 100, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        sd.name = QFileInfo(f).completeBaseName();
        sd.path = f;
        items.append(sd);
        QApplication::processEvents();
    }
    if (items.isEmpty())
    {
        *errorText = L("The pictures could not be read.", "Не удалось прочитать картинки.", "Не вдалося прочитати картинки.");
        return false;
    }

    SlideShow show;
    show.name = title;
    show.info = L("Sent from a phone or tablet", "Отправлено с телефона или планшета", "Надіслано з телефона або планшета");
    show.slides = items;
    show.saveSideShow(L("Saving the slide show...", "Сохранение слайд-шоу...", "Збереження слайд-шоу..."), this, QList<int>());

    loadSlideShows();
    for (int i = 0; i < slideShows.size(); ++i)
    {
        if (slideShows.at(i).slideSwId == show.slideShowId)
        {
            ui->listWidgetSlideShow->setCurrentRow(i);
            break;
        }
    }
    lastImportedSlides = items.size();
    lastImportedShowId = show.slideShowId;
    return true;
}

QWidget *PictureWidget::slideShowList()
{
    return ui->listWidgetSlideShow;
}

QString PictureWidget::slideShowsSignature() const
{
    QStringList parts;
    for (const SlideShowInfo &s : slideShows)
        parts << QString::number(s.slideSwId) + QLatin1Char(':') + s.name;
    QString unsavedName;
    const QList<SlideShowItem> unsaved = unsavedSlides(&unsavedName);
    if (!unsaved.isEmpty())
    {
        QString names;
        for (const SlideShowItem &it : unsaved)
            names += it.name + QLatin1Char('/');
        parts << QStringLiteral("unsaved:%1:%2:%3").arg(unsaved.size()).arg(unsavedName, names);
    }
    return QString::number(qHash(parts.join(QLatin1Char('|'))), 36);
}

QList<SlideShowItem> PictureWidget::unsavedSlides(QString *name) const
{
    // a saved slide show that is unchanged is in the list already
    if (slides.isEmpty() || (currentSlideShow.slideShowId > 0 && slides.size() == currentSlideShow.slides.size()))
        return QList<SlideShowItem>();
    if (name)
        *name = currentSlideShow.name;
    return slides;
}
