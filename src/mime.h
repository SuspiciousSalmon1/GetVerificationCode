#pragma once

#include <string>
#include <string_view>

struct MailText {
    std::string subject;
    std::string body;
};

MailText parse_mail(const std::string& raw);
std::string base64_encode(std::string_view in);
std::string base64_decode(std::string_view in);
