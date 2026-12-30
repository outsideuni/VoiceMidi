#include "plugin.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "window.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

extern void* moduleHandle;   // from dllmain.cpp of the SDK

namespace {
const FUID kPluginId(0x6D3A41C7, 0x52E84B0F, 0x9A1C77D2, 0x0E5B93A4);
constexpr size_t kEnvelope = 512;   // samples per point in the loudness curve

// The key from the song applies to all open windows, e.g. found on the master track, needed on the microphone track
std::atomic<uint32_t> gSongKey{0};

std::wstring packageFolder() {
    wchar_t p[2048];
    GetModuleFileNameW((HMODULE)moduleHandle, p, 2048);
    std::wstring s(p);
    return s.substr(0, s.find_last_of(L'\\'));
}
}  // namespace

MelodyPlugin::~MelodyPlugin() { endThread(); }

void MelodyPlugin::endThread() {
    quit_ = true;
    if (worker_.joinable()) worker_.join();
    quit_ = false;
}

tresult PLUGIN_API MelodyPlugin::initialize(FUnknown* k) {
    const tresult r = SingleComponentEffect::initialize(k);
    if (r != kResultOk) return r;
    processContextRequirements.needTempo().needTimeSignature().needTransportState().needProjectTimeMusic().needBarPositionMusic();
    addAudioInput(STR16("Microphone"), SpeakerArr::kStereo);
    addAudioOutput(STR16("Output"), SpeakerArr::kStereo);
    addEventOutput(STR16("Notes"), 1);
    return kResultOk;
}

tresult PLUGIN_API MelodyPlugin::terminate() {
    isRecording_ = live_ = false;
    listening_ = SongListening::Idle;
    isPlaying_ = false;
    endThread();
    return SingleComponentEffect::terminate();
}

tresult PLUGIN_API MelodyPlugin::setBusArrangements(SpeakerArrangement* incoming, int32 nIn, SpeakerArrangement* off, int32 nOut) {
    if (nIn != 1 || nOut != 1 || incoming[0] != off[0]) return kResultFalse;
    if (incoming[0] != SpeakerArr::kStereo && incoming[0] != SpeakerArr::kMono) return kResultFalse;
    return SingleComponentEffect::setBusArrangements(incoming, nIn, off, nOut);
}

tresult PLUGIN_API MelodyPlugin::setupProcessing(ProcessSetup& s) {
    if (s.sampleRate > 0 && (s.sampleRate != rate_ || recording_.empty())) {
        // The audio thread stands still here; a running recording with the old rate would be wrong
        isRecording_ = live_ = false;
        listening_ = SongListening::Idle;
        if (status_ == Status::Recording) status_ = Status::Empty, ++snapshot_;
        endThread();
        rate_ = s.sampleRate;
        written_ = 0;
        recording_.assign(((size_t)(rate_ * kMaxSeconds) / kEnvelope + 1) * kEnvelope, 0.f);
        envelope_.assign(recording_.size() / kEnvelope + 1, 0.f);
    }
    detector_.setUp(rate_);
    mono_.assign(std::max<int32>(s.maxSamplesPerBlock, 64), 0.f);
    return SingleComponentEffect::setupProcessing(s);
}

tresult PLUGIN_API MelodyPlugin::setActive(TBool on) {
    if (!on) isPlaying_ = false, testStart_ = false, testPosition_ = -1;
    detector_.emptyOut();
    liveSounding_ = -1;
    liveTone_ = -1;
    return SingleComponentEffect::setActive(on);
}

