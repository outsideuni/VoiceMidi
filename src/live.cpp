#include "live.h"
#include <algorithm>
#include <cmath>
#include "key.h"

void LiveDetector::setUp(double rate) {
    divider_ = std::max(1, (int)std::lround(rate / 12000));
    fs_ = rate / divider_;
    hop_ = (int)std::lround(0.005 * fs_);
    window_ = (int)(0.025 * fs_);
    tauMin_ = std::max(2, (int)(fs_ / 1100));
    tauMax_ = (int)(fs_ / 72) + 2;
    ring_.assign(window_ + tauMax_ + 2, 0.f);
    block_.assign(ring_.size(), 0.f);
    d_.assign(tauMax_ + 2, 1.0);
    auto makeFilter = [&](double hz, double q, bool highpass) {
        const double w = 2 * 3.14159265358979 * hz / rate, c = std::cos(w), a = std::sin(w) / (2 * q), n = 1 + a;
        Filter f;
        f.b0 = f.b2 = (highpass ? 1 + c : 1 - c) / 2 / n;
        f.b1 = (highpass ? -(1 + c) : 1 - c) / n;
        f.a1 = -2 * c / n;
        f.a2 = (1 - a) / n;
        return f;
    };
    high_ = makeFilter(60, 0.707, true);
    low1_ = makeFilter(1800, 0.541, false);
    low2_ = makeFilter(1800, 1.307, false);
    emptyOut();
}

void LiveDetector::emptyOut() {
    std::fill(ring_.begin(), ring_.end(), 0.f);
    for (auto* f : {&high_, &low1_, &low2_}) f->z1 = f->z2 = 0;
    counter_ = sinceHop_ = voiced_ = muted_ = waiting_ = onset_ = 0;
    position_ = 0;
    floor_ = 1e-4; peak_ = valley_ = quietLevel_ = tune_ = 0;
    low_ = false;
    tone_ = candidate_ = -1;
}

int LiveDetector::calculate(const float* x, int n, uint16_t mask, LiveEvent* off, int space) {
    int number = 0;
    if (ring_.empty()) return 0;
    for (int i = 0; i < n; ++i) {
        const double w = low2_(low1_(high_(std::isfinite(x[i]) ? x[i] : 0.f)));
        if (++counter_ < divider_) continue;
        counter_ = 0;
        ring_[position_] = (float)w;
        position_ = (position_ + 1) % ring_.size();
        if (++sinceHop_ < hop_) continue;
        sinceHop_ = 0;
        measure();
        step(i, mask, off, space, number);
    }
    return number;
}

// Fundamental frequency with the YIN method (de Cheveigne and Kawahara, 2002)
void LiveDetector::measure() {
    const size_t g = ring_.size();
    for (size_t i = 0; i < g; ++i) block_[i] = ring_[(position_ + i) % g];
    const float* x = block_.data() + g - (window_ + tauMax_ + 1);
    const int brief = 3 * hop_;
    double e = 0;
    for (size_t i = g - brief; i < g; ++i) e += block_[i] * block_[i];
    loudness_ = std::sqrt(e / brief);
    double sum = 0;
    d_[0] = 1;
    const float* finish = x + tauMax_ + 1;    // newest window
    for (int tau = 1; tau <= tauMax_; ++tau) {
        float s = 0;
        for (int j = 0; j < window_; ++j) { const float a = finish[j] - finish[j - tau]; s += a * a; }
        sum += s;
        d_[tau] = sum > 0 ? s * tau / sum : 1;
    }
    int best = -1;
    for (int tau = tauMin_; tau < tauMax_; ++tau)
        if (d_[tau] < 0.12) {
            while (tau + 1 < tauMax_ && d_[tau + 1] < d_[tau]) ++tau;
            best = tau;
            break;
        }
    if (best < 0) best = (int)(std::min_element(d_.begin() + tauMin_, d_.begin() + tauMax_) - d_.begin());
    unclear_ = d_[best];
    const double l = d_[best - 1], c = d_[best], r = d_[best + 1], denominator = l - 2 * c + r;
    const double tau = best + (std::abs(denominator) > 1e-12 ? std::clamp(0.5 * (l - r) / denominator, -0.5, 0.5) : 0);
    pitchHeight_ = 69 + 12 * std::log2(fs_ / tau / 440);
}

