// Checks live detection, keys and the key finder: live_test live|random|notes|song [seed]
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "../src/live.h"
#include "../src/key.h"
#include "humming.h"

static double zz(std::mt19937& z, double a, double b) { return a + (b - a) * (z() / 4294967296.0); }

static std::vector<Note> live(const std::vector<float>& t, double rate, uint16_t mask, double& ms) {
    LiveDetector e;
    e.setUp(rate);
    std::vector<Note> n;
    LiveEvent v[64];
    LARGE_INTEGER a, b, f;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
    for (size_t o = 0; o < t.size(); o += 256) {
        const int k = e.calculate(&t[o], (int)std::min<size_t>(256, t.size() - o), mask, v, 64);
        for (int i = 0; i < k; ++i) {
            const double s = (o + v[i].position) / rate;
            if (v[i].on) n.push_back({s, s + 9, v[i].tone, v[i].strength});
            else if (!n.empty()) n.back().finish = s;
        }
    }
    QueryPerformanceCounter(&b);
    ms = 1000.0 * (b.QuadPart - a.QuadPart) / f.QuadPart;
    return n;
}

static std::vector<Case> randomCases(int seed, int number) {
    std::vector<Case> f;
    for (int s = seed; s < seed + number; ++s) {
        std::mt19937 z(s);
        const int scaleNotes[] = {0, 2, 4, 5, 7, 9, 11}, root = (int)zz(z, 43, 66);
        std::vector<int> t; std::vector<double> l;
        int level = (int)zz(z, 0, 5);
        const double beat = zz(z, .28, .6);
        for (int i = 0; i < 12; ++i) {
            level = std::clamp(level + (int)std::lround(zz(z, -3, 3)), 0, 10);
            t.push_back(zz(z, 0, 1) < .1 && i ? 0 : root + scaleNotes[level % 7] + 12 * (level / 7));
            l.push_back(beat * (zz(z, 0, 1) < .25 ? 2 : 1));
        }
        Case x{"random", row(t, l, zz(z, .02, .1))};
        x.vibrato = zz(z, 0, .5), x.detuned = zz(z, -.3, .3), x.slideIn = zz(z, 0, 2), x.noise = zz(z, 0, .006), x.volume = zz(z, .05, .5);
        x.vowel = zz(z, 0, 1) < .5, x.wobble = zz(z, .03, .15);
        x.root = root % 12;
        f.push_back(x);
    }
    return f;
}