tresult PLUGIN_API MelodyPlugin::process(ProcessData& d) {
    ++blocks_;
    if (d.processContext && (d.processContext->state & ProcessContext::kTempoValid) && d.processContext->tempo > 0)
        tempo_ = d.processContext->tempo;
    if (d.numSamples <= 0 || d.numOutputs < 1 || !d.outputs || d.symbolicSampleSize != kSample32) return kResultOk;
    auto& off = d.outputs[0];
    if (!off.channelBuffers32) return kResultOk;
    const bool hasInput = d.numInputs > 0 && d.inputs && d.inputs[0].channelBuffers32 && d.inputs[0].numChannels > 0;
    const int n = d.numSamples;

    if (hasInput) {
        auto& incoming = d.inputs[0];
        const float* l = incoming.channelBuffers32[0];
        const float* r = incoming.numChannels > 1 ? incoming.channelBuffers32[1] : l;
        float peak = 0;
        for (int i = 0; i < n; ++i) peak = std::max(peak, std::max(std::abs(l[i]), std::abs(r[i])));
        float previous = level_.load();
        while (peak > previous && !level_.compare_exchange_weak(previous, peak)) {}

        inBlock_ = true;
        // Microphones are often on one side only; don't halve them then
        const auto mono = [&](int i) {
            const float a = l[i], b = r[i];
            return std::abs(a) > 8 * std::abs(b) ? a : std::abs(b) > 8 * std::abs(a) ? b : 0.5f * (a + b);
        };
        if (isRecording_) {
            if (rememberStart_.exchange(false)) {
                Timing t;
                t.tempo = tempo_;
                if (auto* c = d.processContext) {
                    if ((c->state & ProcessContext::kTimeSigValid) && c->timeSigNumerator > 0 && c->timeSigDenominator > 0)
                        t.numerator = c->timeSigNumerator, t.denominator = c->timeSigDenominator;
                    if ((c->state & ProcessContext::kPlaying) && (c->state & ProcessContext::kProjectTimeMusicValid)) {
                        const double timing = 4.0 * t.numerator / t.denominator;
                        const double startPoint = (c->state & ProcessContext::kBarPositionValid)
                            ? c->barPositionMusic : std::floor(c->projectTimeMusic / timing) * timing;
                        t.wasRunning = true;
                        t.offset = c->projectTimeMusic - startPoint;
                    }
                }
                startTiming_ = t;   // only read after stopping (inBlock_)
            }
            size_t o = written_.load();
            // Live keeps the last two minutes, a normal recording ends there
            const size_t g = recording_.size(), m = live_ ? n : std::min<size_t>(n, g - std::min(o, g));
            for (size_t i = 0; i < m; ++i) {
                const size_t p = (o + i) % g;
                const float w = mono((int)i);
                recording_[p] = w;
                float& h = envelope_[p / kEnvelope];
                h = std::max(p % kEnvelope ? h : 0.f, std::abs(w));
            }
            written_ = o + m;
        } else if (listening_ == SongListening::Hearing && peak > 0.001f) {
            const size_t o = heardAmount_, target = std::min(recording_.size(), (size_t)(kListenSeconds * rate_)), m = std::min<size_t>(n, target - std::min(o, target));
            for (size_t i = 0; i < m; ++i) recording_[o + i] = mono((int)i);
            heardAmount_ = o + m;
        }
        for (int o = 0; o < n; o += (int)mono_.size()) {
            const int m = std::min<int>(n - o, (int)mono_.size());
            if (live_) for (int i = 0; i < m; ++i) mono_[i] = mono(o + i);
            processLive(d, live_ ? mono_.data() : nullptr, o, m);
        }
        inBlock_ = false;
    }

    for (int c = 0; c < off.numChannels; ++c) {
        float* z = off.channelBuffers32[c];
        if (!z) continue;
        const float* q = hasInput ? d.inputs[0].channelBuffers32[std::min<int>(c, d.inputs[0].numChannels - 1)] : nullptr;
        if (isPlaying_ || live_ || !q) std::memset(z, 0, n * sizeof(float));
        else if (q != z) std::memmove(z, q, n * sizeof(float));
    }
    off.silenceFlags = 0;
    if (isPlaying_) tone(off.channelBuffers32[0], off.numChannels > 1 ? off.channelBuffers32[1] : nullptr, n);
    return kResultOk;
}

