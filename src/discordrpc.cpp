// Copyright (c) 2026 Greg
#include "discordrpc.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QUuid>
#include <QtEndian>
#include <QtMath>

#include <algorithm>

#include "backend.h"

namespace {

const QString kClientId = QStringLiteral("1587287255263875226");
constexpr quint32 kOpcodeHandshake = 0;
constexpr quint32 kOpcodeFrame = 1;
constexpr quint32 kOpcodeClose = 2;
constexpr quint32 kOpcodePing = 3;
constexpr quint32 kOpcodePong = 4;
constexpr qint64 kHandshakeTimeoutMs = 5000;
constexpr qint64 kRefreshDelayMs = 50;
constexpr qint64 kRetryStartMs = 5000;
constexpr qint64 kRetryMaxMs = 30000;
constexpr double kTokenCapacity = 5.0;
constexpr qint64 kTokenRefillMs = 4000;
constexpr int kMaxFrameSize = 16 * 1024 * 1024;

QString clipped(QString text) {
    text = text.simplified();
    if (text.size() > 128)
        text = text.left(127) + QChar(0x2026);
    // Discord требует минимум два символа в details и state.
    while (text.size() < 2)
        text += QLatin1Char(' ');
    return text;
}

} // пространство имён

DiscordRpc::DiscordRpc(Backend *backend, const QString &socketDirectory, QObject *parent)
    : QObject(parent), m_backend(backend), m_socketDirectory(socketDirectory), m_socket(new QLocalSocket(this)) {
    m_retryTimer.setSingleShot(true);
    m_handshakeTimer.setSingleShot(true);
    m_flushTimer.setSingleShot(true);
    m_tokenClock.start();

    connect(&m_retryTimer, &QTimer::timeout, this, &DiscordRpc::beginConnect);
    connect(&m_handshakeTimer, &QTimer::timeout, this, [this] {
        if (m_ready || !m_enabled)
            return;
        resetConnectionState();
        m_socket->abort();
        retryLater();
    });
    connect(&m_flushTimer, &QTimer::timeout, this, &DiscordRpc::flushPending);

    connect(m_socket, &QLocalSocket::connected, this, &DiscordRpc::handleConnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &DiscordRpc::handleReadyRead);
    connect(m_socket, &QLocalSocket::disconnected, this, &DiscordRpc::handleDisconnected);
    connect(m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) { handleError(); });

    if (!m_backend)
        return;
    connect(m_backend, &Backend::discordEnabledChanged, this, [this] { setEnabled(m_backend->discordEnabled()); });
    connect(m_backend, &Backend::playbackChanged, this, &DiscordRpc::refreshActivity);
    connect(m_backend, &Backend::durationChanged, this, &DiscordRpc::refreshActivity);
    connect(m_backend, &Backend::seeked, this, &DiscordRpc::refreshActivity);
    setEnabled(m_backend->discordEnabled());
}

DiscordRpc::~DiscordRpc() {
    // При выходе убираем активность, чтобы карточка не висела до обрыва сокета.
    if (m_socket->state() == QLocalSocket::ConnectedState) {
        if (m_ready && m_hasSentActivity && !m_sentActivity.isNull()) {
            sendSetActivity(QJsonValue(QJsonValue::Null));
            m_socket->waitForBytesWritten(200);
        }
        m_socket->disconnectFromServer();
        m_socket->waitForDisconnected(200);
    } else {
        m_socket->abort();
    }
}

void DiscordRpc::setEnabled(bool enabled) {
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    m_retryTimer.stop();
    m_handshakeTimer.stop();
    m_flushTimer.stop();
    m_retryDelay = kRetryStartMs;
    m_tokens = kTokenCapacity;
    m_tokenClock.restart();
    m_pending = false;
    m_pendingActivity = QJsonValue(QJsonValue::Null);

    if (!enabled) {
        clearActivityAndClose();
        resetConnectionState();
        m_trying = false;
        return;
    }

    beginConnect();
}

void DiscordRpc::clearActivityAndClose() {
    if (!m_ready || m_socket->state() != QLocalSocket::ConnectedState)
        return;
    if (m_hasSentActivity && !m_sentActivity.isNull())
        sendSetActivity(QJsonValue(QJsonValue::Null));
    m_socket->flush();
    m_socket->disconnectFromServer();
    m_hasSentActivity = false;
    m_sentActivity = QJsonValue(QJsonValue::Null);
}

void DiscordRpc::beginConnect() {
    if (!m_enabled)
        return;
    if (m_socket->state() != QLocalSocket::UnconnectedState) {
        // Предыдущее отключение ещё дописывает очистку активности.
        m_retryTimer.start(100);
        return;
    }
    m_retryTimer.stop();
    resetConnectionState();
    m_candidates = socketCandidates();
    m_candidateIndex = 0;
    m_trying = true;
    tryNextCandidate();
}

void DiscordRpc::tryNextCandidate() {
    if (!m_enabled || !m_trying)
        return;
    if (m_socket->state() != QLocalSocket::UnconnectedState)
        return;
    while (m_candidateIndex < m_candidates.size()) {
        const QString path = m_candidates.at(m_candidateIndex++);
        if (!QFileInfo::exists(path))
            continue;
        m_socket->connectToServer(path);
        return;
    }
    m_trying = false;
    retryLater();
}

