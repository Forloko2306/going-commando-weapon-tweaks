#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <span>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "range-addresses.hpp"

// OpenRAC compiles these attack constants into the Windows executable.
// Redirect only verified operands, keeping the game's shared literals intact.
class NativeRange {
    using Bytes = std::span<std::uint8_t>;

    struct Operand {
        std::uint8_t* position;
        bool relative;
    };
    struct Patch {
        std::uint8_t* position;
        std::uint32_t before, after;
    };

    std::vector<Patch> patches;
    float* constants = nullptr;
    std::size_t used = 0;
    bool enabled = false;

    template<class T>
    static T read(const void* pointer) {
        T value;
        std::memcpy(&value, pointer, sizeof(value));
        return value;
    }

    static bool write(std::uint8_t* pointer, std::uint32_t value) {
        DWORD protection = 0;
        if (!VirtualProtect(pointer, sizeof(value), PAGE_EXECUTE_READWRITE, &protection)) return false;
        std::memcpy(pointer, &value, sizeof(value));
        FlushInstructionCache(GetCurrentProcess(), pointer, sizeof(value));
        DWORD ignored = 0;
        VirtualProtect(pointer, sizeof(value), protection, &ignored);
        return true;
    }

    static Bytes codeAt(std::uint8_t* start) {
        DWORD64 image = 0;
        const auto* function = start ? RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(start), &image, nullptr) : nullptr;
        if (!function || image != reinterpret_cast<DWORD64>(GetModuleHandleW(nullptr))
            || reinterpret_cast<DWORD64>(start) != image + function->BeginAddress
            || function->EndAddress <= function->BeginAddress) return {};
        return {start, function->EndAddress - function->BeginAddress};
    }

    static Bytes code(openrac::Mod& mod, openrac::gaddr entry) {
        return entry ? codeAt(mod.function_at<std::uint8_t*>(entry)) : Bytes{};
    }

    static bool nativeLiteral(std::uint8_t* displacement, std::span<const float> expected) {
        const auto destination = reinterpret_cast<std::intptr_t>(displacement) + 4
            + read<std::int32_t>(displacement);
        MEMORY_BASIC_INFORMATION region{};
        if (VirtualQuery(reinterpret_cast<const void*>(destination), &region, sizeof(region)) == 0
            || region.AllocationBase != GetModuleHandleW(nullptr) || region.State != MEM_COMMIT
            || region.Protect != PAGE_READONLY) return false;
        const auto end = reinterpret_cast<std::intptr_t>(region.BaseAddress) + static_cast<std::intptr_t>(region.RegionSize);
        return destination <= end - static_cast<std::intptr_t>(expected.size_bytes())
            && std::memcmp(reinterpret_cast<const void*>(destination), expected.data(), expected.size_bytes()) == 0;
    }

    static std::vector<Operand> floats(Bytes body, float base, std::uint8_t sseInstruction) {
        std::vector<Operand> found;
        for (std::size_t i = 0; i + 8 <= body.size(); ++i) {
            if (body[i] != 0xF3) continue;
            const auto op = i + (body[i + 1] == 0x44 ? 2 : 1);
            if (op + 7 > body.size() || body[op] != 0x0F || body[op + 1] != sseInstruction
                || (body[op + 2] & 0xC7) != 0x05) continue;
            if (auto* imm = body.data() + op + 3; nativeLiteral(imm, {&base, 1})) found.push_back({imm, true});
        }
        return found;
    }

    bool set(std::span<const Operand> operands, std::span<const float> values) {
        if (operands.empty() || values.empty() || used + values.size() > 64) return false;
        const auto begin = patches.size();
        std::copy(values.begin(), values.end(), constants + used);
        for (const auto& operand : operands) {
            const auto base = read<std::uint32_t>(operand.position);
            std::uint32_t replacement = std::bit_cast<std::uint32_t>(values.front());
            if (operand.relative) {
                const auto delta = reinterpret_cast<std::intptr_t>(constants + used)
                    - reinterpret_cast<std::intptr_t>(operand.position + 4);
                if (delta < INT32_MIN || delta > INT32_MAX) break;
                replacement = static_cast<std::uint32_t>(delta);
            }
            if (!write(operand.position, replacement)) break;
            patches.push_back({operand.position, base, replacement});
        }
        if (patches.size() != begin + operands.size()) {
            restore(begin);
            return false;
        }
        used += values.size();
        return true;
    }

    void restore(std::size_t begin) {
        for (std::size_t i = patches.size(); i-- > begin;) {
            const auto& p = patches[i];
            if (read<std::uint32_t>(p.position) == p.after) write(p.position, p.before);
        }
        patches.resize(begin);
    }

    bool allocate() {
        if (constants) return true;
        const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        const auto step = info.dwAllocationGranularity;
        for (auto address = image + 0x4000000; address < image + 0x14000000; address += step) {
            constants = static_cast<float*>(VirtualAlloc(reinterpret_cast<void*>(address), 4096,
                MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            if (constants) return true;
        }
        return false;
    }

    bool patchFloats(Bytes body, std::uint8_t instruction, float base, std::size_t count, float factor) {
        const auto operands = floats(body, base, instruction);
        const float scaled = base * factor;
        return operands.size() == count && set(operands, {&scaled, 1});
    }

    bool teslaBody(Bytes body, float scale) {
        constexpr std::array<float, 2> lengths{18.0f, 12.0f};
        constexpr std::array<std::uint8_t, 3> distanceComparison{0x0F, 0x2E, 0x05};
        // Newer builds load the hold distance as the integer 20 and convert it:
        // mov eax,20; xorps xmm6,xmm6; cvtsi2ss xmm6,eax.
        constexpr std::array<std::uint8_t, 12> wholeDistance{0xB8, 20, 0, 0, 0, 0x0F, 0x57, 0xF6, 0xF3, 0x0F, 0x2A, 0xF0};
        std::vector<Operand> lengthsUsed, retain, retainWhole;
        const float base = 20.0f;
        for (std::size_t i = 0; i + 12 <= body.size(); ++i) {
            auto* p = body.data() + i;
            if (std::equal(distanceComparison.begin(), distanceComparison.end(), p)
                && nativeLiteral(p + 3, {&base, 1})) retain.push_back({p + 3, true});
            if (std::equal(wholeDistance.begin(), wholeDistance.end(), p)) retainWhole.push_back({p + 1, false});
            if (p[0] == 0x48 && p[1] == 0x8D && (p[2] & 0xC7) == 0x05
                && p[7] == 0xF3 && p[8] == 0x0F && p[9] == 0x10
                && nativeLiteral(p + 3, lengths)) lengthsUsed.push_back({p + 3, true});
        }
        const bool whole = retain.empty();
        if ((whole ? retainWhole.size() : retain.size()) != 2 || lengthsUsed.size() != 1) return false;
        const auto begin = patches.size();
        const auto start = used;
        const std::array adjusted{lengths[0] * scale, lengths[1] * scale};
        const float distance = whole
            ? std::bit_cast<float>(static_cast<std::int32_t>(std::lround(base * scale))) : base * scale;
        if (set(lengthsUsed, adjusted) && set(whole ? retainWhole : retain, {&distance, 1})) return true;
        restore(begin);
        used = start;
        return false;
    }

public:
    explicit NativeRange(bool supported) : enabled(supported) {}
    NativeRange(const NativeRange&) = delete;
    NativeRange& operator=(const NativeRange&) = delete;

    ~NativeRange() {
        clear();
        if (constants) VirtualFree(constants, 0, MEM_RELEASE);
    }

    void clear() {
        restore(0);
        used = 0;
    }

    bool blitz(openrac::Mod& mod, int level, float scale) {
        return enabled && level >= 0 && level < static_cast<int>(std::size(rangeFunctions)) && allocate()
            && patchFloats(code(mod, rangeFunctions[level].blitz), 0x10, 32.0f, 1, scale);
    }

    bool lava(openrac::Mod& mod, int level, float scale) {
        if (!enabled || level < 0 || level >= static_cast<int>(std::size(rangeFunctions)) || !allocate()) return false;
        const auto body = code(mod, rangeFunctions[level].lava);
        const float base = 0.05f, scaled = base * scale;
        if (patchFloats(body, 0x59, base, 2, scale)) return true;
        // Newer builds load each factor before the product (movss), and once more for the
        // slow product they call for unusual numbers (movd xmm, dword).
        auto operands = floats(body, base, 0x10);
        const auto fast = operands.size();
        for (std::size_t i = 0; i + 8 <= body.size(); ++i) {
            if (body[i] != 0x66 || body[i + 1] != 0x0F || body[i + 2] != 0x6E || (body[i + 3] & 0xC7) != 0x05) continue;
            if (auto* imm = body.data() + i + 4; nativeLiteral(imm, {&base, 1})) operands.push_back({imm, true});
        }
        return fast == 2 && (operands.size() == 2 || operands.size() == 4) && set(operands, {&scaled, 1});
    }

    bool tesla(openrac::Mod& mod, int level, float scale) {
        if (!enabled || level < 0 || level >= static_cast<int>(std::size(rangeFunctions)) || !allocate()) return false;
        const auto wrapper = code(mod, rangeFunctions[level].tesla);
        if (teslaBody(wrapper, scale)) return true;
        // The level's dispatch wrapper calls a shared native Tesla routine.
        for (std::size_t i = 0; i + 5 <= wrapper.size(); ++i) {
            auto* instruction = wrapper.data() + i;
            if (*instruction != 0xE8 && *instruction != 0xE9) continue;
            const auto target = reinterpret_cast<std::intptr_t>(instruction + 5)
                + read<std::int32_t>(instruction + 1);
            if (teslaBody(codeAt(reinterpret_cast<std::uint8_t*>(target)), scale)) return true;
        }
        return false;
    }

    // The RYNO II's homing rockets are removed once they have flown 60 units: their update
    // compares the distance with a literal 60.0 (ucomiss). `update` is a rocket's update function.
    bool ryno(openrac::Mod& mod, openrac::gaddr update, float scale) {
        if (!enabled || !allocate()) return false;
        const auto body = code(mod, update);
        const float base = 60.0f;
        std::vector<Operand> found;
        for (std::size_t i = 1; i + 7 <= body.size(); ++i) {
            if (body[i] != 0x0F || body[i + 1] != 0x2E || (body[i + 2] & 0xC7) != 0x05) continue;
            std::size_t k = i - 1;
            if (body[k] >= 0x40 && body[k] <= 0x4F && k > 0) --k;
            if (body[k] == 0x66 || body[k] == 0xF2 || body[k] == 0xF3) continue;
            if (auto* imm = body.data() + i + 3; nativeLiteral(imm, {&base, 1})) found.push_back({imm, true});
        }
        const float scaled = base * scale;
        return found.size() == 1 && set(found, {&scaled, 1});
    }

    bool walloper(openrac::Mod& mod, int level, float distance, float damage) {
        if (!enabled || level < 0 || level >= static_cast<int>(std::size(rangeFunctions)) || !allocate()) return false;
        const auto body = code(mod, rangeFunctions[level].punch);
        constexpr std::array<std::uint8_t, 6> punchDamage{0x41, 0xB8, 0, 0, 3, 0};
        constexpr std::array<std::uint8_t, 8> radius{0xC7, 0x44, 0x24, 0x20, 0xCD, 0xCC, 0x4C, 0x3F};
        constexpr std::array<std::uint8_t, 4> loadDamage{0xF3, 0x0F, 0x10, 0x1D};
        // Newer builds hand the damage over as part of an instruction: mov dword [rsp+32], 3.0.
        constexpr std::array<std::uint8_t, 8> giveDamage{0xC7, 0x44, 0x24, 0x20, 0x00, 0x00, 0x40, 0x40};
        // The damage stands one register move (two or three bytes) before the marker.
        // On some levels the marker's bytes also occur earlier, without it.
        std::ptrdiff_t before = 0;
        bool given = false;
        auto marker = body.begin();
        for (;; ++marker) {
            marker = std::search(marker, body.end(), punchDamage.begin(), punchDamage.end());
            if (marker == body.end()) return false;
            for (const std::ptrdiff_t bytes : {10, 11}) {
                if (marker - body.begin() >= bytes
                    && std::equal(loadDamage.begin(), loadDamage.end(), marker - bytes)) before = bytes;
            }
            if (before != 0) break;
            for (const std::ptrdiff_t bytes : {10, 11}) {
                if (marker - body.begin() >= bytes
                    && std::equal(giveDamage.begin(), giveDamage.end(), marker - bytes)) before = bytes;
            }
            if (before != 0) {
                given = true;
                break;
            }
        }
        bool damageReady = true;
        if (damage != 1.0f) {
            // The punch sends a literal damage value to its impact routine.
            // The inventory record's damage multiplier does not reach this call.
            constexpr float baseDamage = 3.0f;
            const float amount = baseDamage * damage;
            auto* literal = &marker[4 - before];
            damageReady = (given || nativeLiteral(literal, {&baseDamage, 1}))
                && set(std::array{Operand{literal, !given}}, {&amount, 1});
        }
        if (distance == 1.0f) return damageReady;
        const auto length = std::min<std::ptrdiff_t>(0x220, body.end() - marker);
        Bytes punch{marker, static_cast<std::size_t>(length)};
        auto operands = floats(punch, 0.8f, 0x10);
        if (operands.size() != 1) return false;
        for (auto cursor = punch.begin(); cursor != punch.end();) {
            const auto hit = std::search(cursor, punch.end(), radius.begin(), radius.end());
            if (hit == punch.end()) break;
            operands.push_back({&hit[4], false});
            cursor = hit + radius.size();
        }
        const float scaled = 0.8f * distance;
        const bool distanceReady = operands.size() == 4 && set(operands, {&scaled, 1});
        return damageReady && distanceReady;
    }
};