void MelodyPlugin::sendNotes(IEventList* list, int position, int tone, int strength, bool on) {
    if (!list) return;
    Event e{};
    e.busIndex = 0;
    e.sampleOffset = position;
    e.flags = Event::kIsLive;
    if (on) {
        e.type = Event::kNoteOnEvent;
        e.noteOn.pitch = (int16)tone;
        e.noteOn.velocity = strength / 127.f;
        e.noteOn.noteId = -1;
    } else {
        e.type = Event::kNoteOffEvent;
        e.noteOff.pitch = (int16)tone;
        e.noteOff.noteId = -1;
    }
    list->addEvent(e);
}

// Notes hummed live and test notes as note events to the music program; incoming = nullptr: Live is off
void MelodyPlugin::processLive(ProcessData& d, const float* incoming, int beginAt, int n) {
    IEventList* list = d.outputEvents;
    noteOutput_ = list != nullptr;
    const double nowTime = livePosition_;
    const auto off = [&](int position) {
        if (liveSounding_ < 0) return;
        sendNotes(list, beginAt + position, liveSounding_, 0, false);
        const int z = liveCount_;
        if (z > 0) liveNotes_[(z - 1) % kLiveNotes].off = (nowTime + position) / rate_;
        liveSounding_ = -1;
        liveTone_ = -1;
    };
    if (liveNew_.exchange(false)) { off(0); detector_.emptyOut(); }
    if (incoming) {
        LiveEvent v[64];
        const int number = detector_.calculate(incoming, n, mask(), v, 64);
        for (int i = 0; i < number; ++i) {
            off(v[i].position);
            if (!v[i].on) continue;
            sendNotes(list, beginAt + v[i].position, v[i].tone, v[i].strength, true);
            liveSounding_ = v[i].tone;
            liveTone_ = v[i].tone;
            const int z = liveCount_;
            auto& l = liveNotes_[z % kLiveNotes];
            l.tone = v[i].tone; l.off = -1; l.on = (nowTime + v[i].position) / rate_;
            liveCount_ = z + 1;
        }
        livePosition_ = nowTime + n;
    } else if (liveSounding_ >= 0) off(0);

    // Three test notes C5 E5 G5
    static constexpr int kTone[] = {60, 64, 67};
    if (testStart_.exchange(false) && testPosition_ < 0) testPosition_ = 0;
    double t = testPosition_;
    if (t < 0) return;
    const double writeVar = 0.45 * rate_, timbre = 0.38 * rate_;
    for (int k = 0; k < 3; ++k) {
        const double on = std::floor(k * writeVar), finish = std::floor(k * writeVar + timbre);
        if (on >= t && on < t + n) sendNotes(list, beginAt + (int)(on - t), kTone[k], 96, true);
        if (finish >= t && finish < t + n) sendNotes(list, beginAt + (int)(finish - t), kTone[k], 0, false);
    }
    t += n;
    testPosition_ = t > 3 * writeVar ? -1 : t;
}

// Simple, soft sound to check the notes
void MelodyPlugin::tone(float* l, float* r, int n) {
    std::unique_lock<std::mutex> guard(guard_, std::try_to_lock);
    if (!guard.owns_lock() || melody_->notes.empty()) return;
    const auto& notes = melody_->notes;
    double position = playPosition_;
    const double on = 1 - std::exp(-1 / (0.008 * rate_)), beginAt = 1 - std::exp(-1 / (0.045 * rate_));
    size_t k = 0;
    for (int i = 0; i < n; ++i, position += 1) {
        const double s = position / rate_;
        while (k < notes.size() && notes[k].finish <= s) ++k;
        // Stop shortly before the next note, so that equal notes sound separate
        const bool isSounding = k < notes.size() && notes[k].start <= s && s < notes[k].finish - 0.025;
        if (isSounding) timbrePitch_ = notes[k].noteNumber;
        const double targetValue = isSounding ? notes[k].strength / 127.0 : 0;
        envelopeValue_ += (targetValue - envelopeValue_) * (isSounding ? on : beginAt);
        phase_ += 440.0 * std::pow(2.0, (timbrePitch_ - 69) / 12) / rate_;
        phase_ -= std::floor(phase_);
        const double p = 6.283185307179586 * phase_;
        const float w = (float)(0.22 * envelopeValue_ * (std::sin(p) + 0.35 * std::sin(2 * p) + 0.12 * std::sin(3 * p)));
        if (l) l[i] = w;
        if (r) r[i] = w;
    }
    if (position / rate_ > notes.back().finish + 0.3) isPlaying_ = false;
    playPosition_ = position;
}

