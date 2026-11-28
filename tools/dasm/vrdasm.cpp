// vrdasm - the two disassemblers vr-recomp's build needs, taken from MAME (v60d.cpp, mb86233d.cpp, BSD-3-Clause)
// with the unidasm output layout ("address: bytes  text", lower case).
//   vrdasm v60 <file> <basepc hex> <skip bytes> <count>   NEC V60, byte addressed
//   vrdasm tgp <file>                                     MB86233 program, 32-bit words: "aaa: wwwwwwww  text"
#include "emu.h"
#include "v60d.h"
#include "mb86233d.h"
#include <vector>
#include <cstdlib>
#include <cctype>
#include <iostream>
#include <cstring>
static std::vector<u8> lire(const char *n) {
    FILE *f = fopen(n, "rb"); if (!f) { perror(n); exit(1); }
    std::vector<u8> v; u8 b[65536]; size_t k;
    while ((k = fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + k);
    fclose(f); return v;
}
static std::string bas(std::string s) { for (auto &c : s) c = (char)tolower((unsigned char)c); return s; }
int main(int argc, char **argv) {
    if (argc >= 6 && !strcmp(argv[1], "v60")) {
        std::vector<u8> img = lire(argv[2]);
        u32 base = (u32)strtoul(argv[3], 0, 16), skip = (u32)strtoul(argv[4], 0, 0); long count = atol(argv[5]);
        util::disasm_interface::data_buffer d; d.data = img.data() + skip; d.size = (u32)img.size() - skip; d.base = base;
        v60_disassembler dis; u32 pc = base;
        for (long i = 0; i < count && pc - base < d.size; i++) {
            std::ostringstream s; offs_t r = dis.disassemble(s, pc, d, d);
            u32 n = r & util::disasm_interface::LENGTHMASK; if (!n) n = 1;
            printf("%06x:", pc);
            for (u32 k = 0; k < n; k++) printf(" %02x", d.r8(pc + k));
            printf("  %s\n", bas(s.str()).c_str());
            pc += n;
        }
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "tgp")) {
        std::vector<u8> img = lire(argv[2]);
        util::disasm_interface::data_buffer d; d.data = img.data(); d.size = (u32)img.size(); d.word_shift = 2;
        mb86233_disassembler dis;
        for (u32 pc = 0; pc < img.size() / 4; pc++) {
            std::ostringstream s; dis.disassemble(s, pc, d, d);
            printf("%03x: %08x  %s\n", pc, d.r32(pc), bas(s.str()).c_str());
        }
        return 0;
    }
    fprintf(stderr, "usage: vrdasm v60 <file> <basepc hex> <skip> <count> | vrdasm tgp <file>\n");
    return 1;
}
