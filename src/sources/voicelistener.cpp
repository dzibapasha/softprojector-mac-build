#include "../headers/voicelistener.hpp"

#include <QAudioFormat>
#include <QAudioSource>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMediaDevices>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QtEndian>
#include <cmath>
#include <string>

#ifdef SP_HAVE_WHISPER
#include "whisper.h"
#endif

static const int kRate = 16000;
static const int kKeepSeconds = 12;      // sound kept for recognition
static const int kWindowSeconds = 10;    // sound recognized at a time
static const double kStepSeconds = 1.5;  // a new recognition after this much new sound (sooner if the last one is still running: it waits)

// ---------------------------------------------------------------------------
// VoiceEngine (own thread)
// ---------------------------------------------------------------------------

VoiceEngine::VoiceEngine(QObject *parent) : QObject(parent) {}

VoiceEngine::~VoiceEngine()
{
    unload();
}

#ifdef SP_HAVE_WHISPER
static void quietLog(enum ggml_log_level, const char *, void *) {}
#endif

void VoiceEngine::load(const QString &modelPath)
{
#ifdef SP_HAVE_WHISPER
    unload();
    whisper_log_set(quietLog, nullptr);
    whisper_context_params cp = whisper_context_default_params();
    cp.use_gpu = true;
    cp.flash_attn = true;
    whisper_context *ctx = whisper_init_from_file_with_params(QFile::encodeName(modelPath).constData(), cp);
    if (!ctx)
    {
        cp.use_gpu = false;
        cp.flash_attn = false;
        ctx = whisper_init_from_file_with_params(QFile::encodeName(modelPath).constData(), cp);
    }
    m_ctx = ctx;
    emit loaded(ctx != nullptr, ctx ? QString() : QStringLiteral("The speech model could not be loaded."));
#else
    Q_UNUSED(modelPath);
    emit loaded(false, QStringLiteral("This build has no speech recognition."));
#endif
}

void VoiceEngine::unload()
{
#ifdef SP_HAVE_WHISPER
    if (m_ctx)
        whisper_free(static_cast<whisper_context *>(m_ctx));
#endif
    m_ctx = nullptr;
}

void VoiceEngine::transcribe(const QVector<float> &samples, const QString &language, qint64 endTimeMs)
{
#ifdef SP_HAVE_WHISPER
    QElapsedTimer t;
    t.start();
    whisper_context *ctx = static_cast<whisper_context *>(m_ctx);
    if (!ctx || samples.isEmpty())
    {
        emit transcribed(QString(), endTimeMs, 0);
        return;
    }
    const std::string lang = language.toStdString();
    // words the recognizer should expect in a church service
    static const std::string prompt =
        "Библия. Евангелие от Иоанна, третья глава, шестнадцатый стих. Псалом. Послание к Римлянам. "
        "Песня номер двести сорок пять. Біблія, розділ, вірш, пісня.";
    whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    p.print_progress = false;
    p.print_realtime = false;
    p.print_timestamps = false;
    p.print_special = false;
    p.translate = false;
    p.no_context = true;
    p.no_timestamps = true;
    p.single_segment = false;
    p.suppress_blank = true;
    p.suppress_nst = true;
    p.temperature = 0.0f;
    p.temperature_inc = 0.0f;
    p.language = lang.c_str();
    p.detect_language = false;
    p.initial_prompt = prompt.c_str();
    p.n_threads = qBound(2, QThread::idealThreadCount() / 2, 6);

    QString text;
    if (whisper_full(ctx, p, samples.constData(), samples.size()) == 0)
    {
        const int n = whisper_full_n_segments(ctx);
        for (int i = 0; i < n; ++i)
            text += QString::fromUtf8(whisper_full_get_segment_text(ctx, i));
    }
    emit transcribed(text.simplified(), endTimeMs, int(t.elapsed()));
#else
    Q_UNUSED(samples);
    Q_UNUSED(language);
    emit transcribed(QString(), endTimeMs, 0);
#endif
}

// ---------------------------------------------------------------------------
// VoiceListener
// ---------------------------------------------------------------------------

