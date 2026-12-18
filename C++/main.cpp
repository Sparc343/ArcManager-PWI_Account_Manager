// ArcManager - native Win32 account manager (resizable window, scrolling list, background image).
// Build as 32-bit with the w64devkit "x86" kit to run on Windows XP .. Windows 11.
// Uses only APIs that exist on Windows XP. No .NET, no PowerShell, no runtime DLLs.

#define WINVER 0x0501
#define _WIN32_WINNT 0x0501
#define _WIN32_IE 0x0600
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <tlhelp32.h>
#include <commctrl.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>
#include <atomic>
#include <chrono>
#include <thread>

#include "resource.h"
#include "mdview/mdview.h"

static const wchar_t* kAppVersion = L"" APP_VERSION_TEXT;   // version text: edit it in resource.h

#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER 0x1501
#endif
#ifndef ICC_STANDARD_CLASSES
#define ICC_STANDARD_CLASSES 0x00004000
#endif
#ifndef ICC_BAR_CLASSES
#define ICC_BAR_CLASSES 0x00000004
#endif

// ------------------------------------------------------------------ constants
static const COLORREF cBg     = RGB(24, 24, 28);
static const COLORREF cBox    = RGB(38, 38, 44);
static const COLORREF cWhite  = RGB(235, 235, 235);
static const COLORREF cGray   = RGB(140, 140, 150);
static const COLORREF cRed    = RGB(230, 30, 60);
static const COLORREF cGreen  = RGB(80, 200, 120);
static const COLORREF cAmber  = RGB(240, 170, 60);
static const COLORREF cStopBg = RGB(70, 70, 80);
static const COLORREF cUpdateGreen = RGB(40, 150, 75);   // the Update Client button

enum {
    ID_TITLE = 800, ID_HDR1, ID_HDR2, ID_HDR3, ID_BLANKHINT, ID_STORAGEHINT, ID_VERSION,
    ID_ADD = 810, ID_SHOWPW = 811, ID_GEAR = 812, ID_LOG = 813, ID_IMPORT = 814, ID_EXPORT = 815, ID_MODE = 816, ID_UPDATE = 817, ID_F1HINT = 818, ID_STOPALL = 819,
    ID_TIMER = 1, ID_BGTIMER = 2, ID_PRIVTIMER = 3, ID_MARQUEE = 4, ID_TOOLHIDE = 5,
    ID_ROW_BASE = 1000
};
enum { K_USER = 0, K_PASS, K_NOTES, K_SIGN, K_STOP, K_STATUS, K_DEL, K_GRIP };   // K_GRIP = the drag handle (three lines) at the left of every row
static inline int RowId(int row, int kind) { return ID_ROW_BASE + row * 10 + kind; }

typedef std::vector<DWORD> PidList;

// ------------------------------------------------------------------ settings
struct Settings {
    std::wstring arcPath, patcherPath, patcherFlags;   // patcherPath: the game's launcher / patcher opened by the Update Client button (official game)
    bool autoFill, confirmStop, killArcOnStart, debugLog, showStorageHint, renameWindows;
    int usernameFocusTabs, fieldSeparatorTabs, loginDelayMs, minWaitSeconds, windowTimeoutSeconds;
    int timeoutSeconds, pendingTimeoutSeconds;
    int windowWidth, windowHeight;
    bool rememberSize;
    int renameDurationSeconds, statusResetSeconds;
    // ---- login pop-up and typing (official game; nothing happens with the defaults)
    bool popEsc, enterAfterPw;
    int popPresses, popPause, clearBs;
    // ---- private servers
    bool privateMode, privShowWarning, privEnterAfter, privPopupEsc;
    std::wstring privPath, privFlags, privProcNames, privPatcherPath, privPatcherFlags;   // privPatcherPath: opened by Update Client while PRIVATE is selected
    int privWindowWait, privFirstKey, privEnters, privPausePopup, privPauseStep, privTabs, privClear;
    std::wstring bgImage, bgMode;
    double bgDim;
    // ---- hidden login (official game only): signs in without ever showing Arc on screen. On by default; the
    // pop-up fields above remain as a fallback method and are only used when this is turned off.
    bool useHiddenLogin;
    int hlKeyDelayMs, hlCharDelayMs, hlPostTabDelayMs, hlPostFieldDelayMs, hlHideSettleDelayMs;
    int hlSignInTimeoutSec, hlSignInPollIntervalMs;
    int hlMainWindowInitialDelayMs, hlMainWindowTimeoutSec, hlMainWindowPollIntervalMs;
    int hlPatcherWaitTimeoutSec, hlPatcherWaitPollIntervalMs;
    // ---- clicking Start on the launcher / patcher once it appears (applies to both Launcher Modes)
    bool clickPatcherStart;
    int patcherStartPollIntervalMs, patcherStartTimeoutSec;
    // ---- Show Arc Mode only: automatically click Arc's own Play button once autofill has submitted the
    // credentials, instead of requiring the person to click it themselves (Hidden Arc Mode always does this - it
    // has to, since Arc is never shown - so there is no separate setting for it there).
    bool clickArcPlay;
};
static Settings S;

static std::wstring g_iniPath, g_configDir, g_accountsPath, g_logPath, g_prevLogPath, g_sessionPath, g_exeDir;   // accounts + session paths belong to the current mode (see ApplyModePaths)
static HINSTANCE g_hInst;
static HWND g_hwnd;
static HFONT g_font, g_fontBold, g_fontTitle, g_fontHiddenPopup, g_fontPopupSmall;
static HBRUSH g_brBg, g_brBox;
static bool g_showPw = false;

// ------------------------------------------------------------------ small helpers
static std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}
static std::wstring FromUtf8(const char* p, int len) {
    if (len <= 0) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, p, len, NULL, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, p, len, &w[0], n);
    return w;
}
static std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) b--;
    return s.substr(a, b - a);
}
static std::wstring GetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s((size_t)n, L'\0');
    if (n > 0) GetWindowTextW(h, &s[0], n + 1);
    return s;
}
static bool Has(const PidList& v, DWORD p) { return std::find(v.begin(), v.end(), p) != v.end(); }
static PidList Minus(const PidList& a, const PidList& b) {
    PidList out;
    for (size_t i = 0; i < a.size(); i++) if (!Has(b, a[i])) out.push_back(a[i]);
    return out;
}
static bool FileExists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

static bool ReadWholeFile(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD size = GetFileSize(h, NULL);
    out.assign(size, '\0');
    DWORD got = 0;
    BOOL ok = size == 0 ? TRUE : ReadFile(h, &out[0], size, &got, NULL);
    CloseHandle(h);
    if (!ok) return false;
    out.resize(got);
    return true;
}
static bool WriteWholeFile(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    BOOL ok = data.empty() ? TRUE : WriteFile(h, data.data(), (DWORD)data.size(), &put, NULL);
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);
    return ok != FALSE;
}
// Writes the data to "<file>.tmp" first and swaps it in afterwards, so a crash or power loss can never leave a half-written file.
// The previous version of the file (when it was not empty) is kept as "<file>.bak".
static bool WriteWholeFileSafe(const std::wstring& path, const std::string& data) {
    std::wstring tmp = path + L".tmp", bak = path + L".bak";
    if (!WriteWholeFile(tmp, data)) { DeleteFileW(tmp.c_str()); return false; }
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) && (fa.nFileSizeLow || fa.nFileSizeHigh)) CopyFileW(path.c_str(), bak.c_str(), FALSE);
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { DeleteFileW(tmp.c_str()); return false; }
    return true;
}

// ------------------------------------------------------------------ logging (never writes passwords)
static void Log(const std::wstring& msg) {
    if (!S.debugLog) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t ts[32];
    wsprintfW(ts, L"%02d:%02d:%02d.%03d  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    std::string line = ToUtf8(std::wstring(ts) + msg + L"\r\n");
    HANDLE h = CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    SetFilePointer(h, 0, NULL, FILE_END);
    DWORD put = 0;
    WriteFile(h, line.data(), (DWORD)line.size(), &put, NULL);
    CloseHandle(h);
}
static void ResetLog() {
    if (!S.debugLog) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t ts[64];
    wsprintfW(ts, L"%04d-%02d-%02d %02d:%02d:%02d", (int)t.wYear, (int)t.wMonth, (int)t.wDay, (int)t.wHour, (int)t.wMinute, (int)t.wSecond);
    WriteWholeFile(g_logPath, ToUtf8(L"ArcManager (C++) " + std::wstring(kAppVersion) + L" debug log - started " + std::wstring(ts) + L"\r\n"));
}
// a new log for this run; the log of the run before it is kept as debug.previous.log
static void StartNewLog() {
    if (!S.debugLog) return;
    if (FileExists(g_logPath)) CopyFileW(g_logPath.c_str(), g_prevLogPath.c_str(), FALSE);
    ResetLog();
}

// ------------------------------------------------------------------ paths + settings file
static std::wstring EnvVar(const wchar_t* name) {
    wchar_t buf[1024];
    DWORD n = GetEnvironmentVariableW(name, buf, 1024);
    return (n > 0 && n < 1024) ? std::wstring(buf, n) : std::wstring();
}
// the official game and private servers each have their own accounts list and session file
static void ApplyModePaths() {
    g_accountsPath = g_configDir + (S.privateMode ? L"\\accounts-private.txt" : L"\\accounts.txt");
    g_sessionPath = g_configDir + (S.privateMode ? L"\\session-private.txt" : L"\\session.txt");
}
static void InitPaths() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    std::wstring dir(exe);
    size_t cut = dir.find_last_of(L"\\/");
    dir = (cut == std::wstring::npos) ? L"." : dir.substr(0, cut);
    g_exeDir = dir;
    std::wstring appdata = EnvVar(L"APPDATA");
    if (appdata.empty()) appdata = dir;
    g_configDir = appdata + L"\\ArcManager";
    CreateDirectoryW(g_configDir.c_str(), NULL);
    g_accountsPath = g_configDir + L"\\accounts.txt";
    g_logPath = g_configDir + L"\\debug.log";
    g_prevLogPath = g_configDir + L"\\debug.previous.log";
    g_sessionPath = g_configDir + L"\\session.txt";
    // the settings file lives in %AppData%\ArcManager; a copy placed next to the program is used instead (portable mode)
    g_iniPath = g_configDir + L"\\ArcManager.ini";
    std::wstring portable = dir + L"\\ArcManager.ini";
    if (FileExists(portable)) g_iniPath = portable;
}
static const char* kDefaultIni =
    "; ArcManager settings.\r\n"
    "; The easiest way to change them is the gear button in the program. If you edit this file by hand,\r\n"
    "; save it and restart the program. 1 = on, 0 = off.\r\n"
    "; (A copy of this file placed next to the program is used instead of this one.)\r\n"
    "[Settings]\r\n"
    "; Full path to Arc.exe (the file must be named Arc.exe)\r\n"
    "ArcPath=C:\\Program Files (x86)\\Arc\\Arc.exe\r\n"
    "; Full path to the game's launcher / patcher. The Update Client button at the top of the main window opens it so you can update the\r\n"
    "; game client. Updates are NEVER detected automatically - you have to keep the client up to date yourself.\r\n"
    "PatcherPath=C:\\Program Files (x86)\\PWI_en\\patcher\\patcher.exe\r\n"
    "; command-line flags for that patcher (it needs arc:1 to start Arc; change it if that ever changes)\r\n"
    "PatcherFlags=arc:1\r\n"
    "; Window size. The window can also be resized by hand; RememberWindowSize=1 saves the size when you close the program.\r\n"
    "WindowWidth=1280\r\n"
    "WindowHeight=720\r\n"
    "RememberWindowSize=1\r\n"
    "AutoFill=1\r\n"
    "; Tab presses before the username box / between username and password\r\n"
    "UsernameFocusTabs=1\r\n"
    "FieldSeparatorTabs=1\r\n"
    "LoginDelayMs=3000\r\n"
    "MinWaitSeconds=6\r\n"
    "WindowTimeoutSeconds=40\r\n"
    "; Login pop-up and typing. The official game needs none of this right now (the defaults do nothing); it is here in case Arc ever shows a\r\n"
    "; message before its login page. PopupKey: enter or escape, pressed EntersBefore times (0 = none), then a pause in milliseconds\r\n"
    "PopupKey=enter\r\n"
    "EntersBefore=0\r\n"
    "PauseAfterPopupMs=1500\r\n"
    "; Backspaces pressed before typing a box, to remove old text (0 = none), and whether Enter is pressed after the password (1 = yes)\r\n"
    "ClearBackspaces=0\r\n"
    "EnterAfterPassword=1\r\n"
    "; ---- Hidden Login (official game only): signs in without Arc's window ever appearing on screen. Arc still runs and\r\n"
    "; authenticates for real, it is only kept off screen. ON by default; when OFF, the pop-up fields above are used instead.\r\n"
    "UseHiddenLogin=1\r\n"
    "; milliseconds between simulated key presses / typed characters, and short settle pauses\r\n"
    "HiddenKeyDelayMs=20\r\n"
    "HiddenCharDelayMs=20\r\n"
    "HiddenPostTabDelayMs=20\r\n"
    "HiddenPostFieldDelayMs=20\r\n"
    "HiddenHideSettleDelayMs=20\r\n"
    "; how long to wait for Arc's Sign In window, and how often to check\r\n"
    "HiddenSignInTimeoutSeconds=300\r\n"
    "HiddenSignInPollIntervalMs=1000\r\n"
    "; after submitting the login, how long to wait before looking for Arc's real main window (too soon can click an unfinished placeholder),\r\n"
    "; then how long to keep looking and how often\r\n"
    "HiddenMainWindowInitialDelayMs=1600\r\n"
    "HiddenMainWindowTimeoutSeconds=60\r\n"
    "HiddenMainWindowPollIntervalMs=1000\r\n"
    "; after clicking Play, how long to wait for the game's launcher/patcher to start, and how often to check\r\n"
    "HiddenPatcherWaitTimeoutSeconds=120\r\n"
    "HiddenPatcherWaitPollIntervalMs=1000\r\n"
    "; automatically click Start on the launcher/patcher once it appears, so sign-in truly finishes the job.\r\n"
    "; applies to both Launcher Modes (Hidden Arc Mode and Show Arc Mode)\r\n"
    "ClickPatcherStart=1\r\n"
    "PatcherStartPollIntervalMs=2000\r\n"
    "PatcherStartTimeoutSeconds=180\r\n"
    "; Show Arc Mode only: once auto-fill submits the username and password, automatically click Arc's own Play\r\n"
    "; button too, instead of requiring you to click it yourself. Hidden Arc Mode always does this on its own.\r\n"
    "ClickArcPlay=1\r\n"
    "TimeoutSeconds=300\r\n"
    "PendingTimeoutSeconds=600\r\n"
    "ConfirmStop=0\r\n"
    "KillArcOnStart=1\r\n"
    "DebugLog=1\r\n"
    "; Show a note at the bottom of the window that accounts are saved as plain text: 1 = yes, 0 = no\r\n"
    "ShowStorageHint=0\r\n"
    "; Rename each game client window to the Notes text of its row: 1 = yes\r\n"
    "RenameGameWindows=1\r\n"
    "; Windows are re-checked every second for this many seconds after a game client starts (the game opens and closes windows while loading)\r\n"
    "RenameDurationSeconds=180\r\n"
    "; Messages such as Stopped / Cancelled / Timed out go back to Idle after this many seconds (0 = never)\r\n"
    "StatusResetSeconds=30\r\n"
    "; Background image. Leave BackgroundImage blank to use background.png/jpg/jpeg/bmp/gif found next to the program or in %AppData%\\ArcManager;\r\n"
    "; if none is found, the built-in image is used.\r\n"
    "BackgroundImage=\r\n"
    "; BackgroundMode: fill (cover, cropped) | fit (whole image, bars) | stretch | tile | center\r\n"
    "BackgroundMode=fill\r\n"
    "; BackgroundDim: 0 = image as-is ... 1 = black (keeps the text readable)\r\n"
    "BackgroundDim=0.5\r\n"
    "; ---- Private servers (used while the switch at the top of the main window is on PRIVATE; Arc is not used then) ----\r\n"
    "PrivateMode=0\r\n"
    "; the program to start (the game client or a launcher; it starts in its own folder) and its command-line flags\r\n"
    "PrivateClientPath=\r\n"
    "PrivateFlags=game:cpw nocheck startbypatcher console:1\r\n"
    "; the private server's launcher / patcher (opened by the Update Client button while PRIVATE is selected)\r\n"
    "PrivatePatcherPath=\r\n"
    "; command-line flags for the private server's patcher\r\n"
    "PrivatePatcherFlags=\r\n"
    "; show a warning every time you switch to Private Servers: 1 = yes, 0 = no\r\n"
    "PrivateShowWarning=1\r\n"
    "; process name(s) of the real game client, separated by commas\r\n"
    "PrivateProcessNames=elementclient.exe,elementclient_64.exe\r\n"
    "; give up if the game client / its window does not appear within this many seconds, then wait this long before the first key\r\n"
    "PrivateWindowWaitSeconds=90\r\n"
    "PrivateFirstKeyDelaySeconds=6\r\n"
    "; the typing sequence: Enter or Escape (start-up pop-up) x N, pause, username, Tab x N, password, Enter. Pauses are in milliseconds\r\n"
    "; PrivatePopupKey: the key that clears the start-up pop-up of the client: enter or escape\r\n"
    "PrivatePopupKey=enter\r\n"
    "PrivateEntersBefore=1\r\n"
    "PrivatePauseAfterPopupMs=1500\r\n"
    "PrivatePauseStepMs=400\r\n"
    "PrivateTabs=1\r\n"
    "; Backspaces pressed before typing a box, to remove old text (0 = none)\r\n"
    "PrivateClearBackspaces=0\r\n"
    "PrivateEnterAfterPassword=1\r\n"
    "; Advanced (not shown in the settings window). PowerShell version only (this program always asks for administrator rights): 1 = restart as administrator\r\n"
    "RunElevated=1\r\n";

// the built-in defaults (keep in step with kDefaultIni above)
static Settings DefaultSettings() {
    Settings d;
    d.arcPath = L"C:\\Program Files (x86)\\Arc\\Arc.exe";
    d.patcherPath = L"C:\\Program Files (x86)\\PWI_en\\patcher\\patcher.exe"; d.privPatcherPath = L""; d.patcherFlags = L"arc:1"; d.privPatcherFlags = L"";
    d.autoFill = true; d.confirmStop = false; d.killArcOnStart = true; d.debugLog = true; d.showStorageHint = false; d.renameWindows = true; d.renameDurationSeconds = 180; d.statusResetSeconds = 30;
    d.popEsc = false; d.enterAfterPw = true; d.popPresses = 0; d.popPause = 1500; d.clearBs = 0;
    d.useHiddenLogin = true;
    d.hlKeyDelayMs = 20; d.hlCharDelayMs = 20; d.hlPostTabDelayMs = 20; d.hlPostFieldDelayMs = 20; d.hlHideSettleDelayMs = 20;
    d.hlSignInTimeoutSec = 300; d.hlSignInPollIntervalMs = 1000;
    d.hlMainWindowInitialDelayMs = 1600; d.hlMainWindowTimeoutSec = 60; d.hlMainWindowPollIntervalMs = 1000;
    d.hlPatcherWaitTimeoutSec = 120; d.hlPatcherWaitPollIntervalMs = 1000;
    d.clickPatcherStart = true; d.patcherStartPollIntervalMs = 2000; d.patcherStartTimeoutSec = 180;
    d.clickArcPlay = true;
    d.privateMode = false; d.privShowWarning = true; d.privEnterAfter = true; d.privPopupEsc = false;
    d.privPath = L""; d.privFlags = L"game:cpw nocheck startbypatcher console:1"; d.privProcNames = L"elementclient.exe,elementclient_64.exe";
    d.privWindowWait = 90; d.privFirstKey = 6; d.privEnters = 1; d.privPausePopup = 1500; d.privPauseStep = 400; d.privTabs = 1; d.privClear = 0;
    d.usernameFocusTabs = 1; d.fieldSeparatorTabs = 1; d.loginDelayMs = 3000; d.minWaitSeconds = 6; d.windowTimeoutSeconds = 40;
    d.timeoutSeconds = 300; d.pendingTimeoutSeconds = 600;
    d.windowWidth = 1280; d.windowHeight = 720; d.rememberSize = true;
    d.bgImage = L""; d.bgMode = L"fill"; d.bgDim = 0.5;
    return d;
}

// The settings file is stored as UTF-16 so that folder names with accented / non-Latin letters survive.
static void WriteUnicodeFile(const std::wstring& path, const std::wstring& text) {
    std::string bytes("\xFF\xFE", 2);
    bytes.append((const char*)text.data(), text.size() * sizeof(wchar_t));
    WriteWholeFile(path, bytes);
}
// converts an older ANSI / UTF-8 settings file to UTF-16 (leaves UTF-16 files alone)
static void EnsureUnicodeIni() {
    std::string raw;
    if (!ReadWholeFile(g_iniPath, raw) || raw.empty()) return;
    const unsigned char* p = (const unsigned char*)raw.data();
    if (raw.size() >= 2 && p[0] == 0xFF && p[1] == 0xFE) return;
    std::wstring text;
    if (raw.size() >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) {
        text = FromUtf8(raw.data() + 3, (int)raw.size() - 3);
    } else {
        int n = MultiByteToWideChar(CP_ACP, 0, raw.data(), (int)raw.size(), NULL, 0);
        if (n <= 0) return;
        text.assign((size_t)n, L'\0');
        MultiByteToWideChar(CP_ACP, 0, raw.data(), (int)raw.size(), &text[0], n);
    }
    WriteUnicodeFile(g_iniPath, text);
}

static std::wstring IniStr(const wchar_t* key, const wchar_t* def) {
    wchar_t buf[1024];
    GetPrivateProfileStringW(L"Settings", key, def, buf, 1024, g_iniPath.c_str());
    return std::wstring(buf);
}
static int IniInt(const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(L"Settings", key, def, g_iniPath.c_str());
}
// removes a setting that no longer exists from the settings file (if it is there)
static void RemoveObsoleteKey(const wchar_t* key) {
    wchar_t buf[8];
    GetPrivateProfileStringW(L"Settings", key, L"\x01", buf, 8, g_iniPath.c_str());
    if (buf[0] != 1) WritePrivateProfileStringW(L"Settings", key, NULL, g_iniPath.c_str());
}
static void LoadSettings() {
    if (!FileExists(g_iniPath)) WriteUnicodeFile(g_iniPath, FromUtf8(kDefaultIni, (int)strlen(kDefaultIni)));
    else EnsureUnicodeIni();
    const Settings D = DefaultSettings();
    S.arcPath = IniStr(L"ArcPath", D.arcPath.c_str());
    S.patcherPath = Trim(IniStr(L"PatcherPath", D.patcherPath.c_str()));
    S.patcherFlags = Trim(IniStr(L"PatcherFlags", D.patcherFlags.c_str()));
    S.autoFill = IniInt(L"AutoFill", D.autoFill) != 0;
    S.usernameFocusTabs = IniInt(L"UsernameFocusTabs", D.usernameFocusTabs);
    S.fieldSeparatorTabs = IniInt(L"FieldSeparatorTabs", D.fieldSeparatorTabs);
    S.loginDelayMs = IniInt(L"LoginDelayMs", D.loginDelayMs);
    S.minWaitSeconds = IniInt(L"MinWaitSeconds", D.minWaitSeconds);
    S.windowTimeoutSeconds = IniInt(L"WindowTimeoutSeconds", D.windowTimeoutSeconds);
    S.timeoutSeconds = IniInt(L"TimeoutSeconds", D.timeoutSeconds);
    S.pendingTimeoutSeconds = IniInt(L"PendingTimeoutSeconds", D.pendingTimeoutSeconds);
    S.confirmStop = IniInt(L"ConfirmStop", D.confirmStop) != 0;
    S.killArcOnStart = IniInt(L"KillArcOnStart", D.killArcOnStart) != 0;
    S.showStorageHint = IniInt(L"ShowStorageHint", D.showStorageHint) != 0;
    S.renameWindows = IniInt(L"RenameGameWindows", D.renameWindows) != 0;
    S.renameDurationSeconds = IniInt(L"RenameDurationSeconds", D.renameDurationSeconds);
    S.statusResetSeconds = IniInt(L"StatusResetSeconds", D.statusResetSeconds);
    S.popEsc = _wcsicmp(Trim(IniStr(L"PopupKey", L"enter")).c_str(), L"escape") == 0;
    S.popPresses = IniInt(L"EntersBefore", D.popPresses);
    S.popPause = IniInt(L"PauseAfterPopupMs", D.popPause);
    S.clearBs = IniInt(L"ClearBackspaces", D.clearBs);
    S.enterAfterPw = IniInt(L"EnterAfterPassword", D.enterAfterPw) != 0;
    S.useHiddenLogin = IniInt(L"UseHiddenLogin", D.useHiddenLogin) != 0;
    S.hlKeyDelayMs = IniInt(L"HiddenKeyDelayMs", D.hlKeyDelayMs);
    S.hlCharDelayMs = IniInt(L"HiddenCharDelayMs", D.hlCharDelayMs);
    S.hlPostTabDelayMs = IniInt(L"HiddenPostTabDelayMs", D.hlPostTabDelayMs);
    S.hlPostFieldDelayMs = IniInt(L"HiddenPostFieldDelayMs", D.hlPostFieldDelayMs);
    S.hlHideSettleDelayMs = IniInt(L"HiddenHideSettleDelayMs", D.hlHideSettleDelayMs);
    S.hlSignInTimeoutSec = IniInt(L"HiddenSignInTimeoutSeconds", D.hlSignInTimeoutSec);
    S.hlSignInPollIntervalMs = IniInt(L"HiddenSignInPollIntervalMs", D.hlSignInPollIntervalMs);
    S.hlMainWindowInitialDelayMs = IniInt(L"HiddenMainWindowInitialDelayMs", D.hlMainWindowInitialDelayMs);
    S.hlMainWindowTimeoutSec = IniInt(L"HiddenMainWindowTimeoutSeconds", D.hlMainWindowTimeoutSec);
    S.hlMainWindowPollIntervalMs = IniInt(L"HiddenMainWindowPollIntervalMs", D.hlMainWindowPollIntervalMs);
    S.hlPatcherWaitTimeoutSec = IniInt(L"HiddenPatcherWaitTimeoutSeconds", D.hlPatcherWaitTimeoutSec);
    S.hlPatcherWaitPollIntervalMs = IniInt(L"HiddenPatcherWaitPollIntervalMs", D.hlPatcherWaitPollIntervalMs);
    S.clickPatcherStart = IniInt(L"ClickPatcherStart", D.clickPatcherStart) != 0;
    S.clickArcPlay = IniInt(L"ClickArcPlay", D.clickArcPlay) != 0;
    S.patcherStartPollIntervalMs = IniInt(L"PatcherStartPollIntervalMs", D.patcherStartPollIntervalMs);
    S.patcherStartTimeoutSec = IniInt(L"PatcherStartTimeoutSeconds", D.patcherStartTimeoutSec);
    S.privateMode = IniInt(L"PrivateMode", D.privateMode) != 0;
    S.privShowWarning = IniInt(L"PrivateShowWarning", D.privShowWarning) != 0;
    S.privPath = Trim(IniStr(L"PrivateClientPath", L""));
    S.privPatcherPath = Trim(IniStr(L"PrivatePatcherPath", L""));
    S.privPatcherFlags = Trim(IniStr(L"PrivatePatcherFlags", D.privPatcherFlags.c_str()));
    S.privFlags = Trim(IniStr(L"PrivateFlags", D.privFlags.c_str()));
    S.privProcNames = Trim(IniStr(L"PrivateProcessNames", D.privProcNames.c_str()));
    if (S.privProcNames.empty()) S.privProcNames = D.privProcNames;
    S.privPopupEsc = _wcsicmp(Trim(IniStr(L"PrivatePopupKey", L"enter")).c_str(), L"escape") == 0;
    S.privWindowWait = IniInt(L"PrivateWindowWaitSeconds", D.privWindowWait);
    S.privFirstKey = IniInt(L"PrivateFirstKeyDelaySeconds", D.privFirstKey);
    S.privEnters = IniInt(L"PrivateEntersBefore", D.privEnters);
    S.privPausePopup = IniInt(L"PrivatePauseAfterPopupMs", D.privPausePopup);
    S.privPauseStep = IniInt(L"PrivatePauseStepMs", D.privPauseStep);
    S.privTabs = IniInt(L"PrivateTabs", D.privTabs);
    S.privClear = IniInt(L"PrivateClearBackspaces", D.privClear);
    S.privEnterAfter = IniInt(L"PrivateEnterAfterPassword", D.privEnterAfter) != 0;
    S.debugLog = IniInt(L"DebugLog", D.debugLog) != 0;
    S.windowWidth = std::max(1040, IniInt(L"WindowWidth", D.windowWidth));
    S.windowHeight = std::max(420, IniInt(L"WindowHeight", D.windowHeight));
    S.rememberSize = IniInt(L"RememberWindowSize", D.rememberSize) != 0;
    S.bgImage = Trim(IniStr(L"BackgroundImage", L""));
    S.bgMode = IniStr(L"BackgroundMode", L"fill");
    for (size_t i = 0; i < S.bgMode.size(); i++) S.bgMode[i] = (wchar_t)towlower(S.bgMode[i]);
    S.bgMode = Trim(S.bgMode);
    std::wstring dim = IniStr(L"BackgroundDim", L"0.5");
    for (size_t i = 0; i < dim.size(); i++) if (dim[i] == L',') dim[i] = L'.';
    S.bgDim = wcstod(dim.c_str(), NULL);
    if (S.bgDim < 0.0) S.bgDim = 0.0;
    if (S.bgDim > 1.0) S.bgDim = 1.0;
    // clean-up of settings that were removed in later versions
    // RemoveObsoleteKey(L"PrivateStartDir");   (these two are gone: remove the // in front of the next two lines only if they are needed again)
    RemoveObsoleteKey(L"PrivateStartDir");
    RemoveObsoleteKey(L"PrivateNoticeShown");
    RemoveObsoleteKey(L"LauncherGraceSeconds");
    RemoveObsoleteKey(L"GraceSeconds");
    RemoveObsoleteKey(L"CloseArcAt");
}

// For safety the manager only ever launches a program named Arc.exe (it runs with administrator rights).
static bool IsArcExeName(const std::wstring& path) {
    size_t cut = path.find_last_of(L"\\/");
    std::wstring name = (cut == std::wstring::npos) ? path : path.substr(cut + 1);
    return _wcsicmp(name.c_str(), L"Arc.exe") == 0;
}

// ------------------------------------------------------------------ processes
struct Proc { DWORD pid; DWORD ppid; std::wstring name; };

static std::vector<Proc> Snapshot() {
    std::vector<Proc> out;
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (h == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(h, &pe)) {
        do {
            Proc p;
            p.pid = pe.th32ProcessID;
            p.ppid = pe.th32ParentProcessID;
            p.name = pe.szExeFile;
            out.push_back(p);
        } while (Process32NextW(h, &pe));
    }
    CloseHandle(h);
    return out;
}
static PidList PidsByName(const std::vector<Proc>& snap, const wchar_t* n1, const wchar_t* n2 = NULL) {
    PidList out;
    for (size_t i = 0; i < snap.size(); i++) {
        if (_wcsicmp(snap[i].name.c_str(), n1) == 0 || (n2 && _wcsicmp(snap[i].name.c_str(), n2) == 0))
            out.push_back(snap[i].pid);
    }
    return out;
}
static PidList ArcPids(const std::vector<Proc>& s) { return PidsByName(s, L"Arc.exe"); }
// process names given as a comma separated list (the private server settings)
static PidList PidsByNameList(const std::vector<Proc>& snap, const std::wstring& csv) {
    std::vector<std::wstring> names;
    size_t start = 0;
    while (start <= csv.size()) {
        size_t c = csv.find(L',', start);
        std::wstring n = Trim(csv.substr(start, c == std::wstring::npos ? std::wstring::npos : c - start));
        if (!n.empty()) names.push_back(n);
        if (c == std::wstring::npos) break;
        start = c + 1;
    }
    PidList out;
    for (size_t i = 0; i < snap.size(); i++)
        for (size_t k = 0; k < names.size(); k++)
            if (_wcsicmp(snap[i].name.c_str(), names[k].c_str()) == 0) { out.push_back(snap[i].pid); break; }
    return out;
}
static PidList GamePids(const std::vector<Proc>& s) {
    if (S.privateMode) return PidsByNameList(s, S.privProcNames);   // private servers: the names from the settings
    return PidsByName(s, L"elementclient.exe", L"elementclient_64.exe");
}
// EVERY game client of BOTH server lists (OFFICIAL names + the PRIVATE process names), however it was started
static PidList AllGamePids(const std::vector<Proc>& s) {
    PidList out = PidsByName(s, L"elementclient.exe", L"elementclient_64.exe");
    PidList priv = PidsByNameList(s, S.privProcNames);
    for (size_t i = 0; i < priv.size(); i++) if (!Has(out, priv[i])) out.push_back(priv[i]);
    return out;
}
// launcher.exe / patcher.exe started directly by one of the given Arc processes
static PidList LauncherPidsOf(const std::vector<Proc>& snap, const PidList& arcPids) {
    PidList out;
    for (size_t i = 0; i < snap.size(); i++) {
        if ((_wcsicmp(snap[i].name.c_str(), L"launcher.exe") == 0 || _wcsicmp(snap[i].name.c_str(), L"patcher.exe") == 0)
            && Has(arcPids, snap[i].ppid))
            out.push_back(snap[i].pid);
    }
    return out;
}
static bool KillPid(DWORD pid);
// CANCEL: closes Arc.exe plus the launcher.exe / patcher.exe that appeared since the sign-in began (game clients are never touched)
static void CloseLaunchLeftovers(const PidList& launchBase) {
    std::vector<Proc> snap = Snapshot();
    PidList arc = ArcPids(snap);
    for (size_t k = 0; k < arc.size(); k++) KillPid(arc[k]);
    PidList tools = PidsByName(snap, L"launcher.exe", L"patcher.exe");
    int closed = 0;
    for (size_t k = 0; k < tools.size(); k++) if (!Has(launchBase, tools[k])) { KillPid(tools[k]); closed++; }
    Log(L"cancel: closed " + std::to_wstring((long long)arc.size()) + L" Arc process(es) and " + std::to_wstring((long long)closed) + L" launcher/patcher process(es)");
}
static bool KillPid(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!h) { Log(L"FAILED to open pid " + std::to_wstring((long long)pid) + L" (error " + std::to_wstring((long long)GetLastError()) + L")"); return false; }
    BOOL ok = TerminateProcess(h, 1);
    CloseHandle(h);
    Log(std::wstring(ok ? L"closed pid " : L"FAILED to close pid ") + std::to_wstring((long long)pid));
    return ok != FALSE;
}

