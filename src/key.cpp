#include "key.h"
#include <algorithm>
#include <cmath>
#include <complex>

namespace {
constexpr double kPi = 3.14159265358979323846;
using Twelve = std::array<double, 12>;

// Our own weights: how important the twelve notes, counted from the root, are in a key
constexpr Twelve kMajor{1,0,.45,0,.6,.45,0,.8,0,.5,0,.35};
constexpr Twelve kMinor{1,0,.4,.6,0,.45,0,.8,.38,0,.42,0};

double similar(const Twelve& h, const Twelve& p, int root) {
    double mh = 0, mp = 0, hp = 0, hh = 0, pp = 0;
    for (int i = 0; i < 12; ++i) mh += h[i] / 12, mp += p[i] / 12;
    for (int i = 0; i < 12; ++i) {
        const double a = h[(i + root) % 12] - mh, b = p[i] - mp;
        hp += a * b, hh += a * a, pp += b * b;
    }
    return hh > 0 ? hp / std::sqrt(hh * pp) : 0;
}

// foreign: penalty for notes that don't occur in the key at all
KeySuggestion ranking(const Twelve& h, const Twelve& bonus, double foreign = 0) {
    double everything = 1e-12;
    for (double w : h) everything += w;
    const auto penalty = [&](int key) {
        double s = 0;
        for (int t = 0; t < 12; ++t) if (!allowed(keyMask(key), t)) s += h[t];
        return foreign * s / everything;
    };
    std::array<std::pair<double, int>, 24> r;
    for (int g = 0; g < 12; ++g) {
        r[g] = {similar(h, kMajor, g) + bonus[g] - penalty(1 + g), 1 + g};
        r[12 + g] = {similar(h, kMinor, g) + bonus[g] - penalty(13 + g), 13 + g};
    }
    // A major key and its minor three semitones lower have the same notes: rate them together
    std::array<std::pair<double, int>, 12> p;
    for (int g = 0; g < 12; ++g) p[g] = {std::max(r[g].first, r[12 + (g + 9) % 12].first), g};
    std::sort(p.begin(), p.end(), [](auto& a, auto& b) { return a.first > b.first; });
    KeySuggestion v;
    const auto couple = [&](int g) {
        const int dur = 1 + g, minorScore = 13 + (g + 9) % 12;
        return r[dur - 1].first >= r[minorScore - 1].first ? std::pair(dur, minorScore) : std::pair(minorScore, dur);
    };
    v.keys = {couple(p[0].second).first, couple(p[0].second).second, couple(p[1].second).first};
    v.certain = p[0].first > 0.6 && p[0].first - p[1].first > 0.08;
    return v;
}

void fft(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t l = 2; l <= n; l <<= 1) {
        const std::complex<double> s = std::polar(1.0, -2 * kPi / l);
        for (size_t i = 0; i < n; i += l) {
            std::complex<double> w = 1;
            for (size_t k = 0; k < l / 2; ++k, w *= s) {
                const auto u = a[i + k], v = a[i + k + l / 2] * w;
                a[i + k] = u + v, a[i + k + l / 2] = u - v;
            }
        }
    }
}
}  // namespace

uint16_t keyMask(int key) {
    if (key < 1 || key > 24) return kAllNotes;
    static const int dur[] = {0, 2, 4, 5, 7, 9, 11}, minorScore[] = {0, 2, 3, 5, 7, 8, 10};
    uint16_t m = 0;
    for (int i = 0; i < 7; ++i) m |= 1 << (((key - 1) % 12 + (key <= 12 ? dur[i] : minorScore[i])) % 12);
    return m;
}

