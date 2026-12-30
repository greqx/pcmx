// Copyright (c) 2026 Greg
#include "backend.h"

#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>
#include <QtConcurrent>

#include <algorithm>

#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/tag.h>

#include "filepicker.h"
#include "mpvplayer.h"

namespace {

bool hasMusicSuffix(const QString &path) {
    static const QSet<QString> suffixes{
        QStringLiteral("mp3"),  QStringLiteral("flac"), QStringLiteral("ogg"), QStringLiteral("oga"),
        QStringLiteral("opus"), QStringLiteral("m4a"),  QStringLiteral("aac"), QStringLiteral("wav"),
    };
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}

QString tagText(const TagLib::String &value) {
    return QString::fromStdString(value.to8Bit(true)).trimmed();
}

} // пространство имён

Backend::Backend(AudioPlayer *player, FilePicker *picker, bool asyncScan, const QString &statePath, QObject *parent)
    : QObject(parent),
      m_player(player ? player : new MpvPlayer(false, this)),
      m_picker(picker),
      m_asyncScan(asyncScan),
      m_statePath(statePath.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/state.json"
                      : statePath) {
    m_volumeSave.setSingleShot(true);
    m_volumeSave.setInterval(350);
    connect(&m_volumeSave, &QTimer::timeout, this, &Backend::flushState);

    connect(m_player, &AudioPlayer::positionChanged, this, [this](double seconds) {
        if (!hasTrack() || m_state == Stopped)
            return;
        if (m_duration > 0)
            seconds = qMin(seconds, m_duration);
        if (qAbs(seconds - m_position) < 0.0001)
            return;
        m_position = qMax(0.0, seconds);
        emit positionChanged();
    });
    connect(m_player, &AudioPlayer::durationChanged, this, [this](double seconds) {
        if (!hasTrack() || seconds <= 0 || qAbs(seconds - m_duration) < 0.01)
            return;
        m_duration = seconds;
        emit durationChanged();
    });
    connect(m_player, &AudioPlayer::loaded, this, [this] { m_failureCount = 0; });
    connect(m_player, &AudioPlayer::finished, this, &Backend::handleFinished);
    connect(m_player, &AudioPlayer::failed, this, &Backend::handleFailure);
    connect(m_player, &AudioPlayer::startFailed, this, &Backend::handleStartFailed);

    if (m_picker) {
        connect(m_picker, &FilePicker::folderSelected, this, [this](const QUrl &url) { addFolder(url); });
        connect(m_picker, &FilePicker::failed, this, [this](const QString &message) { setNotice(message); });
    }

    loadState();
    m_loaded = true;
    m_player->setVolume(m_volume);
    rebuildPlaylists();
    rebuildTracks();
    updateCanPlay();
    for (int i = 0; i < m_playlists.size(); ++i)
        startScan(i);
    m_player->start();
}

Backend::~Backend() {
    flushState();
}

int Backend::playbackPlaylist() const {
    return indexOfId(m_playbackId);
}

QString Backend::currentTitle() const {
    const Playlist *playlist = playlistById(m_playbackId);
    if (!playlist || m_currentTrack < 0 || m_currentTrack >= playlist->tracks.size())
        return {};
    return playlist->tracks.at(m_currentTrack).title;
}

QString Backend::currentArtist() const {
    const Playlist *playlist = playlistById(m_playbackId);
    if (!playlist || m_currentTrack < 0 || m_currentTrack >= playlist->tracks.size())
        return {};
    return playlist->tracks.at(m_currentTrack).artist;
}

QString Backend::currentTrackPath() const {
    const Playlist *playlist = playlistById(m_playbackId);
    if (!playlist || m_currentTrack < 0 || m_currentTrack >= playlist->tracks.size())
        return {};
    return playlist->tracks.at(m_currentTrack).path;
}

QString Backend::currentPlaylistName() const {
    const Playlist *playlist = playlistById(m_playbackId);
    return playlist ? playlist->name : QString();
}

