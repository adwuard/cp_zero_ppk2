/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace i18n {

enum class Language {
    English,
    Chinese,
};

// Detects the system locale (LC_ALL > LC_MESSAGES > LANG, then locale files)
// and selects Chinese for zh* locales, English otherwise.
void init_from_system();
void set_language(Language language);
Language language();
bool is_chinese();

// Picks the text for the active language.
inline const char* tr(const char* zh, const char* en) {
    return is_chinese() ? zh : en;
}

} // namespace i18n
