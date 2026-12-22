/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif

#include "ppk2_storage.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#if !defined(__APPLE__)
#include <pwd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace model {
namespace {

constexpr char kMagic[8] = {'P', 'P', 'K', '2', 'L', 'O', 'G', '1'};
constexpr uint32_t kFormatVersion = 1;
constexpr uint64_t kHeaderSize = 56;
constexpr uint64_t kRecordSize = 5;
constexpr const char* kLogDirName = "PPK2_Logs";

void put_u32(uint8_t* dst, uint32_t value) {
    dst[0] = static_cast<uint8_t>(value & 0xFFU);
    dst[1] = static_cast<uint8_t>((value >> 8U) & 0xFFU);
    dst[2] = static_cast<uint8_t>((value >> 16U) & 0xFFU);
    dst[3] = static_cast<uint8_t>((value >> 24U) & 0xFFU);
}

void put_u64(uint8_t* dst, uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        dst[i] = static_cast<uint8_t>((value >> (8U * static_cast<unsigned>(i))) & 0xFFU);
    }
}

uint32_t get_u32(const uint8_t* src) {
    return static_cast<uint32_t>(src[0]) | (static_cast<uint32_t>(src[1]) << 8U) |
           (static_cast<uint32_t>(src[2]) << 16U) | (static_cast<uint32_t>(src[3]) << 24U);
}

uint64_t get_u64(const uint8_t* src) {
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value |= static_cast<uint64_t>(src[i]) << (8U * static_cast<unsigned>(i));
    }
    return value;
}

