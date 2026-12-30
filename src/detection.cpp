#include "detection.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include "onnxruntime_c_api.h"

namespace {
constexpr int kRate = 22050, kHop = 256, kWindow = 2 * kRate - kHop;  // 43844
constexpr int kImages = 172, kEdge = 15;
constexpr int kLeadIn = kEdge * kHop;               // 3840
constexpr int kStep = kWindow - 2 * kLeadIn;    // 36164
constexpr int kLowest = 21;                         // MIDI number of the first key
constexpr double kPi = 3.14159265358979323846;
// Center of the three contour steps per semitone; the small offset was measured with pure test tones
constexpr double kMiddle = 1.17;

const OrtApi* gApi = nullptr;
OrtEnv* gEnvironment = nullptr;
OrtSession* gSession = nullptr;
std::mutex gLock;

void checkStatus(OrtStatus* s) {
    if (!s) return;
    std::string t = gApi->GetErrorMessage(s);
    gApi->ReleaseStatus(s);
    throw std::runtime_error(t);
}

void loadModel(const std::wstring& folder, const std::wstring& model) {
    if (gSession) return;
    // Full path: always uses our own runtime, never one from another plugin or from Windows
    HMODULE dll = LoadLibraryExW((folder + L"\\onnxruntime.dll").c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!dll) throw std::runtime_error("onnxruntime.dll is missing (" + std::to_string(GetLastError()) + ")");
    using GetBase = const OrtApiBase*(ORT_API_CALL*)();
    auto obtain = reinterpret_cast<GetBase>(reinterpret_cast<void*>(GetProcAddress(dll, "OrtGetApiBase")));
    if (!obtain) throw std::runtime_error("onnxruntime.dll does not match");
    gApi = obtain()->GetApi(ORT_API_VERSION);
    if (!gApi) throw std::runtime_error("onnxruntime.dll has the wrong version");
    if (!gEnvironment) {
        checkStatus(gApi->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "VoiceMidi", &gEnvironment));
        if (OrtStatus* s = gApi->DisableTelemetryEvents(gEnvironment)) gApi->ReleaseStatus(s);
    }
    OrtSessionOptions* o = nullptr;
    checkStatus(gApi->CreateSessionOptions(&o));
    checkStatus(gApi->SetIntraOpNumThreads(o, 2));
    checkStatus(gApi->SetInterOpNumThreads(o, 1));
    checkStatus(gApi->AddSessionConfigEntry(o, "session.intra_op.allow_spinning", "0"));
    OrtStatus* s = gApi->CreateSession(gEnvironment, model.c_str(), o, &gSession);
    gApi->ReleaseSessionOptions(o);
    checkStatus(s);
}

double median(std::vector<float> v) {
    if (v.empty()) return 0;
    auto m = v.begin() + v.size() / 2;
    std::nth_element(v.begin(), m, v.end());
    return *m;
}
}  // namespace

std::vector<float> resample(const float* d, size_t n, double rate, double target) {
    if (n == 0) return {};
    const double f = target / rate, limit = std::min(1.0, f) * 0.94;
    const int half = (int)std::ceil(20.0 / limit);
    std::vector<float> off((size_t)std::floor(n * f));
    for (size_t i = 0; i < off.size(); ++i) {
        const double p = i / f;
        const long middle = (long)std::floor(p);
        double sum = 0;
        for (long k = middle - half + 1; k <= middle + half; ++k) {
            if (k < 0 || k >= (long)n) continue;
            const double x = p - k, w = 0.5 + 0.5 * std::cos(kPi * x / (half + 1));
            const double a = kPi * x * limit;
            sum += d[k] * w * limit * (std::abs(a) < 1e-9 ? 1.0 : std::sin(a) / a);
        }
        off[i] = (float)sum;
    }
    return off;
}

