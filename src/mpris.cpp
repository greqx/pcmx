// Copyright (c) 2026 Greg
#include "mpris.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDBusAbstractAdaptor>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QUrl>
#include <QWindow>
#include <QtGlobal>

#include <cmath>

#include "backend.h"

namespace {

const QString kServiceName = QStringLiteral("org.mpris.MediaPlayer2.pcmx");
const QString kObjectPath = QStringLiteral("/org/mpris/MediaPlayer2");
const QString kRootInterface = QStringLiteral("org.mpris.MediaPlayer2");
const QString kPlayerInterface = QStringLiteral("org.mpris.MediaPlayer2.Player");
const QString kPropertiesInterface = QStringLiteral("org.freedesktop.DBus.Properties");

} // пространство имён

class MprisRootAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
    Q_PROPERTY(bool CanQuit READ canQuit)
    Q_PROPERTY(bool CanRaise READ canRaise)
    Q_PROPERTY(bool HasTrackList READ hasTrackList)
    Q_PROPERTY(QString Identity READ identity)
    Q_PROPERTY(QString DesktopEntry READ desktopEntry)
    Q_PROPERTY(QStringList SupportedUriSchemes READ supportedUriSchemes)
    Q_PROPERTY(QStringList SupportedMimeTypes READ supportedMimeTypes)

public:
    explicit MprisRootAdaptor(MprisService *service) : QDBusAbstractAdaptor(service), m_service(service) {}

    bool canQuit() const { return true; }
    bool canRaise() const { return true; }
    bool hasTrackList() const { return false; }
    QString identity() const { return QStringLiteral("pcmx"); }
    QString desktopEntry() const { return QStringLiteral("pcmx"); }
    QStringList supportedUriSchemes() const { return {QStringLiteral("file")}; }
    QStringList supportedMimeTypes() const {
        return {
            QStringLiteral("audio/mpeg"), QStringLiteral("audio/flac"), QStringLiteral("audio/ogg"),
            QStringLiteral("audio/opus"), QStringLiteral("audio/mp4"),  QStringLiteral("audio/aac"),
            QStringLiteral("audio/wav"),  QStringLiteral("audio/x-wav"),
        };
    }

public slots:
    void Raise() { m_service->raiseWindow(); }
    void Quit() { m_service->quit(); }

private:
    MprisService *m_service = nullptr;
};

class MprisPlayerAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ playbackStatus)
    Q_PROPERTY(QString LoopStatus READ loopStatus WRITE setLoopStatus)
    Q_PROPERTY(double Rate READ rate)
    Q_PROPERTY(bool Shuffle READ shuffle)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(double Volume READ volume WRITE setVolume)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(double MinimumRate READ minimumRate)
    Q_PROPERTY(double MaximumRate READ maximumRate)
    Q_PROPERTY(bool CanGoNext READ canGoNext)
    Q_PROPERTY(bool CanGoPrevious READ canGoPrevious)
    Q_PROPERTY(bool CanPlay READ canPlay)
    Q_PROPERTY(bool CanPause READ canPause)
    Q_PROPERTY(bool CanSeek READ canSeek)
    Q_PROPERTY(bool CanControl READ canControl)

public:
    explicit MprisPlayerAdaptor(MprisService *service) : QDBusAbstractAdaptor(service), m_service(service) {}

    QString playbackStatus() const { return m_service->playbackStatus(); }
    QString loopStatus() const { return m_service->loopStatus(); }
    void setLoopStatus(const QString &status) { m_service->setLoopStatus(status); }
    double rate() const { return 1.0; }
    bool shuffle() const { return false; }
    QVariantMap metadata() const { return m_service->metadata(); }
    double volume() const { return m_service->volume(); }
    void setVolume(double value) { m_service->setVolume(value); }
    qlonglong position() const { return m_service->position(); }
    double minimumRate() const { return 1.0; }
    double maximumRate() const { return 1.0; }
    bool canGoNext() const { return m_service->canGoNext(); }
    bool canGoPrevious() const { return m_service->canGoPrevious(); }
    bool canPlay() const { return m_service->canPlay(); }
    bool canPause() const { return m_service->canPause(); }
    bool canSeek() const { return m_service->canSeek(); }
    bool canControl() const { return true; }

