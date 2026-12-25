// GXCheck.h without the emulator: stand-ins for the parts of melonDS it looks at, moved by the lines of standard input
// (test_gpucheck.py writes them). Numbers are hexadecimal but for "frame".
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace melonDS
{
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;

struct Channel { u32 Cnt = 0, StartMode = 0, SrcAddr = 0, CurSrcAddr = 0; bool Executing = false; };
struct Processor
{
    u32 R[16] = {}, CPSR = 0, Scene = 0, Picture = 0;
    u32 ReadMem(u32 address, int) { return address == 0x100 ? Scene : address == 0x200 ? Picture : 0; }
};
struct NDS
{
    Channel DMAs[8];
    Processor ARM9;
    u32 NumFrames = 1, MainRAMMask = 0x3FFFFF;
    std::vector<u8> Memory = std::vector<u8>(0x400000);
    u8* MainRAM = Memory.data();
};
struct Polygon { u32 Attr, TexParam, TexPalette; bool Degenerate; };
struct GPU
{
    struct { u32 DispCnt = 0x10108; u16 MasterBrightness = 0; } GPU2D_A;
    std::unique_ptr<u32[]> Framebuffer[2][2];
    int FrontBuffer = 0;
    u32 VRAMMap_Texture[4] = {1, 1, 1, 1}, VRAMMap_TexPal[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    std::vector<u8> Texels = std::vector<u8>(0x80000), Colours = std::vector<u8>(0x20000);
    template <typename T> T ReadVRAM_Texture(u32 address) const { T v; memcpy(&v, &Texels[address & 0x7FFFF], sizeof(T)); return v; }
    template <typename T> T ReadVRAM_TexPal(u32 address) const { T v; memcpy(&v, &Colours[address & 0x1FFFF], sizeof(T)); return v; }
};

// GBATEK's numbers of parameters.
static const std::vector<u8> CmdNumParams = []()
{
    std::vector<u8> n(256, 0);
    for (int c : {0x10, 0x12, 0x13, 0x14, 0x20, 0x21, 0x22, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x30, 0x31, 0x32, 0x33, 0x40, 0x50, 0x60, 0x72}) n[c] = 1;
    n[0x16] = n[0x18] = 16; n[0x17] = n[0x19] = 12; n[0x1A] = 9; n[0x1B] = n[0x1C] = n[0x70] = 3; n[0x23] = n[0x71] = 2; n[0x34] = 32;
    return n;
}();

#include "GXCheck.h"
}

int main()
{
    using namespace melonDS;
    NDS nds;
    GPU gpu;
    GXCheck::Banks banks;
    GXCheck::Textures textures;
    GXCheck::Alpha alpha;
    std::vector<Polygon> list;
    u32 status = 0;

    for (auto& pair : gpu.Framebuffer) for (auto& screen : pair) screen = std::make_unique<u32[]>(256 * 192);
    for (std::string line; std::getline(std::cin, line);)
    {
        std::istringstream in(line);
        std::string what;
        std::vector<u32> n;
        in >> what;
        if (what == "frame") in >> std::dec; else in >> std::hex;
        for (u32 v; in >> v;) n.push_back(v);
        if (what == "frame") nds.NumFrames = n[0];
        else if (what == "scene") nds.ARM9.Scene = n[0];
        else if (what == "status") status = n[0];
        else if (what == "stored") GXCheckStored(nds, n[0], n[1], n[2]);
        else if (what == "transfer")                    // from an address, all words of it
        {
            Channel& dma = nds.DMAs[0];
            dma.Executing = true;
            dma.SrcAddr = n[0];
            for (size_t i = 1; i < n.size(); i++)
            {
                dma.CurSrcAddr = n[0] + 4 * (u32)(i - 1);
                memcpy(&nds.MainRAM[dma.CurSrcAddr & nds.MainRAMMask], &n[i], 4);
                GXCheck::WordCheck().Write(nds, 0x04000400, n[i], status);
            }
            dma.Executing = false;
        }
        else if (what == "busy") { nds.DMAs[1].Cnt = n[0] ? 0x80000000 : 0; nds.DMAs[1].StartMode = 7; }
        else if (what == "sound") nds.DMAs[5].Executing = true;     // a channel of the ARM7
        else if (what == "store")                       // by one opcode at pc, to the packed port
        {
            nds.ARM9.R[15] = n[0] + 8;
            for (size_t i = 1; i < n.size(); i++) GXCheck::WordCheck().Write(nds, 0x04000400 + 4 * (u32)(i - 1), n[i], status);
        }
        else if (what == "port") { nds.ARM9.R[15] = n[0] + 8; GXCheck::WordCheck().Port(nds, 0x04000400 + 4 * n[1], n[2], status); }
        else if (what == "sum") GXCheck::WordCheck().Sum(nds);
        else if (what == "texel") for (size_t i = 1; i < n.size(); i++) gpu.Texels[n[0] + i - 1] = (u8)n[i];
        else if (what == "colour") for (size_t i = 1; i < n.size(); i++) { const u16 v = (u16)n[i]; memcpy(&gpu.Colours[n[0] + 2 * (i - 1)], &v, 2); }
        else if (what == "map") { for (int i = 0; i < 4; i++) gpu.VRAMMap_Texture[i] = n[0] >> i & 1; for (int i = 0; i < 8; i++) gpu.VRAMMap_TexPal[i] = n[1] >> i & 1; }
        else if (what == "shown") gpu.GPU2D_A.MasterBrightness = n[0] ? 0 : 0x8010;
        else if (what == "polygon") list.push_back({n[2], n[0], n[1], n.size() > 3});
        else if (what == "picture")
        {
            std::vector<const Polygon*> all;
            for (const Polygon& p : list) all.push_back(&p);
            textures.Look(all.data(), (u32)all.size(), gpu, nds);
            banks.Look(all.data(), (u32)all.size(), gpu, nds);
            alpha.Look(nds, n[0], n[1], true, (u32)all.size());
            list.clear();
        }
        else if (!what.empty()) { std::cerr << "what is " << line << "\n"; return 2; }
    }
    return 0;
}
