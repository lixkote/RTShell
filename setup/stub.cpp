// installer stub, the wizard glues the payload onto a copy

#include "setup/setup.h"
#include "common/rt_common.h"

#include <windows.h>
#include <commctrl.h>  // TaskDialogIndirect (comctl32 v6)
#include <shlwapi.h>
#include <shlobj.h>
#include <string>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "comctl32.lib")

namespace
{
const int ID_ADVANCED = 200;

HRESULT CALLBACK ConfirmCallback(HWND hwnd, UINT msg, WPARAM wParam, LPARAM, LONG_PTR data)
{
    if (msg == TDN_CREATED)
        setup::SetAppIcon(hwnd);
    if (msg == TDN_BUTTON_CLICKED && wParam == ID_ADVANCED)
    {
        setup::ShowAdvancedSettings(hwnd, (setup::InstallOptions*)data);
        return S_FALSE;  // keep the confirmation open
    }
    return S_OK;
}

// install / advanced settings / cancel, false = cancelled
bool Confirm(setup::InstallOptions* opts)
{
    const TASKDIALOG_BUTTON buttons[] = {
        {IDOK, L"Install"},
        {ID_ADVANCED, L"Advanced settings\x2026"},
    };
    TASKDIALOGCONFIG tdc = {sizeof(tdc)};
    tdc.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    tdc.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    tdc.pszWindowTitle = L"RTShell";
    tdc.pszMainIcon = TD_INFORMATION_ICON;
    tdc.pszMainInstruction = L"Install RTShell on this PC?";
    tdc.pszContent =
        L"This will install RTShell and turn on the Start Menu. You can use Advanced settings "
        L"to leave out features like rounded user pictures or automatic coloring.";
    tdc.pButtons = buttons;
    tdc.cButtons = ARRAYSIZE(buttons);
    tdc.nDefaultButton = IDOK;
    tdc.pfCallback = ConfirmCallback;
    tdc.lpCallbackData = (LONG_PTR)opts;
    int pressed = 0;
    if (SUCCEEDED(TaskDialogIndirect(&tdc, &pressed, nullptr, nullptr)))
        return pressed == IDOK;
    // no comctl32 v6, plain confirm with defaults
    return MessageBoxW(nullptr, L"Install RTShell on this PC?", L"RTShell",
                       MB_OKCANCEL | MB_ICONQUESTION) == IDOK;
}
}

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    rt::LogInit(L"rtshell-stub");

    std::wstring self;
    uint64_t offset = 0;
    if (!setup::PayloadFindInSelf(&self, &offset))
    {
        MessageBoxW(nullptr,
                    L"This is the RTShell installer stub without any files.\r\n\r\n"
                    L"Run the RTShell Installer to create a complete installer.",
                    L"RTShell", MB_OK | MB_ICONINFORMATION);
        return 1;
    }

    if (!setup::CheckInstallPrerequisites(nullptr))
        return 3;

    setup::InstallOptions opts;
    if (!Confirm(&opts))
        return 0;

    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dest = std::wstring(tmp) + L"RTShell-payload";
    SHCreateDirectoryExW(nullptr, dest.c_str(), nullptr);

    if (!setup::PayloadUnpackTo(self, offset, dest))
    {
        MessageBoxW(nullptr, L"Could not unpack the installer payload :(", L"RTShell",
                    MB_OK | MB_ICONERROR);
        return 2;
    }

    // payload root = assets\ + the two bins
    std::wstring log;
    setup::InstallFrom(dest, dest, opts, &log);
    rt::LogShutdown();
    setup::FinishInstall(nullptr, log);
    return 0;
}
