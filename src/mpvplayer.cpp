// Copyright (c) 2026 Greg
#include "mpvplayer.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace {

constexpr int kMaxConnectRetries = 160;
constexpr int kRetryIntervalMs = 25;

} // пространство имён

MpvPlayer::MpvPlayer(bool nullAudioSink, QObject *parent)
    : AudioPlayer(parent), m_nullAudioSink(nullAudioSink) {
    m_retry.setSingleShot(true);
    m_retry.setInterval(kRetryIntervalMs);
    connect(&m_retry, &QTimer::timeout, this, &MpvPlayer::connectToMpv);

    connect(&m_socket, &QLocalSocket::connected, this, &MpvPlayer::attachSocket);
    connect(&m_socket, &QLocalSocket::readyRead, this, [this] {
        m_buffer += m_socket.readAll();
        int newline = -1;
        while ((newline = m_buffer.indexOf('\n')) >= 0) {
            const QByteArray line = m_buffer.left(newline).trimmed();
            m_buffer.remove(0, newline + 1);
            if (!line.isEmpty())
                handleLine(line);
        }
    });
    connect(&m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
        // Пока идёт подключение, mpv может ещё не создать сокет. Повторяем
        // попытки до дедлайна; после подключения обрыв считается ошибкой.
        if (!m_ready && m_running && !m_resetInProgress)
            m_retry.start();
    });
    connect(&m_socket, &QLocalSocket::disconnected, this, [this] {
        if (m_ready) {
            m_ready = false;
            if (m_running && !m_resetInProgress)
                failEngine(tr("The playback engine disconnected."));
        }
    });

    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (m_resetInProgress || error != QProcess::FailedToStart)
            return;
        m_running = false;
        m_retry.stop();
        m_socket.abort();
        const QString message = tr("mpv is not installed. Install it to play music.");
        m_available = false;
        m_unavailableReason = message;
        m_reportedFailure = true;
        emit startFailed(message);
    });
    connect(&m_process, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        if (m_resetInProgress)
            return;
        const bool hadSocket = m_hadSocket;
        m_running = false;
        m_ready = false;
        m_retry.stop();
        m_socket.abort();
        if (hadSocket)
            failEngine(tr("mpv stopped unexpectedly."));
        else if (!m_reportedFailure) {
            m_reportedFailure = true;
            emit startFailed(tr("mpv could not start."));
        }
    });
    connect(&m_process, &QProcess::readyReadStandardOutput, &m_process, &QProcess::readAllStandardOutput);
    connect(&m_process, &QProcess::readyReadStandardError, &m_process, &QProcess::readAllStandardError);
}

MpvPlayer::~MpvPlayer() {
    // Процесс должен завершиться до удаления папки с его сокетом,
    // иначе mpv переживёт нас и оставит устаревшую IPC-точку.
    m_resetInProgress = true;
    m_retry.stop();
    if (m_ready) {
        send(QJsonArray{QStringLiteral("quit")});
        m_socket.flush();
    }
    m_ready = false;
    m_socket.abort();
    if (m_process.state() != QProcess::NotRunning) {
        if (!m_process.waitForFinished(300)) {
            m_process.terminate();
            if (!m_process.waitForFinished(300)) {
                m_process.kill();
                m_process.waitForFinished(300);
            }
        }
    }
    m_socketDirectory.reset();
}

void MpvPlayer::start() {
    if (m_running)
        return;
    const QString executable = QStandardPaths::findExecutable(QStringLiteral("mpv"));
    if (executable.isEmpty()) {
        const QString message = tr("mpv is not installed. Install it to play music.");
        m_available = false;
        m_unavailableReason = message;
        m_reportedFailure = true;
        emit startFailed(message);
        return;
    }

    m_socketDirectory = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/pcmx-XXXXXX"));
    if (!m_socketDirectory->isValid()) {
        const QString message = tr("Could not create a temporary directory for mpv.");
        m_reportedFailure = true;
        emit startFailed(message);
        return;
    }
    m_socketPath = m_socketDirectory->filePath(QStringLiteral("mpv.sock"));
    m_buffer.clear();
    m_retries = 0;
    m_ready = false;
    m_hadSocket = false;
    m_reportedFailure = false;
    m_available = true;
    m_unavailableReason.clear();

    QStringList arguments{
        QStringLiteral("--no-config"),
        QStringLiteral("--no-video"),
        QStringLiteral("--audio-display=no"),
        QStringLiteral("--idle=yes"),
        QStringLiteral("--force-window=no"),
        QStringLiteral("--keep-open=no"),
        QStringLiteral("--save-position-on-quit=no"),
        QStringLiteral("--msg-level=all=no"),
        QStringLiteral("--volume=%1").arg(m_volume),
        QStringLiteral("--input-ipc-server=%1").arg(m_socketPath),
    };
    if (m_nullAudioSink)
        arguments << QStringLiteral("--ao=null");

    m_process.setProgram(executable);
    m_process.setArguments(arguments);
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    m_running = true;
    m_process.start();
    connectToMpv();
}

