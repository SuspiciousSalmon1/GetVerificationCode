#include "http.h"

#include <windows.h>
#include <winhttp.h>

#include <cctype>
#include <stdexcept>

namespace {

struct Handle {
    HINTERNET h;
    explicit Handle(HINTERNET x) : h(x) {}
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

HINTERNET session() {
    static Handle s = [] {
        HINTERNET h = WinHttpOpen(L"GetVerificationCode/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (h) WinHttpSetTimeouts(h, 10000, 10000, 15000, 15000);
        return Handle(h);
    }();
    if (!s.h) throw std::runtime_error("WinHttpOpen failed");
    return s.h;
}

}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

HttpResponse http_request(const std::wstring& method, const std::wstring& url,
                          const std::vector<std::wstring>& headers, const std::string& body) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) throw std::runtime_error("bad URL");
    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength + uc.dwExtraInfoLength);

    Handle conn(WinHttpConnect(session(), host.c_str(), uc.nPort, 0));
    if (!conn.h) throw std::runtime_error("could not connect to " + std::string(host.begin(), host.end()));
    Handle req(WinHttpOpenRequest(conn.h, method.c_str(), path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                  WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  WINHTTP_FLAG_SECURE | WINHTTP_FLAG_ESCAPE_DISABLE |
                                      WINHTTP_FLAG_ESCAPE_DISABLE_QUERY));
    if (!req.h) throw std::runtime_error("WinHttpOpenRequest failed");

    std::wstring hdr;
    for (const auto& h : headers) hdr += h + L"\r\n";
    auto size = static_cast<DWORD>(body.size());
    BOOL ok = WinHttpSendRequest(req.h, hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str(),
                                 hdr.empty() ? 0 : static_cast<DWORD>(-1),
                                 body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
                                 size, size, 0) &&
              WinHttpReceiveResponse(req.h, nullptr);
    if (!ok) throw std::runtime_error("network error " + std::to_string(GetLastError()));

    HttpResponse r;
    DWORD status = 0;
    DWORD len = sizeof(status);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
    r.status = static_cast<int>(status);
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail) || avail == 0) break;
        std::string buf(avail, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(req.h, buf.data(), avail, &read) || read == 0) break;
        r.body.append(buf.data(), read);
    }
    return r;
}