bool VoiceListener::available()
{
#ifdef SP_HAVE_WHISPER
    return true;
#else
    return false;
#endif
}

QString VoiceListener::modelFileName()
{
    return QStringLiteral("ggml-large-v3-turbo-q5_0.bin");
}

QString VoiceListener::modelPath()
{
    const QString env = qEnvironmentVariable("SOFTPROJECTOR_VOICE_MODEL");
    if (!env.isEmpty())
        return env;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                        + QStringLiteral("/SoftProjector/models");
    return dir + QLatin1Char('/') + modelFileName();
}

QString VoiceListener::modelUrl()
{
    return QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/main/") + modelFileName();
}

qint64 VoiceListener::modelMinBytes()
{
    return qint64(400) * 1024 * 1024;
}

VoiceListener::VoiceListener(QObject *parent) : QObject(parent)
{
    qRegisterMetaType<QVector<float>>("QVector<float>");
    m_thread = new QThread(this);
    m_engine = new VoiceEngine;
    m_engine->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_engine, &QObject::deleteLater);
    m_thread->start();

    connect(m_engine, &VoiceEngine::loaded, this, [this](bool ok, const QString &error) {
        m_modelReady = ok;
        emit modelLoaded(ok, error);
    });
    connect(m_engine, &VoiceEngine::transcribed, this, [this](const QString &t, qint64, int ms) {
        m_busy = false;
        if (!t.isEmpty())
        {
            qInfo().noquote() << QStringLiteral("VOICE (%1 ms):").arg(ms) << t;
            emit text(t);
        }
        if (!m_file.isEmpty() && m_filePos >= m_file.size())
        {
            m_file.clear();
            emit fileDone();
        }
    });

    m_timer = new QTimer(this);
    m_timer->setInterval(250);
    connect(m_timer, &QTimer::timeout, this, &VoiceListener::tick);
}

VoiceListener::~VoiceListener()
{
    stop();
    m_thread->quit();
    m_thread->wait(5000);
}

static void prepareModel(VoiceListener *self, VoiceEngine *engine, bool ready)
{
    if (!ready)
        QMetaObject::invokeMethod(engine, "load", Qt::QueuedConnection, Q_ARG(QString, VoiceListener::modelPath()));
    Q_UNUSED(self);
}

bool VoiceListener::start(const QByteArray &deviceId, QString *error)
{
    stop();
    QAudioDevice dev = QMediaDevices::defaultAudioInput();
    const QList<QAudioDevice> inputs = QMediaDevices::audioInputs();
    for (const QAudioDevice &d : inputs)
        if (!deviceId.isEmpty() && d.id() == deviceId)
            dev = d;
    if (dev.isNull())
    {
        if (error)
            *error = QStringLiteral("no input");
        return false;
    }
    // Sound cards like Behringer UMC204HD prefer 192 kHz / 4 channels, which may not open.
    // Try the preferred format first, then the usual ones, until one opens.
    const QAudioFormat pref = dev.preferredFormat();
    QList<QAudioFormat> tries;
    auto add = [&](int rate, int ch, QAudioFormat::SampleFormat sf, bool force) {
        QAudioFormat f;
        f.setSampleRate(rate);
        f.setChannelCount(ch);
        f.setSampleFormat(sf);
        if (rate <= 0 || ch <= 0 || sf == QAudioFormat::Unknown)
            return;
        if (!force && !dev.isFormatSupported(f))
            return;
        for (const QAudioFormat &t : std::as_const(tries))
            if (t == f)
                return;
        tries << f;
    };
    add(pref.sampleRate(), pref.channelCount(), pref.sampleFormat(), true);
    for (int rate : { 48000, 44100, 96000, pref.sampleRate(), 16000 })
        for (int ch : { 1, 2, pref.channelCount() })
            for (QAudioFormat::SampleFormat sf : { QAudioFormat::Float, QAudioFormat::Int16, QAudioFormat::Int32 })
                add(rate, ch, sf, false);
    add(48000, 2, QAudioFormat::Float, true);
    add(44100, 2, QAudioFormat::Int16, true);
    add(48000, 1, QAudioFormat::Int16, true);

    QAudioFormat fmt;
    for (const QAudioFormat &f : std::as_const(tries))
    {
        m_source = new QAudioSource(dev, f, this);
        m_source->setBufferSize(f.bytesForDuration(200000));
        m_io = m_source->start();
        if (m_io && m_source->error() == QAudio::NoError)
        {
            fmt = f;
            break;
        }
        qWarning().noquote() << "VOICE cannot open" << dev.description() << f.sampleRate() << "Hz" << f.channelCount()
                             << "ch format" << int(f.sampleFormat()) << "error" << int(m_source->error());
        m_source->stop();
        delete m_source;
        m_source = nullptr;
        m_io = nullptr;
    }
    if (!m_io)
    {
        if (error)
            *error = QStringLiteral("cannot open");
        return false;
    }
    connect(m_io, &QIODevice::readyRead, this, &VoiceListener::onAudio);
    m_ring.clear();
    m_total = m_lastSent = 0;
    m_resamplePos = 0;
    prepareModel(this, m_engine, m_modelReady);
    m_timer->start();
    qInfo().noquote() << "VOICE listening to" << dev.description() << fmt.sampleRate() << "Hz" << fmt.channelCount() << "ch";
    return true;
}

