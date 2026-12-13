#include "imap.h"

#include "mime.h"

#include <regex>

using namespace std::chrono;

void ImapClient::connect() {
    sock_.connect("outlook.office365.com", "993");
    auto greeting = sock_.read_line(seconds(30));
    if (!greeting || !greeting->starts_with("* OK")) throw ImapError("unexpected IMAP greeting");
}

std::string ImapClient::next_tag() { return "A" + std::to_string(++tag_); }

ImapClient::Response ImapClient::read_response() {
    static const std::regex literal(R"(\{(\d+)\}$)");
    Response r;
    for (;;) {
        auto line = sock_.read_line(seconds(60));
        if (!line) throw ImapError("IMAP server stopped responding");
        std::smatch m;
        if (std::regex_search(*line, m, literal)) {
            r.text += line->substr(0, static_cast<size_t>(m.position()));
            r.literals.push_back(sock_.read_exact(std::stoul(m[1].str()), seconds(60)));
            continue;
        }
        r.text += *line;
        return r;
    }
}

std::vector<ImapClient::Response> ImapClient::command(const std::string& cmd) {
    std::string tag = next_tag();
    sock_.write(tag + " " + cmd + "\r\n");
    std::vector<Response> untagged;
    for (;;) {
        auto r = read_response();
        if (r.text.starts_with(tag + " ")) {
            if (r.text.compare(tag.size() + 1, 2, "OK") != 0) throw ImapError(r.text);
            return untagged;
        }
        if (r.text.starts_with("+")) {
            sock_.write("\r\n");
            continue;
        }
        untagged.push_back(std::move(r));
    }
}

void ImapClient::authenticate(const std::string& email, const std::string& token) {
    std::string sasl = "user=" + email + "\x01" + "auth=Bearer " + token + "\x01\x01";
    try {
        command("AUTHENTICATE XOAUTH2 " + base64_encode(sasl));
    } catch (const ImapError& e) {
        throw Unauthorized(std::string("IMAP sign-in rejected: ") + e.what());
    }
}

unsigned long ImapClient::select_inbox() {
    static const std::regex uidnext(R"(\[UIDNEXT (\d+)\])");
    for (const auto& r : command("SELECT INBOX")) {
        std::smatch m;
        if (std::regex_search(r.text, m, uidnext)) return std::stoul(m[1].str());
    }
    throw ImapError("server did not report UIDNEXT");
}

bool ImapClient::idle(minutes max) {
    std::string tag = next_tag();
    sock_.write(tag + " IDLE\r\n");
    bool got = false;
    for (;;) {
        auto r = read_response();
        if (r.text.starts_with("+")) break;
        if (r.text.starts_with(tag + " ")) throw ImapError("IDLE rejected: " + r.text);
        if (r.text.find(" EXISTS") != std::string::npos) got = true;
    }
    auto deadline = steady_clock::now() + max;
    while (!got && steady_clock::now() < deadline) {
        auto line = sock_.read_line(seconds(30));
        if (line && line->find(" EXISTS") != std::string::npos) got = true;
    }
    sock_.write("DONE\r\n");
    for (;;) {
        auto r = read_response();
        if (r.text.starts_with(tag + " ")) {
            if (r.text.compare(tag.size() + 1, 2, "OK") != 0) throw ImapError(r.text);
            return got;
        }
        if (r.text.find(" EXISTS") != std::string::npos) got = true;
    }
}

std::vector<ImapMessage> ImapClient::fetch_after(unsigned long uid) {
    static const std::regex uid_re(R"(UID (\d+))");
    std::vector<ImapMessage> out;
    for (auto& r : command("UID FETCH " + std::to_string(uid + 1) + ":* (UID BODY.PEEK[]<0.300000>)")) {
        std::smatch m;
        if (r.literals.empty() || !std::regex_search(r.text, m, uid_re)) continue;
        unsigned long u = std::stoul(m[1].str());
        if (u > uid) out.push_back({u, std::move(r.literals[0])});
    }
    return out;
}