void LiveDetector::step(int position, uint16_t mask, LiveEvent* off, int space, int& number) {
    auto emit = [&](int tone, bool on) {
        const int st = std::clamp((int)std::lround(127 + 1.6 * 20 * std::log10(std::max(loudness_, 1e-5) / 0.35)), 30, 120);
        if (number < space) off[number++] = {position, tone, st, on};
    };
    const double openLevel = std::max(0.0015, 4 * floor_), closeLevel = 0.45 * openLevel;
    const bool clearness = loudness_ > closeLevel && unclear_ < (tone_ < 0 ? 0.16 : 0.3);
    if (!clearness && tone_ < 0) floor_ = std::clamp(loudness_ < floor_ ? 0.7 * floor_ + 0.3 * loudness_ : floor_ * 1.004, 2e-5, 0.01);

    if (clearness) {
        std::move_backward(history_.begin(), history_.end() - 1, history_.end());
        history_[0] = pitchHeight_;
        ++voiced_;
        muted_ = 0;
    } else {
        ++muted_;
        if (tone_ < 0 || muted_ > 3) voiced_ = 0;
    }
    if (tone_ >= 0 && (loudness_ < closeLevel || loudness_ < 0.06 * peak_ || muted_ >= 8)) {
        emit(tone_, false);
        tone_ = candidate_ = -1;
        voiced_ = waiting_ = onset_ = 0;
        quietLevel_ = loudness_;
        return;
    }
    if (tone_ < 0) quietLevel_ = std::min(quietLevel_, loudness_);
    if (!clearness || voiced_ < 3) return;
    const double middle = std::max(std::min(history_[0], history_[1]), std::min(std::max(history_[0], history_[1]), history_[2]));
    const double glide = voiced_ >= 4 ? std::abs(history_[0] - history_[3]) : 1;   // semitones in 15 ms
    // If someone hums steadily too high or too low, they should still get the intended notes
    const double intended = middle - tune_;
    const int fresh = nearestNote(intended, mask);
    if (tone_ >= 0 && fresh == tone_ && glide < 0.25 && std::abs(intended - fresh) < 0.7)
        tune_ = std::clamp(tune_ + 0.012 * (intended - fresh), -0.5, 0.5);

    if (tone_ < 0) {
        ++waiting_;
        if (loudness_ < std::max(openLevel, 1.5 * quietLevel_)) { waiting_ = 0; return; }   // only the decay of the last note
        if (glide > 0.13 && waiting_ < 20) return;
        tone_ = fresh;
        waiting_ = 0;
        peak_ = loudness_;
        low_ = false;
        onset_ = 0;
        emit(tone_, true);
        return;
    }
    // New note: clearly closer to the other note and steady for a moment
    if (fresh != tone_ && std::abs(intended - tone_) - std::abs(intended - fresh) > 0.55) {
        waiting_ = fresh == candidate_ ? waiting_ + 1 : 1;
        candidate_ = fresh;
        // A semitone without a new onset can also be vibrato, so check longer
        const int patience = std::abs(fresh - tone_) == 1 && !onset_ ? 9 : 4;
        if ((waiting_ >= patience && glide < 0.16) || waiting_ >= 20) {
            emit(tone_, false);
            tone_ = fresh;
            emit(tone_, true);
            peak_ = loudness_;
            low_ = false;
            waiting_ = onset_ = 0;
            candidate_ = -1;
        }
        return;
    }
    waiting_ = 0;
    candidate_ = -1;
    // Same note started again: loudness drops and rises again
    peak_ = std::max(loudness_, peak_ * 0.997);
    if (loudness_ < 0.55 * peak_) valley_ = low_ ? std::min(valley_, loudness_) : loudness_, low_ = true;
    else if (low_ && loudness_ > 1.6 * valley_) low_ = false, onset_ = 1;
    // Wait first to see whether the voice moves to another note
    if (onset_ && ((++onset_ > 5 && glide < 0.1) || onset_ > 20)) {
        emit(tone_, false);
        emit(tone_, true);
        peak_ = loudness_;
        onset_ = 0;
    }
}
