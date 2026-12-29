// Copyright (c) 2026 Greg
#pragma once

#include <QDBusConnection>
#include <QObject>
#include <QVariantMap>

class Backend;
class QWindow;
class MprisRootAdaptor;
class MprisPlayerAdaptor;

// Отдаёт состояние pcmx по MPRIS 2 через D-Bus сессии. Это общий стандарт
// freedesktop, поэтому системные виджеты и медиа-клавиши не зависят от
// конкретного рабочего стола. Без шины плеер продолжает работать как обычно.
class MprisService : public QObject {
    Q_OBJECT

public:
    explicit MprisService(Backend *backend, QWindow *window = nullptr,
                          const QDBusConnection &bus = QDBusConnection::sessionBus(),
                          QObject *parent = nullptr);
    ~MprisService() override;

private:
    friend class MprisRootAdaptor;
    friend class MprisPlayerAdaptor;

    QString playbackStatus() const;
    QString loopStatus() const;
    QVariantMap metadata() const;
    double volume() const;
    qlonglong position() const;
    qlonglong lengthUs() const;
    bool canGoNext() const;
    bool canGoPrevious() const;
    bool canPlay() const;
    bool canPause() const;
    bool canSeek() const;
    bool hasTrack() const;
    QString currentTrackId() const;

    void setLoopStatus(const QString &status);
    void setVolume(double value);
    void raiseWindow();
    void quit();

    QVariantMap playerSnapshot() const;
    void publishChanges();
    void sendSeeked(double seconds);

    Backend *m_backend = nullptr;
    QWindow *m_window = nullptr;
    QDBusConnection m_bus;
    QVariantMap m_published;
    bool m_registered = false;
};
