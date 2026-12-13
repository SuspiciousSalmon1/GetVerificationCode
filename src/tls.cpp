#include "tls.h"

#include "http.h"

#define SECURITY_WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <security.h>
#include <schannel.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {

void ensure_winsock() {
    static const bool ready = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    if (!ready) throw std::runtime_error("WSAStartup failed");
}

std::string hex(long v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(v));
    return buf;
}

}

struct TlsSocket::Impl {
    std::atomic<SOCKET> sock{INVALID_SOCKET};
    std::atomic<bool> aborted{false};
    CredHandle cred{};
    CtxtHandle ctx{};
    bool has_cred = false;
    bool has_ctx = false;
    SecPkgContext_StreamSizes sizes{};
    std::string enc;
    std::string plain;

    ~Impl() {
        if (has_ctx) DeleteSecurityContext(&ctx);
        if (has_cred) FreeCredentialsHandle(&cred);
        SOCKET s = sock.exchange(INVALID_SOCKET);
        if (s != INVALID_SOCKET) closesocket(s);
    }

    void send_all(const char* data, size_t len) {
        while (len > 0) {
            int n = send(sock, data, static_cast<int>(std::min<size_t>(len, 1 << 20)), 0);
            if (n <= 0) throw std::runtime_error(aborted ? "cancelled" : "connection lost while sending");
            data += n;
            len -= static_cast<size_t>(n);
        }
    }

    bool recv_more(std::chrono::seconds timeout) {
        SOCKET s = sock;
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(s, &fds);
        timeval tv{static_cast<long>(timeout.count()), 0};
        int r = select(0, &fds, nullptr, nullptr, &tv);
        if (r == 0) return false;
        if (r < 0) throw std::runtime_error(aborted ? "cancelled" : "socket error");
        char buf[16384];
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) throw std::runtime_error(aborted ? "cancelled" : "connection closed");
        enc.append(buf, static_cast<size_t>(n));
        return true;
    }

    void recv_or_throw() {
        if (!recv_more(std::chrono::seconds(30))) throw std::runtime_error("TLS handshake timed out");
    }

    void handshake(const std::string& host) {
        SCHANNEL_CRED sc{};
        sc.dwVersion = SCHANNEL_CRED_VERSION;
        sc.dwFlags = SCH_CRED_AUTO_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS | SCH_USE_STRONG_CRYPTO;
        SECURITY_STATUS ss = AcquireCredentialsHandleW(nullptr, const_cast<wchar_t*>(UNISP_NAME_W),
                                                       SECPKG_CRED_OUTBOUND, nullptr, &sc, nullptr, nullptr,
                                                       &cred, nullptr);
        if (ss != SEC_E_OK) throw std::runtime_error("TLS credentials failed " + hex(ss));
        has_cred = true;

        std::wstring target = widen(host);
        const ULONG flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
                            ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM | ISC_REQ_EXTENDED_ERROR;
        bool first = true;
        for (;;) {
            SecBuffer in_bufs[2] = {{static_cast<ULONG>(enc.size()), SECBUFFER_TOKEN, enc.data()},
                                    {0, SECBUFFER_EMPTY, nullptr}};
            SecBufferDesc in_desc{SECBUFFER_VERSION, 2, in_bufs};
            SecBuffer out_buf{0, SECBUFFER_TOKEN, nullptr};
            SecBufferDesc out_desc{SECBUFFER_VERSION, 1, &out_buf};
            ULONG attrs = 0;
            ss = InitializeSecurityContextW(&cred, first ? nullptr : &ctx, target.data(), flags, 0, 0,
                                            first ? nullptr : &in_desc, 0, &ctx, &out_desc, &attrs, nullptr);
            bool had_input = !first;
            if (first && (ss == SEC_E_OK || ss == SEC_I_CONTINUE_NEEDED)) has_ctx = true;
            first = false;
            if (out_buf.pvBuffer) {
                if (out_buf.cbBuffer) send_all(static_cast<char*>(out_buf.pvBuffer), out_buf.cbBuffer);
                FreeContextBuffer(out_buf.pvBuffer);
            }
            if (ss == SEC_E_INCOMPLETE_MESSAGE) {
                recv_or_throw();
                continue;
            }
            if (ss != SEC_E_OK && ss != SEC_I_CONTINUE_NEEDED) throw std::runtime_error("TLS handshake failed " + hex(ss));
            if (had_input) {
                if (in_bufs[1].BufferType == SECBUFFER_EXTRA) enc.erase(0, enc.size() - in_bufs[1].cbBuffer);
                else enc.clear();
            }
            if (ss == SEC_E_OK) break;
            if (enc.empty()) recv_or_throw();
        }
        ss = QueryContextAttributesW(&ctx, SECPKG_ATTR_STREAM_SIZES, &sizes);
        if (ss != SEC_E_OK) throw std::runtime_error("TLS stream sizes failed " + hex(ss));
    }

    bool fill(std::chrono::seconds timeout) {
        for (;;) {
            if (!enc.empty()) {
                SecBuffer b[4] = {{static_cast<ULONG>(enc.size()), SECBUFFER_DATA, enc.data()},
                                  {0, SECBUFFER_EMPTY, nullptr},
                                  {0, SECBUFFER_EMPTY, nullptr},
                                  {0, SECBUFFER_EMPTY, nullptr}};
                SecBufferDesc d{SECBUFFER_VERSION, 4, b};
                SECURITY_STATUS ss = DecryptMessage(&ctx, &d, 0, nullptr);
                if (ss == SEC_E_OK) {
                    size_t produced = 0;
                    std::string extra;
                    for (auto& x : b) {
                        if (x.BufferType == SECBUFFER_DATA) {
                            plain.append(static_cast<char*>(x.pvBuffer), x.cbBuffer);
                            produced += x.cbBuffer;
                        } else if (x.BufferType == SECBUFFER_EXTRA) {
                            extra.assign(static_cast<char*>(x.pvBuffer), x.cbBuffer);
                        }
                    }
                    enc = std::move(extra);
                    if (produced) return true;
                    continue;
                }
                if (ss == SEC_I_CONTEXT_EXPIRED) throw std::runtime_error("server closed the connection");
                if (ss != SEC_E_INCOMPLETE_MESSAGE) throw std::runtime_error("TLS decrypt failed " + hex(ss));
            }
            if (!recv_more(timeout)) return false;
        }
    }
};