void DiscordRpc::connectNextSoon() {
    QTimer::singleShot(0, this, [this] {
        if (!m_enabled || !m_trying)
            return;
        m_socket->abort();
        tryNextCandidate();
    });
}

void DiscordRpc::handleConnected() {
    if (!m_enabled) {
        m_socket->abort();
        return;
    }
    m_trying = false;
    m_readBuffer.clear();
    startHandshake();
}

void DiscordRpc::handleError() {
    if (!m_enabled)
        return;
    if (m_trying) {
        // Сокет мог остаться от старого клиента: пробуем следующий путь.
        resetConnectionState();
        connectNextSoon();
        return;
    }
    const bool wasActive = m_ready || m_handshakeSent;
    resetConnectionState();
    if (wasActive) {
        m_socket->abort();
        retryLater();
    }
}

void DiscordRpc::handleDisconnected() {
    const bool wasActive = m_ready || m_handshakeSent;
    resetConnectionState();
    if (m_enabled && wasActive)
        retryLater();
}

void DiscordRpc::resetConnectionState() {
    m_ready = false;
    m_handshakeSent = false;
    m_readBuffer.clear();
    m_pending = false;
    m_pendingActivity = QJsonValue(QJsonValue::Null);
    m_hasSentActivity = false;
    m_sentActivity = QJsonValue(QJsonValue::Null);
    m_handshakeTimer.stop();
    m_flushTimer.stop();
}

void DiscordRpc::retryLater() {
    if (!m_enabled || m_retryTimer.isActive())
        return;
    m_retryTimer.start(m_retryDelay);
    m_retryDelay = qMin<qint64>(m_retryDelay * 2, kRetryMaxMs);
}

void DiscordRpc::startHandshake() {
    m_handshakeSent = true;
    m_ready = false;
    QJsonObject payload;
    payload.insert(QStringLiteral("v"), 1);
    payload.insert(QStringLiteral("client_id"), kClientId);
    writeJson(kOpcodeHandshake, payload);
    m_handshakeTimer.start(kHandshakeTimeoutMs);
}

void DiscordRpc::handleReadyRead() {
    m_readBuffer.append(m_socket->readAll());
    while (m_readBuffer.size() >= 8) {
        const quint32 opcode = qFromLittleEndian<quint32>(m_readBuffer.constData());
        const quint32 length = qFromLittleEndian<quint32>(m_readBuffer.constData() + 4);
        if (length > static_cast<quint32>(kMaxFrameSize)) {
            resetConnectionState();
            m_socket->abort();
            retryLater();
            return;
        }
        if (m_readBuffer.size() < 8 + static_cast<qsizetype>(length))
            return;
        const QByteArray payload = m_readBuffer.mid(8, static_cast<qsizetype>(length));
        m_readBuffer.remove(0, 8 + static_cast<qsizetype>(length));
        handleFrame(opcode, payload);
        if (!m_enabled || m_socket->state() == QLocalSocket::UnconnectedState)
            return;
    }
}

void DiscordRpc::handleFrame(quint32 opcode, const QByteArray &payload) {
    if (opcode == kOpcodePing) {
        writeFrame(kOpcodePong, payload);
        return;
    }
    if (opcode == kOpcodeClose) {
        m_socket->abort();
        return;
    }
    if (opcode != kOpcodeFrame)
        return;
    const QJsonObject message = QJsonDocument::fromJson(payload).object();
    if (message.value(QStringLiteral("evt")).toString() == QLatin1String("READY"))
        handleReady();
}

void DiscordRpc::handleReady() {
    if (m_ready)
        return;
    m_ready = true;
    m_retryDelay = kRetryStartMs;
    m_tokens = kTokenCapacity;
    m_tokenClock.restart();
    m_hasSentActivity = false;
    m_sentActivity = QJsonValue(QJsonValue::Null);
    m_pending = false;
    m_handshakeTimer.stop();
    refreshActivity();
}

void DiscordRpc::refreshActivity() {
    if (!m_ready)
        return;
    const QJsonValue desired = currentActivity();
    if (desired.isNull()) {
        if (!m_hasSentActivity)
            return;
    } else if (m_hasSentActivity && m_sentActivity == desired) {
        return;
    }
    m_pendingActivity = desired;
    m_pending = true;
    // Несколько сигналов от одного перехода (старт трека, длительность,
    // перемотка) схлопываются в одну отправку.
    if (!m_flushTimer.isActive())
        m_flushTimer.start(kRefreshDelayMs);
}

void DiscordRpc::refillTokens() {
    const qint64 elapsed = m_tokenClock.restart();
    if (elapsed <= 0)
        return;
    m_tokens = qMin(kTokenCapacity, m_tokens + static_cast<double>(elapsed) / kTokenRefillMs);
}

