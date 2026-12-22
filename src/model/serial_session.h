/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace model {

// Read-only raw-mode serial port session used by the serial log viewer.
class SerialSession {
public:
    ~SerialSession();

    SerialSession(const SerialSession&) = delete;
    SerialSession& operator=(const SerialSession&) = delete;

    static std::unique_ptr<SerialSession> open(const std::string& device,
                                               int baud,
                                               std::string& error);

    // Returns bytes read, 0 on timeout, or -1 on disconnect/error.
    ssize_t read_some(char* buffer, size_t length, int timeout_ms, std::string& error);
    // Writes the whole buffer; returns bytes written or -1 on error.
    ssize_t write_all(const uint8_t* data, size_t length, int timeout_ms, std::string& error);
    // Drops any bytes already queued by the device without blocking.
    void discard_input();
    void close();
    bool is_open() const { return fd_ >= 0; }

private:
    explicit SerialSession(int fd);
    int fd_{-1};
};

} // namespace model