public slots:
    void Next() { m_service->m_backend->next(); }
    void Previous() { m_service->m_backend->previous(); }
    void Pause() { m_service->m_backend->pause(); }
    void PlayPause() { m_service->m_backend->togglePlay(); }
    void Stop() { m_service->m_backend->stop(); }
    void Play() { m_service->m_backend->play(); }
    void Seek(qlonglong Offset) { m_service->m_backend->seekRelative(static_cast<double>(Offset) / 1000000.0); }
    void SetPosition(const QDBusObjectPath &TrackId, qlonglong Position) {
        if (TrackId.path() == m_service->currentTrackId())
            m_service->m_backend->seek(static_cast<double>(Position) / 1000000.0);
    }
    void OpenUri(const QString &Uri) { Q_UNUSED(Uri) }

private:
    MprisService *m_service = nullptr;
};

MprisService::MprisService(Backend *backend, QWindow *window, const QDBusConnection &bus, QObject *parent)
    : QObject(parent), m_backend(backend), m_window(window), m_bus(bus) {
    if (!m_backend)
        return;

    // Адаптеры должны существовать до регистрации объекта: QtDBus находит их
    // среди дочерних объектов и экспортирует каждый со своим интерфейсом.
    new MprisRootAdaptor(this);
    new MprisPlayerAdaptor(this);

    if (!m_bus.isConnected())
        return;
    if (!m_bus.registerObject(kObjectPath, this, QDBusConnection::ExportAdaptors))
        return;
    // Имя регистрируем после объекта, чтобы клиент не увидел сервис раньше,
    // чем на нём появятся свойства. Занятое имя не перехватываем.
    if (!m_bus.registerService(kServiceName)) {
        m_bus.unregisterObject(kObjectPath);
        return;
    }
    m_registered = true;
    m_published = playerSnapshot();

    connect(m_backend, &Backend::playbackChanged, this, &MprisService::publishChanges);
    connect(m_backend, &Backend::playlistsChanged, this, &MprisService::publishChanges);
    connect(m_backend, &Backend::tracksChanged, this, &MprisService::publishChanges);
    connect(m_backend, &Backend::selectionChanged, this, &MprisService::publishChanges);
    connect(m_backend, &Backend::durationChanged, this, &MprisService::publishChanges);
    connect(m_backend, &Backend::volumeChanged, this, &MprisService::publishChanges);
    connect(m_backend, &Backend::canPlayChanged, this, &MprisService::publishChanges);
    connect(m_backend, &Backend::seeked, this, &MprisService::sendSeeked);
}

MprisService::~MprisService() {
    if (!m_registered)
        return;
    m_bus.unregisterService(kServiceName);
    m_bus.unregisterObject(kObjectPath);
}

QString MprisService::playbackStatus() const {
    if (m_backend->playing())
        return QStringLiteral("Playing");
    if (m_backend->paused())
        return QStringLiteral("Paused");
    return QStringLiteral("Stopped");
}

QString MprisService::loopStatus() const {
    if (m_backend->playbackTrackRepeat())
        return QStringLiteral("Track");
    return m_backend->playbackRepeat() ? QStringLiteral("Playlist") : QStringLiteral("None");
}

bool MprisService::hasTrack() const {
    return m_backend->hasTrack();
}

QString MprisService::currentTrackId() const {
    const QString path = m_backend->currentTrackPath();
    if (!m_backend->hasTrack() || path.isEmpty())
        return {};
    const QByteArray hash = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex();
    return QStringLiteral("/org/pcmx/track/") + QString::fromLatin1(hash);
}

qlonglong MprisService::lengthUs() const {
    const double duration = m_backend->duration();
    return duration > 0 ? qRound64(duration * 1000000.0) : 0;
}

