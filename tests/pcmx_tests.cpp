// Copyright (c) 2026 Greg
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMimeData>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#include "audioplayer.h"
#include "backend.h"
#include "discordrpc.h"
#include "filepicker.h"
#include "mpris.h"
#include "mpvplayer.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

bool touch(const QString &path) {
    return write(path, "not really audio\n");
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// Элемент окна с таким objectName. То, что создают Repeater, ListView или
// Loader, не является QObject-потомком окна, поэтому findChild его не находит;
// обходим элементы вручную. Popup — не элементы, их ищем через findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// Поддельный hyprctl: отвечает из response.json рядом с собой и считает вызовы.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// Плейсхолдеры в тексте по порядку: %1–%99 и счётчик (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Весь текст, который исходники передают в qsTr() или tr(), и передаётся ли
// вызову счётчик. Код разбирается по токенам, поэтому строка никогда не
// скрывает комментарий и наоборот, соседние литералы C++ склеиваются, а
// одинарные кавычки QML учитываются. Текст не из литерала не может попасть в каталог.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // Аргументы после текста до закрывающей скобки вызова.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

class FakeAudioPlayer : public AudioPlayer {
public:
    QStringList loads;
    int starts = 0;
    int stops = 0;
    bool paused = false;
    int volume = 70;
    double lastSeek = -1;

    void start() override { ++starts; }
    void load(const QString &path) override { loads << path; }
    void setPaused(bool value) override { paused = value; }
    void stop() override { ++stops; }
    void seek(double seconds) override { lastSeek = seconds; }
    void setVolume(int percent) override { volume = percent; }

    void finish() { emit finished(); }
    void fail(const QString &message) { emit failed(message); }
    void becomeLoaded() { emit loaded(); }
    void reportDuration(double seconds) { emit durationChanged(seconds); }
    void reportPosition(double seconds) { emit positionChanged(seconds); }
};

class FakePicker : public FilePicker {
public:
    int opened = 0;
    void openFolder() override { ++opened; }
    void choose(const QUrl &url) { emit folderSelected(url); }
    void fail(const QString &message) { emit failed(message); }
};

struct Library {
    QString name;
    QString path;
};

Library makeLibrary(const QDir &root, const QString &name, const QStringList &files) {
    const QString path = root.filePath(name);
    QDir().mkpath(path);
    for (const QString &file : files)
        touch(path + "/" + file);
    return {name, path};
}

const QString kMprisName = QStringLiteral("org.mpris.MediaPlayer2.pcmx");
const QString kMprisPath = QStringLiteral("/org/mpris/MediaPlayer2");
const QString kMprisRoot = QStringLiteral("org.mpris.MediaPlayer2");
const QString kMprisPlayer = QStringLiteral("org.mpris.MediaPlayer2.Player");

// Отдельная шина на время теста: проверяем настоящие D-Bus-вызовы, не
// зависим от рабочего стола и не регистрируем тестовый сервис у пользователя.
class TestBus {
public:
    bool start() {
        const QString daemon = QStandardPaths::findExecutable("dbus-daemon");
        if (daemon.isEmpty())
            return false;
        process.start(daemon, {"--session", "--nofork", "--print-address=1", "--print-pid=1"});
        if (!process.waitForStarted(3000))
            return false;
        QByteArray output;
        QElapsedTimer timer;
        timer.start();
        while (output.count('\n') < 2 && timer.elapsed() < 3000) {
            if (process.waitForReadyRead(100))
                output += process.readAllStandardOutput();
        }
        output += process.readAllStandardOutput();
        const QList<QByteArray> lines = output.split('\n');
        if (lines.size() < 2)
            return false;
        address = QString::fromLocal8Bit(lines.at(0)).trimmed();
        return !address.isEmpty();
    }

    ~TestBus() {
        QDBusConnection::disconnectFromBus(clientName);
        QDBusConnection::disconnectFromBus(serviceName);
        if (process.state() != QProcess::NotRunning) {
            process.terminate();
            if (!process.waitForFinished(1000)) {
                process.kill();
                process.waitForFinished();
            }
        }
    }

    QProcess process;
    QString address;
    const QString serviceName = QStringLiteral("pcmx_test_service");
    const QString clientName = QStringLiteral("pcmx_test_client");
};

// QDBusMessage отдаёт вложенные значения как QDBusVariant и QDBusArgument;
// разворачиваем их, чтобы тест сравнивал обычные QString и QVariantMap.
QVariant unwrapDbus(QVariant value) {
    if (value.metaType() == QMetaType::fromType<QDBusVariant>())
        return unwrapDbus(value.value<QDBusVariant>().variant());
    if (value.metaType() == QMetaType::fromType<QDBusArgument>()) {
        QDBusArgument argument = value.value<QDBusArgument>();
        if (argument.currentType() == QDBusArgument::MapType) {
            QVariantMap map;
            argument >> map;
            for (auto it = map.begin(); it != map.end(); ++it)
                it.value() = unwrapDbus(it.value());
            return map;
        }
        if (argument.currentType() == QDBusArgument::ArrayType) {
            QStringList list;
            argument >> list;
            return list;
        }
    }
    return value;
}

QVariantMap unwrapDbusMap(const QVariantMap &map) {
    QVariantMap result;
    for (auto it = map.cbegin(); it != map.cend(); ++it)
        result.insert(it.key(), unwrapDbus(it.value()));
    return result;
}

// Синхронный вызов из того же потока, где живёт сервис: локальный цикл
// событий успевает обслужить входящий вызов, в отличие от bus.call().
QDBusMessage callAndWait(const QDBusConnection &bus, const QDBusMessage &message) {
    const QDBusPendingCall pending = bus.asyncCall(message, 5000);
    QDBusPendingCallWatcher watcher(pending);
    if (!watcher.isFinished()) {
        QEventLoop loop;
        QObject::connect(&watcher, &QDBusPendingCallWatcher::finished, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return pending.reply();
}

QVariant getMprisProperty(const QDBusConnection &bus, const QString &interface, const QString &name) {
    QDBusMessage call = QDBusMessage::createMethodCall(kMprisName, kMprisPath, QStringLiteral("org.freedesktop.DBus.Properties"),
                                                       QStringLiteral("Get"));
    call << interface << name;
    const QDBusMessage reply = callAndWait(bus, call);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    return unwrapDbus(reply.arguments().constFirst());
}

bool setMprisProperty(const QDBusConnection &bus, const QString &interface, const QString &name, const QVariant &value) {
    QDBusMessage call = QDBusMessage::createMethodCall(kMprisName, kMprisPath, QStringLiteral("org.freedesktop.DBus.Properties"),
                                                       QStringLiteral("Set"));
    call << interface << name << QVariant::fromValue(QDBusVariant(value));
    return callAndWait(bus, call).type() == QDBusMessage::ReplyMessage;
}

bool callMprisPlayer(const QDBusConnection &bus, const QString &method, const QList<QVariant> &args = {}) {
    QDBusMessage call = QDBusMessage::createMethodCall(kMprisName, kMprisPath, kMprisPlayer, method);
    call.setArguments(args);
    return callAndWait(bus, call).type() == QDBusMessage::ReplyMessage;
}

bool callMprisRoot(const QDBusConnection &bus, const QString &method) {
    const QDBusMessage call = QDBusMessage::createMethodCall(kMprisName, kMprisPath, kMprisRoot, method);
    return callAndWait(bus, call).type() == QDBusMessage::ReplyMessage;
}

struct DiscordFrame {
    quint32 opcode = 0;
    QByteArray payload;
};

QByteArray discordFrame(quint32 opcode, const QByteArray &payload) {
    QByteArray frame(8, Qt::Uninitialized);
    qToLittleEndian<quint32>(opcode, frame.data());
    qToLittleEndian<quint32>(static_cast<quint32>(payload.size()), frame.data() + 4);
    frame.append(payload);
    return frame;
}

QList<DiscordFrame> readDiscordFrames(QLocalSocket *socket, QByteArray *buffer) {
    buffer->append(socket->readAll());
    QList<DiscordFrame> frames;
    while (buffer->size() >= 8) {
        const quint32 opcode = qFromLittleEndian<quint32>(buffer->constData());
        const quint32 length = qFromLittleEndian<quint32>(buffer->constData() + 4);
        if (buffer->size() < 8 + static_cast<qsizetype>(length))
            break;
        frames.append({opcode, buffer->mid(8, static_cast<qsizetype>(length))});
        buffer->remove(0, 8 + static_cast<qsizetype>(length));
    }
    return frames;
}

QJsonObject discordRequest(const DiscordFrame &frame) {
    return QJsonDocument::fromJson(frame.payload).object();
}

} // пространство имён

class DBusWatcher : public QObject {
    Q_OBJECT

public:
    QList<QVariantMap> changed;
    QList<qlonglong> seeked;

public slots:
    void propertiesChanged(const QString &interface, const QVariantMap &properties, const QStringList &invalidated) {
        if (interface == kMprisPlayer && invalidated.isEmpty())
            changed.append(unwrapDbusMap(properties));
    }
    void handleSeeked(qlonglong position) { seeked.append(position); }
};

class PcmxTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Basic"); }

    // ----- Тема и язык --------------------------------------------------------

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeDerivesAPaletteForOtherDesktops() {
        const Theme::Palette dark = Theme::derivedPalette(false, QColor("#ff5500"));
        QVERIFY(!dark.light);
        QCOMPARE(dark.colors.value("accent"), QColor("#ff5500"));
        QCOMPARE(dark.colors.value("background"), QColor("#101113"));
        QVERIFY(dark.colors.contains("selection"));
        QVERIFY(dark.colors.contains("muted"));
        QCOMPARE(dark.colors.value("foreground"), QColor("#eceef0"));

        const Theme::Palette light = Theme::derivedPalette(true, QColor("#0055ff"));
        QVERIFY(light.light);
        QCOMPARE(light.colors.value("accent"), QColor("#0055ff"));
        QVERIFY(light.colors.value("background").lightness() > light.colors.value("foreground").lightness());

        // Рабочий стол, который даёт только цветовую схему, оставляет запасной акцент.
        QCOMPARE(Theme::derivedPalette(false).colors.value("accent"), QColor("#FFD60A"));
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/settings/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("settings"));
        QVERIFY(write(dir.path() + "/settings/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void discordPauseLabelIsLocalized() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("language"), "ru\n"));
        Translator translator(dir.filePath("language"));
        QCOMPARE(translator.language(), QString("ru"));
        QCOMPARE(translator.translate("DiscordRpc", "Paused"), QString("На паузе"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    // ----- Библиотека и транспорт ---------------------------------------------

    void libraryScansSupportedFilesInNaturalOrder() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"10 ten.mp3", "2 two.mp3", "1 one.MP3", "cover.jpg"});
        touch(album.path + "/sub/3 three.flac");
        touch(album.path + "/sub/notes.txt");

        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/config/state.json");
        QCOMPARE(player.starts, 1);

        backend.addFolder(QUrl::fromLocalFile(album.path));
        QCOMPARE(backend.playlists().size(), 1);
        QCOMPARE(backend.selectedPlaylist(), 0);
        const QVariantMap playlist = backend.playlists().first().toMap();
        QCOMPARE(playlist.value("name").toString(), QString("Album"));
        QCOMPARE(playlist.value("count").toInt(), 4);
        QCOMPARE(playlist.value("scanning").toBool(), false);
        QCOMPARE(playlist.value("missing").toBool(), false);
        QCOMPARE(playlist.value("repeat").toBool(), false);

        QStringList titles;
        for (const QVariant &entry : backend.tracks())
            titles << entry.toMap().value("title").toString();
        QCOMPARE(titles, QStringList({"1 one", "2 two", "3 three", "10 ten"}));

        // Одна и та же папка не добавляется дважды; отсутствующий путь сообщается.
        backend.addFolder(QUrl::fromLocalFile(album.path));
        QCOMPARE(backend.playlists().size(), 1);
        QVERIFY(backend.notice().contains("already"));
        backend.addFolder(QUrl::fromLocalFile(music.filePath("missing")));
        QVERIFY(backend.notice().contains("not found"));
        backend.dismissNotice();
        QVERIFY(backend.notice().isEmpty());
    }

    void trackOrderCanBeChangedAndPersists() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1.mp3", "2.mp3", "3.mp3", "4.mp3"});
        const QString statePath = state.path() + "/state.json";

        {
            FakeAudioPlayer player;
            Backend backend(&player, nullptr, false, statePath);
            backend.addFolder(QUrl::fromLocalFile(album.path));
            backend.playPlaylist(0);
            QCOMPARE(backend.currentTitle(), QString("1"));
            const int loadsBefore = player.loads.size();

            // Текущий трек переезжает вместе со своей строкой, но не перезапускается.
            backend.moveTrack(0, 2);
            QStringList titles;
            for (const QVariant &track : backend.tracks())
                titles << track.toMap().value("title").toString();
            QCOMPARE(titles, QStringList({"2", "3", "1", "4"}));
            QCOMPARE(backend.currentTrack(), 2);
            QCOMPARE(backend.currentTitle(), QString("1"));
            QCOMPARE(player.loads.size(), loadsBefore);

            // Следующий трек берётся из нового порядка.
            backend.next();
            QCOMPARE(backend.currentTitle(), QString("4"));
            backend.moveTrack(3, 1);
            QCOMPARE(backend.currentTrack(), 1);
            QCOMPARE(backend.currentTitle(), QString("4"));
            titles.clear();
            for (const QVariant &track : backend.tracks())
                titles << track.toMap().value("title").toString();
            QCOMPARE(titles, QStringList({"2", "4", "3", "1"}));

            // Некорректные индексы и пересканирование порядок не ломают.
            backend.moveTrack(-1, 0);
            backend.moveTrack(0, 99);
            backend.rescan();
            titles.clear();
            for (const QVariant &track : backend.tracks())
                titles << track.toMap().value("title").toString();
            QCOMPARE(titles, QStringList({"2", "4", "3", "1"}));
        }

        // После перезапуска порядок сохраняется, исчезнувшие файлы выпадают,
        // а новые дописываются в конец.
        QVERIFY(QFile::remove(album.path + "/3.mp3"));
        QVERIFY(touch(album.path + "/5.mp3"));
        FakeAudioPlayer player;
        Backend restored(&player, nullptr, false, statePath);
        QStringList titles;
        for (const QVariant &track : restored.tracks())
            titles << track.toMap().value("title").toString();
        QCOMPARE(titles, QStringList({"2", "4", "1", "5"}));
    }

    void searchFiltersTracksButKeepsAlbumOrder() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1 one.mp3", "2 two.mp3", "10 ten.mp3"});
        const Library singles = makeLibrary(root, "Singles", {"solo.mp3"});
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));
        backend.addFolder(QUrl::fromLocalFile(singles.path));
        QCOMPARE(backend.selectedPlaylist(), 0);

        // Совпадение по названию без учёта регистра; строка помнит настоящий
        // индекс в папке, а не свою позицию в отфильтрованном списке.
        backend.setFilter("TWO");
        QCOMPARE(backend.tracks().size(), 1);
        QCOMPARE(backend.tracks().first().toMap().value("title").toString(), QString("2 two"));
        QCOMPARE(backend.tracks().first().toMap().value("index").toInt(), 1);
        QCOMPARE(backend.trackIndexAt(0), 1);
        QCOMPARE(backend.trackIndexAt(1), -1);

        // Поиск идёт и по пути файла.
        backend.setFilter("album/10");
        QCOMPARE(backend.tracks().size(), 1);
        QCOMPARE(backend.trackIndexAt(0), 2);

        // Запуск из фильтра играет выбранный трек, а следующий берётся по
        // порядку папки, а не по списку совпадений.
        backend.setFilter("two");
        backend.playTrack(backend.trackIndexAt(0));
        QVERIFY(player.loads.last().endsWith("/Album/2 two.mp3"));
        backend.next();
        QVERIFY(player.loads.last().endsWith("/Album/10 ten.mp3"));

        // Пустой результат не мешает выбрать другую папку: фильтр сбрасывается.
        backend.setFilter("no such track");
        QVERIFY(backend.tracks().isEmpty());
        QCOMPARE(backend.trackIndexAt(0), -1);
        backend.selectPlaylist(1);
        QVERIFY(backend.filter().isEmpty());
        QCOMPARE(backend.tracks().size(), 1);
        QCOMPARE(backend.tracks().first().toMap().value("title").toString(), QString("solo"));
    }

    void pickerOpensAndItsErrorsAreShown() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"song.mp3"});
        FakeAudioPlayer player;
        FakePicker picker;
        Backend backend(&player, &picker, false, state.path() + "/state.json");

        backend.chooseFolder();
        QCOMPARE(picker.opened, 1);
        picker.choose(QUrl::fromLocalFile(album.path));
        QCOMPARE(backend.playlists().size(), 1);
        picker.fail("portal went away");
        QCOMPARE(backend.notice(), QString("portal went away"));
    }

    void repeatIsPerFolderAndNoFolderPullsInTheNext() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library first = makeLibrary(root, "First", {"a1.mp3", "a2.mp3"});
        const Library second = makeLibrary(root, "Second", {"b1.mp3"});
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(first.path));
        backend.addFolder(QUrl::fromLocalFile(second.path));
        QCOMPARE(backend.selectedPlaylist(), 0);

        // Первая папка играет два трека и останавливается сама.
        backend.playSelected();
        QCOMPARE(player.loads.size(), 1);
        QVERIFY(player.loads.last().endsWith("/First/a1.mp3"));
        QVERIFY(backend.playing());
        player.becomeLoaded();
        player.finish();
        QCOMPARE(player.loads.size(), 2);
        QVERIFY(player.loads.last().endsWith("/First/a2.mp3"));
        player.becomeLoaded();
        player.finish();
        QCOMPARE(player.loads.size(), 2);
        QVERIFY(!backend.playing());
        QVERIFY(backend.hasTrack());
        QCOMPARE(backend.currentTrack(), 1);
        QVERIFY(backend.notice().isEmpty());

        // Повтор принадлежит только первой папке; вторая остаётся без повтора.
        backend.toggleRepeat(0);
        QVERIFY(backend.playlists().at(0).toMap().value("repeat").toBool());
        QVERIFY(!backend.playlists().at(1).toMap().value("repeat").toBool());

        backend.playSelected();
        QCOMPARE(player.loads.size(), 3);
        QVERIFY(player.loads.last().endsWith("/First/a1.mp3"));
        player.becomeLoaded();
        player.finish();
        QVERIFY(player.loads.last().endsWith("/First/a2.mp3"));
        player.becomeLoaded();
        player.finish();
        QVERIFY(player.loads.last().endsWith("/First/a1.mp3"));
        QCOMPARE(player.loads.size(), 5);
        QVERIFY(backend.playing());

        // Вторая папка всё равно заканчивается после своего единственного трека.
        backend.playPlaylist(1);
        QCOMPARE(backend.selectedPlaylist(), 1);
        QVERIFY(player.loads.last().endsWith("/Second/b1.mp3"));
        player.becomeLoaded();
        player.finish();
        QVERIFY(!backend.playing());
        QCOMPARE(player.loads.size(), 6);
    }

    void trackRepeatLoopsOnlyMarkedTrackAndPersists() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1.mp3", "2.mp3", "3.mp3"});
        const QString statePath = state.path() + "/state.json";

        {
            FakeAudioPlayer player;
            Backend backend(&player, nullptr, false, statePath);
            backend.addFolder(QUrl::fromLocalFile(album.path));
            backend.toggleTrackRepeat(0);
            backend.toggleTrackRepeat(2);
            backend.toggleTrackRepeat(-1);
            backend.toggleTrackRepeat(99);
            QVERIFY(!backend.playlists().first().toMap().value("repeat").toBool());
            QVERIFY(backend.tracks().at(0).toMap().value("repeat").toBool());
            QVERIFY(!backend.tracks().at(1).toMap().value("repeat").toBool());
            QVERIFY(backend.tracks().at(2).toMap().value("repeat").toBool());

            // Пересканирование убирает исчезнувший отмеченный файл, новый не
            // получает повтор автоматически.
            QVERIFY(QFile::remove(album.path + "/3.mp3"));
            QVERIFY(touch(album.path + "/4.mp3"));
            backend.rescan();
            QCOMPARE(backend.tracks().size(), 3);
            QVERIFY(backend.tracks().at(0).toMap().value("repeat").toBool());
            QVERIFY(!backend.tracks().at(1).toMap().value("repeat").toBool());
            QVERIFY(!backend.tracks().at(2).toMap().value("repeat").toBool());
        }

        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, statePath);
        QVERIFY(backend.tracks().at(0).toMap().value("repeat").toBool());
        QVERIFY(!backend.tracks().at(1).toMap().value("repeat").toBool());
        QVERIFY(!backend.tracks().at(2).toMap().value("repeat").toBool());

        backend.playPlaylist(0);
        QCOMPARE(backend.currentTitle(), QString("1"));
        QVERIFY(backend.playbackTrackRepeat());
        player.becomeLoaded();
        player.finish();
        QCOMPARE(backend.currentTrack(), 0);
        QCOMPARE(backend.currentTitle(), QString("1"));
        QCOMPARE(player.loads.size(), 2);
        QVERIFY(player.loads.last().endsWith("/Album/1.mp3"));
        QVERIFY(backend.playing());

        // Ручной переход уводит с повторяемого трека; повтор папки не мешает
        // приоритету повтора конкретного трека.
        backend.next();
        QCOMPARE(backend.currentTrack(), 1);
        QVERIFY(!backend.playbackTrackRepeat());
        backend.toggleRepeat(0);
        backend.toggleTrackRepeat(1);
        QVERIFY(backend.playbackTrackRepeat());
        QVERIFY(backend.playbackRepeat());
        player.becomeLoaded();
        player.finish();
        QCOMPARE(backend.currentTrack(), 1);
        QCOMPARE(backend.currentTitle(), QString("2"));
        QVERIFY(player.loads.last().endsWith("/Album/2.mp3"));

        // Без повтора трека работает повтор папки.
        backend.toggleTrackRepeat(1);
        QVERIFY(!backend.playbackTrackRepeat());
        player.becomeLoaded();
        player.finish();
        QCOMPARE(backend.currentTrack(), 2);
        QCOMPARE(backend.currentTitle(), QString("4"));
        player.becomeLoaded();
        player.finish();
        QCOMPARE(backend.currentTrack(), 0);
        QCOMPARE(backend.currentTitle(), QString("1"));
    }

    void transportPauseSeekPreviousNext() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1.mp3", "2.mp3", "3.mp3"});
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));
        backend.playPlaylist(0);
        QCOMPARE(backend.currentTrack(), 0);
        QVERIFY(backend.playing());
        player.becomeLoaded();
        player.reportDuration(100);
        QCOMPARE(backend.duration(), 100.0);
        player.reportPosition(2.5);
        QCOMPARE(backend.position(), 2.5);

        backend.togglePlay();
        QVERIFY(backend.paused());
        QVERIFY(!backend.playing());
        QVERIFY(player.paused);
        backend.togglePlay();
        QVERIFY(backend.playing());
        QVERIFY(!player.paused);

        backend.seekRelative(5);
        QCOMPARE(player.lastSeek, 7.5);
        QCOMPARE(backend.position(), 7.5);
        backend.seekRelative(1000);
        QCOMPARE(backend.position(), 100.0);
        backend.seek(-10);
        QCOMPARE(backend.position(), 0.0);

        // «Назад» после трёх секунд начинает тот же трек заново.
        player.reportPosition(4.0);
        backend.previous();
        QCOMPARE(backend.currentTrack(), 0);
        QCOMPARE(backend.position(), 0.0);

        backend.next();
        QCOMPARE(backend.currentTrack(), 1);
        backend.next();
        QCOMPARE(backend.currentTrack(), 2);
        backend.next(); // последний трек, повтор выключен: останавливаемся, а не переходим по кругу или в другую папку
        QVERIFY(!backend.playing());
        QVERIFY(backend.hasTrack());
        QCOMPARE(backend.currentTrack(), 2);

        backend.previous(); // в начале трека переходим к предыдущему
        QCOMPARE(backend.currentTrack(), 1);
        QVERIFY(backend.playing());

        const int beforeVolume = backend.volume();
        backend.adjustVolume(10);
        QCOMPARE(backend.volume(), beforeVolume + 10);
        QCOMPARE(player.volume, beforeVolume + 10);
        backend.setVolume(1000);
        QCOMPARE(backend.volume(), 100);
        backend.setVolume(-5);
        QCOMPARE(backend.volume(), 0);
    }

    void clickingCurrentTrackTogglesPause() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1.mp3", "2.mp3"});
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));

        backend.playSelected();
        QVERIFY(backend.playing());
        QCOMPARE(player.loads.size(), 1);

        // Клик по играющей строке ставит паузу и продолжает с места, не перезагружая трек.
        backend.activateTrack(0);
        QVERIFY(backend.paused());
        QCOMPARE(player.loads.size(), 1);
        backend.activateTrack(0);
        QVERIFY(backend.playing());
        QCOMPARE(player.loads.size(), 1);

        // Другая строка запускает свой трек как обычно.
        backend.activateTrack(1);
        QVERIFY(backend.playing());
        QCOMPARE(backend.currentTrack(), 1);
        QVERIFY(player.loads.last().endsWith("/Album/2.mp3"));

        // После конца папки строка остаётся текущей, но клик запускает её заново.
        player.finish();
        QVERIFY(!backend.playing());
        QVERIFY(backend.hasTrack());
        const int loadsBefore = player.loads.size();
        backend.activateTrack(1);
        QVERIFY(backend.playing());
        QCOMPARE(player.loads.size(), loadsBefore + 1);
        QVERIFY(player.loads.last().endsWith("/Album/2.mp3"));
    }

    void mprisExposesAndControlsPlayback() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"one.mp3", "two.mp3"});
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));

        TestBus testBus;
        if (!testBus.start())
            QSKIP("dbus-daemon is needed for the MPRIS test");
        const QDBusConnection serviceBus = QDBusConnection::connectToBus(testBus.address, testBus.serviceName);
        QVERIFY2(serviceBus.isConnected(), qPrintable(serviceBus.lastError().message()));
        QDBusConnection clientBus = QDBusConnection::connectToBus(testBus.address, testBus.clientName);
        QVERIFY2(clientBus.isConnected(), qPrintable(clientBus.lastError().message()));

        MprisService service(&backend, nullptr, serviceBus);
        DBusWatcher watcher;
        QVERIFY(clientBus.connect(kMprisName, kMprisPath, QStringLiteral("org.freedesktop.DBus.Properties"),
                                  QStringLiteral("PropertiesChanged"), &watcher,
                                  SLOT(propertiesChanged(QString,QVariantMap,QStringList))));
        QVERIFY(clientBus.connect(kMprisName, kMprisPath, kMprisPlayer, QStringLiteral("Seeked"), &watcher,
                                  SLOT(handleSeeked(qlonglong))));

        QDBusMessage introspect = QDBusMessage::createMethodCall(
            kMprisName, kMprisPath, QStringLiteral("org.freedesktop.DBus.Introspectable"), QStringLiteral("Introspect"));
        const QString xml = callAndWait(clientBus, introspect).arguments().value(0).toString();
        QVERIFY(xml.contains(QStringLiteral("org.mpris.MediaPlayer2.Player")));
        QVERIFY(xml.contains(QStringLiteral("name=\"Quit\"")));
        QVERIFY(xml.contains(QStringLiteral("name=\"SetPosition\"")));
        QVERIFY(xml.contains(QStringLiteral("name=\"OpenUri\"")));

        QCOMPARE(getMprisProperty(clientBus, kMprisRoot, QStringLiteral("Identity")).toString(), QString("pcmx"));
        QCOMPARE(getMprisProperty(clientBus, kMprisRoot, QStringLiteral("DesktopEntry")).toString(), QString("pcmx"));
        QCOMPARE(getMprisProperty(clientBus, kMprisRoot, QStringLiteral("SupportedUriSchemes")).toStringList(),
                 QStringList({"file"}));
        QVERIFY(getMprisProperty(clientBus, kMprisRoot, QStringLiteral("CanQuit")).toBool());
        QVERIFY(!getMprisProperty(clientBus, kMprisRoot, QStringLiteral("HasTrackList")).toBool());
        QVERIFY(callMprisRoot(clientBus, QStringLiteral("Raise")));

        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("PlaybackStatus")).toString(),
                 QString("Stopped"));
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("LoopStatus")).toString(), QString("None"));
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Rate")).toDouble(), 1.0);
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("MinimumRate")).toDouble(), 1.0);
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("MaximumRate")).toDouble(), 1.0);
        QVERIFY(!getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Shuffle")).toBool());
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Volume")).toDouble(), 0.7);
        QVERIFY(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("CanPlay")).toBool());
        QVERIFY(!getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("CanPause")).toBool());
        QVERIFY(!getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("CanSeek")).toBool());
        QVERIFY(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("CanControl")).toBool());
        QVERIFY(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Metadata")).toMap().isEmpty());

        // Play запускает выбранную папку, а виджет получает статус, метаданные
        // и изменившиеся возможности одним PropertiesChanged без Position.
        watcher.changed.clear();
        QVERIFY(callMprisPlayer(clientBus, QStringLiteral("Play")));
        QVERIFY(backend.playing());
        QCOMPARE(backend.currentTrack(), 0);
        QTRY_COMPARE(watcher.changed.size(), 1);
        const QVariantMap started = watcher.changed.takeFirst();
        QCOMPARE(started.value("PlaybackStatus").toString(), QString("Playing"));
        QVERIFY(started.contains(QStringLiteral("Metadata")));
        QVERIFY(started.contains(QStringLiteral("CanPause")));
        QVERIFY(started.contains(QStringLiteral("CanSeek")));
        QVERIFY(!started.contains(QStringLiteral("Position")));
        QVERIFY(!started.contains(QStringLiteral("Volume")));
        QVERIFY(!started.contains(QStringLiteral("LoopStatus")));

        QVariantMap metadata = getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Metadata")).toMap();
        QCOMPARE(metadata.value("xesam:title").toString(), QString("one"));
        QVERIFY(!metadata.contains(QStringLiteral("mpris:length")));
        QVERIFY(metadata.value("xesam:url").toString().endsWith("/one.mp3"));
        const QString trackId = metadata.value("mpris:trackid").value<QDBusObjectPath>().path();
        QVERIFY2(QRegularExpression("^/org/pcmx/track/[0-9a-f]{40}$").match(trackId).hasMatch(), qPrintable(trackId));

        // Длительность приходит уже во время воспроизведения и обновляет
        // только Metadata.
        watcher.changed.clear();
        player.reportDuration(42.5);
        QTRY_COMPARE(watcher.changed.size(), 1);
        const QVariantMap lengthUpdate = watcher.changed.takeFirst();
        QCOMPARE(lengthUpdate.keys(), QStringList({"Metadata"}));
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Metadata"))
                     .toMap()
                     .value("mpris:length")
                     .toLongLong(),
                 42500000LL);

        watcher.changed.clear();
        QVERIFY(callMprisPlayer(clientBus, QStringLiteral("Pause")));
        QVERIFY(backend.paused());
        QVERIFY(player.paused);
        QTRY_COMPARE(watcher.changed.size(), 1);
        QCOMPARE(watcher.changed.takeFirst().value("PlaybackStatus").toString(), QString("Paused"));
        watcher.changed.clear();
        QVERIFY(callMprisPlayer(clientBus, QStringLiteral("PlayPause")));
        QVERIFY(backend.playing());
        QTRY_COMPARE(watcher.changed.size(), 1);
        QCOMPARE(watcher.changed.takeFirst().value("PlaybackStatus").toString(), QString("Playing"));

        // Громкость MPRIS лежит в диапазоне 0..1 и возвращается в проценты pcmx.
        watcher.changed.clear();
        QVERIFY(setMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Volume"), 0.34));
        QCOMPARE(backend.volume(), 34);
        QCOMPARE(player.volume, 34);
        QTRY_COMPARE(watcher.changed.size(), 1);
        const QVariantMap volumeUpdate = watcher.changed.takeFirst();
        QCOMPARE(volumeUpdate.keys(), QStringList({"Volume"}));
        QCOMPARE(volumeUpdate.value("Volume").toDouble(), 0.34);
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Volume")).toDouble(), 0.34);

        // MPRIS управляет и повтором папки, и повтором текущего трека.
        watcher.changed.clear();
        QVERIFY(setMprisProperty(clientBus, kMprisPlayer, QStringLiteral("LoopStatus"), QStringLiteral("Playlist")));
        QVERIFY(backend.playbackRepeat());
        QVERIFY(!backend.playbackTrackRepeat());
        QTRY_COMPARE(watcher.changed.size(), 1);
        const QVariantMap loopUpdate = watcher.changed.takeFirst();
        QCOMPARE(loopUpdate.keys(), QStringList({"LoopStatus"}));
        QCOMPARE(loopUpdate.value("LoopStatus").toString(), QString("Playlist"));
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("LoopStatus")).toString(), QString("Playlist"));

        watcher.changed.clear();
        QVERIFY(setMprisProperty(clientBus, kMprisPlayer, QStringLiteral("LoopStatus"), QStringLiteral("Track")));
        QVERIFY(backend.playbackTrackRepeat());
        QVERIFY(!backend.playbackRepeat());
        QTRY_COMPARE(watcher.changed.size(), 1);
        QCOMPARE(watcher.changed.takeFirst().value("LoopStatus").toString(), QString("Track"));
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("LoopStatus")).toString(), QString("Track"));

        watcher.changed.clear();
        QVERIFY(setMprisProperty(clientBus, kMprisPlayer, QStringLiteral("LoopStatus"), QStringLiteral("Playlist")));
        QVERIFY(!backend.playbackTrackRepeat());
        QTRY_COMPARE(watcher.changed.size(), 1);
        QCOMPARE(watcher.changed.takeFirst().value("LoopStatus").toString(), QString("Playlist"));

        watcher.changed.clear();
        QVERIFY(setMprisProperty(clientBus, kMprisPlayer, QStringLiteral("LoopStatus"), QStringLiteral("None")));
        QVERIFY(!backend.playbackRepeat());
        QVERIFY(!backend.playbackTrackRepeat());
        QTRY_COMPARE(watcher.changed.size(), 1);
        QCOMPARE(watcher.changed.takeFirst().value("LoopStatus").toString(), QString("None"));

        // Перемотка приходит как Seeked, а Position не рассылается в
        // PropertiesChanged при каждом тике.
        watcher.changed.clear();
        watcher.seeked.clear();
        QVERIFY(callMprisPlayer(clientBus, QStringLiteral("Seek"), {QVariant::fromValue<qlonglong>(5000000)}));
        QTRY_COMPARE(watcher.seeked.size(), 1);
        QCOMPARE(watcher.seeked.takeFirst(), 5000000LL);
        QCOMPARE(backend.position(), 5.0);
        QCOMPARE(player.lastSeek, 5.0);
        QVERIFY(watcher.changed.isEmpty());
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Position")).toLongLong(), 5000000LL);

        QVERIFY(callMprisPlayer(clientBus, QStringLiteral("SetPosition"),
                                {QVariant::fromValue(QDBusObjectPath(trackId)), QVariant::fromValue<qlonglong>(12000000)}));
        QTRY_COMPARE(watcher.seeked.size(), 1);
        QCOMPARE(watcher.seeked.takeFirst(), 12000000LL);
        QCOMPARE(backend.position(), 12.0);
        QVERIFY(callMprisPlayer(clientBus, QStringLiteral("SetPosition"),
                                {QVariant::fromValue(QDBusObjectPath(QStringLiteral("/org/pcmx/track/wrong"))),
                                 QVariant::fromValue<qlonglong>(3000000)}));
        QTest::qWait(30);
        QVERIFY(watcher.seeked.isEmpty());
        QCOMPARE(backend.position(), 12.0);

        watcher.changed.clear();
        QVERIFY(callMprisPlayer(clientBus, QStringLiteral("Next")));
        QCOMPARE(backend.currentTrack(), 1);
        QTRY_VERIFY(!watcher.changed.isEmpty());
        QCOMPARE(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Metadata"))
                     .toMap()
                     .value("xesam:title")
                     .toString(),
                 QString("two"));
        watcher.changed.clear();
        QVERIFY(callMprisPlayer(clientBus, QStringLiteral("Previous")));
        QCOMPARE(backend.currentTrack(), 0);
        QTRY_VERIFY(!watcher.changed.isEmpty());

        watcher.changed.clear();
        QVERIFY(callMprisPlayer(clientBus, QStringLiteral("Stop")));
        QVERIFY(!backend.hasTrack());
        QVERIFY(!backend.playing());
        QVERIFY(player.stops > 0);
        QTRY_COMPARE(watcher.changed.size(), 1);
        const QVariantMap stopped = watcher.changed.takeFirst();
        QCOMPARE(stopped.value("PlaybackStatus").toString(), QString("Stopped"));
        QVERIFY(stopped.contains(QStringLiteral("Metadata")));
        QVERIFY(stopped.value("Metadata").toMap().isEmpty());
        QVERIFY(stopped.contains(QStringLiteral("CanSeek")));
        QVERIFY(!stopped.value("CanSeek").toBool());
        QVERIFY(getMprisProperty(clientBus, kMprisPlayer, QStringLiteral("Metadata")).toMap().isEmpty());
    }

    void discordPublishesActivityOnlyWhenEnabled() {
        QTemporaryDir state, socketDir, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"one.mp3"});
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));
        backend.playPlaylist(0);
        player.reportDuration(120);
        QVERIFY(backend.playing());

        QLocalServer server;
        QVERIFY(server.listen(socketDir.path() + "/discord-ipc-0"));
        DiscordRpc rpc(&backend, socketDir.path());
        QTest::qWait(50);
        QVERIFY(!server.hasPendingConnections());
        QVERIFY(!backend.discordEnabled());

        backend.toggleDiscord();
        QVERIFY(backend.discordEnabled());
        QCOMPARE(backend.notice(), QString("Discord Rich Presence enabled."));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 3000);
        QLocalSocket *client = server.nextPendingConnection();
        QVERIFY(client);

        QByteArray serverBuffer;
        QList<DiscordFrame> frames;
        auto collect = [&]() -> int {
            frames.append(readDiscordFrames(client, &serverBuffer));
            return frames.size();
        };

        QTRY_VERIFY_WITH_TIMEOUT(collect() > 0, 3000);
        const DiscordFrame handshake = frames.takeFirst();
        QCOMPARE(handshake.opcode, 0u);
        const QJsonObject hello = QJsonDocument::fromJson(handshake.payload).object();
        QCOMPARE(hello.value(QStringLiteral("v")).toInt(), 1);
        QCOMPARE(hello.value(QStringLiteral("client_id")).toString(), QStringLiteral("1587287255263875226"));

        QJsonObject ready;
        ready.insert(QStringLiteral("cmd"), QStringLiteral("DISPATCH"));
        ready.insert(QStringLiteral("evt"), QStringLiteral("READY"));
        ready.insert(QStringLiteral("data"), QJsonObject());
        client->write(discordFrame(1, QJsonDocument(ready).toJson(QJsonDocument::Compact)));
        client->flush();

        QTRY_VERIFY_WITH_TIMEOUT(collect() > 0, 3000);
        QCOMPARE(frames.size(), 1);
        DiscordFrame frame = frames.takeFirst();
        QCOMPARE(frame.opcode, 1u);
        QJsonObject request = discordRequest(frame);
        QCOMPARE(request.value(QStringLiteral("cmd")).toString(), QStringLiteral("SET_ACTIVITY"));
        QJsonObject args = request.value(QStringLiteral("args")).toObject();
        QCOMPARE(args.value(QStringLiteral("pid")).toInteger(), QCoreApplication::applicationPid());
        QJsonObject activity = args.value(QStringLiteral("activity")).toObject();
        QCOMPARE(activity.value(QStringLiteral("type")).toInt(), 2);
        QCOMPARE(activity.value(QStringLiteral("details")).toString(), QStringLiteral("one"));
        QCOMPARE(activity.value(QStringLiteral("state")).toString(), QStringLiteral("Album"));
        QJsonObject timestamps = activity.value(QStringLiteral("timestamps")).toObject();
        const qint64 start = timestamps.value(QStringLiteral("start")).toInteger();
        QCOMPARE(timestamps.value(QStringLiteral("end")).toInteger() - start, 120000LL);

        // Перемотка сдвигает начало отсчёта, а не шлёт обновления каждый тик.
        frames.clear();
        backend.seek(30);
        QTRY_VERIFY_WITH_TIMEOUT(collect() > 0, 3000);
        QCOMPARE(frames.size(), 1);
        request = discordRequest(frames.takeFirst());
        activity = request.value(QStringLiteral("args")).toObject().value(QStringLiteral("activity")).toObject();
        const qint64 seekStart = activity.value(QStringLiteral("timestamps")).toObject().value(QStringLiteral("start")).toInteger();
        QVERIFY(qAbs((seekStart - start) + 30000) < 5000);

        // Пауза оставляет карточку с локализованной пометкой и без бегущего времени.
        frames.clear();
        backend.pause();
        QTRY_VERIFY_WITH_TIMEOUT(collect() > 0, 3000);
        args = discordRequest(frames.takeFirst()).value(QStringLiteral("args")).toObject();
        activity = args.value(QStringLiteral("activity")).toObject();
        QCOMPARE(activity.value(QStringLiteral("details")).toString(), QStringLiteral("one"));
        QCOMPARE(activity.value(QStringLiteral("state")).toString(), QStringLiteral("Album · Paused"));
        QVERIFY(!activity.contains(QStringLiteral("timestamps")));

        // Продолжение возвращает обычную карточку с таймкодами.
        frames.clear();
        backend.play();
        QTRY_VERIFY_WITH_TIMEOUT(collect() > 0, 3000);
        args = discordRequest(frames.takeFirst()).value(QStringLiteral("args")).toObject();
        activity = args.value(QStringLiteral("activity")).toObject();
        QCOMPARE(activity.value(QStringLiteral("details")).toString(), QStringLiteral("one"));
        QCOMPARE(activity.value(QStringLiteral("state")).toString(), QStringLiteral("Album"));
        QVERIFY(activity.contains(QStringLiteral("timestamps")));

        // Остановка по-прежнему убирает карточку.

        frames.clear();
        backend.stop();
        QTRY_VERIFY_WITH_TIMEOUT(collect() > 0, 3000);
        args = discordRequest(frames.takeFirst()).value(QStringLiteral("args")).toObject();
        QVERIFY(args.value(QStringLiteral("activity")).isNull());

        frames.clear();
        backend.play();
        QTRY_VERIFY_WITH_TIMEOUT(collect() > 0, 3000);
        args = discordRequest(frames.takeFirst()).value(QStringLiteral("args")).toObject();
        QCOMPARE(args.value(QStringLiteral("activity")).toObject().value(QStringLiteral("details")).toString(),
                 QStringLiteral("one"));

        // Выключение сразу очищает карточку и закрывает сокет.
        frames.clear();
        backend.toggleDiscord();
        QVERIFY(!backend.discordEnabled());
        QCOMPARE(backend.notice(), QString("Discord Rich Presence disabled."));
        QTRY_VERIFY_WITH_TIMEOUT(collect() > 0, 3000);
        args = discordRequest(frames.takeFirst()).value(QStringLiteral("args")).toObject();
        QVERIFY(args.value(QStringLiteral("activity")).isNull());
        QTRY_VERIFY_WITH_TIMEOUT(client->state() == QLocalSocket::UnconnectedState, 3000);
    }

    void unplayableFilesAreSkippedAndReported() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1.mp3", "2.mp3", "3.mp3"});
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));
        backend.playPlaylist(0);
        player.becomeLoaded();
        player.fail("decoder gave up");
        QCOMPARE(backend.notice(), QString("decoder gave up"));
        QCOMPARE(backend.currentTrack(), 1);
        QVERIFY(backend.playing());
        QCOMPARE(player.loads.size(), 2);

        // Успешная загрузка сбрасывает счётчик последовательных ошибок.
        player.becomeLoaded();
        player.finish();
        QCOMPARE(backend.currentTrack(), 2);
        QVERIFY(backend.playing());

        // Если падают все оставшиеся треки, воспроизведение должно закончиться, а не зациклиться.
        player.fail("broken");
        QVERIFY(!backend.playing());
        QCOMPARE(backend.notice(), QString("broken"));

        // Повторное нажатие «Играть», когда ничего не осталось, ясно сообщает о проблеме.
        backend.removePlaylist(0);
        backend.togglePlay();
        QVERIFY(backend.notice().contains("Add a music folder"));
    }

    void engineStartFailureIsExplained() {
        // Плеер без движка отправляет startFailed; приложение должно
        // показать сообщение, а не делать вид, что играет.
        class BrokenPlayer : public FakeAudioPlayer {
        public:
            void load(const QString &path) override {
                FakeAudioPlayer::load(path);
                emit startFailed("mpv is not installed. Install it to play music.");
            }
        } player;
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1.mp3"});
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));
        backend.playSelected();
        QVERIFY(!backend.playing());
        QVERIFY(backend.notice().contains("mpv is not installed"));
    }

    void statePersistsFoldersRepeatSelectionAndVolume() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library first = makeLibrary(root, "First", {"a.mp3"});
        const Library second = makeLibrary(root, "Second", {"b.mp3"});
        const QString statePath = state.path() + "/config/state.json";

        {
            FakeAudioPlayer player;
            Backend backend(&player, nullptr, false, statePath);
            backend.addFolder(QUrl::fromLocalFile(first.path));
            backend.addFolder(QUrl::fromLocalFile(second.path));
            backend.toggleRepeat(1);
            backend.setVolume(55);
            backend.selectPlaylist(1);
            backend.setDiscordEnabled(true);
        }
        QVERIFY(QFileInfo::exists(statePath));

        FakeAudioPlayer player;
        Backend restored(&player, nullptr, false, statePath);
        QCOMPARE(restored.playlists().size(), 2);
        QCOMPARE(restored.playlists().at(0).toMap().value("name").toString(), QString("First"));
        QCOMPARE(restored.playlists().at(1).toMap().value("name").toString(), QString("Second"));
        QVERIFY(!restored.playlists().at(0).toMap().value("repeat").toBool());
        QVERIFY(restored.playlists().at(1).toMap().value("repeat").toBool());
        QCOMPARE(restored.selectedPlaylist(), 1);
        QCOMPARE(restored.volume(), 55);
        QCOMPARE(player.volume, 55);
        QVERIFY(restored.discordEnabled());
        QCOMPARE(restored.tracks().size(), 1);
        QCOMPARE(restored.tracks().first().toMap().value("title").toString(), QString("b"));
    }

    void missingFoldersAreFlaggedAndRemovingKeepsFiles() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library gone = makeLibrary(root, "Gone", {"a.mp3"});
        const Library kept = makeLibrary(root, "Kept", {"b.mp3"});
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(gone.path));
        backend.addFolder(QUrl::fromLocalFile(kept.path));

        // Удаление папки из библиотеки никогда не удаляет файлы на диске.
        backend.removePlaylist(1);
        QVERIFY(QDir(kept.path).exists());
        QVERIFY(QFileInfo::exists(kept.path + "/b.mp3"));
        QCOMPARE(backend.playlists().size(), 1);

        QVERIFY(QDir(gone.path).removeRecursively());
        backend.rescan();
        QCOMPARE(backend.playlists().size(), 1);
        QCOMPARE(backend.playlists().first().toMap().value("missing").toBool(), true);
        QVERIFY(backend.tracks().isEmpty());
        backend.playSelected();
        QVERIFY(backend.notice().contains("no playable music"));
        backend.removePlaylist(0);
        QVERIFY(backend.playlists().isEmpty());
        QCOMPARE(backend.selectedPlaylist(), -1);
    }

    void removingThePlayingFolderStopsPlayback() {
        QTemporaryDir state, music;
        QDir root(music.path());
        const Library first = makeLibrary(root, "First", {"a.mp3"});
        const Library second = makeLibrary(root, "Second", {"b.mp3"});
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, state.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(first.path));
        backend.addFolder(QUrl::fromLocalFile(second.path));
        backend.playPlaylist(0);
        QVERIFY(backend.playing());

        // Удаление папки перед играющей не останавливает музыку и
        // сдвигает индекс воспроизведения вместе с ней.
        backend.removePlaylist(1);
        QVERIFY(backend.playing());
        QCOMPARE(backend.playbackPlaylist(), 0);
        backend.playPlaylist(0);
        backend.removePlaylist(0);
        QVERIFY(!backend.playing());
        QVERIFY(!backend.hasTrack());
        QCOMPARE(backend.playbackPlaylist(), -1);
        QVERIFY(backend.playlists().isEmpty());
    }

    // ----- Настоящий движок mpv ------------------------------------------------

    void mpvPlaysAnMp3ToTheEnd() {
        const QString mpv = QStandardPaths::findExecutable("mpv");
        const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
        QVERIFY2(!mpv.isEmpty(), "mpv must be installed for the player and its tests");
        QVERIFY2(!ffmpeg.isEmpty(), "ffmpeg is needed to generate the test tone");

        QTemporaryDir dir;
        const QString file = dir.filePath("tone.mp3");
        QProcess encoder;
        encoder.start(ffmpeg, {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
                               "sine=frequency=440:duration=0.8", "-codec:a", "libmp3lame", "-b:a", "64k",
                               "-metadata", "title=Tone Test", "-metadata", "artist=pcmx", "-y", file});
        QVERIFY(encoder.waitForFinished(15000));
        QCOMPARE(encoder.exitCode(), 0);
        QVERIFY(QFileInfo(file).size() > 1000);

        MpvPlayer player(true); // null-приёмник звука: протокол и декодирование, без динамиков
        QSignalSpy loadedSpy(&player, &AudioPlayer::loaded);
        QSignalSpy finishedSpy(&player, &AudioPlayer::finished);
        QSignalSpy failedSpy(&player, &AudioPlayer::failed);
        QSignalSpy startFailedSpy(&player, &AudioPlayer::startFailed);
        QSignalSpy durationSpy(&player, &AudioPlayer::durationChanged);
        QSignalSpy positionSpy(&player, &AudioPlayer::positionChanged);

        player.start();
        player.load(file);
        player.setPaused(false);
        QTRY_VERIFY_WITH_TIMEOUT(loadedSpy.count() > 0 || failedSpy.count() > 0 || startFailedSpy.count() > 0, 6000);
        QVERIFY2(startFailedSpy.isEmpty(), qPrintable(startFailedSpy.isEmpty() ? QString()
                                                                               : startFailedSpy.first().first().toString()));
        QVERIFY2(failedSpy.isEmpty(), qPrintable(failedSpy.isEmpty() ? QString() : failedSpy.first().first().toString()));
        QVERIFY(loadedSpy.count() > 0);
        QTRY_VERIFY_WITH_TIMEOUT(durationSpy.count() > 0, 3000);
        QVERIFY(durationSpy.last().first().toDouble() > 0.5);
        QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.count() > 0, 6000);
        QVERIFY(positionSpy.count() > 0);
        QVERIFY2(failedSpy.isEmpty(), qPrintable(failedSpy.isEmpty() ? QString() : failedSpy.first().first().toString()));
    }

    // ----- Настоящее окно ------------------------------------------------------

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1 one.mp3", "2 two.mp3"});
        const Library singles = makeLibrary(root, "Singles", {"only.mp3"});

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, dir.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1080, 700);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *folderTitle = item(window->contentItem(), "folderTitle");
        QVERIFY(folderTitle);
        QCOMPARE(folderTitle->property("text").toString(), QString("Album"));
        auto *trackList = item(window->contentItem(), "trackList");
        QVERIFY(trackList);
        QVERIFY(trackList->property("visible").toBool());
        auto *nowPlaying = item(window->contentItem(), "nowPlayingTitle");
        QVERIFY(nowPlaying);
        QCOMPARE(nowPlaying->property("text").toString(), QString("Nothing playing"));
        auto *playButton = item(window->contentItem(), "playButton");
        QVERIFY(playButton);
        QCOMPARE(playButton->property("icon").toString(), QString("play"));
        QVERIFY(playButton->property("enabled").toBool());
        auto *positionBar = item(window->contentItem(), "positionBar");
        QVERIFY(positionBar);
        QVERIFY(!positionBar->property("barEnabled").toBool());

        // Пробел запускает выбранную папку, ставит паузу и продолжает.
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.playing());
        QCOMPARE(backend.currentTrack(), 0);
        QTRY_COMPARE(nowPlaying->property("text").toString(), QString("1 one"));
        QTRY_COMPARE(playButton->property("icon").toString(), QString("pause"));
        QVERIFY(backend.currentArtist().isEmpty());
        QVERIFY(player.loads.last().endsWith("/Album/1 one.mp3"));

        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.paused());
        QTRY_COMPARE(playButton->property("icon").toString(), QString("play"));
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.playing());
        QTRY_COMPARE(playButton->property("icon").toString(), QString("pause"));

        // Длительность и позиция попадают в полосу перемотки и метки времени.
        player.becomeLoaded();
        player.reportDuration(10.5);
        player.reportPosition(2.0);
        auto *positionText = item(window->contentItem(), "positionText");
        QVERIFY(positionText);
        QTRY_COMPARE(positionText->property("text").toString(), QString("0:02"));
        QVERIFY(positionBar->property("barEnabled").toBool());
        QTRY_VERIFY(qAbs(positionBar->property("value").toReal() - 2.0 / 10.5) < 0.01);

        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(player.lastSeek, 7.0);
        QTRY_COMPARE(positionText->property("text").toString(), QString("0:07"));
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(player.lastSeek, 2.0);

        // Завершение второго и последнего трека останавливает без перехода по кругу.
        player.finish();
        QVERIFY(backend.playing());
        QCOMPARE(backend.currentTrack(), 1);
        QTRY_COMPARE(nowPlaying->property("text").toString(), QString("2 two"));
        player.becomeLoaded();
        player.finish();
        QVERIFY(!backend.playing());
        QTRY_COMPARE(playButton->property("icon").toString(), QString("play"));
        QCOMPARE(player.loads.size(), 2);

        // L включает повтор выбранной папки, и рамка строки это показывает.
        auto *repeatButton = item(window->contentItem(), "repeatButton0");
        QVERIFY(repeatButton);
        QVERIFY(!repeatButton->property("toggled").toBool());
        QTest::keyClick(window, 'l');
        // Пересобранная модель плейлистов заменяет делегат, поэтому ищем его заново.
        QTRY_VERIFY(backend.playlists().first().toMap().value("repeat").toBool());
        auto *repeatButtonAfter = item(window->contentItem(), "repeatButton0");
        QVERIFY(repeatButtonAfter);
        QTRY_VERIFY(repeatButtonAfter->property("toggled").toBool());

        // Кнопка повтора у строки включает повтор только этого трека и не
        // запускает его вместо обычного клика по строке.
        auto *trackRepeat = item(window->contentItem(), "trackRepeat0");
        QVERIFY(trackRepeat);
        const int loadsBeforeTrackRepeat = player.loads.size();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          trackRepeat->mapToScene(QPointF(trackRepeat->width() / 2,
                                                         trackRepeat->height() / 2)).toPoint(), 10);
        QTRY_VERIFY(backend.tracks().at(0).toMap().value("repeat").toBool());
        QCOMPARE(player.loads.size(), loadsBeforeTrackRepeat);
        auto *trackRepeatAfter = item(window->contentItem(), "trackRepeat0");
        QVERIFY(trackRepeatAfter);
        QTRY_VERIFY(trackRepeatAfter->property("repeating").toBool());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          trackRepeatAfter->mapToScene(QPointF(trackRepeatAfter->width() / 2,
                                                              trackRepeatAfter->height() / 2)).toPoint(), 10);
        QTRY_VERIFY(!backend.tracks().at(0).toMap().value("repeat").toBool());

        // D включает и выключает Discord Rich Presence с сообщением в окне.
        QVERIFY(!backend.discordEnabled());
        QTest::keyClick(window, 'd');
        QVERIFY(backend.discordEnabled());
        QTRY_VERIFY(backend.notice().contains("Discord"));
        QTest::keyClick(window, 'd');
        QVERIFY(!backend.discordEnabled());

        // Добавляем вторую папку, переходим к ней Ctrl+Down, запускаем Return.
        backend.addFolder(QUrl::fromLocalFile(singles.path));
        QTRY_COMPARE(backend.playlists().size(), 2);
        QTest::keyClick(window, Qt::Key_Down, Qt::ControlModifier);
        QTRY_COMPARE(backend.selectedPlaylist(), 1);
        QTRY_COMPARE(folderTitle->property("text").toString(), QString("Singles"));
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(backend.playing());
        QCOMPARE(backend.playbackPlaylist(), 1);
        QVERIFY(player.loads.last().endsWith("/Singles/only.mp3"));
        QTRY_COMPARE(nowPlaying->property("text").toString(), QString("only"));

        // Окно подсказок открывается на ? и F5, закрывается на Escape.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_F5);
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowFiltersTracks() {
        QTemporaryDir dir, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1 one.mp3", "2 two.mp3"});

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, dir.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1080, 700);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *searchField = item(window->contentItem(), "searchField");
        QVERIFY(searchField);
        auto *trackList = item(window->contentItem(), "trackList");
        QVERIFY(trackList);
        QCOMPARE(trackList->property("count").toInt(), 2);

        // Слэш ставит фокус в поиск, дальше буквы принадлежат полю.
        QTest::keyClick(window, '/');
        QTRY_VERIFY(searchField->property("activeFocus").toBool());
        for (const char letter : QByteArray("two"))
            QTest::keyClick(window, letter);
        QTRY_COMPARE(backend.filter(), QString("two"));
        QTRY_COMPARE(trackList->property("count").toInt(), 1);

        // D в поле не включает Discord, а дописывается к запросу.
        QTest::keyClick(window, 'd');
        QVERIFY(!backend.discordEnabled());
        QCOMPARE(searchField->property("text").toString(), QString("twod"));
        QTest::keyClick(window, Qt::Key_Backspace);
        QCOMPARE(searchField->property("text").toString(), QString("two"));

        // Enter играет первое совпадение и выходит из поля; Esc очищает фильтр.
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(backend.playing());
        QVERIFY(player.loads.last().endsWith("/Album/2 two.mp3"));
        QVERIFY(!searchField->property("activeFocus").toBool());

        // Клик по играющей строке ставит паузу, а не перезапускает трек.
        auto *trackInput = item(window->contentItem(), "trackInput");
        QVERIFY(trackInput);
        const QPoint rowPoint = trackInput->mapToScene(QPointF(100, 28)).toPoint();
        const int loadsAfterReturn = player.loads.size();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, rowPoint, 10);
        QTRY_VERIFY(backend.paused());
        QCOMPARE(player.loads.size(), loadsAfterReturn);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, rowPoint, 10);
        QTRY_VERIFY(backend.playing());
        QCOMPARE(player.loads.size(), loadsAfterReturn);

        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(backend.filter(), QString());
        QTRY_COMPARE(trackList->property("count").toInt(), 2);

        // Пустой результат показывает заглушку со своей кнопкой очистки.
        QTest::keyClick(window, '/');
        QTRY_VERIFY(searchField->property("activeFocus").toBool());
        for (const char letter : QByteArray("zzz"))
            QTest::keyClick(window, letter);
        QTRY_COMPARE(trackList->property("count").toInt(), 0);
        auto *clearSearch = item(window->contentItem(), "clearSearchButton");
        QVERIFY(clearSearch);
        QVERIFY(clearSearch->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(trackList->property("count").toInt(), 2);

        // Смена папки очищает и фильтр, и текст в поле.
        QTest::keyClick(window, '/');
        QTRY_VERIFY(searchField->property("activeFocus").toBool());
        for (const char letter : QByteArray("one"))
            QTest::keyClick(window, letter);
        QTRY_COMPARE(backend.filter(), QString("one"));
        const Library singles = makeLibrary(root, "Singles", {"solo.mp3"});
        backend.addFolder(QUrl::fromLocalFile(singles.path));
        QTest::keyClick(window, Qt::Key_Down, Qt::ControlModifier);
        QTRY_COMPARE(backend.selectedPlaylist(), 1);
        QTRY_COMPARE(backend.filter(), QString());
        QTRY_COMPARE(searchField->property("text").toString(), QString());
        QTRY_COMPARE(trackList->property("count").toInt(), 1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowAddsDroppedFolder() {
        QTemporaryDir dir, music;
        QDir root(music.path());
        const Library first = makeLibrary(root, "First", {"a.mp3"});
        const Library second = makeLibrary(root, "Second", {"b.mp3"});

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, dir.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(first.path));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1080, 700);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QCOMPARE(backend.playlists().size(), 1);

        // Папка из файлового менеджера, брошенная в окно, становится плейлистом.
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(second.path)});
        const QPoint pos(540, 350);
        QDragEnterEvent enter(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &enter);
        QDropEvent drop(QPointF(pos), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &drop);
        QTRY_COMPARE(backend.playlists().size(), 2);
        QCOMPARE(backend.playlists().at(1).toMap().value("name").toString(), QString("Second"));
        QVERIFY(backend.notice().isEmpty());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowReordersTracksByDragging() {
        QTemporaryDir dir, music;
        QDir root(music.path());
        const Library album = makeLibrary(root, "Album", {"1.mp3", "2.mp3", "3.mp3"});

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeAudioPlayer player;
        Backend backend(&player, nullptr, false, dir.path() + "/state.json");
        backend.addFolder(QUrl::fromLocalFile(album.path));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(900, 600);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *trackList = item(window->contentItem(), "trackList");
        QVERIFY(trackList);
        QTRY_VERIFY(trackList->height() >= 3 * trackList->property("rowHeight").toReal());
        const qreal rowHeight = trackList->property("rowHeight").toReal();
        auto rowPoint = [&](int row) {
            return trackList->mapToScene(QPointF(trackList->width() / 2, row * rowHeight + rowHeight / 2)).toPoint();
        };
        auto dragRow = [&](int from, int to) {
            const QPoint start = rowPoint(from);
            const QPoint finish = rowPoint(to);
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start, 10);
            QTest::mouseMove(window, QPoint(start.x(), start.y() + 12), 10);
            QTest::mouseMove(window, finish, 10);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, finish, 10);
        };

        dragRow(0, 2);
        QTRY_COMPARE(backend.tracks().size(), 3);
        QTRY_COMPARE(backend.tracks().at(0).toMap().value("title").toString(), QString("2"));
        QCOMPARE(backend.tracks().at(1).toMap().value("title").toString(), QString("3"));
        QCOMPARE(backend.tracks().at(2).toMap().value("title").toString(), QString("1"));

        dragRow(2, 0);
        QTRY_COMPARE(backend.tracks().at(0).toMap().value("title").toString(), QString("1"));
        QCOMPARE(backend.tracks().at(1).toMap().value("title").toString(), QString("2"));
        QCOMPARE(backend.tracks().at(2).toMap().value("title").toString(), QString("3"));

        // Обычный клик по строке по-прежнему запускает трек.
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, rowPoint(1), 10);
        QCOMPARE(backend.currentTitle(), QString("2"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(PcmxTests)
#include "pcmx_tests.moc"
