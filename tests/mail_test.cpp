#include "code_extract.h"
#include "mime.h"

#include <cstdio>
#include <optional>
#include <string>

namespace {

int failures = 0;

void expect(const char* name, const std::optional<std::string>& got, const std::optional<std::string>& want) {
    if (got == want) return;
    std::printf("FAIL %s: got '%s', want '%s'\n", name, got.value_or("<none>").c_str(),
                want.value_or("<none>").c_str());
    ++failures;
}

std::optional<std::string> code_from(const std::string& raw) {
    auto mail = parse_mail(raw);
    return extract_code(mail.subject, mail.body);
}

}

int main() {
    expect("microsoft",
           extract_code("Microsoft account security code",
                        "Please use the following security code for the Microsoft account ab***@outlook.com.\n\n"
                        "Security code: 482913\n\nIf you don't recognize the account, you can click here."),
           "482913");
    expect("google", extract_code("G-731204 is your Google verification code", ""), "731204");
    expect("bank",
           extract_code("Your sign-in request",
                        "Your one-time passcode is 5521. It expires in 10 minutes. "
                        "Call 1-800-555-0199 if this wasn't you. Copyright 2026 Bank"),
           "5521");
    expect("alphanumeric", extract_code("Verify your email", "Your verification code is K7Q2ZP"), "K7Q2ZP");
    expect("nearest", extract_code("Login", "Your code is 112233. Ref 998877 in account 2024"), "112233");
    expect("no code",
           extract_code("Your order has shipped",
                        "Order total $1234.50, track it at https://x.com/track?id=99887766"),
           std::nullopt);
    expect("subject fallback", extract_code("639201", "Welcome back"), "639201");

    expect("base64 roundtrip", base64_decode(base64_encode("user=a@b.c\x01" "auth=Bearer x\x01\x01")),
           std::string("user=a@b.c\x01" "auth=Bearer x\x01\x01"));
    expect("encoded subject", parse_mail("Subject: =?UTF-8?B?WW91ciBjb2Rl?=\r\n\r\nhi").subject, "Your code");

    std::string multipart =
        "Subject: Sign-in\r\n"
        "Content-Type: multipart/alternative;\r\n boundary=\"XYZ\"\r\n\r\n"
        "--XYZ\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Transfer-Encoding: quoted-printable\r\n\r\n"
        "Your verification code is 7=\r\n24913\r\n"
        "--XYZ\r\n"
        "Content-Type: text/html\r\n\r\n"
        "<p>ignored 111111</p>\r\n"
        "--XYZ--\r\n";
    expect("multipart quoted-printable", code_from(multipart), "724913");

    std::string html = "<html><style>.a{color:#123456}</style><p>Your code&nbsp;is <b>908172</b></p></html>";
    std::string html_only =
        "Subject: Sign in\r\n"
        "Content-Type: text/html; charset=utf-8\r\n"
        "Content-Transfer-Encoding: base64\r\n\r\n" +
        base64_encode(html) + "\r\n";
    expect("html base64", code_from(html_only), "908172");

    if (failures == 0) std::puts("all passed");
    return failures == 0 ? 0 : 1;
}
