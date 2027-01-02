// 8.1 only + explorer/twinui/authui versions the rva map fits

#include "setup/setup.h"
#include "common/rt_common.h"
#include "sig/sig.h"

#include <windows.h>
#include <string>
#include <vector>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

namespace setup
{
namespace
{
// the builds the rva map is from
struct RequiredFile
{
    const wchar_t* name;
    bool inWindowsDir;  // explorer in %SystemRoot%, rest in System32
    const wchar_t* version;
    bool newer;  // 20xxx ones can work too
};
const RequiredFile kRequiredFiles[] = {
    {L"explorer.exe", true, L"6.3.9600.18460", false},
    {L"twinui.dll", false, L"6.3.9600.18819", true},
    {L"authui.dll", false, L"6.3.9600.18790", true},
};

std::wstring Versions(const RequiredFile& f)
{
    return std::wstring(f.version) + (f.newer ? L" or 20xxx versions since RTShell 2.8" : L"");
}

// any 20xxx where everything from the map can be found
bool NewerFits(const RequiredFile& f, const std::wstring& path, const std::wstring& found)
{
    if (!f.newer || found.size() != 14 || found.compare(0, 10, L"6.3.9600.2") != 0)
        return false;
    HMODULE h = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!h)
        return false;
    rt::sig::RvaMap map;
    map.LoadFromResources(GetModuleHandleW(nullptr));
    const bool ok = map.Fits((HMODULE)((ULONG_PTR)h & ~(ULONG_PTR)3), f.name);  // low bits = flags
    FreeLibrary(h);
    return ok;
}

// updates that bring those versions, just a hint now
const wchar_t* const kHintUpdates = L"KB3138602, KB3184143 and KB4054519";

// RtlGetVersion so win10/11 cant pretend to be 6.3
bool RealOsVersion(RTL_OSVERSIONINFOEXW* vi)
{
    typedef LONG(WINAPI * RtlGetVersionFn)(PRTL_OSVERSIONINFOW);
    ZeroMemory(vi, sizeof(*vi));
    vi->dwOSVersionInfoSize = sizeof(*vi);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto fn = ntdll ? (RtlGetVersionFn)GetProcAddress(ntdll, "RtlGetVersion") : nullptr;
    return fn && fn((PRTL_OSVERSIONINFOW)vi) == 0;
}

std::wstring ProductName()
{
    wchar_t buf[256] = {};
    DWORD cb = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                     L"ProductName", RRF_RT_REG_SZ, nullptr, buf,
                     &cb) == ERROR_SUCCESS)
        return buf;
    return L"Windows";
}

std::wstring RequiredFilePath(const RequiredFile& f)
{
    if (!f.inWindowsDir)
        return rt::SystemFile(f.name);
    wchar_t dir[MAX_PATH] = {};
    GetWindowsDirectoryW(dir, MAX_PATH);
    return std::wstring(dir) + L"\\" + f.name;
}

// dialogs from in-memory templates like options.cpp

enum
{
    IDC_PRQ_ICON = 200,
    IDC_PRQ_TEXT = 201,
    IDC_PRQ_SKIP = 202,
    IDC_PRQ_COUNTDOWN = 203,
    IDC_PRQ_UNDERSTAND = 204,
};

const UINT_PTR kCountdownTimer = 1;
const int kCountdownSeconds = 10;
const COLORREF kCountdownColor = RGB(0, 102, 204);  // blue

struct Ctl
{
    const wchar_t* cls;
    const wchar_t* text;
    DWORD style;
    int id;
    RECT dlu;  // dialog units
};

void CreateControls(HWND dlg, const Ctl* ctls, size_t count)
{
    HFONT font = (HFONT)SendMessageW(dlg, WM_GETFONT, 0, 0);
    for (size_t i = 0; i < count; ++i)
    {
        const Ctl& c = ctls[i];
        RECT r = c.dlu;
        MapDialogRect(dlg, &r);
        HWND h = CreateWindowExW(0, c.cls, c.text, WS_CHILD | WS_VISIBLE | c.style, r.left, r.top,
                                 r.right - r.left, r.bottom - r.top, dlg, (HMENU)(INT_PTR)c.id,
                                 nullptr, nullptr);
        SendMessageW(h, WM_SETFONT, (WPARAM)font, FALSE);
    }
}

