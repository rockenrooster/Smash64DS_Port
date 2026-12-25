// Hand.h without the emulator: a console of a few words of memory, a picture of one colour and sixteen sound channels, moved
// by the lines of standard input (test_random_hand.py writes them): "REFRESH set ADDRESS VALUE" (hexadecimal),
// "REFRESH store ADDRESS VALUE" (by the program, with its registers: "REFRESH registers PC LR SP"), "REFRESH step . CLOCK" (it
// comes to the instruction at that PC), "REFRESH picture COLOUR" (0: another one each refresh), "REFRESH sound CHANNEL SOURCE"
// (0: silent), "REFRESH end".
// Every change of the keys goes to standard output: the refresh and the mask.
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace melonDS
{
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;

struct SPUChannel { u32 Cnt = 0, SrcAddr = 0; };
struct NDS
{
    struct
    {
        std::map<u32, u32> Words;
        u32 R[16] = {};
        u32 ReadMem(u32 address, int size) { const u32 word = Words[address & ~3u] >> 8 * (address & 3); return size == 32 ? word : word & ((1u << size) - 1); }
    } ARM9;
    struct { std::array<SPUChannel, 16> Channels; const SPUChannel& ChannelNow(int i) const { return Channels[i]; } } SPU;
    u32 NumFrames = 0;
};
}

#include "Hand.h"

int main()
{
    melonDS::NDS nds;
    std::multimap<uint32_t, std::vector<std::string>> events;
    std::vector<uint32_t> top(256 * 192), bottom(256 * 192);
    uint32_t end = 0, keys = 0, colour = 0;
    for (std::string line; std::getline(std::cin, line);)
    {
        std::istringstream words(line);
        uint32_t at;
        std::string what, a, b, c;
        words >> at >> what >> a >> b >> c;
        if (what == "end") end = at; else events.insert({at, {what, a, b, c}});
    }
    for (nds.NumFrames = 1; nds.NumFrames <= end; nds.NumFrames++)
    {
        auto [first, last] = events.equal_range(nds.NumFrames);
        for (; first != last; ++first)
        {
            const auto& e = first->second;
            const uint32_t one = strtoul(e[1].c_str(), nullptr, 16), two = strtoul(e[2].c_str(), nullptr, 16);
            if (e[0] == "set" || e[0] == "store") nds.ARM9.Words[one] = two;
            if (e[0] == "store" && Hand::Marked(one)) Hand::Play().Stored(nds, one, nds.ARM9.R[15], nds.ARM9.R[14]);
            if (e[0] == "registers") { nds.ARM9.R[15] = one; nds.ARM9.R[14] = two; nds.ARM9.R[13] = strtoul(e[3].c_str(), nullptr, 16); }
            if (e[0] == "step") Hand::Next(nds.ARM9.R[15], nds.ARM9.R[14], nds.ARM9.R[13], two, nds.NumFrames);
            if (e[0] == "picture") colour = one;
            if (e[0] == "sound") { auto& c = nds.SPU.Channels[atoi(e[1].c_str())]; c.SrcAddr = two; c.Cnt = two ? 0x80000000 : 0; }
        }
        const uint32_t now = Hand::Play().Keys(nds);
        if (now != keys) printf("%u %u\n", nds.NumFrames, now);
        keys = now;
        top[0] = colour ? colour : nds.NumFrames;
        Hand::Play().Shown(nds, top.data(), bottom.data());
    }
    return 0;
}
