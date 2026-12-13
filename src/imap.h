#pragma once

#include "tls.h"

#include <chrono>
#include <stdexcept>
#include <string>
#include <vector>

struct ImapError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Unauthorized : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct ImapMessage {
    unsigned long uid;
    std::string raw;
};

class ImapClient {
public:
    void connect();
    void authenticate(const std::string& email, const std::string& token);
    unsigned long select_inbox();
    bool idle(std::chrono::minutes max);
    std::vector<ImapMessage> fetch_after(unsigned long uid);
    void abort() { sock_.abort(); }

private:
    struct Response {
        std::string text;
        std::vector<std::string> literals;
    };

    Response read_response();
    std::vector<Response> command(const std::string& cmd);
    std::string next_tag();

    TlsSocket sock_;
    unsigned tag_ = 0;
};
