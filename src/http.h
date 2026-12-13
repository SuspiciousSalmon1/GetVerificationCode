#pragma once

#include <string>
#include <vector>

struct HttpResponse {
    int status = 0;
    std::string body;
};

HttpResponse http_request(const std::wstring& method, const std::wstring& url,
                          const std::vector<std::wstring>& headers, const std::string& body = {});

std::wstring widen(const std::string& s);
std::string url_encode(const std::string& s);
