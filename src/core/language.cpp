#include "language.h"
#include <QCoreApplication>
#include <QEvent>
#include <QHash>
#include <QReadWriteLock>
#include <atomic>

namespace {
std::atomic<ms::UiLanguage> language{ms::UiLanguage::Chinese};
struct Captions {
    QReadWriteLock lock;
    QHash<QString, QString> english;
    QHash<QString, QString> chinese;
};
Captions &captions() {
    static Captions table;
    return table;
}
}

ms::UiLanguage ms::uiLanguage() { return language.load(std::memory_order_relaxed); }

void ms::setUiLanguage(UiLanguage next) {
    if (language.exchange(next) == next) return;
    if (auto *app = QCoreApplication::instance()) {
        QEvent event(QEvent::LanguageChange);
        QCoreApplication::sendEvent(app, &event);
    }
}

QString ms::localized(const char *chinese, const char *english) {
    const auto source = QString::fromUtf8(chinese);
    const auto target = QString::fromUtf8(english);
    auto &table = captions();
    {
        QReadLocker read(&table.lock);
        if (table.english.contains(source))
            return uiLanguage() == UiLanguage::English ? target : source;
    }
    QWriteLocker write(&table.lock);
    table.english.insert(source, target);
    table.chinese.insert(target, source);
    return uiLanguage() == UiLanguage::English ? target : source;
}

QString ms::translatedCaption(const QString &caption) {
    if (caption.isEmpty()) return caption;
    auto &table = captions();
    QReadLocker read(&table.lock);
    const auto &lookup = uiLanguage() == UiLanguage::English ? table.english : table.chinese;
    return lookup.value(caption, caption);
}