ModelOutput runModel(const std::vector<float>& tone, const std::wstring& folder,
                            const std::wstring& model, const std::function<void(float)>& progress) {
    std::lock_guard<std::mutex> l(gLock);
    loadModel(folder, model);

    ModelOutput off;
    off.steps = (int)(tone.size() / kHop) + 1;
    off.note.assign((size_t)off.steps * 88, 0.f);
    off.onsets.assign((size_t)off.steps * 88, 0.f);
    off.contour.assign((size_t)off.steps * 264, 0.f);

    std::vector<float> window(kWindow);
    OrtMemoryInfo* mi = nullptr;
    checkStatus(gApi->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &mi));
    const int total = (int)((tone.size() + kStep - 1) / kStep);
    std::vector<uint8_t> taken(off.steps, 0);
    try {
        for (int w = 0; w < total; ++w) {
            const long start = (long)w * kStep - kLeadIn;
            for (int i = 0; i < kWindow; ++i) {
                const long k = start + i;
                window[i] = (k >= 0 && k < (long)tone.size()) ? tone[k] : 0.f;
            }
            const int64_t form[3] = {1, kWindow, 1};
            OrtValue* incoming = nullptr;
            checkStatus(gApi->CreateTensorWithDataAsOrtValue(mi, window.data(), window.size() * 4, form, 3,
                                                         ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &incoming));
            const char* inName[] = {"serving_default_input_2:0"};
            // :0 = contour, :1 = notes, :2 = onsets (as in basic_pitch/inference.py)
            const char* outName[] = {"StatefulPartitionedCall:0", "StatefulPartitionedCall:1",
                                     "StatefulPartitionedCall:2"};
            const OrtValue* e[] = {incoming};
            OrtValue* a[3] = {};
            OrtStatus* s = gApi->Run(gSession, nullptr, inName, e, 1, outName, 3, a);
            gApi->ReleaseValue(incoming);
            checkStatus(s);
            float *contour, *note, *onsets;
            checkStatus(gApi->GetTensorMutableData(a[0], (void**)&contour));
            checkStatus(gApi->GetTensorMutableData(a[1], (void**)&note));
            checkStatus(gApi->GetTensorMutableData(a[2], (void**)&onsets));
            for (int b = (w == 0 ? 0 : kEdge - 1); b < kImages; ++b) {
                if (b > kImages - kEdge && w + 1 < total) break;
                const long oneSample = start + (long)b * kHop;
                const long z = std::lround((double)oneSample / kHop);
                if (z < 0 || z >= off.steps || taken[z]) continue;
                taken[z] = 1;
                std::copy_n(contour + b * 264, 264, &off.contour[z * 264]);
                std::copy_n(note + b * 88, 88, &off.note[z * 88]);
                std::copy_n(onsets + b * 88, 88, &off.onsets[z * 88]);
            }
            for (auto* v : a) gApi->ReleaseValue(v);
            if (progress) progress((w + 1.f) / total);
        }
    } catch (...) {
        gApi->ReleaseMemoryInfo(mi);
        throw;
    }
    gApi->ReleaseMemoryInfo(mi);
    return off;
}

