/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "ppk2_protocol.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace model {

struct Ppk2StorageInfo {
    bool present{false};
    bool writable{false};
    std::string mount_point;
    std::string log_dir;
    std::string label;
    uint64_t free_bytes{0};
    uint64_t total_bytes{0};
    std::string error;

    bool available() const { return present && writable; }
};

struct Ppk2LogHeader {
    int sample_rate_hz{1000};
    int vdd_mv{3300};
    int mode{2};
    uint64_t sample_count{0};
    uint64_t start_unix_ms{0};
    uint64_t data_offset{56};
};

struct Ppk2LogEntry {
    std::string path;
    std::string name;
    uint64_t size_bytes{0};
    int64_t mtime_unix{0};
    int sample_rate_hz{0};
    int vdd_mv{0};
    int mode{0};
    uint64_t samples{0};
    double duration_s{0.0};
    bool valid{false};
};

struct Ppk2LogData {
    Ppk2LogHeader header;
    uint64_t total_samples{0};
    uint32_t decimation{1};
    std::vector<Ppk2Point> points;
    Ppk2Stats stats;

    double point_rate_hz() const {
        const int rate = header.sample_rate_hz > 0 ? header.sample_rate_hz : 1000;
        return static_cast<double>(rate) / static_cast<double>(decimation > 0 ? decimation : 1);
    }
};

Ppk2StorageInfo detect_ppk2_storage();
bool ensure_ppk2_log_dir(const std::string& dir, std::string& error);
std::vector<Ppk2LogEntry> list_ppk2_logs(const std::string& log_dir);
bool read_ppk2_log_header(const std::string& path, Ppk2LogHeader& out);
bool load_ppk2_log(const std::string& path,
                   Ppk2LogData& out,
                   std::string& error,
                   size_t max_points = 600000);
bool delete_ppk2_log(const std::string& path, std::string& error);

class Ppk2LogWriter {
public:
    Ppk2LogWriter() = default;
    ~Ppk2LogWriter();

    Ppk2LogWriter(const Ppk2LogWriter&) = delete;
    Ppk2LogWriter& operator=(const Ppk2LogWriter&) = delete;

    bool open(const std::string& log_dir,
              int sample_rate_hz,
              int vdd_mv,
              int mode,
              int64_t start_unix_ms,
              std::string& out_path,
              std::string& error);
    bool write(const Ppk2Point* points, size_t count, std::string& error);
    bool close(std::string& error);

    bool active() const { return fd_ >= 0; }
    uint64_t samples() const { return samples_; }
    uint64_t bytes() const { return kHeaderSize + samples_ * kRecordSize; }
    const std::string& path() const { return path_; }

private:
    bool flush_buffer(std::string& error);

    int fd_{-1};
    std::string path_;
    std::vector<uint8_t> buffer_;
    size_t buffered_{0};
    uint64_t samples_{0};

    static constexpr size_t kHeaderSize = 56;
    static constexpr size_t kRecordSize = 5;
};

} // namespace model
