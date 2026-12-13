#pragma once

#include <windows.h>
#include <shellapi.h>

#include <string>

bool copy_to_clipboard(HWND owner, const std::wstring& text);

class TrayIcon {
public:
    TrayIcon(HWND hwnd, UINT callback_message);
    ~TrayIcon();
    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    void add();
    void set_tip(const std::wstring& tip);
    void balloon(const std::wstring& title, const std::wstring& text);

private:
    NOTIFYICONDATAW nid_{};
};