// Simple artificial song: chords, bass, melody, drums
static std::vector<float> song(int key, int seed, double rate) {
    std::mt19937 z(seed * 97 + key);
    std::normal_distribution<double> g(0, 1);
    const bool minorScore = key > 12;
    const int root = (key - 1) % 12;
    const int dur[] = {0, 2, 4, 5, 7, 9, 11}, mol[] = {0, 2, 3, 5, 7, 8, 10};
    const int* le = minorScore ? mol : dur;
    const int progressionsMajor[][4] = {{0, 4, 5, 3}, {0, 5, 3, 4}, {0, 3, 4, 0}, {5, 3, 0, 4}, {0, 2, 3, 4}};
    const int progressionsMinor[][4] = {{0, 5, 2, 6}, {0, 3, 4, 0}, {0, 6, 5, 6}, {0, 5, 3, 4}, {0, 2, 6, 3}};
    const int* fo = minorScore ? progressionsMinor[z() % 5] : progressionsMajor[z() % 5];
    const double beat = 60 / zz(z, 80, 150), tuning = zz(z, -.3, .3);
    std::vector<float> a((size_t)(30 * rate));
    auto tone = [&](double midi, double fromWhere, double writeVar, double loudness, double dull) {
        const double hz = 440 * std::pow(2, (midi + tuning - 69) / 12);
        double ph = zz(z, 0, 1);
        for (size_t i = (size_t)(fromWhere * rate); i < a.size() && i < (size_t)((fromWhere + writeVar) * rate); ++i) {
            const double t = i / rate - fromWhere, h = std::min(1.0, t / .01) * std::exp(-t * 1.2) * std::min(1.0, (writeVar - t) / .02);
            ph += hz / rate;
            double s = 0;
            for (int k = 1; k <= 8; ++k) s += std::sin(6.2831853 * k * ph) / std::pow(k, dull);
            a[i] += (float)(loudness * h * s);
        }
    };
    int st = 0;
    for (int timing = 0; timing * 4 * beat < 30; ++timing) {
        const double t0 = timing * 4 * beat;
        const int s = fo[timing % 4];
        for (int k = 0; k < 3; ++k) tone(60 + (root + le[(s + 2 * k) % 7]) % 12, t0, 4 * beat, .08, 1.2);
        for (int b = 0; b < 4; ++b) tone(36 + (root + le[s]) % 12, t0 + b * beat, beat * .9, .22, 1.6);
        for (int b = 0; b < 8; ++b) {
            if (zz(z, 0, 1) < .35) continue;
            st = zz(z, 0, 1) < .5 ? (s + 2 * (z() % 3)) % 7 : std::clamp(st + (int)(z() % 3) - 1, 0, 6);
            tone(72 + (root + le[st]) % 12, t0 + b * beat / 2, beat * .45, .1, 1.1);
        }
        for (int b = 0; b < 4; ++b) {
            double ph = 0;
            for (size_t i = 0; i < (size_t)(.18 * rate); ++i) {
                const size_t o = (size_t)((t0 + b * beat) * rate) + i;
                if (o >= a.size()) break;
                const double t = i / rate;
                ph += (50 + 110 * std::exp(-t * 35)) / rate;
                a[o] += (float)(.4 * std::exp(-t * 18) * std::sin(6.2831853 * ph));
                if (b % 2) a[o] += (float)(.15 * std::exp(-t * 22) * g(z));
                const size_t o2 = o + (size_t)(beat / 2 * rate);
                if (o2 < a.size() && t < .05) a[o2] += (float)(.08 * std::exp(-t * 80) * g(z));
            }
        }
    }
    return a;
}

