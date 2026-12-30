// Fast pitch detection while humming. Runs in the audio thread: don't allocate memory, don't wait.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

struct LiveEvent { int position; int tone; int strength; bool on; };

class LiveDetector {
public:
    void setUp(double rate);
    void emptyOut();
    // Writes at most "space" events and returns how many
    int calculate(const float* x, int n, uint16_t mask, LiveEvent* off, int space);
    int tone() const { return tone_; }      // sounding note or -1
    void forget() { tone_ = -1; }

private:
    void measure();
    void step(int position, uint16_t mask, LiveEvent* off, int space, int& number);

    struct Filter {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        double operator()(double x) {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    double fs_ = 12000;
    int divider_ = 4, counter_ = 0, hop_ = 60, sinceHop_ = 0, window_ = 300, tauMin_ = 10, tauMax_ = 170;
    Filter high_, low1_, low2_;
    std::vector<float> ring_, block_;
    std::vector<double> d_;
    size_t position_ = 0;

    double pitchHeight_ = 0, unclear_ = 1, loudness_ = 0;            // last measurement
    std::array<double, 8> history_{};
    int voiced_ = 0, muted_ = 0;
    double floor_ = 1e-4, peak_ = 0, valley_ = 0, quietLevel_ = 0, tune_ = 0;
    bool low_ = false;
    int tone_ = -1, candidate_ = -1, waiting_ = 0, onset_ = 0;
};