float decode_float(const uint8_t* src) {
    const uint32_t bits = get_u32(src);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void encode_float(uint8_t* dst, float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    put_u32(dst, bits);
}

bool write_all_fd(int fd, const uint8_t* data, size_t length) {
    size_t written = 0;
    while (written < length) {
        const ssize_t n = ::write(fd, data + written, length - written);
        if (n > 0) {
            written += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return false;
    }
    return true;
}

bool read_exact_fd(int fd, uint8_t* data, size_t length) {
    size_t read_total = 0;
    while (read_total < length) {
        const ssize_t n = ::read(fd, data + read_total, length - read_total);
        if (n > 0) {
            read_total += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return false;
    }
    return true;
}

void fill_space_info(const std::string& path, Ppk2StorageInfo& info) {
    struct statvfs st {};
    if (::statvfs(path.c_str(), &st) == 0) {
        const uint64_t frsize = st.f_frsize > 0 ? st.f_frsize : st.f_bsize;
        info.free_bytes = static_cast<uint64_t>(st.f_bavail) * frsize;
        info.total_bytes = static_cast<uint64_t>(st.f_blocks) * frsize;
    }
}

std::string basename_of(const std::string& path) {
    std::string clean = path;
    while (clean.size() > 1 && clean.back() == '/') {
        clean.pop_back();
    }
    const auto pos = clean.find_last_of('/');
    return pos == std::string::npos ? clean : clean.substr(pos + 1);
}

std::string diag_for_dir(const std::string& dir) {
    std::string error;
    struct stat st {};
    if (::stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        error = "存储目录不可用";
        return error;
    }
    if (::access(dir.c_str(), R_OK | W_OK) != 0) {
        error = "存储目录只读或无法写入";
    }
    return error;
}

#if defined(__APPLE__)

std::string shell_quote(const std::string& text) {
    std::string out = "'";
    for (char c : text) {
        if (c == '\'') {
            out += "'\\''";
        }
        else {
            out += c;
        }
    }
    out += "'";
    return out;
}

bool removable_volume_macos(const std::string& path) {
    const std::string cmd = "diskutil info " + shell_quote(path) + " 2>/dev/null";
    FILE* pipe = ::popen(cmd.c_str(), "r");
    if (!pipe) {
        return false;
    }
    char line[512];
    bool removable = false;
    while (std::fgets(line, sizeof(line), pipe)) {
        std::string text(line);
        if (text.find("Removable Media:") != std::string::npos &&
            (text.find("Removable") != std::string::npos || text.find("Yes") != std::string::npos)) {
            removable = true;
        }
        if (text.find("Ejectable:") != std::string::npos &&
            text.find("Yes") != std::string::npos) {
            removable = true;
        }
        if (text.find("Protocol:") != std::string::npos &&
            text.find("Secure Digital") != std::string::npos) {
            removable = true;
        }
    }
    ::pclose(pipe);
    return removable;
}

Ppk2StorageInfo detect_volume_dir(const std::string& mount_point, const std::string& label) {
    Ppk2StorageInfo info;
    info.present = true;
    info.mount_point = mount_point;
    info.log_dir = mount_point + "/" + kLogDirName;
    info.label = label;
    info.error = diag_for_dir(mount_point);
    info.writable = info.error.empty();
    if (info.writable) {
        fill_space_info(mount_point, info);
    }
    return info;
}

#else

std::string app_space_dir() {
    const char* home = std::getenv("HOME");
    if (!home || home[0] == '\0') {
        const struct passwd* user = ::getpwuid(::getuid());
        home = (user && user->pw_dir) ? user->pw_dir : nullptr;
    }
    if (!home || home[0] == '\0') {
        return {};
    }
    return std::string(home) + "/" + kLogDirName;
}

#endif

} // namespace

Ppk2StorageInfo detect_ppk2_storage() {
    Ppk2StorageInfo info;

    if (const char* override_dir = std::getenv("FW_PPK2_STORAGE_DIR")) {
        if (override_dir[0] != '\0') {
            std::string dir(override_dir);
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            info.present = true;
            info.mount_point = dir;
            info.log_dir = dir;
            info.label = basename_of(dir);
            if (info.label.empty()) {
                info.label = "LOCAL";
            }
            info.error = diag_for_dir(dir);
            info.writable = info.error.empty();
            if (info.writable) {
                fill_space_info(dir, info);
            }
            return info;
        }
    }

#if defined(__APPLE__)
    DIR* volumes = ::opendir("/Volumes");
    if (volumes) {
        std::vector<std::string> names;
        while (struct dirent* entry = ::readdir(volumes)) {
            const std::string name(entry->d_name);
            if (name.empty() || name[0] == '.') {
                continue;
            }
            names.push_back(name);
        }
        ::closedir(volumes);
        std::sort(names.begin(), names.end());
        Ppk2StorageInfo blocked;
        bool have_blocked = false;
        for (const auto& name : names) {
            const std::string path = "/Volumes/" + name;
            struct stat st {};
            if (::stat(path.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
                continue;
            }
            if (!removable_volume_macos(path)) {
                continue;
            }
            auto candidate = detect_volume_dir(path, name);
            if (candidate.writable) {
                return candidate;
            }
            if (!have_blocked) {
                blocked = candidate;
                have_blocked = true;
            }
        }
        if (have_blocked) {
            return blocked;
        }
    }
    info.error = "未检测到 SD 卡";
    return info;
#else
    const std::string dir = app_space_dir();
    if (dir.empty()) {
        info.error = "未找到应用空间";
        return info;
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    info.present = true;
    info.mount_point = dir;
    info.log_dir = dir;
    info.label = "APP";
    info.error = diag_for_dir(dir);
    info.writable = info.error.empty();
    if (info.writable) {
        fill_space_info(dir, info);
    }
    return info;
#endif
}

bool ensure_ppk2_log_dir(const std::string& dir, std::string& error) {
    error.clear();
    if (dir.empty()) {
        error = "存储目录不可用";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        error = "无法创建日志目录";
        return false;
    }
    return true;
}

bool read_ppk2_log_header(const std::string& path, Ppk2LogHeader& out) {
    out = Ppk2LogHeader{};
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return false;
    }
    uint8_t raw[kHeaderSize]{};
    const bool ok = read_exact_fd(fd, raw, sizeof(raw));
    ::close(fd);
    if (!ok || std::memcmp(raw, kMagic, sizeof(kMagic)) != 0) {
        return false;
    }
    if (get_u32(raw + 8) != kFormatVersion) {
        return false;
    }
    out.sample_rate_hz = static_cast<int>(get_u32(raw + 12));
    out.vdd_mv = static_cast<int>(get_u32(raw + 16));
    out.mode = static_cast<int>(get_u32(raw + 20));
    out.sample_count = get_u64(raw + 24);
    out.start_unix_ms = get_u64(raw + 32);
    out.data_offset = kHeaderSize;
    if (out.sample_rate_hz <= 0) {
        out.sample_rate_hz = 1000;
    }
    return true;
}

std::vector<Ppk2LogEntry> list_ppk2_logs(const std::string& log_dir) {
    std::vector<Ppk2LogEntry> entries;
    if (log_dir.empty()) {
        return entries;
    }
    std::error_code ec;
    std::filesystem::directory_iterator it(log_dir, ec);
    if (ec) {
        return entries;
    }
    for (const auto& item : it) {
        if (ec) {
            break;
        }
        std::error_code item_ec;
        if (!item.is_regular_file(item_ec)) {
            continue;
        }
        const std::string name = item.path().filename().string();
        if (name.size() < 8 || name.substr(name.size() - 7) != ".ppklog") {
            continue;
        }
        Ppk2LogEntry entry;
        entry.path = item.path().string();
        entry.name = name;
        const auto file_size = item.file_size(item_ec);
        entry.size_bytes = item_ec ? 0 : static_cast<uint64_t>(file_size);
        struct stat st {};
        if (::stat(entry.path.c_str(), &st) == 0) {
            entry.mtime_unix = static_cast<int64_t>(st.st_mtime);
            entry.size_bytes = static_cast<uint64_t>(st.st_size);
        }
        Ppk2LogHeader header;
        if (!read_ppk2_log_header(entry.path, header)) {
            continue;
        }
        entry.valid = true;
        entry.sample_rate_hz = header.sample_rate_hz;
        entry.vdd_mv = header.vdd_mv;
        entry.mode = header.mode;
        if (header.sample_count > 0) {
            entry.samples = header.sample_count;
        }
        else if (entry.size_bytes > kHeaderSize) {
            entry.samples = (entry.size_bytes - kHeaderSize) / kRecordSize;
        }
        entry.duration_s =
            static_cast<double>(entry.samples) / static_cast<double>(header.sample_rate_hz);
        entries.push_back(std::move(entry));
    }
    std::sort(entries.begin(), entries.end(), [](const Ppk2LogEntry& a, const Ppk2LogEntry& b) {
        if (a.mtime_unix != b.mtime_unix) {
            return a.mtime_unix > b.mtime_unix;
        }
        return a.name > b.name;
    });
    return entries;
}

bool delete_ppk2_log(const std::string& path, std::string& error) {
    error.clear();
    if (path.empty() || path.size() < 8 ||
        path.compare(path.size() - 7, 7, ".ppklog") != 0) {
        error = "无效的日志路径";
        return false;
    }
    struct stat st {};
    if (::lstat(path.c_str(), &st) != 0) {
        error = "日志文件不存在";
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        error = "不是普通文件";
        return false;
    }
    if (::unlink(path.c_str()) != 0) {
        error = std::strerror(errno);
        return false;
    }
    return true;
}

bool load_ppk2_log(const std::string& path,
                   Ppk2LogData& out,
                   std::string& error,
                   size_t max_points) {
    out = Ppk2LogData{};
    error.clear();
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        error = "无法打开日志文件";
        return false;
    }
    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size < static_cast<off_t>(kHeaderSize)) {
        ::close(fd);
        error = "无效的日志文件";
        return false;
    }
    uint8_t header_raw[kHeaderSize]{};
    if (!read_exact_fd(fd, header_raw, sizeof(header_raw))) {
        ::close(fd);
        error = "无法读取日志文件";
        return false;
    }
    if (std::memcmp(header_raw, kMagic, sizeof(kMagic)) != 0 ||
        get_u32(header_raw + 8) != kFormatVersion) {
        ::close(fd);
        error = "不支持的日志格式";
        return false;
    }

    Ppk2LogHeader header;
    header.sample_rate_hz = static_cast<int>(get_u32(header_raw + 12));
    header.vdd_mv = static_cast<int>(get_u32(header_raw + 16));
    header.mode = static_cast<int>(get_u32(header_raw + 20));
    header.sample_count = get_u64(header_raw + 24);
    header.start_unix_ms = get_u64(header_raw + 32);
    header.data_offset = kHeaderSize;
    if (header.sample_rate_hz <= 0) {
        header.sample_rate_hz = 1000;
    }
    const uint64_t available = (static_cast<uint64_t>(st.st_size) - kHeaderSize) / kRecordSize;
    const uint64_t total = available;
    if (total > 50000000ULL) {
        ::close(fd);
        error = "日志文件过大";
        return false;
    }
    out.header = header;
    out.total_samples = total;

    const size_t limit = std::max<size_t>(max_points, 1024);
    uint32_t factor = 1;
    if (total > limit) {
        factor = static_cast<uint32_t>((total + limit - 1) / limit);
    }
    if (factor == 0) {
        factor = 1;
    }
    out.decimation = factor;
    out.points.reserve(static_cast<size_t>(total / factor + 2));

    constexpr size_t kChunkRecords = 8192;
    std::vector<uint8_t> chunk(kChunkRecords * kRecordSize);
    const double rate = static_cast<double>(header.sample_rate_hz);

    uint64_t read_records = 0;
    double sum_ua = 0.0;
    double min_ua = 0.0;
    double max_ua = 0.0;
    uint64_t valid_samples = 0;

    uint32_t group_count = 0;
    double group_sum = 0.0;
    uint32_t group_valid = 0;
    uint8_t group_logic = 0;

    bool read_failed = false;
    while (read_records < total) {
        const uint64_t remaining = total - read_records;
        const size_t batch_records =
            static_cast<size_t>(std::min<uint64_t>(remaining, kChunkRecords));
        const size_t want_bytes = batch_records * kRecordSize;
        size_t got_bytes = 0;
        while (got_bytes < want_bytes) {
            const ssize_t n = ::read(fd, chunk.data() + got_bytes, want_bytes - got_bytes);
            if (n > 0) {
                got_bytes += static_cast<size_t>(n);
            }
            else if (n < 0 && errno == EINTR) {
                continue;
            }
            else {
                read_failed = true;
                break;
            }
        }
        if (read_failed) {
            break;
        }
        const size_t records = got_bytes / kRecordSize;
        for (size_t i = 0; i < records; ++i) {
            const uint8_t* rec = chunk.data() + i * kRecordSize;
            const float ua = decode_float(rec);
            const uint8_t logic = rec[4];
            const bool valid = ua == ua;
            if (valid) {
                if (valid_samples == 0 || ua < min_ua) {
                    min_ua = ua;
                }
                if (valid_samples == 0 || ua > max_ua) {
                    max_ua = ua;
                }
                sum_ua += ua;
                ++valid_samples;
            }
            if (factor == 1) {
                out.points.push_back(Ppk2Point{valid ? ua : kPpk2InvalidSample, logic});
            }
            else {
                if (valid) {
                    group_sum += ua;
                    ++group_valid;
                }
                group_logic |= logic;
                ++group_count;
                if (group_count >= factor) {
                    const float avg = group_valid > 0
                                          ? static_cast<float>(group_sum / group_valid)
                                          : kPpk2InvalidSample;
                    out.points.push_back(Ppk2Point{avg, group_logic});
                    group_count = 0;
                    group_sum = 0.0;
                    group_valid = 0;
                    group_logic = 0;
                }
            }
        }
        read_records += records;
        if (records < batch_records) {
            break;
        }
    }
    ::close(fd);
    if (factor > 1 && group_count > 0) {
        const float avg = group_valid > 0 ? static_cast<float>(group_sum / group_valid)
                                          : kPpk2InvalidSample;
        out.points.push_back(Ppk2Point{avg, group_logic});
    }
    if (read_records == 0 && total > 0) {
        error = "无法读取日志数据";
        return false;
    }
    out.total_samples = read_records;

    Ppk2Stats stats;
    stats.samples = read_records;
    stats.valid_samples = valid_samples;
    stats.duration_s = static_cast<double>(read_records) / rate;
    stats.has_data = valid_samples > 0;
    if (stats.has_data) {
        stats.min_ua = min_ua;
        stats.max_ua = max_ua;
        stats.avg_ua = sum_ua / static_cast<double>(valid_samples);
        stats.charge_uah = sum_ua / rate / 3600.0;
    }
    out.stats = stats;
    return true;
}

Ppk2LogWriter::~Ppk2LogWriter() {
    std::string ignored;
    close(ignored);
}

bool Ppk2LogWriter::open(const std::string& log_dir,
                         int sample_rate_hz,
                         int vdd_mv,
                         int mode,
                         int64_t start_unix_ms,
                         std::string& out_path,
                         std::string& error) {
    error.clear();
    out_path.clear();
    if (fd_ >= 0) {
        close(error);
    }
    if (!ensure_ppk2_log_dir(log_dir, error)) {
        return false;
    }

    const std::time_t now = static_cast<std::time_t>(start_unix_ms / 1000);
    struct tm local {};
    ::localtime_r(&now, &local);
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "ppk2_%Y%m%d_%H%M%S", &local);

    int fd = -1;
    std::string path;
    for (int suffix = 0; suffix < 100; ++suffix) {
        std::string name(stamp);
        if (suffix > 0) {
            char extra[8];
            std::snprintf(extra, sizeof(extra), "_%02d", suffix);
            name += extra;
        }
        name += ".ppklog";
        path = log_dir + "/" + name;
        fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd >= 0) {
            break;
        }
        if (errno != EEXIST) {
            error = std::string("无法创建日志：") + std::strerror(errno);
            return false;
        }
    }
    if (fd < 0) {
        error = "无法创建日志文件";
        return false;
    }

    uint8_t header[kHeaderSize]{};
    std::memcpy(header, kMagic, sizeof(kMagic));
    put_u32(header + 8, kFormatVersion);
    put_u32(header + 12, static_cast<uint32_t>(sample_rate_hz));
    put_u32(header + 16, static_cast<uint32_t>(vdd_mv));
    put_u32(header + 20, static_cast<uint32_t>(mode));
    put_u64(header + 24, 0);
    put_u64(header + 32, static_cast<uint64_t>(start_unix_ms));
    put_u64(header + 40, 0);
    put_u64(header + 48, 0);
    if (!write_all_fd(fd, header, sizeof(header))) {
        error = "写入日志头失败";
        ::close(fd);
        ::unlink(path.c_str());
        return false;
    }

    fd_ = fd;
    path_ = path;
    out_path = path;
    buffer_.assign(32768, 0);
    buffered_ = 0;
    samples_ = 0;
    return true;
}