void MelodyPlugin::startRecording() { startNow(false); }
void MelodyPlugin::startLive() { startNow(true); }

void MelodyPlugin::startNow(bool live) {
    if (status_ == Status::Recording || status_ == Status::Detecting || recording_.empty()) return;
    isPlaying_ = false;
    listening_ = SongListening::Idle;
    while (inBlock_) std::this_thread::yield();
    endThread();
    listening_ = SongListening::Idle;
    written_ = 0;
    std::fill(envelope_.begin(), envelope_.end(), 0.f);
    { std::lock_guard<std::mutex> l(guard_); startTiming_ = Timing{}; startTiming_.tempo = tempo_; }
    rememberStart_ = true;
    if (live) livePosition_ = 0, liveCount_ = 0, liveNew_ = true;
    live_ = live;
    status_ = Status::Recording;
    ++snapshot_;
    isRecording_ = true;
}

void MelodyPlugin::stopRecording() {
    if (status_ != Status::Recording) return;
    isRecording_ = false;
    const bool wasLive = live_.exchange(false);
    while (inBlock_) std::this_thread::yield();
    // Live runs in a circle: move the oldest sample to the front again
    size_t amount = written_;
    if (const size_t g = recording_.size(); amount > g) {
        std::rotate(recording_.begin(), recording_.begin() + amount % g, recording_.end());
        startTiming_.offset += (amount - g) / rate_ * startTiming_.tempo / 60;
        amount = g;
    }
    progress_ = 0;
    status_ = Status::Detecting;
    ++snapshot_;
    endThread();
    worker_ = std::thread([this, wasLive, n = amount, rate = rate_, timing = startTiming_] {
        Status finish = Status::Error;
        std::string text;
        auto fresh = std::make_shared<Melody>();
        try {
            // Raise very quiet recordings; the model always gets similar levels
            auto t22 = resample(recording_.data(), n, rate, 22050);
            float s = 0;
            for (float w : t22) s = std::max(s, std::abs(w));
            if (s < 0.0008f) finish = Status::NoNotes;
            else {
                for (float& w : t22) w *= 0.8f / s;
                const auto folder = packageFolder();
                struct Cancelled {};
                try {
                    const auto raw = runModel(t22, folder, folder + L"\\..\\Resources\\nmp.onnx", [this](float f) {
                        progress_ = f;
                        if (quit_) throw Cancelled{};
                    });
                    *fresh = buildMelody(raw, t22);
                    finish = fresh->notes.empty() ? Status::NoNotes : Status::Ready;
                } catch (Cancelled&) { finish = Status::Empty; }
            }
        } catch (const std::exception& e) { text = e.what(); }
        catch (...) { text = "unknown error"; }
        if (wasLive && finish != Status::Ready && finish != Status::Error) {
            // Live without a usable sound: keep the previous melody
            status_ = melody()->notes.empty() ? Status::Empty : Status::Ready;
            ++snapshot_;
            return;
        }
        const auto suggestion = keyFromNotes(*fresh);
        { std::lock_guard<std::mutex> l(guard_); raw_ = fresh; timing_ = timing; error_ = text; suggestion_ = suggestion; }
        applyKey();
        status_ = finish;
        ++snapshot_;
    });
}

