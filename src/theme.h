// Copyright (c) 2026 Greg
#pragma once

#include <QColor>
#include <QDBusVariant>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

// Следит за темой рабочего стола в реальном времени. Если в XDG-каталоге
// состояния есть палитра colors.toml, берёт её; иначе — цветовую схему и
// акцент из xdg-desktop-portal, из которых строится полная читаемая палитра.
// Скругление окна отдаётся как radius, но собственные блоки приложения
// остаются квадратными.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)

public:
    // Тесты передают временную папку, поддельный hyprctl и свой сокет событий.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {});
    ~Theme() override;

    QColor accent() const { return color("accent"); }
    QColor accentForeground() const;
    QColor background() const { return color("background"); }
    QColor foreground() const { return color("foreground"); }
    QVariantMap colors() const;
    bool light() const { return m_light; }
    int radius() const { return m_radius; }

    struct Palette {
        QHash<QString, QColor> colors;
        bool light = false;
    };
    static Palette readThemeColors(const QString &path);
    // Полная рабочая палитра для окружений, которые сообщают только светлую или
    // тёмную схему и акцент. Некорректный акцент оставляет запасной.
    static Palette derivedPalette(bool light, const QColor &accent = QColor());

public slots:
    void handlePortalSetting(const QString &nameSpace, const QString &key, const QDBusVariant &value);

signals:
    void changed();

private:
    QColor color(const QString &key) const;
    void reload();
    void refreshRounding();
    void requestPortalSettings();
    void handlePortalValue(const QString &key, const QVariant &value);
    void applyPortalPalette();

    QString m_directory;
    QHash<QString, QColor> m_colors;
    bool m_light = false;
    bool m_hasPalette = false;
    bool m_autoTheme = false;
    bool m_portalHasScheme = false;
    bool m_portalLight = false;
    bool m_portalKnown = false;
    QColor m_portalAccent;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    bool m_roundingAgain = false;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    QLocalSocket m_events;
    QTimer m_reconnect;
};