bool Ppk2LogWriter::flush_buffer(std::string& error) {
    if (fd_ < 0 || buffered_ == 0) {
        return true;
    }
    if (!write_all_fd(fd_, buffer_.data(), buffered_)) {
        error = "写入日志失败";
        buffered_ = 0;
        return false;
    }
    buffered_ = 0;
    return true;
}

bool Ppk2LogWriter::write(const Ppk2Point* points, size_t count, std::string& error) {
    error.clear();
    if (fd_ < 0) {
        error = "日志未打开";
        return false;
    }
    if (!points || count == 0) {
        return true;
    }
    for (size_t i = 0; i < count; ++i) {
        if (buffered_ + kRecordSize > buffer_.size()) {
            if (!flush_buffer(error)) {
                return false;
            }
        }
        encode_float(buffer_.data() + buffered_, points[i].current_ua);
        buffer_[buffered_ + 4] = points[i].logic;
        buffered_ += kRecordSize;
        ++samples_;
    }
    return true;
}

bool Ppk2LogWriter::close(std::string& error) {
    error.clear();
    if (fd_ < 0) {
        return true;
    }
    bool ok = flush_buffer(error);
    if (ok) {
        uint8_t count_raw[8]{};
        put_u64(count_raw, samples_);
        if (::lseek(fd_, 24, SEEK_SET) != 24 || !write_all_fd(fd_, count_raw, sizeof(count_raw))) {
            error = "更新日志头失败";
            ok = false;
        }
    }
    if (ok) {
        ::fsync(fd_);
    }
    if (::close(fd_) != 0 && ok) {
        error = "关闭日志文件失败";
        ok = false;
    }
    fd_ = -1;
    return ok;
}

} // namespace model
