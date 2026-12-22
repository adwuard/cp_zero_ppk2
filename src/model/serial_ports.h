/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <vector>

namespace model {

struct SerialPort {
    std::string device;
    std::string label;
    // Compact token for the status bar; multi-channel adapters use e.g. "CH1 ttyACM0".
    std::string short_label;
    std::string detail;
    std::string vendor_id;
    std::string product_id;
    std::string product;
    std::string manufacturer;
    std::string serial;
};

std::vector<SerialPort> list_serial_ports();

} // namespace model
