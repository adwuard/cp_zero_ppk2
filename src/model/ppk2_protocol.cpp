/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "ppk2_protocol.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace model {
namespace {

constexpr uint32_t kMaskAdc = (1U << 14) - 1U;
constexpr uint32_t kMaskRange = 0x07U;
constexpr uint32_t kMaskCounter = 0x3FU;
constexpr uint32_t kMaskLogic = 0xFFU;
constexpr double kAdcMultiplier = 1.8 / 163840.0;
constexpr int kMaxCounter = 63;

std::string trim(std::string text) {
    auto is_pad = [](unsigned char c) { return c <= 0x20 || c == 0x7F; };
    while (!text.empty() && is_pad(static_cast<unsigned char>(text.back()))) {
        text.pop_back();
    }
    std::size_t start = 0;
    while (start < text.size() && is_pad(static_cast<unsigned char>(text[start]))) {
        ++start;
    }
    return text.substr(start);
}

std::string lower(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

bool parse_double(const std::string& text, double& out) {
    if (text.empty()) {
        return false;
    }
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || !std::isfinite(value)) {
        return false;
    }
    while (*end != '\0') {
        const unsigned char c = static_cast<unsigned char>(*end);
        if (c == ' ' || c == '\t' || std::isalpha(c)) {
            ++end;
            continue;
        }
        return false;
    }
    out = value;
    return true;
}

std::uint32_t read_u32_le(const uint8_t* bytes) {
    return static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8U) |
           (static_cast<uint32_t>(bytes[2]) << 16U) | (static_cast<uint32_t>(bytes[3]) << 24U);
}

bool apply_modifier(Ppk2Modifiers& modifiers,
                    const std::string& key,
                    double value,
                    bool& recognized) {
    struct Group {
        const char* prefix;
        std::array<double, kPpk2RangeCount>* target;
    };
    const Group groups[] = {
        {"r", &modifiers.r},   {"gs", &modifiers.gs}, {"gi", &modifiers.gi},
        {"o", &modifiers.o},   {"s", &modifiers.s},   {"i", &modifiers.i},
        {"ug", &modifiers.ug},
    };
    for (const auto& group : groups) {
        const std::string prefix(group.prefix);
        if (key.size() == prefix.size() + 1 && key.rfind(prefix, 0) == 0 &&
            key.back() >= '0' && key.back() <= '4') {
            const int index = key.back() - '0';
            (*group.target)[static_cast<std::size_t>(index)] = value;
            recognized = true;
            return true;
        }
    }
    return false;
}

} // namespace

bool parse_ppk2_metadata(const std::string& text, Ppk2Metadata& out, std::string& error) {
    out = Ppk2Metadata{};
    error.clear();

    std::string body = text;
    std::size_t end_pos = body.find("END");
    const auto end_lower = body.find("end");
    if (end_pos == std::string::npos ||
        (end_lower != std::string::npos && end_lower < end_pos)) {
        end_pos = end_lower;
    }
    if (end_pos != std::string::npos) {
        body = body.substr(0, end_pos);
    }
    bool saw_any = false;
    bool saw_vdd = false;
    std::size_t start = 0;
    while (start <= body.size()) {
        auto line_end = body.find('\n', start);
        if (line_end == std::string::npos) {
            line_end = body.size();
        }
        const std::string line = trim(body.substr(start, line_end - start));
        start = line_end + 1;
        if (line.empty()) {
            continue;
        }
        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        const std::string key = lower(trim(line.substr(0, colon)));
        const std::string value = trim(line.substr(colon + 1));
        if (key.empty()) {
            continue;
        }
        if (key == "hw") {
            out.hw = value;
            saw_any = true;
            continue;
        }
        double number = 0.0;
        if (!parse_double(value, number)) {
            continue;
        }
        if (key == "vdd") {
            out.vdd_mv = static_cast<int>(std::lround(number));
            saw_vdd = true;
            saw_any = true;
            continue;
        }
        if (key == "mode") {
            out.mode = static_cast<int>(std::lround(number));
            saw_any = true;
            continue;
        }
        bool recognized = false;
        if (apply_modifier(out.modifiers, key, number, recognized)) {
            saw_any = true;
        }
    }

    if (!saw_any) {
        error = "无法解析 PPK2 元数据";
        return false;
    }
    if (!saw_vdd) {
        out.vdd_mv = 5000;
    }
    if (out.vdd_mv < 800 || out.vdd_mv > 5000) {
        out.vdd_mv = 5000;
    }
    if (out.mode != 1 && out.mode != 2) {
        out.mode = 2;
    }
    return true;
}

bool is_ppk2_port(const SerialPort& port) {
    if (const char* override_port = std::getenv("FW_PPK2_PORT")) {
        if (override_port[0] != '\0' && port.device == override_port) {
            return true;
        }
    }
    const std::string vendor = lower(port.vendor_id);
    const std::string product = lower(port.product_id);
    if (vendor == "1915" &&
        (product == "520f" || product == "521f" || product == "c00a")) {
        return true;
    }
    const std::string haystack = lower(port.label + " " + port.detail + " " + port.product + " " +
                                       port.device);
    return haystack.find("ppk2") != std::string::npos ||
           haystack.find("power profiler") != std::string::npos;
}

