#pragma once
#include <QString>

namespace ms {
enum class UiLanguage { Chinese, English };
UiLanguage uiLanguage();
void setUiLanguage(UiLanguage language);
QString localized(const char *chinese, const char *english);
// Looks up a complete application-owned caption in either language.
QString translatedCaption(const QString &caption);
}
