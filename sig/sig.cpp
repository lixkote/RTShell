#include "sig/sig.h"
#include "common/rt_common.h"

#include <shlwapi.h>
#include <string>
#include <sstream>
#include <cwctype>

namespace rt::sig
{
Pattern Parse(const char* ida)
{
    Pattern p;
    for (const char* s = ida; *s;)
    {
        if (*s == ' ')
        {
            ++s;
            continue;
        }
        if (s[0] == '?')
        {
            p.bytes.push_back(0);
            p.mask.push_back(false);
            s += (s[1] == '?') ? 2 : 1;
            continue;
        }
        auto hex = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        const int hi = hex(s[0]);
        const int lo = hex(s[1]);
        if (hi < 0 || lo < 0)
            break;  // malformed
        p.bytes.push_back((uint8_t)((hi << 4) | lo));
        p.mask.push_back(true);
        s += 2;
    }
    return p;
}

// only scan code sections
struct CodeRange
{
    uint8_t* begin;
    uint8_t* end;
};

static std::vector<CodeRange> ExecutableRanges(HMODULE module)
{
    std::vector<CodeRange> ranges;
    auto base = reinterpret_cast<uint8_t*>(module);
    auto dos = reinterpret_cast<PIMAGE_DOS_HEADER>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return ranges;
    auto nt = reinterpret_cast<PIMAGE_NT_HEADERS>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return ranges;

    auto sec = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
    {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE))
            continue;
        const DWORD size = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        ranges.push_back({base + sec->VirtualAddress, base + sec->VirtualAddress + size});
    }
    return ranges;
}

static uint8_t* ScanRange(uint8_t* begin, uint8_t* end, const Pattern& p)
{
    const size_t n = p.bytes.size();
    if (n == 0 || (size_t)(end - begin) < n)
        return nullptr;
    uint8_t* last = end - n;
    for (uint8_t* cur = begin; cur <= last; ++cur)
    {
        size_t i = 0;
        for (; i < n; ++i)
        {
            if (p.mask[i] && cur[i] != p.bytes[i])
                break;
        }
        if (i == n)
            return cur;
    }
    return nullptr;
}

uint8_t* Find(HMODULE module, const Pattern& pattern)
{
    for (const auto& r : ExecutableRanges(module))
    {
        if (uint8_t* hit = ScanRange(r.begin, r.end, pattern))
            return hit;
    }
    return nullptr;
}

uint8_t* Find(HMODULE module, const char* ida)
{
    return Find(module, Parse(ida));
}

uint8_t* FollowRel32(uint8_t* at)
{
    if (!at)
        return nullptr;
    const uint8_t op = *at;
    if (op != 0xE8 && op != 0xE9)
        return nullptr;
    const int32_t rel = *reinterpret_cast<int32_t*>(at + 1);
    return at + 5 + rel;
}

uint8_t* FollowRipRel(uint8_t* operandAt, int instrEnd)
{
    if (!operandAt)
        return nullptr;
    const int32_t disp = *reinterpret_cast<int32_t*>(operandAt);
    return operandAt + (instrEnd - 0) + disp;  // instrEnd = operand start -> next insn
}

static std::wstring Widen(const std::string& s)
{
    if (s.empty())
        return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

static std::wstring UpperW(std::wstring s)
{
    for (wchar_t& c : s)
        c = (wchar_t)towupper(c);
    return s;
}

void RvaMap::LoadFromText(const char* text, size_t len)
{
    std::string buf(text, len);
    std::istringstream in(buf);
    std::string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty() || line[0] == '#')
            continue;

        // <module> <guid> <age> <name> <rva-hex> [pattern]
        std::istringstream ls(line);
        std::string module, guid, name, rvahex;
        unsigned age = 0;
        if (!(ls >> module >> guid >> age >> name >> rvahex))
            continue;

        Entry e;
        e.module = Widen(module);
        e.guid = UpperW(Widen(guid));
        e.age = age;
        e.name = name;
        e.rva = (uint32_t)strtoul(rvahex.c_str(), nullptr, 16);
        ls >> e.pattern;
        if (e.rva)
            m_entries.push_back(std::move(e));
    }
}

void RvaMap::LoadFromResources(HMODULE resourceModule)
{
    // second one is for the 20xxx files, the guid decides which entries get used
    for (const wchar_t* name : {L"RVAMAP", L"RVAMAP20XXX"})
    {
        HRSRC rs = FindResourceW(resourceModule, name, RT_RCDATA);
        HGLOBAL hg = rs ? LoadResource(resourceModule, rs) : nullptr;
        if (!hg)
            continue;
        const DWORD size = SizeofResource(resourceModule, rs);
        const char* data = reinterpret_cast<const char*>(LockResource(hg));
        if (data && size)
            LoadFromText(data, size);
    }
}

