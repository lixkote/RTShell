#include "common/rt_common.h"

#include <shlwapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdarg.h>

#pragma comment(lib, "version.lib")
#pragma comment(lib, "shlwapi.lib")

namespace rt
{
const wchar_t* const kAdvancedKey   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
const wchar_t* const kExplorerKey   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer";
const wchar_t* const kStartPageKey  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartPage";
const wchar_t* const kStateStoreKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\ImmersiveShell\\StateStore";
const wchar_t* const kAccentKey     = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent";
const wchar_t* const kRTShellKey    = L"SOFTWARE\\RTShell";

//  logging
static CRITICAL_SECTION g_logLock;
static bool g_logReady = false;
static HANDLE g_logFile = INVALID_HANDLE_VALUE;
static wchar_t g_logTag[32] = L"rtshell";

std::wstring ProgramDataDir()
{
    wchar_t buf[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, 0, buf)))
        return L"";
    std::wstring dir = buf;
    dir += L"\\RTShell";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

void LogInit(const wchar_t* tag)
{
    if (g_logReady)
        return;
    InitializeCriticalSection(&g_logLock);
    g_logReady = true;
    if (tag)
        lstrcpynW(g_logTag, tag, ARRAYSIZE(g_logTag));

    DWORD enabled = 0;
    if (!RegReadDword(HKEY_LOCAL_MACHINE, kRTShellKey, L"Logging", &enabled) || !enabled)
        return; 
    std::wstring dir = ProgramDataDir();
    if (dir.empty())
        return;
    dir += L"\\logs";
    CreateDirectoryW(dir.c_str(), nullptr);

     wchar_t path[MAX_PATH];
    wsprintfW(path, L"%s\\%s-%lu.log", dir.c_str(), g_logTag, GetCurrentProcessId());
    g_logFile = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// log void 

void Log(const wchar_t* fmt, ...)
{
    wchar_t body[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(body, ARRAYSIZE(body), _TRUNCATE, fmt, ap);
    va_end(ap);

    SYSTEMTIME st;
    GetLocalTime(&st);

    wchar_t line[1200];
    _snwprintf_s(line, ARRAYSIZE(line), _TRUNCATE, L"[%02u:%02u:%02u.%03u %s/%lu] %s\r\n",
                 st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, g_logTag,
                 GetCurrentProcessId(), body);
    OutputDebugStringW(line);

    if (g_logFile == INVALID_HANDLE_VALUE || !g_logReady)
        return;

    EnterCriticalSection(&g_logLock);
    char utf8[2400];
    const int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), nullptr, nullptr);
    if (n > 1)
    {
        DWORD written = 0;
        WriteFile(g_logFile, utf8, (DWORD)(n - 1), &written, nullptr);
    }
    LeaveCriticalSection(&g_logLock);
}

void LogShutdown()
{
    if (!g_logReady)
        return;
    if (g_logFile != INVALID_HANDLE_VALUE)
    {
        CloseHandle(g_logFile);
        g_logFile = INVALID_HANDLE_VALUE;
    }
    DeleteCriticalSection(&g_logLock);
    g_logReady = false;
}

// registry shenanigans
bool RegReadDword(HKEY root, const wchar_t* sub, const wchar_t* name, DWORD* out)
{
    DWORD v = 0, cb = sizeof(v);
    if (RegGetValueW(root, sub, name, RRF_RT_REG_DWORD, nullptr, &v, &cb) != ERROR_SUCCESS)
        return false;
    *out = v;
    return true;
}

bool RegWriteDword(HKEY root, const wchar_t* sub, const wchar_t* name, DWORD value)
{
    return RegSetKeyValueW(root, sub, name, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS;
}

bool RegDeleteValue(HKEY root, const wchar_t* sub, const wchar_t* name)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, sub, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS)
        return false;
    const LSTATUS st = RegDeleteValueW(k, name);
    RegCloseKey(k);
    return st == ERROR_SUCCESS;
}

std::wstring RegReadString(HKEY root, const wchar_t* sub, const wchar_t* name)
{
    wchar_t buf[1024] = {};
    DWORD cb = sizeof(buf);
    if (RegGetValueW(root, sub, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &cb) !=
        ERROR_SUCCESS)
        return L"";
    return buf;
}