bool Backend::playbackRepeat() const {
    const int index = hasTrack() ? playbackPlaylist() : m_selected;
    return index >= 0 && index < m_playlists.size() && m_playlists.at(index).repeat;
}

bool Backend::playbackTrackRepeat() const {
    if (!hasTrack())
        return false;
    const Playlist *playlist = playlistById(m_playbackId);
    return playlist && isTrackRepeating(*playlist, m_currentTrack);
}

int Backend::indexOfId(const QString &id) const {
    if (id.isEmpty())
        return -1;
    for (int i = 0; i < m_playlists.size(); ++i)
        if (m_playlists.at(i).id == id)
            return i;
    return -1;
}

Backend::Playlist *Backend::playlistById(const QString &id) {
    const int index = indexOfId(id);
    return index >= 0 ? &m_playlists[index] : nullptr;
}

const Backend::Playlist *Backend::playlistById(const QString &id) const {
    const int index = indexOfId(id);
    return index >= 0 ? &m_playlists.at(index) : nullptr;
}

bool Backend::isTrackRepeating(const Playlist &playlist, int trackIndex) const {
    return trackIndex >= 0 && trackIndex < playlist.tracks.size()
           && playlist.repeatTracks.contains(playlist.tracks.at(trackIndex).path);
}

bool Backend::isMusicFile(const QString &path) {
    return hasMusicSuffix(path);
}

void Backend::rebuildPlaylists() {
    m_playlistsView.clear();
    for (int i = 0; i < m_playlists.size(); ++i) {
        const Playlist &playlist = m_playlists.at(i);
        QVariantMap item;
        item.insert(QStringLiteral("name"), playlist.name);
        item.insert(QStringLiteral("path"), playlist.path);
        item.insert(QStringLiteral("count"), playlist.tracks.size());
        item.insert(QStringLiteral("repeat"), playlist.repeat);
        item.insert(QStringLiteral("scanning"), playlist.scanning);
        item.insert(QStringLiteral("missing"), playlist.missing && !playlist.scanning);
        item.insert(QStringLiteral("playing"), playlist.id == m_playbackId && m_state != Stopped);
        m_playlistsView.append(item);
    }
}

void Backend::rebuildTracks() {
    m_tracksView.clear();
    m_trackRows.clear();
    if (m_selected < 0 || m_selected >= m_playlists.size())
        return;
    const Playlist &playlist = m_playlists.at(m_selected);
    const QString query = m_filter.trimmed();
    m_tracksView.reserve(playlist.tracks.size());
    m_trackRows.reserve(playlist.tracks.size());
    for (int i = 0; i < playlist.tracks.size(); ++i) {
        const Track &track = playlist.tracks.at(i);
        // Поиск только выбирает строки для показа: порядок папки не меняется,
        // поэтому следующая и предыдущая песни остаются альбомными.
        if (!query.isEmpty() && !track.title.contains(query, Qt::CaseInsensitive)
            && !track.artist.contains(query, Qt::CaseInsensitive)
            && !track.path.contains(query, Qt::CaseInsensitive))
            continue;
        QVariantMap item;
        item.insert(QStringLiteral("index"), i);
        item.insert(QStringLiteral("title"), track.title);
        item.insert(QStringLiteral("artist"), track.artist);
        item.insert(QStringLiteral("path"), track.path);
        item.insert(QStringLiteral("duration"), track.durationMs / 1000.0);
        item.insert(QStringLiteral("repeat"), playlist.repeatTracks.contains(track.path));
        m_tracksView.append(item);
        m_trackRows.append(i);
    }
}

int Backend::trackIndexAt(int row) const {
    return row >= 0 && row < m_trackRows.size() ? m_trackRows.at(row) : -1;
}

void Backend::setFilter(const QString &filter) {
    if (m_filter == filter)
        return;
    m_filter = filter;
    rebuildTracks();
    emit filterChanged();
    emit tracksChanged();
}