// ------------------------------------------------------------------ windows + keyboard
struct FindCtx { PidList pids; HWND best; int bestArea; };
static BOOL CALLBACK EnumProc(HWND h, LPARAM lp) {
    FindCtx* c = (FindCtx*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!Has(c->pids, pid) || !IsWindowVisible(h)) return TRUE;
    RECT r;
    GetWindowRect(h, &r);
    int w = r.right - r.left, ht = r.bottom - r.top;
    if (w < 200 || ht < 150) return TRUE;
    int area = w * ht;
    if (area > c->bestArea) { c->bestArea = area; c->best = h; }
    return TRUE;
}
// the largest visible top-level window of the given processes
static HWND FindVisibleWindow(const PidList& pids) {
    FindCtx c;
    c.pids = pids; c.best = NULL; c.bestArea = 0;
    EnumWindows(EnumProc, (LPARAM)&c);
    return c.best;
}
static bool ArcFocused(const PidList& arcPids) {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return Has(arcPids, pid);
}
static void BringToFront(HWND h) {
    ShowWindow(h, SW_RESTORE);
    HWND fg = GetForegroundWindow();
    DWORD fgThread = fg ? GetWindowThreadProcessId(fg, NULL) : 0;
    DWORD me = GetCurrentThreadId();
    bool attached = false;
    if (fgThread && fgThread != me) attached = AttachThreadInput(me, fgThread, TRUE) != FALSE;
    SetForegroundWindow(h);
    BringWindowToTop(h);
    if (attached) AttachThreadInput(me, fgThread, FALSE);
}
static void KeyEvent(WORD vk, bool up) {
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = (WORD)MapVirtualKeyW(vk, 0);
    in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    SendInput(1, &in, sizeof(in));
}
static void TapKey(WORD vk) { KeyEvent(vk, false); KeyEvent(vk, true); Sleep(15); }
static void CtrlA() { KeyEvent(VK_CONTROL, false); TapKey('A'); KeyEvent(VK_CONTROL, true); Sleep(30); }
static void TypeUnicodeChar(wchar_t c) {
    INPUT in[2];
    ZeroMemory(in, sizeof(in));
    in[0].type = INPUT_KEYBOARD; in[0].ki.wScan = c; in[0].ki.dwFlags = KEYEVENTF_UNICODE;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wScan = c; in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}
// types like a keyboard (layout aware); falls back to unicode input for characters not on the layout
static void TypeText(const std::wstring& s) {
    bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
    if (caps) TapKey(VK_CAPITAL);
    for (size_t i = 0; i < s.size(); i++) {
        SHORT v = VkKeyScanW(s[i]);
        if (v == -1) { TypeUnicodeChar(s[i]); Sleep(10); continue; }
        BYTE vk = LOBYTE(v), st = HIBYTE(v);
        if (st & 1) KeyEvent(VK_SHIFT, false);
        if (st & 2) KeyEvent(VK_CONTROL, false);
        if (st & 4) KeyEvent(VK_MENU, false);
        TapKey(vk);
        if (st & 4) KeyEvent(VK_MENU, true);
        if (st & 2) KeyEvent(VK_CONTROL, true);
        if (st & 1) KeyEvent(VK_SHIFT, true);
        Sleep(10);
    }
    if (caps) TapKey(VK_CAPITAL);
}
static void SetClipboardText(const std::wstring& s) {
    if (!OpenClipboard(g_hwnd)) return;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (h) {
        wchar_t* p = (wchar_t*)GlobalLock(h);
        memcpy(p, s.c_str(), (s.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(h);
        SetClipboardData(CF_UNICODETEXT, h);
    }
    CloseClipboard();
}

// ------------------------------------------------------------------ rows + launch state
struct Row {
    HWND user, pass, notes, sign, stop, status, del, grip;
    bool selected;   // marked with CONTROL+CLICK on its minus button (deleted with ALT+D)
    DWORD gamePid;
    unsigned long long gameStart; DWORD gameStartPid;     // start time of the game client (tells it apart from a reused PID)
    std::wstring title; DWORD titlePid; DWORD titleSeen;   // window renaming state
    bool pending; DWORD pendingSince; PidList pendingBase, pendingLaunchBase;
    DWORD lastStartClickAt;   // throttles the auto-click-Start retries while pending (0 = not clicked yet)
    bool hideTools;   // Hidden Arc Mode only: keep this row's launcher/patcher window off-screen while it is pending
    bool startSawTool; DWORD startToolFirstSeenAt;   // debounce: only treat "process gone" as success after we actually saw it, and give it a moment after first appearing before the first click
    COLORREF statusColor;
    DWORD statusSince; bool statusTransient;   // transient messages (Stopped, Cancelled...) return to Idle after a while
    int titleLogs;
};
static std::vector<Row> g_rows;

// PH_HIDDEN: a hidden-login thread is running for this row (see WM_HIDDENLOGIN_DONE). PH_CLICKPLAY: Show Arc Mode
// only - autofill just submitted the credentials, and we're waiting for Arc's library/Play page to load so we
// can auto-click Play (see ClickArcPlay).
enum Phase { PH_NONE, PH_LOGIN, PH_CLICKPLAY, PH_WAITING, PH_CLOSING, PH_HIDDEN };
static const UINT WM_HIDDENLOGIN_DONE = WM_APP + 1;   // wParam = row index, lParam = (int)HiddenLoginResult
struct Active {
    int row; Phase phase; DWORD start;
    PidList gameBase, arcBase, arcPids;
    HWND hwnd; DWORD hwndSince; DWORD seenAt; bool triggerLauncher;
    PidList launchBase;   // launcher.exe / patcher.exe that already existed when this sign-in began
    bool priv;            // a private-server sign-in (handled by PrivateTick, not by UpdateStateCore)
    DWORD playClickStart; // PH_CLICKPLAY: when we started waiting for Arc's library/Play page (for the settle delay and as a fallback)
};
static Active g_active = { -1, PH_NONE, 0, PidList(), PidList(), PidList(), NULL, 0, 0, false, PidList(), false, 0 };
// true if any other row is still signing in or waiting for its own game client (its launcher / patcher must be left alone)
// Auto-click Start: Hidden Arc Mode ALWAYS clicks Start (the launcher/patcher window is hidden, so the user could not
// click it); in Show Arc Mode it follows the 'Auto-click Start (launcher/patcher)' setting.
static bool AutoClickStartOn() { return S.useHiddenLogin || S.clickPatcherStart; }

static bool OtherSignInsBusy(int row) {
    if (g_active.row >= 0 && g_active.row != row) return true;
    for (size_t i = 0; i < g_rows.size(); i++) if ((int)i != row && g_rows[i].pending) return true;
    return false;
}
// the game client just started: force-close the launcher.exe / patcher.exe that this sign-in started (the patcher
// can take a long time to close by itself). Skipped if another sign-in is under way, so its launcher is never hit.
static void KillLaunchTools(const PidList& launchBase, int row) {
    if (OtherSignInsBusy(row)) { Log(L"game client detected - another sign-in is under way, leaving launcher/patcher alone"); return; }
    PidList tools = PidsByName(Snapshot(), L"launcher.exe", L"patcher.exe");
    int closed = 0;
    for (size_t k = 0; k < tools.size(); k++) if (!Has(launchBase, tools[k])) { KillPid(tools[k]); closed++; }
    if (closed) Log(L"game client detected - force-closed " + std::to_wstring((long long)closed) + L" launcher/patcher process(es)");
}

static void SetStatus(int i, const std::wstring& text, COLORREF col, bool transient = false) {
    Row& r = g_rows[i];
    if (r.statusColor == col && GetText(r.status) == text) return;   // nothing changed: no repaint
    r.statusSince = GetTickCount();
    r.statusTransient = transient;
    r.statusColor = col;
    SetWindowTextW(r.status, text.c_str());
    InvalidateRect(r.status, NULL, FALSE);
}
static void SetSignText(int i, const wchar_t* t) {
    SetWindowTextW(g_rows[i].sign, t);
    InvalidateRect(g_rows[i].sign, NULL, FALSE);
}
static void FinishActive(const std::wstring& text, COLORREF col, bool transient = false) {
    if (g_active.row < 0) return;
    int i = g_active.row;
    SetSignText(i, L"SIGN IN");
    SetStatus(i, text, col, transient);
    g_active.row = -1;
    g_active.phase = PH_NONE;
    g_active.priv = false;
}
static void Msg(const wchar_t* text, const wchar_t* title) { MessageBoxW(g_hwnd, text, title, MB_OK | MB_ICONINFORMATION); }

// ------------------------------------------------------------------ accounts file (same format as the PowerShell version)
struct Account { std::wstring user, pass, notes; };

// turns the text of an accounts file (username <TAB> password <TAB> notes, one account per line) into accounts
static std::vector<Account> ParseAccounts(const std::string& raw) {
    std::vector<Account> out;
    size_t start = 0;
    if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) start = 3;
    while (start <= raw.size()) {
        size_t nl = raw.find('\n', start);
        size_t end = (nl == std::string::npos) ? raw.size() : nl;
        std::wstring line = FromUtf8(raw.data() + start, (int)(end - start));
        while (!line.empty() && (line[line.size() - 1] == L'\r')) line.erase(line.size() - 1);
        if (!Trim(line).empty()) {
            Account a;
            size_t t1 = line.find(L'\t');
            if (t1 == std::wstring::npos) { a.user = Trim(line); }
            else {
                a.user = Trim(line.substr(0, t1));
                size_t t2 = line.find(L'\t', t1 + 1);
                if (t2 == std::wstring::npos) a.pass = line.substr(t1 + 1);
                else { a.pass = line.substr(t1 + 1, t2 - t1 - 1); a.notes = line.substr(t2 + 1); }
            }
            // control characters (a tab inside the notes, for example) would break the file format: they become spaces
            for (size_t k = 0; k < a.user.size(); k++) if (a.user[k] < 0x20) a.user[k] = L' ';
            for (size_t k = 0; k < a.pass.size(); k++) if (a.pass[k] < 0x20) a.pass[k] = L' ';
            for (size_t k = 0; k < a.notes.size(); k++) if (a.notes[k] < 0x20) a.notes[k] = L' ';
            out.push_back(a);
        }
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}
static std::vector<Account> LoadAccounts() {
    std::vector<Account> out;
    std::string raw;
    bool haveFile = ReadWholeFile(g_accountsPath, raw);
    if (!haveFile) haveFile = ReadWholeFile(g_accountsPath + L".bak", raw);   // the main file is missing: use the backup
    if (haveFile) out = ParseAccounts(raw);
    if (out.empty()) {
        Account a;   // first start: one empty row
        out.push_back(a);
    }
    return out;
}
// the accounts of all rows as file text (blank entries are dropped); count = number of accounts
static std::wstring BuildAccountsText(int* count) {
    std::wstring all;
    int n = 0;
    for (size_t i = 0; i < g_rows.size(); i++) {
        std::wstring u = Trim(GetText(g_rows[i].user));
        if (u.empty()) continue;   // blank entries are dropped
        std::wstring notes = Trim(GetText(g_rows[i].notes));
        std::wstring pw = GetText(g_rows[i].pass);
        // last line of defence (typing and pasting are already blocked): tabs and line breaks would corrupt the file
        for (size_t k = 0; k < u.size(); k++) if (u[k] < 0x20) u[k] = L' ';
        for (size_t k = 0; k < pw.size(); k++) if (pw[k] < 0x20) pw[k] = L' ';
        for (size_t k = 0; k < notes.size(); k++) if (notes[k] < 0x20) notes[k] = L' ';
        all += u + L"\t" + pw + L"\t" + notes + L"\r\n";
        n++;
    }
    if (count) *count = n;
    return all;
}
static void SaveAccounts() {
    WriteWholeFileSafe(g_accountsPath, ToUtf8(BuildAccountsText(NULL)));
}

// ------------------------------------------------------------------ hidden login (official game only)
// Signs in without Arc's window ever appearing on screen. Arc is still started for real and still does its own
// real, official authentication - this only keeps its windows hidden / off-screen while that happens, then clicks
// Arc's own Play button (also hidden) to start the real launcher/patcher. This is NOT a bypass of Arc: Arc runs
// and authenticates exactly as it always does, the user just never has to look at it.
//
// Arc is forcefully killed (a) right before launching it here (a still-running Arc cannot be "called" again - it
// has to be started fresh), and (b) unconditionally at the end of Run(), whatever the outcome, including on a
// timeout or a cancel. That matches KillArcOnStart / the CANCEL logic used elsewhere in this program.
//
// Run() blocks for as long as it takes (it can be minutes) - it is always started on its own background thread
// (see StartPlay) and reports back to the GUI thread by posting WM_HIDDENLOGIN_DONE, never by touching GUI
// objects directly.
enum class HiddenLoginResult { Success, ArcLaunchFailed, SignInWindowNotFound, MainWindowNotFound, PatcherNotDetected, Cancelled };
struct HiddenLoginTiming {
    int keyDelayMs, charDelayMs, postTabDelayMs, postFieldDelayMs, hideSettleDelayMs;
    int signInTimeoutSec, signInPollIntervalMs;
    int mainWindowInitialDelayMs, mainWindowTimeoutSec, mainWindowPollIntervalMs;
    int patcherWaitTimeoutSec, patcherWaitPollIntervalMs;
};
static HiddenLoginTiming HiddenLoginTimingFromSettings(const Settings& v) {
    HiddenLoginTiming t;
    t.keyDelayMs = v.hlKeyDelayMs; t.charDelayMs = v.hlCharDelayMs; t.postTabDelayMs = v.hlPostTabDelayMs;
    t.postFieldDelayMs = v.hlPostFieldDelayMs; t.hideSettleDelayMs = v.hlHideSettleDelayMs;
    t.signInTimeoutSec = v.hlSignInTimeoutSec; t.signInPollIntervalMs = v.hlSignInPollIntervalMs;
    t.mainWindowInitialDelayMs = v.hlMainWindowInitialDelayMs; t.mainWindowTimeoutSec = v.hlMainWindowTimeoutSec;
    t.mainWindowPollIntervalMs = v.hlMainWindowPollIntervalMs;
    t.patcherWaitTimeoutSec = v.hlPatcherWaitTimeoutSec; t.patcherWaitPollIntervalMs = v.hlPatcherWaitPollIntervalMs;
    return t;
}

// the first top-level window with this exact title (Arc's "Sign In" dialog and its main "Arc" window both use exact titles)
static HWND HL_FindWindowByTitle(const wchar_t* title) { return FindWindowExW(NULL, NULL, NULL, title); }

struct HL_LargestCtx { int minW, minH; HWND best; int bestArea; };
static BOOL CALLBACK HL_LargestEnum(HWND h, LPARAM lp) {
    HL_LargestCtx* c = (HL_LargestCtx*)lp;
    wchar_t buf[64] = L"";
    GetWindowTextW(h, buf, 64);
    if (wcscmp(buf, L"Arc") != 0) return TRUE;
    RECT r; GetWindowRect(h, &r);
    int w = r.right - r.left, ht = r.bottom - r.top;
    if (w < c->minW || ht < c->minH) return TRUE;   // too small to be the real library window (an early placeholder shell, most likely)
    int area = w * ht;
    if (area > c->bestArea) { c->bestArea = area; c->best = h; }
    return TRUE;
}
// Arc's real main/library window, found once sign-in has finished: titled exactly "Arc" and large enough to be the real thing
static HWND HL_FindLargestArcWindow() {
    HL_LargestCtx c; c.minW = 800; c.minH = 500; c.best = NULL; c.bestArea = 0;
    EnumWindows(HL_LargestEnum, (LPARAM)&c);
    return c.best;
}
static BOOL CALLBACK HL_HideEnum(HWND h, LPARAM lp) {
    const PidList* pids = (const PidList*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!Has(*pids, pid)) return TRUE;
    ShowWindow(h, SW_HIDE);
    // belt-and-suspenders: Arc's Qt windows can keep showing already-rendered pixels for a moment after
    // ShowWindow(SW_HIDE) reports success (a compositor quirk), so they are also moved off-screen.
    SetWindowPos(h, NULL, -32000, -32000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    return TRUE;
}
// hides every window belonging to a currently running Arc.exe process
static void HL_HideAllArcWindows() {
    PidList pids = ArcPids(Snapshot());
    if (pids.empty()) return;
    EnumWindows(HL_HideEnum, (LPARAM)&pids);
}
static bool HL_IsAnyProcessRunning(const wchar_t* n1, const wchar_t* n2) { return !PidsByName(Snapshot(), n1, n2).empty(); }
static void HL_KillAllArc() {
    PidList pids = ArcPids(Snapshot());
    for (size_t i = 0; i < pids.size(); i++) KillPid(pids[i]);
}
// message-based input: these reach the target window (and are typed/clicked) even while it is hidden / off-screen,
// unlike real SendInput input, which needs a visible, focusable, foreground window.
static void HL_SendKeyPress(HWND h, WORD vk, int delayMs) {
    PostMessageW(h, WM_KEYDOWN, vk, 0);
    Sleep(delayMs);
    PostMessageW(h, WM_KEYUP, vk, 0);
    Sleep(delayMs);
}
static void HL_SendCharText(HWND h, const std::wstring& text, int delayMs) {
    for (size_t i = 0; i < text.size(); i++) {
        PostMessageW(h, WM_CHAR, text[i], 0);
        Sleep(delayMs);
    }
}
// End then a run of Backspace clears a box regardless of its old contents - a PostMessage'd Tab does not
// select-on-focus the text the way a real Tab does, so the field is not already selected when typing starts.
static void HL_ClearTextField(HWND h, int keyDelayMs) {
    HL_SendKeyPress(h, VK_END, keyDelayMs);
    for (int k = 0; k < 40; k++) HL_SendKeyPress(h, VK_BACK, keyDelayMs);
}
// the launcher/patcher window briefly exists at an undersized / not-yet-laid-out size right after it is created
// (the same kind of early-placeholder issue Arc's own main window had); clicking Start too soon can hit the wrong
// spot. Only click once its client area looks like the real, fully loaded window (the Start button was confirmed
// at (853, 557) on a 984 x 744 client; these minimums give it some tolerance without being so loose they accept a placeholder).
static bool HL_FindReadyPatcherWindow(const PidList& pids, HWND& outHwnd) {
    HWND h = FindVisibleWindow(pids);
    if (!h) return false;
    RECT rc;
    if (!GetClientRect(h, &rc)) return false;
    if ((rc.right - rc.left) < 900 || (rc.bottom - rc.top) < 650) return false;
    outHwnd = h;
    return true;
}
static void HL_SendClickAt(HWND h, int x, int y) {
    LPARAM pos = MAKELPARAM((WORD)x, (WORD)y);
    PostMessageW(h, WM_MOUSEMOVE, 0, pos);
    Sleep(15);
    PostMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, pos);
    Sleep(15);
    PostMessageW(h, WM_LBUTTONUP, 0, pos);
}

class HiddenLoginOrchestrator {
public:
    // Blocks the calling thread until done (it can take minutes) - always call this from a worker thread, never
    // the GUI thread. cancel, when not null, is polled between steps; when it becomes true the run is abandoned,
    // Arc is killed, and Cancelled is returned.
    HiddenLoginResult Run(const std::wstring& arcPath, const std::wstring& user, const std::wstring& pass,
                          const HiddenLoginTiming& t, std::atomic<bool>* cancel) {
        HL_KillAllArc();   // always start clean: Arc cannot be launched again while an instance of it is already running
        Sleep(500);

        StartHider();
        Sleep(50);   // give the hider a moment to start before Arc's first window can appear
        if (Cancelled(cancel)) { StopHider(); HL_KillAllArc(); return HiddenLoginResult::Cancelled; }

        std::wstring cmd = L"\"" + arcPath + L"\"";
        size_t cut = arcPath.find_last_of(L"\\/");
        std::wstring dir = (cut == std::wstring::npos) ? L"." : arcPath.substr(0, cut);
        STARTUPINFOW si; PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof(si)); ZeroMemory(&pi, sizeof(pi));
        si.cb = sizeof(si);
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(0);
        BOOL launched = CreateProcessW(NULL, &buf[0], NULL, NULL, FALSE, 0, NULL, dir.c_str(), &si, &pi);
        if (!launched) { StopHider(); return HiddenLoginResult::ArcLaunchFailed; }
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        Log(L"hidden login: started Arc.exe (invisibly)");

        HWND signInHwnd = NULL;
        int waitedMs = 0, timeoutMs = t.signInTimeoutSec * 1000;
        while (waitedMs < timeoutMs) {
            signInHwnd = HL_FindWindowByTitle(L"Sign In");
            if (signInHwnd || Cancelled(cancel)) break;
            Sleep(t.signInPollIntervalMs);
            waitedMs += t.signInPollIntervalMs;
        }
        if (Cancelled(cancel)) { StopHider(); HL_KillAllArc(); return HiddenLoginResult::Cancelled; }
        if (!signInHwnd) {
            StopHider(); HL_KillAllArc();
            Log(L"hidden login: the Sign In window never appeared");
            return HiddenLoginResult::SignInWindowNotFound;
        }

        PauseHider();
        ShowWindow(signInHwnd, SW_HIDE);
        Sleep(t.hideSettleDelayMs);

        HL_SendKeyPress(signInHwnd, VK_TAB, t.keyDelayMs);
        Sleep(t.postTabDelayMs);
        HL_ClearTextField(signInHwnd, t.keyDelayMs);
        HL_SendCharText(signInHwnd, user, t.charDelayMs);
        Sleep(t.postFieldDelayMs);

        HL_SendKeyPress(signInHwnd, VK_TAB, t.keyDelayMs);
        Sleep(t.postTabDelayMs);
        HL_ClearTextField(signInHwnd, t.keyDelayMs);
        HL_SendCharText(signInHwnd, pass, t.charDelayMs);
        Sleep(t.postFieldDelayMs);

        HL_SendKeyPress(signInHwnd, VK_RETURN, t.keyDelayMs);
        Log(L"hidden login: submitted username and password (hidden)");
        ResumeHider();

        if (Cancelled(cancel)) { StopHider(); HL_KillAllArc(); return HiddenLoginResult::Cancelled; }
        Sleep(t.mainWindowInitialDelayMs);   // the real library window needs a moment to exist; without this, an early placeholder gets found (and clicked) instead

        HWND mainHwnd = NULL;
        waitedMs = 0; timeoutMs = t.mainWindowTimeoutSec * 1000;
        while (waitedMs < timeoutMs) {
            mainHwnd = HL_FindLargestArcWindow();
            if (mainHwnd || Cancelled(cancel)) break;
            Sleep(t.mainWindowPollIntervalMs);
            waitedMs += t.mainWindowPollIntervalMs;
        }
        if (Cancelled(cancel)) { StopHider(); HL_KillAllArc(); return HiddenLoginResult::Cancelled; }
        if (!mainHwnd) {
            StopHider(); HL_KillAllArc();
            Log(L"hidden login: signed in, but Arc's main window never appeared");
            return HiddenLoginResult::MainWindowNotFound;
        }

        HL_SendClickAt(mainHwnd, 288, 405);   // Arc's Play button (confirmed coordinate); Arc is killed right after this anyway, so a brief flash here is acceptable
        Log(L"hidden login: clicked Play");
        Sleep(500);
        StopHider();

        bool patcherSeen = false;
        waitedMs = 0; timeoutMs = t.patcherWaitTimeoutSec * 1000;
        while (waitedMs < timeoutMs) {
            if (HL_IsAnyProcessRunning(L"launcher.exe", L"patcher.exe")) { patcherSeen = true; break; }
            if (Cancelled(cancel)) break;
            Sleep(t.patcherWaitPollIntervalMs);
            waitedMs += t.patcherWaitPollIntervalMs;
        }
        bool cancelledHere = !patcherSeen && Cancelled(cancel);
        HL_KillAllArc();   // ALWAYS kill Arc at the end: patcher seen, not seen, or cancelled - it makes no difference
        if (cancelledHere) return HiddenLoginResult::Cancelled;
        Log(patcherSeen ? L"hidden login: launcher/patcher detected - done" : L"hidden login: the launcher/patcher never appeared");
        // returns right away so the "Obtaining ARC / PWI TOKEN Now" popup closes the instant the launcher/patcher
        // is detected; auto-clicking Start (if on) is handled afterwards by the same tick-based logic Show Arc
        // Mode uses (see UpdateStateCore), with its own "Starting Game" popup - the same behavior either way
        return patcherSeen ? HiddenLoginResult::Success : HiddenLoginResult::PatcherNotDetected;
    }

private:
    std::atomic<bool> hiderRunning{false};
    std::atomic<bool> hiderPaused{false};
    std::thread hiderThread;

    static bool Cancelled(std::atomic<bool>* c) { return c && c->load(); }

    void StartHider() {
        hiderRunning = true;
        hiderPaused = false;
        hiderThread = std::thread([this]() {
            while (hiderRunning.load()) {
                if (!hiderPaused.load()) HL_HideAllArcWindows();
                // any faster than this contends with the PostMessage'd typing below for the message queue, which
                // can let a single frame slip through visibly before the hide takes hold
                std::this_thread::sleep_for(std::chrono::milliseconds(1000));
            }
        });
    }
    void PauseHider()  { hiderPaused = true; }
    void ResumeHider() { hiderPaused = false; }
    void StopHider() {
        hiderRunning = false;
        if (hiderThread.joinable()) hiderThread.join();
    }
};

// state for the one hidden-login thread that can be running at a time (guarded the same way as g_active.row)
static std::thread g_hiddenThread;
static std::atomic<bool> g_hiddenCancel(false);
static HWND g_hiddenPopup = NULL;
static HWND g_startingPopup = NULL;

// shared by both small always-on-top status popups; which one draws which text is set with SetWindowLongPtrW(GWLP_USERDATA)
static LRESULT CALLBACK StatusPopupProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        SetBkMode(dc, OPAQUE);
        SetBkColor(dc, cBg);
        SetTextColor(dc, cWhite);
        HGDIOBJ old = SelectObject(dc, g_fontHiddenPopup);
        ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &rc, L"", 0, NULL);
        const wchar_t* text = (const wchar_t*)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (text) DrawTextW(dc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        const wchar_t* sub = (const wchar_t*)GetPropW(h, L"AMSub");   // optional small line at the very bottom (about half the size of the main text)
        if (sub) {
            SelectObject(dc, g_fontPopupSmall);
            SetTextColor(dc, cGray);
            RECT sr = rc;
            sr.bottom -= 14;
            DrawTextW(dc, sub, -1, &sr, DT_CENTER | DT_BOTTOM | DT_SINGLELINE);
        }
        SelectObject(dc, old);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CLOSE:
        return 0;   // only CloseHiddenLoginPopup() / CloseStartingPopup() closes this window
    case WM_NCDESTROY:
        RemovePropW(h, L"AMSub");
        break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
static HWND CreateStatusPopup(const wchar_t* text, const wchar_t* sub = NULL) {
    int w = 500, h = 300;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2, y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    HWND hw = CreateWindowExW(WS_EX_TOPMOST, L"ArcManagerHiddenPopup", L"ArcManager",
                               WS_POPUP | WS_BORDER | WS_CAPTION, x, y, w, h, g_hwnd, NULL, g_hInst, NULL);
    if (hw) {
        SetWindowLongPtrW(hw, GWLP_USERDATA, (LONG_PTR)text);
        if (sub) SetPropW(hw, L"AMSub", (HANDLE)const_cast<wchar_t*>(sub));
        ShowWindow(hw, SW_SHOWNOACTIVATE);
    }
    return hw;
}
// a small always-on-top status window shown for the whole duration of a hidden sign-in, so the user does not
// think the program has frozen while Arc is doing its (invisible) work. Non-blocking: created on the GUI thread
// and left to the normal message loop; closed the instant the launcher/patcher is detected (WM_HIDDENLOGIN_DONE).
static void ShowHiddenLoginPopup() {
    if (g_hiddenPopup) return;
    g_hiddenPopup = CreateStatusPopup(L"Obtaining ARC / PWI TOKEN Now");
}
static void CloseHiddenLoginPopup() {
    if (!g_hiddenPopup) return;
    DestroyWindow(g_hiddenPopup);
    g_hiddenPopup = NULL;
}
// shown while the manager is auto-clicking Start on the launcher/patcher (either Launcher Mode); closed the
// instant the real game client (elementclient.exe / elementclient_64.exe) is detected.
static void ShowStartingPopup() {
    if (g_startingPopup) return;
    g_startingPopup = CreateStatusPopup(L"Starting Game", L"(Check for updates [manually] if this fails)");
}
static void CloseStartingPopup() {
    if (!g_startingPopup) return;
    DestroyWindow(g_startingPopup);
    g_startingPopup = NULL;
}

// ------------------------------------------------------------------ the launch flow
static bool LaunchArc() {
    std::wstring cmd = L"\"" + S.arcPath + L"\"";
    size_t cut = S.arcPath.find_last_of(L"\\/");
    std::wstring dir = (cut == std::wstring::npos) ? L"." : S.arcPath.substr(0, cut);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    BOOL ok = CreateProcessW(NULL, &buf[0], NULL, NULL, FALSE, 0, NULL, dir.c_str(), &si, &pi);
    if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    return ok != FALSE;
}

static void Fallback(int row, const std::wstring& why) {
    SetClipboardText(Trim(GetText(g_rows[row].user)));
    SetStatus(row, why + L" - sign in manually (name copied)", cAmber);
}

// removes old text from a box before typing: End, then N Backspaces (0 = nothing)
static void ClearBoxKeys(int n) {
    if (n <= 0) return;
    TapKey(VK_END);
    for (int k = 0; k < n; k++) TapKey(VK_BACK);
}
// returns true only if the username and password were both typed AND the login was actually submitted (Enter
// pressed after the password) - i.e. only when it's safe to go looking for Arc's Play button on our own
// (see ClickArcPlay / PH_CLICKPLAY). Every other outcome (no saved password, lost focus, Enter not sent) means
// the person still has to finish signing in themselves, so auto-clicking Play would be premature.
static bool InvokeAutoFill() {
    int i = g_active.row;
    std::wstring user = Trim(GetText(g_rows[i].user));
    std::wstring pass = GetText(g_rows[i].pass);

    BringToFront(g_active.hwnd);
    Sleep(400);
    if (!ArcFocused(g_active.arcPids)) { BringToFront(g_active.hwnd); Sleep(500); }
    if (!ArcFocused(g_active.arcPids)) { Log(L"Arc not focused - fallback"); Fallback(i, L"Could not focus Arc"); return false; }

    wchar_t cls[128] = L"", title[128] = L"";
    GetClassNameW(g_active.hwnd, cls, 128);
    GetWindowTextW(g_active.hwnd, title, 128);
    Log(L"typing into window class='" + std::wstring(cls) + L"' title='" + std::wstring(title) + L"'");

    for (int k = 0; k < S.popPresses; k++) {   // a message before the login page (not needed by Arc today): Enter or Escape
        TapKey(S.popEsc ? VK_ESCAPE : VK_RETURN);
        Sleep(k == S.popPresses - 1 ? S.popPause : 400);
    }
    for (int k = 0; k < S.usernameFocusTabs; k++) TapKey(VK_TAB);
    Sleep(300);
    Log(L"typing username (" + std::to_wstring((long long)user.size()) + L" chars)");
    CtrlA();
    ClearBoxKeys(S.clearBs);
    TypeText(user);
    Sleep(200);
    for (int k = 0; k < S.fieldSeparatorTabs; k++) TapKey(VK_TAB);
    Sleep(200);

    if (pass.empty()) { SetStatus(i, L"Username typed - no password saved, enter it in Arc", cAmber); return false; }
    if (!ArcFocused(g_active.arcPids)) { SetStatus(i, L"Focus left Arc - password was NOT typed", cAmber); Log(L"focus left Arc before password"); return false; }
    Log(L"typing password (" + std::to_wstring((long long)pass.size()) + L" chars)");
    CtrlA();
    ClearBoxKeys(S.clearBs);
    TypeText(pass);
    Sleep(200);
    if (!S.enterAfterPw) { SetStatus(i, L"Signed in as '" + user + L"' - press Enter / click Sign In, then click Play in Arc", cWhite); return false; }
    TapKey(VK_RETURN);
    SetStatus(i, L"Signed in as '" + user + L"'" + (S.clickArcPlay ? L" - clicking Play..." : L" - click Play in Arc"), cWhite);
    return true;
}

// ---- characters that would break accounts.txt (tab, line breaks and other control characters) are refused
static bool HasControlChars(const std::wstring& t) {
    for (size_t i = 0; i < t.size(); i++) if (t[i] < 0x20) return true;
    return false;
}
static void WarnBadChars(const wchar_t* extra) {
    MessageBoxW(g_hwnd, (std::wstring(L"Usernames, passwords and notes cannot contain tabs or line breaks.\n\n"
                                      L"They would corrupt the saved accounts file. ") + extra).c_str(), L"Characters not allowed", MB_OK | MB_ICONWARNING);
}
static bool ClipboardHasControlChars() {
    bool bad = false;
    if (!OpenClipboard(g_hwnd)) return false;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* p = (const wchar_t*)GlobalLock(h);
        if (p) { bad = HasControlChars(std::wstring(p)); GlobalUnlock(h); }
    }
    CloseClipboard();
    return bad;
}
static LRESULT CALLBACK EditGuardProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC old = (WNDPROC)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (msg == WM_PASTE && ClipboardHasControlChars()) { WarnBadChars(L"Nothing was pasted."); return 0; }
    return CallWindowProcW(old, h, msg, wp, lp);
}
static void GuardEdit(HWND e) {
    WNDPROC old = (WNDPROC)SetWindowLongPtrW(e, GWLP_WNDPROC, (LONG_PTR)EditGuardProc);
    SetWindowLongPtrW(e, GWLP_USERDATA, (LONG_PTR)old);
}

