// Note detection: recording -> Basic Pitch (ONNX) -> one single-voice melody
#pragma once
#include <functional>
#include <string>
#include <vector>

struct Note {
    double start = 0;     // seconds from the start of the recording
    double finish = 0;      // seconds
    int noteNumber = 60;    // MIDI number
    int strength = 90;     // 1..127
};

struct Melody {
    std::vector<Note> notes;
    std::vector<float> curve;   // sung pitch per step (MIDI, 0 = silence)
    double curveStep = 256.0 / 22050.0;
    double length = 0;          // length of the recording in seconds
    double detuning = 0;     // common deviation in semitones
};

// Raw output of the model, joined in time
struct ModelOutput {
    int steps = 0;
    std::vector<float> note;     // steps x 88
    std::vector<float> onsets;  // steps x 88
    std::vector<float> contour;   // steps x 264
};

std::vector<float> resample(const float* fileBytes, size_t total, double rate, double targetRate);

// Loads the model and runtime from the folder on the first call. Throws std::runtime_error.
ModelOutput runModel(const std::vector<float>& tone22050, const std::wstring& runtimeFolder,
                            const std::wstring& modelFile,
                            const std::function<void(float)>& progress = {});

Melody buildMelody(const ModelOutput& m, const std::vector<float>& tone22050);
