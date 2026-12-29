// Copyright (c) 2026 Greg
// pcmx — квадратный плеер для папок с музыкой, следящий за темой.

#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <QWindow>

#include "backend.h"
#include "discordrpc.h"
#include "mpris.h"
#include "portalfilepicker.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("pcmx");

    // Совпадает с pcmx.desktop, чтобы композитор (Wayland app_id) и
    // лаунчер подхватили установленную иконку. Встроенная копия нужна для
    // запуска из build/ и требует движок иконок qt6-svg.
    app.setDesktopFileName("pcmx");
    app.setWindowIcon(QIcon::fromTheme("pcmx", QIcon(":/pcmx.svg")));

    // Весь интерфейс — свои квадратные блоки, поэтому стиль Basic не даёт
    // запасным элементам (подсказкам, всплывающим окнам) взять скругления Material.
    QQuickStyle::setStyle("Basic");

    // Устанавливается до первого перевода; все привязки qsTr() пересчитываются,
    // когда меняется язык интерфейса.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    PortalFilePicker picker;
    Backend backend(nullptr, &picker);

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // MPRIS живёт рядом с окном и библиотекой: системный виджет видит тот же
    // трек и управляет им теми же действиями, что и кнопки pcmx.
    MprisService mpris(&backend, qobject_cast<QWindow *>(engine.rootObjects().constFirst()));

    // Discord Rich Presence необязателен и по умолчанию выключен. Модуль сам
    // переподключается к локальному сокету Discord, когда он появляется.
    DiscordRpc discord(&backend);

    // С этими переменными приложение можно запустить без экрана, чтобы увидеть
    // окно: задать размер из PCMX_SCREENSHOT_SIZE, нажать клавиши из
    // PCMX_SCREENSHOT_KEYS через Shortcuts окна, сохранить снимок, когда всё
    // устоялось, и выйти.
    if (const QString shot = qEnvironmentVariable("PCMX_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("PCMX_SCREENSHOT_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("PCMX_SCREENSHOT_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("PCMX_SCREENSHOT_DELAY_MS")
                              ? qEnvironmentVariableIntValue("PCMX_SCREENSHOT_DELAY_MS")
                              : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
