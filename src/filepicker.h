// Copyright (c) 2026 Greg
#pragma once

#include <QObject>
#include <QUrl>

// Выбор папки, который запрашивает библиотека. Настоящий идёт через
// xdg-desktop-portal; в тестах можно подставить заглушку.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void openFolder() = 0;

signals:
    void folderSelected(const QUrl &url);
    void failed(const QString &message);
};
