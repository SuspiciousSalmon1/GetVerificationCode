#include "notify.h"

#include <cstring>

bool copy_to_clipboard(HWND owner, const std::wstring& text) {
    bool opened = false;
    for (int i = 0; i < 10 && !(opened = OpenClipboard(owner) != FALSE); ++i) Sleep(30);
    if (!opened) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    bool ok = false;
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        std::memcpy(GlobalLock(mem), text.c_str(), bytes);
        GlobalUnlock(mem);
        ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
        if (!ok) GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

TrayIcon::TrayIcon(HWND hwnd, UINT callback_message) {
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd;
    nid_.uID = 1;
    nid_.uCallbackMessage = callback_message;
    nid_.hIcon = LoadIconW(nullptr, IDI_INFORMATION);
    wcsncpy_s(nid_.szTip, L"GetVerificationCode", _TRUNCATE);
    add();
}

TrayIcon::~TrayIcon() {
    nid_.uFlags = 0;
    Shell_NotifyIconW(NIM_DELETE, &nid_);
}

void TrayIcon::add() {
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    Shell_NotifyIconW(NIM_ADD, &nid_);
    nid_.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid_);
}

void TrayIcon::set_tip(const std::wstring& tip) {
    nid_.uFlags = NIF_TIP | NIF_SHOWTIP;
    wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void TrayIcon::balloon(const std::wstring& title, const std::wstring& text) {
    nid_.uFlags = NIF_INFO;
    wcsncpy_s(nid_.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid_.szInfo, text.empty() ? L" " : text.c_str(), _TRUNCATE);
    nid_.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}