void MelodyPlugin::toggleListening() {
    if (isPlaying_) { isPlaying_ = false; return; }
    if (status_ != Status::Ready) return;
    const auto m = melody();
    if (m->notes.empty()) return;
    envelopeValue_ = 0;
    playPosition_ = std::max(0.0, m->notes.front().start - 0.05) * rate_;
    isPlaying_ = true;
}

uint16_t MelodyPlugin::mask() const {
    const int k = key_;
    if (k != kKeyCustom) return keyMask(k);
    const uint16_t e = custom_;
    return e ? e : kAllNotes;
}

void MelodyPlugin::applyKey() {
    std::lock_guard<std::mutex> l(guard_);
    melody_ = mask() == kAllNotes ? raw_ : std::make_shared<Melody>(snapToKey(*raw_, mask()));
}

void MelodyPlugin::setKey(int k) {
    if (k < 0 || k > kKeyCustom) return;
    // "Custom" starts with the notes of the current key the first time
    if (k == kKeyCustom && !custom_ && key_ != kKeyOff) custom_ = keyMask(key_);
    key_ = k;
    applyKey();
    ++snapshot_;
    if (FUnknownPtr<IComponentHandler2> h(componentHandler); h) h->setDirty(true);
}

void MelodyPlugin::toggleCustom(int tone) {
    custom_ = custom_ ^ (1 << (tone % 12));
    applyKey();
    ++snapshot_;
    if (FUnknownPtr<IComponentHandler2> h(componentHandler); h) h->setDirty(true);
}

KeySuggestion MelodyPlugin::songSuggestion() {
    const uint32_t g = gSongKey;
    return {{(int)(g & 255), (int)(g >> 8 & 255), (int)(g >> 16 & 255)}, (g >> 24) != 0};
}

void MelodyPlugin::hearSong() {
    if (status_ == Status::Recording || status_ == Status::Detecting || recording_.empty() || listening_ != SongListening::Idle) return;
    isPlaying_ = false;
    endThread();
    heardAmount_ = 0;
    listening_ = SongListening::Hearing;
}

void MelodyPlugin::songDone() {
    if (listening_ != SongListening::Hearing) return;
    listening_ = SongListening::Calculating;
    while (inBlock_) std::this_thread::yield();
    if (heardAmount_ < 5 * rate_) { listening_ = SongListening::Idle; return; }   // too short to judge
    endThread();
    worker_ = std::thread([this, n = heardAmount_.load(), rate = rate_] {
        const auto v = keyFromAudio(recording_.data(), n, rate);
        if (v.keys[0]) gSongKey = v.keys[0] | v.keys[1] << 8 | v.keys[2] << 16 | (uint32_t)v.certain << 24;
        listening_ = SongListening::Idle;
        ++snapshot_;
    });
}

void MelodyPlugin::maintain() {
    if (listening_ == SongListening::Hearing && heardAmount_ + 1 >= (size_t)(kListenSeconds * rate_)) songDone();
    if (status_ == Status::Recording && !live_ && written_ >= recording_.size()) stopRecording();
}

void MelodyPlugin::getEnvelope(std::vector<float>& z) const {
    const size_t n = std::min(envelope_.size(), written_.load() / kEnvelope);
    z.assign(envelope_.begin(), envelope_.begin() + n);
}

// Notes are saved with the project
namespace {
constexpr uint32 kMarker = 0x4D454C31;   // "MEL1"
template <class T> bool putOut(IBStream* s, const T& w) { int32 n = 0; return s->write((void*)&w, sizeof w, &n) == kResultOk && n == sizeof w; }
template <class T> bool readIn(IBStream* s, T& w) { int32 n = 0; return s->read(&w, sizeof w, &n) == kResultOk && n == sizeof w; }
}

