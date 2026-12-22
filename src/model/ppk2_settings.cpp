/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "ppk2_settings.h"

#include "json.h"
#include "ppk2_protocol.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace model {
namespace {

std::string ppk2_config_dir() {
    if (const char* override_dir = std::getenv("FW_PPK2_CONFIG_DIR")) {
        if (override_dir[0] != '\0') {
            return override_dir;
        }
    }
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME")) {
        if (xdg[0] != '\0') {
            return std::string(xdg) + "/ppk2-profiler";
        }
    }
    if (const char* home = std::getenv("HOME")) {
        if (home[0] != '\0') {
            return std::string(home) + "/.config/ppk2-profiler";
        }
    }
    return "ppk2-profiler";
}

} // namespace

std::string ppk2_settings_path() {
    return ppk2_config_dir() + "/ppk2.json";
}

bool load_ppk2_settings(Ppk2Settings& out, std::string& error) {
    out = Ppk2Settings{};
    error.clear();
    const std::string path = ppk2_settings_path();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return true;
    }

    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) {
        error = "cannot open ppk2 settings file";
        return false;
    }
    std::string text;
    char buffer[512];
    while (true) {
        const std::size_t n = std::fread(buffer, 1, sizeof(buffer), file);
        if (n > 0) {
            text.append(buffer, n);
        }
        if (n < sizeof(buffer)) {
            break;
        }
    }
    std::fclose(file);

    json::Value root;
    std::string parse_error;
    if (!json::parse(text, root, &parse_error) || !root.is_object()) {
        error = "invalid ppk2 settings file";
        return false;
    }
    out.vdd_mv = std::clamp(static_cast<int>(root.get_int("vdd_mv", 3300)), 800, 5000);
    out.rate_index = std::clamp(static_cast<int>(root.get_int("rate_index", kPpk2DefaultRateIndex)),
                                0,
                                static_cast<int>(kPpk2SampleRates.size()) - 1);
    if (const auto* dark = root.find("dark_mode")) {
        if (dark->is_bool()) {
            out.dark_mode = dark->boolean() ? 1 : 0;
        }
        else if (dark->is_number()) {
            out.dark_mode = dark->integer() != 0 ? 1 : 0;
        }
    }
    if (const auto* language = root.find("language")) {
        if (language->is_string()) {
            const std::string value = language->string();
            if (value == "zh" || value == "zh-CN" || value == "chinese") {
                out.language = 1;
            }
            else if (value == "en" || value == "english") {
                out.language = 0;
            }
        }
        else if (language->is_number()) {
            out.language = language->integer() != 0 ? 1 : 0;
        }
    }
    if (const auto* auto_connect = root.find("auto_connect")) {
        if (auto_connect->is_bool()) {
            out.auto_connect = auto_connect->boolean() ? 1 : 0;
        }
        else if (auto_connect->is_number()) {
            out.auto_connect = auto_connect->integer() != 0 ? 1 : 0;
        }
    }
    return true;
}

bool save_ppk2_settings(const Ppk2Settings& settings, std::string& error) {
    error.clear();
    const std::string dir = ppk2_config_dir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        error = "cannot create config directory";
        return false;
    }
    const std::string path = ppk2_settings_path();
    const std::string tmp = path + ".tmp";
    const char* language = settings.language < 0 ? "system"
                                                  : (settings.language != 0 ? "zh" : "en");
    const char* dark_mode = settings.dark_mode < 0 ? "null"
                                                   : (settings.dark_mode != 0 ? "true" : "false");
    const std::string body = "{\n  \"version\": 1,\n  \"vdd_mv\": " +
                             std::to_string(std::clamp(settings.vdd_mv, 800, 5000)) +
                             ",\n  \"rate_index\": " +
                             std::to_string(std::clamp(settings.rate_index,
                                                       0,
                                                       static_cast<int>(kPpk2SampleRates.size()) - 1)) +
                             ",\n  \"dark_mode\": " + dark_mode +
                             ",\n  \"language\": \"" + language + "\"" +
                             ",\n  \"auto_connect\": " +
                             (settings.auto_connect != 0 ? "true" : "false") +
                             "\n}\n";

    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        error = "cannot write ppk2 settings file";
        return false;
    }
    std::size_t written = 0;
    while (written < body.size()) {
        const ssize_t n = ::write(fd, body.data() + written, body.size() - written);
        if (n <= 0) {
            ::close(fd);
            ::unlink(tmp.c_str());
            error = "cannot write ppk2 settings file";
            return false;
        }
        written += static_cast<std::size_t>(n);
    }
    ::fsync(fd);
    ::fchmod(fd, 0600);
    ::close(fd);
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        ::unlink(tmp.c_str());
        error = "cannot replace ppk2 settings file";
        return false;
    }
    return true;
}

} // namespace model
