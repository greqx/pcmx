// Copyright (c) 2026 Greg
#pragma once

#include <QVariantMap>

#include "filepicker.h"

class QDBusPendingCallWatcher;

// Открывает системный выбор папки через xdg-desktop-portal и никогда не
// показывает запасной диалог на Qt. Адаптировано из PortalFilePicker в Omacut
// (MIT, David Heinemeier Hansson), включая обработку зависших и устаревших
// запросов.
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    ~PortalFilePicker() override;

    void openFolder() override;

private slots:
    void handleResponse(uint response, const QVariantMap &results);

private:
    bool connectToRequestPath(const QString &path);
    void clearPending();
    void closePendingRequest();

    QString m_pendingPath;
    bool m_pending = false;
    int m_pendingGeneration = 0;
    QDBusPendingCallWatcher *m_pendingWatcher = nullptr;
};