int main(int c, char** v) {
    const char* mode = c > 1 ? v[1] : "live";
    const int seed = c > 2 ? atoi(v[2]) : 100;
    if (!strcmp(mode, "live") || !strcmp(mode, "random")) {
        int expected = 0, actual = 0, tr = 0, sk = 0, ik = 0, tk = 0;
        std::vector<double> late;
        double calc = 0, seconds = 0;
        for (double rate : {48000.0, 44100.0})
        for (auto& f : !strcmp(mode, "live") ? cases() : randomCases(seed, 25)) {
            const auto t = hum(f, rate);
            double ms = 0;
            auto n = live(t, rate, kAllNotes, ms);
            calc += ms, seconds += 1000 * t.size() / rate;
            Score w = rateNotes(f.expected, n, 0, .15);
            for (auto& s : f.expected) for (auto& i : n) if (i.noteNumber == s.noteNumber && std::abs(i.start - s.start) < .15) { late.push_back(i.start - s.start); break; }
            expected += w.expected, actual += w.actual, tr += w.hits;
            if (!strcmp(mode, "live")) printf("%-26s expected %2d got %2d correct %2d offset %3.0f ms\n", f.name, w.expected, w.actual, w.hits, 1000 * w.offset);
            if (!strcmp(mode, "live") && w.actual > w.expected + 1 && rate > 45000) { for (auto& s : f.expected) printf(" %.2f:%d", s.start, s.noteNumber); printf("\n   ->"); for (auto& i : n) printf(" %.2f-%.2f:%d", i.start, i.finish, i.noteNumber); printf("\n"); }
            if (f.root >= 0) {
                n = live(t, rate, keyMask(1 + f.root), ms);
                w = rateNotes(f.expected, n, 0, .15);
                sk += w.expected, ik += w.actual, tk += w.hits;
            }
        }
        std::sort(late.begin(), late.end());
        printf("LIVE %s %d: expected %d got %d correct %d (%.1f %%) / with key: got %d correct %d (%.1f %%) / mean delay %.0f ms, 90 %% below %.0f ms / CPU time %.2f %%\n",
               mode, seed, expected, actual, tr, 100. * tr / expected, ik, tk, sk ? 100. * tk / sk : 0, 1000 * late[late.size() / 2], 1000 * late[late.size() * 9 / 10], 100 * calc / seconds);
        return 0;
    }
    int good = 0, related = 0, certain = 0, certainGood = 0, number = 0;
    if (!strcmp(mode, "song")) {
        for (int s = seed; s < seed + 1; ++s) for (int k = 1; k <= 24; ++k) {
            const auto t = song(k, s, 22050);
            const auto r = keyFromAudio(t.data(), t.size(), 22050);
            ++number;
            good += r.keys[0] == k;
            related += keyMask(r.keys[0]) == keyMask(k);
            certain += r.certain; certainGood += r.certain && keyMask(r.keys[0]) == keyMask(k);
        }
    } else {
        // Melodies that focus on the root, third and fifth
        for (int s = seed; s < seed + 200; ++s) {
            std::mt19937 z(s);
            const int k = 1 + z() % 24, root = 55 + (k - 1) % 12 - 7;
            const int dur[] = {0, 2, 4, 5, 7, 9, 11}, mol[] = {0, 2, 3, 5, 7, 8, 10};
            Melody m;
            double t = 0;
            int st = 2 * (z() % 3);
            for (int i = 0; i < 14; ++i) {
                if (i == 13) st = 0;
                const bool unity = i % 4 == 0;
                if (unity && st % 2) st = std::max(0, st - 1);
                const double l = (unity ? .8 : .4) * (i == 13 ? 2 : 1);
                m.notes.push_back({t, t + l * .9, root + (k <= 12 ? dur : mol)[st % 7] + 12 * (st / 7), 90});
                t += l;
                st = std::clamp(st + (int)(z() % 5) - 2, 0, 8);
            }
            const auto r = keyFromNotes(m);
            ++number;
            good += r.keys[0] == k;
            related += keyMask(r.keys[0]) == keyMask(k);
            certain += r.certain; certainGood += r.certain && keyMask(r.keys[0]) == keyMask(k);
        }
        // Snapping to the key
        Melody m;
        m.curve.assign(400, 0);
        m.notes = {{0, 1, 61, 90}, {1, 2, 61, 90}, {2, 3, 64, 90}};
        for (int i = 0; i < 86; ++i) m.curve[i] = 60.8f, m.curve[i + 87] = 60.8f;
        const auto a = snapToKey(m, keyMask(1)), b = snapToKey(m, 1 << 7), d = snapToKey(m, kAllNotes);
        const bool ok = a.notes[0].noteNumber == 60 && a.notes[1].noteNumber == 60 && a.notes[2].noteNumber == 64 && b.notes[2].noteNumber == 67 &&
                        d.notes[0].noteNumber == 61 && keyMask(6) == keyMask(13 + 2) && keyName(6) == "F Major" && keyName(22) == "A Minor";
        Melody duckTune;
        const auto every = cases();
        for (auto& n : every[0].expected) duckTune.notes.push_back(n);
        printf("       Nursery rhyme: %s, %s, %s\n", keyName(keyFromNotes(duckTune).keys[0]).c_str(), keyName(keyFromNotes(duckTune).keys[1]).c_str(), keyName(keyFromNotes(duckTune).keys[2]).c_str());
        printf("%s Notes move to the nearest note that fits\n", ok ? "ok    " : "WRONG");
    }
    printf("KEY %s %d: note set correct %d/%d, major/minor also correct %d / reported as certain %d, of these note set correct %d\n", mode, seed, related, number, good, certain, certainGood);
    return 0;
}