// ---- finding Arc.exe automatically
static std::wstring RegStr(HKEY k, const wchar_t* name) {
    wchar_t buf[520];
    DWORD type = 0, size = sizeof(buf) - sizeof(wchar_t);
    ZeroMemory(buf, sizeof(buf));
    if (RegQueryValueExW(k, name, NULL, &type, (LPBYTE)buf, &size) != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return L"";
    return std::wstring(buf);
}
typedef BOOL (WINAPI *PFN_QueryFullProcessImageNameW)(HANDLE, DWORD, LPWSTR, PDWORD);
// where is Arc.exe? 1) a running Arc.exe knows, 2) the list of installed programs, 3) the usual folders on every fixed drive
static std::wstring DetectArcPath() {
    PFN_QueryFullProcessImageNameW query = (PFN_QueryFullProcessImageNameW)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryFullProcessImageNameW");
    PidList arc = ArcPids(Snapshot());
    for (size_t i = 0; query && i < arc.size(); i++) {
        HANDLE h = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, arc[i]);
        if (!h) continue;
        wchar_t buf[MAX_PATH * 2];
        DWORD n = MAX_PATH * 2;
        BOOL ok = query(h, 0, buf, &n);
        CloseHandle(h);
        if (ok && FileExists(buf)) return std::wstring(buf);
    }
    const REGSAM views[2] = { KEY_WOW64_64KEY, KEY_WOW64_32KEY };
    for (int v = 0; v < 2; v++) {
        HKEY hk;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0, KEY_READ | views[v], &hk) != ERROR_SUCCESS) continue;
        wchar_t name[256];
        for (DWORD idx = 0;; idx++) {
            DWORD len = 256;
            if (RegEnumKeyExW(hk, idx, name, &len, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            HKEY sub;
            if (RegOpenKeyExW(hk, name, 0, KEY_READ | views[v], &sub) != ERROR_SUCCESS) continue;
            std::wstring display = RegStr(sub, L"DisplayName"), loc = RegStr(sub, L"InstallLocation");
            RegCloseKey(sub);
            if (_wcsicmp(display.c_str(), L"Arc") != 0 || loc.empty()) continue;
            while (!loc.empty() && (loc[loc.size() - 1] == L'\\' || loc[loc.size() - 1] == L'"')) loc.erase(loc.size() - 1);
            if (!loc.empty() && loc[0] == L'"') loc.erase(0, 1);
            if (FileExists(loc + L"\\Arc.exe")) { RegCloseKey(hk); return loc + L"\\Arc.exe"; }
        }
        RegCloseKey(hk);
    }
    DWORD drives = GetLogicalDrives();
    for (int d = 0; d < 26; d++) {
        if (!(drives & (1u << d))) continue;
        std::wstring root = std::wstring(1, (wchar_t)(L'A' + d)) + L":\\";
        if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
        if (FileExists(root + L"Program Files (x86)\\Arc\\Arc.exe")) return root + L"Program Files (x86)\\Arc\\Arc.exe";
        if (FileExists(root + L"Program Files\\Arc\\Arc.exe")) return root + L"Program Files\\Arc\\Arc.exe";
    }
    return L"";
}
// when the configured Arc.exe does not exist: look for it and (if found) save the new location to the settings file
static void AutoConfigArcPath() {
    if (FileExists(S.arcPath)) return;
    std::wstring found = DetectArcPath();
    if (found.empty()) { Log(L"Arc.exe was not found at the configured location and could not be detected"); return; }
    S.arcPath = found;
    WritePrivateProfileStringW(L"Settings", L"ArcPath", found.c_str(), g_iniPath.c_str());
    Log(L"Arc.exe detected automatically; ArcPath updated");
}

// ------------------------------------------------------------------ private servers
// SIGN IN in private mode: start the configured program, wait for the game client and its window, then type the login
// (Enter x N for the start-up pop-up, username, Tab x N, password, Enter). It never touches Arc.
static PidList ClaimedPids();
struct PrivStep { int kind; DWORD pause; };   // kind: 0 = Enter, 1 = Tab, 2 = username, 3 = password, 4 = Escape
enum { PRV_NONE, PRV_CLIENT, PRV_WINDOW, PRV_TYPING };
struct PrivState {
    int row, phase;
    DWORD start, lastCheck, windowSeen, nextAt, launchedPid;
    int refocus;
    HWND hwnd;
    PidList base;
    std::vector<PrivStep> steps;
    size_t idx;
};
static PrivState g_priv;

static bool PrivProcessAlive(DWORD pid) {
    if (!pid) return false;
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return false;
    bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
}
static void PrivEnd(const std::wstring& text, COLORREF col, bool transient) {
    KillTimer(g_hwnd, ID_PRIVTIMER);
    g_priv.phase = PRV_NONE;
    g_priv.row = -1;
    g_priv.steps.clear();
    FinishActive(text, col, transient);
}
static void PrivateCancel() {
    int i = g_priv.row;
    Row& r = g_rows[i];
    if (g_priv.launchedPid && PrivProcessAlive(g_priv.launchedPid)) KillPid(g_priv.launchedPid);   // the program this sign-in started
    if (r.gamePid == g_priv.launchedPid) r.gamePid = 0;
    Log(L"private sign-in cancelled by user");
    if (r.gamePid && PrivProcessAlive(r.gamePid)) PrivEnd(L"Running (PID " + std::to_wstring((long long)r.gamePid) + L")", cGreen, false);   // a client started by a launcher stays open
    else { r.gamePid = 0; PrivEnd(L"Cancelled - the program that was started was closed", cGray, true); }
}
static void PrivateBuildSteps() {
    g_priv.steps.clear();
    PrivStep st;
    for (int k = 0; k < S.privEnters; k++) { st.kind = S.privPopupEsc ? 4 : 0; st.pause = (DWORD)((k == S.privEnters - 1) ? S.privPausePopup : S.privPauseStep); g_priv.steps.push_back(st); }
    st.kind = 2; st.pause = (DWORD)S.privPauseStep; g_priv.steps.push_back(st);
    for (int k = 0; k < S.privTabs; k++) { st.kind = 1; st.pause = (DWORD)S.privPauseStep; g_priv.steps.push_back(st); }
    st.kind = 3; st.pause = (DWORD)S.privPauseStep; g_priv.steps.push_back(st);
    if (S.privEnterAfter) { st.kind = 0; st.pause = 0; g_priv.steps.push_back(st); }
    g_priv.idx = 0;
}
static void PrivateClearBox() {
    if (S.privClear <= 0) return;
    TapKey(VK_END);
    for (int k = 0; k < S.privClear; k++) TapKey(VK_BACK);
}
static void PrivateTick() {
    if (g_priv.phase == PRV_NONE || g_priv.row < 0 || g_priv.row >= (int)g_rows.size()) return;
    int i = g_priv.row;
    Row& r = g_rows[i];
    DWORD now = GetTickCount();
    double elapsed = (now - g_priv.start) / 1000.0;

    if (g_priv.phase == PRV_CLIENT) {   // wait for the game client process
        if (now - g_priv.lastCheck < 1000) return;
        g_priv.lastCheck = now;
        PidList fresh = Minus(Minus(GamePids(Snapshot()), g_priv.base), ClaimedPids());
        if (!fresh.empty()) {
            r.gamePid = fresh[0];
            Log(L"game client found (pid " + std::to_wstring((long long)r.gamePid) + L")");
            if (!S.autoFill) { PrivEnd(L"Running (PID " + std::to_wstring((long long)r.gamePid) + L")", cGreen, false); return; }
            g_priv.phase = PRV_WINDOW;
            g_priv.windowSeen = 0;
            SetStatus(i, L"Game client started (PID " + std::to_wstring((long long)r.gamePid) + L") - waiting for its window", cWhite);
        } else if (elapsed > S.privWindowWait) {
            Log(L"timed out waiting for the game client");
            PrivEnd(L"Timed out waiting for the game client", cAmber, true);
        }
        return;
    }
    if (g_priv.phase == PRV_WINDOW) {   // wait for its window, then a few more seconds
        if (now - g_priv.lastCheck < 500) return;
        g_priv.lastCheck = now;
        if (!PrivProcessAlive(r.gamePid)) { r.gamePid = 0; PrivEnd(L"The game client closed before the login", cAmber, true); return; }
        PidList one;
        one.push_back(r.gamePid);
        HWND h = FindVisibleWindow(one);
        if (!h) {
            g_priv.windowSeen = 0;
            if (elapsed > S.privWindowWait) { Log(L"timed out waiting for the game window"); PrivEnd(L"Timed out waiting for the game window", cAmber, true); }
            return;
        }
        if (!g_priv.windowSeen) g_priv.windowSeen = now ? now : 1;
        if (now - g_priv.windowSeen < (DWORD)S.privFirstKey * 1000) return;
        g_priv.hwnd = h;
        PrivateBuildSteps();
        g_priv.refocus = 0;
        g_priv.nextAt = now;
        g_priv.phase = PRV_TYPING;
        Log(L"game window found - typing the login");
        SetStatus(i, L"Typing the login...", cWhite);
        return;
    }

    // PRV_TYPING: one step at a time, so the manager never freezes and CANCEL works at any moment
    if (now < g_priv.nextAt) return;
    if (g_priv.idx >= g_priv.steps.size()) {
        Log(L"login typed");
        PrivEnd(L"Running (PID " + std::to_wstring((long long)r.gamePid) + L")", cGreen, false);
        return;
    }
    if (!PrivProcessAlive(r.gamePid)) { r.gamePid = 0; PrivEnd(L"The game client closed during the login", cAmber, true); return; }
    PidList one;
    one.push_back(r.gamePid);
    if (!g_priv.hwnd || !IsWindow(g_priv.hwnd)) g_priv.hwnd = FindVisibleWindow(one);
    DWORD fpid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &fpid);
    if (fpid != r.gamePid) {   // the game window must have the keyboard
        if (++g_priv.refocus > 10) { Log(L"could not focus the game window"); PrivEnd(L"Could not focus the game window - the login was NOT typed", cAmber, true); return; }
        if (g_priv.hwnd) BringToFront(g_priv.hwnd);
        g_priv.nextAt = now + 300;
        return;
    }
    g_priv.refocus = 0;
    PrivStep st = g_priv.steps[g_priv.idx++];
    if (st.kind == 0) TapKey(VK_RETURN);
    else if (st.kind == 4) TapKey(VK_ESCAPE);
    else if (st.kind == 1) TapKey(VK_TAB);
    else if (st.kind == 2) {
        std::wstring user = Trim(GetText(r.user));
        Log(L"typing username (" + std::to_wstring((long long)user.size()) + L" chars)");
        PrivateClearBox();
        TypeText(user);
    } else if (st.kind == 3) {
        std::wstring pass = GetText(r.pass);
        if (pass.empty()) { Log(L"no password saved - stopping after the username"); PrivEnd(L"Username typed - no password saved, enter it in the game", cAmber, false); return; }
        Log(L"typing password (" + std::to_wstring((long long)pass.size()) + L" chars)");
        PrivateClearBox();
        TypeText(pass);
    }
    g_priv.nextAt = GetTickCount() + st.pause;
}
static void PrivatePlay(int i) {
    if (g_active.row >= 0) {
        if (g_active.row == i && g_active.priv) PrivateCancel();   // the button reads CANCEL while it works
        else Msg(L"Another account is still launching. Wait for it to finish, or cancel it first.", L"Busy");
        return;
    }
    Row& r = g_rows[i];
    if (r.gamePid) { Msg(L"That account already has a game client running.", L"Already running"); return; }
    if (Trim(GetText(r.user)).empty()) { Msg(L"Type an account name in the box first.", L"No name"); return; }
    if (HasControlChars(GetText(r.user)) || HasControlChars(GetText(r.pass)) || HasControlChars(GetText(r.notes))) { WarnBadChars(L"Remove them and try again."); return; }
    if (S.privPath.empty() || !FileExists(S.privPath)) {
        Msg(L"Set the client or launcher location first: gear icon > Private Servers.", L"Private servers");
        return;
    }
    SaveAccounts();
    PidList base = GamePids(Snapshot());   // clients that are already running do not count
    std::wstring cmd = L"\"" + S.privPath + L"\"";
    if (!S.privFlags.empty()) cmd += L" " + S.privFlags;   // the flags are passed exactly as typed
    size_t cut = S.privPath.find_last_of(L"\\/");   // the program starts in its own folder
    std::wstring dir = (cut == std::wstring::npos) ? L"." : S.privPath.substr(0, cut);
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessW(NULL, &buf[0], NULL, NULL, FALSE, 0, NULL, dir.c_str(), &si, &pi)) {
        std::wstring m = L"The program could not be started (error " + std::to_wstring((long long)GetLastError()) + L").\n\nCheck the location on the Private Servers page.";
        Msg(m.c_str(), L"Private servers");
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    g_active.row = i;
    g_active.priv = true;
    g_active.phase = PH_WAITING;
    g_priv.row = i;
    g_priv.phase = PRV_CLIENT;
    g_priv.start = GetTickCount();
    g_priv.lastCheck = 0;
    g_priv.windowSeen = 0;
    g_priv.nextAt = 0;
    g_priv.launchedPid = pi.dwProcessId;
    g_priv.refocus = 0;
    g_priv.hwnd = NULL;
    g_priv.base = base;
    g_priv.steps.clear();
    g_priv.idx = 0;
    SetSignText(i, L"CANCEL");
    SetStatus(i, L"Program started - waiting for the game client", cWhite);
    Log(L"---- SIGN IN (private server), row " + std::to_wstring((long long)(i + 1)) + L" ----");
    Log(L"started the configured program (pid " + std::to_wstring((long long)pi.dwProcessId) + L")");
    SetTimer(g_hwnd, ID_PRIVTIMER, 100, NULL);
}

static void StartPlay(int i) {
    if (S.privateMode) { PrivatePlay(i); return; }   // private servers: a separate path, the Arc code below is not involved
    // Arc was already closed and we are only waiting for the game client: CANCEL stops waiting
    if (g_rows[i].pending) {
        g_rows[i].pending = false;
        CloseLaunchLeftovers(g_rows[i].pendingLaunchBase);
        SetSignText(i, L"SIGN IN");
        SetStatus(i, L"Cancelled - Arc, launcher and patcher closed", cGray, true);
        Log(L"pending launch cancelled by user");
        return;
    }
    if (g_active.row >= 0) {
        if (g_active.row == i) {
            if (g_active.phase == PH_HIDDEN) {
                // the hidden-login thread is still running: ask it to stop rather than touching Arc from here.
                // It checks this flag between steps, kills Arc itself, and reports back (Cancelled) via WM_HIDDENLOGIN_DONE.
                g_hiddenCancel = true;
                SetStatus(i, L"Cancelling - this can take a few seconds", cWhite);
                return;
            }
            CloseLaunchLeftovers(g_active.launchBase);
            if (g_rows[i].gamePid) FinishActive(L"Running (PID " + std::to_wstring((long long)g_rows[i].gamePid) + L")", cGreen);   // the game client was already up
            else FinishActive(L"Cancelled - Arc, launcher and patcher closed", cGray, true);
            Log(L"sign-in cancelled by user");
        }
        else Msg(L"Another account is still launching. Wait for it to finish, or cancel it first.", L"Busy");
        return;
    }
    Row& r = g_rows[i];
    if (r.gamePid) { Msg(L"That account already has a game client running.", L"Already running"); return; }
    std::wstring name = Trim(GetText(r.user));
    if (name.empty()) { Msg(L"Type an account name in the box first.", L"No name"); return; }
    if (HasControlChars(GetText(r.user)) || HasControlChars(GetText(r.pass)) || HasControlChars(GetText(r.notes))) { WarnBadChars(L"Remove them and try again."); return; }
    if (!FileExists(S.arcPath)) AutoConfigArcPath();   // maybe Arc was installed (or moved) after the last start
    if (!IsArcExeName(S.arcPath)) {
        Msg(L"The Arc Location must point to a file named Arc.exe.\n\nChange it with the gear button (bottom right).", L"Arc Location");
        return;
    }
    if (!FileExists(S.arcPath)) {
        Msg((L"Arc.exe not found at:\n" + S.arcPath + L"\n\nSet the Arc Location with the gear button (bottom right).").c_str(), L"Arc not found");
        return;
    }

    if (S.useHiddenLogin) {
        std::wstring pass = GetText(r.pass);
        SaveAccounts();
        Log(L"---- SIGN IN (hidden), row " + std::to_wstring((long long)(i + 1)) + L" ----");

        std::vector<Proc> snap = Snapshot();
        g_active.row = i;
        g_active.phase = PH_HIDDEN;
        g_active.start = GetTickCount();
        g_active.gameBase = GamePids(snap);
        g_active.launchBase = PidsByName(snap, L"launcher.exe", L"patcher.exe");
        g_active.arcBase = ArcPids(snap);
        g_active.arcPids.clear();
        g_active.hwnd = NULL;
        g_active.hwndSince = g_active.start;
        g_active.seenAt = 0;
        g_active.triggerLauncher = false;

        g_hiddenCancel = false;
        HiddenLoginTiming t = HiddenLoginTimingFromSettings(S);
        std::wstring arcPath = S.arcPath;
        g_hiddenThread = std::thread([i, arcPath, name, pass, t]() {
            HiddenLoginOrchestrator orch;
            HiddenLoginResult res = orch.Run(arcPath, name, pass, t, &g_hiddenCancel);
            PostMessageW(g_hwnd, WM_HIDDENLOGIN_DONE, (WPARAM)i, (LPARAM)(int)res);
        });

        SetSignText(i, L"CANCEL");
        SetStatus(i, L"Signing in hidden - this can take a minute (CANCEL to stop)", cWhite);
        ShowHiddenLoginPopup();
        return;
    }

    // a still-running Arc would just take focus instead of starting fresh, so close it first
    PidList existing = ArcPids(Snapshot());
    for (size_t k = 0; k < existing.size(); k++) KillPid(existing[k]);
    for (int k = 0; k < 8 && !ArcPids(Snapshot()).empty(); k++) Sleep(500);
    if (!ArcPids(Snapshot()).empty()) {
        Msg(L"An Arc process is still running and couldn't be closed. Close it in Task Manager and try again.", L"Arc still running");
        return;
    }

    SaveAccounts();
    Log(L"---- SIGN IN, row " + std::to_wstring((long long)(i + 1)) + L" ----");
    Log(L"Arc processes closed before launch: " + std::to_wstring((long long)existing.size()));

    std::vector<Proc> snap = Snapshot();
    g_active.row = i;
    g_active.phase = S.autoFill ? PH_LOGIN : PH_WAITING;
    g_active.start = GetTickCount();
    g_active.gameBase = GamePids(snap);
    g_active.launchBase = PidsByName(snap, L"launcher.exe", L"patcher.exe");
    g_active.arcBase = ArcPids(snap);
    g_active.arcPids.clear();
    g_active.hwnd = NULL;
    g_active.hwndSince = g_active.start;
    g_active.seenAt = 0;
    g_active.triggerLauncher = false;

    if (!LaunchArc()) {
        Log(L"CreateProcess failed, error " + std::to_wstring((long long)GetLastError()));
        g_active.row = -1;
        g_active.phase = PH_NONE;
        Msg(L"Could not start Arc.exe.", L"Launch failed");
        return;
    }
    Log(L"started Arc.exe");
    SetSignText(i, L"CANCEL");
    if (S.autoFill) {
        SetStatus(i, L"Waiting for Arc's login window - don't click elsewhere", cWhite);
    } else {
        SetClipboardText(name);
        SetStatus(i, L"Arc opened - sign in as '" + name + L"' and click Play (name copied)", cWhite);
    }
}