bool RegWriteString(HKEY root, const wchar_t* sub, const wchar_t* name, const std::wstring& value)
{
    return RegSetKeyValueW(root, sub, name, REG_SZ, value.c_str(),
                           (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

// EnableStartMenu (RT 0x4b7300 / 0x4c4980)
static void SwapSetting(HKEY root, const wchar_t* sub, const wchar_t* name,
                        const wchar_t* prevName, bool save, DWORD newVal)
{
    DWORD cur = 0;
    if (!RegReadDword(root, sub, name, &cur))
        cur = 0;
    DWORD target = newVal;
    bool ok;
    if (save)
        ok = RegWriteDword(root, sub, prevName, cur ? 1 : 0);
    else
        ok = RegReadDword(root, sub, prevName, &target);
    if (ok && cur != target)
        RegWriteDword(root, sub, name, target ? 1 : 0);
}
// menu on = sign in to desktop, old OpenAtLogon restored when its off
static void ApplyOpenAtLogon(bool on)
{
    static const wchar_t kName[] = L"OpenAtLogon";
    static const wchar_t kPrev[] = L"PreviousOpenAtLogon";
    DWORD cur = 0, prev = 0;
    const bool hasCur = RegReadDword(HKEY_CURRENT_USER, kStartPageKey, kName, &cur);
    const bool hasPrev = RegReadDword(HKEY_CURRENT_USER, kStartPageKey, kPrev, &prev);
    if (on)
    {
        if (!hasPrev)
            RegWriteDword(HKEY_CURRENT_USER, kStartPageKey, kPrev, hasCur ? cur : 0xFFFFFFFF);
        if (!hasCur || cur != 0)
            RegWriteDword(HKEY_CURRENT_USER, kStartPageKey, kName, 0);
    }
    else if (hasPrev)
    {
        if (prev == 0xFFFFFFFF)
            RegDeleteValue(HKEY_CURRENT_USER, kStartPageKey, kName);
        else
            RegWriteDword(HKEY_CURRENT_USER, kStartPageKey, kName, prev);
        RegDeleteValue(HKEY_CURRENT_USER, kStartPageKey, kPrev);
    }
}

bool SetStartMenuEnabled(bool on)
{
    const bool ok = RegWriteDword(HKEY_CURRENT_USER, kAdvancedKey, L"EnableStartMenu", on ? 1 : 0);
    if (ok)
    {
        SwapSetting(HKEY_CURRENT_USER, kAdvancedKey, L"StoreAppsOnTaskbar",
                    L"PreviousStoreAppsOnTaskbar", on, on ? 1 : 0);
        SwapSetting(HKEY_CURRENT_USER, kStartPageKey, L"MonitorOverride",
                    L"PreviousMonitorOverride", on, on ? 0 : 1);
        ApplyOpenAtLogon(on);
    }
    return ok;
}

void EnforceDesktopAtLogon()
{
    if (IsStartMenuEnabled())
        ApplyOpenAtLogon(true);
}

bool FeatureEnabled(const wchar_t* name)
{
    DWORD v = 1;
    if (!RegReadDword(HKEY_LOCAL_MACHINE, kRTShellKey, name, &v))
        return true;
    return v != 0;
}

bool IsStartMenuEnabled()
{
    DWORD v = 0;
    if (RegReadDword(HKEY_CURRENT_USER, kAdvancedKey, L"EnableStartMenu", &v))
        return v != 0;

    DWORD enable = 0, defOn = 0;
    if (RegReadDword(HKEY_CURRENT_USER, kExplorerKey, L"AllowStartMenuToDefaultOn", &defOn) && defOn)
    {
        if (!RegReadDword(HKEY_LOCAL_MACHINE, kExplorerKey, L"EnableStartMenu", &enable))
            enable = 0;
    }
    if (SetStartMenuEnabled(enable != 0))
        RegDeleteValue(HKEY_CURRENT_USER, kExplorerKey, L"AllowStartMenuToDefaultOn");
    return enable != 0;
}

// assets
static Assets g_assets;
static bool g_assetsLoaded = false;
static CRITICAL_SECTION g_assetsLock;
static INIT_ONCE g_assetsOnce = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK InitAssetsLock(PINIT_ONCE, PVOID, PVOID*)
{
    InitializeCriticalSection(&g_assetsLock);
    return TRUE;
}

static std::wstring Combine(const std::wstring& dir, const wchar_t* leaf)
{
    if (dir.empty())
        return L"";
    std::wstring p = dir;
    if (p.back() != L'\\')
        p += L'\\';
    p += leaf;
    return PathFileExistsW(p.c_str()) ? p : L"";
}

static void LoadAssetsLocked()
{
    Assets a;
    a.installDir = RegReadString(HKEY_LOCAL_MACHINE, kRTShellKey, L"InstallDir");
    if (a.installDir.empty())
    {
        wchar_t path[MAX_PATH] = {};
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)&LoadAssetsLocked, &self);
        if (GetModuleFileNameW(self, path, MAX_PATH))
        {
            PathRemoveFileSpecW(path);
            a.installDir = path;
        }
    }

    const std::wstring& d = a.installDir;
    a.explorerMui = Combine(d, L"assets\\explorer.exe.mui");
    a.twinuiMui   = Combine(d, L"assets\\twinui.dll.mui");
    a.shell32Mui  = Combine(d, L"assets\\shell32.dll.mui");
    a.theme       = Combine(d, L"assets\\aero.msstyles");
    a.searchDll   = Combine(d, L"assets\\Windows.UI.Search.dll");
    a.searchPri   = Combine(d, L"assets\\Windows.UI.Search.pri");
    a.wincorlib   = Combine(d, L"assets\\wincorlib.dll");

    // languages (we try to pick the best match from the version of windows user has installed)
    std::vector<std::wstring> langs;
    {
        wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
        if (LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), name,
                             ARRAYSIZE(name), 0))
            langs.push_back(name);
        if (GetUserDefaultLocaleName(name, ARRAYSIZE(name)))
            langs.push_back(name);
        langs.push_back(L"en-US");
    }
    for (const auto& l : langs)
        if (a.searchLangPri.empty())
            a.searchLangPri = Combine(d, (L"assets\\" + l + L"\\Windows.UI.Search.pri").c_str());

    // the same pair from the rt8.1 u3 package (assets\rt\...)
    a.searchPriRt = Combine(d, L"assets\\rt\\Windows.UI.Search.pri");
    for (const auto& l : langs)
        if (a.searchLangPriRt.empty())
            a.searchLangPriRt =
                Combine(d, (L"assets\\rt\\" + l + L"\\Windows.UI.Search.pri").c_str());

    g_assets = a;
    g_assetsLoaded = true;
}

