# GetVerificationCode
Copies verification codes from email automatically so they can be pasted.

A small Windows tray app that checks your Outlook.com / Hotmail inbox every 5 seconds through Microsoft Graph. When a new email contains a verification code, the code is copied to the clipboard and a notification appears.

## One-time setup

1. Sign in at https://entra.microsoft.com with your Microsoft account and open **App registrations → New registration**.
   - Name: anything, e.g. `GetVerificationCode`
   - Supported account types: **Personal Microsoft accounts only**
   - Redirect URI: leave empty
2. In the new app, open **Authentication** and set **Allow public client flows** to **Yes**. Save.
3. Open **API permissions → Add a permission → Microsoft Graph → Delegated permissions**, add **Mail.Read**.
4. Copy the **Application (client) ID** from the Overview page into `%LOCALAPPDATA%\GetVerificationCode\config.json`:

   ```json
   { "client_id": "00000000-0000-0000-0000-000000000000" }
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

Start `build\Release\GetVerificationCode.exe`. On first run a browser opens at the Microsoft device login page and the sign-in code is already on your clipboard: paste it, sign in, and accept the Mail.Read permission. After that the app keeps a refresh token (encrypted with Windows DPAPI) in `%LOCALAPPDATA%\GetVerificationCode\token.bin`, so later runs need no sign-in.

Right-click the tray icon and choose **Quit** to exit. Hover over it to see its status.

To start it at login, press `Win+R`, type `shell:startup`, and put a shortcut to the exe in that folder.
