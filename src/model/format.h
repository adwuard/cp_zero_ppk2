/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

#include "i18n.h"

namespace model {

inline std::string format_bytes(int64_t bytes) {
    if (bytes <= 0) {
        return "-";
    }
    const double b = static_cast<double>(bytes);
    char buffer[32];
    if (bytes >= 1024LL * 1024LL * 1024LL) {
        std::snprintf(buffer, sizeof(buffer), "%.1f GB", b / (1024.0 * 1024.0 * 1024.0));
    }
    else if (bytes >= 1024LL * 1024LL) {
        std::snprintf(buffer, sizeof(buffer), "%.1f MB", b / (1024.0 * 1024.0));
    }
    else if (bytes >= 1024LL) {
        std::snprintf(buffer, sizeof(buffer), "%.0f KB", b / 1024.0);
    }
    else {
        std::snprintf(buffer, sizeof(buffer), "%lld B", static_cast<long long>(bytes));
    }
    return buffer;
}

inline std::string format_mb(int64_t bytes) {
    if (bytes <= 0) {
        return "-";
    }
    const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    char buffer[32];
    if (mb == static_cast<double>(static_cast<int64_t>(mb))) {
        std::snprintf(buffer, sizeof(buffer), "%lld MB", static_cast<long long>(mb));
    }
    else {
        std::snprintf(buffer, sizeof(buffer), "%.1f MB", mb);
    }
    return buffer;
}

inline std::string format_count(int64_t count) {
    char buffer[32];
    if (count >= 1000000LL) {
        std::snprintf(buffer, sizeof(buffer), "%.1fM", static_cast<double>(count) / 1000000.0);
    }
    else if (count >= 10000LL) {
        std::snprintf(buffer, sizeof(buffer), "%.0fk", static_cast<double>(count) / 1000.0);
    }
    else if (count >= 1000LL) {
        std::snprintf(buffer, sizeof(buffer), "%.1fk", static_cast<double>(count) / 1000.0);
    }
    else {
        std::snprintf(buffer, sizeof(buffer), "%lld", static_cast<long long>(count));
    }
    return buffer;
}

inline std::string short_sha(const std::string& sha) {
    if (sha.size() <= 10) {
        return sha;
    }
    return sha.substr(0, 10) + "…";
}

inline std::string format_date_short(const std::string& iso) {
    if (iso.size() >= 10) {
        return iso.substr(0, 10);
    }
    return iso;
}

// "boardId|显示名|platformId" -> 显示名
inline std::string target_display_name(const std::string& target) {
    if (target.empty()) {
        return i18n::tr("通用固件", "Generic firmware");
    }
    const auto first = target.find('|');
    if (first == std::string::npos) {
        return target;
    }
    const auto second = target.find('|', first + 1);
    std::string name = target.substr(first + 1, second == std::string::npos
                                                      ? std::string::npos
                                                      : second - first - 1);
    if (name.empty()) {
        return target.substr(0, first);
    }
    return name;
}

// "boardId|显示名|platformId" -> platformId
inline std::string target_platform_id(const std::string& target) {
    const auto first = target.find('|');
    if (first == std::string::npos) {
        return {};
    }
    const auto second = target.find('|', first + 1);
    if (second == std::string::npos) {
        return {};
    }
    return target.substr(second + 1);
}

} // namespace model