void VoiceListener::stop()
{
    m_timer->stop();
    if (m_source)
    {
        m_source->stop();
        m_source->deleteLater();
        m_source = nullptr;
        m_io = nullptr;
    }
    m_file.clear();
}

// Any sample format the input offers: mixed down to one channel and handed on as floats.
void VoiceListener::onAudio()
{
    if (!m_io || !m_source)
        return;
    const QByteArray data = m_io->readAll();
    const QAudioFormat fmt = m_source->format();
    const int ch = qMax(1, fmt.channelCount());
    const int bps = fmt.bytesPerSample();
    if (bps <= 0)
        return;
    const int frames = data.size() / (bps * ch);
    QVector<float> mono(frames);
    const char *p = data.constData();
    double sumsq = 0;
    for (int i = 0; i < frames; ++i)
    {
        float s = 0;
        for (int c = 0; c < ch; ++c)
        {
            const char *q = p + (i * ch + c) * bps;
            switch (fmt.sampleFormat())
            {
            case QAudioFormat::UInt8: s += (quint8(*q) - 128) / 128.0f; break;
            case QAudioFormat::Int16: s += qFromLittleEndian<qint16>(q) / 32768.0f; break;
            case QAudioFormat::Int32: s += qFromLittleEndian<qint32>(q) / 2147483648.0f; break;
            case QAudioFormat::Float: { float f; memcpy(&f, q, 4); s += f; break; }
            default: break;
            }
        }
        s /= ch;
        mono[i] = s;
        sumsq += double(s) * s;
    }
    if (frames > 0)
        emit level(float(std::sqrt(sumsq / frames)));
    pushSamples(mono.constData(), frames, fmt.sampleRate());
}

// Linear resampling to 16 kHz.
static QVector<float> resample16k(const float *mono, int count, int rate, double &pos)
{
    QVector<float> out;
    if (count <= 0 || rate <= 0)
        return out;
    const double step = double(rate) / kRate;
    out.reserve(int(count / step) + 2);
    while (pos < count)
    {
        const int i = int(pos);
        const double f = pos - i;
        const float a = mono[i];
        const float b = i + 1 < count ? mono[i + 1] : mono[i];
        out.append(float(a + (b - a) * f));
        pos += step;
    }
    pos -= count;
    return out;
}

// New sound, kept in a ring of the last seconds.
void VoiceListener::pushSamples(const float *mono, int count, int rate)
{
    const QVector<float> out = resample16k(mono, count, rate, m_resamplePos);
    m_ring += out;
    m_total += out.size();
    const int keep = kKeepSeconds * kRate;
    if (m_ring.size() > keep)
        m_ring.remove(0, m_ring.size() - keep);
}