Ppk2Decoder::Ppk2Decoder() = default;

void Ppk2Decoder::reset_stream() {
    remainder_len_ = 0;
    reset_decoding();
}

void Ppk2Decoder::reset_decoding() {
    expected_counter_ = -1;
    dropped_samples_ = 0;
    has_rolling_ = false;
    rolling_avg_ = 0.0;
    rolling_avg4_ = 0.0;
    prev_range_ = -1;
    after_spike_ = 0;
    consecutive_range_sample_ = 0;
}

double Ppk2Decoder::convert_sample(int range, double adc_value) {
    const auto index = static_cast<std::size_t>(range);
    const double r = modifiers_.r[index];
    const double result_without_gain =
        (adc_value - modifiers_.o[index]) * (kAdcMultiplier / (r == 0.0 ? 1.0 : r));
    double adc = modifiers_.ug[index] *
                 (result_without_gain *
                      (modifiers_.gs[index] * result_without_gain + modifiers_.gi[index]) +
                  (modifiers_.s[index] * (static_cast<double>(vdd_mv_) / 1000.0) +
                   modifiers_.i[index]));

    const double prev_avg4 = rolling_avg4_;
    const double prev_avg = rolling_avg_;
    if (!has_rolling_) {
        rolling_avg_ = adc;
        rolling_avg4_ = adc;
        has_rolling_ = true;
    }
    else {
        constexpr double kAlpha = 0.18;
        constexpr double kAlpha5 = 0.06;
        rolling_avg_ = kAlpha * adc + (1.0 - kAlpha) * rolling_avg_;
        rolling_avg4_ = kAlpha5 * adc + (1.0 - kAlpha5) * rolling_avg4_;
    }

    if (prev_range_ < 0) {
        prev_range_ = range;
    }
    if (prev_range_ != range || after_spike_ > 0) {
        if (prev_range_ != range) {
            consecutive_range_sample_ = 0;
            after_spike_ = 3;
        }
        else {
            ++consecutive_range_sample_;
        }
        if (range == 4) {
            if (consecutive_range_sample_ < 2) {
                rolling_avg4_ = prev_avg4;
                rolling_avg_ = prev_avg;
            }
            adc = rolling_avg4_;
        }
        else {
            adc = rolling_avg_;
        }
        --after_spike_;
    }
    prev_range_ = range;
    return adc;
}

void Ppk2Decoder::push(const uint8_t* data, size_t length, std::vector<Ppk2Sample>& out) {
    if (!data || length == 0) {
        return;
    }
    out.reserve(out.size() + length / 4 + 2);

    const auto decode_word = [&](const uint8_t* bytes) {
        const uint32_t raw = read_u32_le(bytes);
        const int range = std::min(static_cast<int>((raw >> 14U) & kMaskRange), 4);
        const int counter = static_cast<int>((raw >> 18U) & kMaskCounter);
        const double adc_result = static_cast<double>((raw & kMaskAdc) << 2U);
        const uint8_t logic = static_cast<uint8_t>((raw >> 24U) & kMaskLogic);
        const double ua = convert_sample(range, adc_result) * 1e6;
        if (expected_counter_ < 0) {
            expected_counter_ = counter;
        }
        else {
            const int missing = (counter - expected_counter_ + 64) & kMaxCounter;
            if (missing > 0) {
                dropped_samples_ += static_cast<uint64_t>(missing);
                for (int i = 0; i < missing; ++i) {
                    out.push_back(Ppk2Sample{0.0f, logic, false});
                }
            }
        }
        expected_counter_ = (counter + 1) & kMaxCounter;
        const float current = static_cast<float>(std::max(0.0, ua < 0.2 ? 0.0 : ua));
        out.push_back(Ppk2Sample{current, logic, true});
    };

    size_t offset = 0;
    if (remainder_len_ > 0) {
        while (remainder_len_ < 4 && offset < length) {
            remainder_[remainder_len_++] = data[offset++];
        }
        if (remainder_len_ == 4) {
            remainder_len_ = 0;
            decode_word(remainder_);
        }
    }
    while (offset + 4 <= length) {
        decode_word(data + offset);
        offset += 4;
    }
    while (offset < length) {
        remainder_[remainder_len_++] = data[offset++];
    }
}

std::string ppk2_rate_label(int rate_hz) {
    if (rate_hz >= 1000) {
        if (rate_hz % 1000 == 0) {
            return std::to_string(rate_hz / 1000) + "kS/s";
        }
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%.1fkS/s", static_cast<double>(rate_hz) / 1000.0);
        return buf;
    }
    return std::to_string(rate_hz) + "S/s";
}

} // namespace model