void DiscordRpc::flushPending() {
    if (!m_ready || !m_pending || m_socket->state() != QLocalSocket::ConnectedState)
        return;

    const QJsonValue activity = m_pendingActivity;
    if (activity.isNull()) {
        // Снятие активности важнее лимита: остановка и выключение не должны
        // оставлять в Discord устаревший трек.
        m_pending = false;
        sendSetActivity(QJsonValue(QJsonValue::Null));
        m_hasSentActivity = false;
        m_sentActivity = QJsonValue(QJsonValue::Null);
        return;
    }

    refillTokens();
    if (m_tokens < 1.0) {
        const auto wait = static_cast<int>(qCeil((1.0 - m_tokens) * kTokenRefillMs));
        m_flushTimer.start(qMax(1, wait));
        return;
    }
    m_tokens -= 1.0;
    m_pending = false;
    m_hasSentActivity = true;
    m_sentActivity = activity;
    sendSetActivity(activity);
}

QJsonValue DiscordRpc::currentActivity() const {
    if (!m_enabled || !m_backend || !m_backend->hasTrack())
        return QJsonValue(QJsonValue::Null);
    const bool playing = m_backend->playing();
    const bool paused = m_backend->paused();
    if (!playing && !paused)
        return QJsonValue(QJsonValue::Null);

    QString title = m_backend->currentTitle().trimmed();
    if (title.isEmpty()) {
        title = QFileInfo(m_backend->currentTrackPath()).completeBaseName();
    }
    if (title.isEmpty())
        title = QStringLiteral("pcmx");

    QString state = m_backend->currentArtist().trimmed();
    if (state.isEmpty())
        state = m_backend->currentPlaylistName().trimmed();
    // На паузе карточка остаётся, но вместо бегущего времени показывает
    // локализованную пометку.
    if (paused) {
        const QString pausedLabel = tr("Paused");
        state = state.isEmpty() ? pausedLabel : state + QStringLiteral(" · ") + pausedLabel;
    }

    QJsonObject activity;
    // 2 — «слушает»: Discord показывает «Слушает pcmx» вместо «Играет в».
    activity.insert(QStringLiteral("type"), 2);
    activity.insert(QStringLiteral("details"), clipped(title));
    if (!state.isEmpty())
        activity.insert(QStringLiteral("state"), clipped(state));

    if (playing) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 start = now - qRound64(qMax(0.0, m_backend->position()) * 1000.0);
        QJsonObject timestamps;
        timestamps.insert(QStringLiteral("start"), start);
        if (m_backend->duration() > 0)
            timestamps.insert(QStringLiteral("end"), start + qRound64(m_backend->duration() * 1000.0));
        activity.insert(QStringLiteral("timestamps"), timestamps);
    }
    return activity;
}

void DiscordRpc::sendSetActivity(const QJsonValue &activity) {
    QJsonObject args;
    args.insert(QStringLiteral("pid"), static_cast<qint64>(QCoreApplication::applicationPid()));
    args.insert(QStringLiteral("activity"), activity);
    QJsonObject payload;
    payload.insert(QStringLiteral("cmd"), QStringLiteral("SET_ACTIVITY"));
    payload.insert(QStringLiteral("args"), args);
    payload.insert(QStringLiteral("nonce"), QUuid::createUuid().toString(QUuid::WithoutBraces));
    writeJson(kOpcodeFrame, payload);
}

void DiscordRpc::writeJson(quint32 opcode, const QJsonObject &payload) {
    writeFrame(opcode, QJsonDocument(payload).toJson(QJsonDocument::Compact));
}

void DiscordRpc::writeFrame(quint32 opcode, const QByteArray &payload) {
    if (m_socket->state() != QLocalSocket::ConnectedState)
        return;
    QByteArray frame(8, Qt::Uninitialized);
    qToLittleEndian<quint32>(opcode, frame.data());
    qToLittleEndian<quint32>(static_cast<quint32>(payload.size()), frame.data() + 4);
    frame.append(payload);
    m_socket->write(frame);
    m_socket->flush();
}

QStringList DiscordRpc::socketCandidates() const {
    QStringList bases;
    if (!m_socketDirectory.isEmpty()) {
        bases << m_socketDirectory;
    } else {
        const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
        if (!runtime.isEmpty())
            bases << runtime;
        const QString temp = QDir::tempPath();
        if (!temp.isEmpty() && !bases.contains(temp))
            bases << temp;
    }

    // Сначала обычный сокет рядом с XDG_RUNTIME_DIR, затем типичные
    // Flatpak-песочницы и сторонние клиенты со своим подкаталогом.
    const QStringList flatpakDirs{
        QStringLiteral("app/com.discordapp.Discord"),
        QStringLiteral("app/com.discordapp.DiscordCanary"),
        QStringLiteral("app/com.discordapp.DiscordPTB"),
        QStringLiteral("app/dev.vencord.Vesktop"),
        QStringLiteral("app/com.armcord.ArmCord"),
    };
    QStringList directories = bases;
    for (const QString &base : bases)
        for (const QString &sub : flatpakDirs)
            directories << base + QLatin1Char('/') + sub;

    QStringList candidates;
    for (const QString &directory : directories)
        for (int i = 0; i < 10; ++i)
            candidates << directory + QStringLiteral("/discord-ipc-") + QString::number(i);
    return candidates;
}