void Backend::updateCanPlay() {
    bool canPlay = hasTrack();
    if (!canPlay && m_selected >= 0 && m_selected < m_playlists.size()) {
        const Playlist &playlist = m_playlists.at(m_selected);
        canPlay = !playlist.scanning && !playlist.missing && !playlist.tracks.isEmpty();
    }
    if (canPlay != m_canPlay) {
        m_canPlay = canPlay;
        emit canPlayChanged();
    }
}

void Backend::setNotice(const QString &notice) {
    if (m_notice == notice)
        return;
    m_notice = notice;
    emit noticeChanged();
}

void Backend::dismissNotice() {
    clearNotice();
}

Backend::ScanResult Backend::scanFolder(const QString &id, const QString &path) {
    ScanResult result;
    result.id = id;
    const QFileInfo directory(path);
    if (!directory.exists() || !directory.isDir()) {
        result.missing = true;
        return result;
    }

    struct Found {
        QString path;
        QString fileName;
    };
    QVector<Found> found;
    QDirIterator iterator(path, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        iterator.next();
        const QFileInfo info = iterator.fileInfo();
        if (isMusicFile(info.fileName()))
            found.append({info.absoluteFilePath(), info.fileName()});
    }

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(found.begin(), found.end(), [&collator](const Found &a, const Found &b) {
        return collator.compare(a.fileName, b.fileName) < 0;
    });

    result.tracks.reserve(found.size());
    for (const Found &entry : found) {
        Track track;
        track.path = entry.path;
        track.title = QFileInfo(entry.fileName).completeBaseName();
        // TagLib только читает теги и никогда не записывает их в музыкальные файлы.
        TagLib::FileRef file(QFile::encodeName(entry.path).constData(), true, TagLib::AudioProperties::Average);
        if (!file.isNull()) {
            if (TagLib::Tag *tag = file.tag()) {
                const QString title = tagText(tag->title());
                const QString artist = tagText(tag->artist());
                if (!title.isEmpty())
                    track.title = title;
                track.artist = artist;
            }
            if (TagLib::AudioProperties *properties = file.audioProperties())
                track.durationMs = properties->lengthInMilliseconds();
        }
        result.tracks.append(track);
    }
    return result;
}

void Backend::startScan(int index) {
    if (index < 0 || index >= m_playlists.size())
        return;
    Playlist &playlist = m_playlists[index];
    playlist.scanning = true;
    rebuildPlaylists();
    emit playlistsChanged();
    updateCanPlay();

    const QString id = playlist.id;
    const QString path = playlist.path;
    if (!m_asyncScan) {
        applyScan(scanFolder(id, path));
        return;
    }
    auto *watcher = new QFutureWatcher<ScanResult>(this);
    connect(watcher, &QFutureWatcher<ScanResult>::finished, this, [this, watcher] {
        const ScanResult result = watcher->result();
        watcher->deleteLater();
        applyScan(result);
    });
    watcher->setFuture(QtConcurrent::run([id, path] { return scanFolder(id, path); }));
}

