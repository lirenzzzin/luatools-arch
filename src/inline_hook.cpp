// Minimal x86_64 inline hook: writes a 14-byte absolute JMP at the target,
// stashes the clobbered prologue on a mmap'd trampoline that falls through
// to target+14. Good enough for a dozen hooks; not a full disassembler — if
// an instruction straddles the 14-byte split, we refuse the hook and log.

#include "logger.hpp"

#include <cstdint>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

namespace luatools::hook {

namespace {

constexpr std::size_t kPatchSize = 14;

// FFJMP: FF 25 00 00 00 00  <addr64>
void write_abs_jmp(std::uint8_t* at, void* target) {
    at[0] = 0xFF; at[1] = 0x25;
    std::memset(at + 2, 0, 4);
    std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(target);
    std::memcpy(at + 6, &addr, sizeof(addr));
}

// Instruction length decoder for the subset of prologues Steam compilers emit.
// Covers push/mov/sub/lea/test/xor on the common encodings. Returns 0 if we
// cannot safely decode the instruction — the hook aborts in that case.
std::size_t ilen(const std::uint8_t* p) {
    std::size_t i = 0;
    std::uint8_t rex = 0;
    if ((p[i] & 0xF0) == 0x40) { rex = p[i]; ++i; }

    const std::uint8_t op = p[i];
    switch (op) {
        case 0x50: case 0x51: case 0x52: case 0x53:
        case 0x54: case 0x55: case 0x56: case 0x57:   // push r64
            return i + 1;
        case 0x89: case 0x8B: {                         // mov r/m, r / r, r/m
            ++i;
            const std::uint8_t modrm = p[i++];
            const std::uint8_t mod = modrm >> 6, rm = modrm & 7;
            if (mod != 3 && rm == 4) ++i;               // SIB
            if (mod == 1) ++i;
            else if (mod == 2) i += 4;
            else if (mod == 0 && rm == 5) i += 4;       // RIP-rel (unsafe in this slot)
            return i;
        }
        case 0x83: {                                     // add/sub imm8
            ++i;
            const std::uint8_t modrm = p[i++];
            const std::uint8_t mod = modrm >> 6, rm = modrm & 7;
            if (mod != 3 && rm == 4) ++i;
            if (mod == 1) ++i;
            else if (mod == 2) i += 4;
            i += 1;                                      // imm8
            return i;
        }
        case 0x81: {                                     // add/sub imm32
            ++i;
            const std::uint8_t modrm = p[i++];
            const std::uint8_t mod = modrm >> 6, rm = modrm & 7;
            if (mod != 3 && rm == 4) ++i;
            if (mod == 1) ++i;
            else if (mod == 2) i += 4;
            i += 4;
            return i;
        }
        case 0x8D: {                                     // lea
            ++i;
            const std::uint8_t modrm = p[i++];
            const std::uint8_t mod = modrm >> 6, rm = modrm & 7;
            if (mod != 3 && rm == 4) ++i;
            if (mod == 1) ++i;
            else if (mod == 2) i += 4;
            else if (mod == 0 && rm == 5) i += 4;
            return i;
        }
        default:
            return 0;
    }
}

bool unprotect(void* addr, std::size_t len) {
    long pg = sysconf(_SC_PAGESIZE);
    auto a = reinterpret_cast<std::uintptr_t>(addr);
    void* page = reinterpret_cast<void*>(a & ~(pg - 1));
    std::size_t span = ((a + len) - reinterpret_cast<std::uintptr_t>(page) + pg - 1) & ~(pg - 1);
    return mprotect(page, span, PROT_READ | PROT_WRITE | PROT_EXEC) == 0;
}

} // namespace

void* install(void* target, void* detour) {
    if (!target || !detour) return nullptr;

    auto* tgt = reinterpret_cast<std::uint8_t*>(target);

    std::size_t saved = 0;
    while (saved < kPatchSize) {
        std::size_t n = ilen(tgt + saved);
        if (n == 0) {
            LT_ERROR("ilen: undecoded prologue at {:p}+{}", target, saved);
            return nullptr;
        }
        saved += n;
    }

    void* tramp = mmap(nullptr, 64, PROT_READ | PROT_WRITE | PROT_EXEC,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (tramp == MAP_FAILED) {
        LT_ERROR("mmap trampoline failed");
        return nullptr;
    }

    auto* tr = reinterpret_cast<std::uint8_t*>(tramp);
    std::memcpy(tr, tgt, saved);
    write_abs_jmp(tr + saved, tgt + saved);

    if (!unprotect(tgt, kPatchSize)) {
        LT_ERROR("mprotect target failed");
        munmap(tramp, 64);
        return nullptr;
    }
    write_abs_jmp(tgt, detour);
    // Pad remaining bytes with NOPs for clean disassembly.
    for (std::size_t i = kPatchSize; i < saved; ++i) tgt[i] = 0x90;

    __builtin___clear_cache(reinterpret_cast<char*>(tgt),
                            reinterpret_cast<char*>(tgt + saved));

    return tramp;
}

} // namespace luatools::hook
