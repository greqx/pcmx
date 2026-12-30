// Copyright (c) 2026 Greg
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVector>

#include "audioplayer.h"

class FilePicker;

// Вся музыкальная библиотека и состояние плеера. Папки-плейлисты лежат на
// диске как есть; класс хранит только их пути и флаги.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList playlists READ playlists NOTIFY playlistsChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY tracksChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int selectedPlaylist READ selectedPlaylist NOTIFY selectionChanged)
    Q_PROPERTY(int playbackPlaylist READ playbackPlaylist NOTIFY playbackChanged)
    Q_PROPERTY(int currentTrack READ currentTrack NOTIFY playbackChanged)
    Q_PROPERTY(bool hasTrack READ hasTrack NOTIFY playbackChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playbackChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY playbackChanged)
    Q_PROPERTY(bool canPlay READ canPlay NOTIFY canPlayChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(int volume READ volume NOTIFY volumeChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
    Q_PROPERTY(QString currentTitle READ currentTitle NOTIFY playbackChanged)
    Q_PROPERTY(QString currentArtist READ currentArtist NOTIFY playbackChanged)
    Q_PROPERTY(QString currentPlaylistName READ currentPlaylistName NOTIFY playbackChanged)
    Q_PROPERTY(bool discordEnabled READ discordEnabled NOTIFY discordEnabledChanged)

public:
    // Тесты передают поддельный движок, поддельный выбор папки, синхронное
    // сканирование и временный файл состояния. Приложение использует значения
    // по умолчанию.
    explicit Backend(AudioPlayer *player = nullptr, FilePicker *picker = nullptr, bool asyncScan = true,
                     const QString &statePath = {}, QObject *parent = nullptr);
    ~Backend() override;

    QVariantList playlists() const { return m_playlistsView; }
    QVariantList tracks() const { return m_tracksView; }
    QString filter() const { return m_filter; }
    int selectedPlaylist() const { return m_selected; }
    int playbackPlaylist() const;
    int currentTrack() const { return m_currentTrack; }
    bool hasTrack() const { return !m_playbackId.isEmpty() && m_currentTrack >= 0; }
    bool playing() const { return m_state == Playing; }
    bool paused() const { return m_state == Paused; }
    bool canPlay() const { return m_canPlay; }
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    int volume() const { return m_volume; }
    QString notice() const { return m_notice; }
    QString currentTitle() const;
    QString currentArtist() const;
    QString currentTrackPath() const;
    QString currentPlaylistName() const;
    bool playbackRepeat() const;
    bool playbackTrackRepeat() const;
    bool discordEnabled() const { return m_discordEnabled; }

    Q_INVOKABLE void chooseFolder();
    Q_INVOKABLE void addFolder(const QUrl &folder);
    Q_INVOKABLE void selectPlaylist(int index);
    Q_INVOKABLE void setFilter(const QString &filter);
    Q_INVOKABLE void stepPlaylist(int delta);
    Q_INVOKABLE void playPlaylist(int index);
    Q_INVOKABLE void playSelected();
    Q_INVOKABLE void playTrack(int index);
    Q_INVOKABLE void activateTrack(int index);
    Q_INVOKABLE int trackIndexAt(int row) const;
    Q_INVOKABLE void moveTrack(int from, int to);
    Q_INVOKABLE void toggleTrackRepeat(int index);
    Q_INVOKABLE void togglePlay();
    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void setPlaybackRepeat(bool enabled);
    Q_INVOKABLE void toggleRepeat(int index);
    void setPlaybackTrackRepeat(bool enabled);
    Q_INVOKABLE void setDiscordEnabled(bool enabled);
    Q_INVOKABLE void toggleDiscord();
    Q_INVOKABLE void removePlaylist(int index);
    Q_INVOKABLE void next();
    Q_INVOKABLE void previous();
    Q_INVOKABLE void seek(double seconds);
    Q_INVOKABLE void seekRelative(double delta);
    Q_INVOKABLE void setVolume(int volume);
    Q_INVOKABLE void adjustVolume(int delta);
    Q_INVOKABLE void rescan();
    Q_INVOKABLE void dismissNotice();

signals:
    void playlistsChanged();
    void tracksChanged();
    void filterChanged();
    void selectionChanged();
    void playbackChanged();
    void positionChanged();
    void seeked(double seconds);
    void durationChanged();
    void volumeChanged();
    void noticeChanged();
    void canPlayChanged();
    void discordEnabledChanged();

private:
    struct Track {
        QString path;
        QString title;
        QString artist;
        qint64 durationMs = 0;
    };

    struct Playlist {
        QString id;
        QString path;
        QString name;
        QVector<Track> tracks;
        // Пользовательский порядок путей; пустой означает естественную
        // сортировку сканера.
        QStringList order;
        // Пути треков, которые играют по кругу сами по себе.
        QStringList repeatTracks;
        bool repeat = false;
        bool missing = false;
        bool scanning = false;
    };

    struct ScanResult {
        QString id;
        QVector<Track> tracks;
        bool missing = false;
    };

    enum State { Stopped, Playing, Paused };

    static ScanResult scanFolder(const QString &id, const QString &path);
    static bool isMusicFile(const QString &path);

    int indexOfId(const QString &id) const;
    Playlist *playlistById(const QString &id);
    const Playlist *playlistById(const QString &id) const;
    bool isTrackRepeating(const Playlist &playlist, int trackIndex) const;
    void rebuildPlaylists();
    void rebuildTracks();
    void updateCanPlay();
    void startScan(int index);
    void applyScan(const ScanResult &result);

    void startTrack(const QString &playlistId, int trackIndex);
    void stopPlayback(bool clearTrack);
    void stopAtEnd();
    void setState(State state);
    void handleFinished();
    void handleFailure(const QString &message);
    void handleStartFailed(const QString &message);
    void setNotice(const QString &notice);
    void clearNotice() { setNotice({}); }

    void loadState();
    void saveState();
    void flushState();

    QVector<Playlist> m_playlists;
    QVariantList m_playlistsView;
    QVariantList m_tracksView;
    // Индекс строки списка треков в реальном порядке папки: при активном
    // фильтре видимые строки идут выборочно.
    QVector<int> m_trackRows;
    QString m_filter;

    AudioPlayer *m_player = nullptr;
    FilePicker *m_picker = nullptr;
    bool m_asyncScan = true;
    QString m_statePath;
    bool m_loaded = false;

    int m_selected = -1;
    QString m_playbackId;
    int m_currentTrack = -1;
    State m_state = Stopped;
    double m_position = 0;
    double m_duration = 0;
    int m_volume = 70;
    bool m_discordEnabled = false;
    int m_failureCount = 0;
    bool m_canPlay = false;
    QString m_notice;
    QTimer m_volumeSave;
    bool m_volumeDirty = false;
};
