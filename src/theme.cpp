// Copyright (c) 2026 Greg
// Отслеживание темы основано на Omacut (MIT, David Heinemeier Hansson).
#include "theme.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <cmath>

namespace {

// Без палитры темы: тёмная поверхность и запасной жёлтый.
const QHash<QString, QColor> &fallbackColors() {
    static const QHash<QString, QColor> colors{
        {"accent", QColor("#FFD60A")},  {"background", QColor("#0e0e10")}, {"foreground", QColor("#e6e6e9")},
        {"dark_background", QColor("#09090b")}, {"darker_background", QColor("#050506")},
        {"lighter_background", QColor("#1a1a1e")}, {"dark_foreground", QColor("#9a9aa4")},
        {"light_foreground", QColor("#cfcfd6")}, {"bright_foreground", QColor("#ffffff")},
        {"selection", QColor("#3a3a40")}, {"muted", QColor("#5c5c66")},    {"red", QColor("#f7768e")},
        {"green", QColor("#9ece6a")},   {"yellow", QColor("#e0af68")},     {"orange", QColor("#ff9e64")},
        {"blue", QColor("#7aa2f7")},    {"magenta", QColor("#bb9af7")},    {"cyan", QColor("#7dcfff")},
    };
    return colors;
}

// Старые и самодельные темы называют некоторые цвета иначе. Ключ берёт
// первое из своих альтернативных имён, которое есть в теме, в порядке,
// в котором их перебирает полный резолвер тем.
const QList<QStringList> &aliases() {
    static const QList<QStringList> aliases{
        {"background", "bg", "color0"}, {"foreground", "fg", "color7"}, {"red", "color1"},
        {"green", "color2"}, {"yellow", "color3"}, {"blue", "color4"}, {"magenta", "color5", "purple"},
        {"cyan", "color6"}, {"muted", "color8", "dark_foreground"},
        {"selection", "selection_background", "color8", "background"}, {"orange", "yellow"},
    };
    return aliases;
}

double luminance(const QColor &c) {
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
}

// Ищет палитру colors.toml в XDG-каталоге состояния: у каждого рабочего стола
// там свой подкаталог, а текущая тема лежит в current/theme/colors.toml.
QString findThemeDirectory() {
    const QString state = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation);
    const QDir root(state);
    for (const QString &entry : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString candidate = state + "/" + entry + "/current";
        if (QFileInfo::exists(candidate + "/theme/colors.toml"))
            return candidate;
    }
    return state;
}

} // пространство имён

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl, const QString &hyprlandEvents)
    : QObject(parent), m_directory(directory), m_autoTheme(directory.isEmpty()) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // Углы следуют фактическому скруглению Hyprland: его задают и темы, и
    // личные настройки, поэтому спрашиваем hyprctl, а не читаем его конфиг.
    // Без Hyprland углы остаются острыми.
    const bool hyprland = directory.isEmpty() && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl : hyprland ? QStandardPaths::findExecutable("hyprctl") : QString();
    m_roundingTimeout.setSingleShot(true);
    m_roundingTimeout.setInterval(500);
    connect(&m_roundingTimeout, &QTimer::timeout, &m_roundingProcess, &QProcess::kill);
    connect(&m_roundingProcess, &QProcess::errorOccurred, this, [this] { m_roundingTimeout.stop(); });
    connect(&m_roundingProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_roundingTimeout.stop();
        const auto value = QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object().value("int");
        if (code == 0 && status == QProcess::NormalExit && value.isDouble() && value.toInt(-1) >= 0
            && value.toInt() != m_radius) {
            m_radius = value.toInt();
            emit changed();
        }
        if (m_roundingAgain) {
            m_roundingAgain = false;
            refreshRounding();
        }
    });

    // Hyprland сообщает о перезагрузке в своём сокете событий, когда новые
    // значения уже действуют (смена темы, свои настройки пользователя), поэтому
    // спрашиваем снова именно тогда, а не опросом.
    const QString events = !hyprlandEvents.isEmpty() ? hyprlandEvents
                         : hyprland ? qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/"
                                          + qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE") + "/.socket2.sock"
                                    : QString();
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        while (m_events.canReadLine())
            if (m_events.readLine().startsWith("configreloaded>>"))
                refreshRounding();
    });
    // Спрашиваем заново при каждом подключении: перезагрузка могла прийти между ними.
    connect(&m_events, &QLocalSocket::connected, this, [this] {
        m_reconnect.setInterval(1000);
        refreshRounding();
    });
    // Недоступный или оборванный сокет пробуем снова, реже с каждой попыткой.
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(1000);
    connect(&m_events, &QLocalSocket::disconnected, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_events, &QLocalSocket::errorOccurred, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_reconnect, &QTimer::timeout, this, [this, events] {
        m_reconnect.setInterval(std::min(m_reconnect.interval() * 2, 60000));
        m_events.abort();
        m_events.connectToServer(events, QIODevice::ReadOnly);
    });
    if (!events.isEmpty())
        m_events.connectToServer(events, QIODevice::ReadOnly);
    refreshRounding();
    reload();

    // Через отдельную папку тесты изолируют палитру темы. Только настоящее
    // приложение спрашивает системный портал, поэтому тесты не подхватывают
    // живой акцент машины. Портал — асинхронный источник событий, без опроса.
    if (directory.isEmpty()) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (bus.isConnected()) {
            bus.connect(QStringLiteral("org.freedesktop.portal.Desktop"),
                        QStringLiteral("/org/freedesktop/portal/desktop"),
                        QStringLiteral("org.freedesktop.portal.Settings"),
                        QStringLiteral("SettingChanged"), this,
                        SLOT(handlePortalSetting(QString, QString, QDBusVariant)));
            requestPortalSettings();
        }
    }
}