void Backend::applyScan(const ScanResult &result) {
    const int index = indexOfId(result.id);
    if (index < 0)
        return;
    Playlist &playlist = m_playlists[index];

    QString playingPath;
    if (playlist.id == m_playbackId && hasTrack() && m_currentTrack < playlist.tracks.size())
        playingPath = playlist.tracks.at(m_currentTrack).path;

    if (result.missing) {
        playlist.tracks.clear();
    } else if (playlist.order.isEmpty()) {
        playlist.tracks = result.tracks;
    } else {
        // Сохраняем перестановку, выкидываем исчезнувшие файлы и дописываем
        // новые в естественном порядке сканера.
        QHash<QString, int> byPath;
        for (int i = 0; i < result.tracks.size(); ++i)
            byPath.insert(result.tracks.at(i).path, i);
        QVector<Track> ordered;
        ordered.reserve(result.tracks.size());
        QSet<int> used;
        for (const QString &path : playlist.order) {
            const auto it = byPath.constFind(path);
            if (it != byPath.cend() && !used.contains(it.value())) {
                ordered.append(result.tracks.at(it.value()));
                used.insert(it.value());
            }
        }
        for (int i = 0; i < result.tracks.size(); ++i)
            if (!used.contains(i))
                ordered.append(result.tracks.at(i));
        playlist.tracks = ordered;
        playlist.order.clear();
        for (const Track &track : playlist.tracks)
            playlist.order.append(track.path);
    }
    if (!result.missing) {
        QSet<QString> available;
        for (const Track &track : playlist.tracks)
            available.insert(track.path);
        QStringList repeatTracks;
        for (const QString &path : playlist.repeatTracks)
            if (available.contains(path) && !repeatTracks.contains(path))
                repeatTracks.append(path);
        playlist.repeatTracks = repeatTracks;
    }
    playlist.missing = result.missing;
    playlist.scanning = false;

    if (!playingPath.isEmpty()) {
        int found = -1;
        for (int i = 0; i < playlist.tracks.size(); ++i) {
            if (playlist.tracks.at(i).path == playingPath) {
                found = i;
                break;
            }
        }
        if (found >= 0) {
            if (found != m_currentTrack) {
                m_currentTrack = found;
                emit playbackChanged();
            }
            if (m_state == Stopped) {
                m_duration = playlist.tracks.at(found).durationMs / 1000.0;
                emit durationChanged();
            }
        } else {
            // Файл, который играл, исчез с диска. Держим состояние
            // приложения согласованным, а не переходим по списку, в котором
            // больше нет того, что играет mpv.
            stopPlayback(true);
        }
    }

    rebuildPlaylists();
    rebuildTracks();
    emit playlistsChanged();
    emit tracksChanged();
    updateCanPlay();
}

void Backend::chooseFolder() {
    if (!m_picker) {
        setNotice(tr("Folder selection is not available."));
        return;
    }
    m_picker->openFolder();
}

void Backend::addFolder(const QUrl &folder) {
    if (!folder.isLocalFile()) {
        setNotice(tr("Only local folders can be added."));
        return;
    }
    const QString rawPath = folder.toLocalFile();
    const QFileInfo info(rawPath);
    if (rawPath.isEmpty() || !info.exists() || !info.isDir()) {
        setNotice(tr("Folder not found: %1").arg(rawPath));
        return;
    }
    const QString path = info.canonicalFilePath().isEmpty() ? info.absoluteFilePath() : info.canonicalFilePath();

    for (int i = 0; i < m_playlists.size(); ++i) {
        if (m_playlists.at(i).path != path)
            continue;
        selectPlaylist(i);
        if (m_playlists.at(i).missing)
            startScan(i);
        setNotice(tr("That folder is already in your library."));
        return;
    }

    Playlist playlist;
    playlist.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    playlist.path = path;
    playlist.name = info.fileName().isEmpty() ? path : info.fileName();
    playlist.scanning = true;
    const int index = m_playlists.size();
    m_playlists.append(playlist);
    if (m_selected < 0) {
        m_selected = index;
        emit selectionChanged();
    }
    clearNotice();
    rebuildPlaylists();
    rebuildTracks();
    emit playlistsChanged();
    emit tracksChanged();
    updateCanPlay();
    saveState();
    startScan(index);
}

void Backend::selectPlaylist(int index) {
    if (index < 0 || index >= m_playlists.size() || index == m_selected)
        return;
    m_selected = index;
    // Новый плейлист и новый поиск: старый запрос здесь только прятал бы треки.
    if (!m_filter.isEmpty()) {
        m_filter.clear();
        emit filterChanged();
    }
    saveState();
    emit selectionChanged();
    rebuildTracks();
    emit tracksChanged();
    updateCanPlay();
}

void Backend::stepPlaylist(int delta) {
    if (m_playlists.isEmpty())
        return;
    const int count = m_playlists.size();
    const int current = m_selected < 0 ? 0 : m_selected;
    selectPlaylist(((current + delta) % count + count) % count);
}