void MpvPlayer::connectToMpv() {
    if (!m_running || m_ready || m_resetInProgress)
        return;
    if (m_retries++ > kMaxConnectRetries) {
        // mpv запущен, но так и не открыл сокет. Завершаем его, чтобы
        // следующее «Играть» могло начать заново, а не зависнуть навсегда.
        const QString message = tr("Could not connect to mpv's control socket.");
        m_resetInProgress = true;
        m_retry.stop();
        m_socket.abort();
        m_running = false;
        m_hasPendingPath = false;
        if (m_process.state() != QProcess::NotRunning) {
            m_process.kill();
            m_process.waitForFinished(300);
        }
        m_resetInProgress = false;
        m_reportedFailure = true;
        emit startFailed(message);
        return;
    }
    m_socket.abort();
    m_socket.connectToServer(m_socketPath, QIODevice::ReadWrite);
}

void MpvPlayer::attachSocket() {
    if (!m_running || m_ready)
        return;
    m_ready = true;
    m_hadSocket = true;
    m_retries = 0;
    m_retry.stop();
    m_reportedFailure = false;
    m_buffer.clear();

    emit started();
    send(QJsonArray{QStringLiteral("observe_property"), 1, QStringLiteral("time-pos")});
    send(QJsonArray{QStringLiteral("observe_property"), 2, QStringLiteral("duration")});
    send(QJsonArray{QStringLiteral("set_property"), QStringLiteral("volume"), m_volume});
    if (m_hasPendingPath) {
        const QString path = m_pendingPath;
        m_hasPendingPath = false;
        m_pendingPath.clear();
        sendLoad(path);
    }
}

void MpvPlayer::send(const QJsonArray &command) {
    if (!m_ready || m_socket.state() != QLocalSocket::ConnectedState)
        return;
    QJsonObject message;
    message.insert(QStringLiteral("command"), command);
    m_socket.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    m_socket.flush();
}

void MpvPlayer::sendLoad(const QString &path) {
    // pause сбрасывается в false при загрузке нового файла, затем применяется
    // текущее нужное состояние паузы, чтобы нажатие «Пауза», пока mpv ещё
    // запускался, не потерялось.
    m_paused = false;
    send(QJsonArray{QStringLiteral("loadfile"), path, QStringLiteral("replace")});
    send(QJsonArray{QStringLiteral("set_property"), QStringLiteral("pause"), m_paused});
}

void MpvPlayer::load(const QString &path) {
    m_pendingPath = path;
    m_hasPendingPath = true;
    m_lastPosition = -1;
    if (m_running) {
        if (m_ready) {
            const QString pending = m_pendingPath;
            m_hasPendingPath = false;
            m_pendingPath.clear();
            sendLoad(pending);
        }
        return;
    }
    start();
}

void MpvPlayer::setPaused(bool paused) {
    m_paused = paused;
    send(QJsonArray{QStringLiteral("set_property"), QStringLiteral("pause"), m_paused});
}

void MpvPlayer::stop() {
    m_hasPendingPath = false;
    m_pendingPath.clear();
    m_paused = false;
    m_lastPosition = -1;
    send(QJsonArray{QStringLiteral("stop")});
}

void MpvPlayer::seek(double seconds) {
    if (seconds < 0)
        seconds = 0;
    send(QJsonArray{QStringLiteral("seek"), seconds, QStringLiteral("absolute+exact")});
}

void MpvPlayer::setVolume(int percent) {
    m_volume = qBound(0, percent, 100);
    send(QJsonArray{QStringLiteral("set_property"), QStringLiteral("volume"), m_volume});
}

void MpvPlayer::handleLine(const QByteArray &line) {
    const QJsonDocument document = QJsonDocument::fromJson(line);
    if (document.isObject())
        handleMessage(document.object());
}

void MpvPlayer::handleMessage(const QJsonObject &message) {
    const QString event = message.value(QStringLiteral("event")).toString();
    if (event == QLatin1String("property-change")) {
        const int id = message.value(QStringLiteral("id")).toInt();
        const QJsonValue data = message.value(QStringLiteral("data"));
        if (id == 1 && data.isDouble()) {
            const double position = data.toDouble();
            if (position < 0)
                return;
            // mpv сообщает о каждом кадре. Интерфейсу нужны плавные секунды, а не
            // 60 обновлений в секунду, поэтому сигнал идёт, только когда позиция
            // сдвинулась на видимый шаг.
            if (m_lastPosition < 0 || position < m_lastPosition || position - m_lastPosition >= 0.2) {
                m_lastPosition = position;
                emit positionChanged(position);
            }
        } else if (id == 2 && data.isDouble()) {
            const double duration = data.toDouble();
            if (duration > 0)
                emit durationChanged(duration);
        }
    } else if (event == QLatin1String("file-loaded")) {
        m_lastPosition = -1;
        emit loaded();
    } else if (event == QLatin1String("end-file")) {
        const QString reason = message.value(QStringLiteral("reason")).toString();
        if (reason == QLatin1String("eof")) {
            emit finished();
        } else if (reason == QLatin1String("error")) {
            QString error = message.value(QStringLiteral("error")).toString();
            if (error.isEmpty())
                error = message.value(QStringLiteral("file_error")).toString();
            emit failed(error.isEmpty() ? tr("mpv could not play this file.")
                                        : tr("mpv could not play this file: %1").arg(error));
        }
    }
}

void MpvPlayer::failEngine(const QString &message) {
    if (m_reportedFailure || m_resetInProgress)
        return;
    m_reportedFailure = true;
    emit failed(message);
}