const Assets& GetAssets()
{
    InitOnceExecuteOnce(&g_assetsOnce, InitAssetsLock, nullptr, nullptr);
    EnterCriticalSection(&g_assetsLock);
    if (!g_assetsLoaded)
        LoadAssetsLocked();
    LeaveCriticalSection(&g_assetsLock);
    return g_assets;
}

void ReloadAssets()
{
    InitOnceExecuteOnce(&g_assetsOnce, InitAssetsLock, nullptr, nullptr);
    EnterCriticalSection(&g_assetsLock);
    LoadAssetsLocked();
    LeaveCriticalSection(&g_assetsLock);
}

// ver
std::wstring SystemFile(const wchar_t* name)
{
    wchar_t dir[MAX_PATH] = {};
    GetSystemDirectoryW(dir, MAX_PATH);
    std::wstring p = dir;
    p += L'\\';
    p += name;
    return p;
}

std::wstring ModuleFileVersion(const wchar_t* path, VS_FIXEDFILEINFO* fixedOut)
{
    DWORD handle = 0;
    const DWORD cb = GetFileVersionInfoSizeW(path, &handle);
    if (!cb)
        return L"";
    std::vector<BYTE> buf(cb);
    if (!GetFileVersionInfoW(path, handle, cb, buf.data()))
        return L"";

    VS_FIXEDFILEINFO* fi = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(buf.data(), L"\\", (LPVOID*)&fi, &len) || !fi)
        return L"";
    if (fixedOut)
        *fixedOut = *fi;

    wchar_t text[64];
    wsprintfW(text, L"%u.%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS),
              HIWORD(fi->dwFileVersionLS), LOWORD(fi->dwFileVersionLS));
    return text;
}

bool TwinUiVersionSupported(std::wstring* versionOut)
{
    VS_FIXEDFILEINFO fi = {};
    const std::wstring v = ModuleFileVersion(SystemFile(L"twinui.dll").c_str(), &fi);
    if (versionOut)
        *versionOut = v;
    if (v.empty())
        return false;

    const WORD major = HIWORD(fi.dwFileVersionMS);
    const WORD minor = LOWORD(fi.dwFileVersionMS);
    const WORD build = HIWORD(fi.dwFileVersionLS);
    const WORD rev   = LOWORD(fi.dwFileVersionLS);

    if (major > 6 || (major == 6 && minor > 3))
        return true;  // newer than 8.1: let the signature scan decide
    if (major != 6 || minor != 3)
        return false;  // older than 8.1
    if (build == 9600)
        return true;
    if (build > 9600)
        return false;  // we do not support windows 10 bruh
    if (build < 9600)
        return false;
    return rev >= 18000;  // 6.3.9600.18xxx or newer, it definitely has hidden rt components
}

std::wstring CurrentProcessName()
{
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return PathFindFileNameW(path);
}

bool IsProcessElevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION el = {};
    DWORD cb = sizeof(el);
    const bool ok = GetTokenInformation(token, TokenElevation, &el, cb, &cb) != FALSE;
    CloseHandle(token);
    return ok && el.TokenIsElevated != 0;
}

// standard SE_DEBUG_NAME enable, as used by every shell-replacement installer
// (openshell, ep) so the agent can open the system explorer.exe
bool EnableDebugPrivilege()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        return false;
    LUID luid = {};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &luid))
    {
        TOKEN_PRIVILEGES tp = {};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) != FALSE &&
             GetLastError() == ERROR_SUCCESS;
    }
    CloseHandle(token);
    return ok;
}
}  // namespace rt