void SetWarningIcon(HWND dlg)
{
    SendDlgItemMessageW(dlg, IDC_PRQ_ICON, STM_SETICON, (WPARAM)LoadIconW(nullptr, IDI_WARNING), 0);
}

// empty DLGTEMPLATE + font, controls in WM_INITDIALOG
std::vector<WORD> BuildTemplate(const wchar_t* title, short cx, short cy)
{
    std::vector<WORD> t(sizeof(DLGTEMPLATE) / sizeof(WORD), 0);
    auto* dt = (DLGTEMPLATE*)t.data();
    dt->style = DS_MODALFRAME | DS_CENTER | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU;
    dt->cdit = 0;
    dt->cx = cx;
    dt->cy = cy;
    t.push_back(0);  // no menu
    t.push_back(0);  // default class
    for (const wchar_t* p = title; *p; ++p)
        t.push_back(*p);
    t.push_back(0);
    t.push_back(9);  // point size
    for (const wchar_t* p = L"Segoe UI"; *p; ++p)
        t.push_back(*p);
    t.push_back(0);
    return t;
}

// 1) wrong file versions
struct MismatchDlgData
{
    std::wstring text;
};

INT_PTR CALLBACK MismatchDlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        SetAppIcon(dlg);
        auto* data = (MismatchDlgData*)lParam;
        const Ctl ctls[] = {
            {L"STATIC", L"", SS_ICON, IDC_PRQ_ICON, {10, 10, 30, 30}},
            {L"STATIC", data->text.c_str(), SS_LEFT | SS_NOPREFIX, IDC_PRQ_TEXT, {40, 10, 310, 200}},
            {L"BUTTON", L"Skip version check...", BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP,
             IDC_PRQ_SKIP, {10, 210, 130, 224}},
            {L"BUTTON", L"Close", BS_DEFPUSHBUTTON | WS_TABSTOP, IDCANCEL, {260, 210, 310, 224}},
        };
        CreateControls(dlg, ctls, ARRAYSIZE(ctls));
        SetWarningIcon(dlg);
        MessageBeep(MB_ICONWARNING);
        SetFocus(GetDlgItem(dlg, IDCANCEL));
        return FALSE;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDC_PRQ_SKIP:
            EndDialog(dlg, IDC_PRQ_SKIP);
            return TRUE;
        case IDOK:
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

// 2) you sure? (10s countdown)
struct SkipDlgState
{
    int secondsLeft = kCountdownSeconds;
    HFONT countdownFont = nullptr;
};

void UpdateCountdownText(HWND dlg, int secondsLeft)
{
    wchar_t text[160];
    if (secondsLeft > 0)
        wsprintfW(text, L"Please read the warning above. \"I understand\" unlocks in %d s...",
                  secondsLeft);
    else
        lstrcpyW(text, L"You can now tick \"I understand\" and continue.");
    SetDlgItemTextW(dlg, IDC_PRQ_COUNTDOWN, text);
}