void Backend::startTrack(const QString &playlistId, int trackIndex) {
    const int index = indexOfId(playlistId);
    if (index < 0)
        return;
    const Playlist &playlist = m_playlists.at(index);
    if (trackIndex < 0 || trackIndex >= playlist.tracks.size())
        return;

    m_playbackId = playlistId;
    m_currentTrack = trackIndex;
    m_position = 0;
    m_duration = playlist.tracks.at(trackIndex).durationMs / 1000.0;
    m_state = Playing;
    rebuildPlaylists();
    emit playlistsChanged();
    emit playbackChanged();
    emit positionChanged();
    emit durationChanged();
    updateCanPlay();

    m_player->load(playlist.tracks.at(trackIndex).path);
    m_player->setPaused(false);
}

void Backend::stopPlayback(bool clearTrack) {
    m_player->stop();
    if (clearTrack) {
        m_playbackId.clear();
        m_currentTrack = -1;
        m_duration = 0;
    }
    m_position = 0;
    m_state = Stopped;
    m_failureCount = 0;
    rebuildPlaylists();
    emit playlistsChanged();
    emit positionChanged();
    emit durationChanged();
    emit playbackChanged();
    updateCanPlay();
}

void Backend::stopAtEnd() {
    m_player->stop();
    m_position = 0;
    m_state = Stopped;
    m_failureCount = 0;
    rebuildPlaylists();
    emit playlistsChanged();
    emit positionChanged();
    emit playbackChanged();
    updateCanPlay();
}

void Backend::setState(State state) {
    if (m_state == state)
        return;
    m_state = state;
    rebuildPlaylists();
    emit playbackChanged();
    emit playlistsChanged();
    updateCanPlay();
}

void Backend::handleFinished() {
    if (!hasTrack() || m_state == Stopped)
        return;
    const Playlist *playlist = playlistById(m_playbackId);
    if (!playlist) {
        stopPlayback(true);
        return;
    }
    if (isTrackRepeating(*playlist, m_currentTrack)) {
        startTrack(m_playbackId, m_currentTrack);
        return;
    }
    const int nextIndex = m_currentTrack + 1;
    if (nextIndex < playlist->tracks.size()) {
        startTrack(m_playbackId, nextIndex);
    } else if (playlist->repeat) {
        startTrack(m_playbackId, 0);
    } else {
        // Без повтора папка заканчивается сама: следующая папка
        // никогда не включается автоматически.
        stopAtEnd();
    }
}

void Backend::handleFailure(const QString &message) {
    setNotice(message);
    if (m_state != Playing && m_state != Paused)
        return;
    const Playlist *playlist = playlistById(m_playbackId);
    if (!playlist || playlist->tracks.isEmpty()) {
        stopPlayback(true);
        return;
    }
    ++m_failureCount;
    if (m_failureCount >= playlist->tracks.size()) {
        stopAtEnd();
        return;
    }
    const int nextIndex = m_currentTrack + 1;
    if (nextIndex < playlist->tracks.size())
        startTrack(m_playbackId, nextIndex);
    else if (playlist->repeat)
        startTrack(m_playbackId, 0);
    else
        stopAtEnd();
}

void Backend::handleStartFailed(const QString &message) {
    setNotice(message);
    if (m_state == Playing || m_state == Paused)
        stopAtEnd();
}

void Backend::playSelected() {
    if (m_selected < 0 || m_selected >= m_playlists.size()) {
        setNotice(tr("Add a music folder first."));
        return;
    }
    const Playlist &playlist = m_playlists.at(m_selected);
    if (playlist.scanning) {
        setNotice(tr("This folder is still being scanned."));
        return;
    }
    if (playlist.missing || playlist.tracks.isEmpty()) {
        setNotice(tr("This folder has no playable music."));
        return;
    }
    m_failureCount = 0;
    clearNotice();
    startTrack(playlist.id, 0);
}

void Backend::playPlaylist(int index) {
    if (index < 0 || index >= m_playlists.size())
        return;
    selectPlaylist(index);
    playSelected();
}

