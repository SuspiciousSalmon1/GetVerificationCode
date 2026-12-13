#include "auth.h"

#include "http.h"

#include <windows.h>
#include <wincrypt.h>

#include <condition_variable>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <mutex>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <utility>
#include <vector>

using json = nlohmann::json;
using namespace std::chrono;

namespace {

const std::wstring kAuthority = L"https://login.microsoftonline.com/consumers/oauth2/v2.0/";
const std::string kScope = "https://outlook.office.com/IMAP.AccessAsUser.All offline_access";
const std::vector<std::wstring> kFormHeaders = {L"Content-Type: application/x-www-form-urlencoded"};

std::string form(std::initializer_list<std::pair<std::string, std::string>> fields) {
    std::string out;
    for (const auto& [k, v] : fields) {
        if (!out.empty()) out += '&';
        out += url_encode(k) + '=' + url_encode(v);
    }
    return out;
}

std::string field(const json& j, const char* key) {
    if (!j.is_object()) return {};
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

int number(const json& j, const char* key, int fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    return it != j.end() && it->is_number_integer() ? it->get<int>() : fallback;
}

}

bool interruptible_sleep(std::stop_token st, seconds d) {
    std::mutex m;
    std::condition_variable_any cv;
    std::unique_lock lock(m);
    cv.wait_for(lock, st, d, [] { return false; });
    return !st.stop_requested();
}

Auth::Auth(std::string client_id, const std::filesystem::path& data_dir)
    : client_id_(std::move(client_id)), token_path_(data_dir / "token.bin") {}

std::string Auth::access_token(std::stop_token st, const Prompt& prompt) {
    if (!access_token_.empty() && steady_clock::now() < expires_) return access_token_;
    if (refresh_token_.empty()) load_refresh_token();
    if (!refresh_token_.empty() && refresh()) return access_token_;
    device_code_login(st, prompt);
    return access_token_;
}

void Auth::invalidate() { access_token_.clear(); }

bool Auth::refresh() {
    auto r = http_request(L"POST", kAuthority + L"token", kFormHeaders,
                          form({{"client_id", client_id_},
                                {"grant_type", "refresh_token"},
                                {"refresh_token", refresh_token_},
                                {"scope", kScope}}));
    if (r.status == 200) {
        store_tokens(r.body);
        return true;
    }
    if (r.status == 400 || r.status == 401) {
        refresh_token_.clear();
        std::error_code ec;
        std::filesystem::remove(token_path_, ec);
        return false;
    }
    throw std::runtime_error("token refresh failed: HTTP " + std::to_string(r.status));
}

void Auth::device_code_login(std::stop_token st, const Prompt& prompt) {
    auto r = http_request(L"POST", kAuthority + L"devicecode", kFormHeaders,
                          form({{"client_id", client_id_}, {"scope", kScope}}));
    auto j = json::parse(r.body, nullptr, false);
    if (r.status != 200) throw std::runtime_error("sign-in request failed: " + field(j, "error_description"));

    std::string device_code = field(j, "device_code");
    prompt({widen(field(j, "user_code")), widen(field(j, "verification_uri"))});

    seconds interval(number(j, "interval", 5));
    auto deadline = steady_clock::now() + seconds(number(j, "expires_in", 900));
    while (steady_clock::now() < deadline) {
        if (!interruptible_sleep(st, interval)) throw std::runtime_error("sign-in cancelled");
        auto t = http_request(L"POST", kAuthority + L"token", kFormHeaders,
                              form({{"client_id", client_id_},
                                    {"grant_type", "urn:ietf:params:oauth:grant-type:device_code"},
                                    {"device_code", device_code}}));
        if (t.status == 200) {
            store_tokens(t.body);
            return;
        }
        auto e = json::parse(t.body, nullptr, false);
        auto err = field(e, "error");
        if (err == "slow_down") {
            interval += seconds(5);
        } else if (err != "authorization_pending") {
            throw std::runtime_error("sign-in failed: " + field(e, "error_description"));
        }
    }
    throw std::runtime_error("sign-in code expired");
}

void Auth::store_tokens(const std::string& body) {
    auto j = json::parse(body);
    access_token_ = field(j, "access_token");
    expires_ = steady_clock::now() + seconds(number(j, "expires_in", 3600) - 120);
    if (auto rt = field(j, "refresh_token"); !rt.empty()) {
        refresh_token_ = rt;
        save_refresh_token();
    }
}

void Auth::save_refresh_token() const {
    DATA_BLOB in{static_cast<DWORD>(refresh_token_.size()),
                 reinterpret_cast<BYTE*>(const_cast<char*>(refresh_token_.data()))};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"GetVerificationCode", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return;
    std::ofstream(token_path_, std::ios::binary).write(reinterpret_cast<const char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
}

void Auth::load_refresh_token() {
    std::ifstream f(token_path_, std::ios::binary);
    if (!f) return;
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    DATA_BLOB in{static_cast<DWORD>(data.size()), reinterpret_cast<BYTE*>(data.data())};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return;
    refresh_token_.assign(reinterpret_cast<char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
}
