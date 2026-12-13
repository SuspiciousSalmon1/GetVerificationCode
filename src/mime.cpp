#include "mime.h"

#include <cctype>
#include <cstring>
#include <regex>
#include <sstream>
#include <utility>

namespace {

const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

std::string qp_decode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '=' && i + 1 < s.size()) {
            if (s[i + 1] == '\n') {
                i += 1;
                continue;
            }
            if (s[i + 1] == '\r' && i + 2 < s.size() && s[i + 2] == '\n') {
                i += 2;
                continue;
            }
            if (i + 2 < s.size() && hex_value(s[i + 1]) >= 0 && hex_value(s[i + 2]) >= 0) {
                out += static_cast<char>(hex_value(s[i + 1]) * 16 + hex_value(s[i + 2]));
                i += 2;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

std::pair<std::string, std::string> split_part(const std::string& raw) {
    size_t p = raw.find("\r\n\r\n");
    size_t skip = 4;
    if (p == std::string::npos) {
        p = raw.find("\n\n");
        skip = 2;
    }
    if (p == std::string::npos) return {raw, {}};
    return {raw.substr(0, p), raw.substr(p + skip)};
}

std::string header(const std::string& headers, const std::string& name) {
    static const std::regex fold(R"(\r?\n[ \t]+)");
    std::istringstream in(std::regex_replace(headers, fold, " "));
    std::string want = lower(name) + ":";
    std::string line;
    while (std::getline(in, line)) {
        if (lower(line.substr(0, want.size())) == want) return trim(line.substr(want.size()));
    }
    return {};
}

std::string decode_words(const std::string& s) {
    static const std::regex word(R"(=\?([^?]+)\?([BbQq])\?([^?]*)\?=)");
    std::string out;
    size_t last = 0;
    bool prev_encoded = false;
    for (std::sregex_iterator it(s.begin(), s.end(), word), end; it != end; ++it) {
        auto pos = static_cast<size_t>(it->position());
        std::string gap = s.substr(last, pos - last);
        if (!(prev_encoded && trim(gap).empty())) out += gap;
        std::string text = (*it)[3].str();
        if ((*it)[2].str() == "B" || (*it)[2].str() == "b") {
            out += base64_decode(text);
        } else {
            for (auto& c : text) if (c == '_') c = ' ';
            out += qp_decode(text);
        }
        last = pos + static_cast<size_t>(it->length());
        prev_encoded = true;
    }
    return out + s.substr(last);
}

std::string entity(const std::string& name) {
    if (name == "nbsp") return " ";
    if (name == "amp") return "&";
    if (name == "lt") return "<";
    if (name == "gt") return ">";
    if (name == "quot") return "\"";
    if (name.size() > 1 && name[0] == '#' && std::isdigit(static_cast<unsigned char>(name[1]))) {
        int v = std::atoi(name.c_str() + 1);
        if (v > 0 && v < 128) return std::string(1, static_cast<char>(v));
    }
    return " ";
}

std::string strip_html(const std::string& s) {
    std::string low = lower(s);
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '<') {
            for (const char* skip : {"style", "script"}) {
                if (low.compare(i + 1, std::strlen(skip), skip) == 0) {
                    size_t end = low.find(std::string("</") + skip, i);
                    if (end != std::string::npos) i = end;
                    break;
                }
            }
            size_t close = s.find('>', i);
            if (close == std::string::npos) break;
            i = close + 1;
            out += ' ';
            continue;
        }
        if (s[i] == '&') {
            size_t semi = s.find(';', i);
            if (semi != std::string::npos && semi - i <= 8) {
                out += entity(s.substr(i + 1, semi - i - 1));
                i = semi + 1;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}

void walk(const std::string& raw, std::string& plain, std::string& html, int depth) {
    if (depth > 10) return;
    auto [headers, body] = split_part(raw);
    std::string content_type = header(headers, "Content-Type");
    std::string type = content_type.empty() ? "text/plain" : lower(content_type);

    if (type.starts_with("multipart/")) {
        static const std::regex boundary(R"re(boundary="?([^";]+)"?)re", std::regex::ECMAScript | std::regex::icase);
        std::smatch m;
        if (!std::regex_search(content_type, m, boundary)) return;
        std::string delim = "--" + m[1].str();
        size_t pos = body.find(delim);
        while (pos != std::string::npos) {
            pos += delim.size();
            if (body.compare(pos, 2, "--") == 0) break;
            size_t next = body.find("\n" + delim, pos);
            std::string part = body.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
            size_t start = part.find('\n');
            walk(start == std::string::npos ? std::string() : part.substr(start + 1), plain, html, depth + 1);
            pos = next == std::string::npos ? std::string::npos : next + 1;
        }
        return;
    }

    bool is_html = type.starts_with("text/html");
    if (!is_html && !type.starts_with("text/plain")) return;
    std::string encoding = lower(header(headers, "Content-Transfer-Encoding"));
    std::string text = encoding.find("base64") != std::string::npos             ? base64_decode(body)
                       : encoding.find("quoted-printable") != std::string::npos ? qp_decode(body)
                                                                                : body;
    (is_html ? html : plain) += text + "\n";
}

}

std::string base64_encode(std::string_view in) {
    std::string out;
    unsigned val = 0;
    int bits = -6;
    for (unsigned char c : in) {
        val = (val << 8) + c;
        bits += 8;
        while (bits >= 0) {
            out += kB64[(val >> bits) & 0x3F];
            bits -= 6;
        }
    }
    if (bits > -6) out += kB64[((val << 8) >> (bits + 8)) & 0x3F];
    while (out.size() % 4) out += '=';
    return out;
}

std::string base64_decode(std::string_view in) {
    std::string out;
    unsigned val = 0;
    int bits = -8;
    for (unsigned char c : in) {
        if (c == '=') break;
        const char* p = c ? std::strchr(kB64, c) : nullptr;
        if (!p) continue;
        val = (val << 6) + static_cast<unsigned>(p - kB64);
        bits += 6;
        if (bits >= 0) {
            out += static_cast<char>((val >> bits) & 0xFF);
            bits -= 8;
        }
    }
    return out;
}

MailText parse_mail(const std::string& raw) {
    auto [headers, body] = split_part(raw);
    std::string plain;
    std::string html;
    walk(raw, plain, html, 0);
    return {decode_words(header(headers, "Subject")), plain.empty() ? strip_html(html) : plain};
}
