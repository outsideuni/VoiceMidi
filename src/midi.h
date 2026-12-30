#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "detection.h"

struct Timing {
    double tempo = 120;        // beats per minute in the music program
    double offset = 0;        // quarters since the start of the bar when the recording started
    bool wasRunning = false;     // was the music program playing during the recording?
    int numerator = 4, denominator = 4;
};

// Point in time (seconds of the recording) that is at position 0 in the MIDI file
double zeroPoint(const Melody& m, const Timing& t);
std::vector<uint8_t> midiFile(const Melody& m, const Timing& t);
bool writeMidi(const std::wstring& path, const Melody& m, const Timing& t);
std::string noteName(int midi);
