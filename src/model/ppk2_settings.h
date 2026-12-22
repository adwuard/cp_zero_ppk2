/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>

namespace model {

struct Ppk2Settings {
    int vdd_mv{3300};
    int rate_index{2};
    int dark_mode{-1};     // -1 = unset, 0 = light, 1 = dark
    int language{-1};      // -1 = follow system, 0 = English, 1 = Chinese
    int auto_connect{1};   // 1 = on, 0 = off
};

std::string ppk2_settings_path();
bool load_ppk2_settings(Ppk2Settings& out, std::string& error);
bool save_ppk2_settings(const Ppk2Settings& settings, std::string& error);

} // namespace model