tresult PLUGIN_API MelodyPlugin::getState(IBStream* s) {
    if (!s) return kInvalidArgument;
    std::shared_ptr<const Melody> m;
    Timing t;
    { std::lock_guard<std::mutex> l(guard_); m = raw_; t = timing_; }
    const uint32 nn = (uint32)m->notes.size(), nk = (uint32)m->curve.size(), wasRunning = t.wasRunning;
    bool ok = putOut(s, kMarker) && putOut(s, t.tempo) && putOut(s, t.offset) && putOut(s, wasRunning) && putOut(s, (int32)t.numerator) &&
              putOut(s, (int32)t.denominator) && putOut(s, m->length) && putOut(s, m->detuning) && putOut(s, nn) && putOut(s, nk);
    for (auto& n : m->notes) ok = ok && putOut(s, n.start) && putOut(s, n.finish) && putOut(s, (int32)n.noteNumber) && putOut(s, (int32)n.strength);
    for (float k : m->curve) ok = ok && putOut(s, k);
    ok = ok && putOut(s, (int32)key_.load()) && putOut(s, (uint32)custom_.load());   // since 1.1
    return ok ? kResultOk : kResultFalse;
}

tresult PLUGIN_API MelodyPlugin::setState(IBStream* s) {
    if (!s) return kInvalidArgument;
    uint32 marker = 0, nn = 0, nk = 0, wasRunning = 0;
    int32 z = 4, ne = 4;
    Timing t;
    auto m = std::make_shared<Melody>();
    if (!readIn(s, marker) || marker != kMarker) return kResultFalse;
    if (!(readIn(s, t.tempo) && readIn(s, t.offset) && readIn(s, wasRunning) && readIn(s, z) && readIn(s, ne) && readIn(s, m->length) &&
          readIn(s, m->detuning) && readIn(s, nn) && readIn(s, nk))) return kResultFalse;
    if (nn > 20000 || nk > 50000 || !(t.tempo > 1 && t.tempo < 2000) || z < 1 || z > 64 || ne < 1 || ne > 64 ||
        !std::isfinite(t.offset) || !(m->length >= 0 && m->length < 1000)) return kResultFalse;
    t.wasRunning = wasRunning != 0; t.numerator = z; t.denominator = ne;
    for (uint32 i = 0; i < nn; ++i) {
        Note n; int32 h = 0, st = 0;
        if (!(readIn(s, n.start) && readIn(s, n.finish) && readIn(s, h) && readIn(s, st))) return kResultFalse;
        if (h < 0 || h > 127 || !(n.start >= 0 && n.finish > n.start && n.finish < 1000)) return kResultFalse;
        n.noteNumber = h; n.strength = std::clamp<int>(st, 1, 127);
        m->notes.push_back(n);
    }
    m->curve.resize(nk);
    for (float& k : m->curve) if (!readIn(s, k)) return kResultFalse;
    int32 key = 0;
    uint32 custom = 0;
    if (!readIn(s, key) || !readIn(s, custom) || key < 0 || key > kKeyCustom) key = 0, custom = 0;   // project from 1.0
    isRecording_ = live_ = false;
    listening_ = SongListening::Idle;
    endThread();
    listening_ = SongListening::Idle;
    key_ = key;
    custom_ = (uint16_t)(custom & kAllNotes);
    isPlaying_ = false;
    const bool emptyText = m->notes.empty();
    const auto suggestion = keyFromNotes(*m);
    { std::lock_guard<std::mutex> l(guard_); raw_ = m; timing_ = t; suggestion_ = suggestion; }
    applyKey();
    status_ = emptyText ? Status::Empty : Status::Ready;
    ++snapshot_;
    return kResultOk;
}

IPlugView* PLUGIN_API MelodyPlugin::createView(FIDString name) {
    if (name && std::strcmp(name, ViewType::kEditor) == 0) return new PluginWindow(this);
    return nullptr;
}

BEGIN_FACTORY_DEF("Outsideuni", "", "")
DEF_CLASS2(INLINE_UID_FROM_FUID(kPluginId), PClassInfo::kManyInstances, kVstAudioEffectClass, "VoiceMidi", 0,
           "Fx|Analyzer", "1.3.0", kVstVersionString, MelodyPlugin::createPlugin)
END_FACTORY