INT_PTR CALLBACK SkipDlgProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* st = (SkipDlgState*)GetWindowLongPtrW(dlg, DWLP_USER);
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        SetWindowLongPtrW(dlg, DWLP_USER, lParam);
        st = (SkipDlgState*)lParam;
        SetAppIcon(dlg);
        const Ctl ctls[] = {
            {L"STATIC", L"", SS_ICON, IDC_PRQ_ICON, {10, 10, 30, 30}},
            {L"STATIC",
             L"You are about to install RTShell on Windows files it was not made for.\r\n\r\n"
             L"RTShell locates the code it hooks in explorer.exe, twinui.dll and authui.dll "
             L"using an offset map that only matches the exact versions listed before. With "
             L"other versions:\r\n\r\n"
             L"  \x2022  some or most features may not work (Start menu, search, user "
             L"pictures...)\r\n"
             L"  \x2022  Explorer or the sign-in screen may freeze or crash\r\n"
             L"  \x2022  you may need Safe Mode to uninstall RTShell\r\n"
             L"  \x2022  problems on unsupported versions will not be fixed\r\n\r\n"
             L"Continue only if you know what you are doing.",
             SS_LEFT | SS_NOPREFIX, IDC_PRQ_TEXT, {40, 10, 310, 124}},
            {L"STATIC", L"", SS_LEFT | SS_NOPREFIX, IDC_PRQ_COUNTDOWN, {40, 130, 310, 142}},
            {L"BUTTON", L"I understand", BS_AUTOCHECKBOX | WS_TABSTOP | WS_GROUP | WS_DISABLED,
             IDC_PRQ_UNDERSTAND, {40, 148, 310, 160}},
            {L"BUTTON", L"Continue", BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP | WS_DISABLED, IDOK,
             {204, 170, 254, 184}},
            {L"BUTTON", L"Cancel", BS_DEFPUSHBUTTON | WS_TABSTOP, IDCANCEL, {260, 170, 310, 184}},
        };
        CreateControls(dlg, ctls, ARRAYSIZE(ctls));
        SetWarningIcon(dlg);

        // countdown text bold + blue
        LOGFONTW lf = {};
        GetObjectW((HFONT)SendMessageW(dlg, WM_GETFONT, 0, 0), sizeof(lf), &lf);
        lf.lfWeight = FW_BOLD;
        st->countdownFont = CreateFontIndirectW(&lf);
        if (st->countdownFont)
            SendDlgItemMessageW(dlg, IDC_PRQ_COUNTDOWN, WM_SETFONT, (WPARAM)st->countdownFont, FALSE);

        st->secondsLeft = kCountdownSeconds;
        UpdateCountdownText(dlg, st->secondsLeft);
        SetTimer(dlg, kCountdownTimer, 1000, nullptr);
        MessageBeep(MB_ICONWARNING);
        SetFocus(GetDlgItem(dlg, IDCANCEL));
        return FALSE;
    }
    case WM_TIMER:
        if (wParam == kCountdownTimer && st)
        {
            if (st->secondsLeft > 0)
                --st->secondsLeft;
            UpdateCountdownText(dlg, st->secondsLeft);
            if (st->secondsLeft == 0)
            {
                KillTimer(dlg, kCountdownTimer);
                EnableWindow(GetDlgItem(dlg, IDC_PRQ_UNDERSTAND), TRUE);
            }
            return TRUE;
        }
        break;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lParam == GetDlgItem(dlg, IDC_PRQ_COUNTDOWN))
        {
            HDC dc = (HDC)wParam;
            SetTextColor(dc, kCountdownColor);
            SetBkMode(dc, TRANSPARENT);
            return (INT_PTR)GetSysColorBrush(COLOR_BTNFACE);
        }
        break;
    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDC_PRQ_UNDERSTAND:
        {
            // continue only after countdown + box ticked
            const bool ok = st && st->secondsLeft == 0 &&
                            IsDlgButtonChecked(dlg, IDC_PRQ_UNDERSTAND) == BST_CHECKED;
            EnableWindow(GetDlgItem(dlg, IDOK), ok);
            SendMessageW(dlg, DM_SETDEFID, ok ? IDOK : IDCANCEL, 0);
            return TRUE;
        }
        case IDOK:
            if (st && st->secondsLeft == 0 &&
                IsDlgButtonChecked(dlg, IDC_PRQ_UNDERSTAND) == BST_CHECKED)
                EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        KillTimer(dlg, kCountdownTimer);
        if (st && st->countdownFont)
        {
            DeleteObject(st->countdownFont);
            st->countdownFont = nullptr;
        }
        break;
    }
    return FALSE;
}

std::wstring MismatchText(const std::vector<FileVersionMismatch>& bad)
{
    std::wstring text =
        L"RTShell cannot be installed on this PC because these files are not the versions "
        L"it was made for:\r\n\r\n";
    for (const FileVersionMismatch& m : bad)
        text += L"    \x2022  " + m.name + L":  required " + m.required + L",  this PC has " +
                (m.found.empty() ? std::wstring(L"(not found)") : m.found) +
                (m.unknown20xxx ? L" (this 20xxx one doesn't fit)" : L"") + L"\r\n";
    text +=
        L"\r\nRTShell requires these versions:\r\n";
    for (const RequiredFile& f : kRequiredFiles)
        text += std::wstring(L"    ") + f.name + L"  " + Versions(f) + L"\r\n";
    text += std::wstring(
        L"\r\nYour Windows 8.1 must be at the update level with these file versions. Uninstall "
        L"the updates that replaced them, make sure the earlier ones are installed (")
        + kHintUpdates + L"), restart and run the installer again.\r\n\r\n"
        L"Replacing the files manually is also possible, but not recommended, as it can break "
        L"your Windows installation.";
    return text;
}

