// Kestrel synthesiser: everything needed to make sound from nothing, light enough to run live on the
// audio thread.
//
//   Patch        a description of an instrument or a sound effect layer: two oscillators (sine,
//                triangle, saw, square, noise) with unison and a sub octave, FM, a plucked-string
//                model, pitch envelope/glide/vibrato, a resonant filter with its own envelope,
//                drive and an amplitude envelope. Drums are patches too (pitch-swept sines, noise).
//   SynthVoice   one sounding note of a patch.
//   Reverb, PingPongDelay, Compressor   stereo effects.
//   SynthRack    a small polyphonic studio: up to 8 tracks (patch, volume, pan, reverb and delay
//                sends), a pool of voices with voice stealing, notes scheduled to the sample, and a
//                master bus (reverb, delay, compressor). It is an AudioStream, so it can play live,
//                and it can also render offline into a buffer.
//   renderSound  builds a sound effect from layers of patches, offline, into a SoundBuffer.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "kestrel/Audio.h"

namespace ke {

constexpr int SynthRate = Audio::SampleRate;

float midiToHz(float note);

// Small, fast random numbers (xorshift).
struct SynthRandom {
    std::uint32_t s;
    explicit SynthRandom(std::uint32_t seed = 1) : s(seed * 2654435761u + 0x9E3779B9u) {
        if (s == 0) s = 1;
    }
    std::uint32_t nextU() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float next() { return static_cast<float>(nextU() >> 8) * (1.0f / 16777216.0f); } // [0, 1)
    float bi() { return next() * 2.0f - 1.0f; }                                       // [-1, 1)
    int range(int n) { return n > 0 ? static_cast<int>(nextU() % static_cast<std::uint32_t>(n)) : 0; }
    bool chance(float p) { return next() < p; }
};

enum class Wave : std::uint8_t { Sine, Triangle, Saw, Square, Noise };
enum class FilterMode : std::uint8_t { Off, LowPass, BandPass, HighPass };

struct Adsr {
    float attack = 0.005f, decay = 0.25f, sustain = 0.8f, release = 0.25f; // seconds, level, seconds
};

struct Patch {
    // Oscillators.
    Wave wave1 = Wave::Saw, wave2 = Wave::Saw;
    float osc2Semis = 0.0f, osc2Cents = 7.0f; // osc2 tuning against osc1
    float osc2Mix = 0.0f;                      // 0 = osc1 only, 1 = osc2 only
    float pulseWidth = 0.5f;                   // for Square
    int unison = 1;                            // 1..4 detuned copies of each oscillator
    float unisonCents = 12.0f;
    float sub = 0.0f;                          // sine one octave down
    float noise = 0.0f;                        // white noise mixed in
    // FM: a sine modulator (frequency = note * fmRatio) on the oscillators' phase.
    float fmRatio = 0.0f, fmIndex = 0.0f, fmDecay = 0.0f; // index fades at fmDecay per second
    // Plucked string (Karplus-Strong) replaces the oscillators when pluck > 0; it is the brightness 0..1.
    float pluck = 0.0f, pluckSustain = 0.996f;
    // Pitch.
    float pitchEnv = 0.0f, pitchDecay = 30.0f;  // semitones added at the start, fading at pitchDecay per second
    float glide = 0.0f;                         // semitones the pitch slides over the note's length
    float vibratoDepth = 0.0f, vibratoRate = 5.5f, vibratoDelay = 0.25f; // depth in semitones
    // Filter (state-variable, resonant).
    FilterMode filter = FilterMode::LowPass;
    float cutoff = 6000.0f;       // Hz
    float resonance = 0.15f;      // 0..1
    float filterEnv = 0.0f;       // octaves the envelope opens the filter
    float keyTrack = 0.5f;        // 0..1: how much the cutoff follows the note
    Adsr filterAdsr{0.002f, 0.25f, 0.0f, 0.3f};
    // Amplitude.
    Adsr amp{};
    float tremoloDepth = 0.0f, tremoloRate = 5.0f;
    float drive = 0.0f;           // soft saturation, 0..1
    float gain = 0.5f;
    float stereoWidth = 0.4f;     // spread of the unison copies
};

// Topology-preserving state-variable filter: stays stable while its cutoff moves every sample.
struct SvfFilter {
    float ic1 = 0, ic2 = 0;
    void reset() { ic1 = ic2 = 0; }
    // g and k come from coefficients(); recompute them only when the cutoff moves (they cost a tan()).
    static void coefficients(float cutoffHz, float resonance, float& g, float& k);
    float process(float x, float g, float k, FilterMode mode);
};

class SynthVoice {
public:
    // duration < 0: hold until release(). velocity 0..1, pan -1..1.
    void start(const Patch& patch, float hz, float velocity, float duration, float pan, std::uint32_t seed);
    void release();
    void kill(); // quick fade (for voice stealing)
    bool active() const { return stage_ != Stage::Idle; }
    bool releasing() const { return stage_ == Stage::Release || stage_ == Stage::Kill; }
    float loudness() const { return level_ * velocity_; }
    // Adds `frames` samples into l and r.
    void render(float* l, float* r, int frames);

    int track = 0;
    std::uint64_t age = 0;

private:
    enum class Stage : std::uint8_t { Idle, Attack, Decay, Sustain, Release, Kill };
    void updateControl();
    float osc(Wave w, float phase, float dphase);

