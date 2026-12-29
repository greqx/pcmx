// Copyright (c) 2026 Greg
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QJsonValue>
#include <QObject>
#include <QStringList>
#include <QTimer>

class Backend;
class QLocalSocket;

// Необязательная Discord Rich Presence через локальный Unix-сокет клиента
// Discord. Сеть и токены не используются: если Discord не запущен или RPC в
// нём выключен, pcmx просто пробует подключиться позже. Включается отдельно
// в состоянии плеера, по умолчанию выключено.
class DiscordRpc : public QObject {
    Q_OBJECT

public:
    explicit DiscordRpc(Backend *backend, const QString &socketDirectory = {}, QObject *parent = nullptr);
    ~DiscordRpc() override;

private:
    void setEnabled(bool enabled);
    void beginConnect();
    void tryNextCandidate();
    void handleConnected();
    void handleError();
    void handleDisconnected();
    void handleReadyRead();
    void handleFrame(quint32 opcode, const QByteArray &payload);
    void handleReady();
    void resetConnectionState();
    void retryLater();
    void connectNextSoon();
    void startHandshake();
    void refreshActivity();
    void flushPending();
    void clearActivityAndClose();
    QJsonValue currentActivity() const;
    void sendSetActivity(const QJsonValue &activity);
    void writeJson(quint32 opcode, const QJsonObject &payload);
    void writeFrame(quint32 opcode, const QByteArray &payload);
    QStringList socketCandidates() const;
    void refillTokens();

    Backend *m_backend = nullptr;
    QString m_socketDirectory;
    QLocalSocket *m_socket = nullptr;
    QTimer m_retryTimer;
    QTimer m_handshakeTimer;
    QTimer m_flushTimer;
    QByteArray m_readBuffer;

    bool m_enabled = false;
    bool m_ready = false;
    bool m_handshakeSent = false;
    bool m_trying = false;
    QStringList m_candidates;
    int m_candidateIndex = 0;
    int m_retryDelay = 5000;

    bool m_pending = false;
    bool m_hasSentActivity = false;
    QJsonValue m_pendingActivity;
    QJsonValue m_sentActivity;

    // Discord ограничивает частоту SET_ACTIVITY: пять обновлений, затем по
    // одному примерно каждые четыре секунды. Копим запас и тратим по токену.
    double m_tokens = 5.0;
    QElapsedTimer m_tokenClock;
};
