// Keys: 0 = Off, 1..12 = C..B Major, 13..24 = C..B Minor, 25 = Custom
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "detection.h"

constexpr int kKeyOff = 0, kKeyCustom = 25;
constexpr uint16_t kAllNotes = 0xFFF;

uint16_t keyMask(int key);                 // bit 0 = C ... bit 11 = B
std::string keyName(int key);
inline bool allowed(uint16_t mask, int tone) { return mask >> (((tone % 12) + 12) % 12) & 1; }
// Nearest allowed note to the exact pitch; the lower one if both are equally close
int nearestNote(double exact, uint16_t mask);
Melody snapToKey(const Melody& m, uint16_t mask);

struct KeySuggestion {
    std::array<int, 3> keys{0, 0, 0};       // best first, 0 = nothing found
    bool certain = false;
};
KeySuggestion keyFromNotes(const Melody& m);
KeySuggestion keyFromAudio(const float* fileBytes, size_t total, double rate);