void Backend::playTrack(int index) {
    if (m_selected < 0 || m_selected >= m_playlists.size())
        return;
    const Playlist &playlist = m_playlists.at(m_selected);
    if (playlist.scanning) {
        setNotice(tr("This folder is still being scanned."));
        return;
    }
    if (index < 0 || index >= playlist.tracks.size())
        return;
    m_failureCount = 0;
    clearNotice();
    startTrack(playlist.id, index);
}

void Backend::activateTrack(int index) {
    if (m_selected < 0 || m_selected >= m_playlists.size())
        return;
    const Playlist &playlist = m_playlists.at(m_selected);
    // Клик по строке, которая уже играет или стоит на паузе, ставит паузу или
    // продолжает её, а не начинает трек с начала.
    if (playlist.id == m_playbackId && index == m_currentTrack && (m_state == Playing || m_state == Paused)) {
        togglePlay();
        return;
    }
    playTrack(index);
}

void Backend::moveTrack(int from, int to) {
    if (m_selected < 0 || m_selected >= m_playlists.size())
        return;
    Playlist &playlist = m_playlists[m_selected];
    const int count = playlist.tracks.size();
    if (from < 0 || from >= count || to < 0 || to >= count || from == to)
        return;

    const Track moved = playlist.tracks.takeAt(from);
    playlist.tracks.insert(to, moved);

    // Если переставляют текущий трек или строку вокруг него, сдвигаем индекс
    // так, чтобы играющий файл остался тем же.
    if (playlist.id == m_playbackId && hasTrack()) {
        int next = m_currentTrack;
        if (m_currentTrack == from) {
            next = to;
        } else if (from < m_currentTrack && to >= m_currentTrack) {
            --next;
        } else if (from > m_currentTrack && to <= m_currentTrack) {
            ++next;
        }
        if (next != m_currentTrack) {
            m_currentTrack = next;
            emit playbackChanged();
        }
    }

    playlist.order.clear();
    playlist.order.reserve(playlist.tracks.size());
    for (const Track &track : playlist.tracks)
        playlist.order.append(track.path);

    rebuildTracks();
    emit tracksChanged();
    saveState();
}

void Backend::togglePlay() {
    if (m_state == Playing) {
        m_player->setPaused(true);
        setState(Paused);
    } else if (m_state == Paused) {
        m_player->setPaused(false);
        setState(Playing);
    } else {
        m_failureCount = 0;
        playSelected();
    }
}

void Backend::play() {
    if (m_state == Paused) {
        m_player->setPaused(false);
        setState(Playing);
    } else if (m_state == Stopped) {
        m_failureCount = 0;
        playSelected();
    }
}

void Backend::pause() {
    if (m_state != Playing)
        return;
    m_player->setPaused(true);
    setState(Paused);
}

void Backend::stop() {
    if (m_state == Stopped && !hasTrack())
        return;
    clearNotice();
    m_failureCount = 0;
    stopPlayback(true);
}

void Backend::setPlaybackRepeat(bool enabled) {
    const int index = hasTrack() ? playbackPlaylist() : m_selected;
    if (index < 0 || index >= m_playlists.size() || m_playlists.at(index).repeat == enabled)
        return;
    m_playlists[index].repeat = enabled;
    rebuildPlaylists();
    emit playlistsChanged();
    saveState();
}

void Backend::toggleRepeat(int index) {
    if (index < 0 || index >= m_playlists.size())
        return;
    m_playlists[index].repeat = !m_playlists[index].repeat;
    rebuildPlaylists();
    emit playlistsChanged();
    saveState();
}

void Backend::toggleTrackRepeat(int index) {
    if (m_selected < 0 || m_selected >= m_playlists.size())
        return;
    Playlist &playlist = m_playlists[m_selected];
    if (index < 0 || index >= playlist.tracks.size())
        return;
    const QString path = playlist.tracks.at(index).path;
    if (playlist.repeatTracks.contains(path))
        playlist.repeatTracks.removeAll(path);
    else
        playlist.repeatTracks.append(path);
    rebuildTracks();
    emit tracksChanged();
    saveState();
}

