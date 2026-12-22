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
};

std::string ppk2_settings_path();
bool load_ppk2_settings(Ppk2Settings& out, std::string& error);
bool save_ppk2_settings(const Ppk2Settings& settings, std::string& error);

} // namespace model
