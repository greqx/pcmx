// Copyright (c) 2026 Greg
#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QLocalSocket>
#include <QProcess>
#include <QString>
#include <QTimer>

#include <memory>

#include "audioplayer.h"

class QTemporaryDir;

// Играет звук через процесс mpv без окна по его JSON IPC-сокету. mpv
// не требует зависимости на этапе сборки, быстро запускается и понимает все
// форматы, которые ищет библиотека. Процесс запускается один раз и простаивает
// между треками, поэтому первое нажатие «Играть» не ждёт его запуска.
class MpvPlayer : public AudioPlayer {
    Q_OBJECT

public:
    explicit MpvPlayer(bool nullAudioSink = false, QObject *parent = nullptr);
    ~MpvPlayer() override;

    void start() override;
    void load(const QString &path) override;
    void setPaused(bool paused) override;
    void stop() override;
    void seek(double seconds) override;
    void setVolume(int percent) override;

private:
    void connectToMpv();
    void attachSocket();
    void send(const QJsonArray &command);
    void sendLoad(const QString &path);
    void handleLine(const QByteArray &line);
    void handleMessage(const QJsonObject &message);
    void failEngine(const QString &message);
    void resetProcess();

    QProcess m_process;
    QLocalSocket m_socket;
    std::unique_ptr<QTemporaryDir> m_socketDirectory;
    QString m_socketPath;
    QByteArray m_buffer;
    QTimer m_retry;
    int m_retries = 0;
    int m_volume = 70;
    double m_lastPosition = -1;
    bool m_paused = false;

    QString m_pendingPath;
    bool m_hasPendingPath = false;
    bool m_running = false;
    bool m_ready = false;
    bool m_hadSocket = false;
    bool m_reportedFailure = false;
    bool m_resetInProgress = false;
    bool m_nullAudioSink = false;
    bool m_available = true;
    QString m_unavailableReason;
};
