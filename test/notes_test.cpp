// Checks the detection: notes_test <folder with onnxruntime.dll> <nmp.onnx> [verbose]
#include <windows.h>
#include <chrono>
#include <cstdio>
#include "../src/midi.h"
#include "humming.h"

int wmain(int c, wchar_t** v) {
    if (c < 3) return 2;
    const bool verbose = c > 3;
    int expected = 0, actual = 0, hits = 0, perfect = 0;
    auto f = cases();
    if (verbose && !wcscmp(v[3], L"random")) {
        // Melodies that nothing was tuned on
        f.clear();
        const int seed = c > 4 ? _wtoi(v[4]) : 100;
        for (int s = seed; s < seed + 15; ++s) {
            std::mt19937 z(s);
            auto r = [&](double a, double b) { return a + (b - a) * (z() / 4294967296.0); };
            const int scaleNotes[] = {0, 2, 4, 5, 7, 9, 11}, root = (int)r(43, 66);
            std::vector<int> t; std::vector<double> l;
            int level = (int)r(0, 5);
            const double beat = r(.28, .6);
            for (int i = 0; i < 12; ++i) {
                level = std::clamp(level + (int)std::lround(r(-3, 3)), 0, 10);
                t.push_back(r(0, 1) < .1 && i ? 0 : root + scaleNotes[level % 7] + 12 * (level / 7));
                l.push_back(beat * (r(0, 1) < .25 ? 2 : 1));
            }
            Case x{"random melody", row(t, l, r(.02, .1))};
            x.vibrato = r(0, .5), x.detuned = r(-.4, .4), x.slideIn = r(0, 2), x.noise = r(0, .006), x.volume = r(.05, .5);
            x.vowel = r(0, 1) < .5, x.wobble = r(.03, .18);
            f.push_back(x);
        }
    }
    for (auto& x : f) {
        const auto tone = hum(x, 48000);
        const auto t0 = std::chrono::steady_clock::now();
        auto t22 = resample(tone.data(), tone.size(), 48000, 22050);
        float s = 0;
        for (float w : t22) s = std::max(s, std::abs(w));
        for (float& w : t22) w *= .8f / s;
        Melody m;
        try { m = buildMelody(runModel(t22, v[1], v[2]), t22); }
        catch (const std::exception& e) { printf("ERROR %s\n", e.what()); return 1; }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const Score w = rateNotes(x.expected, m.notes);
        expected += w.expected, actual += w.actual, hits += w.hits;
        const bool p = w.hits == w.expected && w.actual == w.expected;
        perfect += p;
        printf("%-28s expected %2d  detected %2d  correct %2d  offset %+4.0f ms  tuning %+.2f  %5.0f ms for %.1f s %s\n", x.name,
               w.expected, w.actual, w.hits, 1000 * w.offset, m.detuning, ms, m.length, p ? "" : "<--");
        if (verbose && !p) {
            printf("   expected:"); for (auto& n : x.expected) printf(" %.2f:%d", n.start, n.noteNumber);
            printf("\n   got: "); for (auto& n : m.notes) printf(" %.2f-%.2f:%d", n.start, n.finish, n.noteNumber);
            printf("\n");
        }
    }
    // MIDI position in the bar
    Melody m;
    m.notes = {{1.0, 1.5, 60, 90}, {1.5, 2.0, 62, 90}};
    Timing t; t.tempo = 120;
    const bool a = std::abs(zeroPoint(m, t) - 1.0) < 1e-9;
    t.wasRunning = true; t.offset = 1;   // start on beat 2, first note 2 quarters later = beat 4
    const bool b = std::abs(zeroPoint(m, t) + 0.5) < 1e-9;
    const auto d = midiFile(m, t);
    printf("MIDI: song stopped %s, song playing %s, %zu bytes\n", a ? "ok" : "WRONG", b ? "ok" : "WRONG", d.size());
    printf("TOTAL expected %d detected %d correct %d, without errors %d of %zu\n", expected, actual, hits, perfect, f.size());
    return a && b ? 0 : 1;
}