void Backend::setPlaybackTrackRepeat(bool enabled) {
    if (!hasTrack())
        return;
    Playlist *playlist = playlistById(m_playbackId);
    if (!playlist || m_currentTrack < 0 || m_currentTrack >= playlist->tracks.size())
        return;
    const QString path = playlist->tracks.at(m_currentTrack).path;
    if (playlist->repeatTracks.contains(path) == enabled)
        return;
    if (enabled)
        playlist->repeatTracks.append(path);
    else
        playlist->repeatTracks.removeAll(path);
    rebuildTracks();
    emit tracksChanged();
    saveState();
}

void Backend::setDiscordEnabled(bool enabled) {
    if (m_discordEnabled == enabled)
        return;
    m_discordEnabled = enabled;
    emit discordEnabledChanged();
    setNotice(enabled ? tr("Discord Rich Presence enabled.") : tr("Discord Rich Presence disabled."));
    saveState();
}

void Backend::toggleDiscord() {
    setDiscordEnabled(!m_discordEnabled);
}

void Backend::removePlaylist(int index) {
    if (index < 0 || index >= m_playlists.size())
        return;
    const QString id = m_playlists.at(index).id;
    const bool removedPlaying = id == m_playbackId;
    const bool removedBeforePlayback = indexOfId(m_playbackId) > index;
    m_playlists.removeAt(index);

    if (index < m_selected)
        --m_selected;
    else if (index == m_selected)
        m_selected = qMin(index, m_playlists.size() - 1);

    if (!m_filter.isEmpty()) {
        m_filter.clear();
        emit filterChanged();
    }

    clearNotice();
    if (removedPlaying) {
        stopPlayback(true);
        emit selectionChanged();
        rebuildTracks();
        emit tracksChanged();
    } else {
        rebuildPlaylists();
        rebuildTracks();
        emit playlistsChanged();
        emit tracksChanged();
        if (removedBeforePlayback)
            emit playbackChanged();
    }
    updateCanPlay();
    saveState();
}

void Backend::next() {
    clearNotice();
    m_failureCount = 0;
    if (!hasTrack()) {
        playSelected();
        return;
    }
    const Playlist *playlist = playlistById(m_playbackId);
    if (!playlist || playlist->tracks.isEmpty()) {
        stopPlayback(true);
        return;
    }
    const int nextIndex = m_currentTrack + 1;
    if (nextIndex < playlist->tracks.size())
        startTrack(m_playbackId, nextIndex);
    else if (playlist->repeat)
        startTrack(m_playbackId, 0);
    else
        stopAtEnd();
}

void Backend::previous() {
    clearNotice();
    m_failureCount = 0;
    if (!hasTrack()) {
        playSelected();
        return;
    }
    if (m_position > 3.0) {
        seek(0);
        return;
    }
    const Playlist *playlist = playlistById(m_playbackId);
    if (!playlist || playlist->tracks.isEmpty()) {
        stopPlayback(true);
        return;
    }
    if (m_currentTrack > 0)
        startTrack(m_playbackId, m_currentTrack - 1);
    else if (playlist->repeat && playlist->tracks.size() > 1)
        startTrack(m_playbackId, playlist->tracks.size() - 1);
    else
        seek(0);
}

void Backend::seek(double seconds) {
    if (!hasTrack() || m_state == Stopped)
        return;
    double target = qMax(0.0, seconds);
    if (m_duration > 0)
        target = qMin(target, m_duration);
    m_player->seek(target);
    if (qAbs(target - m_position) >= 0.0001) {
        m_position = target;
        emit positionChanged();
        emit seeked(m_position);
    }
}

void Backend::seekRelative(double delta) {
    if (!hasTrack())
        return;
    seek(m_position + delta);
}

void Backend::setVolume(int volume) {
    volume = qBound(0, volume, 100);
    if (volume == m_volume)
        return;
    m_volume = volume;
    m_player->setVolume(volume);
    emit volumeChanged();
    m_volumeDirty = true;
    m_volumeSave.start();
}