TlsSocket::TlsSocket() : impl_(std::make_unique<Impl>()) {}

TlsSocket::~TlsSocket() = default;

void TlsSocket::connect(const std::string& host, const std::string& port) {
    ensure_winsock();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* list = nullptr;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &list) != 0) throw std::runtime_error("cannot resolve " + host);
    SOCKET s = INVALID_SOCKET;
    for (addrinfo* a = list; a; a = a->ai_next) {
        s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        if (::connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0) break;
        closesocket(s);
        s = INVALID_SOCKET;
    }
    freeaddrinfo(list);
    if (s == INVALID_SOCKET) throw std::runtime_error("cannot connect to " + host);
    impl_->sock = s;
    if (impl_->aborted) throw std::runtime_error("cancelled");
    impl_->handshake(host);
}

void TlsSocket::write(const std::string& data) {
    auto& im = *impl_;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t n = std::min<size_t>(data.size() - pos, im.sizes.cbMaximumMessage);
        std::string buf(im.sizes.cbHeader + n + im.sizes.cbTrailer, '\0');
        std::memcpy(buf.data() + im.sizes.cbHeader, data.data() + pos, n);
        SecBuffer b[4] = {{im.sizes.cbHeader, SECBUFFER_STREAM_HEADER, buf.data()},
                          {static_cast<ULONG>(n), SECBUFFER_DATA, buf.data() + im.sizes.cbHeader},
                          {im.sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, buf.data() + im.sizes.cbHeader + n},
                          {0, SECBUFFER_EMPTY, nullptr}};
        SecBufferDesc d{SECBUFFER_VERSION, 4, b};
        SECURITY_STATUS ss = EncryptMessage(&im.ctx, 0, &d, 0);
        if (ss != SEC_E_OK) throw std::runtime_error("TLS encrypt failed " + hex(ss));
        im.send_all(buf.data(), b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer);
        pos += n;
    }
}

std::optional<std::string> TlsSocket::read_line(std::chrono::seconds timeout) {
    auto& im = *impl_;
    for (;;) {
        size_t p = im.plain.find("\r\n");
        if (p != std::string::npos) {
            std::string line = im.plain.substr(0, p);
            im.plain.erase(0, p + 2);
            return line;
        }
        if (!im.fill(timeout)) return std::nullopt;
    }
}

std::string TlsSocket::read_exact(size_t n, std::chrono::seconds timeout) {
    auto& im = *impl_;
    while (im.plain.size() < n) {
        if (!im.fill(timeout)) throw std::runtime_error("server stopped sending");
    }
    std::string out = im.plain.substr(0, n);
    im.plain.erase(0, n);
    return out;
}

void TlsSocket::abort() {
    impl_->aborted = true;
    SOCKET s = impl_->sock;
    if (s != INVALID_SOCKET) shutdown(s, SD_BOTH);
}