Theme::~Theme() {
    // Пока участники уничтожаются, ничего не переподключаем и не запрашиваем.
    m_events.disconnect();
    m_roundingProcess.disconnect();
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

void Theme::refreshRounding() {
    if (m_hyprctl.isEmpty())
        return;
    // Запрос, который ещё выполняется, мог прочитать значение до перезагрузки.
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingAgain = true;
        return;
    }
    m_roundingProcess.start(m_hyprctl, {"-j", "getoption", "decoration:rounding"});
    m_roundingTimeout.start();
}

// Каждая строка `key = "#rrggbb"` в colors.toml, в кавычках или без, с
// комментарием в конце или без, и признак светлой темы: её `mode`, файл
// light.mode рядом или, если нет ни того ни другого, светлый фон.
Theme::Palette Theme::readThemeColors(const QString &path) {
    Palette palette;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return palette;
    static const QRegularExpression entry(R"re(^\s*([a-z0-9_]+)\s*=\s*(["']?)(#[0-9a-fA-F]{6}|light|dark)\2\s*(#.*)?$)re");
    QHash<QString, QString> modes;
    while (!file.atEnd()) {
        const auto match = entry.match(QString::fromUtf8(file.readLine()).trimmed());
        if (!match.hasMatch())
            continue;
        const QString key = match.captured(1), value = match.captured(3);
        if (value.startsWith('#'))
            palette.colors.insert(key, QColor(value));
        else
            modes.insert(key, value);
    }
    for (const QStringList &names : aliases())
        for (const QString &name : names.mid(1))
            if (!palette.colors.contains(names.first()) && palette.colors.contains(name))
                palette.colors.insert(names.first(), palette.colors.value(name));

    QString mode = modes.value("mode", modes.value("theme_type"));
    if (mode.isEmpty() && QFileInfo::exists(QFileInfo(path).absolutePath() + "/light.mode"))
        mode = "light";
    if (mode.isEmpty() && palette.colors.contains("background")) {
        const QColor background = palette.colors.value("background");
        mode = background.red() + background.green() + background.blue() > 382 ? "light" : "dark";
    }
    palette.light = mode == "light";
    return palette;
}

Theme::Palette Theme::derivedPalette(bool light, const QColor &accent) {
    Palette palette;
    palette.light = light;
    palette.colors = fallbackColors();
    const QColor chosenAccent = accent.isValid() ? accent : QColor(QStringLiteral("#FFD60A"));
    const QColor background(light ? QStringLiteral("#f6f5f2") : QStringLiteral("#101113"));
    const auto mix = [](const QColor &a, const QColor &b, double amount) {
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * amount,
                                a.greenF() + (b.greenF() - a.greenF()) * amount,
                                a.blueF() + (b.blueF() - a.blueF()) * amount);
    };

    palette.colors.insert(QStringLiteral("accent"), chosenAccent);
    palette.colors.insert(QStringLiteral("background"), background);
    palette.colors.insert(QStringLiteral("dark_background"),
                          light ? QColor(QStringLiteral("#eceae5")) : QColor(QStringLiteral("#0b0c0e")));
    palette.colors.insert(QStringLiteral("darker_background"),
                          light ? QColor(QStringLiteral("#e2dfd9")) : QColor(QStringLiteral("#070809")));
    palette.colors.insert(QStringLiteral("lighter_background"),
                          light ? QColor(QStringLiteral("#ffffff")) : QColor(QStringLiteral("#1a1c20")));
    palette.colors.insert(QStringLiteral("foreground"),
                          light ? QColor(QStringLiteral("#1d1f22")) : QColor(QStringLiteral("#eceef0")));
    palette.colors.insert(QStringLiteral("muted"),
                          light ? QColor(QStringLiteral("#6a7078")) : QColor(QStringLiteral("#8a9099")));
    palette.colors.insert(QStringLiteral("dark_foreground"),
                          light ? QColor(QStringLiteral("#4a4f56")) : QColor(QStringLiteral("#8a9099")));
    palette.colors.insert(QStringLiteral("light_foreground"),
                          light ? QColor(QStringLiteral("#3a3d42")) : QColor(QStringLiteral("#cfd3d8")));
    palette.colors.insert(QStringLiteral("bright_foreground"),
                          light ? QColor(QStringLiteral("#000000")) : QColor(QStringLiteral("#ffffff")));
    palette.colors.insert(QStringLiteral("selection"), mix(background, chosenAccent, light ? 0.24 : 0.30));
    return palette;
}

