#include "common/rt_payload.h"
#include "common/rt_common.h"

#include <MinHook.h>

namespace rt
{
static bool g_mhReady = false;

bool HookInit()
{
    if (g_mhReady)
        return true;
    const MH_STATUS st = MH_Initialize();
    g_mhReady = (st == MH_OK || st == MH_ERROR_ALREADY_INITIALIZED);
    if (!g_mhReady)
        Log(L"MH_Initialize failed: %d", st);
    return g_mhReady;
}

void HookShutdown()
{
    if (!g_mhReady)
        return;
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
    g_mhReady = false;
}

bool Hook(void* target, void* detour, void** original)
{
    if (!target || !g_mhReady)
        return false;
    {
        // prologue already a jmp = someone else patched it first
        const BYTE* b = (const BYTE*)target;
        if (b[0] == 0xE9 || b[0] == 0xEB || (b[0] == 0xFF && b[1] == 0x25) ||
            (b[0] == 0x48 && b[1] == 0xB8) || (b[0] == 0x68 && b[5] == 0xC3))
            Log(L"hook target %p is already patched by something else: %02X %02X %02X %02X %02X %02X %02X %02X",
                target, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
    }
    MH_STATUS st = MH_CreateHook(target, detour, original);
    if (st != MH_OK)
    {
        Log(L"MH_CreateHook(%p) failed: %d", target, st);
        return false;
    }
    st = MH_EnableHook(target);
    if (st != MH_OK)
    {
        Log(L"MH_EnableHook(%p) failed: %d", target, st);
        return false;
    }
    return true;
}

bool HookTarget(HMODULE module, const rt::sig::Target& target, void* detour, void** original)
{
    uint8_t* addr = rt::sig::ResolveTarget(module, Map(), target);
    if (!addr)
        return false;
    return Hook(addr, detour, original);
}

void* Resolve(HMODULE module, const rt::sig::Target& target)
{
    return rt::sig::ResolveTarget(module, Map(), target);
}

bool HookEnableAll()
{
    return g_mhReady && MH_EnableHook(MH_ALL_HOOKS) == MH_OK;
}

bool HookDisableAll()
{
    return g_mhReady && MH_DisableHook(MH_ALL_HOOKS) == MH_OK;
}

static rt::sig::RvaMap g_map;
static INIT_ONCE g_mapOnce = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK LoadMapOnce(PINIT_ONCE, PVOID, PVOID*)
{
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)&LoadMapOnce, &self);
    if (self)
        g_map.LoadFromResources(self);
    return TRUE;
}

const rt::sig::RvaMap& Map()
{
    InitOnceExecuteOnce(&g_mapOnce, LoadMapOnce, nullptr, nullptr);
    return g_map;
}

void OnModuleLoaded(HMODULE module, const wchar_t* path)
{
    if (!module || !path)
        return;
    const wchar_t* leaf = path;
    for (const wchar_t* p = path; *p; ++p)
        if (*p == L'\\' || *p == L'/')
            leaf = p + 1;
    UserTile_OnModule(module, leaf);
    TaskbarTab_OnModule(module, leaf);
}
}
