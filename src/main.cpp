#include "auth.h"
#include "code_extract.h"
#include "http.h"
#include "imap.h"
#include "mime.h"
#include "notify.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>

namespace fs = std::filesystem;
using namespace std::chrono;

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_NOTICE = WM_APP + 2;
constexpr UINT WM_STATUS = WM_APP + 3;
constexpr UINT ID_QUIT = 1;

struct Notice {
    std::wstring title;
    std::wstring text;
    std::wstring clip;
};

struct Config {
    std::string client_id;
    std::string email;
};

const GUID kDisplayState = {0x6fe69556, 0x704a, 0x47a0, {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};

HWND g_hwnd = nullptr;
TrayIcon* g_tray = nullptr;
UINT g_taskbar_created = 0;
bool g_display_on = true;
std::mutex g_conn_mutex;
ImapClient* g_conn = nullptr;
std::atomic<bool> g_reconnect{false};

struct ConnectionRegistration {
    explicit ConnectionRegistration(ImapClient* c) {
        std::lock_guard lock(g_conn_mutex);
        g_conn = c;
    }
    ~ConnectionRegistration() {
        std::lock_guard lock(g_conn_mutex);
        g_conn = nullptr;
    }
    ConnectionRegistration(const ConnectionRegistration&) = delete;
    ConnectionRegistration& operator=(const ConnectionRegistration&) = delete;
};

void reconnect_now() {
    std::lock_guard lock(g_conn_mutex);
    if (!g_conn) return;
    g_reconnect = true;
    g_conn->abort();
}

template <class T>
void post(UINT msg, T value) {
    auto* p = new T(std::move(value));
    if (!PostMessageW(g_hwnd, msg, 0, reinterpret_cast<LPARAM>(p))) delete p;
}

fs::path data_dir() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    fs::path base = n > 0 && n < MAX_PATH ? fs::path(buf) : fs::temp_directory_path();
    return base / L"GetVerificationCode";
}

Config read_config(const fs::path& dir) {
    fs::create_directories(dir);
    auto cfg = dir / "config.json";
    if (!fs::exists(cfg)) std::ofstream(cfg) << "{\n  \"client_id\": \"\",\n  \"email\": \"\"\n}\n";
    std::ifstream f(cfg);
    auto j = nlohmann::json::parse(f, nullptr, false);
    auto str = [&](const char* key) {
        if (!j.is_object()) return std::string();
        auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    return {str("client_id"), str("email")};
}

void handle(const ImapMessage& m) {
    auto mail = parse_mail(m.raw);
    if (auto code = extract_code(mail.subject, mail.body)) {
        post(WM_NOTICE, Notice{L"Code " + widen(*code) + L" copied", widen(mail.subject), widen(*code)});
    }
}

void watch_loop(std::stop_token st, Auth& auth, const std::string& email) {
    Prompt prompt = [](const DeviceCodePrompt& p) {
        ShellExecuteW(nullptr, L"open", p.verification_uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        post(WM_NOTICE, Notice{L"Sign in to Outlook",
                               L"Enter " + p.user_code + L" in the browser (already copied)", p.user_code});
    };
    std::optional<unsigned long> last;
    seconds backoff(5);
    while (!st.stop_requested()) {
        try {
            auto token = auth.access_token(st, prompt);
            ImapClient imap;
            ConnectionRegistration registration(&imap);
            std::stop_callback cancel(st, [&] { imap.abort(); });
            imap.connect();
            try {
                imap.authenticate(email, token);
            } catch (const Unauthorized&) {
                auth.invalidate();
                imap.authenticate(email, auth.access_token(st, prompt));
            }
            unsigned long next = imap.select_inbox();
            if (last) {
                for (const auto& m : imap.fetch_after(*last)) {
                    last = std::max(*last, m.uid);
                    handle(m);
                }
            } else {
                last = next - 1;
            }
            post(WM_STATUS, std::wstring(L"GetVerificationCode: waiting for mail"));
            backoff = seconds(5);
            while (!st.stop_requested()) {
                if (!imap.idle(minutes(10))) continue;
                for (const auto& m : imap.fetch_after(*last)) {
                    last = std::max(*last, m.uid);
                    handle(m);
                }
            }
        } catch (const std::exception& e) {
            if (st.stop_requested()) break;
            if (g_reconnect.exchange(false)) continue;
            post(WM_STATUS, L"GetVerificationCode: " + widen(e.what()));
            interruptible_sleep(st, backoff);
            backoff = std::min(backoff * 2, seconds(300));
        }
    }
}

void show_menu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_QUIT, L"Quit");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NOTICE: {
        std::unique_ptr<Notice> n(reinterpret_cast<Notice*>(lp));
        if (!n->clip.empty()) copy_to_clipboard(hwnd, n->clip);
        g_tray->balloon(n->title, n->text);
        return 0;
    }
    case WM_STATUS: {
        std::unique_ptr<std::wstring> s(reinterpret_cast<std::wstring*>(lp));
        g_tray->set_tip(*s);
        return 0;
    }
    case WM_TRAY:
        if (LOWORD(lp) == WM_CONTEXTMENU || LOWORD(lp) == WM_RBUTTONUP) show_menu(hwnd);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == ID_QUIT) DestroyWindow(hwnd);
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            reconnect_now();
        } else if (wp == PBT_POWERSETTINGCHANGE) {
            auto* s = reinterpret_cast<POWERBROADCAST_SETTING*>(lp);
            if (IsEqualGUID(s->PowerSetting, kDisplayState) && s->DataLength == sizeof(DWORD)) {
                bool on = *reinterpret_cast<DWORD*>(s->Data) != 0;
                if (on && !g_display_on) reconnect_now();
                g_display_on = on;
            }
        }
        return TRUE;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    if (msg == g_taskbar_created && g_tray) {
        g_tray->add();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\GetVerificationCode");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    auto dir = data_dir();
    auto config = read_config(dir);
    if (config.client_id.empty() || config.email.empty()) {
        auto cfg = (dir / "config.json").wstring();
        MessageBoxW(nullptr,
                    (L"Put your Azure app's client ID and your Outlook.com address in:\n" + cfg +
                     L"\n\nSee the README for how to register the app.")
                        .c_str(),
                    L"GetVerificationCode", MB_ICONINFORMATION);
        ShellExecuteW(nullptr, L"open", L"notepad.exe", cfg.c_str(), nullptr, SW_SHOWNORMAL);
        return 1;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"GetVerificationCodeWindow";
    RegisterClassW(&wc);
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"GetVerificationCode", 0, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    g_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    HPOWERNOTIFY display_notify = RegisterPowerSettingNotification(g_hwnd, &kDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);

    TrayIcon tray(g_hwnd, WM_TRAY);
    g_tray = &tray;
    Auth auth(config.client_id, dir);
    {
        std::jthread watcher([&](std::stop_token st) { watch_loop(st, auth, config.email); });
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    g_tray = nullptr;
    if (display_notify) UnregisterPowerSettingNotification(display_notify);
    CloseHandle(mutex);
    return 0;
}