QVariantMap MprisService::metadata() const {
    QVariantMap map;
    if (!m_backend->hasTrack())
        return map;

    map.insert(QStringLiteral("mpris:trackid"), QVariant::fromValue(QDBusObjectPath(currentTrackId())));
    if (const qlonglong length = lengthUs(); length > 0)
        map.insert(QStringLiteral("mpris:length"), length);
    if (const QString title = m_backend->currentTitle(); !title.isEmpty())
        map.insert(QStringLiteral("xesam:title"), title);
    if (const QString artist = m_backend->currentArtist(); !artist.isEmpty())
        map.insert(QStringLiteral("xesam:artist"), QStringList{artist});
    if (const QString path = m_backend->currentTrackPath(); !path.isEmpty())
        map.insert(QStringLiteral("xesam:url"), QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded));
    return map;
}

double MprisService::volume() const {
    return m_backend->volume() / 100.0;
}

qlonglong MprisService::position() const {
    return qMax<qlonglong>(0, qRound64(m_backend->position() * 1000000.0));
}

bool MprisService::canGoNext() const {
    return hasTrack() || m_backend->canPlay();
}

bool MprisService::canGoPrevious() const {
    return hasTrack() || m_backend->canPlay();
}

bool MprisService::canPlay() const {
    return m_backend->canPlay();
}

bool MprisService::canPause() const {
    return m_backend->playing() || m_backend->paused();
}

bool MprisService::canSeek() const {
    return hasTrack() && (m_backend->playing() || m_backend->paused());
}

void MprisService::setLoopStatus(const QString &status) {
    if (status == QLatin1String("None")) {
        m_backend->setPlaybackRepeat(false);
        m_backend->setPlaybackTrackRepeat(false);
    } else if (status == QLatin1String("Playlist")) {
        m_backend->setPlaybackRepeat(true);
        m_backend->setPlaybackTrackRepeat(false);
    } else if (status == QLatin1String("Track")) {
        // Сначала включаем трек, чтобы внешний клиент увидел один переход
        // LoopStatus, а уже потом снимаем повтор папки.
        m_backend->setPlaybackTrackRepeat(true);
        if (m_backend->playbackTrackRepeat())
            m_backend->setPlaybackRepeat(false);
    }
}

void MprisService::setVolume(double value) {
    if (!std::isfinite(value))
        return;
    m_backend->setVolume(qRound(qBound(0.0, value, 1.0) * 100.0));
}

void MprisService::raiseWindow() {
    if (!m_window)
        return;
    m_window->show();
    m_window->raise();
    m_window->requestActivate();
}

void MprisService::quit() {
    QCoreApplication::quit();
}

QVariantMap MprisService::playerSnapshot() const {
    QVariantMap properties;
    properties.insert(QStringLiteral("PlaybackStatus"), playbackStatus());
    properties.insert(QStringLiteral("LoopStatus"), loopStatus());
    properties.insert(QStringLiteral("Metadata"), metadata());
    properties.insert(QStringLiteral("Volume"), volume());
    properties.insert(QStringLiteral("CanGoNext"), canGoNext());
    properties.insert(QStringLiteral("CanGoPrevious"), canGoPrevious());
    properties.insert(QStringLiteral("CanPlay"), canPlay());
    properties.insert(QStringLiteral("CanPause"), canPause());
    properties.insert(QStringLiteral("CanSeek"), canSeek());
    return properties;
}

void MprisService::publishChanges() {
    if (!m_registered)
        return;
    const QVariantMap current = playerSnapshot();
    QVariantMap changed;
    for (auto it = current.cbegin(); it != current.cend(); ++it) {
        if (!m_published.contains(it.key()) || m_published.value(it.key()) != it.value())
            changed.insert(it.key(), it.value());
    }
    m_published = current;
    if (changed.isEmpty())
        return;

    QDBusMessage signal = QDBusMessage::createSignal(kObjectPath, kPropertiesInterface, QStringLiteral("PropertiesChanged"));
    signal << kPlayerInterface << changed << QStringList();
    m_bus.send(signal);
}

void MprisService::sendSeeked(double seconds) {
    if (!m_registered)
        return;
    QDBusMessage signal = QDBusMessage::createSignal(kObjectPath, kPlayerInterface, QStringLiteral("Seeked"));
    signal << qMax<qlonglong>(0, qRound64(seconds * 1000000.0));
    m_bus.send(signal);
}

#include "mpris.moc"
