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

#include "serial_session.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <sys/ioctl.h>
#ifndef IOSSIOSPEED
#define IOSSIOSPEED _IOW('T', 2, speed_t)
#endif
#endif

namespace model {
namespace {

bool apply_baud(int fd, struct termios& tio, int baud, std::string& error) {
#if defined(__APPLE__)
    speed_t standard = B38400;
    bool custom = false;
    switch (baud) {
        case 9600:
            standard = B9600;
            break;
        case 19200:
            standard = B19200;
            break;
        case 38400:
            standard = B38400;
            break;
        case 57600:
            standard = B57600;
            break;
        case 115200:
            standard = B115200;
            break;
        case 230400:
            standard = B230400;
            break;
        default:
            custom = true;
            break;
    }
    ::cfsetispeed(&tio, standard);
    ::cfsetospeed(&tio, standard);
    if (::tcsetattr(fd, TCSANOW, &tio) != 0) {
        error = std::strerror(errno);
        return false;
    }
    if (custom) {
        speed_t speed = static_cast<speed_t>(baud);
        if (::ioctl(fd, IOSSIOSPEED, &speed) != 0) {
            error = std::strerror(errno);
            return false;
        }
    }
    return true;
#else
    speed_t speed = 0;
    switch (baud) {
        case 9600:
            speed = B9600;
            break;
        case 19200:
            speed = B19200;
            break;
        case 38400:
            speed = B38400;
            break;
        case 57600:
            speed = B57600;
            break;
        case 115200:
            speed = B115200;
            break;
        case 230400:
            speed = B230400;
            break;
        case 460800:
            speed = B460800;
            break;
        case 921600:
            speed = B921600;
            break;
        default:
            error = "unsupported baud rate";
            return false;
    }
    ::cfsetispeed(&tio, speed);
    ::cfsetospeed(&tio, speed);
    if (::tcsetattr(fd, TCSANOW, &tio) != 0) {
        error = std::strerror(errno);
        return false;
    }
    return true;
#endif
}

} // namespace

SerialSession::SerialSession(int fd) : fd_(fd) {}

SerialSession::~SerialSession() {
    close();
}

std::unique_ptr<SerialSession> SerialSession::open(const std::string& device,
                                                   int baud,
                                                   std::string& error) {
    error.clear();
    if (device.empty()) {
        error = "no serial device";
        return nullptr;
    }
    const int fd = ::open(device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        error = std::strerror(errno);
        return nullptr;
    }

    struct termios tio {};
    if (::tcgetattr(fd, &tio) != 0) {
        error = std::strerror(errno);
        ::close(fd);
        return nullptr;
    }
    ::cfmakeraw(&tio);
    tio.c_cflag |= (CLOCAL | CREAD);
    tio.c_cflag &= ~static_cast<tcflag_t>(PARENB | CSTOPB);
#if defined(CRTSCTS)
    tio.c_cflag &= ~static_cast<tcflag_t>(CRTSCTS);
#endif
    tio.c_cflag &= ~static_cast<tcflag_t>(CSIZE);
    tio.c_cflag |= CS8;
    tio.c_iflag &= ~static_cast<tcflag_t>(IXON | IXOFF | IXANY);
    tio.c_cc[VMIN] = 0;
    tio.c_cc[VTIME] = 0;
    if (!apply_baud(fd, tio, baud, error)) {
        ::close(fd);
        return nullptr;
    }
    ::tcflush(fd, TCIFLUSH);
    return std::unique_ptr<SerialSession>(new SerialSession(fd));
}

ssize_t SerialSession::read_some(char* buffer, size_t length, int timeout_ms, std::string& error) {
    error.clear();
    if (fd_ < 0) {
        error = "serial port closed";
        return -1;
    }
    struct pollfd pfd {};
    pfd.fd = fd_;
    pfd.events = POLLIN;
    const int ready = ::poll(&pfd, 1, timeout_ms);
    if (ready < 0) {
        if (errno == EINTR) {
            return 0;
        }
        error = std::strerror(errno);
        return -1;
    }
    if (ready == 0) {
        return 0;
    }
    if (pfd.revents & (POLLERR | POLLNVAL)) {
        error = "serial device error";
        return -1;
    }
    if (pfd.revents & (POLLIN | POLLHUP)) {
        const ssize_t n = ::read(fd_, buffer, length);
        if (n > 0) {
            return n;
        }
        if (n == 0) {
            if (pfd.revents & POLLHUP) {
                error = "serial device disconnected";
                return -1;
            }
            return 0;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return 0;
        }
        error = std::strerror(errno);
        return -1;
    }
    return 0;
}

ssize_t SerialSession::write_all(const uint8_t* data,
                                 size_t length,
                                 int timeout_ms,
                                 std::string& error) {
    error.clear();
    if (fd_ < 0) {
        error = "serial port closed";
        return -1;
    }
    size_t written = 0;
    while (written < length) {
        struct pollfd pfd {};
        pfd.fd = fd_;
        pfd.events = POLLOUT;
        const int ready = ::poll(&pfd, 1, timeout_ms);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            error = std::strerror(errno);
            return -1;
        }
        if (ready == 0) {
            error = "serial write timeout";
            return -1;
        }
        if (pfd.revents & (POLLERR | POLLNVAL | POLLHUP)) {
            error = "serial device disconnected";
            return -1;
        }
        const ssize_t n = ::write(fd_, data + written, length - written);
        if (n > 0) {
            written += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            continue;
        }
        error = n == 0 ? "serial write failed" : std::strerror(errno);
        return -1;
    }
    return static_cast<ssize_t>(written);
}

void SerialSession::discard_input() {
    if (fd_ < 0) {
        return;
    }
    char scratch[256];
    for (int i = 0; i < 16; ++i) {
        const ssize_t n = ::read(fd_, scratch, sizeof(scratch));
        if (n <= 0) {
            break;
        }
    }
}

void SerialSession::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

} // namespace model
