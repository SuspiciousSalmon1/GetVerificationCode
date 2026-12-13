#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>

struct DeviceCodePrompt {
    std::wstring user_code;
    std::wstring verification_uri;
};

using Prompt = std::function<void(const DeviceCodePrompt&)>;

bool interruptible_sleep(std::stop_token st, std::chrono::seconds d);

class Auth {
public:
    Auth(std::string client_id, const std::filesystem::path& data_dir);
    std::string access_token(std::stop_token st, const Prompt& prompt);
    void invalidate();

private:
    bool refresh();
    void device_code_login(std::stop_token st, const Prompt& prompt);
    void store_tokens(const std::string& body);
    void save_refresh_token() const;
    void load_refresh_token();

    std::string client_id_;
    std::filesystem::path token_path_;
    std::string access_token_;
    std::string refresh_token_;
    std::chrono::steady_clock::time_point expires_{};
};