void Backend::adjustVolume(int delta) {
    setVolume(m_volume + delta);
}

void Backend::rescan() {
    for (int i = 0; i < m_playlists.size(); ++i)
        startScan(i);
}

void Backend::loadState() {
    QFile file(m_statePath);
    if (!file.exists())
        return;
    if (!file.open(QIODevice::ReadOnly)) {
        setNotice(tr("Could not read the saved library; starting fresh."));
        return;
    }
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        setNotice(tr("Could not read the saved library; starting fresh."));
        return;
    }

    const QJsonObject root = document.object();
    m_volume = qBound(0, root.value(QStringLiteral("volume")).toInt(70), 100);
    m_discordEnabled = root.value(QStringLiteral("discord")).toBool(false);
    const QJsonArray playlists = root.value(QStringLiteral("playlists")).toArray();
    QSet<QString> seen;
    for (const QJsonValue &value : playlists) {
        const QJsonObject object = value.toObject();
        const QString path = QDir::cleanPath(object.value(QStringLiteral("path")).toString());
        if (path.isEmpty() || !QDir::isAbsolutePath(path) || seen.contains(path))
            continue;
        seen.insert(path);
        Playlist playlist;
        playlist.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        playlist.path = path;
        const QString name = QFileInfo(path).fileName();
        playlist.name = name.isEmpty() ? path : name;
        playlist.repeat = object.value(QStringLiteral("repeat")).toBool(false);
        const QJsonArray order = object.value(QStringLiteral("order")).toArray();
        for (const QJsonValue &entry : order) {
            const QString trackPath = QDir::cleanPath(entry.toString());
            if (!trackPath.isEmpty() && QDir::isAbsolutePath(trackPath))
                playlist.order.append(trackPath);
        }
        const QJsonArray repeatTracks = object.value(QStringLiteral("repeatTracks")).toArray();
        for (const QJsonValue &entry : repeatTracks) {
            const QString trackPath = QDir::cleanPath(entry.toString());
            if (!trackPath.isEmpty() && QDir::isAbsolutePath(trackPath)
                && !playlist.repeatTracks.contains(trackPath))
                playlist.repeatTracks.append(trackPath);
        }
        m_playlists.append(playlist);
    }
    if (!m_playlists.isEmpty()) {
        const int selected = root.value(QStringLiteral("selected")).toInt(0);
        m_selected = qBound(0, selected, m_playlists.size() - 1);
    }
}

void Backend::saveState() {
    if (!m_loaded || m_statePath.isEmpty())
        return;
    m_volumeDirty = false;
    m_volumeSave.stop();

    QJsonArray playlists;
    for (const Playlist &playlist : m_playlists) {
        QJsonObject object;
        object.insert(QStringLiteral("path"), playlist.path);
        object.insert(QStringLiteral("repeat"), playlist.repeat);
        if (!playlist.order.isEmpty()) {
            QJsonArray order;
            for (const QString &trackPath : playlist.order)
                order.append(trackPath);
            object.insert(QStringLiteral("order"), order);
        }
        if (!playlist.repeatTracks.isEmpty()) {
            QJsonArray repeatTracks;
            for (const QString &trackPath : playlist.repeatTracks)
                repeatTracks.append(trackPath);
            object.insert(QStringLiteral("repeatTracks"), repeatTracks);
        }
        playlists.append(object);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("selected"), m_selected);
    root.insert(QStringLiteral("volume"), m_volume);
    root.insert(QStringLiteral("discord"), m_discordEnabled);
    root.insert(QStringLiteral("playlists"), playlists);

    const QFileInfo info(m_statePath);
    QDir().mkpath(info.absolutePath());
    QSaveFile file(m_statePath);
    file.setDirectWriteFallback(false);
    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        setNotice(tr("Could not save the library: %1").arg(file.errorString()));
    }
}

void Backend::flushState() {
    if (m_volumeDirty)
        saveState();
}