void VoiceListener::tick()
{
    // file mode: hand on the next piece of the file when the recognizer is free
    if (!m_file.isEmpty() && !m_busy && m_modelReady)
    {
        const int n = qMin(int(kStepSeconds * kRate), int(m_file.size()) - m_filePos);
        if (n > 0)
        {
            m_ring += m_file.mid(m_filePos, n);
            m_filePos += n;
            m_total += n;
            const int keep = kKeepSeconds * kRate;
            if (m_ring.size() > keep)
                m_ring.remove(0, m_ring.size() - keep);
        }
        else
            m_lastSent = m_total - qint64(kStepSeconds * kRate); // the end of the file: one last pass
    }

    if (!m_modelReady || m_busy)
        return;
    if (m_total - m_lastSent < qint64(kStepSeconds * kRate) || m_ring.size() < 2 * kRate)
        return;
    m_lastSent = m_total;
    const int n = qMin(int(m_ring.size()), kWindowSeconds * kRate);
    QVector<float> window = m_ring.mid(m_ring.size() - n);

    // nothing but silence: nothing to recognize (whisper invents words in silence)
    double sumsq = 0;
    for (float s : std::as_const(window))
        sumsq += double(s) * s;
    if (std::sqrt(sumsq / window.size()) < 0.003)
    {
        if (!m_file.isEmpty() && m_filePos >= m_file.size())
        {
            m_file.clear();
            emit fileDone();
        }
        return;
    }
    // quiet sound is made louder, so that a low broadcast level still works
    float peak = 0;
    for (float s : std::as_const(window))
        peak = qMax(peak, std::fabs(s));
    if (peak > 0.0001f && peak < 0.5f)
    {
        const float g = qMin(0.5f / peak, 20.0f);
        for (float &s : window)
            s *= g;
    }
    m_busy = true;
    QMetaObject::invokeMethod(m_engine, "transcribe", Qt::QueuedConnection,
                              Q_ARG(QVector<float>, window), Q_ARG(QString, m_language),
                              Q_ARG(qint64, m_total * 1000 / kRate));
}

bool VoiceListener::startFile(const QString &wavPath, QString *error)
{
    stop();
    QFile f(wavPath);
    if (!f.open(QIODevice::ReadOnly))
    {
        if (error)
            *error = QStringLiteral("cannot open the file");
        return false;
    }
    const QByteArray d = f.readAll();
    // a plain RIFF/WAVE file with 16-bit samples
    if (d.size() < 44 || !d.startsWith("RIFF") || d.mid(8, 4) != "WAVE")
    {
        if (error)
            *error = QStringLiteral("not a WAV file");
        return false;
    }
    int pos = 12, channels = 1, rate = 16000, bits = 16;
    QByteArray pcm;
    while (pos + 8 <= d.size())
    {
        const QByteArray id = d.mid(pos, 4);
        const quint32 len = qFromLittleEndian<quint32>(d.constData() + pos + 4);
        if (id == "fmt ")
        {
            channels = qFromLittleEndian<quint16>(d.constData() + pos + 10);
            rate = int(qFromLittleEndian<quint32>(d.constData() + pos + 12));
            bits = qFromLittleEndian<quint16>(d.constData() + pos + 22);
        }
        else if (id == "data")
            pcm = d.mid(pos + 8, int(len));
        pos += 8 + int(len) + (len & 1);
    }
    if (bits != 16 || pcm.isEmpty())
    {
        if (error)
            *error = QStringLiteral("only 16-bit WAV files");
        return false;
    }
    const int frames = pcm.size() / (2 * channels);
    QVector<float> mono(frames);
    for (int i = 0; i < frames; ++i)
    {
        float s = 0;
        for (int c = 0; c < channels; ++c)
            s += qFromLittleEndian<qint16>(pcm.constData() + (i * channels + c) * 2) / 32768.0f;
        mono[i] = s / channels;
    }
    double rpos = 0;
    m_file = resample16k(mono.constData(), frames, rate, rpos);
    m_ring.clear();
    m_total = m_lastSent = 0;
    m_filePos = 0;
    prepareModel(this, m_engine, m_modelReady);
    m_timer->start();
    return true;
}