std::string keyName(int key) {
    static const char* n[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    if (key == kKeyCustom) return "Custom";
    if (key < 1 || key > 24) return "Off";
    return std::string(n[(key - 1) % 12]) + (key <= 12 ? " Major" : " Minor");
}

int nearestNote(double exact, uint16_t mask) {
    if (!(mask & kAllNotes)) mask = kAllNotes;
    const int middle = (int)std::lround(exact);
    int best = middle;
    double farAway = 1e9;
    for (int t = middle - 12; t <= middle + 12; ++t)
        if (t >= 0 && t < 128 && allowed(mask, t) && std::abs(t - exact) < farAway - 1e-9) farAway = std::abs(t - exact), best = t;
    return std::clamp(best, 0, 127);
}

Melody snapToKey(const Melody& m, uint16_t mask) {
    Melody a = m;
    // Between two equally close notes, the overall tendency of the voice at this note decides.
    // This way the same hummed note lands on the same note in the whole melody.
    std::array<double, 128> leaning{};
    std::array<int, 128> number{};
    for (auto& n : m.notes)
        for (size_t i = (size_t)(n.start / m.curveStep); i < m.curve.size() && i * m.curveStep < n.finish; ++i)
            if (m.curve[i] > 0 && std::abs(m.curve[i] - m.detuning - n.noteNumber) < 0.8)
                leaning[n.noteNumber] += m.curve[i] - m.detuning - n.noteNumber, ++number[n.noteNumber];
    for (auto& n : a.notes)
        if (const int t = n.noteNumber; !allowed(mask, t))
            n.noteNumber = nearestNote(t + (number[t] ? std::clamp(leaning[t] / number[t], -0.45, 0.45) : 0), mask);
    return a;
}

KeySuggestion keyFromNotes(const Melody& m) {
    Twelve h{}, z{};
    if (m.notes.size() < 3) return {};
    for (auto& n : m.notes) h[n.noteNumber % 12] += std::min(n.finish - n.start, 1.5);
    // Melodies mostly end and often begin on the root
    z[m.notes.back().noteNumber % 12] += 0.08;
    z[m.notes.front().noteNumber % 12] += 0.05;
    return ranking(h, z, 1.5);
}

KeySuggestion keyFromAudio(const float* fileBytes, size_t total, double rate) {
    constexpr double fs = 11025;
    constexpr size_t N = 8192, step = 4096;
    const auto t = resample(fileBytes, total, rate, fs);
    if (t.size() < 2 * N) return {};
    struct Peak { double tone, weight; };
    std::vector<Peak> every;
    std::vector<std::complex<double>> x(N);
    std::vector<double> b(N / 2);
    double loudest = 0;
    std::vector<std::pair<size_t, double>> frame;
    for (size_t o = 0; o + N <= t.size(); o += step) {
        for (size_t i = 0; i < N; ++i) x[i] = t[o + i] * (0.5 - 0.5 * std::cos(2 * kPi * i / N));
        fft(x);
        double big = 0;
        for (size_t i = 0; i < N / 2; ++i) b[i] = std::abs(x[i]);
        const size_t fromWhere = (size_t)(50 * N / fs), until = (size_t)(2000 * N / fs);
        for (size_t i = fromWhere; i < until; ++i) big = std::max(big, b[i]);
        if (big < 1e-3) continue;
        loudest = std::max(loudest, big);
        frame.push_back({every.size(), big});
        for (size_t i = fromWhere; i < until; ++i) {
            if (b[i] < 0.02 * big || b[i] <= b[i - 1] || b[i] < b[i + 1]) continue;
            const double l = std::log(b[i - 1] + 1e-12), c = std::log(b[i]), r = std::log(b[i + 1] + 1e-12);
            // Drums and noise have wide hills, tones have narrow peaks
            if (c - 0.5 * (std::log(b[i - 3] + 1e-12) + std::log(b[i + 3] + 1e-12)) < 1.2) continue;
            const double hz = (i + 0.5 * (l - r) / (l - 2 * c + r)) * fs / N;
            every.push_back({69 + 12 * std::log2(hz / 440), std::sqrt(b[i] / big) / (1 + std::pow(hz / 600, 2))});
        }
    }
    // Very quiet parts count less
    for (size_t k = 0; k < frame.size(); ++k)
        for (size_t i = frame[k].first; i < (k + 1 < frame.size() ? frame[k + 1].first : every.size()); ++i)
            every[i].weight *= std::min(1.0, 5 * frame[k].second / loudest);
    if (every.size() < 20) return {};
    // Common tuning of the song
    std::complex<double> s = 0;
    for (auto& p : every) s += std::polar(p.weight, 2 * kPi * p.tone);
    const double tune = std::arg(s) / (2 * kPi);
    Twelve h{}, z{};
    for (auto& p : every) {
        const double tone = p.tone - tune;
        const int r = (int)std::lround(tone);
        const double rest = tone - r;
        h[((r % 12) + 12) % 12] += p.weight * std::exp(-rest * rest / 0.08);
    }
    return ranking(h, z);
}
