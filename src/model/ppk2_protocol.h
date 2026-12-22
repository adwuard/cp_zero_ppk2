/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "serial_ports.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace model {

constexpr int kPpk2Baud = 115200;
constexpr uint32_t kPpk2HwSampleRate = 100000;
constexpr int kPpk2RangeCount = 5;
constexpr std::array<int, 5> kPpk2SampleRates = {100000, 10000, 1000, 100, 10};
constexpr int kPpk2DefaultRateIndex = 2;

enum class Ppk2Command : uint8_t {
    AverageStart = 0x06,
    AverageStop = 0x07,
    DeviceRunningSet = 0x0c,
    RegulatorSet = 0x0d,
    SetPowerMode = 0x11,
    SpikeFilteringOn = 0x15,
    SpikeFilteringOff = 0x16,
    GetMetadata = 0x19,
    Reset = 0x20,
    SetUserGains = 0x25,
};

struct Ppk2Modifiers {
    std::array<double, kPpk2RangeCount> r{1031.64, 101.65, 10.15, 0.94, 0.043};
    std::array<double, kPpk2RangeCount> gs{1, 1, 1, 1, 1};
    std::array<double, kPpk2RangeCount> gi{1, 1, 1, 1, 1};
    std::array<double, kPpk2RangeCount> o{0, 0, 0, 0, 0};
    std::array<double, kPpk2RangeCount> s{0, 0, 0, 0, 0};
    std::array<double, kPpk2RangeCount> i{0, 0, 0, 0, 0};
    std::array<double, kPpk2RangeCount> ug{1, 1, 1, 1, 1};
};

struct Ppk2Metadata {
    int vdd_mv{5000};
    int mode{2}; // 2 = source meter (SMU), 1 = ampere meter
    std::string hw;
    Ppk2Modifiers modifiers;
};

struct Ppk2Sample {
    float current_ua{0.0f};
    uint8_t logic{0};
    bool valid{false};
};

struct Ppk2Point {
    float current_ua{0.0f};
    uint8_t logic{0};
};

struct Ppk2Stats {
    uint64_t samples{0};
    uint64_t valid_samples{0};
    double min_ua{0.0};
    double max_ua{0.0};
    double avg_ua{0.0};
    double charge_uah{0.0};
    double duration_s{0.0};
    bool has_data{false};
};

inline bool ppk2_point_valid(const Ppk2Point& point) {
    return point.current_ua == point.current_ua; // NaN marks a dropped sample slot
}

constexpr float kPpk2InvalidSample = std::numeric_limits<float>::quiet_NaN();

inline Ppk2Point ppk2_invalid_point(uint8_t logic = 0) {
    return Ppk2Point{kPpk2InvalidSample, logic};
}

bool parse_ppk2_metadata(const std::string& text, Ppk2Metadata& out, std::string& error);
bool is_ppk2_port(const SerialPort& port);

class Ppk2Decoder {
public:
    Ppk2Decoder();

    void set_modifiers(const Ppk2Modifiers& modifiers) { modifiers_ = modifiers; }
    void set_vdd_mv(int vdd_mv) { vdd_mv_ = vdd_mv; }
    // Fresh session: discard any partial word so the next byte starts a word.
    void reset_stream();
    // Same stream kept running (rate/mode change, pause/resume): keep partial-word
    // alignment, only reset per-sample decoding state.
    void reset_decoding();

    // Consumes raw measurement bytes and appends decoded samples (with gap markers).
    void push(const uint8_t* data, size_t length, std::vector<Ppk2Sample>& out);

    uint64_t dropped_samples() const { return dropped_samples_; }

private:
    double convert_sample(int range, double adc_value);

    Ppk2Modifiers modifiers_;
    int vdd_mv_{5000};

    uint8_t remainder_[4]{};
    size_t remainder_len_{0};

    int expected_counter_{-1};
    uint64_t dropped_samples_{0};

    bool has_rolling_{false};
    double rolling_avg_{0.0};
    double rolling_avg4_{0.0};
    int prev_range_{-1};
    int after_spike_{0};
    int consecutive_range_sample_{0};
};

std::string ppk2_rate_label(int rate_hz);

} // namespace model
