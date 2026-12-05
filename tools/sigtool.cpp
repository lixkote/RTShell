// dev tool: rtshell-sigtool <module> <binary> <targets.tsv> [sympath] > out.txt

#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <map>

#pragma comment(lib, "dbghelp.lib")

namespace
{
struct Target
{
    std::string logical;
    std::string mangled;
};

bool ReadCodeView(const wchar_t* path, std::string* guid, DWORD* age)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    HANDLE map = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
    BYTE* base = map ? (BYTE*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : nullptr;
    bool ok = false;
    if (base)
    {
        auto dos = (PIMAGE_DOS_HEADER)base;
        auto nt = (PIMAGE_NT_HEADERS)(base + dos->e_lfanew);
        auto& d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
        auto rva2off = [&](DWORD rva) -> DWORD {
            auto sec = IMAGE_FIRST_SECTION(nt);
            for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
                if (rva >= sec->VirtualAddress &&
                    rva < sec->VirtualAddress + sec->SizeOfRawData)
                    return rva - sec->VirtualAddress + sec->PointerToRawData;
            return 0;
        };
        if (d.VirtualAddress)
        {
            auto dbg = (PIMAGE_DEBUG_DIRECTORY)(base + rva2off(d.VirtualAddress));
            for (DWORD i = 0; i < d.Size / sizeof(IMAGE_DEBUG_DIRECTORY); ++i)
                if (dbg[i].Type == IMAGE_DEBUG_TYPE_CODEVIEW)
                {
                    BYTE* cv = base + dbg[i].PointerToRawData;
                    if (memcmp(cv, "RSDS", 4) == 0)
                    {
                        DWORD d1 = *(DWORD*)(cv + 4);
                        WORD d2 = *(WORD*)(cv + 8), d3 = *(WORD*)(cv + 10);
                        BYTE* d4 = cv + 12;
                        *age = *(DWORD*)(cv + 20);
                        char buf[48];
                        sprintf(buf, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", d1, d2,
                                d3, d4[0], d4[1], d4[2], d4[3], d4[4], d4[5], d4[6], d4[7]);
                        *guid = buf;
                        ok = true;
                    }
                    break;
                }
        }
        UnmapViewOfFile(base);
    }
    if (map)
        CloseHandle(map);
    CloseHandle(f);
    return ok;
}
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 4)
    {
        fwprintf(stderr, L"usage: rtshell-sigtool <module> <binary> <targets.tsv> [sympath]\n");
        return 1;
    }
    std::string module;
    {
        std::wstring w = argv[1];
        int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, 0, 0);
        module.resize(n - 1);
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &module[0], n, 0, 0);
    }
    const wchar_t* binary = argv[2];
    const wchar_t* targetsPath = argv[3];
    std::wstring sympath = argc > 4 ? argv[4] : L"";

    std::vector<Target> targets;
    FILE* tf = _wfopen(targetsPath, L"rt, ccs=UTF-8");
    if (!tf)
    {
        fwprintf(stderr, L"cannot open %s\n", targetsPath);
        return 1;
    }
    wchar_t line[1024];
    while (fgetws(line, 1024, tf))
    {
        std::wstring w = line;
        if (w.empty() || w[0] == L'#')
            continue;
        std::vector<std::string> cols;
        size_t start = 0;
        for (size_t i = 0; i <= w.size(); ++i)
            if (i == w.size() || w[i] == L'\t' || w[i] == L'\r' || w[i] == L'\n')
            {
                std::wstring part = w.substr(start, i - start);
                int n = WideCharToMultiByte(CP_UTF8, 0, part.c_str(), (int)part.size(), 0, 0, 0, 0);
                std::string s(n, 0);
                if (n)
                    WideCharToMultiByte(CP_UTF8, 0, part.c_str(), (int)part.size(), &s[0], n, 0, 0);
                cols.push_back(s);
                start = i + 1;
                if (i < w.size() && (w[i] == L'\r' || w[i] == L'\n'))
                    break;
            }
        if (cols.size() >= 3 && _stricmp(cols[0].c_str(), module.c_str()) == 0)
            targets.push_back({cols[1], cols[2]});
    }
    fclose(tf);

    std::string guid;
    DWORD age = 0;
    if (!ReadCodeView(binary, &guid, &age))
    {
        fwprintf(stderr, L"could not read CodeView GUID from %s\n", binary);
        return 1;
    }

    HANDLE proc = GetCurrentProcess();
    SymSetOptions(SYMOPT_EXACT_SYMBOLS | SYMOPT_PUBLICS_ONLY);  // keep mangled names
    if (!SymInitializeW(proc, sympath.empty() ? nullptr : sympath.c_str(), FALSE))
    {
        fwprintf(stderr, L"SymInitialize failed\n");
        return 1;
    }
    DWORD64 modBase = SymLoadModuleExW(proc, nullptr, binary, nullptr, 0, 0, nullptr, 0);
    if (!modBase)
    {
        fwprintf(stderr, L"SymLoadModuleEx failed (%lu)\n", GetLastError());
        return 1;
    }

    int ok = 0;
    for (const auto& t : targets)
    {
        SYMBOL_INFO_PACKAGE sip = {};
        sip.si.SizeOfStruct = sizeof(SYMBOL_INFO);
        sip.si.MaxNameLen = MAX_SYM_NAME;
        if (SymFromName(proc, t.mangled.c_str(), &sip.si))
        {
            DWORD rva = (DWORD)(sip.si.Address - modBase);
            printf("%s %s %lu %s %X\n", module.c_str(), guid.c_str(), age, t.logical.c_str(), rva);
            ++ok;
        }
        else
        {
            fwprintf(stderr, L"  MISSING %S\n", t.logical.c_str());
        }
    }
    fwprintf(stderr, L"%d/%zu resolved for %S\n", ok, targets.size(), module.c_str());
    SymCleanup(proc);
    return 0;
}
