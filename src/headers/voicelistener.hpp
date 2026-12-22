// Listening to the broadcast sound: speech is turned into text on this computer (whisper.cpp,
// no internet needed once the model is downloaded), and the text is handed to the program,
// which looks for Bible references, read verses and announced songs in it.
#ifndef VOICELISTENER_HPP
#define VOICELISTENER_HPP

#include <QAudioDevice>
#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QVector>

class QAudioSource;
class QIODevice;
class QThread;
class QTimer;

// Runs in its own thread: one piece of sound in, its text out.
class VoiceEngine : public QObject
{
    Q_OBJECT
public:
    explicit VoiceEngine(QObject *parent = nullptr);
    ~VoiceEngine() override;

public slots:
    void load(const QString &modelPath);
    void transcribe(const QVector<float> &samples, const QString &language, qint64 endTimeMs);
    void unload();

signals:
    void loaded(bool ok, const QString &error);
    void transcribed(const QString &text, qint64 endTimeMs, int ms);

private:
    void *m_ctx = nullptr; // whisper_context
};

class VoiceListener : public QObject
{
    Q_OBJECT
public:
    explicit VoiceListener(QObject *parent = nullptr);
    ~VoiceListener() override;

    static bool available();                 // false in a build without the speech recognizer
    static QString modelFileName();
    static QString modelPath();              // where the model is (or will be) kept
    static QString modelUrl();
    static qint64 modelMinBytes();

    bool isRunning() const { return m_source != nullptr; }
    void setLanguage(const QString &lang) { m_language = lang; } // "ru", "uk" or "auto"
    QString language() const { return m_language; }

    // Starts listening to the given input (an empty id = the default input).
    bool start(const QByteArray &deviceId, QString *error);
    void stop();

    // For tests: the sound of a WAV file (16-bit PCM) instead of a live input.
    bool startFile(const QString &wavPath, QString *error);

signals:
    void level(float rms);                   // 0..1, a few times a second
    void text(const QString &text);          // what was heard in the last seconds
    void status(const QString &message);
    void modelLoaded(bool ok, const QString &error);
    void fileDone();

private:
    void onAudio();
    void pushSamples(const float *mono, int count, int rate);
    void tick();

    QAudioSource *m_source = nullptr;
    QIODevice *m_io = nullptr;
    QThread *m_thread = nullptr;
    VoiceEngine *m_engine = nullptr;
    QTimer *m_timer = nullptr;
    bool m_modelReady = false;
    bool m_busy = false;
    QString m_language = QStringLiteral("auto");

    QVector<float> m_ring;     // the last seconds at 16 kHz
    qint64 m_total = 0;        // samples received since the start
    qint64 m_lastSent = 0;     // m_total at the last transcription
    double m_resamplePos = 0;  // position for the 16 kHz resampling

    // file mode (tests)
    QVector<float> m_file;
    int m_filePos = 0;
};

#endif // VOICELISTENER_HPP
