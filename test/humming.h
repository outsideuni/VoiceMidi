// Artificial humming with a known melody. Not a real person, only for testing.
#pragma once
#include <cmath>
#include <random>
#include <vector>
#include "../src/detection.h"

struct Case {
    const char* name;
    std::vector<Note> expected;
    double vibrato = 0.25;       // semitones
    double detuned = 0;        // semitones
    double slideIn = 0;      // start this many semitones below the target note
    double noise = 0.003;
    double volume = 0.3;
    bool vowel = false;          // "la" instead of "mmm"
    double wobble = 0.08;     // slow wobble of the pitch
    int root = -1;              // root, if in a key
};

inline std::vector<Note> row(std::vector<int> pitches, std::vector<double> lengths, double pause, double start = 0.6) {
    std::vector<Note> n;
    double t = start;
    for (size_t i = 0; i < pitches.size(); ++i) {
        const double l = lengths[i % lengths.size()];
        if (pitches[i] > 0) n.push_back({t, t + l - pause, pitches[i], 90});
        t += l;
    }
    return n;
}

inline std::vector<float> hum(const Case& f, double rate, unsigned seed = 1) {
    std::mt19937 z(seed);
    std::normal_distribution<double> g(0, 1);
    const double finish = f.expected.back().finish + 0.8;
    std::vector<float> a((size_t)(finish * rate));
    double phase = 0, amp = 0, tone = f.expected[0].noteNumber, drift = 0, noiseGen = 0;
    size_t k = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const double t = i / rate;
        while (k + 1 < f.expected.size() && t >= f.expected[k + 1].start) ++k;
        const Note& n = f.expected[k];
        const bool on = t >= n.start && t < n.finish;
        const double since = t - n.start;
        double target = n.noteNumber + f.detuned;
        if (on) target -= f.slideIn * std::exp(-since / 0.035);
        tone += (target - tone) * (1 - std::exp(-1 / (0.018 * rate)));   // the voice glides
        drift += (-drift / (0.4 * rate)) + g(z) * f.wobble * std::sqrt(2 / (0.4 * rate));
        const double vib = f.vibrato * std::min(1.0, std::max(0.0, since - 0.12) / 0.2) * std::sin(6.2831853 * 5.4 * t);
        amp += ((on ? 1.0 : 0.0) - amp) * (1 - std::exp(-1 / ((on ? 0.02 : 0.035) * rate)));
        const double hz = 440 * std::pow(2, (tone + drift + vib - 69) / 12);
        phase += hz / rate;
        phase -= std::floor(phase);
        double s = 0;
        for (int h = 1; h <= 24 && h * hz < 6000; ++h) {
            const double fr = h * hz;
            auto formant = [&](double m, double b) { return 1 / (1 + std::pow((fr - m) / b, 2)); };
            const double w = f.vowel ? (0.25 + formant(700, 130) + 0.7 * formant(1150, 150) + 0.3 * formant(2600, 250)) / h
                                     : (0.15 + formant(260, 160) + 0.12 * formant(1000, 200)) / std::pow(h, 1.4);
            s += w * std::sin(6.2831853 * h * phase);
        }
        noiseGen += (g(z) - noiseGen) * 0.25;
        a[i] = (float)(f.volume * (0.6 * s * amp + 0.02 * noiseGen * amp) + f.noise * noiseGen);
    }
    return a;
}

inline std::vector<Case> cases() {
    const std::vector<int> duckTune = {60, 62, 64, 65, 67, 67, 69, 69, 69, 69, 67};
    const std::vector<double> duckLengths = {.45, .45, .45, .45, .9, .9, .45, .45, .45, .45, .9};
    const std::vector<int> leaps = {57, 64, 60, 69, 62, 57, 65, 52};
    std::vector<Case> f;
    f.push_back({"nursery rhyme, mmm", row(duckTune, duckLengths, .06)});
    f.push_back({"low voice", row({45, 47, 48, 50, 52, 50, 48, 45}, {.5}, .06)});
    f.push_back({"high voice, la", row({72, 74, 76, 77, 79, 76, 72}, {.5}, .06)});
    f.back().vowel = true;
    f.push_back({"all 40 cents too high", row(duckTune, duckLengths, .06)});
    f.back().detuned = .4;
    f.push_back({"all 45 cents too low", row(duckTune, duckLengths, .06)});
    f.back().detuned = -.45;
    f.push_back({"strong vibrato", row({60, 64, 67, 64, 60}, {.9}, .08)});
    f.back().vibrato = .6;
    f.push_back({"slurred from below", row({60, 64, 62, 67, 65, 60}, {.55}, .07)});
    f.back().slideIn = 2.5;
    f.push_back({"connected without gaps", row({60, 62, 64, 62, 67, 64, 60}, {.45}, 0)});
    f.push_back({"big leaps", row(leaps, {.5}, .06)});
    f.push_back({"fast", row({60, 62, 64, 65, 67, 65, 64, 62, 60}, {.2}, .03)});
    f.push_back({"very quiet with noise", row(duckTune, duckLengths, .06)});
    f.back().volume = .02; f.back().noise = .0015;
    f.push_back({"repeated notes", row({64, 64, 64, 62, 62, 60, 60, 60, 60}, {.35}, .07)});
    f.push_back({"with rests", row({60, 0, 64, 0, 0, 67, 0, 72}, {.5}, .06)});
    return f;
}

struct Score { int expected = 0, actual = 0, hits = 0; double offset = 0; };

inline Score rateNotes(const std::vector<Note>& expected, const std::vector<Note>& actual, int cornerRadius = 0, double window = 0.1) {
    Score w;
    w.expected = (int)expected.size(), w.actual = (int)actual.size();
    std::vector<char> way(actual.size(), 0);
    for (auto& s : expected)
        for (size_t i = 0; i < actual.size(); ++i)
            if (!way[i] && actual[i].noteNumber == s.noteNumber + cornerRadius && std::abs(actual[i].start - s.start) < window) {
                way[i] = 1, ++w.hits, w.offset += actual[i].start - s.start;
                break;
            }
    if (w.hits) w.offset /= w.hits;
    return w;
}
