// Localization. Source strings are Russian; tr() maps them to the active UI language.
// Adding a language = adding one dictionary in i18n.cpp.
#pragma once

#include <string>
#include <utility>
#include <vector>

enum class Lang { System, Russian, English };

// Sets active language; Lang::System uses GetUserDefaultUILanguage.
void set_language(Lang lang);
Lang language_choice();
// Effective language after resolving Lang::System.
Lang active_language();

// Returns the localized string for a Russian source string; falls back to the key itself.
const char* tr(const char* ru_key);

const std::vector<std::pair<Lang, const char*>>& language_list();
