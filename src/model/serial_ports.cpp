/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "serial_ports.h"

#include <glob.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <vector>

namespace model {
namespace {

std::string basename_of(const std::string& path) {
    const auto pos = path.find_last_of('/');
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

std::string trim_line(std::string text) {
    while (!text.empty() &&
           (text.back() == '\n' || text.back() == '\r' || text.back() == ' ' || text.back() == '\t')) {
        text.pop_back();
    }
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.erase(text.begin());
    }
    return text;
}

std::string read_small_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) {
        return {};
    }
    std::string line;
    std::getline(in, line);
    return trim_line(line);
}

std::string clean_base_name(const std::string& base) {
    std::string cleaned = base;
    for (const char* prefix : {"cu.", "tty"}) {
        const std::string p(prefix);
        if (cleaned.rfind(p, 0) == 0) {
            cleaned = cleaned.substr(p.size());
            break;
        }
    }
    return cleaned;
}

struct UsbInfo {
    std::string product;
    std::string manufacturer;
    std::string vendor_id;
    std::string product_id;
    std::string vid_pid;
    std::string serial;
    std::string interface_number;
    std::string interface_name;
    // Canonical path of the USB device directory; shared by all tty nodes of a
    // multi-channel adapter, so it doubles as a channel grouping key.
    std::string device_key;
};

UsbInfo probe_sysfs(const std::string& device_path) {
    UsbInfo info;
    const std::string base = basename_of(device_path);
    std::error_code ec;
    auto device_link = std::filesystem::path("/sys/class/tty") / base / "device";
    if (!std::filesystem::exists(device_link, ec)) {
        return info;
    }
    auto dir = std::filesystem::canonical(device_link, ec);
    if (ec) {
        return info;
    }
    // The tty device link resolves to the USB interface directory for CDC ACM /
    // USB serial adapters, which carries the per-channel interface attributes.
    info.interface_number = read_small_file(dir / "bInterfaceNumber");
    info.interface_name = read_small_file(dir / "interface");
    for (int depth = 0; depth < 5 && !dir.empty(); ++depth) {
        const auto vid = read_small_file(dir / "idVendor");
        const auto pid = read_small_file(dir / "idProduct");
        if (!vid.empty() && !pid.empty()) {
            info.vendor_id = vid;
            info.product_id = pid;
            info.vid_pid = vid + ":" + pid;
            info.serial = read_small_file(dir / "serial");
            info.device_key = dir.string();
        }
        if (info.product.empty()) {
            info.product = read_small_file(dir / "product");
        }
        if (info.manufacturer.empty()) {
            info.manufacturer = read_small_file(dir / "manufacturer");
        }
        if (!info.vid_pid.empty()) {
            break;
        }
        const auto parent = dir.parent_path();
        if (parent.empty() || parent == dir) {
            break;
        }
        dir = parent;
    }
    return info;
}

struct UsbNames {
    std::string vendor;
    std::string product;
};

std::string lower_ascii(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

std::string sanitize_ids_name(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        const unsigned char u = static_cast<unsigned char>(c);
        out.push_back((u < 0x20 || u == 0x7f) ? ' ' : c);
    }
    return trim_line(out);
}

// Many USB serial chips expose no manufacturer/product string descriptors and
// fall back to a bare vid:pid; usb.ids supplies the vendor name in that case.
UsbNames lookup_usb_names(const std::string& vendor_id, const std::string& product_id) {
    UsbNames names;
    if (vendor_id.empty()) {
        return names;
    }
    static std::mutex cache_mutex;
    static std::map<std::string, UsbNames> cache;
    const std::string key = lower_ascii(vendor_id) + ":" + lower_ascii(product_id);
    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        const auto it = cache.find(key);
        if (it != cache.end()) {
            return it->second;
        }
    }
    static const char* kPaths[] = {
        "/usr/share/misc/usb.ids",
        "/usr/share/hwdata/usb.ids",
        "/var/lib/usbutils/usb.ids",
    };
    const std::string want_vendor = lower_ascii(vendor_id);
    const std::string want_product = lower_ascii(product_id);
    for (const char* path : kPaths) {
        std::ifstream in(path);
        if (!in) {
            continue;
        }
        std::string line;
        bool matched_vendor = false;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') {
                continue;
            }
            if (line[0] != '\t') {
                if (matched_vendor) {
                    break;
                }
                if (line.size() < 5) {
                    continue;
                }
                matched_vendor = lower_ascii(line.substr(0, 4)) == want_vendor;
                if (matched_vendor) {
                    std::size_t pos = 4;
                    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
                        ++pos;
                    }
                    names.vendor = sanitize_ids_name(line.substr(pos));
                }
            }
            else if (matched_vendor && line.size() > 5 && line[1] != '\t') {
                if (lower_ascii(line.substr(1, 4)) == want_product) {
                    std::size_t pos = 5;
                    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
                        ++pos;
                    }
                    names.product = sanitize_ids_name(line.substr(pos));
                    break;
                }
            }
        }
        break;
    }
    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        cache.emplace(key, names);
    }
    return names;
}

int iface_number_value(const std::string& text) {
    if (text.empty()) {
        return 0x10000;
    }
    char* end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 16);
    if (end == text.c_str() || *end != '\0') {
        return 0x10000;
    }
    return static_cast<int>(value);
}

std::string join_parts(const std::vector<std::string>& parts) {
    std::string out;
    for (const auto& part : parts) {
        if (part.empty()) {
            continue;
        }
        if (!out.empty()) {
            out += " · ";
        }
        out += part;
    }
    return out;
}

