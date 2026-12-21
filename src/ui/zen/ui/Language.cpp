// SPDX-License-Identifier: GPL-3.0-or-later
// Translations in Qt's .ts format are read directly at runtime. The build needs no lrelease, and the
// files stay editable with Qt Linguist and Weblate.
#include <zen/ui/Language.h>

#include <zen/plugins/Host.h>

#include <zen/core/Translate.h>
#include <zen/ui/Translate.h>

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QLibraryInfo>
#include <QLocale>
#include <QSet>
#include <QTranslator>
#include <QXmlStreamReader>

#include <cstring>

namespace zen::ui {

namespace {

class TsTranslator final : public QTranslator {
public:
    bool loadTs(const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return false;
        }
        QXmlStreamReader xml(&file);
        QString context;
        QString source;
        QString comment;
        QString translation;
        bool unfinished = false;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement()) {
                const auto name = xml.name();
                if (name == QLatin1String("name")) {
                    context = xml.readElementText();
                } else if (name == QLatin1String("source")) {
                    source = xml.readElementText();
                } else if (name == QLatin1String("comment")) {
                    comment = xml.readElementText(); // disambiguation
                } else if (name == QLatin1String("translation")) {
                    unfinished = xml.attributes().value(QLatin1String("type")) == QLatin1String("unfinished") ||
                                 xml.attributes().value(QLatin1String("type")) == QLatin1String("vanished") ||
                                 xml.attributes().value(QLatin1String("type")) == QLatin1String("obsolete");
                    translation = xml.readElementText();
                }
            } else if (xml.isEndElement() && xml.name() == QLatin1String("message")) {
                if (!unfinished && !translation.isEmpty()) {
                    m_messages.insert(context + QChar(0) + source + QChar(0) + comment, translation);
                }
                source.clear();
                comment.clear();
                translation.clear();
                unfinished = false;
            }
        }
        return !xml.hasError();
    }

    QString translate(const char* context, const char* sourceText, const char* disambiguation,
                      int /*n*/) const override {
        const QString key = QString::fromUtf8(context) + QChar(0) + QString::fromUtf8(sourceText) + QChar(0);
        if (disambiguation && *disambiguation) {
            const auto it = m_messages.constFind(key + QString::fromUtf8(disambiguation));
            if (it != m_messages.cend()) {
                return it.value();
            }
        }
        const auto it = m_messages.constFind(key);
        if (it != m_messages.cend()) {
            return it.value();
        }
        // ZEN_TR_MISSING=1: report untranslated texts once (to maintain the .ts files)
        static const bool report = qEnvironmentVariableIntValue("ZEN_TR_MISSING") != 0;
        if (report && std::strcmp(context, kTrContext) == 0 && *sourceText != '\0' && m_missing.size() < 10000 && !m_missing.contains(key)) {
            m_missing.insert(key);
            qWarning("Missing translation: %s", sourceText);
        }
        return {};
    }
    [[nodiscard]] bool isEmpty() const override { return m_messages.isEmpty(); }
    [[nodiscard]] int count() const { return int(m_messages.size()); }

private:
    QHash<QString, QString> m_messages;
    mutable QSet<QString> m_missing;
};

} // namespace

QStringList availableLanguages() { return {QStringLiteral("en"), QStringLiteral("de")}; }

QString systemLanguage() {
    const QString code = QLocale::languageToCode(QLocale::system().language());
    return availableLanguages().contains(code) ? code : QStringLiteral("en");
}

namespace {
QString g_language = QStringLiteral("en");
}

QString currentLanguage() { return g_language; }

namespace {
/// Plugins ask for the language too (zen_language, zen_tr).
void setLanguage(const QString& code) {
    g_language = code;
    plugins::host::setLanguage(code);
}
} // namespace

int installLanguage(const QString& code) {
    static QList<QTranslator*> installed; // Zenolith translation and Qt's own texts
    setLanguage(QStringLiteral("en"));
    for (QTranslator* t : std::as_const(installed)) {
        QCoreApplication::removeTranslator(t);
        delete t;
    }
    installed.clear();
    core::setTranslator([](const char* text) { return tx(text).toStdString(); });
    if (code == QLatin1String("en") || !availableLanguages().contains(code)) {
        return 0; // English is the source language
    }
    auto* translator = new TsTranslator;
    if (!translator->loadTs(QStringLiteral(":/i18n/zenolith_%1.ts").arg(code))) {
        delete translator;
        return 0;
    }
    QCoreApplication::installTranslator(translator);
    installed.append(translator);
    // Qt's own texts (file dialog, prompts) in the same language, if installed or bundled
    auto* qtBase = new QTranslator;
    const QString qtName = QStringLiteral("qtbase_") + code;
    if (qtBase->load(qtName, QLibraryInfo::path(QLibraryInfo::TranslationsPath)) ||
        qtBase->load(qtName, QCoreApplication::applicationDirPath() + QStringLiteral("/../share/qt6/translations"))) {
        QCoreApplication::installTranslator(qtBase);
        installed.append(qtBase);
    } else {
        delete qtBase;
    }
    setLanguage(code);
    return translator->count();
}

} // namespace zen::ui