bool ReadModuleCodeView(HMODULE module, std::wstring* guidBraces, uint32_t* age)
{
    auto base = reinterpret_cast<uint8_t*>(module);
    auto dos = reinterpret_cast<PIMAGE_DOS_HEADER>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return false;
    auto nt = reinterpret_cast<PIMAGE_NT_HEADERS>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return false;

    const IMAGE_DATA_DIRECTORY& dir =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
    if (!dir.VirtualAddress || dir.Size < sizeof(IMAGE_DEBUG_DIRECTORY))
        return false;

    auto dbg = reinterpret_cast<PIMAGE_DEBUG_DIRECTORY>(base + dir.VirtualAddress);
    const DWORD count = dir.Size / sizeof(IMAGE_DEBUG_DIRECTORY);
    for (DWORD i = 0; i < count; ++i)
    {
        if (dbg[i].Type != IMAGE_DEBUG_TYPE_CODEVIEW || !dbg[i].AddressOfRawData)
            continue;
        auto cv = base + dbg[i].AddressOfRawData;
        if (memcmp(cv, "RSDS", 4) != 0)
            continue;
        // RSDS: 4 sig | 16 guid | 4 age | name
        const DWORD d1 = *reinterpret_cast<DWORD*>(cv + 4);
        const WORD d2 = *reinterpret_cast<WORD*>(cv + 8);
        const WORD d3 = *reinterpret_cast<WORD*>(cv + 10);
        const uint8_t* d4 = cv + 12;
        const uint32_t a = *reinterpret_cast<uint32_t*>(cv + 20);
        wchar_t buf[48];
        wsprintfW(buf, L"{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", d1, d2, d3,
                  d4[0], d4[1], d4[2], d4[3], d4[4], d4[5], d4[6], d4[7]);
        if (guidBraces)
            *guidBraces = UpperW(buf);
        if (age)
            *age = a;
        return true;
    }
    return false;
}

// one hit or nothing, two hits = no idea which one
static uint8_t* FindOnly(const std::vector<CodeRange>& ranges, const Pattern& p)
{
    const size_t n = p.bytes.size();
    size_t a = 0;  // 4 known bytes to look for first, way faster
    while (a + 4 <= n && !(p.mask[a] && p.mask[a + 1] && p.mask[a + 2] && p.mask[a + 3]))
        ++a;
    if (a + 4 > n)
        return nullptr;
    DWORD key;
    memcpy(&key, &p.bytes[a], 4);

    uint8_t* only = nullptr;
    for (const CodeRange& r : ranges)
    {
        if ((size_t)(r.end - r.begin) < n)
            continue;
        for (uint8_t* cur = r.begin; cur <= r.end - n; ++cur)
        {
            if (*reinterpret_cast<const UNALIGNED DWORD*>(cur + a) != key)
                continue;
            size_t i = 0;
            while (i < n && (!p.mask[i] || cur[i] == p.bytes[i]))
                ++i;
            if (i < n)
                continue;
            if (only)
                return nullptr;
            only = cur;
        }
    }
    return only;
}

// from the modules own resource, GetFileVersionInfo would go through our LoadLibrary hook
static bool Is20xxx(HMODULE module)
{
    HRSRC rs = FindResourceW(module, MAKEINTRESOURCEW(VS_VERSION_INFO), (LPCWSTR)RT_VERSION);
    HGLOBAL hg = rs ? LoadResource(module, rs) : nullptr;
    const BYTE* d = hg ? (const BYTE*)LockResource(hg) : nullptr;
    const DWORD size = d ? SizeofResource(module, rs) : 0;
    for (DWORD i = 0; i + sizeof(VS_FIXEDFILEINFO) <= size; i += 4)
    {
        auto fi = reinterpret_cast<const VS_FIXEDFILEINFO*>(d + i);
        if (fi->dwSignature == VS_FFI_SIGNATURE)
            return fi->dwFileVersionMS == MAKELONG(3, 6) && HIWORD(fi->dwFileVersionLS) == 9600 &&
                   LOWORD(fi->dwFileVersionLS) >= 20000;
    }
    return false;
}

