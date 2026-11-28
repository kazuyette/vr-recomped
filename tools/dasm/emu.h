// Minimal stand-in for MAME's emu.h / util::disasm_interface, enough to build MAME's V60 and MB86233
// disassemblers (v60d.cpp, mb86233d.cpp, BSD-3-Clause) outside MAME. Part of vr-recomp's build tools.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <sstream>
#include <ostream>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef uint32_t offs_t;
namespace util {
template <typename T> inline const T &fmt_arg(const T &v) { return v; }
inline const char *fmt_arg(const std::string &s) { return s.c_str(); }
template <typename... A> inline void stream_format(std::ostream &o, const char *f, const A &... a) {
    char b[1024]; snprintf(b, sizeof b, f, fmt_arg(a)...); o << b;
}
inline void stream_format(std::ostream &o, const char *f) { o << f; }
class disasm_interface {
public:
    enum : u32 { LENGTHMASK = 0x0000ffff, STEP_OUT = 0x80000000, STEP_OVER = 0x40000000, STEP_COND = 0x20000000,
                 SUPPORTED = 0x10000000, OVERINSTMASK = 0x00ff0000, OVERINSTSHIFT = 16 };
    static constexpr u32 step_over_extra(u32 n) { return n << OVERINSTSHIFT; }
    /* little-endian byte buffer; word_shift > 0 = word-addressed (MB86233: 32-bit words) */
    class data_buffer {
    public:
        const u8 *data = nullptr; u32 base = 0, size = 0; int word_shift = 0;
        u8  r8(offs_t a) const { a = (a - base); return a < size ? data[a] : 0; }
        u16 r16(offs_t a) const { return word_shift ? (u16)r32(a) : (u16)(r8(a) | (r8(a + 1) << 8)); }
        u32 r32(offs_t a) const {
            if (word_shift) { u32 o = (a - base) << word_shift; return o + 3 < size ? (u32)data[o] | ((u32)data[o+1] << 8) | ((u32)data[o+2] << 16) | ((u32)data[o+3] << 24) : 0; }
            return (u32)r16(a) | ((u32)r16(a + 2) << 16);
        }
    };
    virtual ~disasm_interface() = default;
    virtual u32 opcode_alignment() const = 0;
    virtual offs_t disassemble(std::ostream &stream, offs_t pc, const data_buffer &opcodes, const data_buffer &params) = 0;
};
}
using util::disasm_interface;