SerialPort make_port(const std::string& device, const UsbInfo& info) {
    SerialPort port;
    port.device = device;
    port.vendor_id = info.vendor_id;
    port.product_id = info.product_id;
    port.product = info.product;
    port.manufacturer = info.manufacturer;
    port.serial = info.serial;
    const auto base = basename_of(device);
    if (!info.product.empty()) {
        port.label = info.product;
    }
    else {
        port.label = clean_base_name(base);
    }
    if (!info.manufacturer.empty() && !info.vid_pid.empty()) {
        port.detail = info.manufacturer + " · " + info.vid_pid;
    }
    else if (!info.manufacturer.empty()) {
        port.detail = info.manufacturer;
    }
    else {
        port.detail = base;
    }
    return port;
}

struct PortCandidate {
    SerialPort port;
    UsbInfo info;
    std::string base;
};

// Adapters such as dual-channel CDC ACM expose several tty nodes under one USB
// device with the same product string. Name each channel after its interface
// order and tty node, and spell out the USB identity in the detail line.
void annotate_channels(std::vector<PortCandidate>& entries) {
    std::map<std::string, std::vector<std::size_t>> device_groups;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (!entries[i].info.device_key.empty()) {
            device_groups[entries[i].info.device_key].push_back(i);
        }
    }
    for (auto& group : device_groups) {
        auto& indices = group.second;
        if (indices.size() < 2) {
            continue;
        }
        std::sort(indices.begin(), indices.end(), [&](std::size_t a, std::size_t b) {
            const int ia = iface_number_value(entries[a].info.interface_number);
            const int ib = iface_number_value(entries[b].info.interface_number);
            if (ia != ib) {
                return ia < ib;
            }
            return entries[a].port.device < entries[b].port.device;
        });
        for (std::size_t k = 0; k < indices.size(); ++k) {
            auto& entry = entries[indices[k]];
            const std::string tag = "CH" + std::to_string(k + 1) + " " + entry.base;
            entry.port.short_label = tag;
            entry.port.label = entry.info.product.empty() ? tag : (tag + " · " + entry.info.product);

            UsbNames names;
            if (entry.info.manufacturer.empty() || entry.info.product.empty()) {
                names = lookup_usb_names(entry.info.vendor_id, entry.info.product_id);
            }
            std::vector<std::string> parts;
            parts.push_back(entry.info.manufacturer.empty() ? names.vendor : entry.info.manufacturer);
            parts.push_back(entry.info.vid_pid);
            if (!entry.info.serial.empty()) {
                parts.push_back("SN " + entry.info.serial);
            }
            if (!entry.info.interface_number.empty()) {
                parts.push_back("iface " + entry.info.interface_number);
            }
            if (!entry.info.interface_name.empty() && entry.info.interface_name != entry.info.product) {
                parts.push_back(entry.info.interface_name);
            }
            const std::string detail = join_parts(parts);
            entry.port.detail = detail.empty() ? entry.base : detail;
        }
    }
}

void disambiguate_labels(std::vector<PortCandidate>& entries) {
    std::map<std::string, int> counts;
    for (const auto& entry : entries) {
        ++counts[entry.port.label];
    }
    for (auto& entry : entries) {
        if (counts[entry.port.label] < 2) {
            continue;
        }
        if (entry.port.label.find(entry.base) == std::string::npos) {
            entry.port.label += " (" + entry.base + ")";
        }
    }
}

} // namespace

std::vector<SerialPort> list_serial_ports() {
    static const char* kPatterns[] = {
#if defined(__APPLE__)
        "/dev/cu.usbmodem*",
        "/dev/cu.usbserial*",
        "/dev/cu.usb*",
        "/dev/cu.SLAB_USBtoUART*",
        "/dev/cu.wchusbserial*",
        "/dev/cu.CH34*",
#else
        "/dev/ttyUSB*",
        "/dev/ttyACM*",
        "/dev/ttyAMA*",
#endif
    };

    std::set<std::string> seen;
    std::vector<PortCandidate> entries;
    for (const char* pattern : kPatterns) {
        glob_t result{};
        if (glob(pattern, 0, nullptr, &result) == 0) {
            for (size_t i = 0; i < result.gl_pathc; ++i) {
                const std::string device = result.gl_pathv[i];
                if (device.empty() || seen.count(device)) {
                    continue;
                }
                if (access(device.c_str(), R_OK | W_OK) != 0) {
                    continue;
                }
                seen.insert(device);
                PortCandidate entry;
                entry.info = probe_sysfs(device);
                entry.base = basename_of(device);
                entry.port = make_port(device, entry.info);
                entries.push_back(std::move(entry));
            }
        }
        globfree(&result);
    }
    std::stable_sort(entries.begin(), entries.end(), [](const PortCandidate& a, const PortCandidate& b) {
        return a.port.device < b.port.device;
    });
    annotate_channels(entries);
    disambiguate_labels(entries);

    std::vector<SerialPort> ports;
    ports.reserve(entries.size());
    for (auto& entry : entries) {
        ports.push_back(std::move(entry.port));
    }
    if (const char* override_device = std::getenv("FW_PPK2_SERIAL_PORT")) {
        if (override_device[0] != '\0') {
            const std::string device(override_device);
            ports.erase(std::remove_if(ports.begin(), ports.end(),
                                       [&](const SerialPort& p) { return p.device == device; }),
                        ports.end());
            SerialPort extra;
            extra.device = device;
            extra.label = basename_of(device);
            extra.detail = "FW_PPK2_SERIAL_PORT";
            ports.insert(ports.begin(), extra);
        }
    }
    return ports;
}

} // namespace model