void Theme::requestPortalSettings() {
    QDBusConnection bus = QDBusConnection::sessionBus();
    for (const QString &key : {QStringLiteral("color-scheme"), QStringLiteral("accent-color")}) {
        QDBusMessage call = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
            QStringLiteral("org.freedesktop.portal.Settings"), QStringLiteral("ReadOne"));
        call << QStringLiteral("org.freedesktop.appearance") << key;
        auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, key] {
            const QDBusPendingReply<QDBusVariant> reply = *watcher;
            watcher->deleteLater();
            if (!reply.isError())
                handlePortalValue(key, reply.value().variant());
        });
    }
}

void Theme::handlePortalSetting(const QString &nameSpace, const QString &key, const QDBusVariant &value) {
    if (nameSpace == QLatin1String("org.freedesktop.appearance"))
        handlePortalValue(key, value.variant());
}

void Theme::handlePortalValue(const QString &key, const QVariant &value) {
    if (key == QLatin1String("color-scheme")) {
        bool ok = false;
        const uint scheme = value.toUInt(&ok);
        if (!ok)
            return;
        m_portalHasScheme = scheme == 1 || scheme == 2;
        m_portalLight = scheme == 2;
        m_portalKnown = m_portalHasScheme || m_portalAccent.isValid();
    } else if (key == QLatin1String("accent-color")) {
        QColor parsed;
        if (value.canConvert<QDBusArgument>()) {
            QDBusArgument argument = value.value<QDBusArgument>();
            double red = 0, green = 0, blue = 0;
            argument.beginStructure();
            argument >> red >> green >> blue;
            argument.endStructure();
            if (std::isfinite(red) && std::isfinite(green) && std::isfinite(blue))
                parsed = QColor::fromRgbF(qBound(0.0, red, 1.0), qBound(0.0, green, 1.0), qBound(0.0, blue, 1.0));
        }
        if (!parsed.isValid())
            return;
        m_portalAccent = parsed;
        m_portalKnown = true;
    }
    applyPortalPalette();
}

void Theme::applyPortalPalette() {
    if (m_hasPalette)
        return;
    QHash<QString, QColor> colors;
    bool light = false;
    if (m_portalKnown) {
        const Palette palette = derivedPalette(m_portalLight, m_portalAccent);
        colors = palette.colors;
        light = palette.light;
    }
    if (colors != m_colors || light != m_light) {
        m_colors = colors;
        m_light = light;
        emit changed();
    }
}

QColor Theme::color(const QString &key) const {
    if (const auto it = m_colors.constFind(key); it != m_colors.constEnd())
        return *it;
    return fallbackColors().value(key, fallbackColors().value("foreground"));
}

QVariantMap Theme::colors() const {
    QVariantMap colors;
    for (auto it = fallbackColors().begin(); it != fallbackColors().end(); ++it)
        colors.insert(it.key(), it.value());
    for (auto it = m_colors.begin(); it != m_colors.end(); ++it)
        colors.insert(it.key(), it.value());
    return colors;
}

// Чёрный или белый — тот, что читается на акценте (относительная яркость WCAG).
QColor Theme::accentForeground() const {
    return luminance(accent()) > .179 ? QColor("black") : QColor("white");
}

void Theme::reload() {
    if (m_autoTheme)
        m_directory = findThemeDirectory();
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // Смена темы заменяет симлинки и файлы, поэтому следим и за родителями и
    // заново подписываемся после каждого изменения. Наблюдение за ближайшим
    // существующим предком позволяет установить тему позже без перезапуска.
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + "/theme", m_directory + "/theme/colors.toml"};
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    const Palette palette = readThemeColors(m_directory + "/theme/colors.toml");
    if (!palette.colors.isEmpty()) {
        m_hasPalette = true;
        if (palette.colors != m_colors || palette.light != m_light) {
            m_colors = palette.colors;
            m_light = palette.light;
            emit changed();
        }
    } else {
        // Палитры нет: откатываемся к светлой/тёмной схеме и акценту портала
        // или к встроенной тёмной палитре, если их нет.
        m_hasPalette = false;
        applyPortalPalette();
    }
}
