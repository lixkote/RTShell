// round avatars + no logon hover border like rtu3

#include "common/rt_common.h"
#include "common/rt_payload.h"

#include <shlwapi.h>
#include <cstdint>
#include <cmath>
#include <vector>

namespace
{
uint32_t CircleCoverage(int x, int y, int size)
{
    const double r = (size - 2) / 2.0;
    const double dx0 = x + 0.5 - r;
    const double dy0 = y + 0.5 - r;
    const double d = sqrt(dx0 * dx0 + dy0 * dy0);
    if (d <= r - 1.0)
        return 255;
    if (d >= r + 1.0)
        return 0;
    const int ss = 8;
    int inside = 0;
    for (int j = 0; j < ss; j++)
        for (int i = 0; i < ss; i++)
        {
            const double sx = x + (i + 0.5) / ss - r;
            const double sy = y + (j + 0.5) / ss - r;
            if (sx * sx + sy * sy <= r * r)
                inside++;
        }
    return (uint32_t)((inside * 255 + (ss * ss) / 2) / (ss * ss));
}

bool g_straightAlpha = false;

uint32_t ApplyCoverage(uint32_t p, uint32_t cov, bool premultiply)
{
    const uint32_t a = (((p >> 24) & 0xFF) * cov + 127) / 255;
    if (!premultiply)
        return (a << 24) | (p & 0x00FFFFFFu);
    const uint32_t r = (((p >> 16) & 0xFF) * a + 127) / 255;
    const uint32_t g = (((p >> 8) & 0xFF) * a + 127) / 255;
    const uint32_t b = ((p & 0xFF) * a + 127) / 255;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

uint32_t SampleBilinear(const uint32_t* src, int stride, int w, int h, double u, double v)
{
    u = u < 0 ? 0 : (u > w - 1 ? w - 1 : u);
    v = v < 0 ? 0 : (v > h - 1 ? h - 1 : v);
    const int x0 = (int)u, y0 = (int)v;
    const int x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < h ? y0 + 1 : y0;
    const double fx = u - x0, fy = v - y0;
    const int xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1};
    const double wt[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
    double A = 0, R = 0, G = 0, B = 0;
    for (int i = 0; i < 4; ++i)
    {
        const uint32_t p = src[(size_t)ys[i] * stride + xs[i]];
        const double a = ((p >> 24) & 0xFF) * wt[i];
        A += a;
        R += ((p >> 16) & 0xFF) * a;
        G += ((p >> 8) & 0xFF) * a;
        B += (p & 0xFF) * a;
    }
    if (A <= 0.0)
        return 0;
    auto c = [](double x) { return (uint32_t)(x < 0 ? 0 : (x > 255 ? 255 : x + 0.5)); };
    return (c(A) << 24) | (c(R / A) << 16) | (c(G / A) << 8) | c(B / A);
}

// draw into the circle like rt, masking left it 1px off
void MakeCircularPixels(const uint32_t* src, int srcW, int srcH, uint32_t* dst, int size,
                        bool premultiply)
{
    const double diameter = size - 2;
    const double scale = size / diameter;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
        {
            const uint32_t cov = CircleCoverage(x, y, size);
            if (!cov)
            {
                dst[(size_t)y * size + x] = 0;
                continue;
            }
            const uint32_t s =
                SampleBilinear(src, srcW, srcW < size ? srcW : size, srcH < size ? srcH : size,
                               (x + 0.5) * scale - 0.5, (y + 0.5) * scale - 0.5);
            dst[(size_t)y * size + x] = ApplyCoverage(s, cov, premultiply);
        }
}

HBITMAP CreateCircularBitmap(HBITMAP hSrc)
{
    if (!hSrc)
        return nullptr;
    BITMAP bm = {};
    if (!GetObjectW(hSrc, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0)
        return nullptr;
    const int size = bm.bmWidth < bm.bmHeight ? bm.bmWidth : bm.bmHeight;
    if (size <= 2 || size > 4096)
        return nullptr;

    std::vector<uint32_t> src((size_t)bm.bmWidth * bm.bmHeight);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = bm.bmWidth;
    bi.bmiHeader.biHeight = -bm.bmHeight;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    HDC hdc = CreateCompatibleDC(nullptr);
    if (!hdc)
        return nullptr;
    const int lines = GetDIBits(hdc, hSrc, 0, bm.bmHeight, src.data(), &bi, DIB_RGB_COLORS);
    DeleteDC(hdc);
    if (lines != bm.bmHeight)
        return nullptr;

    bool anyAlpha = false;
    for (uint32_t p : src)
        if (p >> 24)
        {
            anyAlpha = true;
            break;
        }
    if (!anyAlpha)
        for (uint32_t& p : src)
            p |= 0xFF000000u;

    BITMAPINFO bo = {};
    bo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bo.bmiHeader.biWidth = size;
    bo.bmiHeader.biHeight = -size;
    bo.bmiHeader.biPlanes = 1;
    bo.bmiHeader.biBitCount = 32;
    bo.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hOut = CreateDIBSection(nullptr, &bo, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hOut || !bits)
    {
        if (hOut)
            DeleteObject(hOut);
        return nullptr;
    }
    MakeCircularPixels(src.data(), bm.bmWidth, bm.bmHeight, (uint32_t*)bits, size, !g_straightAlpha);
    GdiFlush();
    return hOut;
}

void MakeCircularInPlace(HBITMAP* phbm)
{
    HBITMAP circ = CreateCircularBitmap(*phbm);
    if (circ)
    {
        DeleteObject(*phbm);
        *phbm = circ;
    }
}

enum : UINT_PTR { kGateNone = 0, kGateTile = 1, kGateFlyout = 2 };
DWORD g_gateTls = TLS_OUT_OF_INDEXES;

UINT_PTR GateGet()
{
    if (g_gateTls == TLS_OUT_OF_INDEXES)
        return kGateNone;
    const DWORD err = GetLastError();
    const UINT_PTR v = (UINT_PTR)TlsGetValue(g_gateTls);
    SetLastError(err);
    return v;
}
void GateSet(UINT_PTR v)
{
    if (g_gateTls == TLS_OUT_OF_INDEXES)
        return;
    const DWORD err = GetLastError();
    TlsSetValue(g_gateTls, (LPVOID)v);
    SetLastError(err);
}
struct GateScope
{
    UINT_PTR prev;
    explicit GateScope(UINT_PTR v) : prev(GateGet()) { GateSet(v); }
    ~GateScope() { GateSet(prev); }
};

// x86: CreateWicImageTile got fastcalled in all 3 modules, ConvertWICBitmapToHBITMAP is stdcall
using CreateWicImageTile_t = long(RT_FASTCALL*)(const unsigned short*, unsigned int, void**);
using ConvertWICBitmapToHBITMAP_t = long(RT_STDCALL*)(void*, void*, HBITMAP*);

struct ModuleHooks
{
    CreateWicImageTile_t origCreate = nullptr;
    ConvertWICBitmapToHBITMAP_t origConvert = nullptr;
};
// 0 twinui, 1 usercpl, 2 authui
ModuleHooks g_mod[3];

const wchar_t* const kModNames[3] = {L"twinui", L"usercpl", L"authui"};

template <int N>
long RT_FASTCALL HookCreate(const unsigned short* path, unsigned int size, void** ppElement)
{
    static volatile LONG s_n = 0;
    if (InterlockedIncrement(&s_n) <= 4)
        rt::Log(L"[%s] CreateWicImageTile size=%u", kModNames[N], size);
    GateScope gate(kGateTile);
    return g_mod[N].origCreate(path, size, ppElement);
}

template <int N>
long RT_STDCALL HookConvert(void* factory, void* source, HBITMAP* phbm)
{
    const long hr = g_mod[N].origConvert(factory, source, phbm);
    if (GateGet() == kGateTile && hr >= 0 && phbm && *phbm)
    {
        MakeCircularInPlace(phbm);
        static volatile LONG s_n = 0;
        if (InterlockedIncrement(&s_n) <= 4)
            rt::Log(L"[%s] tile bitmap made circular", kModNames[N]);
    }
    return hr;
}

using SetUserTileImage_t = void(RT_THISCALL*)(void* RT_EDX, void*);
SetUserTileImage_t pOrigSetUserTileImage = nullptr;
void RT_THISCALL Hook_SetUserTileImage(void* self RT_EDX, void* element)
{
    GateScope gate(kGateFlyout);
    pOrigSetUserTileImage(self RT_EDX_ARG, element);
}

using CopyImage_t = HANDLE(WINAPI*)(HANDLE, UINT, int, int, UINT);
CopyImage_t pOrigCopyImage = nullptr;
HANDLE WINAPI Hook_CopyImage(HANDLE h, UINT type, int cx, int cy, UINT flags)
{
    HANDLE result = pOrigCopyImage(h, type, cx, cy, flags);
    if (result && type == IMAGE_BITMAP && GateGet() == kGateFlyout)
    {
        HBITMAP hbm = (HBITMAP)result;
        MakeCircularInPlace(&hbm);
        result = hbm;
    }
    return result;
}

using LogonTileConfigure_t = long(RT_THISCALL*)(void* RT_EDX, void*, void*, void*, void*, const void*, bool);
LogonTileConfigure_t pOrigLogonConfigure = nullptr;
bool g_hideLogonBorder = true;

void HideBorderElement(void* element)
{
    // dui70: StrToID is winapi, Element members are thiscall on x86
    using StrToID_t = unsigned short(WINAPI*)(const WCHAR*);
    using FindDescendent_t = void*(RT_THISCALL*)(void* RT_EDX, unsigned short);
    using SetVisible_t = long(RT_THISCALL*)(void* RT_EDX, bool);
    static StrToID_t strToId = nullptr;
    static FindDescendent_t findDesc = nullptr;
    static SetVisible_t setVis = nullptr;
    if (!strToId)
    {
        HMODULE dui = GetModuleHandleW(L"dui70.dll");
        if (!dui)
            return;
        strToId = (StrToID_t)GetProcAddress(dui, "StrToID");
#ifdef RTSHELL_X86
        findDesc = (FindDescendent_t)GetProcAddress(dui, "?FindDescendent@Element@DirectUI@@QAEPAV12@G@Z");
        setVis = (SetVisible_t)GetProcAddress(dui, "?SetVisible@Element@DirectUI@@QAEJ_N@Z");
#else
        findDesc = (FindDescendent_t)GetProcAddress(dui, "?FindDescendent@Element@DirectUI@@QEAAPEAV12@G@Z");
        setVis = (SetVisible_t)GetProcAddress(dui, "?SetVisible@Element@DirectUI@@QEAAJ_N@Z");
#endif
    }
    if (!strToId || !findDesc || !setVis)
        return;
    void* border = findDesc(element RT_EDX_ARG, strToId(L"BorderElement"));
    if (border)
        setVis(border RT_EDX_ARG, false);
}

long RT_THISCALL Hook_LogonConfigure(void* self RT_EDX, void* a, void* b, void* c, void* d,
                                     const void* e, bool f)
{
    const long hr = pOrigLogonConfigure(self RT_EDX_ARG, a, b, c, d, e, f);
    if (hr >= 0 && self && g_hideLogonBorder)
        HideBorderElement(self);
    return hr;
}

// start screen tile was built before us, poke it once to redraw round
using UserTileOnPropChanged_t = void(RT_THISCALL*)(void* RT_EDX, const void*, int, void*, void*);
using UserTileChangeCallback_t = void(RT_STDCALL*)(void*);
UserTileOnPropChanged_t pOrigUserTileOnPropChanged = nullptr;
UserTileChangeCallback_t pUserTileChangeCallback = nullptr;

SRWLOCK g_refreshLock = SRWLOCK_INIT;
void* g_refreshed[16] = {};
void* g_pending[16] = {};
int g_refreshedCount = 0;
UINT_PTR g_refreshTimer = 0;

bool CallChangeCallback(void* tile)
{
    __try
    {
        pUserTileChangeCallback(tile);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

void CALLBACK RefreshTimerProc(HWND, UINT, UINT_PTR id, DWORD)
{
    KillTimer(nullptr, id);
    void* todo[16];
    int n = 0;
    AcquireSRWLockExclusive(&g_refreshLock);
    for (void*& p : g_pending)
        if (p)
        {
            todo[n++] = p;
            p = nullptr;
        }
    g_refreshTimer = 0;
    ReleaseSRWLockExclusive(&g_refreshLock);
    for (int i = 0; i < n; i++)
    {
        const bool ok = CallChangeCallback(todo[i]);
        rt::Log(L"UserTile %p refreshed: %s", todo[i], ok ? L"ok" : L"EXCEPTION");
    }
}

void RT_THISCALL Hook_UserTileOnPropChanged(void* self RT_EDX, const void* prop, int idx,
                                            void* oldV, void* newV)
{
    pOrigUserTileOnPropChanged(self RT_EDX_ARG, prop, idx, oldV, newV);
    if (!self || !pUserTileChangeCallback)
        return;

    AcquireSRWLockExclusive(&g_refreshLock);
    bool known = false;
    for (int i = 0; i < g_refreshedCount; i++)
        if (g_refreshed[i] == self)
            known = true;
    if (!known && g_refreshedCount < (int)ARRAYSIZE(g_refreshed))
    {
        g_refreshed[g_refreshedCount++] = self;
        for (void*& p : g_pending)
            if (!p)
            {
                p = self;
                break;
            }
        // fires on the tiles ui thread after the current prop notification is done
        if (!g_refreshTimer)
            g_refreshTimer = SetTimer(nullptr, 0, 100, RefreshTimerProc);
    }
    ReleaseSRWLockExclusive(&g_refreshLock);
}

volatile LONG g_hookedTwinui = 0, g_hookedUsercpl = 0, g_hookedAuthui = 0;
bool g_up = false;
volatile bool g_enabled = false;

void HookTwinui(HMODULE m)
{
    if (InterlockedCompareExchange(&g_hookedTwinui, 1, 0) != 0)
        return;
    pUserTileChangeCallback =
        (UserTileChangeCallback_t)rt::Resolve(m, rt::patterns::kUserTile_ChangeCallback);
    if (pUserTileChangeCallback)
        rt::HookTarget(m, rt::patterns::kUserTile_OnPropertyChanged,
                       (void*)Hook_UserTileOnPropChanged, (void**)&pOrigUserTileOnPropChanged);
    rt::HookTarget(m, rt::patterns::kCreateWicImageTile_twinui, (void*)HookCreate<0>,
                   (void**)&g_mod[0].origCreate);
    rt::HookTarget(m, rt::patterns::kConvertWicBitmap_twinui, (void*)HookConvert<0>,
                   (void**)&g_mod[0].origConvert);
    rt::HookTarget(m, rt::patterns::kUserTileFlyout_SetUserTileImage, (void*)Hook_SetUserTileImage,
                   (void**)&pOrigSetUserTileImage);
}
void HookUsercpl(HMODULE m)
{
    if (InterlockedCompareExchange(&g_hookedUsercpl, 1, 0) != 0)
        return;
    rt::HookTarget(m, rt::patterns::kCreateWicImageTile_usercpl, (void*)HookCreate<1>,
                   (void**)&g_mod[1].origCreate);
    rt::HookTarget(m, rt::patterns::kConvertWicBitmap_usercpl, (void*)HookConvert<1>,
                   (void**)&g_mod[1].origConvert);
}
void HookAuthui(HMODULE m)
{
    if (InterlockedCompareExchange(&g_hookedAuthui, 1, 0) != 0)
        return;
    rt::Log(L"UserTile: hooking authui.dll at %p", m);
    rt::HookTarget(m, rt::patterns::kCreateWicImageTile_authui, (void*)HookCreate<2>,
                   (void**)&g_mod[2].origCreate);
    rt::HookTarget(m, rt::patterns::kConvertWicBitmap_authui, (void*)HookConvert<2>,
                   (void**)&g_mod[2].origConvert);
    rt::HookTarget(m, rt::patterns::kLogonTileConfigure, (void*)Hook_LogonConfigure,
                   (void**)&pOrigLogonConfigure);
}
}

namespace rt
{
void UserTile_OnModule(HMODULE module, const wchar_t* leaf)
{
    if (!g_enabled)
        return;
    if (_wcsicmp(leaf, L"twinui.dll") == 0)
        HookTwinui(module);
    else if (_wcsicmp(leaf, L"usercpl.dll") == 0)
        HookUsercpl(module);
    else if (_wcsicmp(leaf, L"authui.dll") == 0)
        HookAuthui(module);
}

bool Feature_UserTile_Init()
{
    if (g_up)
        return true;

    DWORD v = 0;
    if (RegReadDword(HKEY_CURRENT_USER, kRTShellKey, L"UserTileStraightAlpha", &v))
        g_straightAlpha = v != 0;
    if (RegReadDword(HKEY_CURRENT_USER, kRTShellKey, L"HideLogonBorder", &v))
        g_hideLogonBorder = v != 0;

    if (g_gateTls == TLS_OUT_OF_INDEXES)
        g_gateTls = TlsAlloc();
    g_enabled = true;

    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    void* copyImage = user32 ? (void*)GetProcAddress(user32, "CopyImage") : nullptr;
    if (copyImage)
        Hook(copyImage, (void*)Hook_CopyImage, (void**)&pOrigCopyImage);

    static const wchar_t* const names[] = {L"twinui.dll", L"usercpl.dll", L"authui.dll"};
    for (const wchar_t* n : names)
    {
        HMODULE h = GetModuleHandleW(n);
        if (h)
            UserTile_OnModule(h, n);
    }
    g_up = true;
    return true;
}

void Feature_UserTile_Uninit()
{
    g_up = false;
}
}