static void StopClient(int i) {
    Row& r = g_rows[i];
    if (!r.gamePid) return;
    DWORD pid = r.gamePid;
    // never kill a pid that is no longer the game client (pids get reused)
    if (!Has(GamePids(Snapshot()), pid)) { r.gamePid = 0; SetStatus(i, L"Stopped", cGray, true); EnableWindow(r.stop, FALSE); return; }
    if (S.confirmStop) {
        std::wstring q = L"Force close the game client for '" + Trim(GetText(r.user)) + L"' (PID " + std::to_wstring((long long)pid) +
                         L")?\n\nThis ends it immediately. Anything unsaved in the game is lost.";
        if (MessageBoxW(g_hwnd, q.c_str(), L"Stop client", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    if (KillPid(pid)) {
        Log(L"STOP button: closed game client pid " + std::to_wstring((long long)pid));
        r.gamePid = 0;
        SetStatus(i, L"Stopped (closed by manager)", cGray, true);
        EnableWindow(r.stop, FALSE);
    } else {
        SetStatus(i, L"Could not close it (error " + std::to_wstring((long long)GetLastError()) + L")", cAmber, true);
    }
}

static PidList ClaimedPids() {
    PidList out;
    for (size_t i = 0; i < g_rows.size(); i++) if (g_rows[i].gamePid) out.push_back(g_rows[i].gamePid);
    return out;
}

// ---- remembering running game clients between runs (session.txt: username <TAB> pid <TAB> start time)
static std::wstring g_lastSession;
static bool ProcessStartTime(DWORD pid, unsigned long long& out) {
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!h) h = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid);
    if (!h) return false;
    FILETIME c, e, k, u;
    BOOL ok = GetProcessTimes(h, &c, &e, &k, &u);
    CloseHandle(h);
    if (!ok) return false;
    out = ((unsigned long long)c.dwHighDateTime << 32) | (unsigned long long)c.dwLowDateTime;
    return true;
}
static std::wstring SessionText() {
    std::wstring all;
    for (size_t i = 0; i < g_rows.size(); i++) {
        Row& r = g_rows[i];
        if (!r.gamePid) continue;
        if (r.gameStartPid != r.gamePid) {
            r.gameStartPid = r.gamePid;
            r.gameStart = 0;
            ProcessStartTime(r.gamePid, r.gameStart);
        }
        std::wstring u = Trim(GetText(r.user));
        if (!r.gameStart || u.empty()) continue;
        all += u + L"\t" + std::to_wstring((long long)r.gamePid) + L"\t" + std::to_wstring(r.gameStart) + L"\r\n";
    }
    return all;
}
static void SaveSession() {
    std::wstring now = SessionText();
    if (now == g_lastSession) return;
    g_lastSession = now;
    if (now.empty()) DeleteFileW(g_sessionPath.c_str());
    else WriteWholeFile(g_sessionPath, ToUtf8(now));
}
// at start-up: game clients that were running when the manager was closed are picked up again
static void AdoptSession() {
    std::string raw;
    if (!ReadWholeFile(g_sessionPath, raw)) return;
    std::wstring text = FromUtf8(raw.data(), (int)raw.size());
    PidList games = GamePids(Snapshot());
    size_t start = 0;
    while (start < text.size()) {
        size_t nl = text.find(L'\n', start);
        std::wstring line = text.substr(start, (nl == std::wstring::npos) ? std::wstring::npos : nl - start);
        start = (nl == std::wstring::npos) ? text.size() : nl + 1;
        while (!line.empty() && line[line.size() - 1] == L'\r') line.erase(line.size() - 1);
        size_t t1 = line.find(L'\t');
        size_t t2 = (t1 == std::wstring::npos) ? t1 : line.find(L'\t', t1 + 1);
        if (t2 == std::wstring::npos) continue;
        std::wstring user = line.substr(0, t1);
        DWORD pid = (DWORD)_wcstoui64(line.substr(t1 + 1, t2 - t1 - 1).c_str(), NULL, 10);
        unsigned long long saved = _wcstoui64(line.substr(t2 + 1).c_str(), NULL, 10);
        unsigned long long actual = 0;
        if (!pid || !Has(games, pid) || !ProcessStartTime(pid, actual) || actual != saved || Has(ClaimedPids(), pid)) continue;
        for (size_t i = 0; i < g_rows.size(); i++) {
            Row& r = g_rows[i];
            if (r.gamePid || _wcsicmp(Trim(GetText(r.user)).c_str(), user.c_str()) != 0) continue;
            r.gamePid = pid;
            r.gameStartPid = pid;
            r.gameStart = actual;
            SetStatus((int)i, L"Running (PID " + std::to_wstring((long long)pid) + L")" /* + L" - found again" */, cGreen);
            EnableWindow(r.stop, TRUE);
            Log(L"found game client " + std::to_wstring((long long)pid) + L" again for row " + std::to_wstring((long long)(i + 1)));
            break;
        }
    }
    g_lastSession = text;
    SaveSession();   // forget entries that were not found
}
// the game windows get the Notes text of their row as title (only the game client: not the launcher or patcher).
// The client opens and closes windows while it loads, so for a while after it started every large visible window is re-checked every second.
struct RenameCtx { DWORD pid; const wchar_t* title; int found; int renamed; wchar_t cls[64]; };
static BOOL CALLBACK RenameEnum(HWND h, LPARAM lp) {
    RenameCtx* c = (RenameCtx*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != c->pid || !IsWindowVisible(h)) return TRUE;
    RECT r;
    GetWindowRect(h, &r);
    if (r.right - r.left < 200 || r.bottom - r.top < 150) return TRUE;
    c->found++;
    wchar_t cur[512];
    cur[0] = 0;
    DWORD_PTR res = 0;
    if (!SendMessageTimeoutW(h, WM_GETTEXT, 512, (LPARAM)cur, SMTO_ABORTIFHUNG, 500, &res)) return TRUE;   // not responding: try again later
    cur[511] = 0;
    if (wcscmp(cur, c->title) == 0) return TRUE;
    if (SendMessageTimeoutW(h, WM_SETTEXT, 0, (LPARAM)c->title, SMTO_ABORTIFHUNG, 1000, &res)) {
        if (c->renamed == 0) GetClassNameW(h, c->cls, 64);
        c->renamed++;
    }
    return TRUE;
}
static void ApplyWindowTitles() {
    if (!S.renameWindows) return;
    DWORD now = GetTickCount();
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    unsigned long long nowFt = ((unsigned long long)ft.dwHighDateTime << 32) | (unsigned long long)ft.dwLowDateTime;
    for (size_t i = 0; i < g_rows.size(); i++) {
        Row& r = g_rows[i];
        if (!r.gamePid) { r.titlePid = 0; r.titleSeen = 0; continue; }
        if (r.titlePid != r.gamePid) { r.titlePid = r.gamePid; r.title.clear(); r.titleSeen = 0; r.titleLogs = 0; }
        std::wstring notes = Trim(GetText(r.notes));
        // how long ago did the client start? (start time of the process; the first sighting if that is unknown)
        double age;
        if (r.gameStart && nowFt >= r.gameStart) age = (double)(nowFt - r.gameStart) / 10000000.0;
        else { if (!r.titleSeen) r.titleSeen = now ? now : 1; age = (now - r.titleSeen) / 1000.0; }
        bool inPeriod = age < S.renameDurationSeconds;
        bool notesChanged = (notes != r.title);   // r.title = the Notes text handled last
        if (!inPeriod && !notesChanged) continue;
        if (notes.empty()) { r.title = notes; continue; }
        RenameCtx c;
        ZeroMemory(&c, sizeof(c));
        c.pid = r.gamePid;
        c.title = notes.c_str();
        EnumWindows(RenameEnum, (LPARAM)&c);
        if (c.renamed > 0 && r.titleLogs < 40) {
            r.titleLogs++;
            Log(L"renamed " + std::to_wstring((long long)c.renamed) + L" game window(s) of row " + std::to_wstring((long long)(i + 1)) +
                L" (window class " + std::wstring(c.cls) + L")" + (r.titleLogs == 40 ? L" - further renames are not logged" : L""));
        }
        if (inPeriod || c.found > 0) r.title = notes;   // after the period: keep trying only until a window was found
    }
}
// transient messages (Stopped, Cancelled, Timed out...) go back to Idle after a while
static void ExpireStatuses() {
    if (S.statusResetSeconds <= 0) return;
    DWORD now = GetTickCount();
    for (size_t i = 0; i < g_rows.size(); i++) {
        Row& r = g_rows[i];
        if (!r.statusTransient || r.pending || g_active.row == (int)i) continue;
        if ((now - r.statusSince) >= (DWORD)S.statusResetSeconds * 1000) SetStatus((int)i, L"Idle", cGray, false);
    }
}

static void UpdateStateCore() {
    std::vector<Proc> snap = Snapshot();
    PidList arcNow = ArcPids(snap);
    PidList gameNow = GamePids(snap);
    DWORD now = GetTickCount();

    // rows whose game client has exited
    for (size_t i = 0; i < g_rows.size(); i++) {
        Row& r = g_rows[i];
        if (r.gamePid && !Has(gameNow, r.gamePid)) { r.gamePid = 0; SetStatus((int)i, L"Stopped", cGray, true); }
        EnableWindow(r.stop, r.gamePid != 0);
    }

    // rows whose Arc was closed early: time out, or hand them a newly started game client (oldest first)
    for (size_t i = 0; i < g_rows.size(); i++) {
        Row& r = g_rows[i];
        if (r.pending && (now - r.pendingSince) > (DWORD)S.pendingTimeoutSeconds * 1000) {
            r.pending = false;
            SetSignText((int)i, L"SIGN IN");
            SetStatus((int)i, L"Timed out waiting for the game client", cAmber, true);
            Log(L"pending launch timed out");
        }
    }

    // Arc is already closed and we're waiting for the game client (true for both Launcher Modes - Hidden Arc
    // Mode's own thread returns the instant the launcher/patcher is detected, so from here on it is just a
    // pending row like Show Arc Mode's), so automatically click Start on the launcher/patcher until it closes
    // or we time out. The "Starting Game" popup (separate from the "Obtaining ARC / PWI TOKEN Now" popup, which
    // already closed) covers this whole phase, in both modes alike.
    if (AutoClickStartOn()) {
        for (size_t i = 0; i < g_rows.size(); i++) {
            Row& r = g_rows[i];
            if (!r.pending) continue;
            if ((now - r.pendingSince) > (DWORD)S.patcherStartTimeoutSec * 1000) continue;
            if (r.lastStartClickAt != 0 && (now - r.lastStartClickAt) < (DWORD)S.patcherStartPollIntervalMs) continue;
            r.lastStartClickAt = now;
            PidList toolPids = Minus(PidsByName(snap, L"launcher.exe", L"patcher.exe"), r.pendingLaunchBase);
            if (toolPids.empty()) {
                // only trust this as "Start worked and it closed" once we actually saw it running; an empty read
                // before that just means it has not finished launching yet (the launcher.exe process it starts as
                // can briefly hand off to patcher.exe, with neither name matching for an instant)
                continue;
            }
            if (!r.startSawTool) { r.startSawTool = true; r.startToolFirstSeenAt = now; continue; }   // give it a moment to reach its real size before the first click
            if ((now - r.startToolFirstSeenAt) < 1500) continue;   // still settling
            HWND toolHwnd;
            if (HL_FindReadyPatcherWindow(toolPids, toolHwnd)) HL_SendClickAt(toolHwnd, 853, 557);   // the patcher's Start button (confirmed coordinate)
        }
    }
    PidList claimed = ClaimedPids();
    for (size_t g = 0; g < gameNow.size(); g++) {
        if (Has(claimed, gameNow[g])) continue;
        int best = -1;
        for (size_t i = 0; i < g_rows.size(); i++) {
            if (!g_rows[i].pending || Has(g_rows[i].pendingBase, gameNow[g])) continue;
            if (best < 0 || g_rows[i].pendingSince < g_rows[best].pendingSince) best = (int)i;
        }
        if (best >= 0) {
            Row& r = g_rows[best];
            r.gamePid = gameNow[g];
            r.pending = false;
            SetSignText(best, L"SIGN IN");
            claimed.push_back(gameNow[g]);
            SetStatus(best, L"Running (PID " + std::to_wstring((long long)r.gamePid) + L")", cGreen);
            EnableWindow(r.stop, TRUE);
            Log(L"assigned game client " + std::to_wstring((long long)r.gamePid) + L" to a pending row");
            KillLaunchTools(r.pendingLaunchBase, best);
        }
    }

    // "Starting Game" covers the whole click-Start phase above; close it the instant no row is in that phase any
    // more - including the instant a row above just got matched to a real elementclient.exe / elementclient_64.exe
    // (gameNow is built from GamePids(), which only matches those two process names), and on cancel or timeout too.
    bool stillStarting = false;
    if (AutoClickStartOn()) {
        for (size_t i = 0; i < g_rows.size(); i++) {
            if (g_rows[i].pending && (now - g_rows[i].pendingSince) <= (DWORD)S.patcherStartTimeoutSec * 1000) {
                stillStarting = true;
                break;
            }
        }
    }
    if (stillStarting) ShowStartingPopup();
    else CloseStartingPopup();

    if (g_active.row < 0) return;
    if (g_active.priv) return;   // a private-server sign-in is handled by PrivateTick
    if (g_active.phase == PH_HIDDEN) return;   // a hidden-login thread is handling this row; see WM_HIDDENLOGIN_DONE
    Active& a = g_active;
    Row& r = g_rows[a.row];
    double elapsed = (now - a.start) / 1000.0;
    a.arcPids = Minus(arcNow, a.arcBase);

    // what tells us the launch has started: launcher.exe spawned by THIS Arc, or a new game client
    PidList newGame = Minus(Minus(gameNow, a.gameBase), ClaimedPids());
    PidList launch = LauncherPidsOf(snap, a.arcPids);   // launcher.exe / patcher.exe started by THIS Arc
    if (a.phase != PH_CLOSING && (!newGame.empty() || !launch.empty())) {
        a.phase = PH_CLOSING;
        a.seenAt = now;
        if (!newGame.empty()) { a.triggerLauncher = false; r.gamePid = newGame[0]; }
        else a.triggerLauncher = true;
        Log(std::wstring(L"trigger=") + (a.triggerLauncher ? L"launcher" : L"game") + L" - closing Arc soon");
        return;
    }

    if (a.phase == PH_LOGIN) {
        HWND h = a.arcPids.empty() ? NULL : FindVisibleWindow(a.arcPids);
        if (h) {
            if (h != a.hwnd) { a.hwnd = h; a.hwndSince = now; Log(L"Arc window appeared / changed"); }
            else if ((now - a.hwndSince) >= (DWORD)S.loginDelayMs && elapsed >= S.minWaitSeconds) {
                a.phase = PH_WAITING;
                Log(L"window stable, " + std::to_wstring((long long)(int)elapsed) + L"s since start -> typing");
                bool submitted = InvokeAutoFill();
                if (submitted && S.clickArcPlay) { a.phase = PH_CLICKPLAY; a.playClickStart = now; }
            }
        } else if (elapsed > S.windowTimeoutSeconds) {
            a.phase = PH_WAITING;
            Log(L"timed out finding a visible Arc window");
            Fallback(a.row, L"Couldn't find Arc's login window");
        }
    } else if (a.phase == PH_CLICKPLAY) {
        // Show Arc Mode: credentials were submitted; wait for Arc to swap from the login page to its real
        // library/Play page (clicking too soon can hit an unfinished placeholder instead) and click Play there -
        // the same confirmed coordinate Hidden Arc Mode uses, found the same way (HL_FindLargestArcWindow)
        if (elapsed > S.timeoutSeconds) { FinishActive(L"Timed out waiting for a game client", cAmber, true); return; }
        if ((now - a.playClickStart) < 1500) return;   // give Arc a moment to swap pages before the first attempt
        HWND mainHwnd = HL_FindLargestArcWindow();
        if (mainHwnd) {
            HL_SendClickAt(mainHwnd, 288, 405);   // Arc's Play button (confirmed coordinate)
            Log(L"clicked Play automatically (show arc mode)");
            a.phase = PH_WAITING;
        }
    } else if (a.phase == PH_WAITING) {
        if (elapsed > S.timeoutSeconds) FinishActive(L"Timed out waiting for a game client", cAmber, true);
    } else if (a.phase == PH_CLOSING) {
        // no delay: Arc is closed the instant the launcher/patcher (or game client) is detected
        // close only the Arc process(es) that were started for this launch
        PidList mine = Minus(ArcPids(Snapshot()), a.arcBase);
        for (size_t k = 0; k < mine.size(); k++) KillPid(mine[k]);
        if (r.gamePid) {
            KillLaunchTools(a.launchBase, a.row);
            FinishActive(L"Running (PID " + std::to_wstring((long long)r.gamePid) + L")", cGreen);
        } else {
            // Arc is closed; the row picks up its game client when it appears
            r.pending = true;
            r.pendingSince = now;
            r.pendingBase = a.gameBase;
            r.pendingLaunchBase = a.launchBase;
            r.lastStartClickAt = 0;
            r.hideTools = false;   // Show Arc Mode: the launcher/patcher stays visible
            r.startSawTool = false; r.startToolFirstSeenAt = 0;
            int waitRow = a.row;
            FinishActive(L"Arc closed - waiting for game client (CANCEL to stop)", cWhite);
            SetSignText(waitRow, L"CANCEL");
        }
    }
}

// Hidden Arc Mode: the game's launcher / patcher window is kept off-screen too, the same way Arc's is (moved, not
// hidden or minimized, so it still counts as visible and keeps its real size for the Start click). Runs 10 times a
// second, only while a Hidden Arc Mode row is waiting for its game client; Show Arc Mode rows are never touched.
static BOOL CALLBACK HL_MoveOffEnum(HWND h, LPARAM lp) {
    const PidList* pids = (const PidList*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!Has(*pids, pid)) return TRUE;
    RECT r;
    if (GetWindowRect(h, &r) && r.left <= -30000) return TRUE;   // already off-screen
    SetWindowPos(h, NULL, -32000, -32000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    return TRUE;
}
static void HideLaunchToolWindows() {
    bool any = false;
    PidList base;
    for (size_t i = 0; i < g_rows.size(); i++) {
        if (!g_rows[i].pending || !g_rows[i].hideTools) continue;
        any = true;
        for (size_t k = 0; k < g_rows[i].pendingLaunchBase.size(); k++) base.push_back(g_rows[i].pendingLaunchBase[k]);
    }
    if (!any) return;
    PidList tools = Minus(PidsByName(Snapshot(), L"launcher.exe", L"patcher.exe"), base);
    if (tools.empty()) return;
    EnumWindows(HL_MoveOffEnum, (LPARAM)&tools);
}

static void UpdateDeleteButtons();
static void UpdateState() {
    UpdateStateCore();
    ExpireStatuses();
    UpdateDeleteButtons();
    SaveSession();
    ApplyWindowTitles();
}

// ------------------------------------------------------------------ background image
static HBITMAP g_bgSrc = NULL;       // the loaded image (kept as a GDI bitmap)
static int g_bgW = 0, g_bgH = 0;
static HBITMAP g_bgComposed = NULL;  // image laid out for the current window size, dimmed
static int g_bgCW = 0, g_bgCH = 0;

static HWND g_lblVersion, g_lblF1;
static bool g_hintScrolls = false;   // the plain-text warning is wider than its space and scrolls
static HWND g_tipMain = NULL;   // tooltip control of the main window
static void AddTip(HWND tt, HWND parent, HWND ctl, const wchar_t* text);
static void DelTip(HWND tt, HWND parent, HWND ctl);
static HWND g_panel, g_btnAdd, g_btnShowPw, g_btnImport, g_btnExport, g_btnMode, g_btnUpdate, g_btnStopAll, g_btnGear, g_btnLog, g_lblBlank, g_lblStorage;
static int g_scroll = 0;
static bool g_inLayout = false;

static const int ROW_H = 40, ROW_TOP = 4, LIST_TOP = 80, BOTTOM_H = 52;
static const int X_GRIP = 8, X_DEL = 34, X_USER = 66, X_PASS = 273, X_NOTES = 480, X_SIGN = 687, X_STOP = 817, X_STATUS = 901, FIELD_W = 195, SIGN_W = 122, STOP_W = 76;   // (the fields keep their old width; the buttons gave back a few pixels)

// paints the part of the background that lies behind rect rc of a window.
// (ox, oy) = where that window's client origin sits inside the main window's client area.
static void PaintBg(HDC dc, const RECT& rc, int ox, int oy) {
    FillRect(dc, &rc, g_brBg);
    if (!g_bgComposed) return;
    int sx = rc.left + ox, sy = rc.top + oy;
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    int x0 = std::max(0, sx), y0 = std::max(0, sy);
    int x1 = std::min(g_bgCW, sx + w), y1 = std::min(g_bgCH, sy + h);
    if (x1 <= x0 || y1 <= y0) return;
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(m, g_bgComposed);
    BitBlt(dc, rc.left + (x0 - sx), rc.top + (y0 - sy), x1 - x0, y1 - y0, m, x0, y0, SRCCOPY);
    SelectObject(m, old);
    DeleteDC(m);
}

static std::wstring FindBackgroundPath() {
    if (!S.bgImage.empty()) {
        if (FileExists(S.bgImage)) return S.bgImage;
        Log(L"background not found: " + S.bgImage);
    }
    const wchar_t* exts[] = { L"png", L"jpg", L"jpeg", L"bmp", L"gif" };
    std::wstring dirs[2] = { g_exeDir, g_configDir };
    for (int d = 0; d < 2; d++)
        for (int e = 0; e < 5; e++) {
            std::wstring p = dirs[d] + L"\\background." + exts[e];
            if (FileExists(p)) return p;
        }
    return std::wstring();
}

// GDI+ is loaded at run time (it ships with Windows XP and later), so there is no link-time dependency.
struct GdipStartupInput { DWORD GdiplusVersion; void* DebugEventCallback; BOOL SuppressBackgroundThread; BOOL SuppressExternalCodecs; };
typedef int (WINAPI *PFN_GdiplusStartup)(ULONG_PTR*, const GdipStartupInput*, void*);
typedef void (WINAPI *PFN_GdiplusShutdown)(ULONG_PTR);
typedef int (WINAPI *PFN_GdipCreateBitmapFromFile)(const wchar_t*, void**);
typedef int (WINAPI *PFN_GdipCreateHBITMAPFromBitmap)(void*, HBITMAP*, DWORD);
typedef int (WINAPI *PFN_GdipDisposeImage)(void*);

typedef int (WINAPI *PFN_GdipCreateBitmapFromStream)(IStream*, void**);

// Wraps the built-in background (an RCDATA resource inside the .exe) in a memory stream. Release() it when done.
static IStream* OpenEmbeddedBackground() {
    HRSRC res = FindResourceW(NULL, MAKEINTRESOURCEW(IDR_DEFAULT_BG), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!res) return NULL;
    DWORD size = SizeofResource(NULL, res);
    HGLOBAL loaded = LoadResource(NULL, res);
    const void* data = loaded ? LockResource(loaded) : NULL;
    if (!data || size == 0) return NULL;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!mem) return NULL;
    void* dst = GlobalLock(mem);
    if (!dst) { GlobalFree(mem); return NULL; }
    memcpy(dst, data, size);
    GlobalUnlock(mem);
    IStream* stream = NULL;
    if (CreateStreamOnHGlobal(mem, TRUE, &stream) != S_OK || !stream) { GlobalFree(mem); return NULL; }
    return stream;   // owns 'mem' and frees it on Release()
}

static void LoadBackgroundSource() {
    std::wstring path = FindBackgroundPath();   // empty = no external image, use the built-in one
    HMODULE lib = LoadLibraryW(L"gdiplus.dll");
    if (!lib) { Log(L"background: gdiplus.dll not available"); return; }
    PFN_GdiplusStartup startup = (PFN_GdiplusStartup)(void*)GetProcAddress(lib, "GdiplusStartup");
    PFN_GdiplusShutdown shutdown = (PFN_GdiplusShutdown)(void*)GetProcAddress(lib, "GdiplusShutdown");
    PFN_GdipCreateBitmapFromFile createFromFile = (PFN_GdipCreateBitmapFromFile)(void*)GetProcAddress(lib, "GdipCreateBitmapFromFile");
    PFN_GdipCreateBitmapFromStream createFromStream = (PFN_GdipCreateBitmapFromStream)(void*)GetProcAddress(lib, "GdipCreateBitmapFromStream");
    PFN_GdipCreateHBITMAPFromBitmap toHbitmap = (PFN_GdipCreateHBITMAPFromBitmap)(void*)GetProcAddress(lib, "GdipCreateHBITMAPFromBitmap");
    PFN_GdipDisposeImage dispose = (PFN_GdipDisposeImage)(void*)GetProcAddress(lib, "GdipDisposeImage");
    if (!startup || !shutdown || !createFromFile || !createFromStream || !toHbitmap || !dispose) { Log(L"background: GDI+ functions missing"); return; }

    ULONG_PTR token = 0;
    GdipStartupInput in;
    in.GdiplusVersion = 1; in.DebugEventCallback = NULL; in.SuppressBackgroundThread = FALSE; in.SuppressExternalCodecs = FALSE;
    if (startup(&token, &in, NULL) != 0) { Log(L"background: GdiplusStartup failed"); return; }

    DWORD argb = 0xFF000000u | ((DWORD)GetRValue(cBg) << 16) | ((DWORD)GetGValue(cBg) << 8) | (DWORD)GetBValue(cBg);
    HBITMAP hbm = NULL;
    std::wstring source;

    if (!path.empty()) {   // 1) an external image (config file, next to the program, or %AppData%)
        void* bmp = NULL;
        if (createFromFile(path.c_str(), &bmp) == 0 && bmp) {
            toHbitmap(bmp, &hbm, argb);
            dispose(bmp);   // the file is released here, so it can be replaced while the program runs
        }
        if (hbm) source = path;
        else Log(L"background: could not decode " + path + L", using the built-in image");
    }
    if (!hbm) {            // 2) the built-in default image
        IStream* stream = OpenEmbeddedBackground();
        if (stream) {
            void* bmp = NULL;
            if (createFromStream(stream, &bmp) == 0 && bmp) {
                toHbitmap(bmp, &hbm, argb);
                dispose(bmp);
            }
            stream->Release();
        }
        if (hbm) source = L"(built-in default)";
    }
    shutdown(token);
    if (!hbm) { Log(L"background: no image could be loaded"); return; }
    BITMAP bm;
    ZeroMemory(&bm, sizeof(bm));
    GetObjectW(hbm, sizeof(bm), &bm);
    g_bgSrc = hbm;
    g_bgW = bm.bmWidth;
    g_bgH = bm.bmHeight;
    Log(L"background loaded: " + source + L" (" + std::to_wstring((long long)g_bgW) + L"x" + std::to_wstring((long long)g_bgH) + L")");
}

// lays the image out for the current client size (fill/fit/stretch/tile/center) and dims it
static void RenderBackground(bool force) {
    if (!g_bgSrc || !g_hwnd) return;
    RECT cr;
    GetClientRect(g_hwnd, &cr);
    int w = cr.right, h = cr.bottom;
    if (w < 10 || h < 10) return;
    if (!force && g_bgComposed && w == g_bgCW && h == g_bgCH) return;

    HDC screen = GetDC(NULL);
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;       // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dib || !bits) { ReleaseDC(NULL, screen); return; }

    HDC mem = CreateCompatibleDC(screen);
    HGDIOBJ oldM = SelectObject(mem, dib);
    HDC src = CreateCompatibleDC(screen);
    HGDIOBJ oldS = SelectObject(src, g_bgSrc);

    RECT all = { 0, 0, w, h };
    FillRect(mem, &all, g_brBg);
    SetStretchBltMode(mem, HALFTONE);
    SetBrushOrgEx(mem, 0, 0, NULL);

    std::wstring mode = S.bgMode;
    if (mode == L"tile") {
        for (int ty = 0; ty < h; ty += g_bgH)
            for (int tx = 0; tx < w; tx += g_bgW)
                BitBlt(mem, tx, ty, g_bgW, g_bgH, src, 0, 0, SRCCOPY);
    } else {
        double dw, dh;
        if (mode == L"stretch") { dw = w; dh = h; }
        else if (mode == L"center") { dw = g_bgW; dh = g_bgH; }
        else if (mode == L"fit") { double sc = std::min((double)w / g_bgW, (double)h / g_bgH); dw = g_bgW * sc; dh = g_bgH * sc; }
        else { double sc = std::max((double)w / g_bgW, (double)h / g_bgH); dw = g_bgW * sc; dh = g_bgH * sc; }   // fill
        int dx = (int)((w - dw) / 2.0), dy = (int)((h - dh) / 2.0);
        if (mode == L"center") BitBlt(mem, dx, dy, g_bgW, g_bgH, src, 0, 0, SRCCOPY);
        else StretchBlt(mem, dx, dy, (int)(dw + 0.5), (int)(dh + 0.5), src, 0, 0, g_bgW, g_bgH, SRCCOPY);
    }
    GdiFlush();

    if (S.bgDim > 0.0) {
        unsigned keep = (unsigned)((1.0 - S.bgDim) * 256.0 + 0.5);
        if (keep > 256) keep = 256;
        DWORD* px = (DWORD*)bits;
        size_t n = (size_t)w * (size_t)h;
        for (size_t k = 0; k < n; k++) {
            DWORD v = px[k];
            DWORD r = (((v >> 16) & 0xFF) * keep) >> 8;
            DWORD g = (((v >> 8) & 0xFF) * keep) >> 8;
            DWORD b = ((v & 0xFF) * keep) >> 8;
            px[k] = (r << 16) | (g << 8) | b;
        }
    }

    SelectObject(src, oldS);
    DeleteDC(src);
    SelectObject(mem, oldM);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);

    HBITMAP old = g_bgComposed;
    g_bgComposed = dib;
    g_bgCW = w;
    g_bgCH = h;
    if (old) DeleteObject(old);
    RedrawWindow(g_hwnd, NULL, NULL, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
}

// swaps in a different background while the program is running
static void ReloadBackground() {
    if (g_bgSrc) { DeleteObject(g_bgSrc); g_bgSrc = NULL; }
    if (g_bgComposed) { DeleteObject(g_bgComposed); g_bgComposed = NULL; }
    g_bgW = g_bgH = 0;
    g_bgCW = g_bgCH = 0;
    LoadBackgroundSource();
    RenderBackground(true);
    RedrawWindow(g_hwnd, NULL, NULL, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

// ------------------------------------------------------------------ UI
static HWND MakeLabel(HWND parent, int id, const wchar_t* text, int x, int y, int w, int h) {
    return CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_OWNERDRAW, x, y, w, h, parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
}
static HWND MakeEdit(HWND parent, int id, const std::wstring& text, const wchar_t* cue, bool password) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | (password ? ES_PASSWORD : 0);
    HWND c = CreateWindowExW(0, L"EDIT", text.c_str(), style, 0, 0, FIELD_W, 26, parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    if (password && !g_showPw) SendMessageW(c, EM_SETPASSWORDCHAR, 0x2022, 0);
    SendMessageW(c, EM_SETCUEBANNER, TRUE, (LPARAM)cue);   // placeholder text: Windows Vista and later, ignored on XP
    return c;
}
static HWND MakeButton(HWND parent, int id, const wchar_t* text, int x, int y, int w, int h) {
    HWND c = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, x, y, w, h, parent, (HMENU)(INT_PTR)id, g_hInst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
    return c;
}
// ---- the minus button of a row (grey, red when hovered; red with a ring when selected)
static const wchar_t* const kDelTip =
    L"CLICK to delete (with confirmation)\n"
    L"SHIFT+CLICK to delete (without confirmation)\n"
    L"CONTROL+CLICK to select several rows to delete,\n"
    L"      then ALT+D to delete them\n"
    L"ALT+A selects ALL rows (then ALT+D to delete them)\n"
    L"Blank entries are also deleted on exit";
static const wchar_t* const kGripTip =
    L"DRAG up or down to move this account to a new place\n"
    L"(ESC while dragging cancels)\n"
    L"Or press ALT+UP / ALT+DOWN while the cursor is in\n"
    L"      any box of this row to move it one place";
static HWND g_hotDel = NULL;
// ---- dragging a row by its grip (three lines)
struct DragState { bool active; int row, target; HWND grip; };
static DragState g_drag = { false, -1, -1, NULL };
static void MoveRowTo(int from, int to);
static void ScrollTo(int pos);
static const int GRIP_TIMER = 7;
static void DragLineRect(RECT* rc) {   // where the blue insertion line is drawn (in the panel); empty when the row would stay where it is
    SetRectEmpty(rc);
    if (!g_drag.active || g_drag.target == g_drag.row) return;
    RECT pc;
    GetClientRect(g_panel, &pc);
    int edge = ROW_TOP + (g_drag.target + (g_drag.target > g_drag.row ? 1 : 0)) * ROW_H - g_scroll;   // top of the row after the line
    int y = std::max(0, edge - 7);
    SetRect(rc, 4, y, std::max(8, (int)pc.right - 4), y + 3);
}
static void InvalidateDragLine() {
    RECT rc;
    DragLineRect(&rc);
    if (!IsRectEmpty(&rc)) InvalidateRect(g_panel, &rc, TRUE);
}
static void EndDrag() {
    if (!g_drag.active) return;
    InvalidateDragLine();
    HWND g = g_drag.grip;
    g_drag.active = false;
    g_drag.row = g_drag.target = -1;
    g_drag.grip = NULL;
    KillTimer(g, GRIP_TIMER);
    if (GetCapture() == g) ReleaseCapture();
    InvalidateRect(g, NULL, FALSE);
}
static void UpdateDrag() {   // follows the mouse: finds the row under it, scrolls the list near its top / bottom edge
    if (!g_drag.active) return;
    POINT p;
    GetCursorPos(&p);
    ScreenToClient(g_panel, &p);
    RECT pc;
    GetClientRect(g_panel, &pc);
    int step = 0;
    if (p.y < 28) step = -(std::min(28 - (int)p.y, 56) / 4 + 4);
    else if (p.y > pc.bottom - 28) step = std::min((int)p.y - ((int)pc.bottom - 28), 56) / 4 + 4;
    bool scrolled = false;
    if (step != 0) {
        int before = g_scroll;
        ScrollTo(g_scroll + step);
        scrolled = (g_scroll != before);
        GetCursorPos(&p);
        ScreenToClient(g_panel, &p);
    }
    int n = (int)g_rows.size();
    int t = (p.y + g_scroll - ROW_TOP) / ROW_H;
    if (p.y + g_scroll - ROW_TOP < 0) t = 0;
    t = std::max(0, std::min(t, n - 1));
    if (t != g_drag.target) {
        if (!scrolled) InvalidateDragLine();
        g_drag.target = t;
        if (!scrolled) InvalidateDragLine();
    }
    // while the list scrolls, the timer keeps the message queue busy and the rows were never painted (white boxes):
    // paint the whole panel, the rows and the blue line right now
    if (scrolled) RedrawWindow(g_panel, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}
static LRESULT CALLBACK MinusProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC old = (WNDPROC)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (((GetDlgCtrlID(h) - ID_ROW_BASE) % 10) == K_GRIP) {   // the drag handle
        switch (msg) {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            if (!IsWindowEnabled(h)) return 0;
            g_drag.active = true;
            g_drag.row = g_drag.target = (GetDlgCtrlID(h) - ID_ROW_BASE) / 10;
            g_drag.grip = h;
            SetCapture(h);
            SetTimer(h, GRIP_TIMER, 40, NULL);   // keeps the list scrolling while the mouse rests near its edge
            InvalidateRect(h, NULL, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            if (g_drag.active && g_drag.grip == h) { UpdateDrag(); return 0; }
            break;
        case WM_TIMER:
            if (wp == GRIP_TIMER) { UpdateDrag(); return 0; }
            break;
        case WM_LBUTTONUP:
            if (g_drag.active && g_drag.grip == h) {
                UpdateDrag();
                int from = g_drag.row, to = g_drag.target;
                EndDrag();
                if (from != to) MoveRowTo(from, to);
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            if (g_drag.active && g_drag.grip == h) EndDrag();   // e.g. Alt+Tab or a pop-up window appeared: cancel quietly
            break;
        case WM_SETCURSOR:
            if (IsWindowEnabled(h)) { SetCursor(LoadCursorW(NULL, IDC_SIZEALL)); return TRUE; }
            break;
        }
    }
    if (msg == WM_MOUSEMOVE && g_hotDel != h) {
        g_hotDel = h;
        TRACKMOUSEEVENT t;
        ZeroMemory(&t, sizeof(t));
        t.cbSize = sizeof(t);
        t.dwFlags = TME_LEAVE;
        t.hwndTrack = h;
        TrackMouseEvent(&t);
        InvalidateRect(h, NULL, FALSE);
    } else if (msg == WM_MOUSELEAVE) {
        if (g_hotDel == h) g_hotDel = NULL;
        InvalidateRect(h, NULL, FALSE);
    }
    return CallWindowProcW(old, h, msg, wp, lp);
}
static void DrawMinusButton(const DRAWITEMSTRUCT* d) {   // also draws the drag handle (three lines)
    int row = ((int)d->CtlID - ID_ROW_BASE) / 10;
    int kind = ((int)d->CtlID - ID_ROW_BASE) % 10;
    bool grip = (kind == K_GRIP);
    bool selected = !grip && row >= 0 && row < (int)g_rows.size() && g_rows[row].selected;
    bool disabled = (d->itemState & ODS_DISABLED) != 0;
    bool hot = ((g_hotDel == d->hwndItem) || (g_drag.active && g_drag.grip == d->hwndItem)) && !disabled;
    COLORREF fill = RGB(128, 128, 138);                    // grey
    if (hot || selected) fill = grip ? RGB(70, 125, 205) : RGB(215, 55, 55);   // the grip turns blue, the minus red
    if (disabled) fill = RGB(72, 72, 80);
    COLORREF bar = disabled ? RGB(112, 112, 120) : RGB(255, 255, 255);
    RECT rc = d->rcItem;
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    const int K = 4;
    HDC mem = CreateCompatibleDC(d->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(d->hDC, w * K, h * K);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);
    RECT all = { 0, 0, w * K, h * K };
    HBRUSH bgB = CreateSolidBrush(cBox);
    FillRect(mem, &all, bgB);
    HGDIOBJ oldPen = SelectObject(mem, GetStockObject(NULL_PEN));
    int cx = w * K / 2, cy = h * K / 2, rad = (int)(std::min(w, h) * K * 0.40);
    if (selected) {   // a white ring around the red disc
        HBRUSH ringB = CreateSolidBrush(RGB(255, 255, 255));
        HGDIOBJ ob = SelectObject(mem, ringB);
        int rr = rad + K * 2;
        Ellipse(mem, cx - rr, cy - rr, cx + rr, cy + rr);
        SelectObject(mem, ob);
        DeleteObject(ringB);
    }
    HBRUSH fillB = CreateSolidBrush(fill);
    HGDIOBJ ob2 = SelectObject(mem, fillB);
    if (!grip) Ellipse(mem, cx - rad, cy - rad, cx + rad, cy + rad);
    SelectObject(mem, ob2);
    HBRUSH barB = CreateSolidBrush(bar);
    if (grip) {   // three horizontal lines ("hamburger"), no disc
        int hw = (int)(rad * 0.85), th = K, gap = (int)(rad * 0.62);
        for (int k = -1; k <= 1; k++) {
            RECT line = { cx - hw, cy + k * gap - th, cx + hw, cy + k * gap + th };
            FillRect(mem, &line, fillB);
        }
    } else {
        RECT minus = { cx - (int)(rad * 0.58), cy - K, cx + (int)(rad * 0.58), cy + K };
        FillRect(mem, &minus, barB);
    }
    SelectObject(mem, oldPen);
    SetStretchBltMode(d->hDC, HALFTONE);
    SetBrushOrgEx(d->hDC, 0, 0, NULL);
    StretchBlt(d->hDC, rc.left, rc.top, w, h, mem, 0, 0, w * K, h * K, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteObject(bgB);
    DeleteObject(fillB);
    DeleteObject(barB);
    DeleteDC(mem);
}

static void AddRow(const Account& acc) {
    int i = (int)g_rows.size();
    Row r;
    r.user = MakeEdit(g_panel, RowId(i, K_USER), acc.user, L"Username", false);
    r.pass = MakeEdit(g_panel, RowId(i, K_PASS), acc.pass, L"Password", true);
    r.notes = MakeEdit(g_panel, RowId(i, K_NOTES), acc.notes, L"Main character", false);
    r.sign = MakeButton(g_panel, RowId(i, K_SIGN), L"SIGN IN", 0, 0, SIGN_W, 28);
    r.stop = MakeButton(g_panel, RowId(i, K_STOP), L"STOP", 0, 0, STOP_W, 28);
    r.status = MakeLabel(g_panel, RowId(i, K_STATUS), L"Idle", 0, 0, 300, 22);
    r.grip = MakeButton(g_panel, RowId(i, K_GRIP), L"", 0, 0, 24, 24);
    r.del = MakeButton(g_panel, RowId(i, K_DEL), L"", 0, 0, 24, 24);
    HWND tools[2] = { r.grip, r.del };
    for (int k = 0; k < 2; k++) {
        SetWindowLongPtrW(tools[k], GWL_STYLE, GetWindowLongPtrW(tools[k], GWL_STYLE) & ~(LONG_PTR)WS_TABSTOP);   // not reachable with the Tab key
        WNDPROC oldTool = (WNDPROC)SetWindowLongPtrW(tools[k], GWLP_WNDPROC, (LONG_PTR)MinusProc);
        SetWindowLongPtrW(tools[k], GWLP_USERDATA, (LONG_PTR)oldTool);
    }
    if (g_tipMain) AddTip(g_tipMain, g_hwnd, r.grip, kGripTip);
    if (g_tipMain) AddTip(g_tipMain, g_hwnd, r.del, kDelTip);
    r.selected = false;
    GuardEdit(r.user);
    GuardEdit(r.pass);
    GuardEdit(r.notes);
    EnableWindow(r.stop, FALSE);
    r.gamePid = 0; r.gameStart = 0; r.gameStartPid = 0; r.titlePid = 0; r.titleSeen = 0;
    r.pending = false; r.pendingSince = 0; r.hideTools = false; r.lastStartClickAt = 0; r.startSawTool = false; r.startToolFirstSeenAt = 0; r.statusColor = cGray;
    r.statusSince = 0; r.statusTransient = false; r.titleLogs = 0;
    g_rows.push_back(r);
}

// ---- scrolling list
static int ListTotalHeight() { return ROW_TOP + (int)g_rows.size() * ROW_H + ROW_TOP; }

static void UpdateScroll() {
    RECT pc;
    GetClientRect(g_panel, &pc);
    int page = pc.bottom;
    int total = ListTotalHeight();
    int maxPos = std::max(0, total - page);
    if (g_scroll > maxPos) g_scroll = maxPos;
    if (g_scroll < 0) g_scroll = 0;
    SCROLLINFO si;
    ZeroMemory(&si, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = total - 1;
    si.nPage = (UINT)page;
    si.nPos = g_scroll;
    SetScrollInfo(g_panel, SB_VERT, &si, TRUE);
}
static void LayoutRows() {
    RECT pc;
    GetClientRect(g_panel, &pc);
    int statusW = std::max(80, (int)pc.right - X_STATUS - 12);
    HDWP dwp = BeginDeferWindowPos((int)g_rows.size() * 8 + 1);
    const UINT f = SWP_NOZORDER | SWP_NOACTIVATE;
    for (size_t i = 0; i < g_rows.size() && dwp; i++) {
        int y = ROW_TOP + (int)i * ROW_H - g_scroll;
        Row& r = g_rows[i];
        dwp = DeferWindowPos(dwp, r.user, NULL, X_USER, y, FIELD_W, 26, f);
        if (dwp) dwp = DeferWindowPos(dwp, r.pass, NULL, X_PASS, y, FIELD_W, 26, f);
        if (dwp) dwp = DeferWindowPos(dwp, r.notes, NULL, X_NOTES, y, FIELD_W, 26, f);
        if (dwp) dwp = DeferWindowPos(dwp, r.sign, NULL, X_SIGN, y - 1, SIGN_W, 28, f);
        if (dwp) dwp = DeferWindowPos(dwp, r.stop, NULL, X_STOP, y - 1, STOP_W, 28, f);
        if (dwp) dwp = DeferWindowPos(dwp, r.status, NULL, X_STATUS, y + 4, statusW, 22, f | SWP_NOCOPYBITS);
        if (dwp) dwp = DeferWindowPos(dwp, r.del, NULL, X_DEL, y + 1, 24, 24, f);
        if (dwp) dwp = DeferWindowPos(dwp, r.grip, NULL, X_GRIP, y + 1, 24, 24, f);
    }
    if (dwp) EndDeferWindowPos(dwp);
}
static void RelayoutRows() {
    if (g_inLayout || !g_panel) return;
    g_inLayout = true;
    UpdateScroll();
    LayoutRows();
    g_inLayout = false;
}
static void ScrollTo(int pos) {
    RECT pc;
    GetClientRect(g_panel, &pc);
    int maxPos = std::max(0, ListTotalHeight() - (int)pc.bottom);
    pos = std::min(std::max(pos, 0), maxPos);
    if (pos == g_scroll) return;
    g_scroll = pos;
    RelayoutRows();
}
static void EnsureRowVisible(int i) {
    RECT pc;
    GetClientRect(g_panel, &pc);
    int top = ROW_TOP + i * ROW_H, bottom = top + ROW_H;
    if (top - g_scroll < 0) ScrollTo(top - ROW_TOP);
    else if (bottom - g_scroll > pc.bottom) ScrollTo(bottom - (int)pc.bottom + ROW_TOP);
}

// ---- main window layout (everything except the rows, which live in the scrolling panel)
// the Update Client button sits half-way between the "PWI" title and the OFFICIAL | PRIVATE switch
static int g_pwiW = 60;   // width of the "PWI" title text (measured when the window is created)
static int UpdateBtnLeft(int cw) {
    int switchLeft = std::max(230, (cw - 240) / 2);
    return (16 + g_pwiW + switchLeft) / 2 - 65;
}
static void LayoutMain() {
    RECT cr;
    GetClientRect(g_hwnd, &cr);
    int cw = cr.right, ch = cr.bottom;
    int listH = std::max(60, ch - LIST_TOP - BOTTOM_H);
    SetWindowPos(g_panel, NULL, 0, LIST_TOP, cw, listH, SWP_NOZORDER | SWP_NOACTIVATE);
    int by = ch - 42;
    const UINT f = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS;
    SetWindowPos(g_btnAdd, NULL, 16, by, 120, 28, f);
    SetWindowPos(g_btnShowPw, NULL, 150, by + 4, 130, 22, f);
    if (g_btnMode) SetWindowPos(g_btnMode, NULL, std::max(230, (cw - 240) / 2), 12, 240, 40, f);
    if (g_btnUpdate) SetWindowPos(g_btnUpdate, NULL, UpdateBtnLeft(cw), 14, 130, 36, f);
    if (g_btnStopAll) SetWindowPos(g_btnStopAll, NULL, X_STOP, 14, STOP_W, 36, f);   // the same column and width as the STOP buttons, the same height as Update Client
    if (g_btnImport) SetWindowPos(g_btnImport, NULL, 292, by, 80, 28, f);
    if (g_btnExport) SetWindowPos(g_btnExport, NULL, 378, by, 80, 28, f);
    if (g_lblF1) SetWindowPos(g_lblF1, NULL, cw - 16 - 56, 14, 56, 20, f);   // "Help~F1" in the upper right corner
    SetWindowPos(g_lblBlank, NULL, 472, by + 6, 200, 20, f);
    int verLeft = cw - 206;   // the version number sits left of the paper and gear buttons
    if (g_lblVersion) SetWindowPos(g_lblVersion, NULL, verLeft, by + 6, 110, 20, f);
    if (g_lblStorage) SetWindowPos(g_lblStorage, NULL, 676, by + 6, std::max(60, verLeft - 12 - 676), 20, f);
    if (g_btnGear) SetWindowPos(g_btnGear, NULL, cw - 16 - 28, by, 28, 28, f);
    if (g_btnLog) SetWindowPos(g_btnLog, NULL, cw - 16 - 28 - 8 - 28, by, 28, 28, f);
}

// ---- tooltips (hover hints)
#define TOOLINFO_V1_SIZE ((UINT)(offsetof(TOOLINFOW, lpszText) + sizeof(LPWSTR)))   // old size: also accepted by Windows XP
static HWND MakeTooltips(HWND parent) {
    HWND tt = CreateWindowExW(WS_EX_TOPMOST, L"tooltips_class32", NULL, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                              CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, parent, NULL, g_hInst, NULL);
    if (tt) {
        SendMessageW(tt, TTM_SETMAXTIPWIDTH, 0, 340);
        SendMessageW(tt, TTM_SETDELAYTIME, TTDT_AUTOPOP, 20000);
    }
    return tt;
}
static void DelTip(HWND tt, HWND parent, HWND ctl) {
    if (!tt || !ctl) return;
    TOOLINFOW ti;
    ZeroMemory(&ti, sizeof(ti));
    ti.cbSize = TOOLINFO_V1_SIZE;
    ti.uFlags = TTF_IDISHWND;
    ti.hwnd = parent;
    ti.uId = (UINT_PTR)ctl;
    SendMessageW(tt, TTM_DELTOOLW, 0, (LPARAM)&ti);
}
static void AddTip(HWND tt, HWND parent, HWND ctl, const wchar_t* text) {
    if (!tt || !ctl) return;
    TOOLINFOW ti;
    ZeroMemory(&ti, sizeof(ti));
    ti.cbSize = TOOLINFO_V1_SIZE;
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = parent;
    ti.uId = (UINT_PTR)ctl;
    ti.lpszText = (LPWSTR)text;   // must stay valid: only string literals are passed
    SendMessageW(tt, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}

// ---- the gear and the log (sheet of paper) buttons, drawn in code: no image files needed.
// Drawn 4x larger and scaled down for smooth edges.
static bool g_gearHot = false, g_logHot = false;
static WNDPROC g_gearOldProc = NULL, g_logOldProc = NULL;
static COLORREF Mix(COLORREF a, COLORREF b) {
    return RGB((GetRValue(a) + GetRValue(b)) / 2, (GetGValue(a) + GetGValue(b)) / 2, (GetBValue(a) + GetBValue(b)) / 2);
}
static void DrawSymbol(HDC dc, const RECT& rc, COLORREF bg, COLORREF fg, bool paper) {
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;
    const int K = 4;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, w * K, h * K);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);
    RECT all = { 0, 0, w * K, h * K };
    HBRUSH bgBrush = CreateSolidBrush(bg);
    FillRect(mem, &all, bgBrush);
    HBRUSH fgBrush = CreateSolidBrush(fg);
    HGDIOBJ oldPen = SelectObject(mem, GetStockObject(NULL_PEN));
    HGDIOBJ oldBr = SelectObject(mem, fgBrush);
    double cx = w * K / 2.0, cy = h * K / 2.0, sz = (double)std::min(w, h) * K;

    if (!paper) {   // gear
        const double PI = 3.14159265358979323846;
        double ro = sz * 0.40, ri = sz * 0.30, rh = sz * 0.14;   // tooth tip, tooth root, centre hole
        const int teeth = 8;
        POINT pts[teeth * 5];
        int n = 0;
        double step = 2.0 * PI / teeth;
        for (int t = 0; t < teeth; t++) {
            double a = t * step;
            const double ang[5] = { a - 0.26 * step, a - 0.16 * step, a + 0.16 * step, a + 0.26 * step, a + 0.50 * step };
            const double rad[5] = { ri, ro, ro, ri, ri };
            for (int k = 0; k < 5; k++) {
                pts[n].x = (LONG)(cx + rad[k] * std::cos(ang[k]) + 0.5);
                pts[n].y = (LONG)(cy + rad[k] * std::sin(ang[k]) + 0.5);
                n++;
            }
        }
        Polygon(mem, pts, n);
        SelectObject(mem, bgBrush);
        Ellipse(mem, (int)(cx - rh), (int)(cy - rh), (int)(cx + rh), (int)(cy + rh));
    } else {        // sheet of paper with a folded corner and lines of text
        double ox = cx - sz / 2.0, oy = cy - sz / 2.0;
        double L = ox + sz * 0.27, R = ox + sz * 0.73, T = oy + sz * 0.14, B = oy + sz * 0.86, f = sz * 0.17;
        POINT page[5] = { { (LONG)L, (LONG)T }, { (LONG)(R - f), (LONG)T }, { (LONG)R, (LONG)(T + f) }, { (LONG)R, (LONG)B }, { (LONG)L, (LONG)B } };
        Polygon(mem, page, 5);
        HBRUSH foldBrush = CreateSolidBrush(Mix(fg, bg));
        SelectObject(mem, foldBrush);
        POINT fold[3] = { { (LONG)(R - f), (LONG)T }, { (LONG)(R - f), (LONG)(T + f) }, { (LONG)R, (LONG)(T + f) } };
        Polygon(mem, fold, 3);
        SelectObject(mem, fgBrush);
        DeleteObject(foldBrush);
        for (int i = 0; i < 4; i++) {
            RECT line;
            line.left = (LONG)(L + sz * 0.07);
            line.right = (LONG)((i == 3) ? (L + (R - L) * 0.55) : (R - sz * 0.07));
            line.top = (LONG)(T + sz * (0.27 + 0.135 * i));
            line.bottom = (LONG)(line.top + sz * 0.05);
            FillRect(mem, &line, bgBrush);
        }
    }
    SelectObject(mem, oldBr);
    SelectObject(mem, oldPen);

    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, NULL);
    StretchBlt(dc, rc.left, rc.top, w, h, mem, 0, 0, w * K, h * K, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteObject(fgBrush);
    DeleteObject(bgBrush);
    DeleteDC(mem);
}
static void DrawGearButton(const DRAWITEMSTRUCT* d) {
    bool paper = (int)d->CtlID == ID_LOG;
    bool hot = paper ? g_logHot : g_gearHot;
    bool pressed = (d->itemState & ODS_SELECTED) != 0;
    COLORREF bg = hot ? RGB(62, 62, 72) : cBox;
    if (pressed) bg = RGB(GetRValue(bg) * 3 / 4, GetGValue(bg) * 3 / 4, GetBValue(bg) * 3 / 4);
    DrawSymbol(d->hDC, d->rcItem, bg, hot ? cWhite : RGB(190, 190, 200), paper);
}
// follows the mouse so the button can light up while hovered
static LRESULT CALLBACK HoverProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    bool paper = GetDlgCtrlID(h) == ID_LOG;
    bool* hot = paper ? &g_logHot : &g_gearHot;
    WNDPROC old = paper ? g_logOldProc : g_gearOldProc;
    if (msg == WM_MOUSEMOVE && !*hot) {
        *hot = true;
        TRACKMOUSEEVENT t;
        ZeroMemory(&t, sizeof(t));
        t.cbSize = sizeof(t);
        t.dwFlags = TME_LEAVE;
        t.hwndTrack = h;
        TrackMouseEvent(&t);
        InvalidateRect(h, NULL, FALSE);
    } else if (msg == WM_MOUSELEAVE) {
        *hot = false;
        InvalidateRect(h, NULL, FALSE);
    }
    return CallWindowProcW(old, h, msg, wp, lp);
}

// ---- the OFFICIAL | PRIVATE switch at the top of the main window
static void DrawModeSwitch(const DRAWITEMSTRUCT* d) {
    HDC dc = d->hDC;
    RECT rc = d->rcItem;
    int half = (rc.right - rc.left) / 2, mid = (rc.top + rc.bottom) / 2;
    RECT l = { rc.left, rc.top, rc.left + half, rc.bottom };
    RECT rr = { rc.left + half, rc.top, rc.right, rc.bottom };
    HBRUSH b1 = CreateSolidBrush(S.privateMode ? cBox : RGB(55, 95, 155));
    FillRect(dc, &l, b1);
    DeleteObject(b1);
    HBRUSH b2 = CreateSolidBrush(S.privateMode ? RGB(190, 105, 35) : cBox);
    FillRect(dc, &rr, b2);
    DeleteObject(b2);
    HBRUSH fr = CreateSolidBrush(cGray);
    FrameRect(dc, &rc, fr);
    DeleteObject(fr);
    SetBkMode(dc, TRANSPARENT);
    // each side: the name on top, the word "Servers" tightly under it
    RECT l1 = { l.left, rc.top, l.right, mid + 1 }, l2 = { l.left, mid, l.right, rc.bottom };
    RECT r1 = { rr.left, rc.top, rr.right, mid + 1 }, r2 = { rr.left, mid, rr.right, rc.bottom };
    SelectObject(dc, g_fontBold);
    SetTextColor(dc, S.privateMode ? cGray : cWhite);
    DrawTextW(dc, L"OFFICIAL", -1, &l1, DT_CENTER | DT_BOTTOM | DT_SINGLELINE);
    SetTextColor(dc, S.privateMode ? cWhite : cGray);
    DrawTextW(dc, L"PRIVATE", -1, &r1, DT_CENTER | DT_BOTTOM | DT_SINGLELINE);
    SelectObject(dc, g_font);
    SetTextColor(dc, S.privateMode ? cGray : cWhite);
    DrawTextW(dc, L"Servers", -1, &l2, DT_CENTER | DT_TOP | DT_SINGLELINE);
    SetTextColor(dc, S.privateMode ? cWhite : cGray);
    DrawTextW(dc, L"Servers", -1, &r2, DT_CENTER | DT_TOP | DT_SINGLELINE);
}

// ---- owner-drawn controls. Labels paint their own slice of the background, so text sits cleanly on the image.
static void DrawLabel(const DRAWITEMSTRUCT* d) {
    int id = (int)d->CtlID;
    RECT rc = d->rcItem;
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;
    HDC mem = CreateCompatibleDC(d->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(d->hDC, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    POINT o = { 0, 0 };
    MapWindowPoints(d->hwndItem, g_hwnd, &o, 1);
    RECT r0 = { 0, 0, w, h };
    PaintBg(mem, r0, o.x, o.y);

    COLORREF col = cGray;
    HFONT font = g_font;
    if (id == ID_STORAGEHINT) col = cAmber;
    if (id == ID_TITLE) { col = cWhite; font = g_fontTitle; }
    else if (id >= ID_ROW_BASE && (id - ID_ROW_BASE) % 10 == K_STATUS) {
        int ri = (id - ID_ROW_BASE) / 10;
        if (ri < (int)g_rows.size()) col = g_rows[ri].statusColor;
    }
    wchar_t txt[512];
    GetWindowTextW(d->hwndItem, txt, 512);
    SelectObject(mem, font);
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, col);
    SIZE tsz = { 0, 0 };
    GetTextExtentPoint32W(mem, txt, lstrlenW(txt), &tsz);
    if (id == ID_STORAGEHINT && tsz.cx > w) {   // too wide: scroll it (the timer repaints it)
        g_hintScrolls = true;
        int period = tsz.cx + 60;
        int off = (int)((GetTickCount() / 25) % (DWORD)period);
        RECT t1 = { -off, 0, -off + tsz.cx + 10, h };
        RECT t2 = { -off + period, 0, -off + period + tsz.cx + 10, h };
        DrawTextW(mem, txt, -1, &t1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        DrawTextW(mem, txt, -1, &t2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else {
        if (id == ID_STORAGEHINT) g_hintScrolls = false;
        UINT fmt = (id == ID_VERSION || id == ID_F1HINT) ? DT_RIGHT : DT_LEFT;
        DrawTextW(mem, txt, -1, &r0, fmt | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    BitBlt(d->hDC, rc.left, rc.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static void DrawButton(const DRAWITEMSTRUCT* d) {
    int id = (int)d->CtlID;
    HDC dc = d->hDC;
    RECT rc = d->rcItem;
    bool disabled = (d->itemState & ODS_DISABLED) != 0;
    bool pressed = (d->itemState & ODS_SELECTED) != 0;
    wchar_t txt[64];
    GetWindowTextW(d->hwndItem, txt, 64);
    if (id == ID_GEAR || id == ID_LOG) { DrawGearButton(d); return; }
    if (id >= ID_ROW_BASE && ((id - ID_ROW_BASE) % 10 == K_DEL || (id - ID_ROW_BASE) % 10 == K_GRIP)) { DrawMinusButton(d); return; }
    if (id == ID_MODE) { DrawModeSwitch(d); return; }
    if (id == ID_SHOWPW) {
        int w = rc.right - rc.left, h = rc.bottom - rc.top;
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
        HGDIOBJ old = SelectObject(mem, bmp);
        POINT o = { 0, 0 };
        MapWindowPoints(d->hwndItem, g_hwnd, &o, 1);
        RECT r0 = { 0, 0, w, h };
        PaintBg(mem, r0, o.x, o.y);
        // a small square with a check mark, then the text
        const int bs = 14;
        RECT box = { 1, (h - bs) / 2, 1 + bs, (h - bs) / 2 + bs };
        HBRUSH fill = CreateSolidBrush(cBox);
        FillRect(mem, &box, fill);
        DeleteObject(fill);
        HBRUSH frame = CreateSolidBrush(g_showPw ? cWhite : cGray);
        FrameRect(mem, &box, frame);
        DeleteObject(frame);
        if (g_showPw) {
            HPEN pen = CreatePen(PS_SOLID, 2, cGreen);
            HGDIOBJ oldPen = SelectObject(mem, pen);
            MoveToEx(mem, box.left + 3, box.top + 7, NULL);
            LineTo(mem, box.left + 6, box.top + 10);
            LineTo(mem, box.left + 11, box.top + 4);
            SelectObject(mem, oldPen);
            DeleteObject(pen);
        }
        RECT tr = { 1 + bs + 8, 0, w, h };
        SelectObject(mem, g_font);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, cWhite);
        DrawTextW(mem, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        BitBlt(dc, rc.left, rc.top, w, h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        return;
    }
    SetBkMode(dc, TRANSPARENT);
    COLORREF bg = cBox, fg = cWhite;
    if (id == ID_UPDATE) bg = cUpdateGreen;
    else if (id == ID_STOPALL) bg = cStopBg;
    else if (id != ID_ADD && id != ID_IMPORT && id != ID_EXPORT) {
        int kind = (id - ID_ROW_BASE) % 10;
        if (kind == K_SIGN) bg = cRed;
        else if (kind == K_STOP) bg = cStopBg;
    }
    if (pressed) bg = RGB(GetRValue(bg) * 3 / 4, GetGValue(bg) * 3 / 4, GetBValue(bg) * 3 / 4);
    if (disabled) { bg = RGB(GetRValue(bg) / 2 + 12, GetGValue(bg) / 2 + 12, GetBValue(bg) / 2 + 12); fg = RGB(110, 110, 118); }
    HBRUSH b = CreateSolidBrush(bg);
    FillRect(dc, &rc, b);
    DeleteObject(b);
    SelectObject(dc, g_fontBold);
    SetTextColor(dc, fg);
    if (id == ID_STOPALL) {   // two lines (STOP / ALL), centered both ways (DT_VCENTER only works for one line, so the height is measured)
        RECT m = rc;
        DrawTextW(dc, txt, -1, &m, DT_CENTER | DT_CALCRECT);
        int th = m.bottom - m.top;
        RECT t = rc;
        t.top = rc.top + ((rc.bottom - rc.top) - th) / 2;
        t.bottom = t.top + th;
        DrawTextW(dc, txt, -1, &t, DT_CENTER);
        return;
    }
    DrawTextW(dc, txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// ---- the scrolling panel that holds the account rows
static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: {
        HDC dc = (HDC)wp;
        RECT rc;
        GetClipBox(dc, &rc);
        POINT o = { 0, 0 };
        MapWindowPoints(hwnd, g_hwnd, &o, 1);
        PaintBg(dc, rc, o.x, o.y);
        RECT line;
        DragLineRect(&line);   // the blue line that shows where a dragged row would land
        if (!IsRectEmpty(&line)) {
            HBRUSH lb = CreateSolidBrush(RGB(70, 125, 205));
            FillRect(dc, &line, lb);
            DeleteObject(lb);
        }
        return 1;
    }
    case WM_SIZE:
        RelayoutRows();
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO si;
        ZeroMemory(&si, sizeof(si));
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_VERT, &si);
        int pos = si.nPos;
        switch (LOWORD(wp)) {
        case SB_LINEUP: pos -= 20; break;
        case SB_LINEDOWN: pos += 20; break;
        case SB_PAGEUP: pos -= (int)si.nPage; break;
        case SB_PAGEDOWN: pos += (int)si.nPage; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        case SB_TOP: pos = 0; break;
        case SB_BOTTOM: pos = 1 << 20; break;
        }
        ScrollTo(pos);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = (short)HIWORD(wp);
        ScrollTo(g_scroll - delta * 60 / 120);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (HIWORD(wp) == EN_SETFOCUS && id >= ID_ROW_BASE) EnsureRowVisible((id - ID_ROW_BASE) / 10);
        return SendMessageW(g_hwnd, msg, wp, lp);
    }
    case WM_DRAWITEM:
    case WM_CTLCOLOREDIT:
        return SendMessageW(g_hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ------------------------------------------------------------------ settings window (opened with the gear button)
enum {
    ID_S_ARC = 2000, ID_S_ARCBROWSE, ID_S_W, ID_S_H, ID_S_REMEMBER, ID_S_AUTOFILL,
    ID_S_UTABS, ID_S_FTABS, ID_S_LOGINMS, ID_S_MINWAIT, ID_S_WINTIMEOUT,
    ID_S_MODE_HIDDEN, ID_S_MODE_SHOW, ID_S_TIMEOUT, ID_S_PENDING,
    ID_S_CONFIRM, ID_S_KILL, ID_S_DEBUG, ID_S_RENAME, ID_S_STORAGE, ID_S_RENDUR, ID_S_STATRESET,
    ID_S_BG, ID_S_BGBROWSE, ID_S_MODE0, ID_S_MODE1, ID_S_MODE2, ID_S_MODE3, ID_S_MODE4,
    ID_S_DIM, ID_S_DIMLBL, ID_S_DEFAULTS, ID_S_SAVE, ID_S_CANCEL,
    ID_S_PAGE_BASIC, ID_S_PAGE_ADV, ID_S_PAGE_PRIV, ID_S_FOLDER,
    ID_S_ADV_SUB_SHARED, ID_S_ADV_SUB_HIDDEN, ID_S_ADV_SUB_SHOW,
    ID_S_PRIV_PATH, ID_S_PRIV_PATHBROWSE, ID_S_PRIV_FLAGS, ID_S_PRIV_WARN, ID_S_PRIV_PROCS, ID_S_PRIV_WINWAIT, ID_S_PRIV_FIRSTKEY,
    ID_S_PRIV_ENTERS, ID_S_PRIV_PAUSEPOP, ID_S_PRIV_PAUSESTEP, ID_S_PRIV_TABS, ID_S_PRIV_CLEAR, ID_S_PRIV_ENTERAFTER,
    ID_S_PRIV_KEY_ENTER, ID_S_PRIV_KEY_ESC,
    ID_S_POP_COUNT, ID_S_POP_PAUSE, ID_S_POP_CLEAR, ID_S_POP_ENTERAFTER, ID_S_POP_KEY_ENTER, ID_S_POP_KEY_ESC,
    ID_S_HL_KEYDELAY, ID_S_HL_CHARDELAY, ID_S_HL_POSTTAB, ID_S_HL_POSTFIELD, ID_S_HL_HIDESETTLE,
    ID_S_HL_SIGNINTIMEOUT, ID_S_HL_SIGNINPOLL,
    ID_S_HL_MAININITDELAY, ID_S_HL_MAINTIMEOUT, ID_S_HL_MAINPOLL,
    ID_S_HL_PATCHERTIMEOUT, ID_S_HL_PATCHERPOLL,
    ID_S_CLICKSTART, ID_S_START_POLL, ID_S_START_TIMEOUT,
    ID_S_CLICKPLAY,
    ID_S_PATCH, ID_S_PATCHBROWSE, ID_S_PRIV_PATCH, ID_S_PRIV_PATCHBROWSE, ID_S_PATCHFLAGS, ID_S_PRIV_PATCHFLAGS
};

static HWND g_setWnd = NULL;       // the settings window (NULL while closed)
static std::vector<HWND> g_pageBasic, g_pageAdv, g_pagePriv;       // the controls of each top-level page (g_pageAdv = both Advanced sub-tabs together)
static std::vector<HWND> g_pageAdvShared, g_pageAdvHidden, g_pageAdvShow;           // which of the Advanced page's controls belong to which sub-tab
static std::vector<HWND>* g_pageList = NULL;           // while building: which page the new controls belong to
static int g_advSub = 0;           // 0 = Shared (default), 1 = Hidden Arc Mode, 2 = Show Arc Mode (the three Advanced sub-tabs)
static HWND g_setTip = NULL;
static bool g_setDirty = false;    // something was changed and not saved yet
static bool g_setLoading = false;  // true while the controls are being filled in by the program

// whole-number settings: text boxes in the window
struct NumField { int id; const wchar_t* key; const wchar_t* label; int Settings::* mem; int minV, maxV; };
static const NumField kNumFields[] = {
    { ID_S_W,          L"WindowWidth",          L"Window Width",                 &Settings::windowWidth,          1040, 7680 },
    { ID_S_H,          L"WindowHeight",         L"Window Height",                &Settings::windowHeight,         420, 4320 },
    { ID_S_UTABS,      L"UsernameFocusTabs",    L"Tabs Before Username Box",     &Settings::usernameFocusTabs,    0,   20 },
    { ID_S_FTABS,      L"FieldSeparatorTabs",   L"Tabs Between the Two Boxes",   &Settings::fieldSeparatorTabs,   0,   20 },
    { ID_S_LOGINMS,    L"LoginDelayMs",         L"Login Delay (milliseconds)",   &Settings::loginDelayMs,         0,   60000 },
    { ID_S_MINWAIT,    L"MinWaitSeconds",       L"Minimum Wait (seconds)",       &Settings::minWaitSeconds,       0,   600 },
    { ID_S_WINTIMEOUT, L"WindowTimeoutSeconds", L"Login Window Timeout (seconds)", &Settings::windowTimeoutSeconds, 1, 600 },
    { ID_S_TIMEOUT,    L"TimeoutSeconds",       L"Give Up After (seconds)",      &Settings::timeoutSeconds,       10,  86400 },
    { ID_S_PENDING,    L"PendingTimeoutSeconds", L"Game Wait After Close (seconds)", &Settings::pendingTimeoutSeconds, 10, 86400 },
    { ID_S_RENDUR,     L"RenameDurationSeconds", L"Rename Duration (seconds)",   &Settings::renameDurationSeconds, 10, 3600 },
    { ID_S_STATRESET,  L"StatusResetSeconds",    L"Reset Status After (seconds)", &Settings::statusResetSeconds, 0, 86400 },
    // private servers
    { ID_S_PRIV_WINWAIT,   L"PrivateWindowWaitSeconds",    L"Wait for the Game Window (sec)", &Settings::privWindowWait,   1, 3600 },
    { ID_S_PRIV_FIRSTKEY,  L"PrivateFirstKeyDelaySeconds", L"Wait Before the First Key (sec)", &Settings::privFirstKey,   0, 600 },
    { ID_S_PRIV_ENTERS,    L"PrivateEntersBefore",         L"Enter/Escape Presses for the Pop-Up",   &Settings::privEnters,       0, 10 },
    { ID_S_PRIV_PAUSEPOP,  L"PrivatePauseAfterPopupMs",    L"Pause After the Pop-Up (ms)",    &Settings::privPausePopup,   0, 60000 },
    { ID_S_PRIV_PAUSESTEP, L"PrivatePauseStepMs",          L"Pause Between Steps (ms)",       &Settings::privPauseStep,    0, 60000 },
    { ID_S_PRIV_TABS,      L"PrivateTabs",                 L"Tabs Between the Two Boxes",     &Settings::privTabs,         0, 10 },
    { ID_S_PRIV_CLEAR,     L"PrivateClearBackspaces",      L"Backspaces to Clear a Box",      &Settings::privClear,        0, 60 },
    // login pop-up and typing for the official game
    { ID_S_POP_COUNT,      L"EntersBefore",                L"Enter/Escape Presses for the Pop-Up", &Settings::popPresses,  0, 10 },
    { ID_S_POP_PAUSE,      L"PauseAfterPopupMs",           L"Pause After the Pop-Up (ms)",    &Settings::popPause,         0, 60000 },
    { ID_S_POP_CLEAR,      L"ClearBackspaces",             L"Backspaces to Clear a Box",      &Settings::clearBs,          0, 60 },
    // hidden login
    { ID_S_HL_KEYDELAY,      L"HiddenKeyDelayMs",              L"Key Press Delay (ms)",            &Settings::hlKeyDelayMs,              0, 5000 },
    { ID_S_HL_CHARDELAY,     L"HiddenCharDelayMs",             L"Typed Character Delay (ms)",      &Settings::hlCharDelayMs,             0, 5000 },
    { ID_S_HL_POSTTAB,       L"HiddenPostTabDelayMs",          L"Pause After Tab (ms)",            &Settings::hlPostTabDelayMs,          0, 5000 },
    { ID_S_HL_POSTFIELD,     L"HiddenPostFieldDelayMs",        L"Pause After a Field (ms)",        &Settings::hlPostFieldDelayMs,        0, 5000 },
    { ID_S_HL_HIDESETTLE,    L"HiddenHideSettleDelayMs",       L"Pause After Hiding Sign In (ms)", &Settings::hlHideSettleDelayMs,       0, 5000 },
    { ID_S_HL_SIGNINTIMEOUT, L"HiddenSignInTimeoutSeconds",    L"Sign In Window Timeout (sec)",    &Settings::hlSignInTimeoutSec,        1, 3600 },
    { ID_S_HL_SIGNINPOLL,    L"HiddenSignInPollIntervalMs",    L"Sign In Poll Interval (ms)",       &Settings::hlSignInPollIntervalMs,    50, 60000 },
    { ID_S_HL_MAININITDELAY, L"HiddenMainWindowInitialDelayMs", L"Initial Delay Before Play (ms)", &Settings::hlMainWindowInitialDelayMs, 0, 60000 },
    { ID_S_HL_MAINTIMEOUT,   L"HiddenMainWindowTimeoutSeconds", L"Main Window Timeout (sec)",      &Settings::hlMainWindowTimeoutSec,    1, 3600 },
    { ID_S_HL_MAINPOLL,      L"HiddenMainWindowPollIntervalMs", L"Main Window Poll Interval (ms)", &Settings::hlMainWindowPollIntervalMs, 50, 60000 },
    { ID_S_HL_PATCHERTIMEOUT,L"HiddenPatcherWaitTimeoutSeconds", L"Patcher Wait Timeout (sec)",    &Settings::hlPatcherWaitTimeoutSec,   1, 3600 },
    { ID_S_HL_PATCHERPOLL,   L"HiddenPatcherWaitPollIntervalMs", L"Patcher Poll Interval (ms)",    &Settings::hlPatcherWaitPollIntervalMs, 50, 60000 },
    // clicking Start on the launcher/patcher (applies to both Launcher Modes)
    { ID_S_START_POLL,       L"PatcherStartPollIntervalMs",     L"Click Start Every (ms)",          &Settings::patcherStartPollIntervalMs, 200, 60000 },
    { ID_S_START_TIMEOUT,    L"PatcherStartTimeoutSeconds",     L"Give Up Clicking After (sec)",    &Settings::patcherStartTimeoutSec,    1, 3600 },
};
// on/off settings: tick boxes in the window
struct BoolField { int id; const wchar_t* key; bool Settings::* mem; };
static const BoolField kBoolFields[] = {
    { ID_S_REMEMBER, L"RememberWindowSize", &Settings::rememberSize },
    { ID_S_AUTOFILL, L"AutoFill",           &Settings::autoFill },
    { ID_S_CONFIRM,  L"ConfirmStop",        &Settings::confirmStop },
    { ID_S_KILL,     L"KillArcOnStart",     &Settings::killArcOnStart },
    { ID_S_DEBUG,    L"DebugLog",           &Settings::debugLog },
    { ID_S_RENAME,   L"RenameGameWindows",  &Settings::renameWindows },
    { ID_S_STORAGE,  L"ShowStorageHint",    &Settings::showStorageHint },
    { ID_S_PRIV_ENTERAFTER, L"PrivateEnterAfterPassword", &Settings::privEnterAfter },
    { ID_S_PRIV_WARN, L"PrivateShowWarning", &Settings::privShowWarning },
    { ID_S_POP_ENTERAFTER, L"EnterAfterPassword", &Settings::enterAfterPw },
    { ID_S_CLICKSTART, L"ClickPatcherStart", &Settings::clickPatcherStart },
    { ID_S_CLICKPLAY, L"ClickArcPlay", &Settings::clickArcPlay },
};
// the text-box label of a whole-number setting, found by its control id (so reordering the table can never mislabel a box)
static const wchar_t* NumLabel(int id) {
    for (size_t i = 0; i < sizeof(kNumFields) / sizeof(kNumFields[0]); i++) if (kNumFields[i].id == id) return kNumFields[i].label;
    return L"";
}
static const wchar_t* const kModeNames[5]  = { L"fill", L"fit", L"stretch", L"tile", L"center" };
static const wchar_t* const kModeLabels[5] = { L"Fill", L"Fit", L"Stretch", L"Tile", L"Center" };

static HWND SCtl(int id) { return GetDlgItem(g_setWnd, id); }
// which of the three Advanced sub-tabs is showing (only matters while page 1 itself is showing)
static void ShowAdvSub(int sub) {
    g_advSub = (sub == 1 || sub == 2) ? sub : 0;
    for (size_t i = 0; i < g_pageAdvShared.size(); i++) ShowWindow(g_pageAdvShared[i], g_advSub == 0 ? SW_SHOW : SW_HIDE);
    for (size_t i = 0; i < g_pageAdvHidden.size(); i++) ShowWindow(g_pageAdvHidden[i], g_advSub == 1 ? SW_SHOW : SW_HIDE);
    for (size_t i = 0; i < g_pageAdvShow.size(); i++) ShowWindow(g_pageAdvShow[i], g_advSub == 2 ? SW_SHOW : SW_HIDE);
    int subIds[3] = { ID_S_ADV_SUB_SHARED, ID_S_ADV_SUB_HIDDEN, ID_S_ADV_SUB_SHOW };
    CheckRadioButton(g_setWnd, ID_S_ADV_SUB_SHARED, ID_S_ADV_SUB_SHOW, subIds[g_advSub]);
}
static void ShowSettingsPage(int page) {
    for (size_t i = 0; i < g_pageBasic.size(); i++) ShowWindow(g_pageBasic[i], page == 0 ? SW_SHOW : SW_HIDE);
    for (size_t i = 0; i < g_pageAdv.size(); i++) ShowWindow(g_pageAdv[i], page == 1 ? SW_SHOW : SW_HIDE);
    for (size_t i = 0; i < g_pagePriv.size(); i++) ShowWindow(g_pagePriv[i], page == 2 ? SW_SHOW : SW_HIDE);
    bool onAdv = (page == 1);
    for (size_t i = 0; i < g_pageAdvShared.size(); i++) ShowWindow(g_pageAdvShared[i], (onAdv && g_advSub == 0) ? SW_SHOW : SW_HIDE);
    for (size_t i = 0; i < g_pageAdvHidden.size(); i++) ShowWindow(g_pageAdvHidden[i], (onAdv && g_advSub == 1) ? SW_SHOW : SW_HIDE);
    for (size_t i = 0; i < g_pageAdvShow.size(); i++) ShowWindow(g_pageAdvShow[i], (onAdv && g_advSub == 2) ? SW_SHOW : SW_HIDE);
    int ids[3] = { ID_S_PAGE_BASIC, ID_S_PAGE_ADV, ID_S_PAGE_PRIV };
    CheckRadioButton(g_setWnd, ID_S_PAGE_BASIC, ID_S_PAGE_PRIV, ids[page >= 0 && page <= 2 ? page : 0]);
}
static int g_sy = 0;   // added to every y while the settings window is built (a page that got an extra row pushes the rest down)
static HWND SMake(const wchar_t* cls, const wchar_t* text, DWORD style, DWORD ex, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y + g_sy, w, h, g_setWnd, (HMENU)(INT_PTR)id, g_hInst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    if (g_pageList) g_pageList->push_back(c);
    return c;
}
static HWND SLabel(const wchar_t* text, int x, int y, int w, int h) { return SMake(L"STATIC", text, SS_LEFT | SS_NOPREFIX, 0, x, y, w, h, -1); }
static HWND SGroup(const wchar_t* text, int x, int y, int w, int h) { return SMake(L"BUTTON", text, BS_GROUPBOX | WS_GROUP, 0, x, y, w, h, -1); }
static HWND SCheck(int id, const wchar_t* text, int x, int y, int w, int h) { return SMake(L"BUTTON", text, BS_AUTOCHECKBOX | WS_TABSTOP, 0, x, y, w, h, id); }
static HWND SRadio(int id, const wchar_t* text, int x, int y, int w, int h, bool first) {
    return SMake(L"BUTTON", text, BS_AUTORADIOBUTTON | (first ? (WS_GROUP | WS_TABSTOP) : 0), 0, x, y, w, h, id);
}
static HWND SButton(int id, const wchar_t* text, int x, int y, int w, int h, bool def) {
    return SMake(L"BUTTON", text, (def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON) | WS_TABSTOP, 0, x, y, w, h, id);
}
static HWND SEdit(int id, int x, int y, int w, int h, bool numeric, bool groupStart) {
    HWND c = SMake(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | (numeric ? ES_NUMBER : 0) | (groupStart ? WS_GROUP : 0), WS_EX_CLIENTEDGE, x, y, w, h, id);
    SendMessageW(c, EM_LIMITTEXT, numeric ? 6 : 520, 0);
    return c;
}
static void Tip(int id, const wchar_t* text) { AddTip(g_setTip, g_setWnd, SCtl(id), text); }

static bool Checked(int id) { return SendMessageW(SCtl(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
static void UpdateDimLabel() {
    int pct = (int)SendMessageW(SCtl(ID_S_DIM), TBM_GETPOS, 0, 0);
    SetWindowTextW(SCtl(ID_S_DIMLBL), (std::to_wstring((long long)pct) + L"%").c_str());
}
// greys out the boxes that do not matter for the current choices
static void SettingsUpdateEnabled() {
    bool priv = S.privateMode;   // private server mode: the Arc settings are not used, so they are greyed out
    bool af = Checked(ID_S_AUTOFILL);
    const int fillIds[] = { ID_S_UTABS, ID_S_FTABS, ID_S_LOGINMS, ID_S_MINWAIT, ID_S_WINTIMEOUT };
    for (size_t i = 0; i < sizeof(fillIds) / sizeof(fillIds[0]); i++) EnableWindow(SCtl(fillIds[i]), af && !priv);
    EnableWindow(SCtl(ID_S_PENDING), !priv);
    EnableWindow(SCtl(ID_S_TIMEOUT), !priv);
    EnableWindow(SCtl(ID_S_RENDUR), Checked(ID_S_RENAME));
    const int popIds[] = { ID_S_POP_COUNT, ID_S_POP_PAUSE, ID_S_POP_CLEAR, ID_S_POP_ENTERAFTER, ID_S_POP_KEY_ENTER, ID_S_POP_KEY_ESC };
    EnableWindow(SCtl(ID_S_ARC), !priv);
    EnableWindow(SCtl(ID_S_ARCBROWSE), !priv);
    EnableWindow(SCtl(ID_S_PATCH), !priv);   // the official game's patcher; the private one (Private Servers page) is always usable
    EnableWindow(SCtl(ID_S_PATCHBROWSE), !priv);
    EnableWindow(SCtl(ID_S_PATCHFLAGS), !priv);
    EnableWindow(SCtl(ID_S_MODE_HIDDEN), !priv);
    EnableWindow(SCtl(ID_S_MODE_SHOW), !priv);
    EnableWindow(SCtl(ID_S_KILL), !priv);
    EnableWindow(SCtl(ID_S_CLICKSTART), !priv && !Checked(ID_S_MODE_HIDDEN));   // Show Arc Mode only - Hidden Arc Mode always clicks Start
    EnableWindow(SCtl(ID_S_START_POLL), !priv && (Checked(ID_S_CLICKSTART) || Checked(ID_S_MODE_HIDDEN)));
    EnableWindow(SCtl(ID_S_START_TIMEOUT), !priv && (Checked(ID_S_CLICKSTART) || Checked(ID_S_MODE_HIDDEN)));
    // the old pop-up method's fields (Show Arc Mode) are greyed out while Hidden Arc Mode is selected, and vice versa
    bool hl = Checked(ID_S_MODE_HIDDEN);
    for (size_t i = 0; i < sizeof(popIds) / sizeof(popIds[0]); i++) EnableWindow(SCtl(popIds[i]), af && !priv && !hl);
    for (size_t i = 0; i < sizeof(fillIds) / sizeof(fillIds[0]); i++) EnableWindow(SCtl(fillIds[i]), af && !priv && !hl);
    EnableWindow(SCtl(ID_S_AUTOFILL), !priv && !hl);
    EnableWindow(SCtl(ID_S_CLICKPLAY), af && !priv && !hl);   // Show Arc Mode only - needs auto-fill to have submitted the credentials first
    const int hlIds[] = { ID_S_HL_KEYDELAY, ID_S_HL_CHARDELAY, ID_S_HL_POSTTAB, ID_S_HL_POSTFIELD, ID_S_HL_HIDESETTLE,
                           ID_S_HL_SIGNINTIMEOUT, ID_S_HL_SIGNINPOLL, ID_S_HL_MAININITDELAY, ID_S_HL_MAINTIMEOUT,
                           ID_S_HL_MAINPOLL, ID_S_HL_PATCHERTIMEOUT, ID_S_HL_PATCHERPOLL };
    for (size_t i = 0; i < sizeof(hlIds) / sizeof(hlIds[0]); i++) EnableWindow(SCtl(hlIds[i]), hl && !priv);
}
static void SettingsToUi(const Settings& v) {
    g_setLoading = true;
    SetWindowTextW(SCtl(ID_S_ARC), v.arcPath.c_str());
    SetWindowTextW(SCtl(ID_S_PATCH), v.patcherPath.c_str());
    SetWindowTextW(SCtl(ID_S_PRIV_PATCH), v.privPatcherPath.c_str());
    SetWindowTextW(SCtl(ID_S_PATCHFLAGS), v.patcherFlags.c_str());
    SetWindowTextW(SCtl(ID_S_PRIV_PATCHFLAGS), v.privPatcherFlags.c_str());
    SetWindowTextW(SCtl(ID_S_PRIV_PATH), v.privPath.c_str());
    SetWindowTextW(SCtl(ID_S_PRIV_FLAGS), v.privFlags.c_str());
    SetWindowTextW(SCtl(ID_S_PRIV_PROCS), v.privProcNames.c_str());
    for (size_t i = 0; i < sizeof(kNumFields) / sizeof(kNumFields[0]); i++)
        SetWindowTextW(SCtl(kNumFields[i].id), std::to_wstring((long long)(v.*(kNumFields[i].mem))).c_str());
    for (size_t i = 0; i < sizeof(kBoolFields) / sizeof(kBoolFields[0]); i++)
        SendMessageW(SCtl(kBoolFields[i].id), BM_SETCHECK, (v.*(kBoolFields[i].mem)) ? BST_CHECKED : BST_UNCHECKED, 0);
    CheckRadioButton(g_setWnd, ID_S_PRIV_KEY_ENTER, ID_S_PRIV_KEY_ESC, v.privPopupEsc ? ID_S_PRIV_KEY_ESC : ID_S_PRIV_KEY_ENTER);
    CheckRadioButton(g_setWnd, ID_S_POP_KEY_ENTER, ID_S_POP_KEY_ESC, v.popEsc ? ID_S_POP_KEY_ESC : ID_S_POP_KEY_ENTER);
    CheckRadioButton(g_setWnd, ID_S_MODE_HIDDEN, ID_S_MODE_SHOW, v.useHiddenLogin ? ID_S_MODE_HIDDEN : ID_S_MODE_SHOW);
    SetWindowTextW(SCtl(ID_S_BG), v.bgImage.c_str());
    int mode = 0;
    for (int i = 0; i < 5; i++) if (v.bgMode == kModeNames[i]) mode = i;
    CheckRadioButton(g_setWnd, ID_S_MODE0, ID_S_MODE4, ID_S_MODE0 + mode);
    SendMessageW(SCtl(ID_S_DIM), TBM_SETPOS, TRUE, (LPARAM)(int)(v.bgDim * 100.0 + 0.5));
    UpdateDimLabel();
    SettingsUpdateEnabled();
    g_setLoading = false;
}
static void SettingsWarn(const std::wstring& text, int focusId) {
    MessageBoxW(g_setWnd, text.c_str(), L"Configuration", MB_OK | MB_ICONWARNING);
    if (focusId) {
        SetFocus(SCtl(focusId));
        SendMessageW(SCtl(focusId), EM_SETSEL, 0, -1);
    }
}
// reads the window into n; shows a message and returns false when something is not valid
static bool UiToSettings(Settings& n) {
    std::wstring arc = Trim(GetText(SCtl(ID_S_ARC)));
    if (arc.empty() || !IsArcExeName(arc)) {
        SettingsWarn(L"The Arc Location must point to a file named Arc.exe.\n\nFor safety the manager only launches a program with that name.", ID_S_ARC);
        return false;
    }
    n.arcPath = arc;
    n.patcherPath = Trim(GetText(SCtl(ID_S_PATCH)));
    n.privPatcherPath = Trim(GetText(SCtl(ID_S_PRIV_PATCH)));
    n.patcherFlags = Trim(GetText(SCtl(ID_S_PATCHFLAGS)));
    n.privPatcherFlags = Trim(GetText(SCtl(ID_S_PRIV_PATCHFLAGS)));
    n.privPath = Trim(GetText(SCtl(ID_S_PRIV_PATH)));
    n.privFlags = Trim(GetText(SCtl(ID_S_PRIV_FLAGS)));
    n.privProcNames = Trim(GetText(SCtl(ID_S_PRIV_PROCS)));
    if (n.privProcNames.empty()) {
        SettingsWarn(L"Enter at least one process name for the game client (for example elementclient.exe).", ID_S_PRIV_PROCS);
        return false;
    }
    for (size_t i = 0; i < sizeof(kNumFields) / sizeof(kNumFields[0]); i++) {
        const NumField& f = kNumFields[i];
        std::wstring t = Trim(GetText(SCtl(f.id)));
        wchar_t* end = NULL;
        long v = t.empty() ? -1 : wcstol(t.c_str(), &end, 10);
        bool ok = !t.empty() && end && *end == 0 && v >= f.minV && v <= f.maxV;
        if (!ok) {
            SettingsWarn(std::wstring(L"\"") + f.label + L"\" must be a whole number from " + std::to_wstring((long long)f.minV) +
                         L" to " + std::to_wstring((long long)f.maxV) + L".", f.id);
            return false;
        }
        n.*(f.mem) = (int)v;
    }
    for (size_t i = 0; i < sizeof(kBoolFields) / sizeof(kBoolFields[0]); i++) n.*(kBoolFields[i].mem) = Checked(kBoolFields[i].id);
    n.useHiddenLogin = Checked(ID_S_MODE_HIDDEN);
    n.privPopupEsc = Checked(ID_S_PRIV_KEY_ESC);
    n.popEsc = Checked(ID_S_POP_KEY_ESC);
    std::wstring bg = Trim(GetText(SCtl(ID_S_BG)));
    if (!bg.empty() && !FileExists(bg)) {
        SettingsWarn(L"The background image file was not found:\n" + bg + L"\n\nFix the path, or clear the box to use the default background.", ID_S_BG);
        return false;
    }
    n.bgImage = bg;
    n.bgMode = kModeNames[0];
    for (int i = 0; i < 5; i++) if (Checked(ID_S_MODE0 + i)) n.bgMode = kModeNames[i];
    n.bgDim = (double)SendMessageW(SCtl(ID_S_DIM), TBM_GETPOS, 0, 0) / 100.0;
    return true;
}

static bool IniPutStr(const wchar_t* key, const std::wstring& v) {
    return WritePrivateProfileStringW(L"Settings", key, v.c_str(), g_iniPath.c_str()) != FALSE;
}
static bool IniPutInt(const wchar_t* key, int v) { return IniPutStr(key, std::to_wstring((long long)v)); }
static std::wstring DimText(double dim) {
    int pct = (int)(dim * 100.0 + 0.5);
    int whole = pct / 100, frac = pct % 100;
    return std::to_wstring((long long)whole) + L"." + (frac < 10 ? L"0" : L"") + std::to_wstring((long long)frac);
}
// writes every setting that has a box in the window; comments and other lines in the file stay as they are
static bool WriteSettingsToIni(const Settings& s) {
    bool ok = IniPutStr(L"ArcPath", s.arcPath);
    ok = IniPutStr(L"PatcherPath", s.patcherPath) && ok;
    ok = IniPutStr(L"PrivatePatcherPath", s.privPatcherPath) && ok;
    ok = IniPutStr(L"PatcherFlags", s.patcherFlags) && ok;
    ok = IniPutStr(L"PrivatePatcherFlags", s.privPatcherFlags) && ok;
    ok = IniPutStr(L"PrivateClientPath", s.privPath) && ok;
    ok = IniPutStr(L"PrivateFlags", s.privFlags) && ok;
    ok = IniPutStr(L"PrivateProcessNames", s.privProcNames) && ok;
    for (size_t i = 0; i < sizeof(kNumFields) / sizeof(kNumFields[0]); i++) ok = IniPutInt(kNumFields[i].key, s.*(kNumFields[i].mem)) && ok;
    for (size_t i = 0; i < sizeof(kBoolFields) / sizeof(kBoolFields[0]); i++) ok = IniPutInt(kBoolFields[i].key, (s.*(kBoolFields[i].mem)) ? 1 : 0) && ok;
    ok = IniPutInt(L"UseHiddenLogin", s.useHiddenLogin ? 1 : 0) && ok;
    ok = IniPutStr(L"PrivatePopupKey", s.privPopupEsc ? L"escape" : L"enter") && ok;
    ok = IniPutStr(L"PopupKey", s.popEsc ? L"escape" : L"enter") && ok;
    ok = IniPutStr(L"BackgroundImage", s.bgImage) && ok;
    ok = IniPutStr(L"BackgroundMode", s.bgMode) && ok;
    ok = IniPutStr(L"BackgroundDim", DimText(s.bgDim)) && ok;
    return ok;
}

// resizes the main window so its client area is exactly w x h (kept on screen)
static void ApplyWindowSize(int w, int h) {
    if (!g_hwnd || IsIconic(g_hwnd) || IsZoomed(g_hwnd)) return;
    DWORD style = (DWORD)GetWindowLongW(g_hwnd, GWL_STYLE), ex = (DWORD)GetWindowLongW(g_hwnd, GWL_EXSTYLE);
    RECT rc = { 0, 0, w, h };
    AdjustWindowRectEx(&rc, style, FALSE, ex);
    int ow = rc.right - rc.left, oh = rc.bottom - rc.top;
    RECT wa = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    if (ow > wa.right - wa.left) ow = wa.right - wa.left;
    if (oh > wa.bottom - wa.top) oh = wa.bottom - wa.top;
    RECT cur;
    GetWindowRect(g_hwnd, &cur);
    int x = std::min((int)cur.left, (int)wa.right - ow), y = std::min((int)cur.top, (int)wa.bottom - oh);
    x = std::max(x, (int)wa.left);
    y = std::max(y, (int)wa.top);
    SetWindowPos(g_hwnd, NULL, x, y, ow, oh, SWP_NOZORDER | SWP_NOACTIVATE);
}

// the inside size of the main window, or the size it will have once restored when it is maximized / minimized
static bool RestoredClientSize(int& w, int& h) {
    if (!g_hwnd) return false;
    if (!IsIconic(g_hwnd) && !IsZoomed(g_hwnd)) {
        RECT cr;
        GetClientRect(g_hwnd, &cr);
        w = (int)cr.right;
        h = (int)cr.bottom;
        return true;
    }
    WINDOWPLACEMENT wp;
    ZeroMemory(&wp, sizeof(wp));
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(g_hwnd, &wp)) return false;
    RECT fr = { 0, 0, 0, 0 };
    AdjustWindowRectEx(&fr, (DWORD)GetWindowLongW(g_hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongW(g_hwnd, GWL_EXSTYLE));
    w = (int)(wp.rcNormalPosition.right - wp.rcNormalPosition.left) - (int)(fr.right - fr.left);
    h = (int)(wp.rcNormalPosition.bottom - wp.rcNormalPosition.top) - (int)(fr.bottom - fr.top);
    return true;
}

static void SettingsSave() {
    Settings n = S;   // starts from the current values
    if (!UiToSettings(n)) return;
    int curW = 0, curH = 0;
    bool haveCur = RestoredClientSize(curW, curH);
    bool bgChanged = n.bgImage != S.bgImage || n.bgMode != S.bgMode || n.bgDim != S.bgDim;
    bool sizeChanged = haveCur && (n.windowWidth != curW || n.windowHeight != curH);
    bool logWasOff = !S.debugLog;
    S = n;
    bool wrote = WriteSettingsToIni(S);
    // everything takes effect right away; no restart needed
    if (logWasOff && S.debugLog) StartNewLog();
    if (g_lblStorage) ShowWindow(g_lblStorage, S.showStorageHint ? SW_SHOW : SW_HIDE);
    if (bgChanged) ReloadBackground();
    if (sizeChanged) {
        if (IsZoomed(g_hwnd) || IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);   // a maximized window cannot be resized: restore it first
        ApplyWindowSize(S.windowWidth, S.windowHeight);
    }
    if (!wrote) {
        MessageBoxW(g_setWnd, (L"The settings are active now, but the settings file could not be written:\n" + g_iniPath).c_str(), L"Configuration", MB_OK | MB_ICONWARNING);
    }
    g_setDirty = false;
    PostMessageW(g_setWnd, WM_CLOSE, 0, 0);
}

static void BrowseInto(int editId, const wchar_t* filter, const wchar_t* title) {
    wchar_t file[MAX_PATH * 2];
    std::wstring cur = Trim(GetText(SCtl(editId)));
    lstrcpynW(file, cur.c_str(), MAX_PATH * 2);
    OPENFILENAMEW o;
    ZeroMemory(&o, sizeof(o));
    o.lStructSize = sizeof(o);
    o.hwndOwner = g_setWnd;
    o.lpstrFilter = filter;
    o.lpstrFile = file;
    o.nMaxFile = MAX_PATH * 2;
    o.lpstrTitle = title;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&o)) SetWindowTextW(SCtl(editId), file);
}

static void BuildSettingsWindow() {
    g_pageBasic.clear();
    g_pageAdv.clear();
    g_pagePriv.clear();
    g_pageAdvShared.clear();
    g_pageAdvHidden.clear();
    g_pageAdvShow.clear();
    g_advSub = 0;
    g_pageList = NULL;
    g_setTip = MakeTooltips(g_setWnd);
    HWND title = SLabel(L"CONFIGURATION", 16, 8, 250, 36);
    SendMessageW(title, WM_SETFONT, (WPARAM)g_fontTitle, TRUE);
    // push-like radio buttons switch between the pages
    SMake(L"BUTTON", L"Basic", BS_AUTORADIOBUTTON | BS_PUSHLIKE | WS_GROUP | WS_TABSTOP, 0, 276, 14, 70, 26, ID_S_PAGE_BASIC);
    SMake(L"BUTTON", L"Advanced", BS_AUTORADIOBUTTON | BS_PUSHLIKE, 0, 350, 14, 84, 26, ID_S_PAGE_ADV);
    SMake(L"BUTTON", L"Private Servers", BS_AUTORADIOBUTTON | BS_PUSHLIKE, 0, 438, 14, 186, 26, ID_S_PAGE_PRIV);

    g_pageList = &g_pageBasic;   // the Arc location is part of the Basic page only
    SLabel(L"Arc Location", 16, 52, 300, 18);
    SEdit(ID_S_ARC, 16, 72, 520, 22, false, false);
    SButton(ID_S_ARCBROWSE, L"Browse...", 544, 71, 80, 24, false);
    SLabel(L"Patcher Location", 16, 100, 300, 18);   // opened by the Update Client button at the top of the main window
    SEdit(ID_S_PATCH, 16, 120, 386, 22, false, false);
    SLabel(L"Command-Line Flags", 410, 100, 126, 18);   // same line as the location
    SEdit(ID_S_PATCHFLAGS, 410, 120, 126, 22, false, false);
    SButton(ID_S_PATCHBROWSE, L"Browse...", 544, 119, 80, 24, false);
    g_sy = 44;   // the rest of the Basic page moves down to make room for the row above

    // ======== page 1: Basic
    g_pageList = &g_pageBasic;
    SGroup(L"Main Window", 16, 106, 300, 84);
    SLabel(L"Width", 28, 131, 42, 18);   SEdit(ID_S_W, 72, 128, 58, 22, true, false);
    SLabel(L"Height", 144, 131, 44, 18); SEdit(ID_S_H, 190, 128, 58, 22, true, false);
    SLabel(L"Pixels", 256, 131, 50, 18);
    SCheck(ID_S_REMEMBER, L"Remember the Size When Closing", 28, 158, 280, 20);

    SGroup(L"Launcher Mode", 16, 198, 300, 82);
    SRadio(ID_S_MODE_HIDDEN, L"Hidden Arc Mode", 28, 220, 270, 20, true);
    SRadio(ID_S_MODE_SHOW, L"Show Arc Mode", 28, 244, 270, 20, false);

    SGroup(L"Options", 332, 106, 292, 222);
    SCheck(ID_S_DEBUG, L"Debug / Logs", 344, 130, 270, 20);
    SCheck(ID_S_KILL, L"Close Running Arc at Start / Sign-In", 344, 154, 270, 20);
    SCheck(ID_S_AUTOFILL, L"Auto-Fill Username and Password", 344, 178, 270, 20);
    SCheck(ID_S_CLICKPLAY, L"Auto-Click Play (Arc)", 344, 202, 270, 20);
    SCheck(ID_S_CLICKSTART, L"Auto-Click Start (Launcher/Patcher)", 344, 226, 270, 20);
    SCheck(ID_S_RENAME, L"Rename Game Windows to Notes", 344, 250, 270, 20);
    SCheck(ID_S_CONFIRM, L"Ask Before Stopping a Game Client", 344, 274, 270, 20);
    SCheck(ID_S_STORAGE, L"Show Plain-Text Storage Notice", 344, 298, 270, 20);

    SGroup(L"Background", 16, 336, 608, 146);
    SLabel(L"Background Image Location", 28, 334, 300, 18);
    SEdit(ID_S_BG, 28, 354, 496, 22, false, false);
    SButton(ID_S_BGBROWSE, L"Browse...", 532, 353, 80, 24, false);
    SLabel(L"Mode", 28, 392, 44, 18);
    for (int i = 0; i < 5; i++) SRadio(ID_S_MODE0 + i, kModeLabels[i], 74 + i * 96, 390, 92, 20, i == 0);
    SLabel(L"Darkness", 28, 424, 62, 18);
    HWND tb = CreateWindowExW(0, L"msctls_trackbar32", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | TBS_AUTOTICKS,
                              92, 418 + g_sy, 420, 30, g_setWnd, (HMENU)(INT_PTR)ID_S_DIM, g_hInst, NULL);
    g_pageBasic.push_back(tb);
    SendMessageW(tb, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
    SendMessageW(tb, TBM_SETTICFREQ, 10, 0);
    SendMessageW(tb, TBM_SETPAGESIZE, 0, 10);
    SMake(L"STATIC", L"50%", SS_LEFT | SS_NOPREFIX, 0, 520, 424, 80, 18, ID_S_DIMLBL);

    // ======== page 2: Advanced - one shared description, then two sub-tabs: Hidden Arc Mode (default) and Show Arc Mode
    g_sy = 0;
    g_pageList = &g_pageAdv;
    SLabel(L"Timing and fine-tuning. The defaults suit most computers.", 16, 108, 608, 18);
    SMake(L"BUTTON", L"Shared Settings", BS_AUTORADIOBUTTON | BS_PUSHLIKE | WS_GROUP | WS_TABSTOP, 0, 16, 132, 150, 24, ID_S_ADV_SUB_SHARED);
    SMake(L"BUTTON", L"Hidden Arc Mode", BS_AUTORADIOBUTTON | BS_PUSHLIKE, 0, 172, 132, 150, 24, ID_S_ADV_SUB_HIDDEN);
    SMake(L"BUTTON", L"Show Arc Mode", BS_AUTORADIOBUTTON | BS_PUSHLIKE, 0, 328, 132, 150, 24, ID_S_ADV_SUB_SHOW);

    // ---- Advanced / Shared Settings sub-tab (used by both Launcher Modes)
    g_pageList = &g_pageAdvShared;
    SGroup(L"Game Clients and Windows", 16, 164, 300, 140);
    const int sharedIds[3] = { ID_S_PENDING, ID_S_RENDUR, ID_S_STATRESET };
    for (int i = 0; i < 3; i++) {
        int y = 192 + i * 30;
        SLabel(NumLabel(sharedIds[i]), 28, y + 3, 205, 18);
        SEdit(sharedIds[i], 240, y, 58, 22, true, false);
    }
    SGroup(L"Clicking Start (Launcher / Patcher)", 332, 164, 292, 100);
    const int startIds[2] = { ID_S_START_POLL, ID_S_START_TIMEOUT };
    for (int i = 0; i < 2; i++) {
        int y = 192 + i * 30;
        SLabel(NumLabel(startIds[i]), 344, y + 3, 210, 18);
        SEdit(startIds[i], 556, y, 56, 22, true, false);
    }

    // ---- Advanced / Show Arc Mode sub-tab (the old visible pop-up method's timing)
    g_pageList = &g_pageAdvShow;
    SGroup(L"Signing In", 16, 164, 300, 200);
    const int signIds[5] = { ID_S_UTABS, ID_S_FTABS, ID_S_LOGINMS, ID_S_MINWAIT, ID_S_WINTIMEOUT };
    for (int i = 0; i < 5; i++) {
        int y = 190 + i * 30;
        SLabel(NumLabel(signIds[i]), 28, y + 3, 205, 18);
        SEdit(signIds[i], 240, y, 58, 22, true, false);
    }
    SGroup(L"Waiting for the Game", 332, 164, 292, 62);
    SLabel(NumLabel(ID_S_TIMEOUT), 344, 193, 210, 18); SEdit(ID_S_TIMEOUT, 556, 190, 56, 22, true, false);
    SGroup(L"Login Pop-Up and Typing", 16, 372, 608, 104);
    SLabel(NumLabel(ID_S_POP_COUNT), 28, 399, 235, 18); SEdit(ID_S_POP_COUNT, 270, 396, 50, 22, true, false);
    SLabel(L"Key for the Pop-Up", 28, 425, 120, 18);
    SRadio(ID_S_POP_KEY_ENTER, L"Enter", 160, 422, 70, 20, true);
    SRadio(ID_S_POP_KEY_ESC, L"Escape", 240, 422, 72, 20, false);
    SLabel(NumLabel(ID_S_POP_PAUSE), 28, 451, 235, 18); SEdit(ID_S_POP_PAUSE, 270, 448, 50, 22, true, true);   // (ends the radio group)
    SLabel(NumLabel(ID_S_POP_CLEAR), 344, 399, 210, 18); SEdit(ID_S_POP_CLEAR, 566, 396, 50, 22, true, false);
    SCheck(ID_S_POP_ENTERAFTER, L"Press Enter After the Password", 344, 424, 270, 20);

    // ---- Advanced / Hidden Arc Mode sub-tab (the hidden sign-in's timing)
    g_pageList = &g_pageAdvHidden;
    SGroup(L"Signing In (Hidden)", 16, 164, 300, 212);
    const int hlSignIds[7] = { ID_S_HL_KEYDELAY, ID_S_HL_CHARDELAY, ID_S_HL_POSTTAB, ID_S_HL_POSTFIELD, ID_S_HL_HIDESETTLE, ID_S_HL_SIGNINTIMEOUT, ID_S_HL_SIGNINPOLL };
    for (int i = 0; i < 7; i++) {
        int y = 188 + i * 24;
        SLabel(NumLabel(hlSignIds[i]), 28, y + 3, 205, 18);
        SEdit(hlSignIds[i], 240, y, 58, 22, true, false);
    }
    SGroup(L"After Sign-In (Clicking Play)", 332, 164, 292, 100);
    const int hlPlayIds[3] = { ID_S_HL_MAININITDELAY, ID_S_HL_MAINTIMEOUT, ID_S_HL_MAINPOLL };
    for (int i = 0; i < 3; i++) {
        int y = 190 + i * 26;
        SLabel(NumLabel(hlPlayIds[i]), 344, y + 3, 210, 18);
        SEdit(hlPlayIds[i], 556, y, 56, 22, true, false);
    }
    SGroup(L"Waiting for the Launcher / Patcher", 332, 276, 292, 80);
    SLabel(NumLabel(ID_S_HL_PATCHERTIMEOUT), 344, 302, 210, 18); SEdit(ID_S_HL_PATCHERTIMEOUT, 556, 299, 56, 22, true, false);
    SLabel(NumLabel(ID_S_HL_PATCHERPOLL), 344, 329, 210, 18); SEdit(ID_S_HL_PATCHERPOLL, 556, 326, 56, 22, true, false);

    // ======== page 3: Private Servers
    g_pageList = &g_pagePriv;
    SLabel(L"Used while the switch at the top of the main window is set to Private Servers.", 16, 108, 608, 18);
    SGroup(L"Program to Start", 16, 134, 608, 170);
    SLabel(L"Client or Launcher Location (it starts in its own folder)", 28, 156, 400, 18);
    SEdit(ID_S_PRIV_PATH, 28, 176, 496, 22, false, false);
    SButton(ID_S_PRIV_PATHBROWSE, L"Browse...", 532, 175, 80, 24, false);
    SLabel(L"Command-Line Flags (example: game:cpw nocheck startbypatcher console:1)", 28, 204, 580, 18);
    SEdit(ID_S_PRIV_FLAGS, 28, 224, 584, 22, false, false);
    SLabel(L"Patcher Location (opened by the Update Client button)", 28, 254, 340, 18);
    SEdit(ID_S_PRIV_PATCH, 28, 274, 340, 22, false, false);
    SLabel(L"Command-Line Flags", 376, 254, 148, 18);   // same line as the location
    SEdit(ID_S_PRIV_PATCHFLAGS, 376, 274, 148, 22, false, false);
    SButton(ID_S_PRIV_PATCHBROWSE, L"Browse...", 532, 273, 80, 24, false);
    g_sy = 50;   // the groups below move down to make room for the row above
    SGroup(L"Game Client", 16, 262, 300, 180);
    SLabel(L"Process Name(s) to Wait for (use commas)", 28, 284, 280, 18);
    SEdit(ID_S_PRIV_PROCS, 28, 304, 272, 22, false, false);
    SLabel(NumLabel(ID_S_PRIV_WINWAIT), 28, 342, 205, 18); SEdit(ID_S_PRIV_WINWAIT, 240, 339, 58, 22, true, false);
    SLabel(NumLabel(ID_S_PRIV_FIRSTKEY), 28, 370, 205, 18); SEdit(ID_S_PRIV_FIRSTKEY, 240, 367, 58, 22, true, false);
    SCheck(ID_S_PRIV_ENTERAFTER, L"Press Enter After the Password", 28, 396, 270, 20);
    SGroup(L"Typing Sequence", 332, 262, 292, 180);
    SLabel(NumLabel(ID_S_PRIV_ENTERS), 344, 289, 220, 18); SEdit(ID_S_PRIV_ENTERS, 566, 286, 50, 22, true, false);
    SLabel(L"Key for the Pop-Up", 344, 317, 120, 18);
    SRadio(ID_S_PRIV_KEY_ENTER, L"Enter", 470, 314, 70, 20, true);
    SRadio(ID_S_PRIV_KEY_ESC, L"Escape", 544, 314, 72, 20, false);
    const int typIds[4] = { ID_S_PRIV_PAUSEPOP, ID_S_PRIV_PAUSESTEP, ID_S_PRIV_TABS, ID_S_PRIV_CLEAR };
    for (int i = 0; i < 4; i++) {
        int y = 338 + i * 26;
        SLabel(NumLabel(typIds[i]), 344, y + 3, 220, 18);
        SEdit(typIds[i], 566, y, 50, 22, true, i == 0);   // (the first one ends the radio group)
    }
    SCheck(ID_S_PRIV_WARN, L"Show a Warning When Switching to Private Servers", 150, 452, 340, 20);   // centered
    g_pageList = NULL;
    g_sy = 0;

    // ======== buttons (always visible)
    SButton(ID_S_DEFAULTS, L"LOAD DEFAULTS", 16, 534, 130, 28, false);
    SButton(ID_S_FOLDER, L"OPEN SETTINGS FOLDER", 154, 534, 176, 28, false);
    SButton(ID_S_SAVE, L"SAVE CONFIGURATION", 338, 534, 184, 28, true);
    SButton(ID_S_CANCEL, L"CANCEL", 530, 534, 94, 28, false);
    SMake(L"STATIC", (L"Settings file: " + g_iniPath).c_str(), SS_LEFT | SS_NOPREFIX | SS_PATHELLIPSIS, 0, 16, 574, 440, 16, -1);
    SMake(L"STATIC", L"\u00A9 2026 Sparc343", SS_RIGHT | SS_NOPREFIX, 0, 464, 574, 160, 16, -1);

    // hover hints
    Tip(ID_S_PAGE_BASIC, L"The settings most people use.");
    Tip(ID_S_PAGE_ADV, L"Timing and fine-tuning. The defaults suit most computers.");
    Tip(ID_S_PAGE_PRIV, L"Settings for private servers (game servers that do not use Arc).");
    Tip(ID_S_ADV_SUB_SHARED, L"Settings used by both Hidden Arc Mode and Show Arc Mode.");
    Tip(ID_S_ADV_SUB_HIDDEN, L"Timing for Hidden Arc Mode (Arc's window is kept off-screen for the whole sign-in).");
    Tip(ID_S_ADV_SUB_SHOW, L"Timing for Show Arc Mode (the old visible pop-up method).");
    Tip(ID_S_MODE_HIDDEN, L"Hides Arc's window throughout the login process (it may flicker very briefly on your screen). The game's launcher / patcher window is hidden too.");
    Tip(ID_S_MODE_SHOW, L"Shows Arc's window and uses the old pop-up/auto-fill method to sign in.");
    Tip(ID_S_HL_KEYDELAY, L"Pause between a key going down and coming back up, and between key presses, while hidden.");
    Tip(ID_S_HL_CHARDELAY, L"Pause between typed characters while hidden.");
    Tip(ID_S_HL_POSTTAB, L"Pause after pressing Tab to move to the next box.");
    Tip(ID_S_HL_POSTFIELD, L"Pause after finishing a box (username or password) before moving on.");
    Tip(ID_S_HL_HIDESETTLE, L"Pause right after hiding the Sign In window, before typing starts.");
    Tip(ID_S_HL_SIGNINTIMEOUT, L"Give up if Arc's Sign In window has not appeared after this many seconds.");
    Tip(ID_S_HL_SIGNINPOLL, L"How often to check for the Sign In window while waiting for it.");
    Tip(ID_S_HL_MAININITDELAY, L"After submitting the login, wait this long before looking for Arc's real main window (too soon can find an unfinished placeholder instead).");
    Tip(ID_S_HL_MAINTIMEOUT, L"Give up if Arc's main window has not appeared after this many seconds.");
    Tip(ID_S_HL_MAINPOLL, L"How often to check for Arc's main window while waiting for it.");
    Tip(ID_S_HL_PATCHERTIMEOUT, L"Give up waiting for the game's launcher/patcher to start after this many seconds (Arc is closed either way once this ends).");
    Tip(ID_S_HL_PATCHERPOLL, L"How often to check whether the launcher/patcher has started.");
    Tip(ID_S_CLICKPLAY, L"Show Arc Mode only: once auto-fill submits your username and password, automatically click Arc's own Play button too, instead of clicking it yourself. Hidden Arc Mode always does this.");
    Tip(ID_S_CLICKSTART, L"Show Arc Mode only: once the launcher/patcher shows up, automatically click its Start button so the game client opens on its own. Hidden Arc Mode always does this (its launcher/patcher window is hidden).");
    Tip(ID_S_START_POLL, L"How often to click Start while waiting for the launcher/patcher to finish updating and launch the game. Applies to both Launcher Modes.");
    Tip(ID_S_START_TIMEOUT, L"Give up clicking Start after this many seconds. Applies to both Launcher Modes.");
    Tip(ID_S_PRIV_PATH, L"The game client (elementclient.exe) or the launcher / patcher of the private server. It is started with administrator rights.");
    Tip(ID_S_PATCH, L"Full path to the game's launcher / patcher. The Update Client button at the top of the main window opens it so you can update the game client. Updates are NOT detected automatically - keep the client up to date yourself.");
    Tip(ID_S_PATCHFLAGS, L"Command-line flags passed to the patcher, exactly as typed. The patcher needs arc:1 to start Arc (change it here if that ever changes). Never put your password here.");
    Tip(ID_S_PRIV_PATCHFLAGS, L"Command-line flags passed to the private server's patcher, exactly as typed. Never put your password here.");
    Tip(ID_S_PRIV_PATCH, L"Full path to the private server's launcher / patcher. The Update Client button at the top of the main window opens it while PRIVATE Servers is selected. Updates are NOT detected automatically - keep the client up to date yourself.");
    Tip(ID_S_PRIV_FLAGS, L"Command-line flags, passed exactly as typed. Never put your password here.");
    Tip(ID_S_PRIV_WARN, L"Show a warning every time you switch the main window to Private Servers.");
    Tip(ID_S_PRIV_PROCS, L"The real game client. If you start a launcher or patcher, the manager waits until one of these processes appears.");
    Tip(ID_S_PRIV_WINWAIT, L"Give up if the game client and its window have not appeared after this many seconds. Raise it if the server patches first.");
    Tip(ID_S_PRIV_FIRSTKEY, L"After the game window appears, wait this long before the first key is pressed.");
    Tip(ID_S_PRIV_ENTERS, L"How many times the key below is pressed first, for the message that appears before the login page (0 = none).");
    Tip(ID_S_PRIV_KEY_ENTER, L"Clear the start-up pop-up of the client with the Enter key.");
    Tip(ID_S_PRIV_KEY_ESC, L"Clear the start-up pop-up of the client with the Escape key (some private servers need this).");
    Tip(ID_S_PRIV_PAUSEPOP, L"Pause after the last of those Enter presses, so the login page can appear.");
    Tip(ID_S_PRIV_PAUSESTEP, L"Pause between the other steps (typing the name, Tab, typing the password).");
    Tip(ID_S_PRIV_TABS, L"Tab presses between the username and the password.");
    Tip(ID_S_PRIV_CLEAR, L"Backspaces pressed before typing each box, to remove old text (for example a remembered username). 0 = none.");
    Tip(ID_S_PRIV_ENTERAFTER, L"Press Enter after the password to log in.");
    Tip(ID_S_POP_COUNT, L"Official game: how many times the key below is pressed before the username is typed (that clears any pop-ups before Arc's login page).");
    Tip(ID_S_POP_KEY_ENTER, L"Clear the pop-up with the Enter key.");
    Tip(ID_S_POP_KEY_ESC, L"Clear the pop-up with the Escape key.");
    Tip(ID_S_POP_PAUSE, L"Pause after those key presses, so the login page can appear (only used when the count is above 0).");
    Tip(ID_S_POP_CLEAR, L"Backspaces pressed before typing each box, to remove old text. 0 = none.");
    Tip(ID_S_POP_ENTERAFTER, L"Press Enter after the password to log in (on by default).");
    Tip(ID_S_ARC, L"Full path to Arc.exe. The file must be named Arc.exe. (If it is missing, the manager tries to find it by itself.)");
    Tip(ID_S_FOLDER, L"Open the folder that holds the settings, accounts and log files.");
    Tip(ID_S_W, L"Width of the manager window's inside area, in pixels (1040 or more).");
    Tip(ID_S_H, L"Height of the manager window's inside area, in pixels (420 or more).");
    Tip(ID_S_REMEMBER, L"Save the window size when the program closes, so it opens the same way next time.");
    Tip(ID_S_AUTOFILL, L"Type the username and password into Arc's login window for you.");
    Tip(ID_S_UTABS, L"Tab key presses sent first, to move onto the username box in Arc's login window.");
    Tip(ID_S_FTABS, L"Tab key presses sent between the username and the password.");
    Tip(ID_S_LOGINMS, L"How long Arc's login window must be showing before typing starts (1000 = 1 second).");
    Tip(ID_S_MINWAIT, L"Never type sooner than this after starting Arc (skips update pop-ups).");
    Tip(ID_S_WINTIMEOUT, L"Give up looking for Arc's login window after this many seconds.");
    Tip(ID_S_TIMEOUT, L"Give up waiting for a game client after this many seconds.");
    Tip(ID_S_PENDING, L"After Arc has been closed early, how long to keep watching for its game client.");
    Tip(ID_S_CONFIRM, L"Ask for confirmation before the STOP button force-closes a game client.");
    Tip(ID_S_KILL, L"Force-close any running Arc when the manager starts and before every SIGN IN.");
    Tip(ID_S_RENAME, L"Set the title of each game client window to the Notes text of its row, so the windows are easy to tell apart.");
    Tip(ID_S_RENDUR, L"How long after a game client starts its windows are re-checked every second (the game opens and closes windows while loading). Raise it on a slow computer.");
    Tip(ID_S_STATRESET, L"Messages such as Stopped, Cancelled or Timed out go back to Idle after this many seconds. 0 = never.");
    Tip(ID_S_STORAGE, L"Show a note at the bottom of the window that usernames and passwords are saved as plain text.");
    Tip(ID_S_DEBUG, L"Write a log file (never containing passwords) to %AppData%\\ArcManager\\debug.log.");
    Tip(ID_S_BG, L"Your own picture (png, jpg, bmp or gif). Leave empty to use a background.* file next to the program, or the built-in image.");
    Tip(ID_S_DIM, L"0% = picture as it is, 100% = black. Darker keeps the text easier to read.");
    Tip(ID_S_DEFAULTS, L"Fill in the standard values. Nothing is saved until you press SAVE CONFIGURATION.");
    ShowAdvSub(0);
    ShowSettingsPage(0);
}

static LRESULT CALLBACK SettingsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_setWnd = hwnd;
        g_setLoading = true;   // ignore change notifications while the window is being built
        BuildSettingsWindow();
        g_setLoading = false;
        return 0;
    case WM_HSCROLL:
        if ((HWND)lp == SCtl(ID_S_DIM)) {
            UpdateDimLabel();
            if (!g_setLoading) g_setDirty = true;
        }
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp), note = HIWORD(wp);
        if (id == ID_S_SAVE && note == BN_CLICKED) SettingsSave();
        else if (id == ID_S_CANCEL && note == BN_CLICKED) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        else if (id == ID_S_DEFAULTS && note == BN_CLICKED) {
            Settings d = DefaultSettings();
            SettingsToUi(d);
            g_setDirty = true;
        }
        else if ((id == ID_S_PAGE_BASIC || id == ID_S_PAGE_ADV || id == ID_S_PAGE_PRIV) && note == BN_CLICKED)
            ShowSettingsPage(id == ID_S_PAGE_PRIV ? 2 : (id == ID_S_PAGE_ADV ? 1 : 0));
        else if ((id == ID_S_ADV_SUB_SHARED || id == ID_S_ADV_SUB_HIDDEN || id == ID_S_ADV_SUB_SHOW) && note == BN_CLICKED)
            ShowAdvSub(id == ID_S_ADV_SUB_SHOW ? 2 : (id == ID_S_ADV_SUB_HIDDEN ? 1 : 0));
        else if (id == ID_S_FOLDER && note == BN_CLICKED) ShellExecuteW(hwnd, L"open", g_configDir.c_str(), NULL, NULL, SW_SHOWNORMAL);
        else if (id == ID_S_PRIV_PATHBROWSE && note == BN_CLICKED) BrowseInto(ID_S_PRIV_PATH, L"Programs (*.exe)\0*.exe\0All files\0*.*\0", L"Locate the game client or launcher");
        else if (id == ID_S_PATCHBROWSE && note == BN_CLICKED) BrowseInto(ID_S_PATCH, L"Programs (*.exe)\0*.exe\0All files\0*.*\0", L"Locate the game's launcher / patcher");
        else if (id == ID_S_PRIV_PATCHBROWSE && note == BN_CLICKED) BrowseInto(ID_S_PRIV_PATCH, L"Programs (*.exe)\0*.exe\0All files\0*.*\0", L"Locate the private server's launcher / patcher");
        else if (id == ID_S_ARCBROWSE && note == BN_CLICKED) BrowseInto(ID_S_ARC, L"Arc.exe\0Arc.exe\0All files\0*.*\0", L"Locate Arc.exe");
        else if (id == ID_S_BGBROWSE && note == BN_CLICKED) BrowseInto(ID_S_BG, L"Pictures\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0All files\0*.*\0", L"Choose a background image");
        else if (!g_setLoading && (note == EN_CHANGE || note == BN_CLICKED)) {
            g_setDirty = true;
            SettingsUpdateEnabled();
        }
        return 0;
    }
    case WM_CLOSE:
        if (g_setDirty && MessageBoxW(hwnd, L"Discard your unsaved changes?", L"Configuration", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        EnableWindow(g_hwnd, TRUE);
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_setWnd = NULL;
        g_setTip = NULL;
        SetForegroundWindow(g_hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void OpenSettings() {
    if (g_setWnd) { SetForegroundWindow(g_setWnd); return; }
    DWORD style = WS_CAPTION | WS_SYSMENU, ex = WS_EX_CONTROLPARENT;
    RECT rc = { 0, 0, 640, 602 };
    AdjustWindowRectEx(&rc, style, FALSE, ex);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    RECT mr, wa = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    GetWindowRect(g_hwnd, &mr);
    int x = mr.left + ((mr.right - mr.left) - w) / 2, y = mr.top + ((mr.bottom - mr.top) - h) / 2;
    x = std::max((int)wa.left, std::min(x, (int)wa.right - w));
    y = std::max((int)wa.top, std::min(y, (int)wa.bottom - h));
    HWND wnd = CreateWindowExW(ex, L"ArcManagerSettings", L"Configuration", style, x, y, w, h, g_hwnd, NULL, g_hInst, NULL);
    if (!wnd) return;
    // show the size the window has right now (so typing exactly 1280 x 720 and saving always does what it says)
    Settings v = S;
    int curW = 0, curH = 0;
    if (RestoredClientSize(curW, curH)) { v.windowWidth = curW; v.windowHeight = curH; }
    SettingsToUi(v);
    g_setDirty = false;
    EnableWindow(g_hwnd, FALSE);   // the settings window is modal: the main window waits until it is closed
    ShowWindow(wnd, SW_SHOW);
    UpdateWindow(wnd);
    SetFocus(SCtl(ID_S_ARC));
}

// ------------------------------------------------------------------ log viewer (the paper button next to the gear)
enum { ID_L_TEXT = 3000, ID_L_CUR, ID_L_PREV, ID_L_AUTO, ID_L_COPY, ID_L_REFRESH, ID_L_FOLDER, ID_L_CLOSE };
static HWND g_logWnd = NULL;
static HFONT g_fontMono = NULL;
static std::wstring g_logShown;   // the text currently displayed

static HWND LCtl(int id) { return GetDlgItem(g_logWnd, id); }
static bool LogViewingPrevious() { return SendMessageW(LCtl(ID_L_PREV), BM_GETCHECK, 0, 0) == BST_CHECKED; }

static std::wstring ReadLogText(bool previous) {
    std::string raw;
    if (!ReadWholeFile(previous ? g_prevLogPath : g_logPath, raw) || raw.empty())
        return previous ? L"(There is no log from a previous run.)" : L"(The log is empty. Turn on \"Debug / Logs\" in the settings window to record one.)";
    std::wstring text = FromUtf8(raw.data(), (int)raw.size());
    if (!previous && !S.debugLog) text = L"(Logging is turned off - see \"Debug / Logs\" in the settings window. This is the last saved log.)\r\n\r\n" + text;
    return text;
}
static void LogRefresh(bool force) {
    if (!g_logWnd) return;
    bool prev = LogViewingPrevious();
    std::wstring text = ReadLogText(prev);
    if (!force && text == g_logShown) return;
    g_logShown = text;
    HWND ed = LCtl(ID_L_TEXT);
    SetWindowTextW(ed, text.c_str());
    if (!prev) {   // the current run: follow the end of the log
        SendMessageW(ed, EM_SETSEL, (WPARAM)text.size(), (LPARAM)text.size());
        SendMessageW(ed, EM_SCROLLCARET, 0, 0);
    }
}
static std::wstring KV(const wchar_t* k, int v) { return std::wstring(k) + L"=" + std::to_wstring((long long)v) + L"  "; }
// what gets copied: a short, private (no paths, usernames or passwords) description of the setup + the log
static std::wstring BuildLogReport() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t ts[64];
    wsprintfW(ts, L"%04d-%02d-%02d %02d:%02d:%02d", (int)t.wYear, (int)t.wMonth, (int)t.wDay, (int)t.wHour, (int)t.wMinute, (int)t.wSecond);
    OSVERSIONINFOW vi;
    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    GetVersionExW(&vi);
    std::wstring r = L"ArcManager (C++) " + std::wstring(kAppVersion) + L" log report - " + std::wstring(ts) + L"\r\n";
    r += L"Windows " + std::to_wstring((long long)vi.dwMajorVersion) + L"." + std::to_wstring((long long)vi.dwMinorVersion) +
         L" build " + std::to_wstring((long long)vi.dwBuildNumber) + L"\r\n";
    r += std::wstring(L"Mode: ") + (S.privateMode ? L"Private Servers" : L"Official Servers (Arc)") + L"\r\n";
    r += std::wstring(L"Arc.exe found: ") + (FileExists(S.arcPath) ? L"yes" : L"no") + L"\r\n";
    r += L"Settings: ";
    r += KV(L"AutoFill", S.autoFill) + KV(L"UsernameFocusTabs", S.usernameFocusTabs) + KV(L"FieldSeparatorTabs", S.fieldSeparatorTabs) +
         KV(L"LoginDelayMs", S.loginDelayMs) + KV(L"MinWaitSeconds", S.minWaitSeconds) + KV(L"WindowTimeoutSeconds", S.windowTimeoutSeconds);
    r += KV(L"TimeoutSeconds", S.timeoutSeconds) +
         KV(L"PendingTimeoutSeconds", S.pendingTimeoutSeconds) + KV(L"KillArcOnStart", S.killArcOnStart) + KV(L"RenameGameWindows", S.renameWindows) +
         KV(L"RenameDurationSeconds", S.renameDurationSeconds) + KV(L"StatusResetSeconds", S.statusResetSeconds);
    r += L"\r\n(showing: " + std::wstring(LogViewingPrevious() ? L"previous run" : L"current run") + L")\r\n";
    r += L"----------------------------------------\r\n";
    r += g_logShown;
    return r;
}

static void LogLayout() {
    RECT rc;
    GetClientRect(g_logWnd, &rc);
    int w = rc.right, h = rc.bottom;
    SetWindowPos(LCtl(ID_L_TEXT), NULL, 12, 44, std::max(100, w - 24), std::max(60, h - 44 - 52), SWP_NOZORDER);
    int y = h - 40;
    SetWindowPos(LCtl(ID_L_COPY), NULL, 12, y, 210, 28, SWP_NOZORDER);
    SetWindowPos(LCtl(ID_L_REFRESH), NULL, 230, y, 90, 28, SWP_NOZORDER);
    SetWindowPos(LCtl(ID_L_FOLDER), NULL, 328, y, 150, 28, SWP_NOZORDER);
    SetWindowPos(LCtl(ID_L_CLOSE), NULL, w - 12 - 90, y, 90, 28, SWP_NOZORDER);
}
static HWND LMake(const wchar_t* cls, const wchar_t* text, DWORD style, DWORD ex, int id) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_logWnd, (HMENU)(INT_PTR)id, g_hInst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}
static LRESULT CALLBACK LogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_logWnd = hwnd;
        if (!g_fontMono) g_fontMono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                                  DEFAULT_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
        HWND cur = LMake(L"BUTTON", L"This run", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 0, ID_L_CUR);
        HWND prev = LMake(L"BUTTON", L"Previous run", BS_AUTORADIOBUTTON, 0, ID_L_PREV);
        HWND aut = LMake(L"BUTTON", L"Update live", BS_AUTOCHECKBOX | WS_GROUP | WS_TABSTOP, 0, ID_L_AUTO);
        SetWindowPos(cur, NULL, 12, 12, 90, 22, SWP_NOZORDER);
        SetWindowPos(prev, NULL, 106, 12, 120, 22, SWP_NOZORDER);
        SetWindowPos(aut, NULL, 240, 12, 140, 22, SWP_NOZORDER);
        SendMessageW(cur, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(aut, BM_SETCHECK, BST_CHECKED, 0);
        HWND ed = LMake(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, ID_L_TEXT);
        SendMessageW(ed, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
        SendMessageW(ed, EM_LIMITTEXT, 0x7FFFFFFE, 0);
        LMake(L"BUTTON", L"COPY LOG TO CLIPBOARD", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, ID_L_COPY);
        LMake(L"BUTTON", L"REFRESH", BS_PUSHBUTTON | WS_TABSTOP, 0, ID_L_REFRESH);
        LMake(L"BUTTON", L"OPEN LOG FOLDER", BS_PUSHBUTTON | WS_TABSTOP, 0, ID_L_FOLDER);
        LMake(L"BUTTON", L"CLOSE", BS_PUSHBUTTON | WS_TABSTOP, 0, ID_L_CLOSE);
        LogLayout();
        return 0;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) LogLayout();
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        RECT r = { 0, 0, 560, 300 };
        AdjustWindowRectEx(&r, (DWORD)GetWindowLongW(hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongW(hwnd, GWL_EXSTYLE));
        mm->ptMinTrackSize.x = r.right - r.left;
        mm->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_TIMER:
        if (wp == 1) {   // live update
            if (SendMessageW(LCtl(ID_L_AUTO), BM_GETCHECK, 0, 0) == BST_CHECKED && !LogViewingPrevious()) LogRefresh(false);
        } else if (wp == 2) {   // put the button text back after "COPIED!"
            KillTimer(hwnd, 2);
            SetWindowTextW(LCtl(ID_L_COPY), L"COPY LOG TO CLIPBOARD");
        }
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp), note = HIWORD(wp);
        if (note != BN_CLICKED) return 0;
        if (id == ID_L_CUR || id == ID_L_PREV || id == ID_L_REFRESH) LogRefresh(true);
        else if (id == ID_L_COPY) {
            LogRefresh(false);
            SetClipboardText(BuildLogReport());
            SetWindowTextW(LCtl(ID_L_COPY), L"COPIED!");
            SetTimer(hwnd, 2, 1500, NULL);
        } else if (id == ID_L_FOLDER) ShellExecuteW(hwnd, L"open", g_configDir.c_str(), NULL, NULL, SW_SHOWNORMAL);
        else if (id == ID_L_CLOSE) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        KillTimer(hwnd, 2);
        g_logWnd = NULL;
        if (g_hwnd && IsWindow(g_hwnd) && IsWindowEnabled(g_hwnd)) SetForegroundWindow(g_hwnd);   // do not let the manager fall behind other windows
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static void OpenLogViewer() {
    if (g_logWnd) {
        if (IsIconic(g_logWnd)) ShowWindow(g_logWnd, SW_RESTORE);
        SetForegroundWindow(g_logWnd);
        return;
    }
    DWORD style = WS_OVERLAPPEDWINDOW, ex = WS_EX_CONTROLPARENT;
    RECT rc = { 0, 0, 760, 520 };
    AdjustWindowRectEx(&rc, style, FALSE, ex);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    RECT mr, wa = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    GetWindowRect(g_hwnd, &mr);
    int x = mr.left + ((mr.right - mr.left) - w) / 2, y = mr.top + ((mr.bottom - mr.top) - h) / 2;
    x = std::max((int)wa.left, std::min(x, (int)wa.right - w));
    y = std::max((int)wa.top, std::min(y, (int)wa.bottom - h));
    HWND wnd = CreateWindowExW(ex, L"ArcManagerLog", L"Log", style, x, y, w, h, g_hwnd, NULL, g_hInst, NULL);
    if (!wnd) return;
    ShowWindow(wnd, SW_SHOW);
    UpdateWindow(wnd);
    LogRefresh(true);
    SetTimer(wnd, 1, 1000, NULL);
}

// ------------------------------------------------------------------ built-in help (F1): the README is compiled into the program
// README.md is included as a resource (IDR_README, see ArcManager.rc) and shown with the small built-in Markdown viewer (mdview/), so the .exe alone is enough.
static bool BuiltInReadme(const char** data, size_t* len) {
    HRSRC res = FindResourceW(NULL, MAKEINTRESOURCEW(IDR_README), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    HGLOBAL loaded = res ? LoadResource(NULL, res) : NULL;
    const char* d = loaded ? (const char*)LockResource(loaded) : NULL;
    DWORD size = res ? SizeofResource(NULL, res) : 0;
    if (!d || size == 0) return false;
    if (size >= 3 && (unsigned char)d[0] == 0xEF && (unsigned char)d[1] == 0xBB && (unsigned char)d[2] == 0xBF) { d += 3; size -= 3; }
    *data = d; *len = size;
    return true;
}
enum { ID_H_TEXT = 3100, ID_H_CLOSE };
static HWND g_helpWnd = NULL;
static void HelpLayout() {
    RECT rc;
    GetClientRect(g_helpWnd, &rc);
    SetWindowPos(GetDlgItem(g_helpWnd, ID_H_TEXT), NULL, 8, 8, rc.right - 16, std::max(40, (int)rc.bottom - 16 - 36), SWP_NOZORDER);
    SetWindowPos(GetDlgItem(g_helpWnd, ID_H_CLOSE), NULL, rc.right - 8 - 100, rc.bottom - 8 - 28, 100, 28, SWP_NOZORDER);
}
static LRESULT CALLBACK HelpProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_helpWnd = hwnd;
        HWND ed = CreateWindowExW(WS_EX_CLIENTEDGE, MDVIEW_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP,
                                  0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)ID_H_TEXT, g_hInst, NULL);
        const char* md = NULL; size_t mdLen = 0;
        if (BuiltInReadme(&md, &mdLen)) MdViewSetMarkdown(ed, md, mdLen);
        else { static const char missing[] = "The built-in help is missing from this program."; MdViewSetMarkdown(ed, missing, sizeof(missing) - 1); }
        HWND cl = CreateWindowExW(0, L"BUTTON", L"CLOSE", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)ID_H_CLOSE, g_hInst, NULL);
        SendMessageW(cl, WM_SETFONT, (WPARAM)g_font, TRUE);
        HelpLayout();
        return 0;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) HelpLayout();
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        RECT r = { 0, 0, 480, 300 };
        AdjustWindowRectEx(&r, (DWORD)GetWindowLongW(hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongW(hwnd, GWL_EXSTYLE));
        mm->ptMinTrackSize.x = r.right - r.left;
        mm->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_SETFOCUS:
        SetFocus(GetDlgItem(hwnd, ID_H_TEXT));
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == ID_H_CLOSE && HIWORD(wp) == BN_CLICKED) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_helpWnd = NULL;
        if (g_setWnd && IsWindow(g_setWnd)) SetForegroundWindow(g_setWnd);
        else if (g_hwnd && IsWindow(g_hwnd) && IsWindowEnabled(g_hwnd)) SetForegroundWindow(g_hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static void OpenHelp() {
    if (g_helpWnd) {
        if (IsIconic(g_helpWnd)) ShowWindow(g_helpWnd, SW_RESTORE);
        SetForegroundWindow(g_helpWnd);
        return;
    }
    DWORD style = WS_OVERLAPPEDWINDOW, ex = WS_EX_CONTROLPARENT;
    // the help opens with exactly the size and position of the main window (so the whole README width is visible)
    RECT mr;
    if (IsIconic(g_hwnd)) { WINDOWPLACEMENT wpl; ZeroMemory(&wpl, sizeof(wpl)); wpl.length = sizeof(wpl); GetWindowPlacement(g_hwnd, &wpl); mr = wpl.rcNormalPosition; }
    else GetWindowRect(g_hwnd, &mr);
    int x = mr.left, y = mr.top, w = mr.right - mr.left, h = mr.bottom - mr.top;
    HWND wnd = CreateWindowExW(ex, L"ArcManagerHelp", L"ArcManager - Help (README)", style, x, y, w, h, g_hwnd, NULL, g_hInst, NULL);
    if (!wnd) return;
    ShowWindow(wnd, SW_SHOW);
    UpdateWindow(wnd);
}

// ---- deleting accounts: CLICK = ask first, SHIFT+CLICK = no question, CONTROL+CLICK = select, ALT+D = delete the selected ones
static int SelectedCount() {
    int n = 0;
    for (size_t i = 0; i < g_rows.size(); i++) if (g_rows[i].selected) n++;
    return n;
}
static void UpdateSelectionHint() {
    if (!g_lblBlank) return;
    int n = SelectedCount();
    std::wstring t;
    if (n > 0) t = std::to_wstring((long long)n) + L" selected - ALT+D to delete";   // (Esc clears the selection)
    SetWindowTextW(g_lblBlank, t.c_str());
    InvalidateRect(g_lblBlank, NULL, FALSE);
}
static void ClearSelection() {
    for (size_t i = 0; i < g_rows.size(); i++) if (g_rows[i].selected) { g_rows[i].selected = false; InvalidateRect(g_rows[i].del, NULL, FALSE); }
    UpdateSelectionHint();
}
static bool RowBusy(int i) { return g_rows[i].gamePid != 0 || g_rows[i].pending; }
// ALT+A: select every row that can be deleted (the same marking CONTROL+CLICK does), then ALT+D deletes them (after asking)
static void SelectAllRows() {
    if (g_active.row >= 0) return;   // rows cannot be deleted while a sign-in runs
    for (size_t i = 0; i < g_rows.size(); i++) {
        if (RowBusy((int)i) || g_rows[i].selected) continue;
        g_rows[i].selected = true;
        InvalidateRect(g_rows[i].del, NULL, FALSE);
    }
    UpdateSelectionHint();
}
// a game client is running / a sign-in is in progress: those rows (and, while a sign-in runs, all rows) cannot be deleted
static void UpdateDeleteButtons() {
    for (size_t i = 0; i < g_rows.size(); i++) {
        bool ok = g_active.row < 0 && !RowBusy((int)i);
        if ((IsWindowEnabled(g_rows[i].del) != FALSE) != ok) {
            EnableWindow(g_rows[i].del, ok);
            if (!ok && g_rows[i].selected) g_rows[i].selected = false;
            InvalidateRect(g_rows[i].del, NULL, FALSE);
        }
        bool gripOk = g_active.row < 0 && g_rows.size() > 1;   // moving rows is only blocked while a sign-in runs (or when there is just one row)
        if ((IsWindowEnabled(g_rows[i].grip) != FALSE) != gripOk) { EnableWindow(g_rows[i].grip, gripOk); InvalidateRect(g_rows[i].grip, NULL, FALSE); }
    }
    UpdateSelectionHint();
}
// the control ids contain the row number: renumber them after rows were removed or moved
static void RenumberRow(int k) {
    Row& r = g_rows[k];
    SetWindowLongPtrW(r.user, GWLP_ID, RowId(k, K_USER));
    SetWindowLongPtrW(r.pass, GWLP_ID, RowId(k, K_PASS));
    SetWindowLongPtrW(r.notes, GWLP_ID, RowId(k, K_NOTES));
    SetWindowLongPtrW(r.sign, GWLP_ID, RowId(k, K_SIGN));
    SetWindowLongPtrW(r.stop, GWLP_ID, RowId(k, K_STOP));
    SetWindowLongPtrW(r.status, GWLP_ID, RowId(k, K_STATUS));
    SetWindowLongPtrW(r.del, GWLP_ID, RowId(k, K_DEL));
    SetWindowLongPtrW(r.grip, GWLP_ID, RowId(k, K_GRIP));
}
static void RemoveRow(int i) {
    Row& r = g_rows[i];
    DelTip(g_tipMain, g_hwnd, r.del);
    if (g_hotDel == r.del) g_hotDel = NULL;
    DestroyWindow(r.user);
    DestroyWindow(r.pass);
    DestroyWindow(r.notes);
    DestroyWindow(r.sign);
    DestroyWindow(r.stop);
    DestroyWindow(r.status);
    DestroyWindow(r.del);
    DelTip(g_tipMain, g_hwnd, r.grip);
    if (g_hotDel == r.grip) g_hotDel = NULL;
    DestroyWindow(r.grip);
    g_rows.erase(g_rows.begin() + i);
    for (size_t k = (size_t)i; k < g_rows.size(); k++) RenumberRow((int)k);
}
static void AfterDelete() {
    if (g_rows.empty()) { Account a; AddRow(a); }   // there is always at least one row
    RelayoutRows();
    SaveAccounts();   // saved right away (accounts.txt.bak keeps the version from before)
    SaveSession();
    UpdateDeleteButtons();
}
static std::wstring RowLabel(int i) {
    std::wstring u = Trim(GetText(g_rows[i].user)), n = Trim(GetText(g_rows[i].notes));
    if (u.empty()) u = L"(no username)";
    return n.empty() ? u : u + L"  (" + n + L")";
}
// moves a row from place 'from' to place 'to' (any distance); the whole row (texts, running client, status) moves with it
static void MoveRowTo(int from, int to) {
    int n = (int)g_rows.size();
    if (from < 0 || to < 0 || from >= n || to >= n || from == to) return;
    if (g_active.row >= 0) { Msg(L"A sign-in is in progress. Wait for it to finish, or cancel it first.", L"Cannot move now"); return; }
    Row moved = g_rows[from];
    g_rows.erase(g_rows.begin() + from);
    g_rows.insert(g_rows.begin() + to, moved);
    for (int k = std::min(from, to); k <= std::max(from, to); k++) RenumberRow(k);
    RelayoutRows();
    for (size_t k = 0; k < g_rows.size(); k++) {   // keep the Tab order the same as the order on screen
        HWND order[5] = { g_rows[k].user, g_rows[k].pass, g_rows[k].notes, g_rows[k].sign, g_rows[k].stop };
        for (int q = 0; q < 5; q++) SetWindowPos(order[q], HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    SaveAccounts();   // the new order is saved right away
    SaveSession();
    UpdateDeleteButtons();
    EnsureRowVisible(to);
}
// moves a row one place up (dir = -1) or down (dir = +1), used by ALT+UP / ALT+DOWN
static void MoveRow(int i, int dir) { MoveRowTo(i, i + dir); }
static void DeleteClick(int i) {
    if (i < 0 || i >= (int)g_rows.size()) return;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0, ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (g_active.row >= 0 || RowBusy(i)) { Msg(L"This account is busy (a sign-in is in progress or its game client is running).", L"Cannot delete now"); return; }
    if (ctrl) {   // select / unselect
        g_rows[i].selected = !g_rows[i].selected;
        InvalidateRect(g_rows[i].del, NULL, FALSE);
        UpdateSelectionHint();
        return;
    }
    bool empty = GetText(g_rows[i].user).empty() && GetText(g_rows[i].pass).empty() && GetText(g_rows[i].notes).empty();
    if (!shift && !empty) {
        std::wstring q = L"Delete this account?\n\n" + RowLabel(i) + L"\n\nIt is removed from the list.";
        if (MessageBoxW(g_hwnd, q.c_str(), L"Delete account", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    }
    Log(L"account deleted (row " + std::to_wstring((long long)(i + 1)) + L")");
    RemoveRow(i);
    AfterDelete();
}
static void DeleteSelected() {
    int n = SelectedCount();
    if (n == 0) return;
    if (g_active.row >= 0) { Msg(L"A sign-in is in progress. Wait for it to finish, or cancel it first.", L"Cannot delete now"); return; }
    std::wstring list;
    int shown = 0;
    for (size_t i = 0; i < g_rows.size(); i++)
        if (g_rows[i].selected && !RowBusy((int)i)) { if (shown < 8) list += L"\n" + RowLabel((int)i); shown++; }
    if (shown == 0) { ClearSelection(); return; }
    if (shown > 8) list += L"\n... and " + std::to_wstring((long long)(shown - 8)) + L" more";
    std::wstring q = L"Delete the " + std::to_wstring((long long)shown) + (shown == 1 ? L" selected account?\n" : L" selected accounts?\n") + list + L"\n\nThey are removed from the list.";
    if (MessageBoxW(g_hwnd, q.c_str(), L"Delete accounts", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    for (int i = (int)g_rows.size() - 1; i >= 0; i--)   // from the bottom up, so the numbers stay valid
        if (g_rows[i].selected && !RowBusy(i)) { Log(L"account deleted (row " + std::to_wstring((long long)(i + 1)) + L")"); RemoveRow(i); }
    ClearSelection();
    AfterDelete();
}

// ---- switching between the official game (Arc) and private servers: each mode has its own account list
static void UpdateModeUi() {
    SetWindowTextW(g_hwnd, S.privateMode ? L"PWI Account Manager - Private Servers" : L"PWI Account Manager - Official Servers");
    if (g_btnMode) InvalidateRect(g_btnMode, NULL, FALSE);
}
static void ClearRows() {
    for (size_t i = 0; i < g_rows.size(); i++) {
        DestroyWindow(g_rows[i].user);
        DestroyWindow(g_rows[i].pass);
        DestroyWindow(g_rows[i].notes);
        DestroyWindow(g_rows[i].sign);
        DestroyWindow(g_rows[i].stop);
        DestroyWindow(g_rows[i].status);
        DelTip(g_tipMain, g_hwnd, g_rows[i].del);
        DelTip(g_tipMain, g_hwnd, g_rows[i].grip);
        DestroyWindow(g_rows[i].del);
        DestroyWindow(g_rows[i].grip);
    }
    g_hotDel = NULL;
    g_rows.clear();
    UpdateSelectionHint();
}
static void SetPrivateMode(bool on) {
    if (on == S.privateMode) return;
    bool busy = g_active.row >= 0;
    for (size_t i = 0; i < g_rows.size(); i++) if (g_rows[i].pending) busy = true;
    if (busy) { Msg(L"A sign-in is still in progress. Finish or cancel it first, then switch.", L"Busy"); return; }
    if (on && S.privShowWarning) {   // shown every time (it can be turned off on the Private Servers page); never at start-up
        if (MessageBoxW(g_hwnd,
                L"Private Servers mode\n\n"
                L"In this mode the manager starts the program YOU choose (gear icon > Private Servers) with administrator rights "
                L"and types your saved username and password into it. Arc is not used.\n\n"
                L"Private servers are run by other people: use passwords here that you do not use anywhere else. "
                L"This mode has its own account list.\n\n"
                L"(You can turn this warning off on the Private Servers page of the settings.)\n\nSwitch to private servers mode?",
                L"Private Servers", MB_OKCANCEL | MB_ICONWARNING) != IDOK) return;
    }
    SaveAccounts();   // the list of the mode we are leaving
    SaveSession();
    S.privateMode = on;
    WritePrivateProfileStringW(L"Settings", L"PrivateMode", on ? L"1" : L"0", g_iniPath.c_str());
    ApplyModePaths();
    g_lastSession.clear();
    LockWindowUpdate(g_hwnd);   // no drawing while the rows are replaced: it flickered on long lists
    ClearRows();
    std::vector<Account> accs = LoadAccounts();
    for (size_t k = 0; k < accs.size(); k++) AddRow(accs[k]);
    RelayoutRows();
    AdoptSession();   // game clients of this mode that are still running
    LockWindowUpdate(NULL);
    RedrawWindow(g_hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);   // everything is painted once
    UpdateModeUi();
    Log(std::wstring(L"mode switched to ") + (on ? L"Private Servers" : L"Official Servers"));
}

// game clients of the OTHER server mode (the list that is not shown) that are still running, counted from that mode's session file
static int OtherModeRunning() {
    std::string raw;
    if (!ReadWholeFile(g_configDir + (S.privateMode ? L"\\session.txt" : L"\\session-private.txt"), raw)) return 0;
    std::wstring text = FromUtf8(raw.data(), (int)raw.size());
    std::vector<Proc> snap = Snapshot();
    PidList pids = S.privateMode ? PidsByName(snap, L"elementclient.exe", L"elementclient_64.exe") : PidsByNameList(snap, S.privProcNames);
    int n = 0;
    size_t start = 0;
    while (start < text.size()) {
        size_t nl = text.find(L'\n', start);
        std::wstring line = text.substr(start, (nl == std::wstring::npos) ? std::wstring::npos : nl - start);
        start = (nl == std::wstring::npos) ? text.size() : nl + 1;
        size_t t1 = line.find(L'\t');
        size_t t2 = (t1 == std::wstring::npos) ? t1 : line.find(L'\t', t1 + 1);
        if (t2 == std::wstring::npos) continue;
        DWORD pid = (DWORD)_wcstoui64(line.substr(t1 + 1, t2 - t1 - 1).c_str(), NULL, 10);
        unsigned long long saved = _wcstoui64(line.substr(t2 + 1).c_str(), NULL, 10), actual = 0;
        if (pid && Has(pids, pid) && ProcessStartTime(pid, actual) && actual == saved) n++;
    }
    return n;
}

// ---- import / export of the accounts list (a text file in the same format as accounts.txt)
static void ImportAccounts() {
    wchar_t file[MAX_PATH * 2] = L"";
    OPENFILENAMEW o;
    ZeroMemory(&o, sizeof(o));
    o.lStructSize = sizeof(o);
    o.hwndOwner = g_hwnd;
    o.lpstrFilter = L"Account lists (*.txt)\0*.txt\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = MAX_PATH * 2;
    o.lpstrTitle = L"Import accounts";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    std::string raw;
    if (!ReadWholeFile(file, raw)) { Msg(L"The file could not be read.", L"Import accounts"); return; }
    std::vector<Account> in = ParseAccounts(raw);
    int added = 0, skipped = 0;
    for (size_t k = 0; k < in.size(); k++) {
        std::wstring u = Trim(in[k].user);
        if (u.empty()) continue;
        bool dup = false;
        for (size_t i = 0; i < g_rows.size(); i++)
            if (_wcsicmp(Trim(GetText(g_rows[i].user)).c_str(), u.c_str()) == 0) { dup = true; break; }
        if (dup) { skipped++; continue; }   // accounts that are already in the list are never overwritten
        in[k].user = u;
        int blank = -1;   // an empty row is filled instead of adding a new one
        for (size_t i = 0; i < g_rows.size() && blank < 0; i++)
            if (GetText(g_rows[i].user).empty() && GetText(g_rows[i].pass).empty() && GetText(g_rows[i].notes).empty()) blank = (int)i;
        if (blank >= 0) {
            SetWindowTextW(g_rows[blank].user, in[k].user.c_str());
            SetWindowTextW(g_rows[blank].pass, in[k].pass.c_str());
            SetWindowTextW(g_rows[blank].notes, in[k].notes.c_str());
        } else AddRow(in[k]);
        added++;
    }
    RelayoutRows();
    SaveAccounts();
    std::wstring m;
    if (added == 0 && skipped == 0) m = L"No accounts were found in that file.";
    else {
        m = L"Imported " + std::to_wstring((long long)added) + (added == 1 ? L" account." : L" accounts.");
        if (skipped > 0) m += L"\n" + std::to_wstring((long long)skipped) + (skipped == 1 ? L" account was" : L" accounts were") + L" already in the list (same username) and skipped.";
    }
    Msg(m.c_str(), L"Import accounts");
}
static void ExportAccounts() {
    int count = 0;
    std::wstring all = BuildAccountsText(&count);
    if (count == 0) { Msg(L"There are no accounts to export.", L"Export accounts"); return; }
    if (MessageBoxW(g_hwnd, L"The exported file contains your usernames and PASSWORDS as plain text.\n\nKeep it somewhere safe and delete it when you no longer need it.",
                    L"Export accounts", MB_OKCANCEL | MB_ICONWARNING) != IDOK) return;
    wchar_t file[MAX_PATH * 2] = L"ArcManager-accounts.txt";
    OPENFILENAMEW o;
    ZeroMemory(&o, sizeof(o));
    o.lStructSize = sizeof(o);
    o.hwndOwner = g_hwnd;
    o.lpstrFilter = L"Account lists (*.txt)\0*.txt\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = MAX_PATH * 2;
    o.lpstrTitle = L"Export accounts";
    o.lpstrDefExt = L"txt";
    o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&o)) return;
    if (!WriteWholeFile(file, ToUtf8(all))) { Msg(L"The file could not be written.", L"Export accounts"); return; }
    std::wstring m = L"Exported " + std::to_wstring((long long)count) + (count == 1 ? L" account to:\n" : L" accounts to:\n") + file;
    Msg(m.c_str(), L"Export accounts");
}

// ---- the Update Client button: opens the game's launcher / patcher (visible, never hidden) so the person can update the
// game client by hand. Works without signing in. Updates are never detected automatically.
static bool SignInBusy() {
    if (g_active.row >= 0) return true;
    for (size_t i = 0; i < g_rows.size(); i++) if (g_rows[i].pending) return true;
    return false;
}
// greyed out while a sign-in is in progress: a patcher started now could be mistaken for the sign-in's own launcher/patcher
static void RefreshUpdateButton() {
    if (!g_btnUpdate) return;
    bool ok = !SignInBusy();
    if ((IsWindowEnabled(g_btnUpdate) != FALSE) != ok) { EnableWindow(g_btnUpdate, ok); InvalidateRect(g_btnUpdate, NULL, FALSE); }
    if (g_btnStopAll) {   // STOP ALL is available while at least one game client (of either list) is running
        bool any = !AllGamePids(Snapshot()).empty();
        if ((IsWindowEnabled(g_btnStopAll) != FALSE) != any) { EnableWindow(g_btnStopAll, any); InvalidateRect(g_btnStopAll, NULL, FALSE); }
    }
}
// Update Client: a small modal question with two buttons (a plain message box cannot have these captions)
static bool g_askDone = false;
static int g_askResult = 0;
static LRESULT CALLBACK AskProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) { g_askResult = (LOWORD(wp) == IDOK) ? 1 : 0; g_askDone = true; return 0; }
        break;
    case WM_CLOSE: g_askResult = 0; g_askDone = true; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
// returns true for the first button (OK), false for the second one (Cancel, also Esc / the X button)
static bool AskTwoButtons(const wchar_t* title, const std::wstring& text, const wchar_t* okText, const wchar_t* cancelText) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = AskProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"ArcManagerAsk";
        RegisterClassExW(&wc);
        registered = true;
    }
    const int cw = 520, ch = 170;
    RECT wr = { 0, 0, cw, ch };
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU, ex = WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
    AdjustWindowRectEx(&wr, style, FALSE, ex);
    int w = wr.right - wr.left, h = wr.bottom - wr.top;
    RECT mr;
    GetWindowRect(g_hwnd, &mr);
    int x = mr.left + ((mr.right - mr.left) - w) / 2, y = mr.top + ((mr.bottom - mr.top) - h) / 3;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    HWND dlg = CreateWindowExW(ex, L"ArcManagerAsk", title, style, x, y, w, h, g_hwnd, NULL, g_hInst, NULL);
    if (!dlg) return false;
    HWND st = CreateWindowExW(0, L"STATIC", text.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT, 20, 18, cw - 40, 90, dlg, NULL, g_hInst, NULL);
    HWND bo = CreateWindowExW(0, L"BUTTON", okText, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 20, 122, 300, 32, dlg, (HMENU)(INT_PTR)IDOK, g_hInst, NULL);
    HWND bc = CreateWindowExW(0, L"BUTTON", cancelText, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 332, 122, cw - 20 - 332, 32, dlg, (HMENU)(INT_PTR)IDCANCEL, g_hInst, NULL);
    SendMessageW(st, WM_SETFONT, (WPARAM)g_font, TRUE);
    SendMessageW(bo, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
    SendMessageW(bc, WM_SETFONT, (WPARAM)g_font, TRUE);
    g_askDone = false;
    g_askResult = 0;
    EnableWindow(g_hwnd, FALSE);
    ShowWindow(dlg, SW_SHOW);
    SetForegroundWindow(dlg);
    SetFocus(bc);   // the safe choice is the default one
    MSG m;
    while (!g_askDone) {
        BOOL got = GetMessageW(&m, NULL, 0, 0);
        if (got == 0) { PostQuitMessage((int)m.wParam); break; }   // the program is closing: pass that on
        if (got < 0) break;
        if (!IsDialogMessageW(dlg, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    EnableWindow(g_hwnd, TRUE);
    DestroyWindow(dlg);
    SetForegroundWindow(g_hwnd);
    return g_askResult == 1;
}
// STOP ALL: force closes every game client of both lists (OFFICIAL and PRIVATE), however they were started
static void StopAllClients() {
    PidList all = AllGamePids(Snapshot());
    if (all.empty()) return;
    if (S.confirmStop) {
        std::wstring q = L"Force close ALL " + std::to_wstring((long long)all.size()) + L" running game client(s)?\n\nThis ends them immediately. Anything unsaved in the game is lost.";
        if (MessageBoxW(g_hwnd, q.c_str(), L"Stop all clients", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    int closed = 0;
    for (size_t k = 0; k < all.size(); k++) if (KillPid(all[k])) closed++;
    Log(L"STOP ALL button: closed " + std::to_wstring((long long)closed) + L" of " + std::to_wstring((long long)all.size()) + L" game client(s)");
    if (closed < (int)all.size()) Msg(L"Some game clients could not be closed. Close them yourself (Task Manager).", L"Stop all clients");
}
static void UpdateClient() {
    if (SignInBusy()) { Msg(L"A sign-in is in progress. Wait for it to finish, or cancel it first.", L"Update Client"); return; }
    const std::wstring& path = S.privateMode ? S.privPatcherPath : S.patcherPath;
    if (path.empty() || !FileExists(path)) {
        std::wstring m = path.empty() ? L"The Patcher Location is not set yet.\n\n" : (L"The patcher was not found at:\n" + path + L"\n\n");
        m += S.privateMode ? L"Set it with the gear icon > Private Servers > Patcher location."
                           : L"Set it with the gear icon > Basic > Patcher Location.";
        Msg(m.c_str(), L"Update Client");
        return;
    }
    {   // open game clients would block the patcher from writing its files: ask, then close them (nothing is asked when none is running)
        PidList running = AllGamePids(Snapshot());
        if (!running.empty()) {
            std::wstring q = L"Open game client(s) detected, must be closed to continue with the update...\n\n"
                             L"Running now: " + std::to_wstring((long long)running.size()) + L" game client(s).\n"
                             L"Closing is immediate (the same as STOP); anything not saved in the game is lost.";
            if (!AskTwoButtons(L"Update Client", q, L"FORCE CLOSE ALL CLIENTS && UPDATE", L"CANCEL UPDATE")) {
                Log(L"Update Client: cancelled (" + std::to_wstring((long long)running.size()) + L" game client(s) running)");
                return;
            }
            Log(L"Update Client: closing " + std::to_wstring((long long)running.size()) + L" game client(s) first");
            for (size_t k = 0; k < running.size(); k++) KillPid(running[k]);
            for (int wait = 0; wait < 25 && !AllGamePids(Snapshot()).empty(); wait++) Sleep(200);   // up to 5 seconds until they are really gone
            if (!AllGamePids(Snapshot()).empty()) {
                Msg(L"A game client could not be closed, so the update was not started.\n\nClose it yourself and try again.", L"Update Client");
                return;
            }
        }
    }
    std::wstring cmd = L"\"" + path + L"\"";
    const std::wstring& flags = S.privateMode ? S.privPatcherFlags : S.patcherFlags;
    if (!flags.empty()) cmd += L" " + flags;   // the flags are passed exactly as typed (arc:1 makes the patcher start Arc)
    size_t cut = path.find_last_of(L"\\/");   // the patcher starts in its own folder
    std::wstring dir = (cut == std::wstring::npos) ? L"." : path.substr(0, cut);
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessW(NULL, &buf[0], NULL, NULL, FALSE, 0, NULL, dir.c_str(), &si, &pi)) {
        std::wstring m = L"The patcher could not be started (error " + std::to_wstring((long long)GetLastError()) + L").\n\nCheck the Patcher Location in the settings.";
        Msg(m.c_str(), L"Update Client");
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    Log(L"Update Client: started " + path);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        {   // measure the title so the Update Client button can be centered between it and the OFFICIAL | PRIVATE switch
            HDC tdc = GetDC(hwnd);
            HGDIOBJ told = SelectObject(tdc, g_fontTitle);
            SIZE tsz = { 60, 0 };
            GetTextExtentPoint32W(tdc, L"PWI", 3, &tsz);
            SelectObject(tdc, told);
            ReleaseDC(hwnd, tdc);
            g_pwiW = (int)tsz.cx;
        }
        MakeLabel(hwnd, ID_TITLE, L"PWI", 16, 10, g_pwiW + 8, 40);
        MakeLabel(hwnd, ID_HDR1, L"Username", X_USER, 60, FIELD_W, 18);
        MakeLabel(hwnd, ID_HDR2, L"Password", X_PASS, 60, FIELD_W, 18);
        MakeLabel(hwnd, ID_HDR3, L"Main character / notes", X_NOTES, 60, FIELD_W, 18);

        RECT cr;
        GetClientRect(hwnd, &cr);
        g_panel = CreateWindowExW(WS_EX_CONTROLPARENT, L"ArcRows", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN,
                                  0, LIST_TOP, cr.right, std::max(60, (int)cr.bottom - LIST_TOP - BOTTOM_H), hwnd, NULL, g_hInst, NULL);
        std::vector<Account> accs = LoadAccounts();
        for (size_t i = 0; i < accs.size(); i++) AddRow(accs[i]);

        g_btnAdd = MakeButton(hwnd, ID_ADD, L"+ Add account", 16, 0, 120, 28);
        g_btnShowPw = MakeButton(hwnd, ID_SHOWPW, L"Show passwords", 150, 0, 130, 22);
        g_lblBlank = MakeLabel(hwnd, ID_BLANKHINT, L"" /* L"Blank entries deleted on exit." (now in the minus button tooltip; this label shows how many rows are selected) */, 296, 0, 220, 20);
        g_lblStorage = MakeLabel(hwnd, ID_STORAGEHINT, L"WARNING: Usernames & Passwords are saved as PLAIN TEXT", 520, 0, 520, 20);
        g_lblF1 = MakeLabel(hwnd, ID_F1HINT, L"Help~F1", 676, 0, 80, 20);
        g_lblVersion = MakeLabel(hwnd, ID_VERSION, kAppVersion, 900, 0, 110, 20);
        if (!S.showStorageHint) ShowWindow(g_lblStorage, SW_HIDE);
        g_btnMode = MakeButton(hwnd, ID_MODE, L"", std::max(230, (int)((cr.right - 240) / 2)), 12, 240, 40);
        g_btnUpdate = MakeButton(hwnd, ID_UPDATE, L"Update Client", UpdateBtnLeft(cr.right), 14, 130, 36);
        g_btnStopAll = MakeButton(hwnd, ID_STOPALL, L"STOP\nALL", X_STOP, 14, STOP_W, 36);
        EnableWindow(g_btnStopAll, FALSE);   // enabled by the timer while a game client is running
        g_btnImport = MakeButton(hwnd, ID_IMPORT, L"Import...", 292, 0, 80, 28);
        g_btnExport = MakeButton(hwnd, ID_EXPORT, L"Export...", 378, 0, 80, 28);
        g_btnLog = MakeButton(hwnd, ID_LOG, L"", cr.right - 16 - 28 - 8 - 28, 0, 28, 28);
        g_logOldProc = (WNDPROC)SetWindowLongPtrW(g_btnLog, GWLP_WNDPROC, (LONG_PTR)HoverProc);
        g_btnGear = MakeButton(hwnd, ID_GEAR, L"", cr.right - 16 - 28, 0, 28, 28);
        g_gearOldProc = (WNDPROC)SetWindowLongPtrW(g_btnGear, GWLP_WNDPROC, (LONG_PTR)HoverProc);
        g_tipMain = MakeTooltips(hwnd);
        for (size_t i = 0; i < g_rows.size(); i++) {
            AddTip(g_tipMain, hwnd, g_rows[i].del, kDelTip);
            AddTip(g_tipMain, hwnd, g_rows[i].grip, kGripTip);
        }
        AddTip(g_tipMain, hwnd, g_btnMode, L"OFFICIAL Servers = the game through Arc. PRIVATE Servers = private servers (no Arc). Each mode has its own account list. Click to switch.");
        AddTip(g_tipMain, hwnd, g_btnUpdate, L"Opens the game's launcher / patcher so you can update the game client (no sign-in needed). Updates are NOT detected automatically - keep the client up to date yourself. Set the location with the gear icon (Basic page for OFFICIAL, Private Servers page for PRIVATE).");
        AddTip(g_tipMain, hwnd, g_btnStopAll, L"Force closes ALL running game clients - OFFICIAL and PRIVATE, however they were started. Greyed out while no game client is running.");
        AddTip(g_tipMain, hwnd, g_btnImport, L"Add accounts from a text file (same format as accounts.txt). Accounts already in the list are skipped.");
        AddTip(g_tipMain, hwnd, g_btnExport, L"Save the accounts list to a text file. The file contains the passwords as plain text.");
        AddTip(g_tipMain, hwnd, g_btnLog, L"View log");
        AddTip(g_tipMain, hwnd, g_btnGear, L"Settings   (F1 = Help)");
        LayoutMain();
        RelayoutRows();
        RenderBackground(true);
        AdoptSession();
        UpdateModeUi();
        SetTimer(hwnd, ID_TIMER, 1000, NULL);
        SetTimer(hwnd, ID_TOOLHIDE, 100, NULL);
        SetTimer(hwnd, ID_MARQUEE, 50, NULL);
        return 0;
    }
    case WM_SIZE:
        if (g_panel && wp != SIZE_MINIMIZED) {
            LayoutMain();
            SetTimer(hwnd, ID_BGTIMER, 150, NULL);   // re-fit the background once resizing settles
        }
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        RECT r = { 0, 0, 1040, 420 };
        AdjustWindowRectEx(&r, (DWORD)GetWindowLongW(hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongW(hwnd, GWL_EXSTYLE));
        mm->ptMinTrackSize.x = r.right - r.left;
        mm->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        PaintBg((HDC)wp, rc, 0, 0);
        return 1;
    }
    case WM_MOUSEWHEEL:
        return g_panel ? SendMessageW(g_panel, msg, wp, lp) : 0;
    case WM_TIMER:
        if (wp == ID_TIMER) { UpdateState(); RefreshUpdateButton(); }
        else if (wp == ID_PRIVTIMER) PrivateTick();
        else if (wp == ID_TOOLHIDE) HideLaunchToolWindows();
        else if (wp == ID_MARQUEE) { if (g_hintScrolls && g_lblStorage && IsWindowVisible(g_lblStorage)) InvalidateRect(g_lblStorage, NULL, FALSE); }
        else if (wp == ID_BGTIMER) { KillTimer(hwnd, ID_BGTIMER); RenderBackground(false); }
        return 0;
    case WM_HIDDENLOGIN_DONE: {
        int row = (int)wp;
        HiddenLoginResult res = (HiddenLoginResult)(int)lp;
        if (g_hiddenThread.joinable()) g_hiddenThread.join();
        CloseHiddenLoginPopup();
        if (row >= 0 && row < (int)g_rows.size() && g_active.row == row && g_active.phase == PH_HIDDEN) {
            Active a = g_active;   // FinishActive() below clears g_active; keep a copy of what we need first
            Row& r = g_rows[row];
            if (res == HiddenLoginResult::Success) {
                r.pending = true;
                r.pendingSince = GetTickCount();
                r.pendingBase = a.gameBase;
                r.pendingLaunchBase = a.launchBase;
                r.lastStartClickAt = 0;
                r.hideTools = true;   // Hidden Arc Mode: keep the launcher/patcher off-screen too
                r.startSawTool = false; r.startToolFirstSeenAt = 0;
                FinishActive(L"Launcher started - waiting for the game client (CANCEL to stop)", cWhite);
                SetSignText(row, L"CANCEL");
            } else if (res == HiddenLoginResult::Cancelled) {
                FinishActive(L"Cancelled - Arc was closed", cGray, true);
            } else if (res == HiddenLoginResult::ArcLaunchFailed) {
                FinishActive(L"Could not start Arc.exe", cAmber, true);
            } else if (res == HiddenLoginResult::SignInWindowNotFound) {
                FinishActive(L"Timed out waiting for Arc's Sign In window", cAmber, true);
            } else if (res == HiddenLoginResult::MainWindowNotFound) {
                FinishActive(L"Signed in, but Arc's main window never appeared", cAmber, true);
            } else {   // PatcherNotDetected
                FinishActive(L"Signed in, but the launcher/patcher never started", cAmber, true);
            }
        }
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), note = HIWORD(wp);
        if (id == ID_ADD && note == BN_CLICKED) {
            Account a;
            AddRow(a);
            RelayoutRows();
            EnsureRowVisible((int)g_rows.size() - 1);
            SetFocus(g_rows.back().user);
        } else if (id == ID_MODE && note == BN_CLICKED) {
            SetPrivateMode(!S.privateMode);
        } else if (id == ID_UPDATE && note == BN_CLICKED) {
            UpdateClient();
        } else if (id == ID_STOPALL && note == BN_CLICKED) {
            StopAllClients();
            RefreshUpdateButton();
        } else if (id == ID_IMPORT && note == BN_CLICKED) {
            ImportAccounts();
        } else if (id == ID_EXPORT && note == BN_CLICKED) {
            ExportAccounts();
        } else if (id == ID_LOG && note == BN_CLICKED) {
            OpenLogViewer();
        } else if (id == ID_GEAR && note == BN_CLICKED) {
            OpenSettings();
        } else if (id == ID_SHOWPW && note == BN_CLICKED) {
            g_showPw = !g_showPw;
            for (size_t i = 0; i < g_rows.size(); i++) {
                SendMessageW(g_rows[i].pass, EM_SETPASSWORDCHAR, g_showPw ? 0 : 0x2022, 0);
                InvalidateRect(g_rows[i].pass, NULL, TRUE);
            }
            InvalidateRect(g_btnShowPw, NULL, FALSE);
        } else if (id >= ID_ROW_BASE && note == BN_CLICKED) {
            int row = (id - ID_ROW_BASE) / 10, kind = (id - ID_ROW_BASE) % 10;
            if (row < (int)g_rows.size()) {
                if (kind == K_SIGN) StartPlay(row);
                else if (kind == K_STOP) StopClient(row);
                else if (kind == K_DEL) DeleteClick(row);
            }
        }
        return 0;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* d = (const DRAWITEMSTRUCT*)lp;
        if (d->CtlType == ODT_STATIC) DrawLabel(d);
        else DrawButton(d);
        return TRUE;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, cWhite);
        SetBkColor((HDC)wp, cBox);
        return (LRESULT)g_brBox;
    case WM_CLOSE:
        if (g_setWnd) return 0;   // the settings window is open: close that one first
        {
            int running = 0;
            for (size_t i = 0; i < g_rows.size(); i++) if (g_rows[i].gamePid) running++;
            int other = OtherModeRunning();   // clients of the other list (Official / Private Servers) count too
            running += other;
            if (running > 0) {
                std::wstring q = std::to_wstring((long long)running) + (running == 1 ? L" game client is" : L" game clients are") + L" still running.";
                if (other > 0) q += std::wstring(L"\n(") + std::to_wstring((long long)other) + L" in the " + (S.privateMode ? L"Official Servers" : L"Private Servers") + L" list)";
                q += L"\n\nThey keep running if you close the manager, and the manager finds them again the next time it starts.\n\nClose the manager anyway?";
                if (MessageBoxW(hwnd, q.c_str(), L"Game clients running", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return 0;
            }
        }
        if (g_active.row >= 0 && g_active.phase == PH_HIDDEN) {
            // let the hidden-login thread finish cleanly (it kills Arc itself) instead of leaving it running after the window is gone
            g_hiddenCancel = true;
            if (g_hiddenThread.joinable()) g_hiddenThread.join();
            CloseHiddenLoginPopup();
            g_active.row = -1;
            g_active.phase = PH_NONE;
        }
        SaveAccounts();
        SaveSession();
        if (S.rememberSize && !IsIconic(hwnd) && !IsZoomed(hwnd)) {
            RECT cr;
            GetClientRect(hwnd, &cr);
            wchar_t b[32];
            wsprintfW(b, L"%d", (int)cr.right);
            WritePrivateProfileStringW(L"Settings", L"WindowWidth", b, g_iniPath.c_str());
            wsprintfW(b, L"%d", (int)cr.bottom);
            WritePrivateProfileStringW(L"Settings", L"WindowHeight", b, g_iniPath.c_str());
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, ID_TIMER);
        KillTimer(hwnd, ID_TOOLHIDE);
        KillTimer(hwnd, ID_BGTIMER);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    g_hInst = hInst;
    // only one manager at a time (the PowerShell version uses the same name, so the two never run together)
    HANDLE instanceMutex = CreateMutexW(NULL, TRUE, L"Local\\ArcManager_SingleInstance");
    if (instanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"ArcManagerWnd", NULL);
        if (other) {
            if (IsIconic(other)) ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        } else {
            MessageBoxW(NULL, L"ArcManager is already running.", L"ArcManager", MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    }
    InitPaths();
    LoadSettings();
    ApplyModePaths();

    // close any Arc left running (e.g. a signed-in instance) before doing anything else
    StartNewLog();
    if (!S.privateMode) AutoConfigArcPath();   // the configured Arc.exe is missing: look for it
    if (S.killArcOnStart && !S.privateMode) {   // (private server mode never touches Arc)
        PidList arc = ArcPids(Snapshot());
        if (!arc.empty()) {
            Log(L"manager start: closing " + std::to_wstring((long long)arc.size()) + L" running Arc process(es)");
            for (size_t i = 0; i < arc.size(); i++) KillPid(arc[i]);
        }
    }

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);

    g_brBg = CreateSolidBrush(cBg);
    g_brBox = CreateSolidBrush(cBox);
    g_font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    g_fontBold = CreateFontW(-13, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    g_fontTitle = CreateFontW(-27, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    g_fontHiddenPopup = CreateFontW(-19, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");   // ~14pt, matches the PowerShell version's popup text size
    g_fontPopupSmall = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");   // smaller than the popup text (-19), but easy to read
    LoadBackgroundSource();

    WNDCLASSEXW pc;
    ZeroMemory(&pc, sizeof(pc));
    pc.cbSize = sizeof(pc);
    pc.lpfnWndProc = PanelProc;
    pc.hInstance = hInst;
    pc.hCursor = LoadCursor(NULL, IDC_ARROW);
    pc.lpszClassName = L"ArcRows";
    RegisterClassExW(&pc);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);        // taskbar / Alt+Tab
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);  // title bar
    wc.lpszClassName = L"ArcManagerWnd";
    RegisterClassExW(&wc);

    WNDCLASSEXW sc;
    ZeroMemory(&sc, sizeof(sc));
    sc.cbSize = sizeof(sc);
    sc.lpfnWndProc = SettingsProc;
    sc.hInstance = hInst;
    sc.hCursor = LoadCursor(NULL, IDC_ARROW);
    sc.hIcon = wc.hIcon;
    sc.hIconSm = wc.hIconSm;
    sc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    sc.lpszClassName = L"ArcManagerSettings";
    RegisterClassExW(&sc);

    WNDCLASSEXW lc = sc;
    lc.lpfnWndProc = LogProc;
    lc.lpszClassName = L"ArcManagerLog";
    RegisterClassExW(&lc);

    WNDCLASSEXW hc = sc;
    hc.lpfnWndProc = HelpProc;
    hc.lpszClassName = L"ArcManagerHelp";
    RegisterClassExW(&hc);
    MdViewRegister(g_hInst);

    WNDCLASSEXW hpc;
    ZeroMemory(&hpc, sizeof(hpc));
    hpc.cbSize = sizeof(hpc);
    hpc.lpfnWndProc = StatusPopupProc;
    hpc.hInstance = hInst;
    hpc.hCursor = LoadCursor(NULL, IDC_ARROW);
    hpc.hIcon = wc.hIcon;
    hpc.hIconSm = wc.hIconSm;
    hpc.hbrBackground = g_brBg;
    hpc.lpszClassName = L"ArcManagerHiddenPopup";
    RegisterClassExW(&hpc);

    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    DWORD exstyle = WS_EX_CONTROLPARENT;
    RECT rc = { 0, 0, S.windowWidth, S.windowHeight };
    AdjustWindowRectEx(&rc, style, FALSE, exstyle);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    RECT wa = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    if (w > wa.right - wa.left) w = wa.right - wa.left;
    if (h > wa.bottom - wa.top) h = wa.bottom - wa.top;
    int x = wa.left + ((wa.right - wa.left) - w) / 2, y = wa.top + ((wa.bottom - wa.top) - h) / 2;
    HWND hwnd = CreateWindowExW(exstyle, L"ArcManagerWnd", L"PWI Account Manager", style, x, y, w, h, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_F1) { OpenHelp(); continue; }   // F1: the built-in help (the README)
        if (g_helpWnd && (m.hwnd == g_helpWnd || IsChild(g_helpWnd, m.hwnd))) {
            if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) { PostMessageW(g_helpWnd, WM_CLOSE, 0, 0); continue; }
            if (IsDialogMessageW(g_helpWnd, &m)) continue;
        }
        if (g_setWnd && (m.hwnd == g_setWnd || IsChild(g_setWnd, m.hwnd))) {
            if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) { PostMessageW(g_setWnd, WM_CLOSE, 0, 0); continue; }
            if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN) {
                wchar_t cls[16];
                GetClassNameW(m.hwnd, cls, 16);
                if (_wcsicmp(cls, L"Edit") == 0) { PostMessageW(g_setWnd, WM_COMMAND, MAKEWPARAM(ID_S_SAVE, BN_CLICKED), 0); continue; }
            }
            if (IsDialogMessageW(g_setWnd, &m)) continue;
        }
        if (g_logWnd && (m.hwnd == g_logWnd || IsChild(g_logWnd, m.hwnd))) {
            if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) { PostMessageW(g_logWnd, WM_CLOSE, 0, 0); continue; }
            if (IsDialogMessageW(g_logWnd, &m)) continue;
        }
        if (g_drag.active && m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) { EndDrag(); continue; }   // ESC cancels a drag
        if (!g_setWnd && !g_logWnd && (m.hwnd == hwnd || IsChild(hwnd, m.hwnd))) {
            if (m.message == WM_SYSKEYDOWN && m.wParam == 'D') { DeleteSelected(); continue; }   // ALT+D
            if (m.message == WM_SYSKEYDOWN && m.wParam == 'A') { SelectAllRows(); continue; }   // ALT+A: select all rows
            if (m.message == WM_SYSKEYDOWN && (m.wParam == VK_UP || m.wParam == VK_DOWN) && !g_drag.active) {   // ALT+UP / ALT+DOWN: move the row that has the cursor
                int id = GetDlgCtrlID(m.hwnd);
                if (id >= ID_ROW_BASE && (id - ID_ROW_BASE) / 10 < (int)g_rows.size()) MoveRow((id - ID_ROW_BASE) / 10, m.wParam == VK_UP ? -1 : 1);
                continue;
            }
            if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE && SelectedCount() > 0) { ClearSelection(); continue; }
        }
        if (!IsDialogMessageW(hwnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    return (int)m.wParam;
}