// unknown guid: find everything once, before any hooks change the code, and keep it under that guid
bool RvaMap::Learn(HMODULE module, const wchar_t* moduleName, const std::wstring& guid, bool any) const
{
    auto state = [&](bool* complete) {
        for (const auto& l : m_learned)
            if (l.guid == guid && _wcsicmp(l.module.c_str(), moduleName) == 0)
            {
                *complete = l.complete;
                return true;
            }
        for (const auto& e : m_entries)
            if (e.guid == guid && _wcsicmp(e.module.c_str(), moduleName) == 0)
            {
                *complete = true;
                return true;
            }
        return false;
    };
    bool complete = false;
    AcquireSRWLockShared(&m_lock);
    const bool known = state(&complete);
    ReleaseSRWLockShared(&m_lock);
    if (known)
        return complete;
    if (!any && !Is20xxx(module))
        return false;

    AcquireSRWLockExclusive(&m_lock);
    if (!state(&complete))
    {
        const auto ranges = ExecutableRanges(module);
        std::vector<Entry> found;
        unsigned total = 0;
        for (const auto& e : m_entries)
        {
            if (e.pattern.empty() || _wcsicmp(e.module.c_str(), moduleName) != 0)
                continue;
            ++total;
            // ** = operand with the address, the rest is the function itself
            std::string text = e.pattern;
            const size_t op = text.find('*');
            for (char& c : text)
                if (c == '*')
                    c = '?';
            uint8_t* hit = FindOnly(ranges, Parse(text.c_str()));
            if (hit && op != std::string::npos)
            {
                uint8_t* at = hit + op / 2;
#ifdef RTSHELL_X86
                hit = *reinterpret_cast<uint8_t**>(at);
#else
                hit = FollowRipRel(at, 4);
#endif
            }
            if (!hit)
            {
                rt::Log(L"[sig] %S not found by pattern in %s %s", e.name.c_str(), moduleName, guid.c_str());
                continue;
            }
            Entry n = e;
            n.guid = guid;
            n.rva = (uint32_t)(hit - reinterpret_cast<uint8_t*>(module));
            n.pattern.clear();
            found.push_back(std::move(n));
        }
        complete = total && found.size() == total;
        rt::Log(L"[sig] %s %s isnt in the map, patterns found %u/%u", moduleName, guid.c_str(),
                (unsigned)found.size(), total);
        m_entries.insert(m_entries.end(), found.begin(), found.end());
        m_learned.push_back({moduleName, guid, complete});
    }
    ReleaseSRWLockExclusive(&m_lock);
    return complete;
}

bool RvaMap::Fits(HMODULE module, const wchar_t* moduleName) const
{
    std::wstring guid;
    return ReadModuleCodeView(module, &guid, nullptr) && Learn(module, moduleName, guid, true);
}

uint8_t* RvaMap::Resolve(HMODULE module, const wchar_t* moduleName, const char* logicalName) const
{
    std::wstring guid;
    uint32_t age = 0;
    if (!ReadModuleCodeView(module, &guid, &age))
        return nullptr;
    Learn(module, moduleName, guid, false);

    uint8_t* hit = nullptr;
    AcquireSRWLockShared(&m_lock);
    // guid only, age is just a rebuild counter
    for (const auto& e : m_entries)
    {
        if (_wcsicmp(e.module.c_str(), moduleName) == 0 && e.guid == guid &&
            e.name == logicalName)
        {
            hit = reinterpret_cast<uint8_t*>(module) + e.rva;
            break;
        }
    }
    ReleaseSRWLockShared(&m_lock);
    return hit;
}

uint8_t* ResolveTarget(HMODULE module, const RvaMap& map, const Target& target)
{
    if (uint8_t* fromMap = map.Resolve(module, target.moduleName, target.logicalName))
    {
        rt::Log(L"[sig] %S resolved from RVA map", target.logicalName);
        return fromMap;
    }

    for (const char* const* pp = target.patterns; pp && *pp; ++pp)
    {
        uint8_t* hit = Find(module, *pp);
        if (!hit)
            continue;
        if (target.followFirstCall)
        {
            // pattern ends on or right before a rel32 call
            uint8_t* call = hit;
            while (*call != 0xE8 && call < hit + 32)
                ++call;
            if (uint8_t* dest = FollowRel32(call))
                hit = dest;
        }
        else
        {
            hit += target.patternToPrologue;
        }
        rt::Log(L"[sig] %S resolved by pattern at +0x%IX", target.logicalName,
                (size_t)(hit - reinterpret_cast<uint8_t*>(module)));
        return hit;
    }

    std::wstring guid;
    uint32_t age = 0;
    ReadModuleCodeView(module, &guid, &age);
    // guid/age for the log (symbol server path: <name>.pdb/<GUID no braces/dashes><age>/<name>.pdb)
    rt::Log(L"[sig] %S NOT FOUND (%s %s age %u)", target.logicalName, target.moduleName,
            guid.empty() ? L"<no codeview>" : guid.c_str(), age);
    return nullptr;
}
}
