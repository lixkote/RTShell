// finding functions w/o the ms symbol server: byte patterns or the rva map
#pragma once

#include <windows.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace rt::sig
{
struct Pattern
{
    std::vector<uint8_t> bytes;
    std::vector<bool> mask;  // true = must match
};

Pattern Parse(const char* ida);

uint8_t* Find(HMODULE module, const Pattern& pattern);
uint8_t* Find(HMODULE module, const char* ida);

// one hit or null. no spaces in this one (op offset), ** = follow the address there
uint8_t* FindOnly(HMODULE module, const char* ida);

uint8_t* FollowRel32(uint8_t* at);

// rip relative operand at operandAt, insn ends instrEnd bytes later
uint8_t* FollowRipRel(uint8_t* operandAt, int instrEnd);

// RSDS guid+age of a loaded module, false if none
bool ReadModuleCodeView(HMODULE module, std::wstring* guidBraces, uint32_t* age);

// <module> <guid> <age> <name> <rva-hex> [pattern], matched by RSDS guid
// unknown builds get found with the patterns
class RvaMap
{
public:
    void LoadFromResources(HMODULE resourceModule);
    void LoadFromText(const char* text, size_t len);

    uint8_t* Resolve(HMODULE module, const wchar_t* moduleName, const char* logicalName) const;

    // true = everything for this module is there (guid known or all patterns hit)
    bool Fits(HMODULE module, const wchar_t* moduleName) const;

private:
    struct Entry
    {
        std::wstring module;
        std::wstring guid;  // {....} uppercase
        uint32_t age;
        std::string name;
        uint32_t rva;
        std::string pattern;
    };
    struct Learned
    {
        std::wstring module;
        std::wstring guid;
        bool complete;
    };
    bool Learn(HMODULE module, const wchar_t* moduleName, const std::wstring& guid) const;

    mutable std::vector<Entry> m_entries;
    mutable std::vector<Learned> m_learned;
    mutable SRWLOCK m_lock = SRWLOCK_INIT;
};

struct Target
{
    const char* logicalName;  // name in the rva map
    const wchar_t* moduleName;
    const char* const* patterns;  // null terminated ida strings
    int patternToPrologue;  // match -> function start, usually 0
    bool followFirstCall;  // pattern hits a call site, follow it
};

uint8_t* ResolveTarget(HMODULE module, const RvaMap& map, const Target& target);
}