bool AskToSkipVersionCheck(HWND owner, const std::vector<FileVersionMismatch>& bad)
{
    MismatchDlgData data;
    data.text = MismatchText(bad);
    std::vector<WORD> t1 = BuildTemplate(L"RTShell - unsupported file versions", 320, 232);
    std::vector<WORD> t2 = BuildTemplate(L"RTShell - skip version check?", 320, 192);
    for (;;)
    {
        const INT_PTR r1 = DialogBoxIndirectParamW(GetModuleHandleW(nullptr),
                                                   (LPCDLGTEMPLATEW)t1.data(), owner,
                                                   MismatchDlgProc, (LPARAM)&data);
        if (r1 != IDC_PRQ_SKIP)
            return false;
        SkipDlgState st;
        const INT_PTR r2 = DialogBoxIndirectParamW(GetModuleHandleW(nullptr),
                                                   (LPCDLGTEMPLATEW)t2.data(), owner,
                                                   SkipDlgProc, (LPARAM)&st);
        if (r2 == IDOK)
            return true;
        // cancel -> back to the first one
    }
}
}

bool IsWindows81(std::wstring* detected)
{
    RTL_OSVERSIONINFOEXW vi;
    if (!RealOsVersion(&vi))
    {
        if (detected)
            *detected = ProductName();
        return false;
    }
    if (detected)
    {
        wchar_t ver[64];
        wsprintfW(ver, L" (%lu.%lu.%lu)", vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber);
        *detected = ProductName() + ver;
    }
    return vi.dwMajorVersion == 6 && vi.dwMinorVersion == 3;
}

std::vector<FileVersionMismatch> RequiredFileVersionMismatches()
{
    std::vector<FileVersionMismatch> bad;
    for (const RequiredFile& f : kRequiredFiles)
    {
        const std::wstring path = RequiredFilePath(f);
        const std::wstring found = rt::ModuleFileVersion(path.c_str());
        const bool ok = found == f.version || NewerFits(f, path, found);
        rt::Log(L"prereq: %s %s (required %s) %s", path.c_str(),
                found.empty() ? L"<no version / not found>" : found.c_str(), Versions(f).c_str(),
                ok ? L"OK" : L"MISMATCH");
        if (!ok)
            bad.push_back({f.name, path, found, Versions(f),
                           f.newer && found.compare(0, 10, L"6.3.9600.2") == 0});
    }
    return bad;
}

bool CheckInstallPrerequisites(HWND owner)
{
    std::wstring os;
    if (!IsWindows81(&os))
    {
        rt::Log(L"prereq: unsupported OS: %s", os.c_str());
        const std::wstring text =
            L"RTShell can't be installed on this PC.\r\n\r\n"
#ifdef RTSHELL_X86
            L"This is the 32-bit RTShell: it works only on 32-bit Windows 8.1.\r\n"
#else
            L"RTShell works only on Windows 8.1 or Windows Server 2012 R2 (x64).\r\n"
#endif
            L"This PC is running: " + os + L".";
        MessageBoxW(owner, text.c_str(), L"RTShell - unsupported Windows version",
                    MB_OK | MB_ICONERROR);
        return false;
    }

    // hook dll bitness must match explorer
    {
        BOOL wow64 = FALSE;
        IsWow64Process(GetCurrentProcess(), &wow64);
        if (wow64)
        {
            rt::Log(L"prereq: 32-bit RTShell on 64-bit Windows");
            MessageBoxW(owner,
                        L"This is the 32-bit (x86) RTShell, but this PC runs 64-bit Windows.\r\n\r\n"
                        L"Use the x64 RTShell setup (build-64bit.cmd, build_64bit\\Release) instead.",
                        L"RTShell - wrong version", MB_OK | MB_ICONERROR);
            return false;
        }
    }

    const std::vector<FileVersionMismatch> bad = RequiredFileVersionMismatches();
    if (bad.empty())
        return true;

    if (AskToSkipVersionCheck(owner, bad))
    {
        rt::Log(L"prereq: required version check SKIPPED by the user (%u file(s) differ)",
                (unsigned)bad.size());
        return true;
    }
    rt::Log(L"prereq: install cancelled - file versions do not match");
    return false;
}
}
