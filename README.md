# GetVerificationCode
Copies verification codes from email automatically so they can be pasted.

A small Windows tray app that keeps an IMAP IDLE connection open to your Outlook.com / Hotmail inbox. The server notifies it the moment a new email arrives; if that email contains a verification code, the code is copied to the clipboard and a notification appears. There is no polling.

## One-time setup

1. Sign in at https://entra.microsoft.com with your Microsoft account and open **App registrations → New registration**.
   - Name: anything, e.g. `GetVerificationCode`
   - Supported account types: **Personal Microsoft accounts only**
   - Redirect URI: leave empty
2. In the new app, open **Authentication** and set **Allow public client flows** to **Yes**. Save.
3. Open **API permissions → Add a permission → Microsoft Graph → Delegated permissions**, add **IMAP.AccessAsUser.All**.
4. Fill in `%LOCALAPPDATA%\GetVerificationCode\config.json` with the **Application (client) ID** from the app's Overview page and your Outlook.com address:

   ```json
   { "client_id": "00000000-0000-0000-0000-000000000000", "email": "you@outlook.com" }
   ```

   The first run creates this file and opens it for you if it is missing.

## Build

Requires CMake and either Visual Studio 2022+ with the "Desktop development with C++" workload, or MSYS2 UCRT64 (`pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja`, then add `-G Ninja` to the first command).

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
```

## Run

Start `GetVerificationCode.exe` (in `build\Release\` with Visual Studio, `build\` with Ninja). On first run a browser opens at the Microsoft device login page and the sign-in code is already on your clipboard: paste it, sign in, and accept the permission. After that the app keeps a refresh token (encrypted with Windows DPAPI) in `%LOCALAPPDATA%\GetVerificationCode\token.bin`, so later runs need no sign-in.

Right-click the tray icon and choose **Quit** to exit. Hover over it to see its status. If the connection drops (sleep, network change) it reconnects by itself and picks up any mail that arrived in between.

To start it at login, press `Win+R`, type `shell:startup`, and put a shortcut to the exe in that folder.
