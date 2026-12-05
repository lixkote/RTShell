// start is back toast
// tihiy pls no sue 4 name 

#include "common/rt_common.h"
#include "common/rt_payload.h"

#include <shlwapi.h>
#include <shellapi.h>
#include <objbase.h>
#include <string>
#include <cwctype>

#pragma comment(lib, "ole32.lib")

namespace
{
const wchar_t kCountValue[] = L"RTStartMenuNotificationDisplayCount";

std::wstring g_title = L"The Start menu is back!";
std::wstring g_message = L"Click to find out more.";
std::wstring g_clickUrl;

std::wstring KbArticleUrl()
{
    wchar_t loc[LOCALE_NAME_MAX_LENGTH] = {};
    std::wstring tag = GetUserDefaultLocaleName(loc, ARRAYSIZE(loc)) ? loc : L"en-us";
    for (wchar_t& c : tag)
        c = (wchar_t)towlower(c);
    if (tag.size() > 5 && tag[2] == L'-' && tag.find(L'-', 3) != std::wstring::npos)
        tag = tag.substr(0, 2) + tag.substr(tag.rfind(L'-'));  // sr-latn-rs -> sr-rs
    if (tag.find(L'-') == std::wstring::npos)
        tag = L"en-us";
    return L"https://support.microsoft.com/" + tag +
           L"/topic/update-for-windows-rt-8-1-feature-improvement-398cf5d2-045f-93c8-8541-"
           L"8a55109b6809";
}

bool GetDisplayCount(DWORD* count)
{
    return rt::RegReadDword(HKEY_CURRENT_USER, rt::kAdvancedKey, kCountValue, count);
}
bool SetDisplayCount(DWORD count)
{
    return rt::RegWriteDword(HKEY_CURRENT_USER, rt::kAdvancedKey, kCountValue, count);
}

DWORD g_fakeTls = TLS_OUT_OF_INDEXES;
bool FakeGet()
{
    if (g_fakeTls == TLS_OUT_OF_INDEXES)
        return false;
    const DWORD err = GetLastError();
    const bool v = TlsGetValue(g_fakeTls) != nullptr;
    SetLastError(err);
    return v;
}
void FakeSet(bool v)
{
    if (g_fakeTls == TLS_OUT_OF_INDEXES)
        return;
    const DWORD err = GetLastError();
    TlsSetValue(g_fakeTls, v ? (LPVOID)1 : nullptr);
    SetLastError(err);
}

// x86: ShowNotification is stdcall, the _s_* statics got turned into fastcall
using ShowNotification_t = long(RT_STDCALL*)(void*);
using OpenSystemKBKey_t = long(RT_FASTCALL*)(HKEY*, WCHAR**);
using LoadRegistryResourceString_t = long(RT_FASTCALL*)(HKEY, bool, const WCHAR*, WCHAR**);
using LogToastActionResult_t = void(RT_FASTCALL*)(int);

ShowNotification_t pOrigShow = nullptr;
OpenSystemKBKey_t pOrigOpenKey = nullptr;
LoadRegistryResourceString_t pOrigLoadStr = nullptr;
LogToastActionResult_t pOrigLogResult = nullptr;

volatile LONG g_claimed = 0;

long RT_STDCALL Hook_ShowNotification(void* self)
{
    if (InterlockedCompareExchange(&g_claimed, 1, 0) != 0)
        return S_OK;
    rt::Log(L"ShowNotification");
    // count it before its on screen, even if explorer dies its still one of the 3
    DWORD count = 0;
    GetDisplayCount(&count);
    if (count < 3)
        SetDisplayCount(count + 1);
    const long hr = pOrigShow(self);
    FakeSet(false);
    rt::Log(L"ShowNotification -> 0x%08X (shown %lu of 3)", (unsigned)hr, count + 1);
    return hr;
}

long RT_FASTCALL Hook_OpenSystemKBKey(HKEY* phKey, WCHAR** ppName)
{
    if (!phKey)
        return E_POINTER;
    *phKey = nullptr;
    if (ppName)
        *ppName = nullptr;
    HKEY hKey = nullptr;
    const LSTATUS st = RegOpenKeyExW(HKEY_CURRENT_USER, rt::kAdvancedKey, 0, KEY_READ, &hKey);
    if (st != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(st);
    *phKey = hKey;
    FakeSet(true);
    return S_OK;
}

long RT_FASTCALL Hook_LoadRegistryResourceString(HKEY hKey, bool fBranding, const WCHAR* valueName,
                                                 WCHAR** ppOut)
{
    if (FakeGet() && valueName && ppOut)
    {
        const std::wstring* text = nullptr;
        if (_wcsicmp(valueName, L"TitleString") == 0)
            text = &g_title;
        else if (_wcsicmp(valueName, L"MessageString") == 0)
            text = &g_message;
        if (text)
        {
            const size_t bytes = (text->size() + 1) * sizeof(WCHAR);
            WCHAR* mem = (WCHAR*)GlobalAlloc(GMEM_FIXED, bytes);
            if (!mem)
                return E_OUTOFMEMORY;
            memcpy(mem, text->c_str(), bytes);
            *ppOut = mem;
            return S_OK;
        }
    }
    return pOrigLoadStr(hKey, fBranding, valueName, ppOut);
}

void RT_FASTCALL Hook_LogToastActionResult(int result)
{
    rt::Log(L"Toast result %d (0=clicked 1=dismissed 2=timed out 3=hidden)", result);
    if (result == 0 || result == 1)
        SetDisplayCount(3);  // seen it, never again
    if (result == 0 && !g_clickUrl.empty())
        ShellExecuteW(nullptr, L"open", g_clickUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (pOrigLogResult)
        pOrigLogResult(result);
}

bool NotificationAllowed()
{
    DWORD v = 1;
    if (rt::RegReadDword(HKEY_CURRENT_USER, L"Software\\RTShell", L"StartMenuNotification", &v) &&
        v == 0)
        return false;
    return rt::FeatureEnabled(L"StartMenuNotification");
}

void LoadRtText()
{
    g_clickUrl = KbArticleUrl();
    const std::wstring& path = rt::GetAssets().explorerMui;
    HMODULE mui = path.empty() ? nullptr
                               : LoadLibraryExW(path.c_str(), nullptr,
                                                LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!mui)
    {
        rt::Log(L"Notify: RT explorer.exe.mui not found - English text");
        return;
    }
    auto load = [&](UINT id, std::wstring* out) {
        const wchar_t* p = nullptr;
        const int n = LoadStringW(mui, id, (LPWSTR)&p, 0);
        if (n > 0 && p)
            *out = std::wstring(p, n);
        return n > 0;
    };
    std::wstring link;
    const bool t = load(6832, &g_title);
    const bool m = load(6833, &g_message);
    if (load(6834, &link) && (link.rfind(L"http", 0) == 0))
        g_clickUrl = link;
    FreeLibrary(mui);
    rt::Log(L"Notify: text from RT explorer.exe.mui (%s): title %s, message %s", path.c_str(),
            t ? L"ok" : L"missing", m ? L"ok" : L"missing");
}

const GUID kClsidDlg = {0x39124E35, 0xC31A, 0x4D85, {0xBF, 0x08, 0x66, 0x7C, 0xC5, 0x04, 0xD9, 0x97}};
const GUID kIidDlg = {0x8DCE5918, 0x67E6, 0x41AB, {0x83, 0x1E, 0xF1, 0xE5, 0x16, 0x75, 0x94, 0x2C}};
const GUID kIidClassFactory = {0x00000001, 0x0000, 0x0000, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};

HMODULE g_twinui = nullptr;

void RunDiscovery()
{
    DWORD count = 0;
    if (!GetDisplayCount(&count))
    {
        if (!SetDisplayCount(0) || !GetDisplayCount(&count))
            return;
    }
    rt::Log(L"Notify: display counter = %lu", count);
    if (count >= 3)
        return;  // shown 3x, dismissed or setting changed

    IUnknown* obj = nullptr;
    using DllGetClassObject_t = HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*);
    auto getClass = g_twinui
        ? (DllGetClassObject_t)GetProcAddress(g_twinui, "DllGetClassObject") : nullptr;
    if (getClass)
    {
        IClassFactory* f = nullptr;
        if (SUCCEEDED(getClass(kClsidDlg, kIidClassFactory, (void**)&f)) && f)
        {
            f->CreateInstance(nullptr, kIidDlg, (void**)&obj);
            f->Release();
        }
    }
    if (!obj)
        CoCreateInstance(kClsidDlg, nullptr, CLSCTX_INPROC_SERVER, kIidDlg, (void**)&obj);
    if (!obj)
        return;

    void** vtbl = *(void***)obj;  // [3] = ShowNotification
    using Fn = HRESULT(STDMETHODCALLTYPE*)(void*);
    ((Fn)vtbl[3])(obj);
    obj->Release();
}

DWORD WINAPI TriggerThread(LPVOID)
{
    // wait for taskbar first, ShowNotification waits 5s more on its own
    for (int i = 0; i < 600 && !FindWindowW(L"Shell_TrayWnd", nullptr); i++)
        Sleep(100);
    Sleep(3000);
    if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
    {
        RunDiscovery();
        CoUninitialize();
    }
    return 0;
}

bool g_up = false;
}

namespace rt
{
bool Feature_Notify_Init()
{
    if (g_up)
        return true;

    if (!NotificationAllowed())
    {
        Log(L"Notify: turned off (StartMenuNotification = 0)");
        return false;
    }
    LoadRtText();

    if (g_fakeTls == TLS_OUT_OF_INDEXES)
        g_fakeTls = TlsAlloc();

    g_twinui = GetModuleHandleW(L"twinui.dll");
    if (!g_twinui)
        g_twinui = LoadLibraryExW(L"twinui.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!g_twinui)
        return false;

    // only ShowNotification is a must, the text stuff is best effort
    const bool ok = HookTarget(g_twinui, patterns::kShowNotification,
                               (void*)Hook_ShowNotification, (void**)&pOrigShow);
    if (!HookTarget(g_twinui, patterns::kOpenSystemKBKey, (void*)Hook_OpenSystemKBKey,
                    (void**)&pOrigOpenKey))
        Log(L"Notify: OpenSystemKBKey not hooked (toast text may be blank)");
    if (!HookTarget(g_twinui, patterns::kLoadRegistryResourceString,
                    (void*)Hook_LoadRegistryResourceString, (void**)&pOrigLoadStr))
        Log(L"Notify: LoadRegistryResourceString not hooked (toast text may be blank)");
    HookTarget(g_twinui, patterns::kLogToastActionResult, (void*)Hook_LogToastActionResult,
               (void**)&pOrigLogResult);

    if (!ok)
    {
        Log(L"Notify: ShowNotification not hookable; feature off");
        return false;
    }

    HANDLE th = CreateThread(nullptr, 0, TriggerThread, nullptr, 0, nullptr);
    if (th)
        CloseHandle(th);

    g_up = true;
    return true;
}

void Feature_Notify_Uninit()
{
    g_up = false;
}
}
