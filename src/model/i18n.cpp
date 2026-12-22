/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "i18n.h"

#include <atomic>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <string>

namespace i18n {
namespace {

std::atomic<int> g_language{static_cast<int>(Language::English)};

std::string env_value(const char* name) {
    const char* value = std::getenv(name);
    return (value && value[0] != '\0') ? std::string(value) : std::string();
}

std::string trim(const std::string& text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::string locale_file_value(const char* path) {
    std::ifstream in(path);
    if (!in) {
        return {};
    }
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.rfind("LANG=", 0) != 0) {
            continue;
        }
        std::string value = trim(line.substr(5));
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
            value.back() == value.front()) {
            value = value.substr(1, value.size() - 2);
        }
        return value;
    }
    return {};
}

std::string system_locale() {
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const std::string value = env_value(name);
        if (!value.empty()) {
            return value;
        }
    }
    // systemd services usually start without locale environment variables.
    std::string value = locale_file_value("/etc/locale.conf");
    if (value.empty()) {
        value = locale_file_value("/etc/default/locale");
    }
    return value;
}

bool locale_is_chinese(const std::string& locale) {
    return locale.size() >= 2 && std::tolower(static_cast<unsigned char>(locale[0])) == 'z' &&
           std::tolower(static_cast<unsigned char>(locale[1])) == 'h';
}

} // namespace

void init_from_system() {
    const std::string locale = system_locale();
    set_language(locale_is_chinese(locale) ? Language::Chinese : Language::English);
}

void set_language(Language language) {
    g_language.store(static_cast<int>(language), std::memory_order_relaxed);
}

Language language() {
    return static_cast<Language>(g_language.load(std::memory_order_relaxed));
}

bool is_chinese() {
    return language() == Language::Chinese;
}

} // namespace i18n
