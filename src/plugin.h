#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "live.h"
#include "midi.h"
#include "key.h"

enum class Status { Empty, Recording, Detecting, Ready, NoNotes, Error };

class MelodyPlugin : public Steinberg::Vst::SingleComponentEffect {
public:
    static Steinberg::FUnknown* createPlugin(void*) {
        return static_cast<Steinberg::Vst::IAudioProcessor*>(new MelodyPlugin);
    }
    ~MelodyPlugin() override;

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* k) override;
    Steinberg::tresult PLUGIN_API terminate() override;
    Steinberg::tresult PLUGIN_API setActive(Steinberg::TBool on) override;
    Steinberg::tresult PLUGIN_API setupProcessing(Steinberg::Vst::ProcessSetup& s) override;
    Steinberg::tresult PLUGIN_API setBusArrangements(Steinberg::Vst::SpeakerArrangement* incoming, Steinberg::int32 nIn,
                                                     Steinberg::Vst::SpeakerArrangement* off, Steinberg::int32 nOut) override;
    Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData& d) override;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* s) override;
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* s) override;
    Steinberg::uint32 PLUGIN_API getTailSamples() override { return Steinberg::Vst::kInfiniteTail; }
    Steinberg::IPlugView* PLUGIN_API createView(Steinberg::FIDString name) override;

    // Controls, always from the window thread
    void startRecording();
    void stopRecording();
    void toggleListening();
    void startLive();
    void testNotes() { testStart_ = true; }
    void setKey(int key);                 // 0..25, see key.h
    void toggleCustom(int tone);           // turn a note in the custom key on or off
    void hearSong();
    void songDone();
    void maintain();   // regularly: end a full recording and finished listening

    // Display
    Status status() const { return status_.load(); }
    bool isPlaying() const { return isPlaying_.load(); }
    double playSecond() const { return playPosition_.load() / rate_; }
    double recordingSeconds() const { return written_.load() / rate_; }
    float takeLevel() { return level_.exchange(0.f); }
    float progress() const { return progress_.load(); }
    unsigned blocks() const { return blocks_.load(); }
    int snapshot() const { return snapshot_.load(); }
    double tempo() const { return tempo_.load(); }
    bool live() const { return live_.load(); }
    int liveTone() const { return liveTone_.load(); }
    double liveSeconds() const { return livePosition_.load() / rate_; }
    struct LiveNote { std::atomic<double> on{0}, off{0}; std::atomic<int> tone{0}; };   // seconds, off < 0: still sounding
    static constexpr int kLiveNotes = 256;
    int liveCount() const { return liveCount_.load(); }
    const LiveNote& liveNote(int i) const { return liveNotes_[i % kLiveNotes]; }
    bool noteOutput() const { return noteOutput_.load(); }
    bool testRunning() const { return testStart_ || testPosition_ >= 0; }

    int key() const { return key_.load(); }
    uint16_t custom() const { return custom_.load(); }
    uint16_t mask() const;                  // allowed notes, all if nothing is set
    KeySuggestion melodySuggestion() const { std::lock_guard<std::mutex> l(guard_); return suggestion_; }
    static KeySuggestion songSuggestion();     // applies to all open "VoiceMidi" windows
    enum class SongListening { Idle, Hearing, Calculating };
    SongListening listening() const { return listening_.load(); }
    double heardSeconds() const { return heardAmount_.load() / rate_; }
    static constexpr double kListenSeconds = 30.0;

    // Melody with the key applied; the hummed one is kept next to it
    std::shared_ptr<const Melody> melody() const { std::lock_guard<std::mutex> l(guard_); return melody_; }
    Timing timing() const { std::lock_guard<std::mutex> l(guard_); return timing_; }
    std::string errorText() const { std::lock_guard<std::mutex> l(guard_); return error_; }
    void getEnvelope(std::vector<float>& target) const;   // loudness curve of the running recording

    static constexpr double kMaxSeconds = 120.0;

private:
    void tone(float* leftSide, float* rightSide, int n);
    void endThread();
    void applyKey();
    void startNow(bool live);
    void processLive(Steinberg::Vst::ProcessData& d, const float* incoming, int beginAt, int n);
    void sendNotes(Steinberg::Vst::IEventList* l, int position, int tone, int strength, bool on);

    double rate_ = 48000;
    std::vector<float> recording_;
    std::vector<float> envelope_;
    std::atomic<size_t> written_{0};
    std::atomic<bool> isRecording_{false}, inBlock_{false}, rememberStart_{false}, isPlaying_{false};
    std::atomic<double> playPosition_{0}, tempo_{120};
    std::atomic<float> level_{0}, progress_{0};
    std::atomic<unsigned> blocks_{0};
    std::atomic<int> snapshot_{0};
    std::atomic<Status> status_{Status::Empty};

    mutable std::mutex guard_;
    std::shared_ptr<const Melody> raw_ = std::make_shared<Melody>(), melody_ = raw_;
    KeySuggestion suggestion_;
    Timing timing_, startTiming_;
    std::string error_;
    std::thread worker_;
    std::atomic<bool> quit_{false};

    std::atomic<int> key_{kKeyOff};
    std::atomic<uint16_t> custom_{0};
    std::atomic<SongListening> listening_{SongListening::Idle};
    std::atomic<size_t> heardAmount_{0};

    LiveDetector detector_;                  // only in the audio thread
    std::vector<float> mono_;
    int liveSounding_ = -1;                    // note that was sent and not ended yet
    std::array<LiveNote, kLiveNotes> liveNotes_;
    std::atomic<bool> live_{false}, liveNew_{false}, noteOutput_{true}, testStart_{false};
    std::atomic<int> liveTone_{-1}, liveCount_{0};
    std::atomic<double> livePosition_{0}, testPosition_{-1};

    // Preview sound, only in the audio thread
    double phase_ = 0, envelopeValue_ = 0;
    double timbrePitch_ = 60;
};
