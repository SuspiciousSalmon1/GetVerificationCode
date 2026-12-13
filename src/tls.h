#pragma once

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>

class TlsSocket {
public:
    TlsSocket();
    ~TlsSocket();
    TlsSocket(const TlsSocket&) = delete;
    TlsSocket& operator=(const TlsSocket&) = delete;

    void connect(const std::string& host, const std::string& port);
    void write(const std::string& data);
    std::optional<std::string> read_line(std::chrono::seconds timeout);
    std::string read_exact(size_t n, std::chrono::seconds timeout);
    void abort();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
