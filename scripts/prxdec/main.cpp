// prxdec: descifra un módulo ~PSP (EBOOT.BIN/PRX) a ELF plano.
// Enlaza solo PrxDecrypter + libkirk de refs/John-K_pspdecrypt (GPL-3), así que
// el binario resultante es de uso local y no se distribuye.
//   prxdec <entrada ~PSP> <salida.elf>
#include <cstdio>
#include <cstring>
#include <vector>
#include "PrxDecrypter.h"

int main(int argc, char **argv) {
    if (argc != 3) { std::fprintf(stderr, "uso: prxdec <entrada> <salida>\n"); return 2; }
    FILE *f = std::fopen(argv[1], "rb");
    if (!f) { std::perror(argv[1]); return 1; }
    std::fseek(f, 0, SEEK_END);
    long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<u8> in(size), out(size + 0x1000);
    if (std::fread(in.data(), 1, size, f) != (size_t)size) { std::fclose(f); return 1; }
    std::fclose(f);
    if (size < 0x150 || std::memcmp(in.data(), "~PSP", 4) != 0) {
        std::fprintf(stderr, "no es un módulo ~PSP\n");
        return 1;
    }
    int n = pspDecryptPRX(in.data(), out.data(), (u32)size, nullptr, true);
    if (n <= 0) { std::fprintf(stderr, "fallo al descifrar (%d)\n", n); return 1; }
    FILE *o = std::fopen(argv[2], "wb");
    if (!o) { std::perror(argv[2]); return 1; }
    std::fwrite(out.data(), 1, n, o);
    std::fclose(o);
    std::printf("%d bytes descifrados -> %s\n", n, argv[2]);
    return 0;
}
