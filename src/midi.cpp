#include "midi.h"
#include <windows.h>
#include <algorithm>
#include <cmath>

double zeroPoint(const Melody& m, const Timing& t) {
    if (m.notes.empty()) return 0;
    const double firstOne = m.notes.front().start;
    if (!t.wasRunning) return firstOne;
    // The recording ran along with the song: drop whole bars before the first note, keep the position in the bar
    const double timing = 4.0 * t.numerator / t.denominator, quarter = t.offset + firstOne * t.tempo / 60.0;
    return (std::floor(quarter / timing + 1e-6) * timing - t.offset) * 60.0 / t.tempo;
}

std::vector<uint8_t> midiFile(const Melody& m, const Timing& t) {
    constexpr int ppq = 960;
    struct NoteEvent { long tick; int mode; uint8_t b[3]; };
    std::vector<NoteEvent> e;
    const double null = zeroPoint(m, t);
    auto tick = [&](double s) { return std::max(0L, std::lround((s - null) * t.tempo / 60.0 * ppq)); };
    for (auto& n : m.notes) {
        const long a = tick(n.start), b = std::max(a + 1, tick(n.finish));
        e.push_back({a, 1, {0x90, (uint8_t)n.noteNumber, (uint8_t)n.strength}});
        e.push_back({b, 0, {0x80, (uint8_t)n.noteNumber, 0}});
    }
    std::stable_sort(e.begin(), e.end(), [](auto& x, auto& y) { return x.tick != y.tick ? x.tick < y.tick : x.mode < y.mode; });

    std::vector<uint8_t> s;
    auto writeVar = [&](long w) {
        uint8_t p[5]; int k = 0;
        do { p[k++] = w & 0x7f; w >>= 7; } while (w);
        while (k--) s.push_back(p[k] | (k ? 0x80 : 0));
    };
    const char name[] = "Melody";
    s.insert(s.end(), {0, 0xff, 0x03, sizeof name - 1});
    s.insert(s.end(), name, name + sizeof name - 1);
    const uint32_t us = (uint32_t)std::lround(60e6 / t.tempo);
    s.insert(s.end(), {0, 0xff, 0x51, 3, (uint8_t)(us >> 16), (uint8_t)(us >> 8), (uint8_t)us});
    int pot = 0;
    while ((1 << pot) < t.denominator) ++pot;
    s.insert(s.end(), {0, 0xff, 0x58, 4, (uint8_t)t.numerator, (uint8_t)pot, 24, 8});
    long before = 0;
    for (auto& x : e) {
        writeVar(x.tick - before);
        before = x.tick;
        s.insert(s.end(), x.b, x.b + 3);
    }
    s.insert(s.end(), {0, 0xff, 0x2f, 0});
    std::vector<uint8_t> d = {'M','T','h','d',0,0,0,6,0,0,0,1,(uint8_t)(ppq >> 8),(uint8_t)(ppq & 255),'M','T','r','k'};
    const uint32_t l = (uint32_t)s.size();
    d.insert(d.end(), {(uint8_t)(l >> 24), (uint8_t)(l >> 16), (uint8_t)(l >> 8), (uint8_t)l});
    d.insert(d.end(), s.begin(), s.end());
    return d;
}

bool writeMidi(const std::wstring& path, const Melody& m, const Timing& t) {
    const auto d = midiFile(m, t);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD g = 0;
    const bool ok = WriteFile(h, d.data(), (DWORD)d.size(), &g, nullptr) && g == d.size();
    return CloseHandle(h) && ok;
}

std::string noteName(int m) {
    // FL Studio calls MIDI 60 "C5"
    static const char* n[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    return n[m % 12] + std::to_string(m / 12);
}
