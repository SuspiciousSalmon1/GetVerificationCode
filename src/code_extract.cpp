#include "code_extract.h"

#include <algorithm>
#include <limits>
#include <regex>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct Candidate {
    size_t start;
    size_t end;
    std::string text;
    bool alnum;
};

bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool clean_edges(const std::string& t, size_t s, size_t e) {
    constexpr std::string_view hard = "$/=?&#+@_%\\";
    constexpr std::string_view soft = ".,:-";
    if (s > 0) {
        char p = t[s - 1];
        if (hard.find(p) != std::string_view::npos || p == '\xA3' || p == '\xAC') return false;
        if (soft.find(p) != std::string_view::npos && s > 1 && is_digit(t[s - 2])) return false;
    }
    if (e < t.size()) {
        char n = t[e];
        if (hard.find(n) != std::string_view::npos) return false;
        if (soft.find(n) != std::string_view::npos && e + 1 < t.size() && is_digit(t[e + 1])) return false;
    }
    return true;
}

bool looks_like_year(const std::string& c) {
    return c.size() == 4 && (c.starts_with("19") || c.starts_with("20"));
}

std::vector<Candidate> candidates(const std::string& t) {
    static const std::regex digits(R"(\b\d{4,8}\b)");
    static const std::regex mixed(R"(\b(?=[A-Z0-9]*\d)(?=[A-Z0-9]*[A-Z])[A-Z0-9]{6,8}\b)");
    std::vector<Candidate> out;
    for (const std::regex* re : {&digits, &mixed}) {
        for (std::sregex_iterator it(t.begin(), t.end(), *re), end; it != end; ++it) {
            auto s = static_cast<size_t>(it->position());
            auto e = s + static_cast<size_t>(it->length());
            std::string c = it->str();
            if (!clean_edges(t, s, e) || looks_like_year(c)) continue;
            out.push_back({s, e, std::move(c), re == &mixed});
        }
    }
    return out;
}

std::vector<std::pair<size_t, size_t>> keyword_spans(const std::string& t) {
    static const std::regex kw(
        R"(\b(codes?|verification|verify|otp|passcode|one-time|pin|2fa|two-factor|authentication|security)\b)",
        std::regex::ECMAScript | std::regex::icase);
    std::vector<std::pair<size_t, size_t>> out;
    for (std::sregex_iterator it(t.begin(), t.end(), kw), end; it != end; ++it) {
        auto s = static_cast<size_t>(it->position());
        out.emplace_back(s, s + static_cast<size_t>(it->length()));
    }
    return out;
}

}

std::optional<std::string> extract_code(const std::string& subject, const std::string& body) {
    std::string text = subject + "\n" + body.substr(0, 8000);
    auto keywords = keyword_spans(text);

    std::optional<std::string> best;
    size_t best_score = std::numeric_limits<size_t>::max();
    for (const auto& c : candidates(text)) {
        size_t dist = std::numeric_limits<size_t>::max();
        for (auto [ks, ke] : keywords) {
            size_t d = ks >= c.end ? ks - c.end : c.start >= ke ? c.start - ke : 0;
            dist = std::min(dist, d);
        }
        if (dist > 80) continue;
        size_t score = dist + (c.text.size() == 6 ? 0 : 5) + (c.alnum ? 10 : 0);
        if (score < best_score) {
            best_score = score;
            best = c.text;
        }
    }
    if (best) return best;

    static const std::regex six(R"(\b\d{6}\b)");
    for (std::sregex_iterator it(subject.begin(), subject.end(), six), end; it != end; ++it) {
        auto s = static_cast<size_t>(it->position());
        if (clean_edges(subject, s, s + 6)) return it->str();
    }
    return std::nullopt;
}
