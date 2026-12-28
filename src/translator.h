// Copyright (c) 2026 Greg
#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonValue>
#include <QLocale>
#include <QReadWriteLock>
#include <QTimer>
#include <QTranslator>

// Следит за языком интерфейса: по умолчанию берёт системную локаль, а в
// тестах — файл с кодом языка. Каталоги — плоские JSON-объекты от английского
// исходного текста к переводу, по одному на код языка (i18n/en.json,
// i18n/ru.json), поэтому в QML остаётся обычный qsTr("Save"), а в C++ —
// tr("Save"). Строка со счётчиком qsTr("%n clips", "", count) отображается в
// объект форм множественного числа по категориям CLDR
// ({"one": "%n klip", "other": "%n klip"}).
class Translator : public QTranslator {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY changed)

public:
    explicit Translator(const QString &languageFile = {}, const QString &catalogDirectory = ":/i18n",
                        QObject *parent = nullptr);
    ~Translator() override;

    QString language() const;
    bool isEmpty() const override;
    QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
                      int n = -1) const override;

    static QString readLanguage(const QString &path);
    static QString pluralCategory(const QString &language, long long count);
    static QLocale formatLocale(const QString &language);

signals:
    void changed();

private:
    void reload();

    QString m_languageFile;
    QString m_catalogDirectory;
    // Перевод и язык, из каталога которого он взят, чтобы строка со счётчиком,
    // откатившаяся на английский, использовала английские правила множественного числа.
    struct Entry {
        QJsonValue value;
        QString language;
    };

    // translate() также вызывается из рабочих потоков (фоновые ошибки приложения),
    // а смена языка заменяет каталог в потоке GUI.
    mutable QReadWriteLock m_lock;
    QString m_language;
    QHash<QString, Entry> m_strings;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
