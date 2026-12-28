// Copyright (c) 2026 Greg
#pragma once

#include <QObject>
#include <QString>

// Что библиотеке нужно от движка воспроизведения. Настоящий управляет
// процессом mpv без окна; тесты подставляют заглушку, которая записывает вызовы.
class AudioPlayer : public QObject {
    Q_OBJECT

public:
    explicit AudioPlayer(QObject *parent = nullptr) : QObject(parent) {}
    ~AudioPlayer() override = default;

    virtual void start() = 0;
    virtual void load(const QString &path) = 0;
    virtual void setPaused(bool paused) = 0;
    virtual void stop() = 0;
    virtual void seek(double seconds) = 0;
    virtual void setVolume(int percent) = 0;

signals:
    void started();
    void startFailed(const QString &message);
    void loaded();
    void positionChanged(double seconds);
    void durationChanged(double seconds);
    void finished();
    void failed(const QString &message);
};