Melody buildMelody(const ModelOutput& m, const std::vector<float>& tone) {
    Melody outcome;
    outcome.length = tone.size() / (double)kRate;
    const int n = m.steps;
    outcome.curve.assign(n, 0.f);
    if (n < 4) return outcome;

    // Loudness per step, so that room noise doesn't create notes
    std::vector<float> db(n);
    for (int t = 0; t < n; ++t) {
        double s = 0;
        int c = 0;
        for (long k = (long)t * kHop - 384; k < (long)t * kHop + 384; ++k)
            if (k >= 0 && k < (long)tone.size()) s += tone[k] * tone[k], ++c;
        db[t] = (float)(10 * std::log10(s / std::max(1, c) + 1e-12));
    }
    std::vector<float> sorted = db;
    std::sort(sorted.begin(), sorted.end());
    const float loudness = sorted[(size_t)(0.95 * (n - 1))];
    const float threshold = std::max(-62.f, loudness - 32.f);

    // Best single-voice path through the pitches (Viterbi), state P = silence
    constexpr int fromWhere = 33 - kLowest, until = 93 - kLowest, P = until - fromWhere + 1;
    constexpr float change = 3.2f, onset = 1.6f;
    const float silent = std::log(0.30f);
    std::vector<float> points(P + 1, -1e9f), fresh(P + 1);
    std::vector<int16_t> cameFrom((size_t)n * (P + 1));
    points[P] = 0;
    for (int t = 0; t < n; ++t) {
        int bestMatch = 0;
        for (int p = 1; p < P; ++p)
            if (points[p] > points[bestMatch]) bestMatch = p;
        for (int p = 0; p < P; ++p) {
            const int mouseDown = p + fromWhere;
            const float* k = &m.contour[(size_t)t * 264];
            float c = 0;
            for (int j = -1; j <= 1; ++j) c = std::max(c, k[std::clamp(mouseDown * 3 + 1 + j, 0, 263)]);
            const float a = 0.6f * m.note[(size_t)t * 88 + mouseDown] + 0.4f * c;
            float w = std::log(a + 0.02f);
            if (db[t] < threshold) w = std::log(0.02f);
            float best = points[p];
            int16_t q = (int16_t)p;
            if (points[bestMatch] - change > best) best = points[bestMatch] - change, q = (int16_t)bestMatch;
            if (points[P] - onset > best) best = points[P] - onset, q = P;
            fresh[p] = best + w;
            cameFrom[(size_t)t * (P + 1) + p] = q;
        }
        float best = points[P];
        int16_t q = P;
        if (points[bestMatch] - onset > best) best = points[bestMatch] - onset, q = (int16_t)bestMatch;
        fresh[P] = best + silent;
        cameFrom[(size_t)t * (P + 1) + P] = q;
        points.swap(fresh);
    }
    std::vector<int> way(n);
    int z = (int)(std::max_element(points.begin(), points.end()) - points.begin());
    for (int t = n - 1; t >= 0; --t) {
        way[t] = z == P ? -1 : z + fromWhere;
        z = cameFrom[(size_t)t * (P + 1) + z];
    }

    // Exact sung pitch from the fine contour (3 steps per semitone)
    for (int t = 0; t < n; ++t) {
        if (way[t] < 0) continue;
        const float* k = &m.contour[(size_t)t * 264];
        int summit = std::clamp(way[t] * 3 + 1, 0, 263);
        for (int j = -4; j <= 4; ++j) {
            const int b = way[t] * 3 + 1 + j;
            if (b >= 0 && b < 264 && k[b] > k[summit]) summit = b;
        }
        double s = 0, g = 0;
        for (int b = std::max(0, summit - 2); b <= std::min(263, summit + 2); ++b) s += k[b] * b, g += k[b];
        outcome.curve[t] = (float)(kLowest + ((g > 1e-4 ? s / g : way[t] * 3.0 + kMiddle) - kMiddle) / 3.0);
    }

    // Build segments; split equal notes at new onsets or short dips in loudness
    struct Section { int a, b; bool fresh; double pitchHeight; };
    std::vector<Section> parts;
    auto pitchHeight = [&](int a, int b) {
        // Leave out the edges: the voice is still gliding there
        const int r = std::min(6, (b - a) / 4);
        return median(std::vector<float>(outcome.curve.begin() + a + r, outcome.curve.begin() + b - r));
    };
    auto dip = [&](int t) {
        // t is a valley with clearly higher sides left and right
        float l = -200, r = -200;
        for (int j = 1; j <= 14; ++j) {
            if (t - j >= 0) l = std::max(l, db[t - j]);
            if (t + j < n) r = std::max(r, db[t + j]);
        }
        for (int j = -3; j <= 3; ++j)
            if (t + j >= 0 && t + j < n && db[t + j] < db[t]) return false;
        return l - db[t] > 7.f && r - db[t] > 7.f;
    };
    for (int t = 0; t < n;) {
        if (way[t] < 0) { ++t; continue; }
        int e = t;
        while (e < n && way[e] == way[t]) ++e;
        int opening = t;
        for (int j = t + 7; j < e - 6; ++j) {
            const float o = m.onsets[(size_t)j * 88 + way[t]];
            const bool summit = o >= m.onsets[(size_t)(j - 1) * 88 + way[t]] && o > m.onsets[(size_t)(j + 1) * 88 + way[t]];
            float valley = 0;
            for (int q = std::max(0, j - 8); q <= j; ++q) valley = std::min(valley, db[q] - std::max(db[j], db[std::min(n - 1, j + 5)]));
            if ((j - opening >= 13 && summit && o > 0.45f && valley < -2.5f) || (j - opening >= 7 && dip(j))) {
                parts.push_back({opening, j, opening == t ? (t == 0 || way[t - 1] < 0) : true, 0});
                opening = j;
            }
        }
        parts.push_back({opening, e, opening == t ? (t == 0 || way[t - 1] < 0) : true, 0});
        t = e;
    }
    for (auto& x : parts) x.pitchHeight = pitchHeight(x.a, x.b);

    // Merge trembling between two semitones and short slurs
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t i = 0; i + 1 < parts.size(); ++i) {
            Section &a = parts[i], &b = parts[i + 1];
            if (b.fresh || a.b != b.a) continue;
            const double spacing = std::abs(a.pitchHeight - b.pitchHeight);
            const int brief = std::min(a.b - a.a, b.b - b.a);
            const bool slur = a.fresh && a.b - a.a < 13 && a.b - a.a < b.b - b.a;   // approached from below or above
            if (spacing < 0.6 || (brief < 8 && spacing < 2.6) || (slur && spacing < 1.6)) {
                a.b = b.b;
                a.pitchHeight = pitchHeight(a.a, a.b);
                parts.erase(parts.begin() + i + 1);
                changed = true;
                break;
            }
        }
    }
    parts.erase(std::remove_if(parts.begin(), parts.end(), [](const Section& x) { return x.b - x.a < 7; }), parts.end());
    if (parts.empty()) return outcome;

    // If someone hums a little too high or too low overall, they should still get straight notes
    double sx = 0, sy = 0, sg = 0;
    for (auto& x : parts) {
        const double g = x.b - x.a, w = 2 * kPi * (x.pitchHeight - std::floor(x.pitchHeight));
        sx += g * std::cos(w), sy += g * std::sin(w), sg += g;
    }
    if (std::hypot(sx, sy) / sg > 0.35) outcome.detuning = std::atan2(sy, sx) / (2 * kPi);

    for (auto& x : parts) {
        double s = -120;
        for (int t = x.a; t < x.b; ++t) s = std::max<double>(s, db[t]);
        Note no;
        no.start = x.a * outcome.curveStep;
        no.finish = std::min(x.b * outcome.curveStep, outcome.length);
        no.noteNumber = std::clamp((int)std::lround(x.pitchHeight - outcome.detuning), 0, 127);
        no.strength = std::clamp((int)std::lround(100 + 2.0 * (s - loudness)), 45, 115);
        if (no.finish > no.start) outcome.notes.push_back(no);
    }
    return outcome;
}