    Patch p_{};
    Stage stage_ = Stage::Idle, fstage_ = Stage::Idle;
    float level_ = 0, flevel_ = 0, velocity_ = 1, hz_ = 440, panL_ = 0.7f, panR_ = 0.7f;
    float time_ = 0, duration_ = -1;
    std::array<float, 8> phase_{};   // up to 4 unison copies x 2 oscillators
    std::array<float, 8> detune_{};  // frequency multiplier of each copy
    float subPhase_ = 0, fmPhase_ = 0;
    float attInc_ = 0, decCoef_ = 0, relCoef_ = 0, fattInc_ = 0, fdecCoef_ = 0, frelCoef_ = 0;
    float g_ = 0.5f, k_ = 1.0f, dphase_ = 0, fmIndex_ = 0;
    int control_ = 0;
    SvfFilter filter_;
    SynthRandom rng_{1};
    std::vector<float> string_;      // plucked-string delay line
    float stringPos_ = 0, stringPrev_ = 0, stringLen_ = 0;
    int unison_ = 1;
};

// Stereo reverb (Freeverb-style: 8 damped combs and 4 all-passes per side).
class Reverb {
public:
    Reverb();
    void setRoom(float size, float damping); // both 0..1
    void process(const float* inL, const float* inR, float* outL, float* outR, int frames); // adds into out

private:
    struct Comb {
        std::vector<float> buf;
        std::size_t i = 0;
        float store = 0;
    };
    struct AllPass {
        std::vector<float> buf;
        std::size_t i = 0;
    };
    std::array<Comb, 8> combL_, combR_;
    std::array<AllPass, 4> apL_, apR_;
    float feedback_ = 0.84f, damp_ = 0.25f;
};

// Echo that bounces between left and right, with a darker tone on each repeat.
class PingPongDelay {
public:
    PingPongDelay();
    void set(float seconds, float feedback, float tone = 0.35f);
    void process(const float* inL, const float* inR, float* outL, float* outR, int frames); // adds into out

private:
    std::vector<float> l_, r_;
    std::size_t pos_ = 0, len_ = 1;
    float feedback_ = 0.35f, tone_ = 0.35f, lpL_ = 0, lpR_ = 0;
};

// Gentle bus compressor with a soft ceiling.
class Compressor {
public:
    void set(float thresholdDb, float ratio, float attackMs = 8, float releaseMs = 180, float makeupDb = 0);
    void process(float* l, float* r, int frames);

private:
    float threshold_ = 0.5f, ratio_ = 3.0f, attack_ = 0.01f, release_ = 0.001f, makeup_ = 1.0f, env_ = 0.0f;
};

class SynthRack : public AudioStream {
public:
    static constexpr int MaxTracks = 12, MaxVoices = 40;

    struct Track {
        Patch patch;
        float volume = 0.7f, pan = 0.0f, reverb = 0.25f, delay = 0.0f;
        bool mute = false;
    };

    SynthRack();
    Track& track(int i) { return tracks_[static_cast<std::size_t>(i)]; }

    // Notes are scheduled in samples from the rack's own clock (now()). Thread-safety: only call
    // these from the thread that renders (the stream itself, or offline code).
    void note(int track, float midi, float velocity, float durationSeconds, std::uint64_t atSample, float pan = 0.0f);
    void noteHz(int track, float hz, float velocity, float durationSeconds, std::uint64_t atSample, float pan = 0.0f);
    std::uint64_t now() const { return clock_; }
    void releaseAll();

    Reverb& reverb() { return reverb_; }
    PingPongDelay& delay() { return delay_; }
    Compressor& compressor() { return comp_; }
    float masterGain = 0.8f;

    // AudioStream: adds into interleaved stereo.
    void render(float* out, int frames) override;
    // Renders into separate left/right buffers (replacing their contents).
    void renderSplit(float* l, float* r, int frames);

    // Called at the start of every block of up to BlockFrames, before notes for that block start,
    // so a composer can schedule what comes next. Optional.
    virtual void onBlock(std::uint64_t /*blockStart*/, int /*frames*/) {}
    static constexpr int BlockFrames = 64;

    int activeVoices() const;

private:
    struct Event {
        std::uint64_t at;
        int track;
        float hz, velocity, duration, pan;
    };
    void startEvent(const Event& e);

    std::array<Track, MaxTracks> tracks_{};
    std::array<SynthVoice, MaxVoices> voices_{};
    std::vector<Event> events_; // kept sorted by time
    std::uint64_t clock_ = 0, ages_ = 0;
    std::uint32_t seed_ = 1;
    Reverb reverb_;
    PingPongDelay delay_;
    Compressor comp_;
    std::array<float, BlockFrames> vl_{}, vr_{}, dryL_{}, dryR_{}, revL_{}, revR_{}, delL_{}, delR_{}, outL_{}, outR_{};
};

// One part of a sound effect: a patch played at a pitch, starting `start` seconds in.
struct SoundLayer {
    Patch patch;
    float hz = 440.0f;
    float start = 0.0f;
    float duration = 0.1f; // gate length; the release tail comes after
    float velocity = 1.0f;
};

// Renders the layers (plus an optional room) into a mono buffer, normalised to `peak`.
std::shared_ptr<SoundBuffer> renderSound(const std::vector<SoundLayer>& layers, float room = 0.0f, float peak = 0.85f);

// Writes a 16-bit WAV file (mono SoundBuffer, or interleaved stereo samples).
bool writeWav(const char* path, const SoundBuffer& sound);
bool writeWavStereo(const char* path, const std::vector<float>& interleaved, int sampleRate = SynthRate);

} // namespace ke
